// GPIO panel: 3 pins with direction / output level / live level readback.
// The page renders even when disconnected (controls disabled), consistent
// with the other tunnels.

import { useCallback, useEffect, useState } from "react";
import { useAppStore } from "../store/useAppStore";
import * as gpioApi from "../api/gpio";
import type { GpioStatusResp } from "../types";

const GPIO_PIN_INFO = "GPIO · 3 pins: PA12(P1[11]) / PA10(P1[12]) / PA31(P1[13])";

const PINS = [
  { bit: 0x01, name: "P0", pin: "PA12", loc: "P1[11]" },
  { bit: 0x02, name: "P1", pin: "PA10", loc: "P1[12]" },
  { bit: 0x04, name: "P2", pin: "PA31", loc: "P1[13]" },
];

export function GpioPanel() {
  const connected = useAppStore((s) => s.connected);
  const [status, setStatus] = useState<GpioStatusResp | null>(null);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState<string | null>(null);

  const refresh = useCallback(async () => {
    try {
      setStatus(await gpioApi.gpioStatus());
    } catch {
      setStatus(null);
    }
  }, []);

  // Load status on mount / connect.
  useEffect(() => {
    if (connected) refresh();
  }, [connected, refresh]);

  const readLevels = async () => {
    setBusy(true);
    setError(null);
    try {
      const level = await gpioApi.gpioGet();
      setStatus((s) => (s ? { ...s, level } : { n: 3, dir: 0, level }));
    } catch (e) {
      setError(String(e));
    } finally {
      setBusy(false);
    }
  };

  const applyDir = async (bit: number, output: boolean) => {
    setBusy(true);
    setError(null);
    try {
      const dir = await gpioApi.gpioDir(bit, output ? bit : 0);
      setStatus((s) => (s ? { ...s, dir } : s));
    } catch (e) {
      setError(String(e));
    } finally {
      setBusy(false);
    }
  };

  const applyLevel = async (bit: number, high: boolean) => {
    setBusy(true);
    setError(null);
    try {
      await gpioApi.gpioSet(bit, high ? bit : 0);
      const level = await gpioApi.gpioGet();
      setStatus((s) => (s ? { ...s, level } : s));
    } catch (e) {
      setError(String(e));
    } finally {
      setBusy(false);
    }
  };

  const isOutput = (bit: number) => (status?.dir ?? 0) & bit;
  const isHigh = (bit: number) => (status?.level ?? 0) & bit;

  return (
    <div className="gpio">
      <div className="panel-info">
        <span>{GPIO_PIN_INFO}</span>
        <span>
          状态 {status ? `${status.n} 引脚 · 方向 ${status.dir.toString(2).padStart(3, "0")}` : "…"}
        </span>
      </div>

      <div className="gpio-list">
        {PINS.map((p) => (
          <div key={p.name} className="gpio-row">
            <span className="gpio-name">
              {p.name} · {p.pin} · {p.loc}
            </span>
            <label>
              方向
              <select
                value={isOutput(p.bit) ? "out" : "in"}
                onChange={(e) => applyDir(p.bit, e.target.value === "out")}
                disabled={!connected || busy}
              >
                <option value="in">输入</option>
                <option value="out">输出</option>
              </select>
            </label>
            <label>
              电平
              <select
                value={isOutput(p.bit) && isHigh(p.bit) ? "high" : "low"}
                onChange={(e) => applyLevel(p.bit, e.target.value === "high")}
                disabled={!connected || busy || !isOutput(p.bit)}
              >
                <option value="low">低</option>
                <option value="high">高</option>
              </select>
            </label>
            <span className={`gpio-led ${isHigh(p.bit) ? "high" : "low"}`}>
              {isOutput(p.bit) ? "输出" : "输入"} · {isHigh(p.bit) ? "高" : "低"}
            </span>
          </div>
        ))}
      </div>

      <div className="gpio-actions">
        <button onClick={() => readLevels()} disabled={!connected || busy}>
          读取电平
        </button>
        <button onClick={() => refresh()} disabled={!connected || busy}>
          刷新状态
        </button>
      </div>

      {error && <div className="error-banner">{error}</div>}
    </div>
  );
}
