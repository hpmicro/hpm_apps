# -*- coding: utf-8 -*-
"""命令行接口。默认只读；所有写操作必须显式加 --arm。

示例：
    python host_app.py status                       # 纯只读，最安全
    python host_app.py probe --backend amstcp       # 排查纯 TCP 后端路由
    python host_app.py ack --arm                    # 四轴 AckError
    python host_app.py jog --axis 1 --vel 1 --sec 3 --arm
    python host_app.py move --axis 3 --target 10 --vel 1 --arm
    python host_app.py outback --axis 1 --vel 1 --out 3 --pause 1 --arm
    python host_app.py plan --demo --export demo.csv
    python host_app.py status --backend sim         # 离线模拟
    python host_app.py status --backend master-sim  # 模拟 MCU 主站（无 TwinCAT）
    python host_app.py status --backend master --serial-port COM3  # 真机主站
"""
from __future__ import annotations

import argparse
import json
import os
import sys

from cia402 import describe_nc_error
from controller import (HostController, SafetyError, create_transport,
                        load_config)
from motion import Waypoint

COMMANDS = ("status", "probe", "ack", "enable", "disable",
            "jog", "move", "outback", "plan")


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(
        prog="host_app.py",
        description="四轴 CiA402 从站 PC 上位机（交付链路 master* 连 MCU 主站、不依赖 TwinCAT；"
                    "ads/amstcp 为旧环境 legacy 后端）")
    p.add_argument("command", nargs="?", default="status", choices=COMMANDS)
    p.add_argument("--config", default="", help="配置文件路径，默认同目录 config.json")
    p.add_argument("--backend", default="ads",
                   choices=("soem", "master", "master-serial", "master-udp",
                            "master-sim", "ads", "amstcp", "sim"),
                   help="soem=PC 直连 EtherCAT 主站（无 TwinCAT/无 MCU）；"
                        "master*=连 MCU CherryECAT 主站（无 TwinCAT）；"
                        "ads=本机 TcAdsDll；amstcp=纯 Python ADS TCP；sim=离线模拟")
    p.add_argument("--netid", default="", help="目标 AMS NetId")
    p.add_argument("--port", type=int, default=None, help="目标 ADS 端口，默认 500 (NC)")
    p.add_argument("--host", default="127.0.0.1", help="amstcp 主站 IP / master-udp 目标 IP")
    p.add_argument("--serial-port", default="", help="master 后端桥接串口，例如 COM3")
    p.add_argument("--baud", type=int, default=None, help="master 后端串口波特率，默认 921600")
    p.add_argument("--udp-host", default="", help="master-udp 目标 MCU IP")
    p.add_argument("--ifname", default="", help="soem 后端网卡名（Npcap 格式），默认自动选 Realtek GbE")
    p.add_argument("--source-netid", default="", help="amstcp 后端本机 NetId（需登记到主站路由表）")
    p.add_argument("--dll", default="", help="TcAdsDll.dll 路径")
    p.add_argument("--sim-error", type=int, default=0,
                   help="sim 后端初始 NC 错误码，例如 17510")
    p.add_argument("--arm", action="store_true",
                   help="显式解锁写操作；不加则所有命令只读")
    p.add_argument("--axis", type=int, default=1)
    p.add_argument("--vel", type=float, default=1.0, help="速度 mm/s（≈ r/s）")
    p.add_argument("--sec", type=float, default=3.0, help="jog 时长秒")
    p.add_argument("--target", type=float, default=None, help="move 目标位置 mm")
    p.add_argument("--dist", type=float, default=None, help="CSP 轴 jog 定位步长 mm")
    p.add_argument("--out", type=float, default=3.0, help="outback 单程时长秒")
    p.add_argument("--pause", type=float, default=1.0, help="outback 中间停顿秒")
    p.add_argument("--demo", action="store_true", help="plan：生成四轴示例轨迹")
    p.add_argument("--export", default="", help="plan：导出 CSV 文件名")
    p.add_argument("--no-jerk", action="store_true", help="plan：用梯形而非 S 曲线")
    p.add_argument("--json", action="store_true", help="status：以 JSON 输出")
    return p


