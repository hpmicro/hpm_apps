// I2C tunnel API: status / scan / register read-write (interface 5).

import { invoke } from "@tauri-apps/api/core";
import type { I2cStatusResp } from "../types";

/** Read back bus status (clock + last error). */
export function i2cStatus(): Promise<I2cStatusResp> {
  return invoke<I2cStatusResp>("i2c_status");
}

/** Probe the bus and return the found 7-bit device addresses. */
export function i2cScan(): Promise<number[]> {
  return invoke<number[]>("i2c_scan");
}

/** Register read; empty `reg` performs a raw read. */
export function i2cRead(addr: number, reg: number[], rdLen: number): Promise<number[]> {
  return invoke<number[]>("i2c_read", { addr, reg, rdLen });
}

/** Register write; empty `reg` performs a raw write. */
export function i2cWrite(addr: number, reg: number[], data: number[]): Promise<void> {
  return invoke<void>("i2c_write", { addr, reg, data });
}
