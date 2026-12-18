//! Tauri IPC commands (frontend invoke entry points).

use tauri::{AppHandle, State};

use crate::can::{self, CanConfigResp, CanState, CanStatusResp};
use crate::device::{self, DeviceInfo};
use crate::gpio::{self, GpioStatusResp};
use crate::i2c::{self, I2cStats, I2cStatusResp};
use crate::pwm::{self, PwmStatusResp};
use crate::spi::{self, SpiConfig, SpiInfo, SpiStats};
use crate::state::AppState;
use crate::sys::{self, SysStats};
use crate::uart::{self, UartState};

/// Open the device and claim the 5 WinUSB interfaces.
#[tauri::command]
pub fn connect(state: State<'_, AppState>) -> Result<DeviceInfo, String> {
    let mut guard = state.0.lock().map_err(|_| "设备状态锁异常".to_string())?;
    if guard.is_some() {
        return Err(device::DeviceError::AlreadyOpen.into());
    }
    let opened = device::open_device().map_err(|e| e.to_string())?;
    let info = opened.info.clone();
    *guard = Some(opened);
    Ok(info)
}

/// Release the device handle.
#[tauri::command]
pub fn disconnect(
    state: State<'_, AppState>,
    can: State<'_, CanState>,
) -> Result<(), String> {
    can::stop_listener(&can);
    let mut guard = state.0.lock().map_err(|_| "设备状态锁异常".to_string())?;
    *guard = None;
    Ok(())
}

// ==================== UART terminal (CDC ACM virtual COM port) ====================

/// Enumerate COM ports, marking the one owned by the usb6in1 device.
#[tauri::command]
pub fn list_com_ports() -> Result<Vec<uart::UartPortInfo>, String> {
    uart::list_com_ports()
}

/// Open the serial port and start the receive thread (emits "uart-data").
#[tauri::command]
pub fn uart_open(
    app: AppHandle,
    state: State<'_, UartState>,
    port_name: String,
    baud: u32,
    data_bits: u8,
    parity: u8,
    stop_bits: u8,
) -> Result<(), String> {
    uart::open_uart(app, &state, &port_name, baud, data_bits, parity, stop_bits)
}

/// Write bytes to the serial port (PC -> board).
#[tauri::command]
pub fn uart_write(state: State<'_, UartState>, data: Vec<u8>) -> Result<usize, String> {
    uart::write_uart(&state, &data)
}

/// Close the serial port.
#[tauri::command]
pub fn uart_close(state: State<'_, UartState>) -> Result<(), String> {
    uart::close_uart(&state);
    Ok(())
}

// ==================== SPI tunnel (WinUSB interface 2) ====================

/// Read the currently effective SPI parameters from the firmware.
#[tauri::command]
pub async fn spi_info(state: State<'_, AppState>) -> Result<SpiInfo, String> {
    spi::spi_info(&state).await
}

/// Full-duplex SPI transfer; returns the bytes read on MISO.
#[tauri::command]
pub async fn spi_xfer(state: State<'_, AppState>, data: Vec<u8>) -> Result<Vec<u8>, String> {
    spi::spi_xfer(&state, data).await
}

/// Reconfigure SCLK / CPOL / CPHA / bit order; returns the effective parameters.
#[tauri::command]
pub async fn spi_config(state: State<'_, AppState>, cfg: SpiConfig) -> Result<SpiInfo, String> {
    spi::spi_config(&state, cfg).await
}

/// Read the SPI diagnostics counters (None on firmware without counters).
#[tauri::command]
pub async fn spi_stats(state: State<'_, AppState>) -> Result<Option<SpiStats>, String> {
    spi::spi_stats(&state).await
}

// ==================== I2C tunnel (WinUSB interface 5) ====================

/// Read back I2C bus status (clock + last error code).
#[tauri::command]
pub async fn i2c_status(state: State<'_, AppState>) -> Result<I2cStatusResp, String> {
    i2c::i2c_status(&state).await
}

/// Probe the bus and return the found device addresses.
#[tauri::command]
pub async fn i2c_scan(state: State<'_, AppState>) -> Result<Vec<u8>, String> {
    i2c::i2c_scan(&state).await
}

/// Register read (reg may be empty for a raw read).
#[tauri::command]
pub async fn i2c_read(
    state: State<'_, AppState>,
    addr: u8,
    reg: Vec<u8>,
    rd_len: u8,
) -> Result<Vec<u8>, String> {
    i2c::i2c_read(&state, addr, &reg, rd_len).await
}

