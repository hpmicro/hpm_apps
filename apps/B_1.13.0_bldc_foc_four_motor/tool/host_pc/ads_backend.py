# -*- coding: utf-8 -*-
"""通信后端：TwinCAT ADS 真机 + 离线模拟。

真机后端用 ctypes 直接调用本机 ``TcAdsDll.dll``，不需要 pyads / pythonnet
等任何第三方包。模拟后端复刻 TwinCAT NC 轴在 ADS 侧的读写语义，用于
离线自测、界面演示和命令序列验证。

索引组（与 C:\\work\\nc_axis_run.ps1 / stress12\\monitor.ps1 一致）：
    0x4100 + id   在线数据，只读
    0x4200 + id   函数命令，写 1 字节或 24 字节 Start 载荷
    0x4300 + id   循环过程数据 / 三使能，写 2 字节
在线数据偏移：
    0x00001 UDINT error
    0x0000A LREAL setPosition   (mm)
    0x0000E LREAL setVelocity   (mm/s)
    0x10002 LREAL actualPosition(mm)
    0x10005 LREAL actualVelocity(mm/s)
函数命令偏移：
    0x01 AckError   0x02 Stop   0x20 Start   0x50 Disable
    0x51 ActivateCompleteAxis
Start 载荷 24 字节：uint32 mode + uint32 reserved + double target + double vel
    mode 1 = 绝对定位, 3 = 连续正转, 4 = 连续负转
"""
from __future__ import annotations

import ctypes
import os
import struct
import threading
import time

# --------------------------------------------------------------------------
# AMS 地址结构
# --------------------------------------------------------------------------


class AmsNetId(ctypes.Structure):
    _fields_ = [("b", ctypes.c_ubyte * 6)]


class AmsAddr(ctypes.Structure):
    _fields_ = [("netId", AmsNetId), ("port", ctypes.c_ushort)]


class AdsError(RuntimeError):
    """ADS 返回非零错误码。"""

    def __init__(self, code: int, what: str):
        self.code = int(code) & 0xFFFFFFFF
        super().__init__("ADS 错误 0x%08X (%d)，操作：%s" % (self.code, code, what))


class Transport:
    """后端统一接口。新增 SOEM / MCU 主站后端时实现同样四个方法即可。"""

    is_sim = False
    description = "base"

    def read(self, index_group: int, index_offset: int, size: int) -> bytes:
        raise NotImplementedError

    def write(self, index_group: int, index_offset: int, data: bytes) -> None:
        raise NotImplementedError

    def close(self) -> None:
        raise NotImplementedError

    def local_address(self) -> str:
        return ""


# --------------------------------------------------------------------------
# 真机 ADS 后端
# --------------------------------------------------------------------------


