// Slave-side configuration sync.
//
// The 6e00EVK slave has no USB; its only bi-directional link to the PC is the
// debug UART bridge (slave UART1 -> host UART2 -> CDC). When the user applies a
// CAN or SPI configuration, the host writes one ASCII line into that port so
// the slave reconfigures itself too (see usb6in1_slave/src/slave_cmd.c).
//
// The slave answers with a "[cfg] ... ok" line, which arrives through the same
// UART stream the terminal shows. We wait for that reply so the UI can tell
// "applied and acknowledged" apart from "bytes were sent but nobody answered".

import * as uartApi from "./uart";
import { rxToText, useUartStore } from "../store/useUartStore";

export type SyncResult =
  /** Slave replied on the config channel: it really applied the settings. */
  | "ok"
  /** Bytes were written, but no "[cfg]" reply showed up in time. */
  | "sent"
  /** No serial port is open, so nothing could be sent. */
  | "no-uart"
  /** The write itself failed. */
  | "error";

/** Serial line terminator understood by the slave parser. */
const EOL = "\n";

async function writeLine(line: string): Promise<SyncResult> {
  try {
    const data = new TextEncoder().encode(`${line}${EOL}`);
    let offset = 0;
    while (offset < data.length) {
      const written = await uartApi.uartWrite(data.subarray(offset));
      if (!Number.isInteger(written) || written <= 0 || written > data.length - offset) return "error";
      offset += written;
    }
    return "ok";
  } catch (e) {
    const msg = String(e ?? "");
    return msg.includes("not open") || msg.includes("未打开") ? "no-uart" : "error";
  }
}

let commandQueue: Promise<SyncResult> = Promise.resolve("ok");

/** Serialize commands and inspect complete reply lines received after sending. */
function sendAndConfirm(line: string, expected: string): Promise<SyncResult> {
  const run = async (): Promise<SyncResult> => {
    if (!useUartStore.getState().open) return "no-uart";
    let pending = "";
    let finish: (result: SyncResult) => void = () => {};
    const reply = new Promise<SyncResult>((resolve) => { finish = resolve; });
    const unsubscribe = useUartStore.subscribe((state, previous) => {
      const added = state.rxTotal - previous.rxTotal;
      if (!state.open || added < 0) {
        finish("error");
        return;
      }
      if (added === 0) return;
      if (added > state.rxBytes.length) {
        finish("error");
        return;
      }
      pending += rxToText(state.rxBytes.slice(-added));
      const lines = pending.split("\n");
      pending = lines.pop() ?? "";
      for (const received of lines) {
        const text = received.trim();
        if (text === expected) finish("ok");
        if (text.startsWith("[cfg] ERR") || (text.startsWith("[cfg]") && text.endsWith("-> FAIL"))) {
          finish("error");
        }
      }
    });
    const timer = setTimeout(() => finish("sent"), 1500);
    try {
      const written = await writeLine(line);
      if (written !== "ok") return written;
      return await reply;
    } finally {
      clearTimeout(timer);
      unsubscribe();
    }
  };
  commandQueue = commandQueue.then(run, run);
  return commandQueue;
}

/** Push CAN parameters to the slave: baud + (FD data rate | classic). */
export function syncCanConfig(
  baud: number,
  canfd: boolean,
  dataBaud: number,
): Promise<SyncResult> {
  const line = canfd ? `CFG CAN ${baud} FD ${dataBaud}` : `CFG CAN ${baud} CLASSIC`;
  const expected = canfd
    ? `[cfg] CAN baud=${baud} FD data=${dataBaud} -> ok`
    : `[cfg] CAN baud=${baud} classic -> ok`;
  return sendAndConfirm(line, expected);
}

export function pauseCan(): Promise<SyncResult> {
  return sendAndConfirm("CAN PAUSE", "[cfg] CAN PAUSE -> ok");
}

export function resumeCan(): Promise<SyncResult> {
  return sendAndConfirm("CAN RESUME", "[cfg] CAN RESUME -> ok");
}

/** Push the SPI mode to the slave (bit order / frame size stay fixed there). */
export function syncSpiMode(cpol: number, cpha: number): Promise<SyncResult> {
  const c = cpol ? 1 : 0;
  const p = cpha ? 1 : 0;
  return sendAndConfirm(`CFG SPI ${c} ${p}`, `[cfg] SPI cpol=${c} cpha=${p} -> ok`);
}

/** Liveness check of the slave config channel. */
export function syncPing(): Promise<SyncResult> {
  return sendAndConfirm("PING", "[cfg] PONG");
}

/** Text for the UI, shared by both panels. */
export function syncMessage(r: SyncResult, okText = "从机已同步"): string {
  switch (r) {
    case "ok":
      return okText;
    case "sent":
      return "已下发，未收到从机确认（检查 UART 页是否打开、反向线是否接好）";
    case "no-uart":
      return "从机未同步（UART 页未打开）";
    default:
      return "从机同步失败";
  }
}
