# -*- coding: utf-8 -*-
"""轨迹规划：单轴梯形 / jerk 受限 S 曲线 + 四轴时间同步段队列。

定位说明（很重要，别用错）：
  * TwinCAT ADS 是 Windows 非实时通道，本模块生成的 1 ms 目标表**不能**
    通过 ADS 周期下发。当前上位机只用 ADS 发 NC 命令（Start/Stop/定位）；
  * 目标表通过 ``export_csv`` 导出，供未来的 SOEM / CherryECAT / MCU 主站
    后端按周期消费。列里已按本项目协议给出 0x607A / 0x60FF 原始值；
  * 段间采用「拐角限速 + 每段停稳」的保守策略，不是真正的连续前瞻。
    真前瞻请接 scatti(Ruckig C99) 或 Klipper LookAheadQueue，见 README。
"""
from __future__ import annotations

import bisect
import csv
import math
import os
from dataclasses import dataclass, field

from cia402 import Units


# --------------------------------------------------------------------------
# 单轴一维曲线
# --------------------------------------------------------------------------


class Profile1D:
    """从静止到静止的一维轨迹，支持梯形或 7 段 jerk 受限 S 曲线。

    ``jerk`` 传 None/0 时退化为梯形加减速。加速度曲线按
    ``accel_scalar(t)`` 给出，速度/位置用中点法数值积分（对分段线性
    加速度，速度积分是精确的；位置误差在 N>=2000 时小于 1e-4）。
    """

    def __init__(self, start: float, target: float,
                 vmax: float, amax: float, jerk: float | None = None,
                 n_samples: int = 2000):
        self.start = float(start)
        self.target = float(target)
        self.distance = abs(target - start)
        self.dir = 1.0 if target >= start else -1.0
        self.vmax = max(1e-6, float(vmax))
        self.amax = max(1e-6, float(amax))
        self.jerk = float(jerk) if jerk and jerk > 0 else None
        self.n_samples = max(400, int(n_samples))

        if self.distance < 1e-12:
            self.duration = 0.0
            self.vpeak = 0.0
            self._t = [0.0]
            self._p = [self.start]
            self._v = [0.0]
            self._a = [0.0]
            self.kind = "static"
            return

        if self.jerk is None:
            self._init_trapezoid()
            self.kind = "trapezoid"
        else:
            self._init_scurve()
            self.kind = "s-curve"
        self._build()

    # ---- 参数求解 ---------------------------------------------------------

    @staticmethod
    def _accel_phase(v: float, amax: float, jerk: float):
        """返回 (Tj, Ta, Tacc, d_acc)：从 0 加速到 v 的 jerk 斜坡参数。"""
        if v * jerk > amax * amax:            # 能达到 amax：梯形加速度
            tj = amax / jerk
            ta = v / amax - tj
        else:                                 # 达不到 amax：三角形加速度
            tj = math.sqrt(v / jerk)
            ta = 0.0
        tacc = 2.0 * tj + ta
        # 速度曲线关于 Tacc/2 反对称 => 平均速度 v/2
        return tj, ta, tacc, v * tacc / 2.0

    def _init_trapezoid(self):
        """无 jerk 限制：加速度为矩形，等价于 _accel_phase 的极限情形。"""
        d_acc = self.vmax ** 2 / (2.0 * self.amax)
        if 2.0 * d_acc <= self.distance:
            vpeak = self.vmax
            tacc = vpeak / self.amax
            tv = (self.distance - 2.0 * d_acc) / vpeak
        else:
            vpeak = math.sqrt(self.distance * self.amax)
            tacc = vpeak / self.amax
            tv = 0.0
        self.vpeak = vpeak
        self.tj = 0.0
        self.ta = tacc
        self.tacc = tacc
        self.tv = tv
        self.duration = 2.0 * tacc + tv
        self.a_peak = self.amax

    def _init_scurve(self):
        j = self.jerk
        tj, ta, tacc, d_acc = self._accel_phase(self.vmax, self.amax, j)
        if 2.0 * d_acc <= self.distance:
            vpeak = self.vmax
            tv = (self.distance - 2.0 * d_acc) / vpeak
        else:
            # 达不到 vmax：二分求 vpeak 使加速距离 + 减速距离 == 总距离
            lo, hi = 0.0, self.vmax
            vpeak, tj, ta, tacc = 0.0, 0.0, 0.0, 0.0
            for _ in range(80):
                mid = (lo + hi) / 2.0
                _tj, _ta, _tacc, _d = self._accel_phase(mid, self.amax, j)
                if 2.0 * _d > self.distance:
                    hi = mid
                else:
                    lo = mid
                    vpeak, tj, ta, tacc = mid, _tj, _ta, _tacc
            tv = 0.0
        self.vpeak = vpeak
        self.tj = tj
        self.ta = ta
        self.tacc = tacc
        self.tv = tv
        self.duration = 2.0 * tacc + tv
        self.a_peak = j * tj

    # ---- 加速度曲线 -------------------------------------------------------

    def _shape(self, u: float) -> float:
        """0..Tacc 区间内沿位移方向的加速度幅值（>=0）。"""
        if self.jerk is None:
            return self.a_peak if 0.0 <= u <= self.tacc else 0.0
        j = self.jerk
        tj, ta, tacc = self.tj, self.ta, self.tacc
        if u < 0.0 or u > tacc:
            return 0.0
        if u < tj:
            return j * u
        if u < tj + ta:
            return j * tj
        return max(0.0, j * tj - j * (u - (tj + ta)))

    def accel_scalar(self, t: float) -> float:
        """沿位移方向的加速度（可正可负，不含方向符号 dir）。"""
        t = max(0.0, min(self.duration, t))
        if t < self.tacc:
            return self._shape(t)
        if t < self.tacc + self.tv:
            return 0.0
        # 减速段 = 加速段的时间反演并取负
        return -self._shape(self.duration - t)

    def _build(self):
        n = self.n_samples
        dt = self.duration / n
        self._t = [0.0] * (n + 1)
        self._p = [0.0] * (n + 1)
        self._v = [0.0] * (n + 1)
        self._a = [0.0] * (n + 1)
        s = 0.0
        v = 0.0
        for i in range(n + 1):
            t = i * dt
            a = self.accel_scalar(t)
            self._t[i] = t
            self._p[i] = self.start + self.dir * s
            self._v[i] = self.dir * v
            self._a[i] = self.dir * a
            if i < n:
                a_mid = self.accel_scalar(t + dt / 2.0)
                v_new = max(0.0, v + a_mid * dt)
                s += (v + v_new) / 2.0 * dt
                v = v_new
        # 端点精确落位（数值残差通常 < 1e-6）
        self._t[-1] = self.duration
        self._p[-1] = self.target
        self._v[-1] = 0.0
        self._a[-1] = 0.0

    # ---- 查询 -------------------------------------------------------------

    def at(self, t: float) -> tuple[float, float, float]:
        """返回 (position, velocity, acceleration)。"""
        if self.duration <= 0.0:
            return self.target, 0.0, 0.0
        t = max(0.0, min(self.duration, t))
        i = min(len(self._t) - 2, max(0, bisect.bisect_right(self._t, t) - 1))
        t0, t1 = self._t[i], self._t[i + 1]
        w = 0.0 if t1 == t0 else (t - t0) / (t1 - t0)
        out = []
        for arr in (self._p, self._v, self._a):
            out.append(arr[i] + (arr[i + 1] - arr[i]) * w)
        return out[0], out[1], out[2]

    def samples(self, period_s: float):
        """按固定周期采样，yield (t, pos, vel, acc)。"""
        if self.duration <= 0.0:
            yield 0.0, self.target, 0.0, 0.0
            return
        period = max(1e-4, float(period_s))
        t = 0.0
        while t < self.duration - 1e-9:
            p, v, a = self.at(t)
            yield t, p, v, a
            t += period
        yield self.duration, self.target, 0.0, 0.0