class AdsTransport(Transport):
    description = "TwinCAT ADS (TcAdsDll)"

    DEFAULT_DLLS = (
        r"C:\TwinCAT\AdsApi\TcAdsDll\x64\TcAdsDll.dll",
        r"C:\TwinCAT\AdsApi\TcAdsDll\TcAdsDll.dll",
        "TcAdsDll.dll",
    )

    def __init__(self, net_id: str, port: int = 500,
                 dll_path: str | None = None, timeout_ms: int = 1500):
        path = dll_path or next((p for p in self.DEFAULT_DLLS if os.path.isfile(p)),
                                self.DEFAULT_DLLS[0])
        if not os.path.isfile(path) and path != "TcAdsDll.dll":
            raise FileNotFoundError("找不到 TcAdsDll.dll：%s" % path)

        self._lib = ctypes.WinDLL(path)
        lib = self._lib
        lib.AdsPortOpen.restype = ctypes.c_long
        lib.AdsPortClose.restype = ctypes.c_long
        lib.AdsGetLocalAddress.argtypes = [ctypes.POINTER(AmsAddr)]
        lib.AdsGetLocalAddress.restype = ctypes.c_long
        lib.AdsGetDllVersion.restype = ctypes.c_long
        lib.AdsSyncSetTimeout.argtypes = [ctypes.c_long]
        lib.AdsSyncSetTimeout.restype = ctypes.c_long
        lib.AdsSyncReadReq.argtypes = [ctypes.POINTER(AmsAddr), ctypes.c_ulong,
                                       ctypes.c_ulong, ctypes.c_ulong, ctypes.c_void_p]
        lib.AdsSyncReadReq.restype = ctypes.c_long
        lib.AdsSyncWriteReq.argtypes = [ctypes.POINTER(AmsAddr), ctypes.c_ulong,
                                        ctypes.c_ulong, ctypes.c_ulong, ctypes.c_void_p]
        lib.AdsSyncWriteReq.restype = ctypes.c_long

        parts = net_id.split(".")
        if len(parts) != 6:
            raise ValueError("AMS NetId 必须是 6 段，例如 192.168.11.57.1.1")
        self._addr = AmsAddr()
        self._addr.netId.b[:] = [int(x) for x in parts]
        self._addr.port = int(port)

        self._port = lib.AdsPortOpen()
        if self._port <= 0:
            raise AdsError(self._port, "AdsPortOpen")
        lib.AdsSyncSetTimeout(int(timeout_ms))

        local = AmsAddr()
        lib.AdsGetLocalAddress(ctypes.byref(local))
        self._local = ".".join(str(x) for x in local.netId.b)

    def local_address(self) -> str:
        return self._local

    def read(self, index_group: int, index_offset: int, size: int) -> bytes:
        buf = ctypes.create_string_buffer(size)
        rc = self._lib.AdsSyncReadReq(
            ctypes.byref(self._addr), index_group, index_offset, size, buf)
        if rc != 0:
            raise AdsError(rc, "read IG=0x%X IO=0x%X" % (index_group, index_offset))
        return buf.raw[:size]

    def write(self, index_group: int, index_offset: int, data: bytes) -> None:
        raw = bytes(data)
        buf = (ctypes.c_ubyte * len(raw)).from_buffer_copy(raw)
        rc = self._lib.AdsSyncWriteReq(
            ctypes.byref(self._addr), index_group, index_offset,
            len(raw), ctypes.cast(buf, ctypes.c_void_p))
        if rc != 0:
            raise AdsError(rc, "write IG=0x%X IO=0x%X" % (index_group, index_offset))

    def close(self) -> None:
        if getattr(self, "_port", 0) > 0:
            self._lib.AdsPortClose()
            self._port = 0


# --------------------------------------------------------------------------
# 离线模拟后端
# --------------------------------------------------------------------------


class _SimAxis:
    """一根 NC 轴的简化物理模型。"""

    def __init__(self, axis_id: int, mode: str, initial_error: int = 0,
                 initial_pos: float = 0.0):
        self.axis_id = axis_id
        self.mode = mode  # CSV / CSP
        self.error = initial_error
        self.pos = float(initial_pos)
        self.vel = 0.0
        self.set_pos = float(initial_pos)
        self.set_vel = 0.0
        self.enabled = False
        self.target: float | None = None
        self.t = 0.0
        self.last_tick = time.monotonic()
        self.command_log: list[str] = []

    def advance(self, now: float) -> None:
        dt = max(0.0, min(0.5, now - self.last_tick))
        self.last_tick = now
        if dt == 0.0:
            return
        self.t += dt

        if (not self.enabled) or self.error != 0:
            # 去使能或故障：速度快速归零，设定速度保留（复刻 NC 行为）
            self.vel *= max(0.0, 1.0 - dt / 0.05)
            if abs(self.vel) < 1e-6:
                self.vel = 0.0
            self.target = None
            return

        if self.target is not None:
            # 绝对定位：位置环接管，0x60FF 等效为 0
            self.set_vel = 0.0
            remain = self.target - self.pos
            step_speed = min(abs(self._target_speed), max(0.0, abs(remain) / dt)) \
                if dt > 0 else 0.0
            direction = 1.0 if remain >= 0 else -1.0
            step = direction * step_speed * dt
            if abs(step) >= abs(remain):
                self.pos = self.target
                self.vel = 0.0
                self.target = None
            else:
                self.pos += step
                self.vel = direction * step_speed
        else:
            # 连续速度：一阶滞后模拟受控加减速
            tau = 0.08
            self.vel += (self.set_vel - self.vel) * min(1.0, dt / tau)
            self.pos += self.vel * dt
        self.set_pos = self.pos

    _target_speed = 0.5


