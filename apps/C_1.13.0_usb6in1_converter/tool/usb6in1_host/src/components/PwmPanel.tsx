import { useEffect } from "react";
import { useAppStore } from "../store/useAppStore";
import { usePwmStore, PWM_CH_LABELS, DEFAULT_EDIT } from "../store/usePwmStore";

const CH_PIN_INFO = [
  "P2 → PWM0 · PA26 · J7[11]",
  "P3 → PWM1 · PA27 · J7[12]",
];

export function PwmPanel() {
  const connected = useAppStore((s) => s.connected);
  const s = usePwmStore();
  const edit = s.edits[s.ch] ?? DEFAULT_EDIT;

  useEffect(() => {
    if (connected) s.loadStatus();
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [connected]);

  return (
    <div className="pwm">
      {/* Channel bar */}
      <div className="panel-info">
        <div style={{ display: "flex", gap: 4 }}>
          {PWM_CH_LABELS.map((label, i) => (
            <button
              key={i}
              className={`ch-btn ${s.ch === i ? "active" : ""}`}
              onClick={() => s.setCh(i)}
            >
              {label}
            </button>
          ))}
        </div>
        <span style={{ fontFamily: "var(--mono)", fontSize: 11 }}>{CH_PIN_INFO[s.ch]}</span>
      </div>

      {/* Config row (horizontal) */}
      <div className="spi-config">
        <label>频率(Hz)</label>
        <input
          type="number"
          value={edit.freq}
          onChange={(e) => s.setEditFreq(e.target.value)}
          min={1}
          step={1000}
          disabled={!connected}
          style={{ width: 110 }}
        />
        <label>占空比</label>
        <input
          type="range"
          min={0}
          max={100}
          value={edit.duty}
          disabled={!connected}
          onChange={(e) => s.setEditDuty(Number(e.target.value))}
          onPointerUp={() => s.updateDuty()}
          style={{ flex: 1, maxWidth: 200 }}
        />
        <span style={{ fontFamily: "var(--mono)", fontSize: 12, minWidth: 36 }}>{edit.duty}%</span>
        <label className="pwm-check">
          <input type="checkbox" checked={edit.invert} onChange={(e) => s.setEditInvert(e.target.checked)} disabled={!connected} />
          反转
        </label>
        <label className="pwm-check">
          <input type="checkbox" checked={edit.enable} onChange={(e) => s.setEditEnable(e.target.checked)} disabled={!connected} />
          使能
        </label>
        <button className="primary" onClick={() => s.applyConfig()} disabled={s.busy || !connected}>应用</button>
      </div>

      {s.error && <div className="error-banner">{s.error}</div>}

      {/* Status table */}
      <div className="pwm-status">
        {s.channels.length === 0 ? (
          <p className="placeholder">尚未配置任何通道</p>
        ) : (
          <table className="pwm-table">
            <thead>
              <tr><th>通道</th><th>频率</th><th>占空比</th><th>极性</th><th>使能</th></tr>
            </thead>
            <tbody>
              {s.channels.map((c) => (
                <tr key={c.ch}>
                  <td>{PWM_CH_LABELS[c.ch] ?? `CH${c.ch}`}</td>
                  <td>{fmtHz(c.freq)}</td>
                  <td>{c.duty}%</td>
                  <td>{c.invert ? "反转" : "正常"}</td>
                  <td>{c.enabled ? "ON" : "OFF"}</td>
                </tr>
              ))}
            </tbody>
          </table>
        )}
      </div>
    </div>
  );
}

function fmtHz(hz: number): string {
  if (hz >= 1e6) return trimNum(hz / 1e6) + " MHz";
  if (hz >= 1e3) return trimNum(hz / 1e3) + " kHz";
  return String(hz) + " Hz";
}

function trimNum(v: number): string {
  const t = v.toFixed(3).replace(/\.?0+$/, "");
  return t || "0";
}
