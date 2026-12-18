// UART terminal API: port enumeration / open / write / close / data events.

import { invoke } from "@tauri-apps/api/core";
import { listen } from "@tauri-apps/api/event";
import type { UartDataEvent, UartPortInfo } from "../types";

/** Enumerate all COM ports (marking the usb6in1 port). */
export function listComPorts(): Promise<UartPortInfo[]> {
  return invoke<UartPortInfo[]>("list_com_ports");
}

export interface UartOpenOptions {
  portName: string;
  baud: number;
  dataBits: number;
  parity: number;
  stopBits: number;
}

/** Open the serial port and start the receive thread. */
export function uartOpen(opts: UartOpenOptions): Promise<void> {
  return invoke("uart_open", {
    portName: opts.portName,
    baud: opts.baud,
    dataBits: opts.dataBits,
    parity: opts.parity,
    stopBits: opts.stopBits,
  });
}

/** Write bytes to the serial port (PC -> board); returns bytes written. */
export function uartWrite(data: Uint8Array): Promise<number> {
  return invoke<number>("uart_write", { data: Array.from(data) });
}

/** Close the serial port. */
export function uartClose(): Promise<void> {
  return invoke("uart_close");
}

/** Subscribe to received data events (PC <- board); returns the unlisten fn. */
export async function onUartData(
  cb: (data: Uint8Array) => void,
): Promise<() => void> {
  const unlisten = await listen<UartDataEvent>("uart-data", (e) => {
    cb(new Uint8Array(e.payload.data));
  });
  return unlisten;
}

/** Subscribe to port-close events (device unplugged / powered off). */
export async function onUartClosed(cb: () => void): Promise<() => void> {
  const unlisten = await listen("uart-closed", () => cb());
  return unlisten;
}

/** Subscribe to per-second continuity statistics (ramp jump count). */
export async function onUartVerify(
  cb: (v: { total: number; jumps: number }) => void,
): Promise<() => void> {
  const unlisten = await listen<{ total: number; jumps: number }>("uart-verify", (e) =>
    cb(e.payload),
  );
  return unlisten;
}
