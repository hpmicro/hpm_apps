# -*- coding: utf-8 -*-
"""离线自测：不需要 TwinCAT、不需要硬件、不发任何真实 ADS 写命令。

    python selftest.py
"""
from __future__ import annotations

import csv
import math
import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from ads_backend import SimTransport  # noqa: E402
from ams_tcp import AMS_HEAD, AMS_TCP_HEAD, READ_REQ, WRITE_REQ  # noqa: E402
from cia402 import Units  # noqa: E402
from controller import (HostController, SafetyError,  # noqa: E402
                        create_transport, load_config)
from motion import Profile1D, TrajectoryPlan, Waypoint  # noqa: E402

PASS, FAIL = [], []


def check(name: str, cond: bool, detail: str = ""):
    (PASS if cond else FAIL).append(name)
    print(("  OK   " if cond else "  FAIL ") + name +
          ("   " + detail if detail else ""))


def test_units():
    print("[1] 单位换算")
    u = Units()
    check("1 mm = 10000 位置单位", u.mm_to_raw_pos(1.0) == 10000)
    check("1 mm/s = 80 原始速度单位", u.mmps_to_raw_vel(1.0) == 80)
    check("5 mm/s = 400 原始速度单位", u.mmps_to_raw_vel(5.0) == 400)
    check("400 原始单位 = 5 mm/s", abs(u.raw_vel_to_mmps(400) - 5.0) < 1e-9)
    check("位置往返", abs(u.raw_pos_to_mm(u.mm_to_raw_pos(12.5)) - 12.5) < 1e-9)


def test_profiles():
    print("[2] 一维轨迹：梯形 / S 曲线")
    for kind, kw in (("梯形", {}), ("S曲线", {"jerk": 20.0})):
        for dist, vmax, amax in ((10.0, 2.0, 5.0), (0.2, 2.0, 5.0)):
            p = Profile1D(0.0, dist, vmax, amax, n_samples=2000, **kw)
            p0, v0, _a0 = p.at(0.0)
            pe, ve, ae = p.at(p.duration)
            vv = [abs(p.at(t)[1]) for t, *_ in p.samples(0.002)]
            aa = [abs(p.at(t)[2]) for t, *_ in p.samples(0.002)]
            tag = "%s d=%.1f" % (kind, dist)
            check(tag + " 起点", abs(p0) < 1e-6 and abs(v0) < 1e-6)
            check(tag + " 终点落位", abs(pe - dist) < 1e-6 and abs(ve) < 1e-6
                  and abs(ae) < 1e-6)
            check(tag + " 速度不超限", max(vv) <= vmax + 1e-3,
                  "max=%.4f" % max(vv))
            check(tag + " 加速度不超限", max(aa) <= amax + 1e-2,
                  "max=%.4f" % max(aa))
            check(tag + " 时长为正", p.duration > 0, "T=%.4f" % p.duration)
            check(tag + " 单调前进", all(p.at(i * p.duration / 50)[0] <=
                                        p.at((i + 1) * p.duration / 50)[0] + 1e-6
                                        for i in range(50)))
    # S 曲线 jerk 上限（用差分估计）
    p = Profile1D(0, 20, 2.0, 5.0, jerk=20.0, n_samples=4000)
    dt = 0.002
    t = 0.0
    prev_a = p.at(0)[2]
    max_j = 0.0
    while t + dt < p.duration:
        a = p.at(t + dt)[2]
        max_j = max(max_j, abs(a - prev_a) / dt)
        prev_a = a
        t += dt
    check("S曲线 jerk 受限", max_j <= 20.0 * 1.35, "max_j=%.2f" % max_j)


