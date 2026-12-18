// GPIO tunnel API: status / direction / output / readback (interface 6).

import { invoke } from "@tauri-apps/api/core";
import type { GpioStatusResp } from "../types";

/** Read back status (pin count / direction / level). */
export function gpioStatus(): Promise<GpioStatusResp> {
  return invoke<GpioStatusResp>("gpio_status");
}

/** Set direction on masked pins (dir bit=1 output); returns new direction. */
export function gpioDir(mask: number, dir: number): Promise<number> {
  return invoke<number>("gpio_dir", { mask, dir });
}

/** Write output levels on masked pins; returns the output latch. */
export function gpioSet(mask: number, val: number): Promise<number> {
  return invoke<number>("gpio_set", { mask, val });
}

/** Read current pin levels back. */
export function gpioGet(): Promise<number> {
  return invoke<number>("gpio_get");
}
