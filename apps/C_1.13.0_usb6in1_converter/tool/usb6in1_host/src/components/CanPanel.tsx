// CAN panel: frame TX/RX + mode/baudrate config + bus status.
// The page renders even when disconnected (controls disabled), matching
// the other tunnel panels. RX frames arrive as "can-rx" events.

import { useEffect, useRef, useState } from "react";
import { useAppStore } from "../store/useAppStore";
import { parseHexInput, useUartStore } from "../store/useUartStore";
import * as canApi from "../api/can";
import * as slaveApi from "../api/slave";
import type { CanConfigResp, CanEvent, CanRxEvent, CanStatusResp } from "../types";

/** MCAN3 pin mapping (PY04/PY05, J9 header). */
const CAN_PIN_INFO = "MCAN3 · PY04(RXD)/PY05(TXD) · CANH=J9[3] · CANL=J9[1]";

const MODE_LABELS: [number, string][] = [
  [canApi.CAN_MODE.NORMAL, "正常"],
  [canApi.CAN_MODE.LOOPBACK_INTERNAL, "内部回环"],
  [canApi.CAN_MODE.LISTEN_ONLY, "只听"],
];

const BAUD_OPTIONS = [125000, 250000, 500000, 1000000];
const DATA_BAUD_OPTIONS = [125000, 250000, 500000, 1000000, 2000000, 4000000, 5000000, 8000000];

/** Format a baudrate value (1M / 500k / 4M...). */
const fmtBaud = (b: number) => (b >= 1000000 ? `${(b / 1000000).toFixed(b % 1000000 ? 1 : 0)}M` : `${b / 1000}k`);

/** One row in the scrollable list: a bus frame or a bus event. */
interface RxEntry {
  kind: "rx" | "evt";
  /** Firmware timestamp (µs since boot); 0 = not available. */
  ts_us: number;
  /** Host arrival time, used when the firmware timestamp is 0. */
  arrived: string;
  // kind === "rx"
  id?: number;
  ext?: boolean;
  rtr?: boolean;
  canfd?: boolean;
  brs?: boolean;
  data?: number[];
  // kind === "evt"
  evt?: CanEvent;
}

const MAX_RX_ROWS = 200;

/** Bus activity from MCAN PSR.ACT (0..3). */
const ACTIVITY_LABELS = ["同步中", "空闲", "接收中", "发送中"];

/** Human-readable text for a bus event row. */
function evtText(e: CanEvent): string {
  const tec = (e.value >> 8) & 0xff;
  const rec = e.value & 0xff;
  switch (e.kind) {
    case canApi.CAN_EVT.RX_OVERFLOW:
      return `RX 溢出：累计丢失 ${e.value} 帧（读取太慢）`;
    case canApi.CAN_EVT.BUS_OFF:
      if (e.code === 1) return `退出 bus-off（TEC=${tec} REC=${rec}）`;
      return `进入 bus-off（TEC=${tec} REC=${rec}）— 检查接线/波特率/终端电阻`;
    case canApi.CAN_EVT.ERR_WARNING:
      if (e.code === 1) return `解除错误警告（TEC=${tec} REC=${rec}）`;
      return `错误警告（TEC=${tec} REC=${rec}）`;
    case canApi.CAN_EVT.ERR_PASSIVE:
      if (e.code === 1) return `退出错误被动（TEC=${tec} REC=${rec}）`;
      return `错误被动（TEC=${tec} REC=${rec}）`;
    default:
      return `事件 type=${e.kind} code=${e.code} value=${e.value}`;
  }
}

/** Format a firmware timestamp (µs) as seconds with microsecond precision. */
const fmtTs = (us: number) => `${(us / 1_000_000).toFixed(6)}s`;