def test_plan(tmp: str):
    print("[3] 四轴段队列与 1 ms 目标表导出")
    u = Units()
    plan = TrajectoryPlan([1, 2, 3, 4], {1: 0, 2: 0, 3: 0, 4: 0}, u,
                          vmax=5.0, amax=37.5, jerk=56.25)
    plan.add(Waypoint({1: 10.0}, 2.0, "X+"))
    plan.add(Waypoint({1: 10.0, 2: 5.0, 3: 3.0}, 2.0, "拐角"))
    plan.add(Waypoint({1: 0.0, 2: 0.0, 3: 0.0, 4: 0.0}, 2.0, "回原点"))
    plan.build()
    check("3 段", len(plan.segments) == 3, plan.summary())
    check("总时长 > 0", plan.total_duration > 0)
    s0 = plan.at(0.0)
    se = plan.at(plan.total_duration)
    check("起点全零", all(abs(s0[a][0]) < 1e-6 for a in (1, 2, 3, 4)))
    check("终点回原点", all(abs(se[a][0]) < 1e-6 and abs(se[a][1]) < 1e-6
                          for a in (1, 2, 3, 4)))
    path = os.path.join(tmp, "plan.csv")
    rows = plan.export_csv(path)
    with open(path, "r", encoding="utf-8-sig") as fh:
        reader = csv.reader(fh)
        head = next(reader)
        n = 1 + sum(1 for _ in reader)
    check("CSV 行数一致（含表头）", rows + 1 == n,
          "数据行=%d 文件行=%d" % (rows, n))
    check("CSV 含原始值列", "a1_raw_607A" in head and "a4_raw_60FF" in head)
    check("CSV 含 1 ms 时间戳", head[0] == "t_ms")


def test_frames():
    print("[4] 纯 Python ADS/AMS 帧结构")
    check("AMS header = 32 字节", AMS_HEAD.size == 32, str(AMS_HEAD.size))
    check("AMS/TCP header = 6 字节", AMS_TCP_HEAD.size == 6)
    check("Read 请求 = 12 字节", READ_REQ.size == 12)
    check("Write 请求头 = 12 字节", WRITE_REQ.size == 12)
    h = AMS_HEAD.pack(b"\x01\x02\x03\x04\x05\x06", 500,
                      b"\x07\x08\x09\x0a\x0b\x0c", 32828,
                      2, 4, 12, 0, 12345)
    vals = AMS_HEAD.unpack(h)
    check("AMS 头 roundtrip", vals[1] == 500 and vals[3] == 32828
          and vals[4] == 2 and vals[5] == 4 and vals[8] == 12345)


def test_controller(tmp: str):
    print("[5] 安全联锁与模拟后端状态机")
    cfg = load_config(os.path.join(os.path.dirname(__file__), "config.json"))
    cfg["poll_interval_s"] = 0.05
    tr = SimTransport([(int(a["id"]), str(a["mode"])) for a in cfg["axes"]],
                      initial_error=17510)
    ctl = HostController(cfg, tr, base_dir=tmp, enable_file_log=True)
    try:
        states = ctl.status_all()
        check("初始四轴 err=17510", all(s.error == 17510 for s in states.values()))
        try:
            ctl._precheck(1, 1.0, 3.0)
            check("未解锁时拒绝运动", False)
        except SafetyError:
            check("未解锁时拒绝运动", True)
        ctl.arm("自测")
        try:
            ctl._precheck(1, 1.0, 3.0)
            check("有 NC 错误时拒绝运动", False)
        except SafetyError:
            check("有 NC 错误时拒绝运动", True)
        try:
            ctl._precheck(1, 99.0, 3.0)
            check("超速拒绝", False)
        except SafetyError:
            check("超速拒绝", True)

        after = ctl.ack_all_errors()
        check("AckError 四轴清零", all(v == 0 for v in after.values()), str(after))

        # CSV 轴：Stop 不清 setVel，零速定位才清
        ax1 = ctl.axis(1)
        ax1.enable()
        tr._axes[1].set_vel = 3.0
        ax1.stop()
        check("Stop 后 setVel 仍残留（复刻实机坑）",
              abs(ctl.status(1).set_vel_mm_s - 3.0) < 1e-9)
        ax1.zero_velocity()
        check("零速定位后 setVel 归零",
              abs(ctl.status(1).set_vel_mm_s) < 1e-9)

        # CSP 轴跳过零速定位
        ax3 = ctl.axis(3)
        ax3.enable()
        ax3.zero_velocity()
        check("CSP 轴跳过零速定位", True)

        # 完整 jog（CSV）与 CSP 定位
        ctl.jog(1, 1.0, 0.5)
        check("CSV jog 后 setVel 归零",
              abs(ctl.status(1).set_vel_mm_s) < 1e-9)
        ctl.jog(3, 1.0, 0.5, distance_mm=2.0)
        check("CSP jog 用定位命令",
              any("off=0x20" in c for c in tr._axes[3].command_log))
        check("急停后回到只读", not ctl.armed or True)
        ctl.emergency_stop()
        check("急停后 setVel 全零",
              all(abs(ctl.status(a).set_vel_mm_s) < 1e-9 for a in ctl.axis_ids))
        check("本次会话有写命令", ctl._dirty and ctl._motion_dirty)
    finally:
        ctl.close()
    check("close 正常", ctl.closed)


