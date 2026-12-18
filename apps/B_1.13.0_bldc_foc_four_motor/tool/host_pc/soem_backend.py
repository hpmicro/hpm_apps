# -*- coding: utf-8 -*-
"""PC 直连 EtherCAT 主站后端（pysoem），完全不依赖 TwinCAT / HPM6800。

复用现有 ``Transport`` 契约（0x4100 / 0x4200 / 0x4300 虚拟索引组、mm / LREAL 单位），
底层把每个操作翻译成 pysoem 直接发 EtherCAT 帧 + CiA402 状态机。这样
``controller.py`` / ``cia402.py`` / GUI / CLI 全部零改动，只换最底层 Transport。

移植自 ``tool/ecat_master`` 的 C 主站逻辑，但**最终以从站固件 cia402appl.c 实测的 PDO 布局为准**（非标准 CiA402 12B 打包）：
  * 从站名 ECAT_FOE_CIA402_MOTOR_FOUR（VID=0x48504D，PID=0x9）；PDO 每轴实际 8 B（结构体 PACKED，i32 在偏移 2）；
  * 每轴 PDO 变体由从站模块配置固定（0x1602=csv / 0x1621=1=csp），**不含 modes 字段**；
  * RxPDO 8B：controlword(u16 @0) + target(i32 @2：CSV=target_velocity[0x60FF/0x68FF]，CSP=target_position[0x707A/0x787A]) + 2B pad；
  * TxPDO 8B：statusword(u16 @0) + actual_position(i32 @2) + 2B pad；CSV 轴 TxPDO **无速度字段**；
  * 轴 PDO 索引步进 0x10、AxisIndex = (PDO索引&0xF0)>>4（见 cia402appl.c APPL_*Mapping）；
  * **字节序**：固件对 PDO 字段做 SWAPWORD/SWAPDWORD → 线上为**大端(>)**，故 pack/unpack 用 '>'；SDO(CoE) UINT16 为**小端(<)**；
  * **状态机**：statusword 用固件 STATUSWORD_STATE_MASK=0x006F 解释；开机曾观测 FAULT(0x1208) + error 0xFF01（多为 PDO 未送达时的连锁，DC 接通后应消失）；
  * **DC：Sync0 = 10 ms，AssignActivate = 0x300**（`dc_sync(1, 10000000)` + `config_dc()`；AssignActivate 由 `config_dc()` 自动从从站 CoE 取得，
    ESI 中的 0x300 仅作校验参考；解析不到 ESI 时退回本文件常量）。从站输入 SM 同步类型=2(DC-Sync0)→固件 bDcSyncActive=TRUE→应用任务只在 Sync0 ISR 跑，故**必须**正确配置 10 ms DC；
  * **读 XML + 级联（完全通用）**：``connect()`` 加载从站 ESI（默认 ``tool/templates/TwinCAT/ESI/ECAT_FOE_CIA402_MOTOR_FOUR.xml``）自动取得 VID/PID、PDO 字节数与 DC 参数，
    替代硬编码常量；并扫描总线上**所有**匹配 ESI 的从站（支持多台 HPM 任意电机数从站菊花链级联）。
    **单台从站控制几台电机**、**级联了几台从站**全部由运行时 PDO 字节数（÷ ESI 每轴字节，兜底用 ESI ``<Slots>`` 数）推导，
    构造扁平轴空间（全局轴号跨从站连续编号），``controller.py``/``gui.py``/``cli.py`` 自动适配，无需改写即可驱动 M×K 轴。
  * 安全原则：WKC 不足 / 从站掉线 / 轴故障 → 清目标速度、置 error、请求 Disable。

**实测结论（2026-11-14 联调，已修正）**：主站可成功 config_init→config_map→SAFE_OP→config_dc→dc_sync(10ms)→OP（WKC=3=预期）。
此前"PDO 进不了对象字典"的根因是 **DC Sync0 周期错配为 1 ms（从站 ESI/工程要求 10 ms）** 导致 Sync0 锁不住，
从站固件应用任务（APPL_OutputMapping / 状态机）只在 Sync0 ISR 执行 → PDO 不被消费。改为 10 ms DC 后可正常驱动，与 TwinCAT 行为一致。
**级联**：多台从站时 ``config_init()`` 扫描全部从站、``dc_sync`` 对每台分别下发 Sync0，OP 分步对全部从站同时执行（WKC 按总轴数计）。

pysoem 仅在使用真实主站（connect）时才 import，因此本模块被 ``selftest`` 导入时
不会因未装 pysoem 而失败 —— 纯逻辑部分（AxisLogic / FourAxisStateMachine）不依赖 pysoem。

注意：
  * pysoem 走 Npcap raw socket，必须以**管理员权限**运行；
  * 运行前必须**关闭 TwinCAT**（释放以太网网卡与从站），否则 open() 会失败或被 TwinCAT 抢占；
  * 演示/调试级实时性：Windows 非实时，10 ms 周期有毫秒级抖动；DC Sync0 由 ESC 硬件生成、不依赖主站实时性，故足够驱动从站应用循环。硬实时闭环仍建议 Linux RT + IgH。
"""
from __future__ import annotations

