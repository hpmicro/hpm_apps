# -*- coding: utf-8 -*-
"""纯 Python ADS/AMS over TCP 后端：上位机侧零 TwinCAT 安装。

ADS 协议是 Beckhoff 公开的路由协议，用 TCP 48898 直接收发 AMS 帧即可，
不需要 ``TcAdsDll.dll``、不需要本机 AMS Router、不需要装 TwinCAT。
代价：远端 TwinCAT 主站必须把本客户端的 AmsNetId 加入路由表
（Windows 用 TwinCAT Router UI / TcSystemManager，Linux 用 add_route）。

帧格式（小端）：
    AMS/TCP:  uint16 reserved(0) + uint32 length
    AMS head: target NetId[6] + target port u16
              source NetId[6] + source port u16
              command u16 + stateFlags u16 + dataLength u32
              errorCode u32 + invokeId u32            = 32 字节
    Read  (cmd 0x0002) data: indexGroup u32 + indexOffset u32 + readLength u32
    Read  resp         data: result u32 + length u32 + payload
    Write (cmd 0x0003) data: indexGroup u32 + indexOffset u32 + writeLength u32 + payload
    Write resp         data: result u32

参考：Beckhoff ADS Specification；chwiede/pyads (MIT) 纯 Python 实现。
"""
from __future__ import annotations

import socket
import struct
import threading
import time

from ads_backend import AdsError, Transport

AMS_TCP_PORT = 48898
CMD_READ = 0x0002
CMD_WRITE = 0x0003
CMD_READ_DEVICE_INFO = 0x0001
STATE_REQ = 0x0004
STATE_RESP = 0x0005

AMS_TCP_HEAD = struct.Struct("<HI")
AMS_HEAD = struct.Struct("<6sH6sHHHIII")
READ_REQ = struct.Struct("<III")
WRITE_REQ = struct.Struct("<III")
RESULT = struct.Struct("<I")


