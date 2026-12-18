// Types shared with the Rust backend (commands.rs).

export interface DeviceInfo {
  /** USB serial number. */
  serial: string;
  /** Product string. */
  product: string;
  /** Whether the device is opened and claimed. */
  connected: boolean;
}

export interface UartPortInfo {
  /** Port name, e.g. COM5. */
  name: string;
  /** Whether the port belongs to this firmware device (VID/PID match). */
  is_usb6in1: boolean;
  vid?: number | null;
  pid?: number | null;
}

/** "uart-data" event payload (PC <- board, raw bytes). */
export interface UartDataEvent {
  data: number[];
}

/** Single PWM channel status (firmware STATUS readback). */
export interface PwmChannelStatus {
  ch: number;
  enabled: boolean;
  freq: number;
  duty: number;
  invert: boolean;
}

/** PWM status response (clock + configured channels). */
export interface PwmStatusResp {
  pwm_clk: number;
  channels: PwmChannelStatus[];
}

/** Fixed SPI parameters (firmware, not yet configurable). */
export interface SpiInfo {
  sclk_hz: number;
  cpol: number;
  cpha: number;
  lsb_first: number;
  bits: number;
}

/** I2C bus status (clock + last error code). */
export interface I2cStatusResp {
  clk_khz: number;
  last_err: number;
}

/** SPI diagnostics counters (STATUS tail). null = firmware without counters. */
export interface SpiStats {
  xfer_cnt: number;
  timeout_cnt: number;
  err_cnt: number;
  bytes: number;
}

/** I2C diagnostics counters (STATUS tail). null = firmware without counters. */
export interface I2cStats {
  ok_cnt: number;
  nack_cnt: number;
  timeout_cnt: number;
  bytes: number;
}

/** UART bridge diagnostics (SYS channel over the GPIO endpoints). */
export interface SysStats {
  /** Bytes forwarded from UART to USB. */
  uart_rx_bytes: number;
  /** Bytes lost: the USB IN side stalled long enough for the ring to wrap. */
  uart_rx_overrun: number;
  /** Drains that found both USB IN buffers busy (congestion, not loss). */
  uart_rx_stall: number;
  /** Worst-case backlog seen in the RX ring, in bytes. */
  uart_rx_high_water: number;
}

/** GPIO status readback (pin count, direction bits, level bits). */
export interface GpioStatusResp {
  n: number;
  dir: number;
  level: number;
}

/** CAN frame received on the bus (board -> PC, "can-rx" event). */
export interface CanRxEvent {
  ext: boolean;
  rtr: boolean;
  canfd: boolean;
  brs: boolean;
  id: number;
  dlc: number;
  /** Firmware-side arrival timestamp in microseconds (0 = not available). */
  ts_us: number;
  data: number[];
}

/** Asynchronous bus event (board -> PC, "can-event"): overflow / bus-off / error state. */
export interface CanEvent {
  /** 1 = RX FIFO overflow, 2 = bus-off, 3 = error warning, 4 = error passive. */
  kind: number;
  code: number;
  ts_us: number;
  /** kind-dependent: overflow -> frames lost so far, error states -> tec<<8 | rec. */
  value: number;
}

/** CAN config readback (mode / baudrate / CAN-FD / FD data baudrate). */
export interface CanConfigResp {
  mode: number;
  baudrate: number;
  canfd: boolean;
  baudrate_fd: number;
}

/** CAN status readback (error counters / activity / statistics). */
export interface CanStatusResp {
  tx_err: number;
  rx_err: number;
  activity: number;
  /** Frames accepted into the MCU TX FIFO. */
  tx_cnt: number;
  rx_cnt: number;
  drop: number;
  /** Frames actually transmitted on the bus (ACKed). */
  tx_done: number;
  /** Frames lost to an RX FIFO overrun. */
  rx_lost: number;
}