import os
import struct
import threading
import time

from ads_backend import Transport, AdsError
from esi_parser import parse_esi
from cia402 import (
    Units,
    MODE_CSP,
    MODE_CSV,
    CW_SHUTDOWN,
    CW_SWITCH_ON,
    CW_ENABLE_OPERATION,
    CW_DISABLE_VOLTAGE,
    CW_QUICK_STOP,
    CW_FAULT_RESET,
)

# --------------------------------------------------------------------------
# 从站不变量（来自 ESI / cia402appl.c，主站侧组态必须匹配）
# --------------------------------------------------------------------------

SLAVE_VENDOR_ID = 0x0048504D
SLAVE_PRODUCT_CODE = 0x00000009
AXIS_COUNT = 4
PDO_AXIS_BYTES = 8  # 默认 8B；connect() 加载 ESI 后会按实际 PDO 字节数覆盖（cia402appl.c 实测布局）
PDO_PAD = b"\x00\x00"
# TwinCAT 工程（tool/templates/TwinCAT）实测：DC AssignActivate = 0x300（激活 Sync0+Sync1），
# Sync0 周期 = 10 ms（ESI 0x1C32[2] 读回 10,000,000 ns；.tsproj SafTask/SvbTask CycleTime=100000 = 10 ms）。
# 从站输入 SM 同步类型 = 2（DC-Sync0）→ 固件 bDcSyncActive=TRUE → 应用任务只在 Sync0 ISR 跑，
# 故主站必须正确配置 10 ms DC，否则 Sync0 锁不住、PDO 进不了对象字典。
DC_ASSIGN_ACTIVATE = 0x300
DC_SYNC0_NS = 10_000_000  # 10 ms（必须与从站一致；1 ms 会让 Sync0 锁不住）

# statusword 位（CiA402）
SW_READY_TO_SWITCH_ON = 0x0001
SW_SWITCHED_ON = 0x0002
SW_OPERATION_ENABLED = 0x0004
SW_FAULT = 0x0008

# NC 错误码占位（与 cia402.NC_ERROR_HINTS 对应）
NC_ERR_ECAT_INVALID = 0x4466  # 17510：EtherCAT IO 数据连续无效


# --------------------------------------------------------------------------
# ESI（EtherCAT Slave Information）解析：像 TwinCAT 导入设备描述一样读取 XML
# --------------------------------------------------------------------------

