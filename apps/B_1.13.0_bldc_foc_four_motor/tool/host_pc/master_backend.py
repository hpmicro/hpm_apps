# -*- coding: utf-8 -*-
"""去 TwinCAT 的主站后端：PC 上位机 <-> MCU CherryECAT 主站。

与 ``ads_backend.Transport`` 完全同接口（read / write / close / local_address），
所以 controller.py、cia402.py、GUI、CLI 一行都不用改：把 TwinCAT NC 轴的
命令语义翻译成 ``tool/ecat_master/protocol.md`` 里的二进制帧即可。

三种链路：
    serial  一路空闲 UART（默认，Win32 API 直调，零第三方包）
    udp     若主控板有第二路网口
    sim     内存模拟主站，无硬件也能跑通协议与状态机

协议权威定义见 tool/ecat_master/protocol.md，本文件与其逐字节一致。
"""
from __future__ import annotations

import ctypes
import os
import queue
import socket
import struct
import threading
import time
from dataclasses import dataclass, field

from ads_backend import AdsError, Transport
from cia402 import Units

# --------------------------------------------------------------------------
# 协议常量
# --------------------------------------------------------------------------
MAGIC = 0x4D48
VERSION = 1
HEAD = struct.Struct("<HBBHH")   # magic, ver, cmd, seq, len = 8 B
MAX_PAYLOAD = 256
FRAME_OVERHEAD = HEAD.size + 2

CMD_PING = 0x01
CMD_GET_STATUS = 0x02
CMD_ACK_ERROR = 0x03
CMD_ENABLE = 0x04
CMD_DISABLE = 0x05
CMD_STOP_ALL = 0x06
CMD_SET_TARGET = 0x07
CMD_SET_MODE = 0x08

RSP_ACK = 0x81
RSP_STATUS = 0x82
RSP_NACK = 0xFF

STATE_IDLE, STATE_SCANNING, STATE_PREOP, STATE_SAFEOP, STATE_OP, STATE_FAULT = range(6)

ERR_NO_SLAVE = 0x01
ERR_WKC = 0x02
ERR_AL_STATUS = 0x04
ERR_LINK_DOWN = 0x08
ERR_WATCHDOG = 0x10
ERR_AXIS_FAULT = 0x20

MODE_CSP = 8
MODE_CSV = 9

STATUS_HEAD = struct.Struct("<BBHHHIII")     # 20 B
AXIS_STATUS = struct.Struct("<HbbiiiiHH")    # 24 B
SET_TARGET = struct.Struct("<BB4i4i")        # 34 B
START_PAYLOAD = struct.Struct("<IIdd")       # 24 B，TwinCAT NC Start 载荷
STATUS_SIZE = STATUS_HEAD.size + 4 * AXIS_STATUS.size   # 116

NACK_TEXT = {
    0x0001: "CRC 错误",
    0x0002: "帧格式错误",
    0x0003: "未知命令",
    0x0004: "payload 长度错误",
    0x0005: "主站不在 OP 状态",
    0x0006: "主站忙",
}


def host_crc16(data: bytes) -> int:
    """CRC-16/CCITT-FALSE，与 C 侧 host_crc16() 一致。"""
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def pack_frame(cmd: int, payload: bytes = b"", seq: int = 0) -> bytes:
    if len(payload) > MAX_PAYLOAD:
        raise ValueError("payload 超过 %d 字节" % MAX_PAYLOAD)
    body = HEAD.pack(MAGIC, VERSION, cmd, seq & 0xFFFF, len(payload)) + payload
    return body + struct.pack("<H", host_crc16(body))


class FrameError(ValueError):
    pass


def parse_frame(data: bytes) -> tuple[int, int, bytes]:
    """校验并返回 (cmd, seq, payload)。data 必须是一个完整帧。"""
    if len(data) < FRAME_OVERHEAD:
        raise FrameError("帧过短")
    magic, ver, cmd, seq, length = HEAD.unpack_from(data, 0)
    if magic != MAGIC:
        raise FrameError("magic 不符 0x%04X" % magic)
    if ver != VERSION:
        raise FrameError("协议版本不符 %d" % ver)
    if len(data) != FRAME_OVERHEAD + length:
        raise FrameError("长度不符 len=%d 实际=%d" % (length, len(data)))
    got = struct.unpack_from("<H", data, HEAD.size + length)[0]
    if got != host_crc16(data[:-2]):
        raise FrameError("CRC 不符")
    return cmd, seq, data[HEAD.size:HEAD.size + length]