def _make_controller(args, cfg_path: str):
    cfg = load_config(cfg_path)
    tr = create_transport(
        cfg, backend=args.backend, sim_initial_error=args.sim_error,
        net_id=args.netid or None, port=args.port,
        dll_path=args.dll or None, host=args.host,
        source_net_id=args.source_netid or None,
        serial_port=args.serial_port or None, baud=args.baud,
        udp_host=args.udp_host or None,
        ifname=args.ifname or None)
    ctl = HostController(cfg, tr, base_dir=os.path.dirname(os.path.abspath(cfg_path)))
    return cfg, ctl


def _print_status(states: dict, as_json: bool) -> None:
    if as_json:
        print(json.dumps({str(k): v.as_dict() for k, v in states.items()},
                         ensure_ascii=False, indent=2))
        return
    print("轴   名称  模式   错误码      位置(mm)     速度(mm/s)  设定速度(mm/s)")
    print("-" * 78)
    for aid in sorted(states):
        s = states[aid]
        print("%-4d %-5s %-5s  %-10d  %11.4f  %11.4f  %13.4f" %
              (aid, s.name, s.mode, s.error, s.pos_mm, s.vel_mm_s,
               s.set_vel_mm_s))
    print("-" * 78)
    for aid in sorted(states):
        if states[aid].error != 0:
            print("  A%d: %s" % (aid, describe_nc_error(states[aid].error)))
    bad = [a for a, s in states.items() if s.error != 0]
    print("状态：%s" % ("有错误，运动命令会被拒绝（先执行 ack --arm）" if bad
                      else "四轴无 NC 错误"))
    print("提示：setVel 为 NC 下发的速度给定；停机后应为 0（0x60FF 归零）。")


def _cmd_probe(args) -> int:
    if args.backend.startswith("master") or args.backend == "soem":
        cfg_path = args.config or os.path.join(os.path.dirname(__file__), "config.json")
        ctl = None
        try:
            _cfg, ctl = _make_controller(args, cfg_path)
            view = ctl.tr.master_state
            print("后端 = %s   链路 = %s" %
                  (ctl.tr.description, ctl.tr.local_address()))
            print("主站状态 = %d (4=OP)  从站数 = %d  WKC = %d/%d  周期计数 = %d" %
                  (view.state, view.slave_count, view.wkc_actual,
                   view.wkc_expected, view.cycle_count))
            print("error_flags = 0x%08X  AL Status = 0x%08X" %
                  (view.error_flags, view.al_status))
            _print_status(ctl.status_all(), False)
            if view.state != 4:
                print("排错：主站未进 OP —— 检查网线、从站供电、"
                      "ESI/SII ProductCode 0x00000009、DC AssignActivate 0x300。")
                return 1
            return 0
        finally:
            if ctl is not None:
                ctl.close()
    if args.backend == "amstcp":
        from ams_tcp import probe
        r = probe(args.netid or "192.168.11.57.1.1",
                  args.port or 500, host=args.host,
                  source_net_id=args.source_netid or None, timeout_s=2.0)
        print(json.dumps(r, ensure_ascii=False, indent=2))
        if not r.get("ok"):
            print("排错：确认主站 TwinCAT 处于 Run 模式、48898 端口放行、"
                  "并在 TwinCAT Router 里加入本客户端的 AmsNetId 路由。")
            print("0x12 = Port disabled（TwinCAT 系统服务/目标端口不可用）；"
                  "0x07 = 路由不存在。")
            return 1
        return 0
    # ads / sim 后端：探测就是读一次状态
    cfg_path = args.config or os.path.join(os.path.dirname(__file__), "config.json")
    _cfg, ctl = _make_controller(args, cfg_path)
    try:
        print("后端 = %s   本机 = %s" % (ctl.tr.description, ctl.tr.local_address()))
        _print_status(ctl.status_all(), False)
        return 0
    finally:
        ctl.close()


