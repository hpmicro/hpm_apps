// PWM tunnel API (Rust commands: pwm_config / pwm_set_duty / pwm_status).

import { invoke } from "@tauri-apps/api/core";
import type { PwmStatusResp } from "../types";

/** Configure a channel (freq / duty / invert / enable in one shot). */
export function pwmConfig(ch: number, freq: number, duty: number, invert: boolean, enable: boolean): Promise<void> {
  return invoke("pwm_config", { ch, freq, duty, invert, enable });
}

/** Change duty on the fly. */
export function pwmSetDuty(ch: number, duty: number): Promise<void> {
  return invoke("pwm_set_duty", { ch, duty });
}

/** Read back the PWM status. */
export function pwmStatus(): Promise<PwmStatusResp> {
  return invoke("pwm_status");
}
