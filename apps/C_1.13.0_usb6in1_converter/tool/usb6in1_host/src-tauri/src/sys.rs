//! SYS channel business: device diagnostics (firmware tun_gpio.c, TUN_ID 0x00).
//!
//! SYS frames ride on the GPIO interface endpoints (0x08 / 0x88), so this
//! module reuses the GPIO interface index. The UART tunnel is a plain CDC pipe
//! and has no frame protocol of its own, which is why its counters live here.

use std::time::Duration;

use serde::Serialize;

use crate::gpio::{GPIO_EP_IN, GPIO_EP_OUT, GPIO_INTF_INDEX};
use crate::proto::{self, sys::*, RespFrame, TUN_ID_SYS};
use crate::state::AppState;
use crate::tunnel;

/// Shorter than the other tunnels: an old firmware simply has no SYS channel,
/// so a missing answer should degrade the diagnostics page quickly instead of
/// blocking the UI for a second.
const TUNNEL_TIMEOUT: Duration = Duration::from_millis(500);

/// UART (CDC bridge) diagnostics counters.
#[derive(Debug, Clone, Serialize)]
pub struct SysStats {
    /// Bytes forwarded from UART to USB.
    pub uart_rx_bytes: u32,
    /// Bytes lost: the USB IN side stalled long enough for the DMA ring to
    /// wrap over undrained data. Non-zero means the log stream has holes.
    pub uart_rx_overrun: u32,
    /// Drains that found both USB IN buffers busy (congestion, not loss).
    pub uart_rx_stall: u32,
    /// Worst-case backlog seen in the RX ring, in bytes.
    pub uart_rx_high_water: u32,
}

fn require_ok(resp: &RespFrame) -> Result<(), String> {
    if resp.is_ok() {
        Ok(())
    } else {
        Err("SYS 通道操作失败（固件可能不支持诊断计数）".to_string())
    }
}

async fn transact(state: &AppState, op: u8) -> Result<RespFrame, String> {
    let frame = proto::build_cmd(TUN_ID_SYS, op, &[]);
    tunnel::tunnel_transact(state, GPIO_INTF_INDEX, GPIO_EP_OUT, GPIO_EP_IN, &frame, TUNNEL_TIMEOUT)
        .await
}

/// Read the UART bridge counters.
pub async fn sys_stats(state: &AppState) -> Result<SysStats, String> {
    let resp = transact(state, SYS_OP_STATS).await?;
    require_ok(&resp)?;
    if resp.payload.len() < SYS_STATS_LEN {
        return Err(format!(
            "诊断响应长度错误: {} 字节（期望 {}）",
            resp.payload.len(),
            SYS_STATS_LEN
        ));
    }
    let p = &resp.payload;
    Ok(SysStats {
        uart_rx_bytes: u32::from_le_bytes([p[0], p[1], p[2], p[3]]),
        uart_rx_overrun: u32::from_le_bytes([p[4], p[5], p[6], p[7]]),
        uart_rx_stall: u32::from_le_bytes([p[8], p[9], p[10], p[11]]),
        uart_rx_high_water: u32::from_le_bytes([p[12], p[13], p[14], p[15]]),
    })
}

/// Reset the UART bridge counters (useful before a "measure this run" test).
pub async fn sys_clear(state: &AppState) -> Result<(), String> {
    let resp = transact(state, SYS_OP_CLEAR).await?;
    require_ok(&resp)
}
