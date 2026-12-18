# -*- coding: utf-8 -*-
"""CiA402 / TwinCAT NC 轴命令层。

把 ``C:\\work\\nc_axis_run.ps1`` 里实机踩过坑的顺序完整固化下来：

  1. 三使能（0x4300+id 的 0x02/0x03/0x04）；
  2. 运动前先 Stop + 等停稳，否则定位命令会被 NC 判 0x4263/17011；
  3. 停机必须发一次「零速定位」把 0x60FF 刷成 0 —— 只 Stop 或只 Disable
     都不会清 0x60FF，从站 motor_speed_loop_set() 会按残留值继续转；
  4. CSP 轴（3/4）跳过零速定位：对 CSP 轴发绝对定位无实际运动，
     反而会留下未完成的定位命令阻塞后续 Start；
  5. 收尾顺序 Stop -> 等停稳 -> 零速定位 -> Disable。

依据是《CSV速度单位与TwinCAT参数说明》与本模板 README：
  * 0x6064/0x607A 每转 10000 单位；
  * 0x60FF/0x606C 每 r/s 为 80 个原始单位；
  * NC 里 1 mm = 1 转，位置比例 0.0001 mm/count。
"""
from __future__ import annotations

import math
import struct
import time
from dataclasses import dataclass, asdict

from ads_backend import AdsError, Transport

# CiA402 常用对象与命令（直连从站 PDO / SDO 的后端会用到）
OBJ_CONTROLWORD = 0x6040
OBJ_STATUSWORD = 0x6041
OBJ_MODES_OF_OPERATION = 0x6060
OBJ_MODES_DISPLAY = 0x6061
OBJ_TARGET_POSITION = 0x607A
OBJ_TARGET_VELOCITY = 0x60FF
OBJ_POSITION_ACTUAL = 0x6064
OBJ_VELOCITY_ACTUAL = 0x606C

MODE_CSP = 8
MODE_CSV = 9
MODE_CST = 10

CW_SHUTDOWN = 0x0006
CW_SWITCH_ON = 0x0007
CW_ENABLE_OPERATION = 0x000F
CW_DISABLE_VOLTAGE = 0x0000
CW_QUICK_STOP = 0x0002
CW_FAULT_RESET = 0x0080

# TwinCAT NC 常见错误码（来自实机记录）
NC_ERROR_HINTS = {
    0x4466: "17510：EtherCAT IO 数据连续无效，先 AckError（四轴一起清），别急着复位 MCU",
    0x4655: "18005：驱动器未就绪，等数秒或重新 AckError",
    0x4263: "17011：目标位置越程，通常是运动中又发定位命令 / 目标距离过小",
    0x4221: "零速度不是有效的连续启动请求",
    0x0701: "ADS 索引组越界",
}


def describe_nc_error(code: int) -> str:
    if code == 0:
        return "正常"
    hint = NC_ERROR_HINTS.get(code & 0xFFFF)
    if hint is None:
        hint = NC_ERROR_HINTS.get(code, "未知 NC 错误")
    return "err=%d (0x%X) %s" % (code, code, hint)


# --------------------------------------------------------------------------
# 单位换算
# --------------------------------------------------------------------------


