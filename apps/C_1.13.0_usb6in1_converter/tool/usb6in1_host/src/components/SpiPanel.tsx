import { useEffect, useRef, useState } from "react";
import { useAppStore } from "../store/useAppStore";
import { parseHexInput, rxToHex } from "../store/useUartStore";
import * as spiApi from "../api/spi";
import * as slaveApi from "../api/slave";
import type { SpiInfo } from "../types";

const SPI_PIN_INFO = "CS=PB10(P1[38]) · SCLK=PB11(P1[40]) · MISO=PB12(P1[37]) · MOSI=PB13(P1[35])";
const SCLK_MIN = 1000;
const SCLK_MAX = 32_000_000;

interface LogEntry { tx: string; rx: string; ok: boolean; }

export function SpiPanel() {
  const connected = useAppStore((s) => s.connected);
  const [info, setInfo] = useState<SpiInfo | null>(null);
  const [sclkText, setSclkText] = useState("500000");
  const [cpol, setCpol] = useState(0);
  const [cpha, setCpha] = useState(0);
  const [lsbFirst, setLsbFirst] = useState(0);
  const [sendText, setSendText] = useState("");
  const [log, setLog] = useState<LogEntry[]>([]);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState<string | null>(null);
  /** Slave-sync feedback (shown next to the apply button). */
  const [note, setNote] = useState<string | null>(null);
  const [contRunning, setContRunning] = useState(false);
  const [contCount, setContCount] = useState({ ok: 0, fail: 0 });
  const stopRef = useRef(false);
  const [autoScroll, setAutoScroll] = useState(true);
  const recvRef = useRef<HTMLDivElement>(null);

  useEffect(() => {
    if (connected) {
      spiApi.spiInfo().then(setInfo).catch(() => setInfo(null));
    } else {
      setInfo(null);
    }
  }, [connected]);

  useEffect(() => {
    if (info) {
      setSclkText(String(info.sclk_hz));
      setCpol(info.cpol);
      setCpha(info.cpha);
      setLsbFirst(info.lsb_first);
    }
  }, [info]);

  useEffect(() => {
    if (recvRef.current && autoScroll) {
      recvRef.current.scrollTop = recvRef.current.scrollHeight;
    }
  }, [log, autoScroll]);

  const applyConfig = async () => {
    const sclk = Number(sclkText);
    if (!Number.isInteger(sclk) || sclk < SCLK_MIN || sclk > SCLK_MAX) {
      setError(`SCLK 需为 ${SCLK_MIN} ~ ${SCLK_MAX} 的整数（Hz）`);
      return;
    }
    setBusy(true);
    setError(null);
    try {
      const info = await spiApi.spiConfig({ sclk_hz: sclk, cpol, cpha, lsb_first: lsbFirst });
      setInfo(info);
      // Push the mode to the 6e00 slave over the UART bridge. The slave keeps
      // MSB-first / 8-bit, so only CPOL/CPHA can follow.
      if (info.lsb_first) {
        setNote("从机固定 MSB 位序，LSB 需改从机固件后重编");
      } else {
        const sync = await slaveApi.syncSpiMode(info.cpol, info.cpha);
        setNote(slaveApi.syncMessage(sync));
      }
    } catch (e) {
      setError(String(e));
    } finally {
      setBusy(false);
    }
  };

  const doXfer = async (): Promise<boolean> => {
    const data = parseHexInput(sendText);
    if (!data || data.length === 0) return false;
    const rx = new Uint8Array(await spiApi.spiXfer(data));
    const txHex = rxToHex(data);
    const rxHex = rxToHex(rx);
    let match = rx.length === data.length;
    if (match) {
      for (let j = 0; j < data.length; j++) {
        if (rx[j] !== data[j]) { match = false; break; }
      }
    }
    setLog((prev) => [...prev, { tx: txHex, rx: rxHex, ok: match }]);
    return match;
  };

  const send = async () => {
    const data = parseHexInput(sendText);
    if (data === null) { setError("HEX 输入无效"); return; }
    if (data.length === 0) { setError("请输入要发送的数据"); return; }
    setBusy(true);
    setError(null);
    try { await doXfer(); } catch (e) { setError(String(e)); }
    finally { setBusy(false); }
  };

  const runContinuous = async () => {
    const data = parseHexInput(sendText);
    if (!data || data.length === 0) { setError("请先输入数据"); return; }
    stopRef.current = false;
    setContRunning(true);
    setContCount({ ok: 0, fail: 0 });
    setError(null);
    let ok = 0, fail = 0;
    try {
      while (!stopRef.current) {
        const m = await doXfer();
        if (m) ok++; else fail++;
        setContCount({ ok, fail });
      }
    } catch (e) { setError(String(e)); }
    finally { setContRunning(false); }
  };

  return (
    <div className="spi">
      {/* Info bar */}
      <div className="panel-info">
        <span>SCLK {info ? `${info.sclk_hz}Hz` : "…"} · CPOL {info?.cpol ?? "…"} · CPHA {info?.cpha ?? "…"} · {info ? (info.lsb_first ? "LSB" : "MSB") : "…"}</span>
        <span style={{ fontFamily: "var(--mono)" }}>{SPI_PIN_INFO}</span>
      </div>

      {/* Config row (compact horizontal) */}
      <div className="spi-config">
        <label>SCLK</label>
        <input value={sclkText} onChange={(e) => setSclkText(e.target.value)} disabled={!connected || busy} style={{ width: 120 }} />
        <label>CPOL</label>
        <select value={cpol} onChange={(e) => setCpol(Number(e.target.value))} disabled={!connected || busy} style={{ width: 70 }}>
          <option value={0}>0</option><option value={1}>1</option>
        </select>
        <label>CPHA</label>
        <select value={cpha} onChange={(e) => setCpha(Number(e.target.value))} disabled={!connected || busy} style={{ width: 70 }}>
          <option value={0}>0</option><option value={1}>1</option>
        </select>
        <label>位序</label>
        <select value={lsbFirst} onChange={(e) => setLsbFirst(Number(e.target.value))} disabled={!connected || busy} style={{ width: 90 }}>
          <option value={0}>MSB</option><option value={1}>LSB</option>
        </select>
        <button className="primary" onClick={applyConfig} disabled={!connected || busy}>应用</button>
        {note && <span style={{ fontSize: 11, color: "var(--text-dim)" }}>{note}</span>}
      </div>

      {/* Terminal */}
      <div className="uart-recv" ref={recvRef}>
        {log.length === 0 ? (
          <span className="placeholder"></span>
        ) : (
          log.map((e, i) => (
            <div key={i} style={{ lineHeight: 1.6 }}>
              <span style={{ color: "#d4d4d4" }}>{e.tx}</span>
              <span style={{ color: "#858585", margin: "0 8px" }}>→</span>
              <span style={{ color: "#d4d4d4" }}>{e.rx}</span>
              <span style={{ marginLeft: 12, fontSize: 11, color: e.ok ? "#4ec9b0" : "#f48771" }}>
                {e.ok ? "OK" : "FAIL"}
              </span>
            </div>
          ))
        )}
      </div>

      {/* Recv controls */}
      <div className="uart-recv-ctrl">
        <label>
          <input type="checkbox" checked={autoScroll} onChange={(e) => setAutoScroll(e.target.checked)} />
          自动滚动
        </label>
        {contRunning && (
          <span style={{ fontSize: 12, fontWeight: 600, color: contCount.fail === 0 ? "#4ec9b0" : "#f48771" }}>
            OK {contCount.ok} / FAIL {contCount.fail}
          </span>
        )}
        <button onClick={() => setLog([])} disabled={log.length === 0}>清空</button>
      </div>

      {/* Send */}
      <div className="uart-send">
        <textarea
          value={sendText}
          placeholder="输入十六进制字节，空格分隔，如 55 AA 00 FF"
          onChange={(e) => setSendText(e.target.value)}
          rows={2}
        />
        <div className="uart-send-ctrl">
          <button className="primary" onClick={send} disabled={!connected || busy || contRunning || !sendText}>发送</button>
          {!contRunning ? (
            <button onClick={runContinuous} disabled={!connected || busy || !sendText}>连续发送</button>
          ) : (
            <button onClick={() => { stopRef.current = true; }}>停止</button>
          )}
        </div>
      </div>

      {error && <div className="error-banner">{error}</div>}
    </div>
  );
}