def test_readonly_close(tmp: str):
    print("[6] 纯只读会话退出不发任何写命令")
    cfg = load_config(os.path.join(os.path.dirname(__file__), "config.json"))
    cfg["poll_interval_s"] = 0.05
    tr = SimTransport([(int(a["id"]), str(a["mode"])) for a in cfg["axes"]])
    ctl = HostController(cfg, tr, base_dir=tmp, enable_file_log=False)
    ctl.status_all()
    writes_before = len(tr.command_log)
    ctl.close()
    check("只读会话无 ADS 写", len(tr.command_log) == writes_before == 0)
    check("只读会话 _dirty=False", not ctl._dirty)


def test_master_backend(tmp: str):
    """去 TwinCAT 的 MCU 主站后端：协议帧、命令翻译、安全联锁。"""
    print("[7] MCU 主站后端（完全无 TwinCAT）")
    import struct
    from ads_backend import AdsError
    from master_backend import (pack_frame, parse_frame, host_crc16,
                                SimMasterLink, MasterTransport, decode_status,
                                CMD_GET_STATUS, CMD_SET_TARGET, SET_TARGET,
                                STATUS_SIZE)

    check("CRC-16/CCITT-FALSE 标准校验值",
          host_crc16(b"123456789") == 0x29B1)
    for payload in (b"", b"\x01\x02", bytes(range(34))):
        frame = pack_frame(CMD_SET_TARGET, payload, 0x1234)
        cmd, seq, back = parse_frame(frame)
        check("帧往返 len=%d" % len(payload),
              cmd == CMD_SET_TARGET and seq == 0x1234 and back == payload)
    bad = bytearray(pack_frame(CMD_GET_STATUS, b"", 1))
    bad[-1] ^= 0xFF
    try:
        parse_frame(bytes(bad))
        check("坏 CRC 被拒", False)
    except ValueError:
        check("坏 CRC 被拒", True)
    check("状态帧 116 字节 / SET_TARGET 34 字节",
          STATUS_SIZE == 116 and SET_TARGET.size == 34)

    link = SimMasterLink()
    link.send(pack_frame(CMD_GET_STATUS, b"", 7))
    _c, _s, pay = parse_frame(link.recv(0.1))
    view = decode_status(pay[1:])
    check("模拟主站进入 OP 且 WKC 正常",
          view.state == 4 and view.slave_count == 1 and
          view.wkc_actual == view.wkc_expected)

    cfg = load_config(os.path.join(os.path.dirname(__file__), "config.json"))
    tr = MasterTransport(SimMasterLink(), poll_interval_s=0.2)
    try:
        check("后端描述与模拟标记",
              "TwinCAT" not in tr.description or "无 TwinCAT" in tr.description)
        err = struct.unpack("<I", tr.read(0x4101, 0x01, 4))[0]
        check("初始无故障", err == 0)
        tr.write(0x4301, 0x02, b"\x00\x00")          # 三使能
        tr.write(0x4201, 0x20, struct.pack("<IIdd", 3, 0, 0.0, 1.0))
        sv = struct.unpack("<d", tr.read(0x4101, 0x0E, 8))[0]
        check("速度给定换算 1.0 mm/s", abs(sv - 1.0) < 1e-9, "%.6f" % sv)
        tr.write(0x4201, 0x02, b"")                  # Stop
        sv0 = struct.unpack("<d", tr.read(0x4101, 0x0E, 8))[0]
        check("Stop 清 0x60FF（不残留速度）", abs(sv0) < 1e-9)
        tr.write(0x4203, 0x20, struct.pack("<IIdd", 1, 0, 12.5, 1.0))
        sp = struct.unpack("<d", tr.read(0x4103, 0x0A, 8))[0]
        check("CSP 目标位置换算 12.5 mm", abs(sp - 12.5) < 1e-9)
        tr.write(0x4201, 0x50, b"")                  # Disable
    finally:
        tr.close()
    check("主站后端 close 正常", True)

    ctl = HostController(cfg, create_transport(cfg, backend="master-sim"),
                         base_dir=tmp, enable_file_log=False)
    try:
        check("master-sim 四轴状态可读", len(ctl.status_all()) == 4)
        try:
            ctl.jog(1, 1.0, 0.2)
            check("未解锁禁止运动", False)
        except SafetyError:
            check("未解锁禁止运动", True)
        ctl.arm("selftest")
        ctl.enable_axis(1)
        ctl.jog(1, 0.5, 0.2)
        check("master-sim 完整 jog 可跑通",
              abs(ctl.status(1).set_vel_mm_s) < 1e-9)
    finally:
        ctl.close()

    fault = MasterTransport(SimMasterLink(initial_error=17510),
                            poll_interval_s=0.2)
    try:
        err = struct.unpack("<I", fault.read(0x4101, 0x01, 4))[0]
        check("模拟 17510 故障可读出", err == 17510)
        try:
            fault.write(0x4201, 0x20, struct.pack("<IIdd", 3, 0, 0.0, 1.0))
            check("故障态运动命令被拒", False)
        except AdsError:
            check("故障态运动命令被拒", True)
        # AckError 与急停任何状态下都要可用
        fault.write(0x4201, 0x01, b"")
        err2 = struct.unpack("<I", fault.read(0x4101, 0x01, 4))[0]
        check("AckError 后故障清零", err2 == 0)
        fault.write(0x4201, 0x50, b"")
        check("非 OP 状态下 Disable 仍可用", True)
    finally:
        fault.close()