@dataclass(frozen=True)
class Units:
    """TwinCAT NC 轴换算参数（与工程 tsproj 的 EncPara/DrvPara/GearRatio 一一对应）。

    固件 PDO 的物理量约定是**定值**（不随这些参数变化）：
      * 位置 0x6064/0x607A：position_units_per_rev 单位/转（本固件 10000）；
      * 速度 0x60FF/0x606C：velocity_raw_per_rps 原始单位/(r/s)（本固件 80）。
    所以本上位机做 用户mm ↔ 固件raw 换算时，真正起作用的是 ``mm_per_motor_rev``
    （= nc_mm_per_rev × gear_ratio）。其余 S/Kv/M 是 TwinCAT NC 侧参数，用于与
    《CSV速度单位与TwinCAT参数说明.md》的公式计算结果做**一致性校验**（verify_twin_cat）。

    默认值即本工程（TwinCAT 模板）配置：M=0xFFFFF(20bit)、S=0.0001、Kv=1、L=1 mm/rev，
    此时 TwinCAT 公式算得 Q=80，与固件 80/(r/s) 完全吻合。

    注意：encoder_bits / nc_encoder_sub_mask / scale_factor / kv 这些 TwinCAT 参数**不改变
    固件行为**（固件不接收它们），它们只用于换算与校验；改它们若导致 verify 报"不一致"，
    说明该组参数与固件 10000/rev、80/(r/s) 约定不匹配（详见 md 文档）。
    """
    position_units_per_rev: int = 10000
    velocity_raw_per_rps: int = 80
    nc_mm_per_rev: float = 1.0
    nc_scale_mm_per_count: float = 0.0001
    nc_encoder_sub_mask: int = 1048575
    nc_drive_type: int = 16
    nc_encoder_type: int = 19
    encoder_bits: int = 20
    kv: float = 1.0
    pos_scale: float = 1.0
    gear_ratio: float = 1.0

    # ---- 有效机械比例（用户 mm ↔ 电机转 的桥梁）----
    @property
    def mm_per_motor_rev(self) -> float:
        """每电机转对应的用户 mm 数 = nc_mm_per_rev × gear_ratio。"""
        return self.nc_mm_per_rev * self.gear_ratio

    # ---- mm <-> 固件 raw（权威换算，仅依赖 L/P/U）----
    def mm_to_rev(self, mm: float) -> float:
        return mm / self.mm_per_motor_rev

    def rev_to_mm(self, rev: float) -> float:
        return rev * self.mm_per_motor_rev

    def mm_to_raw_pos(self, mm: float) -> int:
        return int(round(self.mm_to_rev(mm) * self.position_units_per_rev))

    def raw_pos_to_mm(self, raw: int) -> float:
        return self.rev_to_mm(raw / self.position_units_per_rev)

    def mmps_to_rps(self, mm_s: float) -> float:
        return mm_s / self.mm_per_motor_rev

    def rps_to_mmps(self, rps: float) -> float:
        return rps * self.mm_per_motor_rev

    def mmps_to_raw_vel(self, mm_s: float) -> int:
        """用户速度 -> 0x60FF 原始值（DINT 截断，与固件 80/(r/s) 一致）。"""
        return math.trunc(self.mmps_to_rps(mm_s) * self.velocity_raw_per_rps)

    def raw_vel_to_mmps(self, raw: int) -> float:
        return self.rps_to_mmps(raw / self.velocity_raw_per_rps)

    # ---- TwinCAT 等效参数与校验 ----
    @property
    def scale_factor(self) -> float:
        """位置缩放系数 S = mm/count（= nc_scale_mm_per_count）。"""
        return self.nc_scale_mm_per_count

    def with_overrides(self, ov: dict | None) -> "Units":
        """返回带覆盖参数的新 Units（不修改自身，保持 frozen 语义）。"""
        if not ov:
            return Units(**asdict(self))
        merged = asdict(self)
        for k, v in ov.items():
            if k in merged:
                merged[k] = v
        return Units(**merged)

    def twin_cat_q(self) -> float:
        """TwinCAT DS402 速度换算常数 Q = 139.8101333333×60×Kv / [S×(M+1)]。

        M 由 ``encoder_bits`` 推导（单圈子掩码 = 2^bits - 1），以 encoder_bits 为唯一权威来源。
        """
        s = self.scale_factor
        m_plus = 1 << self.encoder_bits        # (M+1) = 2^bits
        return 139.8101333333 * 60.0 * self.kv / (s * m_plus)

    def verify_twin_cat(self) -> dict:
        """按《CSV速度单位与TwinCAT参数说明.md》校验本组参数与固件 10000/rev、80/(r/s) 是否自洽。"""
        p = self.position_units_per_rev
        u = self.velocity_raw_per_rps
        l = self.mm_per_motor_rev
        s = self.scale_factor
        m = (1 << self.encoder_bits) - 1       # 单圈子掩码，由 encoder_bits 推导
        m_plus = m + 1
        s_derived = l / p                      # 由机械比例推出的 S（应 = 配置的 S）
        q_tc = self.twin_cat_q()               # TwinCAT 公式算出的 Q
        q_fw = u / l                           # 固件实际 Q = U / L
        kv_derived = q_fw * s * m_plus / (139.8101333333 * 60.0)
        scale_ok = abs(s - s_derived) < 1e-9
        q_ok = abs(q_tc - q_fw) < 1e-6
        return {
            "P": p, "U": u, "L": l, "M": m,
            "S": s, "S_derived": s_derived,
            "Q_twin_cat": q_tc, "Q_firmware": q_fw,
            "kv": self.kv, "kv_derived": kv_derived,
            "scale_ok": scale_ok, "q_ok": q_ok,
            "consistent": scale_ok and q_ok,
        }

    def describe(self) -> str:
        v = self.verify_twin_cat()
        return ("Units(P=%d,U=%d,L=%.4g,enc%dbit,S=%.2g,Kv=%.3g,gear=%.3g) Q=%.3f/%s"
                % (self.position_units_per_rev, self.velocity_raw_per_rps,
                   self.mm_per_motor_rev, self.encoder_bits, self.scale_factor,
                   self.kv, self.gear_ratio, v["Q_twin_cat"],
                   "OK" if v["consistent"] else "WARN"))

    @classmethod
    def from_config(cls, cfg: dict, scale: dict | None = None) -> "Units":
        u = dict(cfg.get("units", {}))
        if scale:                       # 每轴覆盖（config.json axes[i].scaling）
            u.update(scale)
        return cls(
            position_units_per_rev=int(u.get("position_units_per_rev", 10000)),
            velocity_raw_per_rps=int(u.get("velocity_raw_per_rps", 80)),
            nc_mm_per_rev=float(u.get("nc_mm_per_rev", 1.0)),
            nc_scale_mm_per_count=float(u.get("nc_scale_mm_per_count", 0.0001)),
            nc_encoder_sub_mask=int(u.get("nc_encoder_sub_mask", 1048575)),
            nc_drive_type=int(u.get("nc_drive_type", 16)),
            nc_encoder_type=int(u.get("nc_encoder_type", 19)),
            encoder_bits=int(u.get("encoder_bits", 20)),
            kv=float(u.get("kv", 1.0)),
            pos_scale=float(u.get("pos_scale", 1.0)),
            gear_ratio=float(u.get("gear_ratio", 1.0)),
        )


