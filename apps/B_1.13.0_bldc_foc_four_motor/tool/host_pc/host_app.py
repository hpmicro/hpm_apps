# -*- coding: utf-8 -*-
"""四轴 EtherCAT CiA402 从站 PC 上位机入口。

    python host_app.py                    # 图形界面（默认不连接）
    python host_app.py gui                # 图形界面
    python host_app.py status             # 命令行：只读状态
    python host_app.py --cli status       # 同上
    python host_app.py selftest 不可用 → 用 python selftest.py
"""
from __future__ import annotations

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))


def main() -> int:
    # 确保中文错误信息在 Windows 控制台正确显示（避免乱码 traceback）
    try:
        if hasattr(sys.stdout, "reconfigure"):
            sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        if hasattr(sys.stderr, "reconfigure"):
            sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass
    args = sys.argv[1:]
    if args and args[0] == "--cli":
        args = args[1:]
    if not args or args[0] == "gui":
        try:
            from gui import main as gui_main
        except ImportError as exc:
            print("tkinter 不可用：%s\n可改用命令行：python host_app.py status" % exc)
            return 2
        gui_main()
        return 0
    from cli import main as cli_main
    try:
        return cli_main(args)
    except Exception as exc:  # noqa: BLE001
        print("运行出错：%s" % exc)
        return 1


if __name__ == "__main__":
    sys.exit(main())