def load_esi(esi_path=None):
    """解析 HPM 四轴从站 ESI，返回设备列表；找不到/解析失败返回空列表。

    候选路径：① 显式 esi_path；② 本项目模板 ``tool/templates/TwinCAT/ESI/...``。
    解析结果用于替代硬编码常量（VID/PID、PDO 字节数、DC AssignActivate），
    使主站具备"读 XML 自动配置"能力；解析不到时退回硬编码默认值。
    """
    candidates = []
    if esi_path:
        candidates.append(esi_path)
    _here = os.path.dirname(os.path.abspath(__file__))
    candidates.append(os.path.join(_here, "..", "templates", "TwinCAT", "ESI",
                                   "ECAT_FOE_CIA402_MOTOR_FOUR.xml"))
    for c in candidates:
        try:
            devs = parse_esi(c)
        except Exception:
            devs = []
        if devs:
            return devs
    return []


# --------------------------------------------------------------------------
# PDO 打包 / 解包
# --------------------------------------------------------------------------

def pack_rx_pdo(controlword: int, target: int, axis_bytes: int | None = None) -> bytes:
    """RxPDO：controlword(u16 @0) + target(i32 @2，CSV=target_velocity / CSP=target_position) + pad 至每轴字节数。

    从站固件对 PDO 字段做了 SWAPWORD/SWAPDWORD（网络字节序），线上为**大端**，
    因此这里用 '>' 打包，否则固件会 SWAP 错位（已验证：小端时 controlword 0x0080 被读成 0x8000）。
    从站 PDO 变体 0x1601(csp)/0x1602(csv) 不含 modes 字段（模式由从站模块配置固定），
    每个轴尾部另有 pad（对象字典 0x0000 项），以保证每轴字节数恒定（本设备 8 B）。
    axis_bytes 缺省用模块级 PDO_AXIS_BYTES（已由 ESI 覆盖为该从站实际每轴字节数）。
    """
    ab = int(axis_bytes) if axis_bytes else PDO_AXIS_BYTES
    return struct.pack(">Hi", int(controlword) & 0xFFFF, int(target)) + b"\x00" * (ab - 6)


def unpack_tx_pdo(buf: bytes):
    """解 TxPDO 为 (statusword, actual_pos, actual_vel, modes_display)。

    从站固件对 PDO 字段做了 SWAPWORD/SWAPDWORD，线上为大端，故用 '>' 解包。
    真实从站 TxPDO（变体 0x1A01/0x1A02）只含 statusword(u16 @0) + actual_position(i32 @2)，
    速度/模式字段不在 PDO 中，这里实际速度/模式以 0 返回（CSV 轴经 PDO 读不到实际速度）。
    """
    sw = struct.unpack(">H", buf[0:2])[0]
    pos = struct.unpack(">i", buf[2:6])[0]
    return (sw, pos, 0, 0)


# --------------------------------------------------------------------------
# 纯逻辑单轴状态机（可离线自测，不依赖 pysoem / 硬件）
# --------------------------------------------------------------------------