@dataclass
class AxisView:
    statusword: int = 0
    mode_display: int = 0
    flags: int = 0
    actual_pos: int = 0
    actual_vel: int = 0
    target_pos: int = 0
    target_vel: int = 0
    error_code: int = 0


@dataclass
class MasterView:
    state: int = STATE_IDLE
    slave_count: int = 0
    wkc_expected: int = 0
    wkc_actual: int = 0
    cycle_count: int = 0
    al_status: int = 0
    error_flags: int = 0
    axes: list = field(default_factory=lambda: [AxisView() for _ in range(4)])


def decode_status(payload: bytes) -> MasterView:
    if len(payload) < STATUS_SIZE:
        raise FrameError("状态帧长度 %d < %d" % (len(payload), STATUS_SIZE))
    (state, slave_count, wkc_e, wkc_a, _res,
     cycle_count, al_status, err_flags) = STATUS_HEAD.unpack_from(payload, 0)
    view = MasterView(state=state, slave_count=slave_count,
                      wkc_expected=wkc_e, wkc_actual=wkc_a,
                      cycle_count=cycle_count, al_status=al_status,
                      error_flags=err_flags)
    off = STATUS_HEAD.size
    for i in range(4):
        vals = AXIS_STATUS.unpack_from(payload, off)
        off += AXIS_STATUS.size
        view.axes[i] = AxisView(
            statusword=vals[0], mode_display=vals[1], flags=vals[2],
            actual_pos=vals[3], actual_vel=vals[4],
            target_pos=vals[5], target_vel=vals[6], error_code=vals[7])
    return view


# --------------------------------------------------------------------------
# 链路层
# --------------------------------------------------------------------------
class BaseLink:
    is_sim = False
    description = "base"

    def send(self, frame: bytes) -> None:
        raise NotImplementedError

    def recv(self, timeout_s: float) -> bytes:
        """返回一段新收到的字节；无数据返回 b''。"""
        raise NotImplementedError

    def close(self) -> None:
        raise NotImplementedError

    def address(self) -> str:
        return ""


