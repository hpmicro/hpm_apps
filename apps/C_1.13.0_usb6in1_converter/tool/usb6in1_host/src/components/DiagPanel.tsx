// Diagnostics panel: error counters and link health for the three tunnels that
// can actually fail silently (UART bridge, I2C bus, SPI link).
//
// The UART counters come from the SYS channel (TUN_ID 0x00) because the UART
// tunnel is a plain CDC byte pipe without a frame protocol; SPI/I2C counters are
// appended to their own STATUS responses. `null` means the connected firmware
// predates the counters, which is shown explicitly instead of as zeros.

import { useCallback, useEffect, useState } from "react";
import { useAppStore } from "../store/useAppStore";
import * as diagApi from "../api/diag";
import * as i2cApi from "../api/i2c";
import * as canApi from "../api/can";
import type { CanConfigResp, CanStatusResp, I2cStats, SpiStats, SysStats } from "../types";

/** UART RX ring size in the firmware (uart_dma.h); used for the backlog gauge. */
const UART_RING_BYTES = 16384;

const fmt = (n: number | undefined | null) =>
  n === undefined || n === null ? "—" : n.toLocaleString("en-US");

/** CAN node mode names (match firmware CAN_SUB_MODE; 2 was removed). */
const CAN_MODE_LABELS: Record<number, string> = {
  0: "正常",
  1: "内部回环",
  3: "只听",
};

/** MCAN PSR.ACT activity code. */
const CAN_ACTIVITY_LABELS: Record<number, string> = {
  0: "同步中",
  1: "空闲",
  2: "接收中",
  3: "发送中",
};