class AxisLogic:
    """一根轴的 CiA402 状态机 + PDO 映像，纯逻辑，便于 selftest 验证。"""

    def __init__(self, axis_id: int, cia402_mode: int, units: Units,
                 axis_bytes: int = PDO_AXIS_BYTES):
        self.axis_id = int(axis_id)
        self.cia402_mode = int(cia402_mode)  # 8=CSP / 9=CSV
        self.units = units
        self.axis_bytes = int(axis_bytes)
        # 输出映像（主→从）
        self.controlword = CW_DISABLE_VOLTAGE  # 0x0000
        self.target_pos_mm = 0.0
        self.target_vel_mm_s = 0.0
        # 在线数据（status 读取）
        self.set_pos_mm = 0.0
        self.set_vel_mm_s = 0.0
        self.statusword = 0
        self.actual_pos_raw = 0
        self.actual_vel_raw = 0
        self.modes_display = 0
        self.error = 0
        self.fault = False
        self.enable_seq = 0  # 0=未使能 1=已发 Shutdown 2=已发 SwitchOn 3=已 OP

    # ---- 命令（来自 0x4200 / 0x4300 虚拟索引） --------------------------

    def enable(self) -> None:
        """三使能：启动使能序列（Shutdown → SwitchOn → EnableOperation）。"""
        self.enable_seq = 1
        self.controlword = CW_SHUTDOWN

    def disable(self) -> None:
        self.enable_seq = 0
        self.controlword = CW_DISABLE_VOLTAGE
        self.target_vel_mm_s = 0.0

    def ack_error(self) -> None:
        self.controlword |= CW_FAULT_RESET  # 0x0080 故障复位
        self.error = 0
        self.fault = False

    def stop(self) -> None:
        """受控减速：清目标速度（等效清 0x60FF），保持使能。"""
        self.target_vel_mm_s = 0.0

    def start(self, nc_mode: int, target_mm: float, vel_mm_s: float) -> None:
        """Start 命令（NC 语义）：mode 1=绝对定位, 3=连续正转, 4=连续反转。"""
        if nc_mode == 1:  # 绝对定位：位置环接管，速度给定为 0
            self.target_pos_mm = float(target_mm)
            self.set_pos_mm = float(target_mm)
            self.target_vel_mm_s = abs(float(vel_mm_s))
            self.set_vel_mm_s = abs(float(vel_mm_s))
        elif nc_mode in (3, 4):  # 连续速度
            self.target_vel_mm_s = abs(float(vel_mm_s)) if nc_mode == 3 else -abs(float(vel_mm_s))
            self.set_vel_mm_s = self.target_vel_mm_s
        else:
            raise AdsError(0x0703, "未知 Start mode=%d" % nc_mode)

    def on_fault(self) -> None:
        """WKC 不足 / 从站掉线：清速度、置 error、请求 Disable。"""
        self.fault = True
        self.error = NC_ERR_ECAT_INVALID
        self.target_vel_mm_s = 0.0
        self.enable_seq = 0
        self.controlword = CW_DISABLE_VOLTAGE

    # ---- 周期回调 --------------------------------------------------------

    def on_tx_pdo(self, sw: int, pos_raw: int, vel_raw: int, mode_disp: int) -> None:
        """每个 EtherCAT 周期收到 TxPDO 后调用，推进状态机并刷新实际值。"""
        self.statusword = sw
        self.actual_pos_raw = pos_raw
        self.actual_vel_raw = vel_raw
        self.modes_display = mode_disp

        # 推进使能序列：依据 statusword 位逐级发 controlword
        if self.enable_seq == 1 and (sw & SW_READY_TO_SWITCH_ON):
            self.controlword = CW_SWITCH_ON
            self.enable_seq = 2
        elif self.enable_seq == 2 and (sw & SW_SWITCHED_ON):
            self.controlword = CW_ENABLE_OPERATION
            self.enable_seq = 3
        elif self.enable_seq == 3:
            self.controlword = CW_ENABLE_OPERATION  # 保持 OP

        # 从站报故障：清速度、置 error
        if sw & SW_FAULT:
            self.fault = True
            self.error = self.error or NC_ERR_ECAT_INVALID
            self.target_vel_mm_s = 0.0

    def produce_rx_pdo(self) -> bytes:
        """生成本轴 8 B RxPDO：controlword + 目标（CSV=速度，CSP=位置）+ pad。

        从站 PDO 变体不含 modes 字段，模式由从站固件按模块配置固定，主站无需下发。
        """
        if self.cia402_mode == MODE_CSP:
            target = self.units.mm_to_raw_pos(self.target_pos_mm)
        else:  # CSV（默认）
            target = self.units.mmps_to_raw_vel(self.target_vel_mm_s)
        return pack_rx_pdo(self.controlword, target, self.axis_bytes)

    # ---- 在线数据读取（0x4100 虚拟索引） --------------------------------

    def read_state(self, off: int, size: int) -> bytes:
        if off == 0x01 and size == 4:
            return struct.pack("<I", self.error)
        if off == 0x0A and size == 8:
            return struct.pack("<d", self.set_pos_mm)
        if off == 0x0E and size == 8:
            return struct.pack("<d", self.set_vel_mm_s)
        if off == 0x10002 and size == 8:
            return struct.pack("<d", self.units.raw_pos_to_mm(self.actual_pos_raw))
        if off == 0x10005 and size == 8:
            return struct.pack("<d", self.units.raw_vel_to_mmps(self.actual_vel_raw))
        raise AdsError(0x0702, "soem 在线数据 IO=0x%X size=%d 未知" % (off, size))