class _Win32Serial:
    """直接调 kernel32 打开 COM 口，避免 pyserial 依赖。"""

    def __init__(self, port: str, baud: int = 921600, timeout_ms: int = 200):
        if os.name != "nt":
            raise OSError("串口后端仅支持 Windows")
        self.k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        k = self.k32
        k.CreateFileW.restype = ctypes.c_void_p
        k.CreateFileW.argtypes = [ctypes.c_wchar_p, ctypes.c_ulong,
                                  ctypes.c_ulong, ctypes.c_void_p,
                                  ctypes.c_ulong, ctypes.c_ulong, ctypes.c_void_p]
        k.SetCommState.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
        k.GetCommState.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
        k.SetCommTimeouts.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
        k.ReadFile.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_ulong,
                               ctypes.POINTER(ctypes.c_ulong), ctypes.c_void_p]
        k.WriteFile.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_ulong,
                                ctypes.POINTER(ctypes.c_ulong), ctypes.c_void_p]
        k.CloseHandle.argtypes = [ctypes.c_void_p]

        name = port if port.startswith("\\\\") else "\\\\.\\" + port
        self.handle = k.CreateFileW(name, 0xC0000000, 0, None, 3, 0, None)
        if self.handle == ctypes.c_void_p(-1).value or not self.handle:
            raise OSError("打不开串口 %s，Win32 err=%d" %
                          (port, ctypes.get_last_error()))

        class DCB(ctypes.Structure):
            _fields_ = [("DCBlength", ctypes.c_ulong),
                        ("BaudRate", ctypes.c_ulong),
                        ("bitfields", ctypes.c_ulong),
                        ("wReserved", ctypes.c_ushort),
                        ("XonLim", ctypes.c_ushort),
                        ("XoffLim", ctypes.c_ushort),
                        ("ByteSize", ctypes.c_ubyte),
                        ("Parity", ctypes.c_ubyte),
                        ("StopBits", ctypes.c_ubyte),
                        ("XonChar", ctypes.c_char),
                        ("XoffChar", ctypes.c_char),
                        ("ErrorChar", ctypes.c_char),
                        ("EofChar", ctypes.c_char),
                        ("EvtChar", ctypes.c_char),
                        ("wReserved1", ctypes.c_ushort)]

        class Timeouts(ctypes.Structure):
            _fields_ = [("ReadIntervalTimeout", ctypes.c_ulong),
                        ("ReadTotalTimeoutMultiplier", ctypes.c_ulong),
                        ("ReadTotalTimeoutConstant", ctypes.c_ulong),
                        ("WriteTotalTimeoutMultiplier", ctypes.c_ulong),
                        ("WriteTotalTimeoutConstant", ctypes.c_ulong)]

        dcb = DCB()
        if not k.GetCommState(self.handle, ctypes.byref(dcb)):
            raise OSError("GetCommState 失败 err=%d" % ctypes.get_last_error())
        dcb.DCBlength = ctypes.sizeof(DCB)
        dcb.BaudRate = baud
        dcb.ByteSize = 8
        dcb.Parity = 0        # NOPARITY
        dcb.StopBits = 0      # ONESTOPBIT
        dcb.bitfields |= 1    # fBinary
        dcb.bitfields &= ~0x00004000  # 关 fParity 以外的流控相关位（保守）
        if not k.SetCommState(self.handle, ctypes.byref(dcb)):
            raise OSError("SetCommState 失败 err=%d" % ctypes.get_last_error())
        to = Timeouts(10, 0, timeout_ms, 0, timeout_ms)
        if not k.SetCommTimeouts(self.handle, ctypes.byref(to)):
            raise OSError("SetCommTimeouts 失败 err=%d" % ctypes.get_last_error())
        self._buf = (ctypes.c_ubyte * 4096)()
        self._nread = ctypes.c_ulong(0)

    def write(self, data: bytes) -> None:
        raw = (ctypes.c_ubyte * len(data)).from_buffer_copy(data)
        if not self.k32.WriteFile(self.handle, raw, len(data),
                                  ctypes.byref(self._nread), None):
            raise OSError("WriteFile 失败 err=%d" % ctypes.get_last_error())

    def read(self) -> bytes:
        if not self.k32.ReadFile(self.handle, self._buf, 4096,
                                 ctypes.byref(self._nread), None):
            raise OSError("ReadFile 失败 err=%d" % ctypes.get_last_error())
        n = self._nread.value
        return bytes(self._buf[:n]) if n else b""

    def close(self) -> None:
        if getattr(self, "handle", None):
            self.k32.CloseHandle(self.handle)
            self.handle = None


class SerialLink(BaseLink):
    description = "MCU 主站 / UART"

    def __init__(self, port: str, baud: int = 921600, timeout_s: float = 0.5):
        self._dev = _Win32Serial(port, baud, int(timeout_s * 1000))
        self._addr = port
        self._timeout = timeout_s
        self._rx = bytearray()

    def send(self, frame: bytes) -> None:
        self._dev.write(frame)

    def recv(self, timeout_s: float) -> bytes:
        data = self._dev.read()
        return data

    def close(self) -> None:
        self._dev.close()

    def address(self) -> str:
        return self._addr


class UdpLink(BaseLink):
    description = "MCU 主站 / UDP"

    def __init__(self, host: str, port: int = 8817, timeout_s: float = 0.5):
        self._sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self._sock.settimeout(0.05)
        self._peer = (host, port)
        self._addr = "%s:%d" % (host, port)

    def send(self, frame: bytes) -> None:
        self._sock.sendto(frame, self._peer)

    def recv(self, timeout_s: float) -> bytes:
        try:
            data, _ = self._sock.recvfrom(4096)
            return data
        except socket.timeout:
            return b""

    def close(self) -> None:
        try:
            self._sock.close()
        except OSError:
            pass

    def address(self) -> str:
        return self._addr