export function DiagPanel() {
  const connected = useAppStore((s) => s.connected);
  const [sys, setSys] = useState<SysStats | null>(null);
  /** undefined = not fetched yet, null = firmware has no counters */
  const [spi, setSpi] = useState<SpiStats | null | undefined>(undefined);
  const [i2c, setI2c] = useState<I2cStats | null | undefined>(undefined);
  const [i2cErr, setI2cErr] = useState<number | null>(null);
  const [can, setCan] = useState<CanStatusResp | null>(null);
  const [canCfg, setCanCfg] = useState<CanConfigResp | null>(null);
  const [auto, setAuto] = useState(true);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState<string | null>(null);
  /** Set after the first SYS failure so auto-refresh does not stall the USB
   *  transfer lock on a firmware that has no SYS channel. */
  const [sysUnsupported, setSysUnsupported] = useState(false);

  const refresh = useCallback(
    async (manual = false) => {
      // Each tunnel is fetched independently: one missing/older channel must not
      // blank the whole page.
      const wantSys = manual || !sysUnsupported;
      const [sysR, spiR, i2cR, statusR, canR] = await Promise.allSettled([
        wantSys ? diagApi.sysStats() : Promise.reject(new Error("skip")),
        diagApi.spiStats(),
        diagApi.i2cStats(),
        i2cApi.i2cStatus(),
        canApi.canStatus(),
      ]);

      if (sysR.status === "fulfilled") {
        setSys(sysR.value);
        setSysUnsupported(false);
      } else {
        setSys(null);
        if (wantSys) setSysUnsupported(true);
      }
      if (spiR.status === "fulfilled") setSpi(spiR.value);
      if (i2cR.status === "fulfilled") setI2c(i2cR.value);
      if (statusR.status === "fulfilled") setI2cErr(statusR.value.last_err);
      if (canR.status === "fulfilled") setCan(canR.value);

      // Only shout when *every* channel failed - that means the device is gone
      // or busy, not that the firmware simply lacks the counters.
      const real = [spiR, i2cR, statusR].filter((r) => r.status === "rejected");
      setError(
        real.length === 3 && statusR.status === "rejected" ? String(statusR.reason) : null,
      );
    },
    [sysUnsupported],
  );

  // Fetch once on connect, then poll while auto-refresh is on.
  useEffect(() => {
    if (!connected) {
      setSys(null);
      setSpi(undefined);
      setI2c(undefined);
      setI2cErr(null);
      setCan(null);
      setCanCfg(null);
      setSysUnsupported(false);
      return;
    }
    // CAN mode/baud only changes on apply, so read it once per connect.
    canApi.canConfig().then(setCanCfg).catch(() => {});
    refresh();
    if (!auto) return;
    const timer = setInterval(() => refresh(), 1000);
    return () => clearInterval(timer);
  }, [connected, auto, refresh]);

  const clearAll = async () => {
    setBusy(true);
    setError(null);
    try {
      await diagApi.sysClear();
      setSysUnsupported(false);
      await refresh(true);
    } catch (e) {
      setError(String(e));
    } finally {
      setBusy(false);
    }
  };

  const overrun = sys?.uart_rx_overrun ?? 0;
  const backlogPct = sys
    ? Math.min(100, Math.round((sys.uart_rx_high_water / UART_RING_BYTES) * 100))
    : 0;

  return (
    <div className="diag">
      <div className="panel-info">
        <span>诊断 · 计数自本次上电累计（UART 走 SYS 通道 / GPIO 端点）</span>
        <span className={`diag-health ${overrun > 0 ? "bad" : connected ? "ok" : "off"}`}>
          {!connected ? "未连接" : overrun > 0 ? `UART 已丢 ${fmt(overrun)} 字节` : "链路正常"}
        </span>
      </div>

      <div className="diag-bar">
        <label className="diag-check">
          <input type="checkbox" checked={auto} onChange={(e) => setAuto(e.target.checked)} />
          自动刷新（1s）
        </label>
        <button onClick={() => refresh(true)} disabled={!connected || busy}>
          刷新
        </button>
        <button onClick={() => clearAll()} disabled={!connected || busy}>
          清零 UART 计数
        </button>
      </div>

      {/* ---------- UART bridge ---------- */}
      <section className="diag-card">
        <header>
          UART 桥（CDC ↔ UART2）
          {sys === null && connected && <span className="diag-tag">固件不支持 SYS 通道</span>}
        </header>
        <table className="diag-table">
          <tbody>
            <tr>
              <th>已转发</th>
              <td>{fmt(sys?.uart_rx_bytes)} B</td>
              <td className="diag-hint">UART → USB 累计字节数</td>
            </tr>
            <tr className={overrun > 0 ? "bad" : ""}>
              <th>丢失字节</th>
              <td>{fmt(sys?.uart_rx_overrun)} B</td>
              <td className="diag-hint">
                USB 侧阻塞过久，环形缓冲被覆盖 → 日志缺段（不是接线问题）
              </td>
            </tr>
            <tr>
              <th>拥塞次数</th>
              <td>{fmt(sys?.uart_rx_stall)}</td>
              <td className="diag-hint">取数时两组 IN 缓冲都忙（有积压但未丢数据）</td>
            </tr>
            <tr>
              <th>最大积压</th>
              <td>
                {fmt(sys?.uart_rx_high_water)} B
                {sys && <span className="diag-pct">（{backlogPct}%）</span>}
              </td>
              <td className="diag-hint">环形缓冲 16 KB，接近 100% 就该降波特率或减日志量</td>
            </tr>
          </tbody>
        </table>
      </section>

      {/* ---------- I2C ---------- */}
      <section className="diag-card">
        <header>
          I2C0（PB02/PB03 · 400 kHz）
          <span className="diag-tag muted">
            last_err = {i2cErr === null ? "—" : `0x${i2cErr.toString(16).padStart(2, "0")}`}
          </span>
        </header>
        <table className="diag-table">
          <tbody>
            <tr>
              <th>成功事务</th>
              <td>{i2c === undefined ? "—" : i2c === null ? "不支持" : fmt(i2c.ok_cnt)}</td>
              <td className="diag-hint">ACK 正常完成的读/写/扫描次数</td>
            </tr>
            <tr className={(i2c?.nack_cnt ?? 0) > 0 ? "bad" : ""}>
              <th>无应答</th>
              <td>{i2c === undefined ? "—" : i2c === null ? "不支持" : fmt(i2c.nack_cnt)}</td>
              <td className="diag-hint">地址/寄存器不存在（NACK）</td>
            </tr>
            <tr className={(i2c?.timeout_cnt ?? 0) > 0 ? "bad" : ""}>
              <th>超时</th>
              <td>{i2c === undefined ? "—" : i2c === null ? "不支持" : fmt(i2c.timeout_cnt)}</td>
              <td className="diag-hint">从机拉低 SCL/SDA 不放（总线卡死）</td>
            </tr>
            <tr>
              <th>传输字节</th>
              <td>{i2c === undefined ? "—" : i2c === null ? "不支持" : `${fmt(i2c.bytes)} B`}</td>
              <td className="diag-hint">读写数据累计</td>
            </tr>
          </tbody>
        </table>
      </section>

      {/* ---------- SPI ---------- */}
      <section className="diag-card">
        <header>SPI2（PB10-13 · 500 kHz 默认）</header>
        <table className="diag-table">
          <tbody>
            <tr>
              <th>完成帧数</th>
              <td>{spi === undefined ? "—" : spi === null ? "不支持" : fmt(spi.xfer_cnt)}</td>
              <td className="diag-hint">CS 完整片选周期的成功传输次数</td>
            </tr>
            <tr className={(spi?.timeout_cnt ?? 0) > 0 ? "bad" : ""}>
              <th>超时</th>
              <td>{spi === undefined ? "—" : spi === null ? "不支持" : fmt(spi.timeout_cnt)}</td>
              <td className="diag-hint">等 DMA 完成超时（从机没接/CS 没接）</td>
            </tr>
            <tr className={(spi?.err_cnt ?? 0) > 0 ? "bad" : ""}>
              <th>启动失败</th>
              <td>{spi === undefined ? "—" : spi === null ? "不支持" : fmt(spi.err_cnt)}</td>
              <td className="diag-hint">SPI 外设拒绝启动传输</td>
            </tr>
            <tr>
              <th>传输字节</th>
              <td>{spi === undefined ? "—" : spi === null ? "不支持" : `${fmt(spi.bytes)} B`}</td>
              <td className="diag-hint">收发累计（全双工，收发等长）</td>
            </tr>
          </tbody>
        </table>
      </section>

      {/* ---------- CAN ---------- */}
      <section className="diag-card">
        <header>
          CAN（MCAN3 · PY04/PY05）
          {canCfg && (
            <span className="diag-tag muted">
              {CAN_MODE_LABELS[canCfg.mode] ?? `mode ${canCfg.mode}`} ·{" "}
              {canCfg.canfd ? `FD ${canCfg.baudrate / 1000}k/${canCfg.baudrate_fd / 1000}k` : `${canCfg.baudrate / 1000}k`}
            </span>
          )}
        </header>
        <table className="diag-table">
          <tbody>
            <tr>
              <th>已提交 / 上线</th>
              <td>
                {can ? `${fmt(can.tx_cnt)} / ${fmt(can.tx_done)}` : "—"}
              </td>
              <td className="diag-hint">
                提交进 TX FIFO 的帧数 / 真正发上总线的帧数；两者差值 = 卡在等 ACK
              </td>
            </tr>
            <tr>
              <th>已接收</th>
              <td>{can ? fmt(can.rx_cnt) : "—"}</td>
              <td className="diag-hint">累计收到的帧数</td>
            </tr>
            <tr className={(can?.rx_lost ?? 0) > 0 ? "bad" : ""}>
              <th>RX 溢出</th>
              <td>{can ? fmt(can.rx_lost) : "—"}</td>
              <td className="diag-hint">RX FIFO 溢出丢帧（总线速率过高/主机读得慢）</td>
            </tr>
            <tr className={(can?.drop ?? 0) > 0 ? "bad" : ""}>
              <th>队列丢弃</th>
              <td>{can ? fmt(can.drop) : "—"}</td>
              <td className="diag-hint">USB 侧发送队列满而丢弃的帧</td>
            </tr>
            <tr className={(can?.tx_err ?? 0) > 0 || (can?.rx_err ?? 0) > 0 ? "bad" : ""}>
              <th>TEC / REC</th>
              <td>{can ? `${can.tx_err} / ${can.rx_err}` : "—"}</td>
              <td className="diag-hint">
                发送/接收错误计数；持续上涨说明没有 ACK、波特率不符或线接错
              </td>
            </tr>
            <tr>
              <th>总线状态</th>
              <td>{can ? CAN_ACTIVITY_LABELS[can.activity] ?? `活动 ${can.activity}` : "—"}</td>
              <td className="diag-hint">空闲 / 接收中 / 发送中 / 同步中</td>
            </tr>
          </tbody>
        </table>
      </section>

      {error && <div className="error-banner">{error}</div>}
    </div>
  );
}