# --------------------------------------------------------------------------
# 四轴段队列
# --------------------------------------------------------------------------


@dataclass
class Waypoint:
    positions: dict[int, float]          # axis_id -> mm
    feed_mm_s: float = 1.0
    tag: str = ""


@dataclass
class Segment:
    index: int
    start: dict[int, float]
    delta: dict[int, float]
    length: float
    feed: float
    v_limit: float
    profile: Profile1D | None = None
    tag: str = ""


def junction_speed_limit(prev_unit: dict[int, float],
                         next_unit: dict[int, float],
                         vmax: float, amax: float,
                         square_corner_velocity: float = 0.5) -> float:
    """Klipper 式近似向心拐角限速（保守简化版）。

    只用于给每段设一个速度上限；真正的连续前瞻需要非零起止速度的 OTG。
    """
    dot = sum(prev_unit.get(k, 0.0) * next_unit.get(k, 0.0) for k in prev_unit)
    dot = max(-1.0, min(1.0, dot))
    if dot > 0.9999:
        return vmax
    sin_half = math.sqrt(max(0.0, (1.0 - dot) / 2.0))
    if sin_half >= 1.0 - 1e-9:
        return square_corner_velocity
    # junction_deviation 由 square_corner_velocity 反推：R = scv^2 / amax
    r = square_corner_velocity ** 2 / amax
    r_eff = r * sin_half / (1.0 - sin_half)
    return max(square_corner_velocity, min(vmax, math.sqrt(2.0 * amax * r_eff)))