class SimMasterLink(BaseLink):
    """内存模拟的 MCU 主站：复刻帧协议、CiA402 状态字与位置积分。

    用于无硬件自测；也让上位机在没板子时能完整跑 GUI / CLI / 轨迹表导出。
    """
    is_sim = True
    description = "模拟 MCU 主站（离线）"

    def __init__(self, initial_error: int = 0):
        self._q: queue.Queue = queue.Queue()
        self._seq = 0
        self._t = time.monotonic()
        self._error = int(initial_error)
        self._ax = [{
            "sw": 0x0040 if initial_error else 0x0000,
            "enabled": False, "mode": MODE_CSV,
            "pos": 10000 * (i + 1), "vel": 0,
            "cmd_pos": 10000 * (i + 1), "cmd_vel": 0,
        } for i in range(4)]
        self._state = STATE_OP if initial_error == 0 else STATE_FAULT
        self._cycles = 0
        self._lock = threading.RLock()
        self.command_log: list[str] = []

    def _status_bytes(self) -> bytes:
        with self._lock:
            head = STATUS_HEAD.pack(
                self._state, 1, 3, 3, 0, self._cycles,
                self._error, ERR_AXIS_FAULT if self._error else 0)
            parts = [head]
            for a in self._ax:
                sw = a["sw"]
                flags = (1 if a["enabled"] else 0) | (2 if self._error else 0)
                parts.append(AXIS_STATUS.pack(
                    sw, a["mode"], flags, int(a["pos"]), int(a["vel"]),
                    int(a["cmd_pos"]), int(a["cmd_vel"]),
                    self._error & 0xFFFF, 0))
            return b"".join(parts)

    def _advance(self) -> None:
        now = time.monotonic()
        dt = min(0.2, max(0.0, now - self._t))
        self._t = now
        self._cycles += int(dt * 1000)
        for a in self._ax:
            if a["enabled"] and not self._error:
                if a["mode"] == MODE_CSV:
                    a["vel"] = a["cmd_vel"] / 80.0 * 10000.0   # r/s -> 单位/s
                    a["pos"] += a["vel"] * dt
                else:
                    a["pos"] += (a["cmd_pos"] - a["pos"]) * min(1.0, dt / 0.05)
                    a["vel"] = 0.0
                    if abs(a["cmd_pos"] - a["pos"]) < 1:
                        a["pos"] = a["cmd_pos"]
                        a["sw"] |= 0x0400
            else:
                a["vel"] = 0.0

    def _handle(self, cmd: int, payload: bytes, seq: int):
        with self._lock:
            self._advance()
            self.command_log.append("cmd=0x%02X len=%d" % (cmd, len(payload)))
            extra = b""
            rsp = RSP_ACK

            if cmd == CMD_PING:
                extra = bytes([VERSION]) + b"HPM4AXS"
            elif cmd == CMD_GET_STATUS:
                extra = self._status_bytes()
            elif cmd == CMD_STOP_ALL:
                for a in self._ax:
                    a["cmd_vel"] = 0
                    a["enabled"] = False
                    a["sw"] = 0x0040
            elif cmd == CMD_ACK_ERROR:
                mask = payload[0] if payload else 0x0F
                self._error = 0
                self._state = STATE_OP
                for i in range(4):
                    if mask & (1 << i):
                        self._ax[i]["sw"] = 0x0000
            elif cmd == CMD_DISABLE:
                mask = payload[0] if payload else 0x0F
                for i in range(4):
                    if mask & (1 << i):
                        self._ax[i]["enabled"] = False
                        self._ax[i]["cmd_vel"] = 0
                        self._ax[i]["sw"] = 0x0040
            elif cmd == CMD_ENABLE:
                if self._state != STATE_OP:
                    rsp, extra = RSP_NACK, struct.pack("<HB", 0x0005, cmd)
                else:
                    mask = payload[0] if payload else 0x0F
                    mode = payload[1] if len(payload) > 1 else MODE_CSV
                    for i in range(4):
                        if mask & (1 << i):
                            a = self._ax[i]
                            a["enabled"] = True
                            a["mode"] = mode
                            a["sw"] = 0x000F | 0x0030
            elif cmd == CMD_SET_MODE:
                if self._state != STATE_OP:
                    rsp, extra = RSP_NACK, struct.pack("<HB", 0x0005, cmd)
                else:
                    mask, mode = payload[0], payload[1]
                    for i in range(4):
                        if mask & (1 << i):
                            self._ax[i]["mode"] = mode
            elif cmd == CMD_SET_TARGET:
                if self._state != STATE_OP:
                    rsp, extra = RSP_NACK, struct.pack("<HB", 0x0005, cmd)
                elif len(payload) != SET_TARGET.size:
                    rsp, extra = RSP_NACK, struct.pack("<HB", 0x0004, cmd)
                else:
                    v = SET_TARGET.unpack(payload)
                    mask, mode = v[0], v[1]
                    pos, vel = v[2:6], v[6:10]
                    for i in range(4):
                        if mask & (1 << i):
                            a = self._ax[i]
                            a["cmd_pos"] = pos[i]
                            a["cmd_vel"] = vel[i]
                            a["cmd_vel"] = max(-8000, min(8000, a["cmd_vel"]))
                            a["mode"] = mode
                            a["sw"] &= ~0x0400
            else:
                rsp, extra = RSP_NACK, struct.pack("<HB", 0x0003, cmd)

            if rsp == RSP_ACK:
                extra = bytes([cmd]) + extra
            frame = pack_frame(rsp, extra, seq)
            self._q.put(frame)

    def send(self, frame: bytes) -> None:
        try:
            cmd, seq, payload = parse_frame(frame)
        except FrameError:
            self._q.put(pack_frame(RSP_NACK,
                                   struct.pack("<HB", 0x0001, 0), 0))
            return
        self._handle(cmd, payload, seq)

    def recv(self, timeout_s: float) -> bytes:
        try:
            return self._q.get(timeout=min(0.01, timeout_s))
        except queue.Empty:
            return b""

    def close(self) -> None:
        self._ax.clear()

    def address(self) -> str:
        return "SIM-MASTER"


