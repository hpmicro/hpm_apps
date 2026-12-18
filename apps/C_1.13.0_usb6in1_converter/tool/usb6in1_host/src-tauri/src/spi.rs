//! SPI tunnel business: XFER / CONFIG / STATUS (firmware tun_spi.c).
//!
//! SPI uses SPI2 on PB10(CS)/PB11(SCLK)/PB12(MISO)/PB13(MOSI); PA26/PA27
//! stay on PWM permanently, so no pin arbitration exists.

use std::time::Duration;

use serde::{Deserialize, Serialize};

use crate::proto::{self, spi::*, RespFrame, TUN_ID_SPI, TUN_MAX_PAYLOAD};
use crate::state::AppState;
use crate::tunnel;

/// WINUSB_INTERFACES index: 0 = interface 2 (SPI).
pub const SPI_INTF_INDEX: usize = 0;
pub const SPI_EP_OUT: u8 = 0x01;
pub const SPI_EP_IN: u8 = 0x84;

const TUNNEL_TIMEOUT: Duration = Duration::from_millis(1000);
const SCLK_MIN_HZ: u32 = 1_000;
const SCLK_MAX_HZ: u32 = 32_000_000;

/// Effective SPI parameters (returned by STATUS / CONFIG).
#[derive(Debug, Clone, Serialize)]
pub struct SpiInfo {
    pub sclk_hz: u32,
    pub cpol: u8,
    pub cpha: u8,
    pub lsb_first: u8,
    pub bits: u8,
}

/// SPI diagnostics counters (STATUS tail; absent on older firmware).
#[derive(Debug, Clone, Serialize)]
pub struct SpiStats {
    pub xfer_cnt: u32,
    pub timeout_cnt: u16,
    pub err_cnt: u16,
    pub bytes: u32,
}

/// Parameters to apply via SPI_OP_CONFIG.
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct SpiConfig {
    pub sclk_hz: u32,
    pub cpol: u8,
    pub cpha: u8,
    pub lsb_first: u8,
}

fn require_ok(resp: &RespFrame) -> Result<(), String> {
    if resp.is_ok() {
        Ok(())
    } else {
        Err("SPI 传输失败".to_string())
    }
}

/// Parse the 8-byte parameter block (head of a STATUS / CONFIG response).
///
/// CONFIG replies with exactly 8 bytes; STATUS appends the diagnostics block,
/// so anything `>= SPI_PARAMS_LEN` is accepted here and the tail is parsed
/// separately by [`parse_stats`].
fn parse_params(payload: &[u8]) -> Result<SpiInfo, String> {
    if payload.len() < SPI_PARAMS_LEN {
        return Err(format!(
            "SPI 参数响应长度错误: {} 字节（至少 {}）",
            payload.len(),
            SPI_PARAMS_LEN
        ));
    }
    Ok(SpiInfo {
        sclk_hz: u32::from_le_bytes([payload[0], payload[1], payload[2], payload[3]]),
        cpol: payload[4],
        cpha: payload[5],
        lsb_first: payload[6],
        bits: payload[7],
    })
}

/// Parse the diagnostics tail; `None` when the firmware does not send it.
fn parse_stats(payload: &[u8]) -> Option<SpiStats> {
    if payload.len() < SPI_STATUS_RESP_LEN {
        return None;
    }
    Some(SpiStats {
        xfer_cnt: u32::from_le_bytes([payload[8], payload[9], payload[10], payload[11]]),
        timeout_cnt: u16::from_le_bytes([payload[12], payload[13]]),
        err_cnt: u16::from_le_bytes([payload[14], payload[15]]),
        bytes: u32::from_le_bytes([payload[16], payload[17], payload[18], payload[19]]),
    })
}

/// Full-duplex transfer: send `data` on MOSI, return the bytes read on MISO.
pub async fn spi_xfer(state: &AppState, data: Vec<u8>) -> Result<Vec<u8>, String> {
    if data.is_empty() {
        return Err("发送数据为空".to_string());
    }
    if data.len() > TUN_MAX_PAYLOAD {
        return Err(format!("数据过长: {} 字节（上限 {}）", data.len(), TUN_MAX_PAYLOAD));
    }
    let frame = proto::build_cmd(TUN_ID_SPI, SPI_OP_XFER, &data);
    let resp =
        tunnel::tunnel_transact(state, SPI_INTF_INDEX, SPI_EP_OUT, SPI_EP_IN, &frame, TUNNEL_TIMEOUT)
            .await?;
    require_ok(&resp)?;
    Ok(resp.payload)
}

/// Read the currently effective parameters from the firmware (SPI_OP_STATUS).
pub async fn spi_info(state: &AppState) -> Result<SpiInfo, String> {
    let frame = proto::build_cmd(TUN_ID_SPI, SPI_OP_STATUS, &[]);
    let resp =
        tunnel::tunnel_transact(state, SPI_INTF_INDEX, SPI_EP_OUT, SPI_EP_IN, &frame, TUNNEL_TIMEOUT)
            .await?;
    require_ok(&resp)?;
    parse_params(&resp.payload)
}

/// Read the SPI diagnostics counters (STATUS diagnostics block).
///
/// Returns `None` when the firmware predates the counters (8-byte response),
/// so the UI can degrade gracefully instead of showing zeros as if they were
/// real measurements.
pub async fn spi_stats(state: &AppState) -> Result<Option<SpiStats>, String> {
    let frame = proto::build_cmd(TUN_ID_SPI, SPI_OP_STATUS, &[]);
    let resp =
        tunnel::tunnel_transact(state, SPI_INTF_INDEX, SPI_EP_OUT, SPI_EP_IN, &frame, TUNNEL_TIMEOUT)
            .await?;
    require_ok(&resp)?;
    Ok(parse_stats(&resp.payload))
}

/// Apply a new parameter set (SPI_OP_CONFIG); returns the effective parameters.
pub async fn spi_config(state: &AppState, cfg: SpiConfig) -> Result<SpiInfo, String> {
    if !(SCLK_MIN_HZ..=SCLK_MAX_HZ).contains(&cfg.sclk_hz) {
        return Err("SCLK 超出范围（1kHz ~ 32MHz）".to_string());
    }
    if cfg.cpol > 1 || cfg.cpha > 1 || cfg.lsb_first > 1 {
        return Err("CPOL / CPHA / 位序只能为 0 或 1".to_string());
    }
    let mut payload = Vec::with_capacity(SPI_CFG_PAYLOAD_LEN);
    payload.extend_from_slice(&cfg.sclk_hz.to_le_bytes());
    payload.push(cfg.cpol);
    payload.push(cfg.cpha);
    payload.push(cfg.lsb_first);
    let frame = proto::build_cmd(TUN_ID_SPI, SPI_OP_CONFIG, &payload);
    let resp =
        tunnel::tunnel_transact(state, SPI_INTF_INDEX, SPI_EP_OUT, SPI_EP_IN, &frame, TUNNEL_TIMEOUT)
            .await?;
    require_ok(&resp)?;
    parse_params(&resp.payload)
}
