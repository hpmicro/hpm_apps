# -*- coding: utf-8 -*-
"""tkinter 图形界面（Python 自带，零第三方依赖）。

原则：默认不连接、默认只读；界面只显示状态与投递命令，所有 ADS 写操作
都由 controller 的串行工作线程执行；所有 widget 更新都在主线程 after() 里。
"""
from __future__ import annotations

import os
import queue
import threading
import tkinter as tk
from tkinter import ttk, messagebox

from controller import HostController, create_transport, load_config
from cia402 import Units


class HostGui:
    def __init__(self, root: tk.Tk):
        self.root = root
        self.cfg_path = os.path.join(os.path.dirname(__file__), "config.json")
        self.cfg = load_config(self.cfg_path)
        self.ctl: HostController | None = None
        self._log_q: queue.Queue = queue.Queue()
        self._busy = False
        self._closed = False
        self._hist: dict[int, list[float]] = {}

        root.title("四轴 EtherCAT CiA402 从站 · PC 上位机")
        root.geometry("1020x760")
        root.minsize(940, 660)
        self._build_ui()
        root.protocol("WM_DELETE_WINDOW", self._on_close)
        self.root.after(200, self._refresh)
        self._log("就绪。选择后端后点「连接」；默认是只读模式，运动前需「解锁运动」。")

    # ---- 界面 -------------------------------------------------------------

    def _build_ui(self):
        top = ttk.Frame(self.root, padding=8)
        top.pack(fill=tk.X)
        ttk.Label(top, text="后端").grid(row=0, column=0, sticky=tk.W, padx=2)
        self.var_backend = tk.StringVar(value="ads")
        cb = ttk.Combobox(top, textvariable=self.var_backend, width=13,
                          values=("soem", "master", "master-udp", "master-sim",
                                  "ads", "amstcp", "sim"), state="readonly")
        cb.grid(row=0, column=1, padx=2)
        cb.bind("<<ComboboxSelected>>", lambda _e: self._on_backend_change())

        ttk.Label(top, text="NetId").grid(row=0, column=2, sticky=tk.W, padx=2)
        self.var_netid = tk.StringVar(value=self.cfg["net_id"])
        ttk.Entry(top, textvariable=self.var_netid, width=20).grid(row=0, column=3, padx=2)
        ttk.Label(top, text="主机").grid(row=0, column=4, sticky=tk.W, padx=2)
        self.var_host = tk.StringVar(value="127.0.0.1")
        ttk.Entry(top, textvariable=self.var_host, width=14).grid(row=0, column=5, padx=2)
        ttk.Label(top, text="端口").grid(row=0, column=6, sticky=tk.W, padx=2)
        self.var_port = tk.StringVar(value=str(self.cfg["port"]))
        ttk.Entry(top, textvariable=self.var_port, width=7).grid(row=0, column=7, padx=2)

        self.btn_conn = ttk.Button(top, text="连接", command=self._toggle_connect)
        self.btn_conn.grid(row=0, column=8, padx=6)
        self.lbl_conn = ttk.Label(top, text="未连接", foreground="#A32D2D")
        self.lbl_conn.grid(row=0, column=9, padx=4)

        ops = ttk.Frame(self.root, padding=(8, 2))
        ops.pack(fill=tk.X)
        self.btn_arm = ttk.Button(ops, text="解锁运动", command=self._toggle_arm)
        self.btn_arm.pack(side=tk.LEFT, padx=3)
        self.lbl_arm = ttk.Label(ops, text="只读模式", foreground="#185FA5")
        self.lbl_arm.pack(side=tk.LEFT, padx=6)
        ttk.Button(ops, text="四轴 AckError",
                   command=lambda: self._submit("ack_all_errors")).pack(side=tk.LEFT, padx=3)
        ttk.Button(ops, text="全部安全收尾",
                   command=lambda: self._submit("shutdown_all")).pack(side=tk.LEFT, padx=3)
        ttk.Button(ops, text="导出示例轨迹",
                   command=self._export_demo).pack(side=tk.LEFT, padx=3)
        self.btn_estop = tk.Button(ops, text="  急 停  ", bg="#A32D2D",
                                   fg="white", activebackground="#791F1F",
                                   command=self._estop, height=1)
        self.btn_estop.pack(side=tk.RIGHT, padx=6)

        note = ttk.Label(self.root,
                         text="本上位机不是安全设备：硬件急停与电源必须另配。"
                              "停机按 Stop → 等停稳 → 零速定位 → Disable 顺序，确保 0x60FF 归零。",
                         foreground="#5F5E5A", padding=(8, 2))
        note.pack(fill=tk.X)

        self._axes_frame = ttk.LabelFrame(self.root, text="轴状态与命令", padding=8)
        self._axes_frame.pack(fill=tk.BOTH, expand=False, padx=8, pady=4)
        # 初始按 config.json 的 axes 占位；连接后由 ctl.axis_specs 重建（通用方案：自动适配级联/多电机）
        self._build_axes_rows(self.cfg.get("axes", []))
        self._build_tc_panel()

    def _build_axes_rows(self, specs):
        """（重）建轴状态控件。specs 为 [{"id","name","mode",...}] 列表。"""
        frame = self._axes_frame
        for child in list(frame.children.values()):
            child.destroy()
        self.rows = {}
        n = len(specs)
        frame.configure(text="轴状态与命令（%d 轴）" % n)
        for spec in specs:
            aid = int(spec["id"])
            name = str(spec.get("name", "A%d" % aid))
            mode = str(spec.get("mode", "CSV")).upper()
            f = ttk.Frame(frame)
            f.pack(fill=tk.X, pady=3)
            ttk.Label(f, text="A%d %s [%s]" % (aid, name, mode),
                      width=16, anchor=tk.W).pack(side=tk.LEFT)
            vals = {}
            for key, label, w in (("err", "err", 9), ("pos", "pos", 11),
                                  ("vel", "vel", 11), ("setv", "setV", 11)):
                v = tk.StringVar(value="--")
                ttk.Label(f, textvariable=v, width=w, anchor=tk.W).pack(side=tk.LEFT, padx=1)
                vals[key] = v
            self.rows[aid] = {"vals": vals}
            ttk.Label(f, text="v").pack(side=tk.LEFT, padx=(8, 0))
            ev = tk.StringVar(value="1.0")
            ttk.Entry(f, textvariable=ev, width=6).pack(side=tk.LEFT)
            ttk.Button(f, text="Jog+", width=6,
                       command=lambda a=aid, v=ev: self._jog(a, v, 1)).pack(side=tk.LEFT, padx=1)
            ttk.Button(f, text="Jog-", width=6,
                       command=lambda a=aid, v=ev: self._jog(a, v, -1)).pack(side=tk.LEFT, padx=1)
            ttk.Label(f, text="目标").pack(side=tk.LEFT, padx=(8, 0))
            et = tk.StringVar(value="10.0")
            ttk.Entry(f, textvariable=et, width=8).pack(side=tk.LEFT)
            ttk.Button(f, text="定位", width=6,
                       command=lambda a=aid, v=ev, t=et: self._move(a, v, t)).pack(side=tk.LEFT, padx=1)
            ttk.Button(f, text="收尾", width=6,
                       command=lambda a=aid: self._submit("disable_axis", axis_id=a))\
                .pack(side=tk.LEFT, padx=1)
            self.rows[aid]["vel_entry"] = ev
            self.rows[aid]["tgt_entry"] = et

    # ---- TwinCAT 参数面板（编码器位数 / 缩放系数 / 齿轮比） -----------------

    def _build_tc_panel(self):
        """TwinCAT 风格参数面板：轴选择下拉框 + 编码器/缩放/齿轮比字段 + 实时一致性校验。

        默认值取当前工程配置（《CSV速度单位与TwinCAT参数说明.md》的 TwinCAT 模板值）。
        这些参数对「本固件直连」上位机而言，真正影响 mm↔raw 的是机械比例/齿轮比；
        其余 S/Kv/M 仅用于与 TwinCAT 公式的一致性校验（见 cia402.Units.verify_twin_cat）。
        """
        box = ttk.LabelFrame(self.root, text="TwinCAT 参数（编码器/缩放/齿轮比）", padding=8)
        box.pack(fill=tk.X, padx=8, pady=4)

        f0 = ttk.Frame(box)
        f0.pack(fill=tk.X, pady=2)
        ttk.Label(f0, text="配置轴").pack(side=tk.LEFT)
        self.var_tc_axis = tk.StringVar(value="全局(默认)")
        self.cb_tc_axis = ttk.Combobox(f0, textvariable=self.var_tc_axis, width=14,
                                       state="readonly", values=("全局(默认)",))
        self.cb_tc_axis.pack(side=tk.LEFT, padx=4)
        self.cb_tc_axis.bind("<<ComboboxSelected>>", lambda _e: self._tc_load_selected())
        ttk.Button(f0, text="载入当前工程默认", command=self._tc_load_default).pack(side=tk.LEFT, padx=4)
        ttk.Button(f0, text="应用", command=self._tc_apply).pack(side=tk.LEFT, padx=4)

        fields = [
            ("encoder_bits", "编码器位数(enc bits)", "20"),
            ("scale_num", "位置缩放分子 S.num", "0.0001"),
            ("scale_den", "位置缩放分母 S.den", "1"),
            ("kv", "速度缩放 Kv", "1.0"),
            ("pos_scale", "位置输出缩放 PosScale", "1.0"),
            ("nc_mm_per_rev", "机械比例 L(mm/rev)", "1.0"),
            ("gear_ratio", "齿轮比(负载/电机)", "1.0"),
        ]
        self.tc_vars = {}
        grid = ttk.Frame(box)
        grid.pack(fill=tk.X, pady=2)
        for i, (key, label, default) in enumerate(fields):
            r, c = divmod(i, 2)
            ttk.Label(grid, text=label).grid(row=r, column=c * 3, sticky=tk.W, padx=4, pady=2)
            v = tk.StringVar(value=default)
            ttk.Entry(grid, textvariable=v, width=14).grid(row=r, column=c * 3 + 1, padx=2, pady=2)
            self.tc_vars[key] = v

        self.lbl_tc_verify = ttk.Label(
            box, text="一致性校验：默认=当前工程配置（应 OK）", foreground="#5F5E5A")
        self.lbl_tc_verify.pack(fill=tk.X, pady=2)
        self._tc_load_default()

    def _tc_fill(self, u: Units) -> None:
        self.tc_vars["encoder_bits"].set(str(u.encoder_bits))
        self.tc_vars["scale_num"].set(str(u.nc_scale_mm_per_count))
        self.tc_vars["scale_den"].set("1")
        self.tc_vars["kv"].set(str(u.kv))
        self.tc_vars["pos_scale"].set(str(u.pos_scale))
        self.tc_vars["nc_mm_per_rev"].set(str(u.nc_mm_per_rev))
        self.tc_vars["gear_ratio"].set(str(u.gear_ratio))

    def _tc_current_units(self) -> Units:
        try:
            eb = int(float(self.tc_vars["encoder_bits"].get()))
            sn = float(self.tc_vars["scale_num"].get())
            sd = float(self.tc_vars["scale_den"].get()) or 1.0
            kv = float(self.tc_vars["kv"].get())
            ps = float(self.tc_vars["pos_scale"].get())
            l = float(self.tc_vars["nc_mm_per_rev"].get())
            gr = float(self.tc_vars["gear_ratio"].get())
        except ValueError:
            raise ValueError("参数必须是数字")
        s = sn / sd if sd else sn
        u = self.cfg.get("units", {})
        return Units(
            position_units_per_rev=int(u.get("position_units_per_rev", 10000)),
            velocity_raw_per_rps=int(u.get("velocity_raw_per_rps", 80)),
            nc_mm_per_rev=l,
            nc_scale_mm_per_count=s,
            nc_encoder_sub_mask=int(2 ** eb - 1),
            nc_drive_type=int(u.get("nc_drive_type", 16)),
            nc_encoder_type=int(u.get("nc_encoder_type", 19)),
            encoder_bits=eb, kv=kv, pos_scale=ps, gear_ratio=gr)

    def _tc_update_verify(self, u: Units) -> None:
        v = u.verify_twin_cat()
        ok = v["consistent"]
        txt = ("一致性 %s | S=%.2g(推导%.2g) Q_TC=%.3f Q_固件=%.3f Kv=%.3f"
               % ("OK" if ok else "警告", v["S"], v["S_derived"],
                  v["Q_twin_cat"], v["Q_firmware"], v["kv"]))
        self.lbl_tc_verify.configure(text=txt,
                                    foreground=("#0F6E56" if ok else "#A32D2D"))

    def _tc_load_default(self) -> None:
        try:
            u = Units.from_config(self.cfg)
        except Exception:
            u = Units()
        self._tc_fill(u)
        self._tc_update_verify(u)

    def _tc_load_selected(self) -> None:
        if self.ctl is None:
            self._tc_load_default()
            return
        sel = self.var_tc_axis.get()
        if sel == "全局(默认)":
            u = Units.from_config(self.cfg)
        else:
            aid = int(sel.replace("A", ""))
            u = self.ctl.get_axis_units(aid)
        self._tc_fill(u)
        self._tc_update_verify(u)

    def _tc_populate(self) -> None:
        if self.ctl is None:
            return
        ids = ["全局(默认)"] + ["A%d" % a for a in self.ctl.axis_ids]
        self.cb_tc_axis.configure(values=ids)
        self.var_tc_axis.set("全局(默认)")
        self._tc_load_default()

    def _tc_apply(self) -> None:
        if self.ctl is None:
            messagebox.showwarning("未连接", "请先连接后端。")
            return
        try:
            u = self._tc_current_units()
        except ValueError as exc:
            messagebox.showerror("输入错误", str(exc))
            return
        sel = self.var_tc_axis.get()
        if sel == "全局(默认)":
            for aid in self.ctl.axis_ids:
                self.ctl.set_axis_units(aid, u)
        else:
            aid = int(sel.replace("A", ""))
            self.ctl.set_axis_units(aid, u)
        self._tc_update_verify(u)
        self._log("TwinCAT 参数已应用：%s ；%s" % (sel, u.describe()))

        canvas_box = ttk.LabelFrame(self.root, text="速度监视（|vel| / 上限）", padding=6)
        canvas_box.pack(fill=tk.BOTH, expand=True, padx=8, pady=4)
        self.canvas = tk.Canvas(canvas_box, height=110, highlightthickness=0)
        self.canvas.pack(fill=tk.BOTH, expand=True)

        logbox = ttk.LabelFrame(self.root, text="日志", padding=4)
        logbox.pack(fill=tk.BOTH, expand=True, padx=8, pady=4)
        self.txt = tk.Text(logbox, height=9, wrap=tk.WORD, state=tk.DISABLED)
        sb = ttk.Scrollbar(logbox, command=self.txt.yview)
        self.txt.configure(yscrollcommand=sb.set)
        sb.pack(side=tk.RIGHT, fill=tk.Y)
        self.txt.pack(fill=tk.BOTH, expand=True)

    # ---- 连接 / 解锁 ------------------------------------------------------

    def _on_backend_change(self):
        self._log("后端切换为 %s；重新点「连接」生效。" % self.var_backend.get())

    def _toggle_connect(self):
        if self.ctl is not None:
            self._disconnect()
            return
        try:
            self.cfg["net_id"] = self.var_netid.get().strip()
            self.cfg["port"] = int(self.var_port.get())
            mcfg = dict(self.cfg.get("master", {}))
            scfg = dict(self.cfg.get("soem", {}))
            tr = create_transport(
                self.cfg, backend=self.var_backend.get(),
                net_id=self.cfg["net_id"], port=self.cfg["port"],
                host=self.var_host.get().strip(),
                serial_port=mcfg.get("serial_port"),
                baud=mcfg.get("serial_baud"),
                udp_host=mcfg.get("udp_host"),
                ifname=scfg.get("ifname"))
            ctl = HostController(self.cfg, tr,
                                 base_dir=os.path.dirname(self.cfg_path))
            ctl.on_log = lambda m: self._log_q.put(m)
            ctl.on_command_done = self._on_done
            self.ctl = ctl
            self.lbl_conn.configure(text="已连接 · %s" % tr.description,
                                    foreground="#0F6E56")
            self.btn_conn.configure(text="断开")
            self._log("已连接：%s（%s）" % (tr.description, tr.local_address()))
            # 用后端实际发现的轴（含级联/多电机）重建控件
            try:
                self._build_axes_rows(self.ctl.axis_specs)
                self._tc_populate()
            except Exception as exc:
                self._log("重建轴控件失败：%s" % exc)
        except Exception as exc:  # noqa: BLE001
            messagebox.showerror("连接失败", str(exc))
            self._log("连接失败：%s" % exc)

    def _disconnect(self):
        ctl, self.ctl = self.ctl, None
        if ctl:
            try:
                ctl.close()
            except Exception as exc:
                self._log("断开异常：%s" % exc)
        self.lbl_conn.configure(text="未连接", foreground="#A32D2D")
        self.btn_conn.configure(text="连接")
        self.lbl_arm.configure(text="只读模式", foreground="#185FA5")
        # 断开后按 config.json 的 axes 恢复占位控件
        try:
            self._build_axes_rows(self.cfg.get("axes", []))
            self._tc_load_default()
        except Exception as exc:
            self._log("恢复轴控件失败：%s" % exc)
        self._log("已断开。")

    def _toggle_arm(self):
        if self.ctl is None:
            messagebox.showwarning("未连接", "请先连接后端。")
            return
        if self.ctl.armed:
            self.ctl.disarm()
            self.lbl_arm.configure(text="只读模式", foreground="#185FA5")
            self.btn_arm.configure(text="解锁运动")
        else:
            if self.var_backend.get() not in ("sim", "master-sim"):
                ok = messagebox.askyesno(
                    "确认解锁",
                    "将允许向真实电机写命令并启动运动。\n"
                    "请确认：硬件急停可用、轴周围无人、速度不超过 %.1f mm/s。"
                    % float(self.cfg["safety"]["max_velocity_mm_s"]))
                if not ok:
                    return
            self.ctl.arm("GUI 确认")
            self.lbl_arm.configure(text="已解锁（可运动）", foreground="#A32D2D")
            self.btn_arm.configure(text="回到只读")

    # ---- 命令 -------------------------------------------------------------

    def _require(self) -> bool:
        if self.ctl is None:
            messagebox.showwarning("未连接", "请先连接后端。")
            return False
        if not self.ctl.armed:
            messagebox.showwarning("只读模式", "请先点「解锁运动」。")
            return False
        return True

    def _submit(self, method: str, **kwargs):
        if not self._require():
            return
        self._busy = True
        self.ctl.submit(method, **kwargs)
        self._log("投递命令 %s %s" % (method, kwargs))

    def _on_done(self, method: str, err):
        self._busy = False
        self._log_q.put("命令 %s %s" % (method, "完成" if err is None else "失败：%s" % err))

    def _jog(self, axis_id: int, var_vel, sign: int):
        try:
            vel = float(var_vel.get()) * sign
        except ValueError:
            messagebox.showerror("输入错误", "速度必须是数字")
            return
        self._submit("jog", axis_id=axis_id, velocity=vel, duration_s=3.0)

    def _move(self, axis_id: int, var_vel, var_tgt):
        try:
            vel = float(var_vel.get())
            tgt = float(var_tgt.get())
        except ValueError:
            messagebox.showerror("输入错误", "速度/目标必须是数字")
            return
        self._submit("move_abs", axis_id=axis_id, target_mm=tgt, velocity=vel)

    def _estop(self):
        if self.ctl is None:
            messagebox.showwarning("未连接", "请先连接后端。")
            return
        self._log("!! 用户触发急停")
        threading.Thread(target=self.ctl.emergency_stop, daemon=True).start()
        self.lbl_arm.configure(text="只读模式", foreground="#185FA5")
        self.btn_arm.configure(text="解锁运动")

    def _export_demo(self):
        if self.ctl is None:
            messagebox.showwarning("未连接", "请先连接后端。")
            return
        from motion import Waypoint
        try:
            start = {a: self.ctl.status(a).pos_mm for a in self.ctl.axis_ids}
            ids = self.ctl.axis_ids
            wps = [
                Waypoint({ids[0]: start[ids[0]] + 10.0}, 2.0, "X+"),
                Waypoint({ids[0]: start[ids[0]] + 10.0,
                          ids[1]: start[ids[1]] + 5.0}, 2.0, "XY+"),
                Waypoint(start, 2.0, "回原点"),
            ]
            plan = self.ctl.make_plan(wps, jerk=True)
            path = self.ctl.export_plan(plan, "gui_demo.csv")
            self._log("轨迹已导出：%s（%s）" % (path, plan.summary()))
            messagebox.showinfo("导出完成", "%s\n%s" % (path, plan.summary()))
        except Exception as exc:  # noqa: BLE001
            messagebox.showerror("导出失败", str(exc))

    # ---- 刷新 / 日志 ------------------------------------------------------

    def _log(self, msg: str):
        self._log_q.put(msg)

    def _drain_log(self):
        try:
            while True:
                msg = self._log_q.get_nowait()
                self.txt.configure(state=tk.NORMAL)
                self.txt.insert(tk.END, msg + "\n")
                self.txt.see(tk.END)
                self.txt.configure(state=tk.DISABLED)
        except queue.Empty:
            pass

    def _draw_bars(self, states: dict):
        c = self.canvas
        c.delete("all")
        w = max(300, c.winfo_width())
        h = max(80, c.winfo_height())
        vmax = float(self.cfg["safety"]["max_velocity_mm_s"])
        axes = sorted(states)
        if not axes:
            return
        row_h = h / len(axes)
        colors = ("#378ADD", "#1D9E75", "#BA7517", "#D4537E")
        for i, aid in enumerate(axes):
            y = i * row_h + row_h / 2
            c.create_text(10, y, text="A%d" % aid, anchor=tk.W,
                          fill="#444441", font=("", 10))
            x0, x1 = 55, w - 90
            c.create_rectangle(x0, y - 8, x1, y + 8, fill="#F1EFE8", outline="")
            frac = min(1.0, abs(states[aid].vel_mm_s) / vmax)
            c.create_rectangle(x0, y - 8, x0 + (x1 - x0) * frac, y + 8,
                               fill=colors[i % len(colors)], outline="")
            c.create_text(x1 + 8, y, anchor=tk.W, fill="#444441",
                          font=("", 10),
                          text="%+.3f mm/s" % states[aid].vel_mm_s)

    def _refresh(self):
        if self._closed:
            return
        self._drain_log()
        if self.ctl is not None:
            states = self.ctl.last_status()
            for aid, st in states.items():
                row = self.rows.get(aid)
                if not row:
                    continue
                row["vals"]["err"].set(str(st.error))
                row["vals"]["pos"].set("%.3f" % st.pos_mm)
                row["vals"]["vel"].set("%.3f" % st.vel_mm_s)
                row["vals"]["setv"].set("%.3f" % st.set_vel_mm_s)
            self._draw_bars(states)
        self.root.after(250, self._refresh)

    def _on_close(self):
        self._closed = True
        if self.ctl is not None:
            self._disconnect()
        self.root.destroy()


def main():
    root = tk.Tk()
    HostGui(root)
    root.mainloop()


if __name__ == "__main__":
    main()
