// UART terminal state: port list / parameters / RX-TX buffers.

import { create } from "zustand";
import * as uartApi from "../api/uart";
import type { UartPortInfo } from "../types";

/** Maximum RX bytes kept in the buffer (trimmed beyond this to avoid DOM stalls). */
const MAX_RX_BYTES = 64_000;

/** Newline appended to each send by default. */
const CRLF = "\r\n";

/** Decode RX bytes to text (lossy: invalid bytes are replaced). */
export const rxToText = (bytes: Uint8Array): string =>
  new TextDecoder("utf-8", { fatal: false }).decode(bytes);

/** Format RX bytes as space-separated hex, e.g. "55 AA 00 FF". */
export const rxToHex = (bytes: Uint8Array): string => {
  const parts: string[] = new Array(bytes.length);
  for (let i = 0; i < bytes.length; i++) {
    parts[i] = bytes[i].toString(16).toUpperCase().padStart(2, "0");
  }
  return parts.join(" ");
};

/** Parse space-separated hex input ("55 AA 00 FF"); null on invalid text. */
export function parseHexInput(text: string): Uint8Array | null {
  const cleaned = text.replace(/\s+/g, "");
  if (cleaned.length === 0) return new Uint8Array(0);
  if (cleaned.length % 2 !== 0 || !/^[0-9a-fA-F]+$/.test(cleaned)) return null;
  const out = new Uint8Array(cleaned.length / 2);
  for (let i = 0; i < out.length; i++) {
    out[i] = parseInt(cleaned.slice(i * 2, i * 2 + 2), 16);
  }
  return out;
}

interface UartState {
  ports: UartPortInfo[];
  open: boolean;
  portName: string;
  baud: number;
  dataBits: number;
  parity: number;
  stopBits: number;
  /** Raw RX bytes (display rendered on demand: text or hex). */
  rxBytes: Uint8Array;
  /** Total RX bytes since open/clear (for throughput checks). */
  rxTotal: number;
  /** Continuity check result (total / ramp jumps) from the Rust reader. */
  verify: { total: number; jumps: number } | null;
  /** Receive display mode: false=text, true=hex. */
  rxHex: boolean;
  /** Send input mode: false=text, true=hex. */
  sendHex: boolean;
  sendText: string;
  appendCrLf: boolean;
  busy: boolean;
  error: string | null;

  refreshPorts: () => Promise<void>;
  setPortName: (n: string) => void;
  setBaud: (b: number) => void;
  setDataBits: (n: number) => void;
  setParity: (n: number) => void;
  setStopBits: (n: number) => void;
  openUart: () => Promise<void>;
  closeUart: () => Promise<void>;
  appendData: (bytes: Uint8Array) => void;
  setVerify: (v: { total: number; jumps: number }) => void;
  clearReceived: () => void;
  setRxHex: (v: boolean) => void;
  setSendHex: (v: boolean) => void;
  setSendText: (t: string) => void;
  setAppendCrLf: (v: boolean) => void;
  send: () => Promise<void>;
  clearError: () => void;
}

export const useUartStore = create<UartState>((set, get) => ({
  ports: [],
  open: false,
  portName: "",
  baud: 115200,
  dataBits: 8,
  parity: 0,
  stopBits: 1,
  rxBytes: new Uint8Array(0),
  rxTotal: 0,
  verify: null,
  rxHex: false,
  sendHex: false,
  sendText: "",
  appendCrLf: true,
  busy: false,
  error: null,

  refreshPorts: async () => {
    try {
      const ports = await uartApi.listComPorts();
      set({ ports });
      // Auto-select the usb6in1 port (or the first one) if none chosen yet.
      const cur = get().portName;
      if (!cur || !ports.some((p) => p.name === cur)) {
        const mine = ports.find((p) => p.is_usb6in1);
        if (mine) set({ portName: mine.name });
        else if (ports.length > 0) set({ portName: ports[0].name });
      }
    } catch (e) {
      set({ error: String(e) });
    }
  },

  setPortName: (n) => set({ portName: n }),
  setBaud: (b) => set({ baud: b }),
  setDataBits: (n) => set({ dataBits: n }),
  setParity: (n) => set({ parity: n }),
  setStopBits: (n) => set({ stopBits: n }),

  openUart: async () => {
    const s = get();
    if (!s.portName) {
      set({ error: "请先选择串口" });
      return;
    }
    set({ busy: true, error: null });
    try {
      await uartApi.uartOpen({
        portName: s.portName,
        baud: s.baud,
        dataBits: s.dataBits,
        parity: s.parity,
        stopBits: s.stopBits,
      });
      set({ open: true });
    } catch (e) {
      set({ error: String(e) });
    } finally {
      set({ busy: false });
    }
  },

  closeUart: async () => {
    set({ busy: true });
    try {
      await uartApi.uartClose();
    } catch (e) {
      set({ error: String(e) });
    } finally {
      set({ busy: false, open: false });
    }
  },

  appendData: (bytes) => {
    if (bytes.length === 0) return;
    set((s) => {
      let buf = new Uint8Array(s.rxBytes.length + bytes.length);
      buf.set(s.rxBytes, 0);
      buf.set(bytes, s.rxBytes.length);
      if (buf.length > MAX_RX_BYTES) {
        buf = buf.slice(buf.length - MAX_RX_BYTES);
      }
      return { rxBytes: buf, rxTotal: s.rxTotal + bytes.length };
    });
  },

  setVerify: (v) => set({ verify: v }),
  clearReceived: () => set({ rxBytes: new Uint8Array(0), rxTotal: 0, verify: null }),
  setRxHex: (v) => set({ rxHex: v }),
  setSendHex: (v) => set({ sendHex: v }),
  setSendText: (t) => set({ sendText: t }),
  setAppendCrLf: (v) => set({ appendCrLf: v }),

  send: async () => {
    const s = get();
    if (!s.open) {
      set({ error: "串口未打开" });
      return;
    }
    if (!s.sendText) return;

    let payload: Uint8Array;
    if (s.sendHex) {
      const parsed = parseHexInput(s.sendText);
      if (parsed === null) {
        set({ error: "HEX 输入无效：请用空格分隔的十六进制字节，如 55 AA 00 FF" });
        return;
      }
      payload = parsed;
      if (s.appendCrLf) {
        const crlf = new Uint8Array(payload.length + 2);
        crlf.set(payload, 0);
        crlf.set([0x0d, 0x0a], payload.length);
        payload = crlf;
      }
    } else {
      payload = new TextEncoder().encode(s.sendText + (s.appendCrLf ? CRLF : ""));
    }

    set({ busy: true, error: null });
    try {
      await uartApi.uartWrite(payload);
    } catch (e) {
      set({ error: String(e) });
    } finally {
      set({ busy: false });
    }
  },

  clearError: () => set({ error: null }),
}));