def _demo_plan(ctl, jerk: bool):
    start = {a: ctl.status(a).pos_mm for a in ctl.axis_ids}
    ids = ctl.axis_ids[:4]
    n = len(ids)
    wps = [
        Waypoint({ids[0]: start[ids[0]] + 10.0}, 2.0, "X+"),
    ]
    if n >= 2:
        wps.append(Waypoint({ids[0]: start[ids[0]] + 10.0,
                             ids[1]: start[ids[1]] + 5.0}, 2.0, "XY+"))
    if n >= 3:
        back = {ids[0]: start[ids[0]], ids[1]: start[ids[1]] + 5.0,
                ids[2]: start[ids[2]] + 3.0}
        if n >= 4:
            back[ids[3]] = start[ids[3]] + 2.0
        wps.append(Waypoint(back, 1.5, "回程"))
    wps.append(Waypoint(start, 2.0, "回原点"))
    return ctl.make_plan(wps, jerk=jerk)


def main(argv=None) -> int:
    args = build_parser().parse_args(argv)
    cfg_path = args.config or os.path.join(os.path.dirname(__file__), "config.json")
    if not os.path.isfile(cfg_path):
        print("找不到配置文件：%s" % cfg_path)
        return 2

    if args.command == "probe":
        return _cmd_probe(args)

    try:
        _cfg, ctl = _make_controller(args, cfg_path)
    except Exception as exc:  # noqa: BLE001
        print("连接失败：%s" % exc)
        print("提示：先用 --backend sim 离线验证；或用 --backend amstcp "
              "连远端 TwinCAT 主站（需在 Router 加路由）。")
        return 2

    try:
        cmd = args.command
        if cmd == "status":
            _print_status(ctl.status_all(), args.json)
            return 0

        if cmd == "plan":
            plan = _demo_plan(ctl, jerk=not args.no_jerk) if args.demo \
                else ctl.make_plan([], jerk=not args.no_jerk)
            if not plan.segments:
                print("没有轨迹段。加 --demo 生成示例，或在代码里构造 Waypoint 列表。")
                return 1
            name = args.export or "trajectory.csv"
            path = ctl.export_plan(plan, name)
            print("轨迹：%s" % plan.summary())
            print("导出：%s" % path)
            print("说明：这是 1 ms 周期目标表（含 0x607A/0x60FF 原始值），"
                  "供 SOEM/CherryECAT 主站消费；ADS 后端不能周期下发。")
            return 0

        # 以下都是写操作
        if not args.arm:
            print("拒绝：这是写操作，必须显式加 --arm（当前为只读模式）。")
            return 3
        ctl.arm("CLI --arm")

        if cmd == "ack":
            after = ctl.ack_all_errors()
            print("AckError 后错误码：%s" % after)
        elif cmd == "enable":
            ctl.enable_axis(args.axis)
            print("A%d 已三使能（未启动运动）" % args.axis)
        elif cmd == "disable":
            ctl.disable_axis(args.axis)
            print("A%d 已安全收尾" % args.axis)
        elif cmd == "jog":
            ctl.jog(args.axis, args.vel, args.sec,
                    distance_mm=args.dist)
            print("A%d JOG 完成" % args.axis)
        elif cmd == "move":
            if args.target is None:
                print("move 需要 --target")
                return 1
            ctl.move_abs(args.axis, args.target, args.vel)
            print("A%d MOVE 完成" % args.axis)
        elif cmd == "outback":
            ctl.outback(args.axis, args.vel, args.out, args.pause,
                        move_dist_mm=args.dist)
            print("A%d OUTBACK 完成" % args.axis)
        else:
            print("未知命令：%s" % cmd)
            return 1
        _print_status(ctl.status_all(), False)
        return 0
    except SafetyError as exc:
        print("安全联锁：%s" % exc)
        return 4
    except Exception as exc:  # noqa: BLE001
        print("命令失败：%s: %s" % (type(exc).__name__, exc))
        return 5
    finally:
        ctl.close()


if __name__ == "__main__":
    sys.exit(main())