class AmsTcpTransport(Transport):
    """直连 TwinCAT 主站 AMS Router 的纯 Python 客户端。"""

    description = "ADS over TCP (纯 Python，零 TwinCAT 安装)"

    def __init__(self, target_net_id: str, target_port: int = 500,
                 host: str = "127.0.0.1", tcp_port: int = AMS_TCP_PORT,
                 source_net_id: str | None = None,
                 source_port: int = 32828, timeout_s: float = 1.5):
        self.target_id = _pack_netid(target_net_id)
        self.target_port = int(target_port)
        self.host = host
        self.tcp_port = int(tcp_port)
        self.timeout_s = float(timeout_s)
        # 本机 NetId 需要在主站路由表里登记；默认用主机 IP + .1.1
        if source_net_id is None:
            try:
                ip = socket.gethostbyname(socket.gethostname())
            except OSError:
                ip = "192.168.0.1"
            source_net_id = ip + ".1.1"
        self.source_id = _pack_netid(source_net_id)
        self.source_port = int(source_port)
        self._lock = threading.RLock()
        self._invoke = 0
        self._sock: socket.socket | None = None
        self._connect()

    def _connect(self):
        self._sock = socket.create_connection((self.host, self.tcp_port),
                                              timeout=self.timeout_s)
        self._sock.settimeout(self.timeout_s)

    def local_address(self) -> str:
        return ".".join(str(x) for x in self.source_id) + ":%d" % self.source_port

    def _next_invoke(self) -> int:
        self._invoke = (self._invoke + 1) & 0xFFFFFFFF
        return self._invoke

    def _exchange(self, command: int, data: bytes) -> bytes:
        """发一帧并按 InvokeID 匹配响应帧，返回 ADS data 部分。

        AMS Router 可能先推送与本请求无关的通知帧（例如端口状态），必须按
        InvokeID 丢弃，否则会把通知帧里的错误码误判成本次请求失败。
        """
        with self._lock:
            if self._sock is None:
                raise AdsError(0x0006, "AMS/TCP 连接已关闭")
            invoke = self._next_invoke()
            head = AMS_HEAD.pack(
                self.target_id, self.target_port,
                self.source_id, self.source_port,
                command, STATE_REQ, len(data), 0, invoke)
            frame = head + data
            packet = AMS_TCP_HEAD.pack(0, len(frame)) + frame
            try:
                self._sock.sendall(packet)
            except (OSError, socket.timeout) as exc:
                raise AdsError(0x0006, "AMS/TCP 发送失败：%s" % exc)

            self.dropped_frames = 0
            for _ in range(8):
                tcp_head = self._recv_exact(AMS_TCP_HEAD.size)
                _reserved, length = AMS_TCP_HEAD.unpack(tcp_head)
                if length < AMS_HEAD.size or length > 16 * 1024 * 1024:
                    raise AdsError(0x0007, "AMS/TCP 长度异常：%d" % length)
                body = self._recv_exact(length)
                (tgt_id, tgt_port, src_id, src_port,
                 cmd, flags, data_len, err_code, resp_invoke) = AMS_HEAD.unpack(
                    body[:AMS_HEAD.size])
                if resp_invoke != invoke:
                    self.dropped_frames += 1
                    continue
                if err_code != 0:
                    raise AdsError(err_code, "AMS 层错误")
                if not (flags & 0x0001):
                    raise AdsError(0x0008, "收到非响应帧 flags=0x%X" % flags)
                if cmd != command:
                    raise AdsError(0x0009, "响应命令不匹配 0x%X != 0x%X" %
                                   (cmd, command))
                return body[AMS_HEAD.size:AMS_HEAD.size + data_len]
            raise AdsError(0x0015, "ADS 同步超时：未收到 InvokeID 匹配的响应")

    def _recv_exact(self, n: int) -> bytes:
        chunks = []
        left = n
        while left > 0:
            try:
                chunk = self._sock.recv(left)
            except (OSError, socket.timeout) as exc:
                raise AdsError(0x0006, "AMS/TCP 接收失败：%s" % exc)
            if not chunk:
                raise AdsError(0x0006, "AMS/TCP 连接被对端关闭")
            chunks.append(chunk)
            left -= len(chunk)
        return b"".join(chunks)

    def read(self, index_group: int, index_offset: int, size: int) -> bytes:
        payload = self._exchange(
            CMD_READ, READ_REQ.pack(index_group, index_offset, size))
        if len(payload) < 8:
            raise AdsError(0x000A, "Read 响应过短")
        result, got = struct.unpack("<II", payload[:8])
        if result != 0:
            raise AdsError(result, "ADS Read IG=0x%X IO=0x%X" %
                           (index_group, index_offset))
        return payload[8:8 + got]

    def write(self, index_group: int, index_offset: int, data: bytes) -> None:
        raw = bytes(data)
        req = WRITE_REQ.pack(index_group, index_offset, len(raw)) + raw
        payload = self._exchange(CMD_WRITE, req)
        if len(payload) < 4:
            raise AdsError(0x000A, "Write 响应过短")
        result = RESULT.unpack(payload[:4])[0]
        if result != 0:
            raise AdsError(result, "ADS Write IG=0x%X IO=0x%X" %
                           (index_group, index_offset))

    def read_device_info(self) -> tuple[str, int]:
        """只读探测：返回 (设备名, 主站版本)。可用于验证路由是否配好。"""
        payload = self._exchange(CMD_READ_DEVICE_INFO, b"")
        if len(payload) < 20:
            raise AdsError(0x000A, "DeviceInfo 响应过短")
        result, _major, _minor, build = struct.unpack("<IBBH", payload[:8])
        if result != 0:
            raise AdsError(result, "ADS ReadDeviceInfo")
        name = payload[8:24].split(b"\x00", 1)[0].decode("ascii", "replace")
        return name, build

    def close(self) -> None:
        with self._lock:
            if self._sock is not None:
                try:
                    self._sock.close()
                finally:
                    self._sock = None


def _pack_netid(net_id: str) -> bytes:
    parts = net_id.split(".")
    if len(parts) != 6:
        raise ValueError("AMS NetId 必须是 6 段，例如 192.168.11.57.1.1")
    return bytes(int(x) & 0xFF for x in parts)


def probe(target_net_id: str, target_port: int = 500,
          host: str = "127.0.0.1", source_net_id: str | None = None,
          timeout_s: float = 1.5) -> dict:
    """纯只读连通性探测：尝试读一根轴的 error，绝不写任何值。"""
    tr = None
    try:
        tr = AmsTcpTransport(target_net_id, target_port, host,
                             source_net_id=source_net_id, timeout_s=timeout_s)
        info = {}
        try:
            name, build = tr.read_device_info()
            info["device"] = name
            info["version_build"] = build
        except AdsError as exc:
            info["device_info_error"] = str(exc)
        ig = 0x4100 + 1
        err = struct.unpack("<I", tr.read(ig, 0x01, 4))[0]
        info["axis1_error"] = err
        info["ok"] = True
        return info
    except Exception as exc:  # noqa: BLE001
        return {"ok": False, "error": "%s: %s" % (type(exc).__name__, exc)}
    finally:
        if tr is not None:
            tr.close()
