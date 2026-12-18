//! usb6in1_host: Tauri v2 desktop host for the HPM5361 USB 6-in-1 converter.

mod can;
mod commands;
mod device;
mod gpio;
mod i2c;
mod proto;
mod pwm;
mod spi;
mod state;
mod sys;
mod tunnel;
mod uart;

use std::io::Write;
use std::path::Path;

use state::AppState;

/// Mirror logs to stderr (tauri dev console) and `logs/host.log`.
fn init_logger() {
    let log_dir = Path::new("logs");
    let _ = std::fs::create_dir_all(log_dir);
    let log_path = log_dir.join("host.log");
    let file = std::fs::OpenOptions::new()
        .create(true)
        .append(true)
        .open(&log_path)
        .expect("failed to open log file");

    struct DualWriter {
        stderr: std::io::Stderr,
        file: std::fs::File,
    }

    impl Write for DualWriter {
        fn write(&mut self, buf: &[u8]) -> std::io::Result<usize> {
            let n = self.stderr.write(buf)?;
            let _ = self.file.write(buf);
            Ok(n)
        }
        fn flush(&mut self) -> std::io::Result<()> {
            self.stderr.flush()?;
            self.file.flush()
        }
    }

    env_logger::Builder::new()
        .filter_level(log::LevelFilter::Info)
        .target(env_logger::Target::Pipe(Box::new(DualWriter {
            stderr: std::io::stderr(),
            file,
        })))
        .format_timestamp_millis()
        .init();
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    init_logger();

    // Global device handle shared by all commands.
    let app_state = AppState::new();

    tauri::Builder::default()
        .manage(app_state)
        .manage(uart::UartState::default())
        .manage(can::CanState::default())
        .invoke_handler(tauri::generate_handler![
            commands::connect,
            commands::disconnect,
            commands::list_com_ports,
            commands::uart_open,
            commands::uart_write,
            commands::uart_close,
            commands::pwm_config,
            commands::pwm_set_duty,
            commands::pwm_status,
            commands::spi_info,
            commands::spi_xfer,
            commands::spi_config,
            commands::i2c_status,
            commands::i2c_scan,
            commands::i2c_read,
            commands::i2c_write,
            commands::gpio_status,
            commands::gpio_dir,
            commands::gpio_set,
            commands::gpio_get,
            commands::can_tx,
            commands::can_config,
            commands::can_status,
            commands::spi_stats,
            commands::i2c_stats,
            commands::sys_stats,
            commands::sys_clear,
        ])
        .run(tauri::generate_context!())
        .expect("error while running tauri application");
}
