//! UART terminal: CDC ACM virtual COM port (Windows usbser driver).
//!
//! The firmware bridges the COM data to UART2: PC write -> CDC OUT EP ->
//! UART DMA; UART2 RX -> CDC IN EP -> PC read. Windows sends SET_LINE_CODING
//! on open, reconfiguring the firmware UART, so this module is a plain
//! serialport read/write.

use std::sync::{Arc, Mutex};

use serde::Serialize;
use tauri::{AppHandle, Emitter};

/// Firmware VID / PID (same as device.rs, used to mark the usb6in1 COM port).
pub const USBD_VID: u16 = 0x34B7;
pub const USBD_PID: u16 = 0x6FFF;

/// Global serial session (shared across commands; the reader thread holds an Arc).
#[derive(Default)]
pub struct UartState {
    pub port: Arc<Mutex<Option<Box<dyn serialport::SerialPort>>>>,
    pub open_port_name: Arc<Mutex<Option<String>>>,
}

#[derive(Debug, Clone, Serialize)]
pub struct UartPortInfo {
    pub name: String,
    /// Whether the port belongs to this firmware device (VID/PID match).
    pub is_usb6in1: bool,
    pub vid: Option<u16>,
    pub pid: Option<u16>,
}

/// "uart-data" event payload (PC <- board, raw bytes).
#[derive(Debug, Clone, Serialize)]
pub struct UartDataEvent {
    pub data: Vec<u8>,
}

/// "uart-verify" event payload: running continuity statistics.
/// The slave sends a 0x00..0xFF repeating ramp, so every byte is unique:
/// jumps==0 proves the whole path lost zero bytes.
#[derive(Debug, Clone, Serialize)]
pub struct UartVerifyEvent {
    pub total: u64,
    pub jumps: u64,
}

/// Enumerate all COM ports, marking the usb6in1 device's port.
pub fn list_com_ports() -> Result<Vec<UartPortInfo>, String> {
    let ports = serialport::available_ports().map_err(|e| e.to_string())?;
    Ok(ports
        .into_iter()
        .map(|p| {
            let (vid, pid) = match &p.port_type {
                serialport::SerialPortType::UsbPort(usb) => (Some(usb.vid), Some(usb.pid)),
                _ => (None, None),
            };
            let is_usb6in1 = vid == Some(USBD_VID) && pid == Some(USBD_PID);
            UartPortInfo {
                name: p.port_name,
                is_usb6in1,
                vid,
                pid,
            }
        })
        .collect())
}

/// Open the serial port and start the read thread (emits "uart-data").
pub fn open_uart(
    app: AppHandle,
    state: &UartState,
    port_name: &str,
    baud: u32,
    data_bits: u8,
    parity: u8,
    stop_bits: u8,
) -> Result<(), String> {
    close_uart(state);

    let data_bits = match data_bits {
        5 => serialport::DataBits::Five,
        6 => serialport::DataBits::Six,
        7 => serialport::DataBits::Seven,
        _ => serialport::DataBits::Eight,
    };
    let parity = match parity {
        1 => serialport::Parity::Odd,
        2 => serialport::Parity::Even,
        _ => serialport::Parity::None,
    };
    let stop_bits = if stop_bits == 2 {
        serialport::StopBits::Two
    } else {
        serialport::StopBits::One
    };

    // Non-blocking read: a blocking read under the port lock would stall
    // writes for seconds. timeout=0 -> read returns immediately.
    let mut port = serialport::new(port_name, baud)
        .data_bits(data_bits)
        .parity(parity)
        .stop_bits(stop_bits)
        .timeout(std::time::Duration::ZERO)
        .open()
        .map_err(|e| format!("Failed to open {}: {}", port_name, e))?;

    // Assert DTR/RTS: third-party terminals assert them by default and the
    // Windows usbser driver may depend on DTR for write scheduling.
    let _ = port.write_data_terminal_ready(true);
    let _ = port.write_request_to_send(true);

    *state.open_port_name.lock().unwrap() = Some(port_name.to_string());
    *state.port.lock().unwrap() = Some(port);

    let port_arc = state.port.clone();
    std::thread::spawn(move || {
        let mut buf = [0u8; 4096];
        let mut verify_total: u64 = 0;
        let mut verify_jumps: u64 = 0;
        let mut verify_last = std::time::Instant::now();
        let mut expected: Option<u8> = None;
        loop {
            let n = {
                let mut guard = port_arc.lock().unwrap();
                match guard.as_mut() {
                    Some(p) => p.read(&mut buf),
                    None => break,
                }
            };
            match n {
                Ok(0) => {
                    std::thread::sleep(std::time::Duration::from_millis(2));
                }
                Ok(len) => {
                    for &b in &buf[..len] {
                        if let Some(e) = expected {
                            if b != e {
                                verify_jumps += 1;
                            }
                        }
                        expected = Some(b.wrapping_add(1));
                        verify_total += 1;
                    }
                    // Emit immediately on every read, no batching.
                    let _ = app.emit(
                        "uart-data",
                        UartDataEvent { data: buf[..len].to_vec() },
                    );
                    if verify_last.elapsed().as_secs() >= 1 {
                        let _ = app.emit(
                            "uart-verify",
                            UartVerifyEvent { total: verify_total, jumps: verify_jumps },
                        );
                        verify_last = std::time::Instant::now();
                    }
                }
                Err(e) if e.kind() == std::io::ErrorKind::TimedOut => {
                    std::thread::sleep(std::time::Duration::from_millis(2));
                }
                Err(_) => {
                    let _ = app.emit("uart-closed", ());
                    break;
                }
            }
        }
    });

    Ok(())
}

/// Write bytes to the serial port (PC -> board).
pub fn write_uart(state: &UartState, data: &[u8]) -> Result<usize, String> {
    let mut guard = state.port.lock().unwrap();
    let port = guard
        .as_mut()
        .ok_or_else(|| "Serial port not open".to_string())?;
    port.write(data).map_err(|e| e.to_string())
}

/// Close the serial port (dropping the handle makes the read thread exit).
pub fn close_uart(state: &UartState) {
    *state.open_port_name.lock().unwrap() = None;
    let port = state.port.lock().unwrap().take();
    if port.is_some() {
        /* usbser CloseHandle waits for pending IN IRPs to drain/cancel; at
         * 5M+ the firmware keeps the IN endpoint busy, so that drop blocks
         * the command thread for hundreds of ms. Do it off-thread: the
         * reader loop exits as soon as it sees the port gone (None). */
        std::thread::spawn(move || {
            drop(port);
        });
    }
}