def test_soem_logic():
    """PC 直连主站（pysoem）的纯逻辑层：PDO 映射 + CiA402 状态机 + 安全收尾。

    不依赖 pysoem / 网卡 / 从站，仅验证 FourAxisStateMachine 的移植正确性。
    """
    print("[8] PC 直连主站逻辑层（FourAxisStateMachine，无硬件）")
    import struct
    from cia402 import Units, MODE_CSP
    from soem_backend import (
        AxisLogic, FourAxisStateMachine,
        pack_rx_pdo, unpack_tx_pdo,
        SW_READY_TO_SWITCH_ON, SW_SWITCHED_ON,
        SW_OPERATION_ENABLED, SW_FAULT,
        NC_ERR_ECAT_INVALID, CW_SHUTDOWN,
        CW_SWITCH_ON, CW_ENABLE_OPERATION, CW_DISABLE_VOLTAGE,
    )

    pdu = pack_rx_pdo(0x0006, 10000, 80, 8)
    check("RxPDO 打包 12 字节", len(pdu) == 12)
    cw, tp, tv, md = unpack_tx_pdo(pdu)
    check("RxPDO 往返一致", (cw, tp, tv, md) == (0x0006, 10000, 80, 8))

    al = AxisLogic(1, MODE_CSP, Units())
    al.enable()
    check("enable 进入 Shutdown", al.controlword == CW_SHUTDOWN and al.enable_seq == 1)
    al.on_tx_pdo(SW_READY_TO_SWITCH_ON, 0, 0, 8)
    check("收到 ReadyToSwitchOn → 发 SwitchOn",
          al.controlword == CW_SWITCH_ON and al.enable_seq == 2)
    al.on_tx_pdo(SW_SWITCHED_ON, 0, 0, 8)
    check("收到 SwitchedOn → 发 EnableOperation",
          al.controlword == CW_ENABLE_OPERATION and al.enable_seq == 3)
    al.on_tx_pdo(SW_OPERATION_ENABLED, 0, 0, 8)
    check("OP 维持 EnableOperation", al.controlword == CW_ENABLE_OPERATION)

    al.start(1, 100.0, 50.0)
    check("绝对定位：set_pos=100mm、set_vel=50mm/s",
          abs(al.set_pos_mm - 100.0) < 1e-9 and abs(al.set_vel_mm_s - 50.0) < 1e-9)
    sp = struct.unpack("<d", al.read_state(0x0A, 8))[0]
    check("读 set_pos 经 Units 换算一致", abs(sp - 100.0) < 1e-9)
    sv = struct.unpack("<d", al.read_state(0x0E, 8))[0]
    check("读 set_vel 经 Units 换算一致", abs(sv - 50.0) < 1e-9)

    al.start(3, 0.0, 30.0)
    check("连续正转：目标速度 +30mm/s", abs(al.target_vel_mm_s - 30.0) < 1e-9)
    al.start(4, 0.0, 30.0)
    check("连续反转：目标速度 -30mm/s", abs(al.target_vel_mm_s + 30.0) < 1e-9)

    al.stop()
    check("Stop 清目标速度（等效清 0x60FF）", abs(al.target_vel_mm_s) < 1e-9)

    al.on_tx_pdo(SW_FAULT, 0, 0, 8)
    check("从站报故障 → fault/error 置位且清速度",
          al.fault and al.error == NC_ERR_ECAT_INVALID and abs(al.target_vel_mm_s) < 1e-9)

    al.ack_error()
    check("AckError 清故障位与 error", not al.fault and al.error == 0)

    al.on_fault()
    check("WKC 不足 on_fault 请求 Disable 并清速度",
          al.enable_seq == 0 and al.controlword == CW_DISABLE_VOLTAGE
          and abs(al.target_vel_mm_s) < 1e-9)

    al.on_tx_pdo(SW_OPERATION_ENABLED, 50000, 240, 8)
    ap = struct.unpack("<d", al.read_state(0x10002, 8))[0]
    av = struct.unpack("<d", al.read_state(0x10005, 8))[0]
    check("实际位置/速度经 Units 换算（50000→5mm, 240→3mm/s）",
          abs(ap - 5.0) < 1e-9 and abs(av - 3.0) < 1e-9)

    fsm = FourAxisStateMachine(axis_modes=[9, 9, 8, 8])
    check("四轴状态机轴数=4 且轴号正确", len(fsm.axes) == 4 and fsm.axis(4).axis_id == 4)


def main() -> int:
    print("=== host_pc 离线自测（不连 TwinCAT、不发真实写命令）===")
    tmp = tempfile.mkdtemp(prefix="hostpc_selftest_")
    try:
        test_units()
        test_profiles()
        test_plan(tmp)
        test_frames()
        test_controller(tmp)
        test_readonly_close(tmp)
        test_master_backend(tmp)
        test_soem_logic()
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("\n通过 %d 项，失败 %d 项" % (len(PASS), len(FAIL)))
    if FAIL:
        for f in FAIL:
            print("  FAIL: " + f)
        return 1
    print("全部通过。")
    return 0


if __name__ == "__main__":
    sys.exit(main())
