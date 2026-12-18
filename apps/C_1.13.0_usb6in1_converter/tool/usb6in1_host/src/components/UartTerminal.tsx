// UART terminal panel: connection settings + receive area + send area.

import { useEffect, useMemo, useRef, useState } from "react";
import { useAppStore } from "../store/useAppStore";
import { useUartStore, rxToText, rxToHex } from "../store/useUartStore";

const BAUD_OPTIONS = [1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600, 1000000, 2000000];

/** Whether the receive area follows the bottom automatically. */
let autoScroll = true;

export function UartTerminal() {
  const connected = useAppStore((s) => s.connected);
  const s = useUartStore();

  const recvRef = useRef<HTMLDivElement>(null);

  // RX throughput: bytes received in the last second (reads store directly,
  // so the interval never needs to be re-created on data updates).
  const [rxRate, setRxRate] = useState(0);
  useEffect(() => {
    let last = useUartStore.getState().rxTotal;
    const id = setInterval(() => {
      const now = useUartStore.getState().rxTotal;
      setRxRate(now - last);
      last = now;
    }, 1000);
    return () => clearInterval(id);
  }, []);

  // Reconnect: refresh the port list. The receive subscription lives in
  // useUartEvents() (App level) so bytes are kept while other pages are open.
  useEffect(() => {
    if (!connected) {
      s.clearReceived();
      return;
    }
    s.refreshPorts();
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [connected]);

  // Scroll to bottom on new data.
  useEffect(() => {
    const el = recvRef.current;
    if (el && autoScroll) {
      el.scrollTop = el.scrollHeight;
    }
  }, [s.rxBytes]);

  // Render the RX buffer in the selected mode (text or hex).
  const rxText = useMemo(
    () => (s.rxHex ? rxToHex(s.rxBytes) : rxToText(s.rxBytes)),
    [s.rxBytes, s.rxHex]
  );

  return (
    <div className="uart">
      {/* Connection bar */}
      <div className="uart-bar">
        <select
          value={s.portName}
          disabled={s.open}
          onChange={(e) => s.setPortName(e.target.value)}
          title="串口"
        >
          <option value="">-- 选择串口 --</option>
          {s.ports.map((p) => (
            <option key={p.name} value={p.name}>
              {p.name}
              {p.is_usb6in1 ? " (usb6in1)" : ""}
            </option>
          ))}
        </select>
        <select value={s.baud} disabled={s.open} onChange={(e) => s.setBaud(Number(e.target.value))} title="波特率">
          {BAUD_OPTIONS.map((b) => (
            <option key={b} value={b}>
              {b}
            </option>
          ))}
        </select>
        <select value={s.dataBits} disabled={s.open} onChange={(e) => s.setDataBits(Number(e.target.value))} title="数据位">
          <option value={5}>5</option>
          <option value={6}>6</option>
          <option value={7}>7</option>
          <option value={8}>8</option>
        </select>
        <select value={s.parity} disabled={s.open} onChange={(e) => s.setParity(Number(e.target.value))} title="校验">
          <option value={0}>None</option>
          <option value={1}>Odd</option>
          <option value={2}>Even</option>
        </select>
        <select value={s.stopBits} disabled={s.open} onChange={(e) => s.setStopBits(Number(e.target.value))} title="停止位">
          <option value={1}>1</option>
          <option value={2}>2</option>
        </select>
        <button onClick={() => s.refreshPorts()} disabled={s.open} title="刷新端口">
          刷新
        </button>
        {s.open ? (
          <button className="danger" onClick={() => s.closeUart()} disabled={s.busy}>
            关闭
          </button>
        ) : (
          <button onClick={() => s.openUart()} disabled={s.busy || !connected}>
            打开
          </button>
        )}
      </div>

      {/* Receive area */}
      <div className="uart-recv" ref={recvRef}>
        {s.rxBytes.length > 0 && <pre className="uart-recv-text">{rxText}</pre>}
      </div>
      <div className="uart-recv-ctrl">
        <span className="uart-stat">
          RX: {(s.rxTotal / 1024).toFixed(1)} KB @ {(rxRate / 1024).toFixed(1)} KB/s
        </span>
        <label>
          <input
            type="checkbox"
            checked={s.rxHex}
            onChange={(e) => s.setRxHex(e.target.checked)}
          />
          十六进制显示
        </label>
        <label>
          <input
            type="checkbox"
            checked={autoScroll}
            onChange={(e) => (autoScroll = e.target.checked)}
          />
          自动滚动
        </label>
        <button onClick={() => s.clearReceived()} disabled={s.rxBytes.length === 0}>
          清空
        </button>
      </div>

      {/* Send area */}
      <div className="uart-send">
        <textarea
          value={s.sendText}
          placeholder={s.sendHex ? "输入十六进制字节，空格分隔，如 55 AA 00 FF…" : "输入要发送的数据…"}
          onChange={(e) => s.setSendText(e.target.value)}
          onKeyDown={(e) => {
            if (e.key === "Enter" && !e.shiftKey) {
              e.preventDefault();
              s.send();
            }
          }}
          rows={2}
        />
        <div className="uart-send-ctrl">
          <label>
            <input
              type="checkbox"
              checked={s.sendHex}
              onChange={(e) => s.setSendHex(e.target.checked)}
            />
            十六进制发送
          </label>
          <label>
            <input
              type="checkbox"
              checked={s.appendCrLf}
              onChange={(e) => s.setAppendCrLf(e.target.checked)}
            />
            附加换行 {s.sendHex ? "(0D 0A)" : "(\\r\\n)"}
          </label>
          <button className="primary" onClick={() => s.send()} disabled={!s.open || s.busy || !s.sendText}>
            发送
          </button>
        </div>
      </div>

      {s.error && <div className="error-banner">{s.error}</div>}
    </div>
  );
}