export function CanPanel() {
  const connected = useAppStore((s) => s.connected);
  const [cfg, setCfg] = useState<CanConfigResp | null>(null);
  const [status, setStatus] = useState<CanStatusResp | null>(null);
  const [mode, setMode] = useState<number>(canApi.CAN_MODE.NORMAL);
  const [baud, setBaud] = useState(500000);
  const [canfd, setCanfd] = useState(false);
  const [dataBaud, setDataBaud] = useState(4000000);
  const [idText, setIdText] = useState("123");
  const [ext, setExt] = useState(false);
  const [dataText, setDataText] = useState("11 22 33 44 55 66 77 88");
  const [rxList, setRxList] = useState<RxEntry[]>([]);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [info, setInfo] = useState<string | null>(null);
  const listRef = useRef<HTMLDivElement>(null);
  const infoTimer = useRef<number | undefined>(undefined);

  // Subscribe to RX frames + bus events once on mount.
  // Note: under StrictMode the effect runs twice and listen() is async, so the
  // `disposed` flag unregisters the first listener after it registers. Without
  // it a single can-rx event is rendered twice (one row per leaked listener).
  useEffect(() => {
    let disposed = false;
    let unlistenRx: (() => void) | undefined;
    let unlistenEvt: (() => void) | undefined;

    const push = (entry: RxEntry) =>
      setRxList((prev) => {
        const next = [...prev, entry];
        return next.length > MAX_RX_ROWS ? next.slice(next.length - MAX_RX_ROWS) : next;
      });

    canApi
      .onCanRx((e: CanRxEvent) => {
        push({
          kind: "rx",
          ts_us: e.ts_us,
          arrived: new Date().toLocaleTimeString(),
          id: e.id,
          ext: e.ext,
          rtr: e.rtr,
          canfd: e.canfd,
          brs: e.brs,
          data: e.data,
        });
      })
      .then((u) => {
        if (disposed) u();
        else unlistenRx = u;
      })
      .catch(() => {});

    canApi
      .onCanEvent((e: CanEvent) => {
        push({
          kind: "evt",
          ts_us: e.ts_us,
          arrived: new Date().toLocaleTimeString(),
          evt: e,
        });
      })
      .then((u) => {
        if (disposed) u();
        else unlistenEvt = u;
      })
      .catch(() => {});

    return () => {
      disposed = true;
      unlistenRx?.();
      unlistenEvt?.();
    };
  }, []);

  // Clear the transient "sent" note timer on unmount.
  useEffect(() => () => window.clearTimeout(infoTimer.current), []);

  // Pull config + status when the device connects (also starts the
  // Rust IN-endpoint reader for this session).
  useEffect(() => {
    if (!connected) return;
    canApi
      .canConfig()
      .then((c) => {
        setCfg(c);
        setMode(c.mode);
        setBaud(c.baudrate);
        setCanfd(c.canfd);
        setDataBaud(c.baudrate_fd);
      })
      .catch(() => {});
    canApi.canStatus().then(setStatus).catch(() => {});
  }, [connected]);

  // Keep the frame list scrolled to the newest entry.
  useEffect(() => {
    if (listRef.current) {
      listRef.current.scrollTop = listRef.current.scrollHeight;
    }
  }, [rxList]);

  // Poll the status line while connected. Without this the counters look
  // frozen: frames keep arriving (the list grows) but TX/RX/上线/溢出 only
  // changed when the user happened to press 刷新状态 - which reads as a bug.
  useEffect(() => {
    if (!connected || busy) return;
    const tick = () => {
      canApi
        .canStatus()
        .then(setStatus)
        .catch(() => {});
    };
    const timer = setInterval(tick, 1000);
    return () => clearInterval(timer);
  }, [connected, busy]);

  // BRS is derived, not a user choice: it only makes sense for FD frames whose
  // data phase is faster than the arbitration phase. (Sending FD frames without
  // BRS is legal but pointless - the frame would run at the nominal rate.)
  const brs = canfd && dataBaud > baud;

  const applyConfig = async () => {
    if (!connected || busy) return;
    if (canfd && dataBaud < baud) {
      setError("CAN FD 数据段速率需大于或等于仲裁段速率");
      return;
    }
    setBusy(true);
    setError(null);
    setInfo(null);
    window.clearTimeout(infoTimer.current);
    const syncSlave = useUartStore.getState().open;
    let previous: CanConfigResp | null = null;
    let pauseAttempted = false;
    let configStarted = false;
    const requireSync = (result: slaveApi.SyncResult, action: string) => {
      if (result !== "ok") throw new Error(`${action}：${slaveApi.syncMessage(result)}`);
    };
    try {
      previous = await canApi.canConfig();
      if (syncSlave) {
        pauseAttempted = true;
        requireSync(await slaveApi.pauseCan(), "暂停从机失败");
      }
      configStarted = true;
      await canApi.canConfigureAll({
        mode: syncSlave ? canApi.CAN_MODE.LISTEN_ONLY : mode,
        baudrate: baud,
        canfd,
        baudrate_fd: dataBaud,
      });
      if (syncSlave) {
        requireSync(await slaveApi.syncCanConfig(baud, canfd, dataBaud), "配置从机失败");
        await canApi.canConfig(mode);
        requireSync(await slaveApi.resumeCan(), "恢复从机失败");
      }
      const c = await canApi.canConfig();
      if (c.mode !== mode || c.baudrate !== baud || c.canfd !== canfd || c.baudrate_fd !== dataBaud) {
        throw new Error("主机 CAN 最终参数回读与请求不一致");
      }
      setCfg(c);
      setMode(c.mode);
      setBaud(c.baudrate);
      setCanfd(c.canfd);
      setDataBaud(c.baudrate_fd);
      setStatus(await canApi.canStatus());
      setInfo(syncSlave ? "配置已生效 · 从机已同步并恢复" : "主机配置已生效 · UART 未打开，从机需单独配置");
      window.clearTimeout(infoTimer.current);
      infoTimer.current = window.setTimeout(() => setInfo(null), 3000);
    } catch (e) {
      let recovery = "";
      try {
        if (configStarted && previous) {
          if (syncSlave) requireSync(await slaveApi.pauseCan(), "回退前暂停从机失败");
          await canApi.canConfigureAll({ ...previous, mode: syncSlave ? canApi.CAN_MODE.LISTEN_ONLY : previous.mode });
          if (syncSlave) {
            requireSync(await slaveApi.syncCanConfig(previous.baudrate, previous.canfd, previous.baudrate_fd), "回退从机失败");
            await canApi.canConfig(previous.mode);
          }
        }
        if (pauseAttempted) requireSync(await slaveApi.resumeCan(), "恢复从机失败");
        if (configStarted) recovery = "，已恢复切换前的配置";
      } catch (restoreError) {
        recovery = `；恢复未完成：${String(restoreError)}。请恢复连接后重试应用配置或复位两板`;
      }
      const [actual, currentStatus] = await Promise.allSettled([canApi.canConfig(), canApi.canStatus()]);
      setCfg(actual.status === "fulfilled" ? actual.value : null);
      setStatus(currentStatus.status === "fulfilled" ? currentStatus.value : null);
      setError(`${String(e)}${recovery}`);
    } finally {
      setBusy(false);
    }
  };

  // Mode is applied immediately: it is a low-frequency, side-effect-free
  // switch, and making the user press 应用配置 as well was a real trap (the
  // dropdown looked applied while the controller stayed in the old mode).
  // Baudrate / FD / data rate keep the explicit 应用配置 step.
  const applyMode = async (next: number) => {
    if (busy) return;
    setMode(next);
    if (!connected) return;
    setBusy(true);
    setError(null);
    try {
      const c = await canApi.canConfig(next, undefined, undefined, undefined);
      setCfg(c);
      setStatus(await canApi.canStatus());
    } catch (e) {
      setError(String(e));
    } finally {
      setBusy(false);
    }
  };

  const refreshStatus = async () => {
    if (!connected) return;
    setBusy(true);
    setError(null);
    try {
      setStatus(await canApi.canStatus());
    } catch (e) {
      setError(String(e));
    } finally {
      setBusy(false);
    }
  };

  const send = async () => {
    if (!connected || busy) return;
    const id = parseInt(idText, 16);
    if (!Number.isInteger(id) || id < 0 || id > 0x1fffffff) {
      setError("ID 无效：标准帧 ≤0x7FF，扩展帧 ≤0x1FFFFFFF");
      return;
    }
    const data = parseHexInput(dataText);
    if (data === null) {
      setError("HEX 输入无效：请用空格分隔的十六进制字节，如 11 22 33 44");
      return;
    }
    const maxLen = canfd ? 64 : 8;
    if (data.length > maxLen) {
      setError(`CAN${canfd ? " FD" : ""} 数据最多 ${maxLen} 字节`);
      return;
    }
    setBusy(true);
    setError(null);
    try {
      await canApi.canTx({ ext, rtr: false, canfd, brs, id, data });
      // Give immediate feedback: refresh bus stats and show a short note.
      setStatus(await canApi.canStatus());
      setInfo("已发送");
      window.clearTimeout(infoTimer.current);
      infoTimer.current = window.setTimeout(() => setInfo(null), 2000);
    } catch (e) {
      setError(String(e));
    } finally {
      setBusy(false);
    }
  };

  const fmtData = (d: number[]) => {
    if (d.length === 0) return "—";
    return d.map((b) => b.toString(16).toUpperCase().padStart(2, "0")).join(" ");
  };

  return (
    <div className="can">
      {/* Config row: node mode + baudrate + pin mapping */}
      <div className="can-bar">
        <div className="can-ctrl">
          <label>模式</label>
          <select value={mode} onChange={(e) => applyMode(Number(e.target.value))} disabled={!connected || busy}>
            {MODE_LABELS.map(([v, label]) => (
              <option key={v} value={v}>
                {label}
              </option>
            ))}
          </select>
        </div>
        <div className="can-ctrl">
          <label>波特率</label>
          <select value={baud} onChange={(e) => setBaud(Number(e.target.value))} disabled={!connected || busy}>
            {BAUD_OPTIONS.map((b) => (
              <option key={b} value={b}>
                {fmtBaud(b)}
              </option>
            ))}
          </select>
        </div>
        <label className="can-check">
          <input
            type="checkbox"
            checked={canfd}
            onChange={(e) => setCanfd(e.target.checked)}
            disabled={!connected || busy}
          />
          CAN FD
        </label>
        {canfd && (
          <div className="can-ctrl">
            <label>数据段</label>
            <select value={dataBaud} onChange={(e) => setDataBaud(Number(e.target.value))} disabled={!connected || busy}>
              {DATA_BAUD_OPTIONS.map((b) => (
                <option key={b} value={b}>
                  {fmtBaud(b)}
                </option>
              ))}
            </select>
          </div>
        )}
        <div className="can-ctrl">
          <button className="primary" onClick={applyConfig} disabled={!connected || busy}>
            应用配置
          </button>
        </div>
        <div className="can-ctrl">
          <button onClick={refreshStatus} disabled={!connected || busy}>
            刷新状态
          </button>
        </div>
      </div>
      <div className="can-pin">{CAN_PIN_INFO}</div>

      {/* Bus status line */}
      {status && (
        <div className="can-status">
          TX {status.tx_cnt} · 上线 {status.tx_done} · RX {status.rx_cnt} · 溢出 {status.rx_lost} · 丢弃{" "}
          {status.drop} · 发送错误 {status.tx_err} · 接收错误 {status.rx_err} ·{" "}
          {ACTIVITY_LABELS[status.activity] ?? `活动 ${status.activity}`}
        </div>
      )}

      {/* Frame + event list */}
      <div className="uart-recv can-recv" ref={listRef}>
        {rxList.length === 0 ? (
          <span className="placeholder">暂无帧</span>
        ) : (
          rxList.map((r, i) =>
            r.kind === "evt" ? (
              <div className="can-row can-row-evt" key={i}>
                <span className="can-row-ts">{r.ts_us ? fmtTs(r.ts_us) : r.arrived}</span>
                <span className="can-row-data">⚠ {r.evt ? evtText(r.evt) : ""}</span>
              </div>
            ) : (
              <div className="can-row" key={i}>
                <span className="can-row-ts">{r.ts_us ? fmtTs(r.ts_us) : r.arrived}</span>
                <span className="can-row-id">
                  {r.ext ? "EXT" : "STD"} {r.rtr ? "RTR " : ""}
                  {r.canfd ? (r.brs ? "FD/BRS " : "FD ") : ""}0x{r.id?.toString(16).toUpperCase()}
                </span>
                <span className="can-row-data">{fmtData(r.data ?? [])}</span>
              </div>
            ),
          )
        )}
      </div>
      <div className="uart-recv-ctrl">
        <button onClick={() => setRxList([])} disabled={rxList.length === 0}>
          清空列表
        </button>
      </div>

      {/* Send area */}
      <div className="can-send">
        <div className="can-send-row">
          <div className="can-ctrl">
            <label>ID(hex)</label>
            <input
              value={idText}
              onChange={(e) => setIdText(e.target.value)}
              disabled={!connected || busy}
              className="can-id-input"
            />
          </div>
          <label className="can-check">
            <input type="checkbox" checked={ext} onChange={(e) => setExt(e.target.checked)} disabled={!connected || busy} />
            扩展帧
          </label>
          {/* RTR (remote frame) is deliberately not offered: it is effectively
              obsolete in modern designs. The protocol flag stays available for
              anyone who needs it (see proto::can::CAN_FLAG_RTR). */}
        </div>
        <div className="can-send-row">
          <textarea
            value={dataText}
            placeholder={`数据（hex，≤${canfd ? 64 : 8} 字节），如 11 22 33 44…`}
            onChange={(e) => setDataText(e.target.value)}
            onKeyDown={(e) => {
              if (e.key === "Enter" && !e.shiftKey) {
                e.preventDefault();
                send();
              }
            }}
            rows={2}
            disabled={!connected || busy}
          />
        </div>
        <div className="can-send-ctrl">
          <button className="primary" onClick={() => send()} disabled={!connected || busy}>
            发送
          </button>
          <span className="can-hint">
            当前配置：{cfg ? MODE_LABELS.find(([v]) => v === cfg.mode)?.[1] : "—"} ·{" "}
            {cfg ? fmtBaud(cfg.baudrate) : "—"}
            {cfg?.canfd ? ` · FD(data ${fmtBaud(cfg.baudrate_fd)})` : ""}
            {cfg?.canfd ? (brs ? " · BRS 自动" : " · 数据段=仲裁段，无 BRS") : ""}
          </span>
        </div>
      </div>

      {error && <div className="error-banner">{error}</div>}
      {info && <div className="ok-note">{info}</div>}
    </div>
  );
}
