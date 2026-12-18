//! Device layer: nusb wrapper (open / claim the 5 WinUSB interfaces).
//!
//! VID/PID filtering and string descriptors are read during enumeration.
//! Interfaces 0-1 are CDC ACM (owned by the usbser driver); interfaces 2-6
//! are the WinUSB tunnels (SPI/PWM/CAN/I2C/GPIO).

use serde::Serialize;

/// Firmware VID / PID (usb6in1_converter: VID 0x34B7 / PID 0x6FFF).
pub const USBD_VID: u16 = 0x34B7;
pub const USBD_PID: u16 = 0x6FFF;

/// The 5 WinUSB interfaces (interfaces 0-1 are CDC ACM).
pub const WINUSB_INTERFACES: [u8; 5] = [2, 3, 4, 5, 6];

#[derive(Debug, thiserror::Error)]
pub enum DeviceError {
    #[error("未找到 usb6in1 设备（VID {:#06X} PID {:#06X}），请确认设备已连接并完成枚举", USBD_VID, USBD_PID)]
    NotFound,
    #[error("USB 错误: {0}")]
    Usb(#[from] nusb::Error),
    #[error("接口 {0} claim 失败（可能被其他驱动占用）: {1}")]
    ClaimFailed(u8, String),
    #[error("设备句柄已被占用，请先断开")]
    AlreadyOpen,
}

impl From<DeviceError> for String {
    fn from(e: DeviceError) -> Self {
        e.to_string()
    }
}

#[derive(Debug, Clone, Serialize)]
pub struct DeviceInfo {
    pub serial: String,
    pub product: String,
    pub connected: bool,
}

/// Open device: Device + claimed interfaces.
pub struct OpenedDevice {
    /// Kept alive for the whole session: dropping it closes the device.
    #[allow(dead_code)]
    pub device: nusb::Device,
    pub interfaces: Vec<nusb::Interface>,
    pub info: DeviceInfo,
}

/// Open the device and claim the 5 WinUSB interfaces.
pub fn open_device() -> Result<OpenedDevice, DeviceError> {
    let mut found: Option<(nusb::DeviceInfo, nusb::Device)> = None;
    for info in nusb::list_devices()? {
        if info.vendor_id() == USBD_VID && info.product_id() == USBD_PID {
            let dev = info.open()?;
            found = Some((info, dev));
            break;
        }
    }
    let (info, device) = found.ok_or(DeviceError::NotFound)?;
    let serial = info.serial_number().unwrap_or_default().to_string();
    let product = info.product_string().unwrap_or_default().to_string();

    let mut interfaces = Vec::with_capacity(WINUSB_INTERFACES.len());
    for intf_num in WINUSB_INTERFACES {
        let intf = device
            .claim_interface(intf_num)
            .map_err(|e| DeviceError::ClaimFailed(intf_num, e.to_string()))?;
        interfaces.push(intf);
    }

    Ok(OpenedDevice {
        device,
        interfaces,
        info: DeviceInfo {
            serial,
            product,
            connected: true,
        },
    })
}
