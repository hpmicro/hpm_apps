// Diagnostics API: per-tunnel counters + the SYS channel (UART bridge stats).
//
// SPI/I2C counters come from their own STATUS responses (additive tail), so an
// older firmware simply yields `null` instead of fake zeros. The UART tunnel is
// a plain CDC pipe with no frame protocol, so its counters ride on TUN_ID_SYS,
// which uses the GPIO interface endpoints.

import { invoke } from "@tauri-apps/api/core";
import type { I2cStats, SpiStats, SysStats } from "../types";

/** SPI counters; `null` when the firmware predates them. */
export function spiStats(): Promise<SpiStats | null> {
  return invoke<SpiStats | null>("spi_stats");
}

/** I2C counters; `null` when the firmware predates them. */
export function i2cStats(): Promise<I2cStats | null> {
  return invoke<I2cStats | null>("i2c_stats");
}

/** UART bridge counters (forwarded / dropped bytes / congestion / backlog). */
export function sysStats(): Promise<SysStats> {
  return invoke<SysStats>("sys_stats");
}

/** Reset the UART bridge counters. */
export function sysClear(): Promise<void> {
  return invoke<void>("sys_clear");
}
