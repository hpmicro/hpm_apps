// SPI tunnel API: transfer + parameter configuration (interface 2).

import { invoke } from "@tauri-apps/api/core";
import type { SpiInfo } from "../types";

/** SPI parameters that can be applied to the firmware. */
export interface SpiConfig {
  sclk_hz: number;
  cpol: number;
  cpha: number;
  lsb_first: number;
}

/** Read the currently effective SPI parameters from the firmware. */
export function spiInfo(): Promise<SpiInfo> {
  return invoke<SpiInfo>("spi_info");
}

/** Full-duplex SPI transfer; returns the bytes read on MISO. */
export function spiXfer(data: Uint8Array): Promise<number[]> {
  return invoke<number[]>("spi_xfer", { data: Array.from(data) });
}

/** Apply new SPI parameters; returns the effective parameters. */
export function spiConfig(cfg: SpiConfig): Promise<SpiInfo> {
  return invoke<SpiInfo>("spi_config", { cfg });
}
