# -*- coding: utf-8 -*-
"""四轴控制器：安全联锁、命令编排、状态轮询、会话日志。

安全设计（对应实机踩过的坑）：
  * 默认只读、默认未解锁（armed=False），不发任何 ADS 写命令；
  * 运动命令必须显式 arm，且检查 err==0、速度/时长限幅；
  * 所有收尾都走 ``NcAxis.shutdown()`` 的 Stop -> 等停稳 -> 零速定位 ->
    Disable 顺序，确保 0x60FF 归零；
  * 运动过程中持续轮询，一旦 NC 报错立即自动收尾；
  * 退出 / 异常 / Ctrl+C 都会调用 ``close()`` 做安全收尾；
  * 本上位机不是安全设备，硬件急停与电源必须另配。
"""
from __future__ import annotations

import csv
import logging
import os
import queue
import threading
import time
from datetime import datetime

from ads_backend import AdsTransport, SimTransport, Transport, AdsError
from cia402 import NcAxis, Units, AxisStatus, describe_nc_error
from motion import TrajectoryPlan, Waypoint


class SafetyError(RuntimeError):
    """安全联锁拒绝命令。"""


def load_config(path: str) -> dict:
    import json
    with open(path, "r", encoding="utf-8-sig") as fh:
        return json.load(fh)


_MASTER_LINKS = {
    "master": "serial",
    "master-serial": "serial",
    "master-udp": "udp",
    "master-sim": "sim",
}


def create_transport(cfg: dict, backend: str = "ads",
                     sim: bool = False,
                     sim_initial_error: int = 0,
                     net_id: str | None = None,
                     port: int | None = None,
                     dll_path: str | None = None,
                     host: str = "127.0.0.1",
                     source_net_id: str | None = None,
                     serial_port: str | None = None,
                     baud: int | None = None,
                     udp_host: str | None = None,
                     ifname: str | None = None,
                     master_link=None) -> Transport:
    """按配置创建后端：soem / master* / ads / amstcp / sim。

    soem          PC 直接当 EtherCAT 主站（pysoem），**完全不依赖 TwinCAT / HPM6800**
    master*        连 MCU 上的 CherryECAT 主站，**完全不依赖 TwinCAT**
                   master=串口、master-udp=UDP、master-sim=内存模拟主站
    ads            本机 TcAdsDll.dll（旧路径，需 TwinCAT XAR）
    amstcp         纯 Python ADS over TCP（上位机零安装，仍需 TwinCAT 主站）
    sim            离线模拟 TwinCAT NC 轴
    """
    if backend == "soem":
        from soem_backend import SoemTransport
        from cia402 import Units
        scfg = dict(cfg.get("soem", {}))
        # axes 列表对 soem 仅作模式提示（可选）：轴数完全由 XML(ESI)+从站连接决定
        axis_modes = [int(a.get("cia402_mode", 9)) for a in cfg.get("axes", [])]
        return SoemTransport(
            ifname=ifname or scfg.get("ifname") or None,
            axis_modes=axis_modes or None,
            units=Units.from_config(cfg),
            esi_path=scfg.get("esi_path") or None,
            dc_sync0_ns=scfg.get("dc_sync0_ns"),
            axis_scales=[a.get("scaling") for a in cfg.get("axes", [])])
    if backend in _MASTER_LINKS:
        from master_backend import MasterTransport, create_link
        from cia402 import Units
        mcfg = dict(cfg.get("master", {}))
        link = master_link or create_link(
            cfg, _MASTER_LINKS[backend],
            port=serial_port, host=udp_host or host, baud=baud,
            initial_error=sim_initial_error)
        return MasterTransport(
            link, Units.from_config(cfg),
            poll_interval_s=float(mcfg.get("poll_interval_s",
                                           cfg.get("poll_interval_s", 0.2))),
            timeout_s=float(mcfg.get("timeout_s", 0.5)))
    if sim or backend == "sim":
        specs = [(int(a["id"]), str(a["mode"])) for a in cfg["axes"]]
        return SimTransport(specs, initial_error=sim_initial_error)
    if backend == "amstcp":
        from ams_tcp import AmsTcpTransport
        return AmsTcpTransport(
            net_id or cfg["net_id"],
            int(port if port is not None else cfg["port"]),
            host=host,
            source_net_id=source_net_id,
            timeout_s=float(cfg.get("timeout_ms", 1500)) / 1000.0,
        )
    return AdsTransport(
        net_id or cfg["net_id"],
        int(port if port is not None else cfg["port"]),
        dll_path or cfg.get("ads_dll"),
        int(cfg.get("timeout_ms", 1500)),
    )