class SimTransport(Transport):
    """无需 TwinCAT、无需硬件的模拟后端。

    刻意复刻了几条实机踩过的坑：
      * Stop 只减速、不清 setVelocity（0x60FF 残留）；
      * 只有定位命令（mode=1）才会把 setVelocity 刷成 0；
      * CSP 轴对连续速度命令（mode=3/4）「接受但不动」；
      * 轴有 error 时运动命令不生效。
    """

    is_sim = True
    description = "离线模拟 (SIM)"

    def __init__(self, axes=None, initial_error: int = 0, initial_pos: float = 0.0):
        specs = axes or [(1, "CSV"), (2, "CSV"), (3, "CSP"), (4, "CSP")]
        self._axes: dict[int, _SimAxis] = {}
        for aid, mode in specs:
            self._axes[int(aid)] = _SimAxis(int(aid), str(mode),
                                            initial_error, initial_pos)
        self._lock = threading.RLock()
        self.command_log: list[str] = []

    def axes(self):
        return self._axes

    def _axis(self, axis_id: int) -> _SimAxis:
        try:
            return self._axes[axis_id]
        except KeyError:
            raise AdsError(0x0700 + axis_id, "模拟轴 %d 不存在" % axis_id)

    def _tick_all(self) -> None:
        now = time.monotonic()
        for ax in self._axes.values():
            ax.advance(now)

    def read(self, index_group: int, index_offset: int, size: int) -> bytes:
        with self._lock:
            self._tick_all()
            if not (0x4100 < index_group <= 0x4100 + len(self._axes) + 8):
                raise AdsError(0x0701, "模拟在线数据 IG 越界")
            ax = self._axis(index_group - 0x4100)
            if index_offset == 0x01 and size == 4:
                return struct.pack("<I", ax.error)
            if index_offset == 0x0A and size == 8:
                return struct.pack("<d", ax.set_pos)
            if index_offset == 0x0E and size == 8:
                return struct.pack("<d", ax.set_vel)
            if index_offset == 0x10002 and size == 8:
                return struct.pack("<d", ax.pos)
            if index_offset == 0x10005 and size == 8:
                return struct.pack("<d", ax.vel)
            raise AdsError(0x0702, "模拟在线数据 IO=0x%X size=%d 未知" %
                           (index_offset, size))

    def write(self, index_group: int, index_offset: int, data: bytes) -> None:
        with self._lock:
            self._tick_all()
            raw = bytes(data)
            if 0x4300 < index_group <= 0x4300 + len(self._axes) + 8:
                ax = self._axis(index_group - 0x4300)
                if index_offset in (0x02, 0x03, 0x04):
                    ax.enabled = True
                    ax.command_log.append("enable offset 0x%X" % index_offset)
                    return
                raise AdsError(0x0702, "模拟循环数据 IO 未知")

            if not (0x4200 < index_group <= 0x4200 + len(self._axes) + 8):
                raise AdsError(0x0701, "模拟函数 IG 越界")
            ax = self._axis(index_group - 0x4200)
            tag = "axis%d off=0x%X len=%d" % (ax.axis_id, index_offset, len(raw))
            self.command_log.append(tag)
            ax.command_log.append(tag)

            if index_offset == 0x01:  # AckError
                ax.error = 0
                return
            if index_offset == 0x02:  # Stop：只减速，不清 setVelocity
                ax.vel = 0.0
                ax.target = None
                return
            if index_offset == 0x50:  # Disable
                ax.enabled = False
                ax.vel = 0.0
                ax.target = None
                return
            if index_offset == 0x51:  # ActivateCompleteAxis
                return
            if index_offset == 0x20:  # Start
                if len(raw) != 24:
                    raise AdsError(0x0703, "Start 载荷必须 24 字节")
                mode, _reserved, target, vel = struct.unpack("<IIdd", raw)
                if ax.error != 0 or not ax.enabled:
                    # NC 在有错误 / 未使能时不刷新输出映像
                    return
                if mode == 1:
                    ax.target = target
                    ax._target_speed = abs(vel)
                    ax.set_vel = 0.0
                elif mode in (3, 4):
                    if ax.mode == "CSP":
                        # 实测：CSP 轴收到速度命令「接受但不动」
                        return
                    ax.set_vel = vel if mode == 3 else -vel
                    ax.target = None
                else:
                    raise AdsError(0x0703, "未知 Start mode=%d" % mode)
                return
            raise AdsError(0x0702, "模拟函数 IO=0x%X 未知" % index_offset)

    def close(self) -> None:
        self._axes.clear()

    def local_address(self) -> str:
        return "SIM-LOCAL"
