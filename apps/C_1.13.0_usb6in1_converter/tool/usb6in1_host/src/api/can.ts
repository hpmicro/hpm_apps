// CAN tunnel API: transmit / configure / status + RX frame events (interface 4).

import { invoke } from "@tauri-apps/api/core";
import { listen } from "@tauri-apps/api/event";
import type { CanConfigResp, CanEvent, CanRxEvent, CanStatusResp } from "../types";

/** CAN node modes (match firmware CAN_SUB_MODE).
 *  Mode 2 (external loopback) was removed from the firmware: it was the one
 *  mode that could fake a successful transmission with no other node present.
 *  The value stays reserved so 3 (listen-only) keeps its wire number. */
export const CAN_MODE = {
  NORMAL: 0,
  LOOPBACK_INTERNAL: 1,
  LISTEN_ONLY: 3,
} as const;

/** Bus event kinds (match firmware CAN_EVT_*). */
export const CAN_EVT = {
  RX_OVERFLOW: 1,
  BUS_OFF: 2,
  ERR_WARNING: 3,
  ERR_PASSIVE: 4,
} as const;

/** Transmit one frame (classic CAN <= 8 bytes, CAN FD up to 64). */
export function canTx(opts: {
  ext: boolean;
  rtr: boolean;
  canfd: boolean;
  brs: boolean;
  id: number;
  data: Uint8Array;
}): Promise<void> {
  return invoke("can_tx", {
    ext: opts.ext,
    rtr: opts.rtr,
    canfd: opts.canfd,
    brs: opts.brs,
    id: opts.id,
    data: Array.from(opts.data),
  });
}

/** Configure mode / baudrate / CAN-FD / FD data baudrate (undefined keeps current). */
export function canConfig(
  mode?: number,
  baudrate?: number,
  canfd?: boolean,
  dataBaudrate?: number,
): Promise<CanConfigResp> {
  return invoke<CanConfigResp>("can_config", {
    mode: mode ?? null,
    baudrate: baudrate ?? null,
    canfd: canfd ?? null,
    dataBaudrate: dataBaudrate ?? null,
  });
}

/** Stage all parameters while the controller is silent on the bus. */
export async function canConfigureAll(config: CanConfigResp): Promise<CanConfigResp> {
  await canConfig(CAN_MODE.LISTEN_ONLY);
  await canConfig(undefined, undefined, false);
  await canConfig(undefined, config.baudrate);
  await canConfig(undefined, undefined, undefined, config.baudrate_fd);
  await canConfig(undefined, undefined, config.canfd);
  const actual = await canConfig(config.mode);
  if (actual.mode !== config.mode || actual.baudrate !== config.baudrate ||
      actual.canfd !== config.canfd || actual.baudrate_fd !== config.baudrate_fd) {
    throw new Error("主机 CAN 参数回读与请求不一致");
  }
  return actual;
}

/** Read back error counters / bus activity / TX-RX statistics. */
export function canStatus(): Promise<CanStatusResp> {
  return invoke<CanStatusResp>("can_status");
}

/** Subscribe to received-frame events; returns the unlisten fn. */
export async function onCanRx(cb: (e: CanRxEvent) => void): Promise<() => void> {
  const unlisten = await listen<CanRxEvent>("can-rx", (e) => cb(e.payload));
  return unlisten;
}

/** Subscribe to bus events (overflow / bus-off / error state changes). */
export async function onCanEvent(cb: (e: CanEvent) => void): Promise<() => void> {
  const unlisten = await listen<CanEvent>("can-event", (e) => cb(e.payload));
  return unlisten;
}
