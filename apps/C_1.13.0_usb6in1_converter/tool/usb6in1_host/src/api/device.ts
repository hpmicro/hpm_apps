import { invoke } from "@tauri-apps/api/core";
import type { DeviceInfo } from "../types";

/** Open the device and claim the 5 WinUSB interfaces. */
export function connect(): Promise<DeviceInfo> {
  return invoke<DeviceInfo>("connect");
}

/** Release the device. */
export function disconnect(): Promise<void> {
  return invoke<void>("disconnect");
}