# --------------------------------------------------------------------------
# Transport：把 NC 轴命令语义翻译为主站协议
# --------------------------------------------------------------------------
class MasterTransport(Transport):
    """实现与 AdsTransport 同样的 read/write 语义，后端换成 MCU 主站。

    read()  从状态缓存换算成 NC 在线数据（mm / mm·s⁻¹ / error）
    write() 把 AckError / Stop / Start / Disable / 三使能 翻成桥接命令
    """

    description = "MCU EtherCAT 主站（无 TwinCAT）"
    log_tag = "master"     # 会话日志文件名后缀，与 ads / sim 区分

    def __init__(self, link: BaseLink, units: Units | None = None,
                 poll_interval_s: float = 0.1, timeout_s: float = 0.5):
        self._link = link
        self._units = units or Units()
        self.is_sim = bool(getattr(link, "is_sim", False))
        self._timeout = timeout_s
        self._rxbuf = bytearray()
        self._seq = 0
        self._lock = threading.RLock()
        self._status = MasterView()
        self._has_status = False
        self._stop = threading.Event()
        self._poll = threading.Thread(target=self._poll_loop,
                                      args=(poll_interval_s,),
                                      name="master-status-poll", daemon=True)
        self.command_log: list[str] = []
        self.refresh_status()
        self._poll.start()

    # ---- 帧收发 -----------------------------------------------------------
    def _next_seq(self) -> int:
        with self._lock:
            self._seq = (self._seq + 1) & 0xFFFF
            return self._seq

    def _drain_frames(self, deadline: float):
        """从链路缓冲里切出完整帧，返回 [(cmd, seq, payload), ...]。"""
        out = []
        while time.monotonic() < deadline:
            chunk = self._link.recv(0.01)
            if chunk:
                self._rxbuf.extend(chunk)
            # 按 magic 重同步切帧
            while True:
                start = self._rxbuf.find(b"\x48\x4d")
                if start < 0:
                    self._rxbuf.clear()
                    break
                if start > 0:
                    del self._rxbuf[:start]
                if len(self._rxbuf) < HEAD.size:
                    break
                length = struct.unpack_from("<H", self._rxbuf, 6)[0]
                total = FRAME_OVERHEAD + length
                if length > MAX_PAYLOAD:
                    del self._rxbuf[0]
                    continue
                if len(self._rxbuf) < total:
                    break
                raw = bytes(self._rxbuf[:total])
                del self._rxbuf[:total]
                try:
                    out.append(parse_frame(raw))
                except FrameError:
                    pass
            if out:
                break
            time.sleep(0.002)
        return out

    def _exchange(self, cmd: int, payload: bytes = b"") -> bytes:
        seq = self._next_seq()
        with self._lock:
            self._link.send(pack_frame(cmd, payload, seq))
            deadline = time.monotonic() + self._timeout
            frames = []
            while time.monotonic() < deadline:
                frames = self._drain_frames(min(deadline, time.monotonic() + 0.15))
                for rcmd, rseq, rpay in frames:
                    if rcmd == RSP_STATUS:
                        self._apply_status(rpay)
                matched = [f for f in frames
                           if f[1] == seq and f[0] in (RSP_ACK, RSP_NACK)]
                if matched:
                    rcmd, _rseq, rpay = matched[0]
                    if rcmd == RSP_NACK:
                        code = struct.unpack_from("<H", rpay, 0)[0] if len(rpay) >= 2 else 0
                        raise AdsError(0x8000 + code,
                                       "主站 NACK 0x%04X %s" %
                                       (code, NACK_TEXT.get(code, "未知")))
                    if len(rpay) >= 1 and rpay[0] != cmd:
                        raise AdsError(0x8010, "ACK 回显命令不符")
                    return rpay[1:]
            raise AdsError(0x8001, "主站响应超时 cmd=0x%02X" % cmd)

    def _apply_status(self, payload: bytes) -> None:
        try:
            self._status = decode_status(payload)
            self._has_status = True
        except (FrameError, struct.error):
            pass

    def refresh_status(self) -> MasterView:
        data = self._exchange(CMD_GET_STATUS)
        self._apply_status(data)
        return self._status

    def _poll_loop(self, interval_s: float) -> None:
        """周期拉状态，同时给 MCU 侧 500 ms watchdog 保活。"""
        while not self._stop.is_set():
            self._stop.wait(interval_s)
            if self._stop.is_set():
                break
            try:
                self.refresh_status()
            except AdsError:
                pass

    # ---- Transport 接口 ---------------------------------------------------
    def _axis_index(self, index_group: int) -> int:
        for base in (0x4100, 0x4200, 0x4300):
            if base < index_group <= base + 8:
                return index_group - base - 1
        raise AdsError(0x0701, "索引组越界 0x%X" % index_group)

    def read(self, index_group: int, index_offset: int, size: int) -> bytes:
        if not self._has_status:
            self.refresh_status()
        idx = self._axis_index(index_group)
        if not (0 <= idx < 4):
            raise AdsError(0x0700 + idx, "轴号越界 %d" % idx)
        a = self._status.axes[idx]
        u = self._units
        if index_offset == 0x01 and size == 4:
            return struct.pack("<I", a.error_code or
                               (self._status.error_flags & 0xFFFF))
        if index_offset == 0x0A and size == 8:
            return struct.pack("<d", u.raw_pos_to_mm(a.target_pos))
        if index_offset == 0x0E and size == 8:
            return struct.pack("<d", u.raw_vel_to_mmps(a.target_vel))
        if index_offset == 0x10002 and size == 8:
            return struct.pack("<d", u.raw_pos_to_mm(a.actual_pos))
        if index_offset == 0x10005 and size == 8:
            return struct.pack("<d", u.raw_vel_to_mmps(a.actual_vel))
        raise AdsError(0x0702, "主站后端未知在线量 IO=0x%X size=%d" %
                       (index_offset, size))

    def write(self, index_group: int, index_offset: int, data: bytes) -> None:
        raw = bytes(data)
        idx = self._axis_index(index_group)
        if not (0 <= idx < 4):
            raise AdsError(0x0700 + idx, "轴号越界 %d" % idx)
        mask = 1 << idx
        u = self._units
        tag = "axis%d off=0x%X len=%d" % (idx + 1, index_offset, len(raw))
        self.command_log.append(tag)

        if 0x4300 < index_group <= 0x4308:
            self._exchange(CMD_ENABLE, bytes([mask, MODE_CSV]))
            return
        if not (0x4200 < index_group <= 0x4208):
            raise AdsError(0x0701, "索引组越界 0x%X" % index_group)

        if index_offset == 0x01:                       # AckError
            self._exchange(CMD_ACK_ERROR, bytes([mask]))
        elif index_offset == 0x02:                     # Stop：清该轴速度给定
            self._send_target(mask, MODE_CSV, None, 0)
        elif index_offset == 0x50:                     # Disable
            self._exchange(CMD_DISABLE, bytes([mask]))
        elif index_offset == 0x51:                     # ActivateCompleteAxis
            self._exchange(CMD_ENABLE, bytes([mask, MODE_CSV]))
        elif index_offset == 0x20:                     # Start
            if len(raw) != START_PAYLOAD.size:
                raise AdsError(0x0703, "Start 载荷必须 24 字节")
            mode, _res, target_mm, vel_mm_s = START_PAYLOAD.unpack(raw)
            if mode == 1:
                self._send_target(mask, MODE_CSP,
                                  u.mm_to_raw_pos(target_mm), 0)
            elif mode in (3, 4):
                signed = vel_mm_s if mode == 3 else -vel_mm_s
                self._send_target(mask, MODE_CSV, None,
                                  u.mmps_to_raw_vel(signed))
            else:
                raise AdsError(0x0703, "未知 Start mode=%d" % mode)
        else:
            raise AdsError(0x0702, "主站后端未知命令 IO=0x%X" % index_offset)

        # 状态来自周期缓存，写命令后必须立即刷新：否则紧接着 read() 会
        # 拿到上一拍的旧值，运动联锁与 setVel 显示都会错。
        try:
            self.refresh_status()
        except AdsError:
            pass

    def _send_target(self, mask: int, mode: int, pos_raw, vel_raw: int) -> None:
        if not self._has_status:
            self.refresh_status()
        pos = [0] * 4
        vel = [0] * 4
        view = self._status
        for i in range(4):
            if mask & (1 << i):
                pos[i] = int(pos_raw) if pos_raw is not None else view.axes[i].target_pos
                vel[i] = int(vel_raw)
            else:
                pos[i] = view.axes[i].target_pos
                vel[i] = view.axes[i].target_vel
        payload = SET_TARGET.pack(mask & 0xFF, mode, *pos, *vel)
        self._exchange(CMD_SET_TARGET, payload)

    def close(self) -> None:
        self._stop.set()
        self._poll.join(timeout=1.0)
        # 不发 STOP_ALL：保持"只读会话不写"的既有安全语义。
        # 主站侧 500 ms watchdog 会在保活停止后自动清速度给定并去使能。
        try:
            self._link.close()
        except Exception:
            pass

    def local_address(self) -> str:
        return self._link.address()

    @property
    def master_state(self) -> MasterView:
        return self._status


def create_link(cfg: dict, link_type: str = "sim",
                port: str | None = None, host: str | None = None,
                baud: int | None = None,
                initial_error: int = 0) -> BaseLink:
    """按配置创建到 MCU 主站的链路。"""
    m = dict(cfg.get("master", {}))
    if link_type == "sim":
        return SimMasterLink(initial_error=initial_error)
    if link_type == "udp":
        return UdpLink(host or m.get("udp_host", "192.168.11.20"),
                       int(m.get("udp_port", 8817)))
    return SerialLink(port or m.get("serial_port", "COM3"),
                      int(baud or m.get("serial_baud", 921600)))