class TrajectoryPlan:
    """四轴时间同步段队列：每段所有轴共用一条一维曲线，按方向余弦分解。"""

    def __init__(self, axis_ids: list[int], start_positions: dict[int, float],
                 units: Units, vmax: float, amax: float,
                 jerk: float | None = None,
                 square_corner_velocity: float = 0.5):
        self.axis_ids = list(axis_ids)
        self.start = dict(start_positions)
        self.units = units
        self.vmax = float(vmax)
        self.amax = float(amax)
        self.jerk = jerk
        self.scv = float(square_corner_velocity)
        self.waypoints: list[Waypoint] = []
        self.segments: list[Segment] = []
        self.total_duration = 0.0

    def add(self, wp: Waypoint) -> "TrajectoryPlan":
        self.waypoints.append(wp)
        return self

    def build(self) -> "TrajectoryPlan":
        cur = dict(self.start)
        segs: list[Segment] = []
        for i, wp in enumerate(self.waypoints):
            delta = {a: float(wp.positions.get(a, cur[a])) - cur[a]
                     for a in self.axis_ids}
            length = math.sqrt(sum(d * d for d in delta.values()))
            if length < 1e-9:
                continue
            segs.append(Segment(i, dict(cur), delta, length,
                                min(wp.feed_mm_s, self.vmax), self.vmax,
                                tag=wp.tag))
            cur = {a: cur[a] + delta[a] for a in self.axis_ids}

        # 每段的单位方向向量，用于计算相邻段夹角
        units = [{a: s.delta[a] / s.length for a in self.axis_ids} for s in segs]
        # 保守前瞻：拐角越急，该段允许的最大速度越低（段末仍停稳）
        for i, seg in enumerate(segs):
            limits = [seg.v_limit]
            if i > 0:
                limits.append(junction_speed_limit(
                    units[i - 1], units[i], self.vmax, self.amax, self.scv))
            if i < len(segs) - 1:
                limits.append(junction_speed_limit(
                    units[i], units[i + 1], self.vmax, self.amax, self.scv))
            seg.v_limit = max(self.scv, min(limits))

        for seg in segs:
            seg.profile = Profile1D(0.0, seg.length, seg.v_limit,
                                    self.amax, self.jerk)
        self.segments = segs
        self.total_duration = sum(s.profile.duration for s in segs)
        return self

    def at(self, t: float) -> dict[int, tuple[float, float]]:
        """返回 {axis: (pos_mm, vel_mm_s)}。段间停稳，超出总时长返回终点。"""
        if not self.segments:
            return {a: (self.start[a], 0.0) for a in self.axis_ids}
        local = max(0.0, t)
        for seg in self.segments:
            assert seg.profile is not None
            if local <= seg.profile.duration or seg is self.segments[-1]:
                s, v, _a = seg.profile.at(local)
                return {a: (seg.start[a] + s * seg.delta[a] / seg.length,
                            v * seg.delta[a] / seg.length)
                        for a in self.axis_ids}
            local -= seg.profile.duration
        last = self.segments[-1]
        return {a: (last.start[a] + last.delta[a], 0.0) for a in self.axis_ids}

    def samples(self, period_s: float):
        period = max(1e-4, float(period_s))
        t = 0.0
        while t < self.total_duration - 1e-9:
            yield t, self.at(t)
            t += period
        yield self.total_duration, self.at(self.total_duration)

    def export_csv(self, path: str) -> int:
        """导出 1 ms 目标表，返回写入的**数据行数**（不含表头）。

        列含 mm 值与本项目 0x607A/0x60FF 原始值。
        """
        os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
        header = ["t_ms"]
        for a in self.axis_ids:
            header += ["a%d_pos_mm" % a, "a%d_vel_mm_s" % a,
                       "a%d_raw_607A" % a, "a%d_raw_60FF" % a]
        rows = 0
        with open(path, "w", newline="", encoding="utf-8-sig") as fh:
            w = csv.writer(fh)
            w.writerow(header)
            for t, state in self.samples(period_s=0.001):
                row = ["%.3f" % (t * 1000.0)]
                for a in self.axis_ids:
                    p, v = state[a]
                    row += ["%.6f" % p, "%.6f" % v,
                            str(self.units.mm_to_raw_pos(p)),
                            str(self.units.mmps_to_raw_vel(v))]
                w.writerow(row)
                rows += 1
        return rows

    def summary(self) -> str:
        return ("%d 段 / 总时长 %.3f s / vlim=%s / jerk=%s" %
                (len(self.segments), self.total_duration,
                 ["%.2f" % s.v_limit for s in self.segments],
                 "S曲线" if self.jerk else "梯形"))
