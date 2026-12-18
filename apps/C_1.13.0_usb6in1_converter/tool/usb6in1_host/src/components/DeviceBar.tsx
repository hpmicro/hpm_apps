import { useAppStore } from "../store/useAppStore";

export function DeviceBar() {
  const { connected, device, busy, error, connect, disconnect, clearError } = useAppStore();

  return (
    <header className="device-bar">
      <div className="device-left">
        <span className={`status-dot ${connected ? "ok" : "off"}`} />
        <span className="device-title">usb6in1 converter</span>
        {connected && device ? (
          <span className="device-meta">
            {device.product} · SN {device.serial}
          </span>
        ) : (
          <span className="device-meta off">未连接</span>
        )}
      </div>
      <div className="device-right">
        {error && (
          <button onClick={clearError} title={error} style={{ color: "var(--err)" }}>
            {error.slice(0, 60)}
          </button>
        )}
        <button onClick={connected ? disconnect : connect} disabled={busy}>
          {busy ? "处理中…" : connected ? "断开" : "连接"}
        </button>
      </div>
    </header>
  );
}