# --------------------------------------------------------------------------
# 轴状态
# --------------------------------------------------------------------------


@dataclass
class AxisStatus:
    axis_id: int
    name: str
    mode: str
    error: int
    pos_mm: float
    vel_mm_s: float
    set_pos_mm: float
    set_vel_mm_s: float
    timestamp: float
    error_text: str = ""

    def as_dict(self) -> dict:
        return asdict(self)

    @property
    def healthy(self) -> bool:
        return self.error == 0

    def brief(self) -> str:
        return ("%s A%d %-3s err=%-6s pos=%9.3f vel=%7.3f setV=%7.3f" %
                ("OK " if self.healthy else "ERR", self.axis_id, self.mode,
                 self.error, self.pos_mm, self.vel_mm_s, self.set_vel_mm_s))


# --------------------------------------------------------------------------
# 单轴命令封装
# --------------------------------------------------------------------------


class NcAxis:
    """一根 TwinCAT NC 轴。所有写操作集中在这里，便于审计。"""

    IG_STATE = 0x4100
    IG_FUNC = 0x4200
    IG_CYC = 0x4300

    OFF_ERROR = 0x01
    OFF_SET_POS = 0x0A
    OFF_SET_VEL = 0x0E
    OFF_ACT_POS = 0x10002
    OFF_ACT_VEL = 0x10005

    FUNC_ACK_ERROR = 0x01
    FUNC_STOP = 0x02
    FUNC_START = 0x20
    FUNC_DISABLE = 0x50
    FUNC_ACTIVATE = 0x51

    START_MODE_ABSOLUTE = 1
    START_MODE_POSITIVE = 3
    START_MODE_NEGATIVE = 4

    def __init__(self, transport: Transport, spec: dict, units: Units,
                 safety: dict, logger=None):
        self.tr = transport
        self.axis_id = int(spec["id"])
        self.name = str(spec.get("name", "A%d" % self.axis_id))
        self.mode = str(spec.get("mode", "CSV")).upper()
        self.cia402_mode = int(spec.get("cia402_mode",
                                       MODE_CSP if self.mode == "CSP" else MODE_CSV))
        self.units = units
        self.safety = safety
        self.log = logger or (lambda msg: None)
        self._ig_state = self.IG_STATE + self.axis_id
        self._ig_func = self.IG_FUNC + self.axis_id
        self._ig_cyc = self.IG_CYC + self.axis_id

    @property
    def is_csp(self) -> bool:
        return self.mode == "CSP"

    # ---- 底层读写 ---------------------------------------------------------

    def _read_u32(self, off: int) -> int:
        return struct.unpack("<I", self.tr.read(self._ig_state, off, 4))[0]

    def _read_f64(self, off: int) -> float:
        return struct.unpack("<d", self.tr.read(self._ig_state, off, 8))[0]

    def _cmd(self, off: int, payload: bytes = b"\x01") -> None:
        self.log("[A%d] WRITE IG=0x%X IO=0x%X data=%s" %
                 (self.axis_id, self._ig_func, off, payload.hex()))
        self.tr.write(self._ig_func, off, payload)

    # ---- 状态 -------------------------------------------------------------

    def status(self) -> AxisStatus:
        err = self._read_u32(self.OFF_ERROR)
        return AxisStatus(
            axis_id=self.axis_id,
            name=self.name,
            mode=self.mode,
            error=err,
            pos_mm=self._read_f64(self.OFF_ACT_POS),
            vel_mm_s=self._read_f64(self.OFF_ACT_VEL),
            set_pos_mm=self._read_f64(self.OFF_SET_POS),
            set_vel_mm_s=self._read_f64(self.OFF_SET_VEL),
            timestamp=time.time(),
            error_text=describe_nc_error(err),
        )

    # ---- 原子命令 ---------------------------------------------------------

    def ack_error(self) -> None:
        """复位 NC 轴错误（GUI 的 F8 / Acknowledge Error）。"""
        self._cmd(self.FUNC_ACK_ERROR, b"\x01")
        time.sleep(0.15)

    def enable(self) -> None:
        """三使能 + ActivateCompleteAxis，使 NC 刷新输出映像。"""
        for off in (0x02, 0x03, 0x04):
            self.log("[A%d] WRITE IG=0x%X IO=0x%X data=0100" %
                     (self.axis_id, self._ig_cyc, off))
            self.tr.write(self._ig_cyc, off, b"\x01\x00")
        self._cmd(self.FUNC_ACTIVATE, b"\x01")
        time.sleep(0.15)

    def stop(self) -> None:
        """受控减速。注意：不改写 0x60FF。"""
        self._cmd(self.FUNC_STOP, b"\x01")
        time.sleep(0.15)

    def disable(self) -> None:
        self._cmd(self.FUNC_DISABLE, b"\x01")
        time.sleep(0.15)

    def _start(self, mode: int, target_mm: float, vel_mm_s: float) -> None:
        """Start 命令：24 字节 = uint32 mode + uint32 0 + double target + double vel。"""
        payload = struct.pack("<IIdd", mode, 0, float(target_mm), float(vel_mm_s))
        self._cmd(self.FUNC_START, payload)

    def start_velocity(self, vel_mm_s: float, positive: bool = True) -> None:
        """CSV 连续速度。CSP 轴不应用此命令（实机会「接受但不动」）。"""
        if self.is_csp:
            raise ValueError("A%d 是 CSP 轴，不能用连续速度命令；请用 start_absolute()" %
                             self.axis_id)
        self._start(self.START_MODE_POSITIVE if positive else self.START_MODE_NEGATIVE,
                    0.0, abs(vel_mm_s))

    def start_absolute(self, target_mm: float, vel_mm_s: float) -> None:
        self._start(self.START_MODE_ABSOLUTE, target_mm, abs(vel_mm_s))

    def wait_stopped(self, timeout_s: float | None = None,
                     tol: float | None = None) -> bool:
        """轮询等轴停稳（连续两次 |vel| <= tol 才算停稳）。"""
        tol = float(self.safety.get("stopped_velocity_tol_mm_s", 0.05)) \
            if tol is None else tol
        timeout = float(self.safety.get("wait_stopped_timeout_s", 20.0)) \
            if timeout_s is None else timeout_s
        t0 = time.monotonic()
        stable = 0
        while time.monotonic() - t0 < timeout:
            time.sleep(0.2)
            try:
                v = abs(self._read_f64(self.OFF_ACT_VEL))
            except AdsError:
                return False
            if v <= tol:
                stable += 1
                if stable >= 2:
                    return True
            else:
                stable = 0
        self.log("[A%d] 等待停稳超时 (%.1fs)" % (self.axis_id, timeout))
        return False

    def zero_velocity(self) -> None:
        """把 0x60FF 刷成 0 —— 电机「真停」的唯一可靠动作。

        必须仍使能、且轴已停稳。CSP 轴跳过（见模块注释）。
        """
        if self.is_csp:
            self.log("[A%d] ZERO 跳过：CSP 轴绝对定位无实际运动且会阻塞后续命令" %
                     self.axis_id)
            return
        cur = self._read_f64(self.OFF_ACT_POS)
        dist = float(self.safety.get("zero_distance_mm", 1.0))
        slow = float(self.safety.get("zero_velocity_mm_s", 0.5))
        tgt = round(cur + dist, 6)
        self.log("[A%d] ZERO 零速定位 %.4f -> %.4f (vel=%.3f)" %
                 (self.axis_id, cur, tgt, slow))
        self.start_absolute(tgt, slow)
        self.wait_stopped()

    def shutdown(self) -> None:
        """安全收尾：Stop -> 等停稳 -> 零速定位 -> Disable。"""
        self.log("[A%d] SHUTDOWN 开始" % self.axis_id)
        self.stop()
        self.wait_stopped()
        self.zero_velocity()
        self.disable()
        self.log("[A%d] SHUTDOWN 完成" % self.axis_id)