class HostController:
    def __init__(self, cfg: dict, transport: Transport,
                 base_dir: str | None = None, enable_file_log: bool = True):
        self.cfg = cfg
        self.tr = transport
        self.base_dir = base_dir or os.getcwd()
        self.units = Units.from_config(cfg)
        self.safety = dict(cfg.get("safety", {}))
        self.motion_cfg = dict(cfg.get("motion", {}))

        self.armed = False
        self.closed = False
        self._dirty = False       # 本次会话是否发过任何 ADS 写命令
        self._motion_dirty = False  # 是否发过运动命令（决定退出时是否自动收尾）
        self._abort = threading.Event()
        self._io_lock = threading.RLock()
        self._motion_active = False
        self._last_status: dict[int, AxisStatus] = {}
        self._status_lock = threading.RLock()

        # 日志
        self.logger = logging.getLogger("host_pc")
        if not self.logger.handlers:
            self.logger.addHandler(logging.NullHandler())
        self.logger.setLevel(logging.INFO)
        self._csv_path = ""
        self._csv_fh = None
        self._csv_writer = None
        self._csv_lock = threading.RLock()
        if enable_file_log:
            log_dir = os.path.join(self.base_dir, cfg.get("log_dir", "logs"))
            os.makedirs(log_dir, exist_ok=True)
            stamp = datetime.now().strftime("%Y%m%d_%H%M%S")
            suffix = ("sim" if self.tr.is_sim
                      else getattr(self.tr, "log_tag", "ads"))
            self._csv_path = os.path.join(log_dir, "session_%s_%s.csv" % (stamp, suffix))
            self._csv_fh = open(self._csv_path, "w", newline="", encoding="utf-8-sig")
            self._csv_writer = csv.writer(self._csv_fh)
            self._csv_writer.writerow(
                ["iso_time", "monotonic_s", "axis", "event", "error",
                 "pos_mm", "vel_mm_s", "set_vel_mm_s"])

        self._specs = self._resolve_axis_specs()
        # 每轴独立 Units（TwinCAT 参数：编码器位数/缩放/齿轮比），默认继承全局、可被 spec.scaling 覆盖
        self._axis_units: dict[int, Units] = {}
        for spec in self._specs:
            aid = int(spec["id"])
            self._axis_units[aid] = Units.from_config(cfg, spec.get("scaling"))
        self._axes: dict[int, NcAxis] = {}
        for spec in self._specs:
            aid = int(spec["id"])
            self._axes[aid] = NcAxis(self.tr, spec, self._axis_units[aid],
                                     self.safety, self.log)
        # 把每轴 Units 下发到后端（soem 的 AxisLogic 真正做 mm↔raw 换算；ads 仅用于显示）
        if hasattr(self.tr, "set_axis_units"):
            for aid, u in self._axis_units.items():
                try:
                    self.tr.set_axis_units(aid - 1, u)
                except Exception as exc:
                    self.log("轴%d 单位下发后端失败：%s" % (aid, exc), logging.WARNING)
        self.axis_ids = list(self._axes.keys())

        # GUI 回调
        self.on_status = None
        self.on_log = None
        self.on_error = None
        self.on_command_done = None

        # 命令工作线程（GUI 用；CLI 直接同步调用）
        self._cmd_q: queue.Queue = queue.Queue()
        self._worker = threading.Thread(target=self._worker_loop,
                                        name="host-cmd", daemon=True)
        self._worker.start()

        # 只读轮询线程
        self._poll_thread = threading.Thread(target=self._poll_loop,
                                             name="host-poll", daemon=True)
        self._poll_stop = threading.Event()
        self._poll_thread.start()

        self.log("后端=%s  本机=%s  轴=%s" %
                 (self.tr.description, self.tr.local_address(), self.axis_ids))
        self.log("单位：%d 位置单位/转，%d 速度原始单位/(r/s)，%.4g mm/转" %
                 (self.units.position_units_per_rev,
                  self.units.velocity_raw_per_rps, self.units.nc_mm_per_rev))
        self.log("当前未解锁（只读模式）。运动前请显式 arm。")

    # ---- 轴规格来源（通用方案） ------------------------------------------

    def _resolve_axis_specs(self) -> list:
        """轴规格来源（通用方案）：

        - soem 后端：轴数 / 模式由 XML(ESI) + 从站连接决定，直接取后端 ``axis_specs()``；
        - 其它后端(ads/master/sim)：沿用 ``config.json`` 的 ``axes``。
        两条路径都会把 ``config.json`` 里同 id 轴的 ``scaling`` 覆盖并入 spec，
        供每轴独立配置 TwinCAT 参数（编码器位数/缩放/齿轮比）。
        """
        tr = self.tr
        if getattr(tr, "axis_count", 0):
            specs = list(tr.axis_specs())
        else:
            specs = list(self.cfg.get("axes", []))
        cfg_axes = {int(a["id"]): a for a in self.cfg.get("axes", [])}
        merged = []
        for sp in specs:
            ca = cfg_axes.get(int(sp["id"]))
            if ca and ca.get("scaling"):
                sp = dict(sp)
                sp["scaling"] = dict(ca["scaling"])
            merged.append(sp)
        return merged

    @property
    def axis_specs(self) -> list:
        return self._specs

    # ---- 日志 -------------------------------------------------------------

    def log(self, msg: str, level: int = logging.INFO) -> None:
        self.logger.log(level, msg)
        if self.on_log:
            try:
                self.on_log(msg)
            except Exception:
                pass

    def _write_row(self, axis: int | str, event: str, st: AxisStatus | None = None):
        if not self._csv_writer:
            return
        with self._csv_lock:
            self._csv_writer.writerow([
                datetime.now().isoformat(timespec="milliseconds"),
                "%.3f" % time.monotonic(), axis, event,
                st.error if st else "", "%.6f" % st.pos_mm if st else "",
                "%.6f" % st.vel_mm_s if st else "",
                "%.6f" % st.set_vel_mm_s if st else "",
            ])
            try:
                self._csv_fh.flush()
            except Exception:
                pass

    # ---- 状态 -------------------------------------------------------------

    def axis(self, axis_id: int) -> NcAxis:
        try:
            return self._axes[int(axis_id)]
        except KeyError:
            raise SafetyError("不存在轴 %s" % axis_id)

    def get_axis_units(self, axis_id: int) -> Units:
        """取某轴的 TwinCAT 换算参数（GUI 下拉框编辑用）。"""
        return self._axis_units.get(int(axis_id), self.units)

    def set_axis_units(self, axis_id: int, units: Units) -> None:
        """更新某轴的 TwinCAT 换算参数并下发到后端（GUI「应用」按钮调用）。"""
        aid = int(axis_id)
        self._axis_units[aid] = units
        if aid in self._axes:
            self._axes[aid].units = units
        tr = self.tr
        if hasattr(tr, "set_axis_units"):
            try:
                tr.set_axis_units(aid - 1, units)
            except Exception as exc:
                self.log("轴%d 单位下发后端失败：%s" % (aid, exc), logging.WARNING)
        self.log("轴%d 单位已更新：%s" % (aid, units.describe()))

    def status(self, axis_id: int) -> AxisStatus:
        with self._io_lock:
            return self.axis(axis_id).status()

    def status_all(self) -> dict[int, AxisStatus]:
        out = {}
        with self._io_lock:
            for aid in self.axis_ids:
                try:
                    out[aid] = self._axes[aid].status()
                except AdsError as exc:
                    self.log("读取 A%d 状态失败：%s" % (aid, exc), logging.WARNING)
        with self._status_lock:
            self._last_status = out
        if self.on_status:
            try:
                self.on_status(dict(out))
            except Exception:
                pass
        return out

    def last_status(self) -> dict[int, AxisStatus]:
        with self._status_lock:
            return dict(self._last_status)

    def _poll_loop(self):
        interval = float(self.cfg.get("poll_interval_s", 0.2))
        last_log = 0.0
        while not self._poll_stop.wait(interval):
            if self.closed:
                return
            try:
                states = self.status_all()
            except Exception as exc:
                self.log("轮询异常：%s" % exc, logging.WARNING)
                continue
            now = time.monotonic()
            if now - last_log >= 0.5 and self._csv_writer:
                last_log = now
                for aid, st in states.items():
                    self._write_row(aid, "poll", st)
            # 仅在运动过程中做故障联锁；连接时的残留错误不触发任何写操作
            if self._motion_active and self.safety.get("auto_shutdown_on_error", True):
                bad = [aid for aid, st in states.items() if st.error != 0]
                if bad:
                    self.log("运动中检测到 NC 报错 %s，触发自动收尾" % bad,
                             logging.ERROR)
                    self._abort.set()
                    if self.on_error:
                        try:
                            self.on_error("轴 %s 报错，已请求自动收尾" % bad)
                        except Exception:
                            pass

    # ---- 解锁 / 急停 ------------------------------------------------------

    def arm(self, reason: str = "") -> None:
        self.armed = True
        self.log("已解锁运动（%s）。再次确认硬件急停可用。" %
                 (reason or "用户确认"))
        self._write_row("-", "arm:%s" % reason)

    def disarm(self) -> None:
        self.armed = False
        self.log("已回到只读模式。")
        self._write_row("-", "disarm")

    def _precheck(self, axis_id: int, velocity: float, duration: float) -> AxisStatus:
        if self.closed:
            raise SafetyError("控制器已关闭")
        if not self.armed and self.safety.get("require_explicit_arm", True):
            raise SafetyError("当前是只读模式，请先 arm 解锁运动")
        vmax = float(self.safety.get("max_velocity_mm_s", 5.0))
        if abs(velocity) > vmax + 1e-9:
            raise SafetyError("速度 %.3f mm/s 超过上限 %.3f mm/s" %
                              (velocity, vmax))
        dmax = float(self.safety.get("max_command_duration_s", 30.0))
        if duration > dmax:
            raise SafetyError("时长 %.1fs 超过上限 %.1fs" % (duration, dmax))
        st = self.status(axis_id)
        if st.error != 0:
            raise SafetyError("A%d 有 NC 错误，拒绝运动：%s（先 ack）" %
                              (axis_id, describe_nc_error(st.error)))
        self._write_row(axis_id, "precheck", st)
        return st

    def emergency_stop(self) -> None:
        """立即四轴安全收尾。可在任意线程调用。"""
        self._dirty = True
        self._abort.set()
        self.armed = False
        self.log("!! 急停：四轴执行 Stop -> 等停稳 -> 零速定位 -> Disable",
                 logging.ERROR)
        self._write_row("-", "EMERGENCY_STOP")
        with self._io_lock:
            for aid in self.axis_ids:
                try:
                    self._axes[aid].shutdown()
                except Exception as exc:
                    self.log("急停 A%d 失败：%s" % (aid, exc), logging.ERROR)
        self.log("急停完成。请在 CoE-Online 复核 0x60FF = 0。", logging.ERROR)

    def shutdown_all(self) -> None:
        self.emergency_stop()

    def close(self) -> None:
        if self.closed:
            return
        if self._motion_dirty:
            self.log("关闭控制器，执行安全收尾…")
            try:
                self.emergency_stop()
            except Exception as exc:
                self.log("收尾异常：%s" % exc, logging.ERROR)
        elif self._dirty:
            self.log("本次仅执行了非运动写命令，退出不自动 Disable 四轴。")
        else:
            self.log("本次会话未发任何写命令，退出不做收尾（纯只读）。")
        self.closed = True
        self._poll_stop.set()
        self._cmd_q.put(("__stop__", None))
        try:
            self.tr.close()
        except Exception:
            pass
        if self._csv_fh:
            try:
                self._csv_fh.close()
            except Exception:
                pass
        self.log("会话日志：%s" % self._csv_path)

    # ---- 只读 / 诊断动作 --------------------------------------------------

    def ack_all_errors(self) -> dict[int, int]:
        """四轴 AckError（0x4466 的常见处理），返回复位后的错误码。"""
        self._dirty = True
        self.log("执行四轴 AckError（不启动任何运动）")
        self._write_row("-", "ack_all")
        after = {}
        with self._io_lock:
            for aid in self.axis_ids:
                try:
                    self._axes[aid].ack_error()
                    after[aid] = self._axes[aid].status().error
                except AdsError as exc:
                    self.log("A%d AckError 失败：%s" % (aid, exc), logging.ERROR)
                    after[aid] = -1
        self.log("AckError 后错误码：%s" % after)
        return after

    def enable_axis(self, axis_id: int) -> None:
        self._check_write_allowed()
        self._dirty = True
        with self._io_lock:
            self.axis(axis_id).enable()
        self.log("A%d 三使能完成（未启动运动）" % axis_id)

    def disable_axis(self, axis_id: int) -> None:
        self._check_write_allowed()
        self._dirty = True
        with self._io_lock:
            self.axis(axis_id).shutdown()
        self.log("A%d 已安全收尾" % axis_id)

    def _check_write_allowed(self):
        if not self.armed and self.safety.get("require_explicit_arm", True):
            raise SafetyError("当前是只读模式，请先 arm 解锁写操作")

    # ---- 运动编排 ---------------------------------------------------------

    def _prepare_axis(self, axis_id: int) -> None:
        """运动前预备：三使能 -> Stop -> 等停稳 -> 零速定位。"""
        ax = self.axis(axis_id)
        with self._io_lock:
            ax.enable()
            ax.stop()
        ax.wait_stopped()
        with self._io_lock:
            ax.zero_velocity()

    def _watch(self, axis_id: int, seconds: float, tag: str) -> bool:
        """运动期间每 0.2s 读一次，出错或收到急停返回 False。"""
        t0 = time.monotonic()
        while time.monotonic() - t0 < seconds:
            if self._abort.is_set():
                self.log("%s 被急停打断" % tag, logging.WARNING)
                return False
            time.sleep(min(0.2, max(0.0, seconds - (time.monotonic() - t0))))
            st = self.status(axis_id)
            self._write_row(axis_id, tag, st)
            if st.error != 0:
                self.log("%s 检测到错误：%s" % (tag, describe_nc_error(st.error)),
                         logging.ERROR)
                return False
        return True

    def jog(self, axis_id: int, velocity: float, duration_s: float,
            distance_mm: float | None = None) -> None:
        """连续运动。CSV 轴用速度命令；CSP 轴转成一次定位（脚本实测的行为）。"""
        self._precheck(axis_id, velocity, duration_s)
        self._dirty = True
        self._motion_dirty = True
        ax = self.axis(axis_id)
        self._abort.clear()
        self._motion_active = True
        try:
            self._prepare_axis(axis_id)
            st = self.status(axis_id)
            self.log("A%d JOG vel=%.3f mm/s (raw 0x60FF≈%d) 时长=%.1fs" %
                     (axis_id, velocity,
                      self.units.mmps_to_raw_vel(abs(velocity)), duration_s))
            with self._io_lock:
                if ax.is_csp:
                    dist = distance_mm if distance_mm is not None \
                        else abs(velocity) * duration_s
                    tgt = round(st.pos_mm + (dist if velocity >= 0 else -dist), 6)
                    self.log("A%d [CSP] 定位 %.3f -> %.3f" %
                             (axis_id, st.pos_mm, tgt))
                    ax.start_absolute(tgt, abs(velocity))
                else:
                    ax.start_velocity(abs(velocity), positive=(velocity >= 0))
            ok = self._watch(axis_id, duration_s, "jog")
            if not ok:
                self.log("A%d 运动异常，进入收尾" % axis_id, logging.WARNING)
        finally:
            self._motion_active = False
            with self._io_lock:
                ax.shutdown()
            self.log("A%d JOG 结束（已 Disable）" % axis_id)

    def move_abs(self, axis_id: int, target_mm: float, velocity: float,
                 timeout_s: float | None = None) -> None:
        """绝对定位。CSP 轴有效；CSV 轴也可发，但只用于零速定位这类场景。"""
        timeout = timeout_s or float(self.safety.get("wait_stopped_timeout_s", 20.0))
        self._precheck(axis_id, velocity, timeout)
        self._dirty = True
        self._motion_dirty = True
        ax = self.axis(axis_id)
        self._abort.clear()
        self._motion_active = True
        try:
            with self._io_lock:
                ax.enable()
                ax.stop()
            ax.wait_stopped()
            self.log("A%d MOVE 目标=%.4f mm (raw 0x607A=%d) vel=%.3f" %
                     (axis_id, target_mm, self.units.mm_to_raw_pos(target_mm),
                      velocity))
            with self._io_lock:
                ax.start_absolute(target_mm, velocity)
            ax.wait_stopped(timeout_s=timeout)
        finally:
            self._motion_active = False
            with self._io_lock:
                ax.shutdown()
            self.log("A%d MOVE 结束（已 Disable）" % axis_id)

    def outback(self, axis_id: int, velocity: float, out_s: float,
                pause_s: float = 2.0, move_dist_mm: float | None = None) -> None:
        """往返：去程 -> 停 -> 回程 -> 收尾（移植 nc_axis_run.ps1 的 OutBack）。"""
        self._precheck(axis_id, velocity, 2 * out_s + pause_s)
        self._dirty = True
        self._motion_dirty = True
        ax = self.axis(axis_id)
        self._abort.clear()
        self._motion_active = True
        dist = move_dist_mm if move_dist_mm is not None \
            else abs(velocity) * out_s
        try:
            self._prepare_axis(axis_id)
            for phase, sign in (("去程", 1.0), ("回程", -1.0)):
                if self._abort.is_set():
                    break
                st = self.status(axis_id)
                with self._io_lock:
                    if ax.is_csp:
                        tgt = round(st.pos_mm + sign * dist, 6)
                        self.log("A%d %s [CSP] 定位 -> %.3f" %
                                 (axis_id, phase, tgt))
                        ax.start_absolute(tgt, abs(velocity))
                    else:
                        self.log("A%d %s [CSV] 连续%s转 vel=%.3f" %
                                 (axis_id, phase, "正" if sign > 0 else "负",
                                  velocity))
                        ax.start_velocity(abs(velocity), positive=(sign > 0))
                if not self._watch(axis_id, out_s, "outback_" + phase):
                    break
                with self._io_lock:
                    ax.stop()
                ax.wait_stopped()
                with self._io_lock:
                    ax.zero_velocity()
                if phase == "去程":
                    time.sleep(pause_s)
        finally:
            self._motion_active = False
            with self._io_lock:
                ax.shutdown()
            self.log("A%d OUTBACK 结束（已 Disable）" % axis_id)

    # ---- 轨迹 / 导出 ------------------------------------------------------

    def make_plan(self, waypoints: list[Waypoint], jerk: bool = True) -> TrajectoryPlan:
        start = {aid: self.status(aid).pos_mm for aid in self.axis_ids}
        plan = TrajectoryPlan(
            self.axis_ids, start, self.units,
            vmax=float(self.safety.get("max_velocity_mm_s", 5.0)),
            amax=float(self.safety.get("max_accel_mm_s2", 37.5)),
            jerk=float(self.safety.get("jerk_mm_s3", 56.25)) if jerk else None,
            square_corner_velocity=0.5,
        )
        for wp in waypoints:
            plan.add(wp)
        plan.build()
        return plan

    def export_plan(self, plan: TrajectoryPlan, name: str = "trajectory.csv") -> str:
        out_dir = os.path.join(self.base_dir,
                               self.motion_cfg.get("profile_export_dir", "profiles"))
        path = os.path.join(out_dir, name)
        rows = plan.export_csv(path)
        self.log("导出 %s：%d 行 1 ms 目标表（%s）" %
                 (path, rows, plan.summary()))
        return path

    # ---- 命令工作线程（GUI） ----------------------------------------------

    def submit(self, method: str, **kwargs) -> None:
        """异步投递一条命令，由单线程串行执行，避免并发 ADS 写。"""
        self._cmd_q.put((method, kwargs))

    def _worker_loop(self):
        while True:
            item = self._cmd_q.get()
            if not item or item[0] == "__stop__":
                return
            method, kwargs = item
            err = None
            try:
                fn = getattr(self, method)
                fn(**kwargs)
            except Exception as exc:  # noqa: BLE001 - 需要把异常回传给 GUI
                err = exc
                self.log("命令 %s 失败：%s" % (method, exc), logging.ERROR)
            finally:
                if self.on_command_done:
                    try:
                        self.on_command_done(method, err)
                    except Exception:
                        pass