class FourAxisStateMachine:
    """四轴逻辑容器（仅用于自测 / 逻辑复用）。"""

    def __init__(self, axis_modes=None, units: Units | None = None, axis_count: int = AXIS_COUNT):
        self.units = units or Units()
        modes = axis_modes or [MODE_CSP] * axis_count
        self.axes = [AxisLogic(i + 1, modes[i], self.units) for i in range(axis_count)]

    def axis(self, axis_id: int) -> AxisLogic:
        return self.axes[axis_id - 1]


# --------------------------------------------------------------------------
# pysoem 主站 Transport
# --------------------------------------------------------------------------


class _SoemMasterState:
    """兼容 ``master_backend.MasterTransport.master_state`` 的形状，供 CLI probe 复用。"""

    def __init__(self, state, slave_count, wkc_actual, wkc_expected,
                 al_status, error_flags=0, cycle_count=0):
        self.state = state
        self.slave_count = slave_count
        self.wkc_actual = wkc_actual
        self.wkc_expected = wkc_expected
        self.al_status = al_status
        self.error_flags = error_flags
        self.cycle_count = cycle_count

    @property
    def op(self) -> bool:
        return self.state == 4


class SoemTransport(Transport):
    """PC 直接当 EtherCAT 主站（pysoem）。不依赖 TwinCAT / HPM6800。"""

    is_sim = False
    description = "SOEM PC 主站 (pysoem)"

    def __init__(self, ifname: str | None = None, axis_modes=None,
                 units: Units | None = None, axis_count: int = AXIS_COUNT,
                 cycle_us: int = 10000, vendor_id: int = SLAVE_VENDOR_ID,
                 product_code: int = SLAVE_PRODUCT_CODE,
                 esi_path: str | None = None, dc_sync0_ns: int | None = None,
                 axis_scales: list | None = None):
        self._ifname = ifname
        self._units = units or Units()
        # 每轴 Units 覆盖（按全局轴号，来自 config.json axes[i].scaling）；为空则全部用全局
        self._axis_scales = list(axis_scales) if axis_scales else None
        self._cycle_s = cycle_us / 1e6
        self._axis_modes_cfg = list(axis_modes) if axis_modes else None
        self._lock = threading.RLock()
        self._master = None
        self._running = False
        self._thread = None
        self._iface = ""
        self.last_wkc = 0
        self.expected_wkc = 0
        # 级联从站表：每个元素 {slave, slave_idx, axes, out_b, in_b, start}
        self._devices = []
        self._axes = []          # 扁平轴空间（跨所有级联从站，全局轴号 g=0..total-1）
        self._axis_count = 0

        # ---- 读取 ESI（像 TwinCAT 导入设备描述）----
        global PDO_AXIS_BYTES
        devs = load_esi(esi_path)
        self._esi = devs
        # 按 (VID,PID) 建立 ESI 模板查找表：级联不同设备类型时各取各的 PDO/每轴字节
        self._esi_by_vidpid = {(d.vendor_id, d.product_code): d for d in devs}
        dev = devs[0] if devs else None
        if dev and dev.rx.axis_bytes:
            PDO_AXIS_BYTES = dev.rx.axis_bytes
        self._pdo_bytes = PDO_AXIS_BYTES
        self._vendor = vendor_id if vendor_id is not None else (
            dev.vendor_id if dev else SLAVE_VENDOR_ID)
        self._product = product_code if product_code is not None else (
            dev.product_code if dev else SLAVE_PRODUCT_CODE)
        self._dc_assign = (dev.dc_assign_activate
                           if (dev and dev.dc_assign_activate) else DC_ASSIGN_ACTIVATE)
        self._dc_sync0_ns = int(dc_sync0_ns) if dc_sync0_ns else DC_SYNC0_NS
        # 默认每轴字节（来自 ESI 首设备）/ 默认单台电机数（ESI <Slots> 数，级联通用化依据）
        self._esi_slot_count = dev.slot_count if (dev and dev.slot_count) else 0
        if dev:
            print("[soem] ESI 已加载：%s VID=0x%X PID=0x%X PDO=%dB DC=0x%X 单台电机数=%s" %
                  (dev.name, self._vendor, self._product, self._pdo_bytes,
                   self._dc_assign, self._esi_slot_count or "默认4"))

        # 与 ads/sim 后端一致：实例创建即连接（cli/gui 不单独调 connect）
        self.connect()

    # ---- 连接 / 扫描 / DC / OP ------------------------------------------

    def connect(self) -> None:
        import pysoem  # 仅在真实使用时才依赖

        ifname = self._resolve_ifname()
        self._iface = ifname

        m = pysoem.Master()
        try:
            m.open(ifname)
        except Exception as e:  # 权限 / 网卡被占用（如 TwinCAT 未关）
            raise RuntimeError(
                "无法打开网卡 %s：%s。请确认：①以管理员权限运行；②已关闭 TwinCAT 释放网卡。"
                % (ifname, e))
        m.config_init()
        if len(m.slaves) == 0:
            m.close()
            raise RuntimeError("未发现任何 EtherCAT 从站——检查网线/从站供电；"
                               "若 TwinCAT 仍在运行，请先关闭以释放网卡"
                               "（本机 open 可能成功但发现 0 从站）")

        # 级联：扫描总线上所有匹配 ESI 的从站（可有多台 HPM 四轴菊花链，
        # 也可混插不同 ESI 设备类型——按 (VID,PID) 取各自 ESI 模板）。
        matched = []
        for si, sl in enumerate(m.slaves):
            if sl.man == self._vendor and sl.id == self._product:
                matched.append((si, sl))
        if not matched:
            m.close()
            raise RuntimeError(
                "总线上未发现匹配 ESI 的从站（VID=0x%X PID=0x%X）。请核对：①从站已上电；"
                "②ESI 的 ProductCode 与固件一致（当前 0x%X）；③TwinCAT 已关闭。"
                % (self._vendor, self._product, self._product))

        # 必须等 config_map 之后，sl.output / sl.input 才是真实映射字节数
        m.config_map()

        # 通用轴数推导（与 XML + 实际连接无关）：
        #   轴数 = 该从站实际 PDO 字节数 ÷ 每轴字节数（来自 ESI RxPdo 模板）
        #   每轴字节数 / 轴数兜底用 ESI <Slots> 数，再不行退回默认 4 轴/台。
        devices = []
        for si, sl in matched:
            ed = self._esi_by_vidpid.get((sl.man, sl.id), None)
            per_axis = (ed.rx.axis_bytes if (ed and ed.rx.axis_bytes) else 0) or self._pdo_bytes
            slot_n = ed.slot_count if (ed and ed.slot_count) else 0
            out_b = len(sl.output)
            in_b = len(sl.input)
            n = (out_b // per_axis) if (out_b and per_axis) else 0
            if n <= 0 and slot_n:
                n = slot_n
            if n <= 0:
                n = AXIS_COUNT
            devices.append({"slave": sl, "slave_idx": si, "axes": n,
                            "out_b": out_b, "in_b": in_b, "per_axis": per_axis})
        self._devices = devices

        # 扁平轴空间：全局轴号 g = 跨所有级联从站依次编号（0..total-1）
        total = sum(d["axes"] for d in devices)
        self._axis_count = total
        modes = list(self._axis_modes_cfg) if self._axis_modes_cfg else []
        while len(modes) < total:
            modes.append(MODE_CSP)  # 配置不足时以 CSP 补齐，避免越界
        self._axis_modes = modes
        if self._axis_modes_cfg and len(self._axis_modes_cfg) != total:
            import sys as _sys
            print("[soem] 警告：config.json 的 axes 数(%d) 与总线实际轴数(%d) 不一致，"
                  "多余轴以默认 CSP 模式补齐" % (len(self._axis_modes_cfg), total),
                  file=_sys.stderr)
        self._axes = []
        g = 0
        for d in devices:
            d["start"] = g
            for _a in range(d["axes"]):
                scale = self._axis_scales[g] if (self._axis_scales
                                                 and g < len(self._axis_scales)) else None
                ax_units = self._units.with_overrides(scale)
                self._axes.append(
                    AxisLogic(g + 1, modes[g], ax_units, axis_bytes=d["per_axis"]))
                g += 1
        # 配置 DC：整网统一（参考时钟=首台；每台从站都设 Sync0=10ms）
        try:
            m.config_dc()
            for d in devices:
                d["slave"].dc_sync(1, self._dc_sync0_ns)
        except Exception as e:  # DC 不可用时应用任务不会跑，明确报错比静默吞掉更有用
            import sys as _sys
            print("[soem] DC 配置失败（应用任务将不执行，电机不会动）: %s" % e, file=_sys.stderr)

        # 进入 OP 必须分步：PRE_OP -> SAFE_OP -> OP（所有从站同时）
        for d in devices:
            d["slave"].state = pysoem.SAFEOP_STATE
        m.write_state()
        m.state_check(pysoem.SAFEOP_STATE, timeout=50000)

        # 进入 OP（在 SAFE_OP 之后）
        for d in devices:
            d["slave"].state = pysoem.OP_STATE
        m.write_state()
        chk = m.state_check(pysoem.OP_STATE, timeout=50000)
        if any(d["slave"].state != pysoem.OP_STATE for d in devices):
            m.close()
            bad = [d["slave_idx"] for d in devices if d["slave"].state != pysoem.OP_STATE]
            raise RuntimeError(
                "从站未能进入 OP（失败从站索引=%s，state_check=%s）。请检查：①从站供电/网线；"
                "②固件是否要求 DC Sync0（非实时主站可能无法锁定）；③TwinCAT 是否已完全关闭。"
                % (bad, chk))

        self._master = m
        self._running = True
        self._thread = threading.Thread(target=self._cycle, daemon=True)
        self._thread.start()

    def _resolve_ifname(self) -> str:
        if self._ifname:
            return self._ifname
        import pysoem
        for a in pysoem.find_adapters():
            desc = a.desc
            if isinstance(desc, bytes):
                desc = desc.decode("ascii", "ignore")
            if "Realtek" in desc or "Ethernet" in desc:
                return a.name
        raise RuntimeError("未自动找到 Realtek/Ethernet 网卡；请用 --ifname 指定 Npcap 格式名")

    def _cycle(self) -> None:
        m = self._master
        self.last_wkc = 0
        self.expected_wkc = 0
        while self._running:
            with self._lock:
                # 逐从站组装 output 帧（每台从站一段连续 IOmap，按各自每轴字节数切片）
                for d in self._devices:
                    out = bytearray(d["out_b"])
                    ab = d["per_axis"]
                    for a in range(d["axes"]):
                        g = d["start"] + a
                        out[a * ab:(a + 1) * ab] = self._axes[g].produce_rx_pdo()
                    d["slave"].output = bytes(out)
            m.send_processdata()
            wkc = m.receive_processdata(2000)
            with self._lock:
                self.last_wkc = wkc
                self.expected_wkc = m.expected_wkc
                # 逐从站解析 input 帧
                for d in self._devices:
                    sl = d["slave"]
                    tx = sl.input
                    if sl.is_lost or wkc < m.expected_wkc:
                        for a in range(d["axes"]):
                            self._axes[d["start"] + a].on_fault()
                    else:
                        for a in range(d["axes"]):
                            g = d["start"] + a
                            ab = d["per_axis"]
                            buf = tx[a * ab:(a + 1) * ab]
                            if len(buf) == ab:
                                sw, pos, vel, md = unpack_tx_pdo(buf)
                                self._axes[g].on_tx_pdo(sw, pos, vel, md)
            time.sleep(self._cycle_s)

    # ---- Transport 契约 --------------------------------------------------

    def read(self, index_group: int, index_offset: int, size: int) -> bytes:
        with self._lock:
            if not (0x4100 < index_group <= 0x4100 + self._axis_count + 8):
                raise AdsError(0x0701, "soem 在线数据 IG 越界")
            ax = self._axes[index_group - 0x4100 - 1]
            return ax.read_state(index_offset, size)

    def write(self, index_group: int, index_offset: int, data: bytes) -> None:
        with self._lock:
            # 0x4300 + id：三使能
            if 0x4300 < index_group <= 0x4300 + self._axis_count + 8:
                ax = self._axes[index_group - 0x4300 - 1]
                if index_offset in (0x02, 0x03, 0x04):
                    ax.enable()
                return
            # 0x4200 + id：函数命令
            if not (0x4200 < index_group <= 0x4200 + self._axis_count + 8):
                raise AdsError(0x0701, "soem 函数 IG 越界")
            ax = self._axes[index_group - 0x4200 - 1]
            raw = bytes(data)
            if index_offset == 0x01:
                ax.ack_error()
            elif index_offset == 0x02:
                ax.stop()
            elif index_offset == 0x50:
                ax.disable()
            elif index_offset == 0x51:
                pass  # ActivateCompleteAxis：NC 专用，pysoem 直连无对应动作
            elif index_offset == 0x20:
                if len(raw) != 24:
                    raise AdsError(0x0703, "Start 载荷必须 24 字节")
                mode, _res, target, vel = struct.unpack("<IIdd", raw)
                ax.start(mode, target, vel)
            else:
                raise AdsError(0x0702, "soem 函数 IO=0x%X 未知" % index_offset)

    # ---- 兼容 probe 的状态视图 ------------------------------------------

    @property
    def axis_count(self) -> int:
        """总线实际轴数（跨所有级联从站）。controller 据此自动建轴，不再依赖 config.json。"""
        return self._axis_count

    def set_axis_units(self, g: int, units: "Units") -> None:
        """运行时更新某轴（全局索引 g，0 基）的换算参数；GUI「应用」按钮通过 controller 调用。"""
        if 0 <= g < len(self._axes):
            self._axes[g].units = units

    def axis_specs(self) -> list:
        """返回供 controller 构建 NcAxis 的 spec 列表（id/name/mode/cia402_mode）。

        轴数与模式**完全由 XML(ESI) + 从站连接决定**：轴号跨级联从站连续编号，
        模式来自 ESI 默认（CSP）或 config.json 的 axes 提示（若存在），与总线实际一致。
        """
        specs = []
        for g in range(self._axis_count):
            m = self._axis_modes[g] if g < len(self._axis_modes) else MODE_CSP
            specs.append({
                "id": g + 1,
                "name": "A%d" % (g + 1),
                "mode": "CSP" if m == MODE_CSP else "CSV",
                "cia402_mode": m,
                "motor": "auto%d" % (g + 1),
            })
        return specs

    @property
    def master_state(self) -> "_SoemMasterState":
        import pysoem
        m = self._master
        if m is None or len(self._devices) == 0:
            return _SoemMasterState(0, 0, 0, 0, 0)
        # 所有级联从站均进 OP 才视为 OP（否则 SAFEOP=2）
        all_op = all(d["slave"].state == pysoem.OP_STATE for d in self._devices)
        st = 4 if all_op else 2
        al = self._devices[0]["slave"].al_status
        return _SoemMasterState(st, len(self._devices), self.last_wkc,
                               self.expected_wkc, al)

    # ---- 生命周期 --------------------------------------------------------

    def close(self) -> None:
        self._running = False
        if self._thread is not None:
            self._thread.join(timeout=2)
            self._thread = None
        if self._master is not None:
            try:
                self._master.close()
            except Exception:
                pass
            self._master = None

    def local_address(self) -> str:
        return self._iface or "SOEM"
