// I2C panel: bus scan + register read/write over the I2C0 tunnel.
// The page renders even when disconnected (controls disabled), consistent
// with the UART terminal.

import { useCallback, useEffect, useState } from "react";
import { useAppStore } from "../store/useAppStore";
import { parseHexInput, rxToHex } from "../store/useUartStore";
import * as i2cApi from "../api/i2c";
import type { I2cStatusResp } from "../types";

const I2C_PIN_INFO = "I2C0 · PY02(SCL)/P5[28] · PY03(SDA)/P5[27]";

export function I2cPanel() {
  const connected = useAppStore((s) => s.connected);
  const [status, setStatus] = useState<I2cStatusResp | null>(null);
  const [found, setFound] = useState<number[]>([]);
  const [scanBusy, setScanBusy] = useState(false);

  // Read/write inputs.
  const [addr, setAddr] = useState("50");
  const [reg, setReg] = useState("");
  const [rdLen, setRdLen] = useState("1");
  const [readResult, setReadResult] = useState("");
  const [wrData, setWrData] = useState("");

  const [busy, setBusy] = useState(false);
  const [error, setError] = useState<string | null>(null);

  const refreshStatus = useCallback(async () => {
    try {
      setStatus(await i2cApi.i2cStatus());
    } catch {
      setStatus(null);
    }
  }, []);

  // Load the bus status on mount / connect.
  useEffect(() => {
    if (connected) refreshStatus();
  }, [connected, refreshStatus]);

  const scan = async () => {
    setScanBusy(true);
    setError(null);
    try {
      setFound(await i2cApi.i2cScan());
    } catch (e) {
      setError(String(e));
    } finally {
      setScanBusy(false);
    }
  };

  const readReg = async () => {
    const a = parseHexInput(addr);
    if (a === null || a.length !== 1) {
      setError("设备地址无效：输入 1 字节 hex，如 50");
      return;
    }
    const n = Number(rdLen);
    if (!Number.isInteger(n) || n <= 0) {
      setError("读取长度无效：正整数");
      return;
    }
    const r = parseHexInput(reg);
    if (r === null) {
      setError("寄存器地址无效：空格分隔的 hex，如 00 或 10 00");
      return;
    }
    setBusy(true);
    setError(null);
    try {
      const data = await i2cApi.i2cRead(a[0], Array.from(r), n);
      setReadResult(rxToHex(new Uint8Array(data)));
    } catch (e) {
      setError(String(e));
    } finally {
      setBusy(false);
    }
  };

  const writeReg = async () => {
    const a = parseHexInput(addr);
    if (a === null || a.length !== 1) {
      setError("设备地址无效：输入 1 字节 hex，如 50");
      return;
    }
    const r = parseHexInput(reg);
    if (r === null) {
      setError("寄存器地址无效：空格分隔的 hex，如 00 或 10 00");
      return;
    }
    const d = parseHexInput(wrData);
    if (d === null) {
      setError("写入数据无效：空格分隔的 hex，如 AA 55");
      return;
    }
    setBusy(true);
    setError(null);
    try {
      await i2cApi.i2cWrite(a[0], Array.from(r), Array.from(d));
      setWrData("");
    } catch (e) {
      setError(String(e));
    } finally {
      setBusy(false);
    }
  };

  return (
    <div className="i2c">
      {/* Bus info */}
      <div className="panel-info">
        <span>{I2C_PIN_INFO}</span>
        <span>
          速率 {status ? `${status.clk_khz}kHz` : "…"} · 最近错误{" "}
          {status ? (status.last_err === 0 ? "无" : `0x${status.last_err.toString(16)}`) : "…"}
        </span>
      </div>

      {/* Register read */}
      <div className="i2c-section">
        <div className="i2c-row">
          <label>
            地址(hex)
            <input value={addr} onChange={(e) => setAddr(e.target.value)} disabled={!connected} />
          </label>
          <label>
            寄存器(hex)
            <input
              value={reg}
              onChange={(e) => setReg(e.target.value)}
              disabled={!connected}
            />
          </label>
          <label>
            读长度
            <input
              type="number"
              min={1}
              max={512}
              value={rdLen}
              onChange={(e) => setRdLen(e.target.value)}
              disabled={!connected}
            />
          </label>
          <button className="primary" onClick={() => readReg()} disabled={!connected || busy}>
            读取
          </button>
        </div>
        <div className="i2c-readout">
          读回数据: {readResult || <span className="placeholder">—</span>}
        </div>
      </div>

      {/* Register write */}
      <div className="i2c-section">
        <div className="i2c-row">
          <label>
            地址(hex)
            <input value={addr} onChange={(e) => setAddr(e.target.value)} disabled={!connected} />
          </label>
          <label>
            寄存器(hex)
            <input
              value={reg}
              onChange={(e) => setReg(e.target.value)}
              disabled={!connected}
            />
          </label>
          <label>
            数据(hex)
            <input
              value={wrData}
              onChange={(e) => setWrData(e.target.value)}
              placeholder="如 AA 55"
              disabled={!connected}
            />
          </label>
          <button className="primary" onClick={() => writeReg()} disabled={!connected || busy || !wrData}>
            写入
          </button>
        </div>
      </div>

      {/* Bus scan */}
      <div className="i2c-section">
        <div className="i2c-row">
          <button onClick={() => scan()} disabled={!connected || scanBusy}>
            {scanBusy ? "扫描中…" : "扫描总线"}
          </button>
          <span className="i2c-found">
            {found.length > 0
              ? "找到设备: " +
                found.map((a) => `0x${a.toString(16).toUpperCase().padStart(2, "0")}`).join(" ")
              : found.length === 0 && connected
                ? "未找到设备"
                : ""}
          </span>
        </div>
        {found.length > 0 && (
          <div className="i2c-row">
            <span>点击地址填入：</span>
            {found.map((a) => (
              <button
                key={a}
                className="ch-btn"
                onClick={() => setAddr(a.toString(16).toUpperCase().padStart(2, "0"))}
              >
                0x{a.toString(16).toUpperCase().padStart(2, "0")}
              </button>
            ))}
          </div>
        )}
      </div>

      {error && <div className="error-banner">{error}</div>}
    </div>
  );
}
