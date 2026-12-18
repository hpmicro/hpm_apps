# -*- coding: utf-8 -*-
"""解析 ESI（EtherCAT Slave Information）XML，自动提取从站身份、PDO 布局、DC 参数。

替代 ``soem_backend`` 中硬编码的常量，使 PC 主站具备"像 TwinCAT 导入设备描述一样读取 XML"
自动配置的能力：

  * ``<Vendor><Id>``                -> vendor_id
  * ``<Device><Type ProductCode>``  -> product_code
  * ``<RxPdo>/<TxPdo>`` 的 ``<Entry>`` 列表 -> 轴字节数(axis_bytes) 与字段顺序
    （controlword@0 u16 + target@2 i32 + 16-bit pad = 8B，与 cia402appl.c 实测一致）
  * ``<OpMode Name="DC">`` 的 ``AssignActivate`` -> dc_assign_activate
    （Sync0 周期由主站侧给定；ESI 通常写 0=自动，实际取 10 ms 以匹配 TwinCAT 工程）

只解析本项目需要的子集；解析失败返回空列表，调用方退回硬编码默认值。
"""
from __future__ import annotations

import os
import xml.etree.ElementTree as ET


def _xtoi(text) -> int:
    """解析 ESI 中的 ``#x..`` / ``0x..`` / 十进制字面量。"""
    if text is None:
        return 0
    s = str(text).strip()
    if s[:2] in ("#x", "0x"):
        return int(s[2:], 16)
    return int(s)


class PdoLayout:
    """单个 PDO（Rx 或 Tx）的字段布局。"""

    def __init__(self):
        # 每个元素: (name, bit_offset, bit_len, obj_index, subindex)
        self.entries: list = []
        self.axis_bytes = 0

    def add(self, name, bit_len, obj_index=0, subindex=0, bit_offset=None):
        if bit_offset is None:
            bit_offset = self.axis_bytes * 8
        self.entries.append((name, bit_offset, bit_len, obj_index, subindex))
        end = bit_offset + bit_len
        self.axis_bytes = max(self.axis_bytes, (end + 7) // 8)

    def __bool__(self):
        return self.axis_bytes > 0


class EsiDevice:
    """一台从站设备的解析结果。"""

    def __init__(self):
        self.name = ""
        self.vendor_id = 0
        self.product_code = 0
        self.dc_assign_activate = 0
        self.dc_capable = False
        self.rx = PdoLayout()
        self.tx = PdoLayout()
        # <Slots> 下 Slot 个数 = 该从站控制的电机数（最权威的"单台几电机"来源）
        self.slot_count = 0


def _parse_pdo(pdo_elem) -> PdoLayout:
    lay = PdoLayout()
    for entry in pdo_elem.findall("Entry"):
        idx = _xtoi(entry.findtext("Index"))
        sub = _xtoi(entry.findtext("SubIndex"))
        bl = _xtoi(entry.findtext("BitLen"))
        name = (entry.findtext("Name") or "").strip()
        if bl <= 0:
            continue
        lay.add(name, bl, idx, sub)
    return lay


def parse_esi(path: str) -> list:
    """解析 ESI 文件，返回 ``EsiDevice`` 列表（本项目通常一个）。失败返回空列表。"""
    if not path or not os.path.isfile(path):
        return []
    try:
        tree = ET.parse(path)
    except Exception:
        return []
    root = tree.getroot()
    devices = []
    for dev in root.iter("Device"):
        d = EsiDevice()
        vend = root.find("Vendor")
        if vend is not None:
            d.vendor_id = _xtoi(vend.findtext("Id"))
        typ = dev.find("Type")
        if typ is not None:
            d.product_code = _xtoi(typ.get("ProductCode"))
            d.name = (typ.text or "").strip()
        # DC 模式（ESI 中 OpMode 位于 Device 内）
        for op in root.iter("OpMode"):
            if (op.findtext("Name") or "").strip().upper() == "DC":
                d.dc_capable = True
                d.dc_assign_activate = _xtoi(op.findtext("AssignActivate"))
        # PDO 布局模板：ESI 把 RxPdo/TxPdo 放在 Modules/Module 下（不在 Device 内），故从根全树查找
        rx = root.find(".//RxPdo")
        if rx is not None:
            d.rx = _parse_pdo(rx)
        tx = root.find(".//TxPdo")
        if tx is not None:
            d.tx = _parse_pdo(tx)
        # 单台从站控制的电机数 = <Slots> 下 <Slot> 个数（通用方案的核心依据之一）
        slots = dev.find("Slots")
        if slots is not None:
            d.slot_count = len(slots.findall("Slot"))
        devices.append(d)
    return devices


if __name__ == "__main__":
    import sys
    p = sys.argv[1] if len(sys.argv) > 1 else None
    devs = parse_esi(p)
    for d in devs:
        print("Device: %s VID=0x%X PID=0x%X DC=0x%X(%s) Rx=%dB Tx=%dB" % (
            d.name, d.vendor_id, d.product_code,
            d.dc_assign_activate, "cap" if d.dc_capable else "no",
            d.rx.axis_bytes, d.tx.axis_bytes))