/// Register write (reg may be empty for a raw write).
#[tauri::command]
pub async fn i2c_write(
    state: State<'_, AppState>,
    addr: u8,
    reg: Vec<u8>,
    data: Vec<u8>,
) -> Result<(), String> {
    i2c::i2c_write(&state, addr, &reg, &data).await
}

/// Read the I2C diagnostics counters (None on firmware without counters).
#[tauri::command]
pub async fn i2c_stats(state: State<'_, AppState>) -> Result<Option<I2cStats>, String> {
    i2c::i2c_stats(&state).await
}

// ==================== SYS channel (diagnostics on the GPIO endpoints) ====================

/// Read the UART bridge counters (forwarded bytes / dropped bytes / backlog).
#[tauri::command]
pub async fn sys_stats(state: State<'_, AppState>) -> Result<SysStats, String> {
    sys::sys_stats(&state).await
}

/// Reset the UART bridge counters.
#[tauri::command]
pub async fn sys_clear(state: State<'_, AppState>) -> Result<(), String> {
    sys::sys_clear(&state).await
}

// ==================== PWM tunnel (WinUSB interface 3) ====================

/// Configure a PWM channel (freq / duty / invert / enable).
#[tauri::command]
pub async fn pwm_config(
    state: State<'_, AppState>,
    ch: u8,
    freq: u32,
    duty: u8,
    invert: bool,
    enable: bool,
) -> Result<(), String> {
    pwm::pwm_config(&state, ch, freq, duty, invert, enable).await
}

/// Change duty on the fly.
#[tauri::command]
pub async fn pwm_set_duty(state: State<'_, AppState>, ch: u8, duty: u8) -> Result<(), String> {
    pwm::pwm_set_duty(&state, ch, duty).await
}

/// Read back PWM status (clock + configured channels).
#[tauri::command]
pub async fn pwm_status(state: State<'_, AppState>) -> Result<PwmStatusResp, String> {
    pwm::pwm_status(&state).await
}

// ==================== GPIO tunnel (WinUSB interface 6) ====================

/// Read back GPIO status (pin count / direction / level).
#[tauri::command]
pub async fn gpio_status(state: State<'_, AppState>) -> Result<GpioStatusResp, String> {
    gpio::gpio_status(&state).await
}

/// Set pin directions (mask bits; dir bit=1 output); returns new direction.
#[tauri::command]
pub async fn gpio_dir(state: State<'_, AppState>, mask: u8, dir: u8) -> Result<u8, String> {
    gpio::gpio_dir(&state, mask, dir).await
}

/// Write output levels on masked pins; returns the output latch.
#[tauri::command]
pub async fn gpio_set(state: State<'_, AppState>, mask: u8, val: u8) -> Result<u8, String> {
    gpio::gpio_set(&state, mask, val).await
}

/// Read current pin levels back.
#[tauri::command]
pub async fn gpio_get(state: State<'_, AppState>) -> Result<u8, String> {
    gpio::gpio_get(&state).await
}

// ==================== CAN tunnel (WinUSB interface 4) ====================

/// Transmit one frame (classic CAN <= 8 bytes, or CAN FD up to 64).
#[tauri::command]
pub async fn can_tx(
    app: AppHandle,
    state: State<'_, AppState>,
    can: State<'_, CanState>,
    ext: bool,
    rtr: bool,
    canfd: bool,
    brs: bool,
    id: u32,
    data: Vec<u8>,
) -> Result<(), String> {
    can::can_tx(&app, &state, &can, ext, rtr, canfd, brs, id, data).await
}

/// Configure mode / baudrate / CAN-FD / FD data baudrate (None keeps current).
#[tauri::command]
#[allow(non_snake_case)] // Tauri command args are camelCase to match the frontend
pub async fn can_config(
    app: AppHandle,
    state: State<'_, AppState>,
    can: State<'_, CanState>,
    mode: Option<u8>,
    baudrate: Option<u32>,
    canfd: Option<bool>,
    dataBaudrate: Option<u32>,
) -> Result<CanConfigResp, String> {
    can::can_config(&app, &state, &can, mode, baudrate, canfd, dataBaudrate).await
}

/// Read back error counters / bus activity / TX-RX statistics.
#[tauri::command]
pub async fn can_status(
    app: AppHandle,
    state: State<'_, AppState>,
    can: State<'_, CanState>,
) -> Result<CanStatusResp, String> {
    can::can_status(&app, &state, &can).await
}
