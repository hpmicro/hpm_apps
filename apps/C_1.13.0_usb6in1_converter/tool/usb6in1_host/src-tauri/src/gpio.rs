//! GPIO tunnel business: DIR / SET / GET / STATUS (firmware tun_gpio.c).
//!
//! 3 pins, bit0/1/2: PA12 (P1[11]) / PA10 (P1[12]) / PA31 (P1[13]).
//! DIR/SET use a bit mask; direction bit=1 means output.

use std::time::Duration;

use serde::Serialize;

use crate::proto::{self, gpio::*, RespFrame, TUN_ID_GPIO};
use crate::state::AppState;
use crate::tunnel;

/// WINUSB_INTERFACES index: 4 = interface 6 (GPIO).
pub const GPIO_INTF_INDEX: usize = 4;
pub const GPIO_EP_OUT: u8 = 0x08;
pub const GPIO_EP_IN: u8 = 0x88;

const TUNNEL_TIMEOUT: Duration = Duration::from_millis(1000);

/// GPIO status readback: pin count, direction bits, current level bits.
#[derive(Debug, Clone, Serialize)]
pub struct GpioStatusResp {
    pub n: u8,
    pub dir: u8,
    pub level: u8,
}

fn require_ok(resp: &RespFrame) -> Result<(), String> {
    if resp.is_ok() {
        Ok(())
    } else {
        Err("GPIO 操作失败".to_string())
    }
}

async fn transact(state: &AppState, op: u8, payload: &[u8]) -> Result<RespFrame, String> {
    let frame = proto::build_cmd(TUN_ID_GPIO, op, payload);
    tunnel::tunnel_transact(state, GPIO_INTF_INDEX, GPIO_EP_OUT, GPIO_EP_IN, &frame, TUNNEL_TIMEOUT)
        .await
}

/// Read back status (pin count / direction / level).
pub async fn gpio_status(state: &AppState) -> Result<GpioStatusResp, String> {
    let resp = transact(state, GPIO_OP_STATUS, &[]).await?;
    require_ok(&resp)?;
    if resp.payload.len() < 3 {
        return Err("状态响应过短".to_string());
    }
    Ok(GpioStatusResp {
        n: resp.payload[0],
        dir: resp.payload[1],
        level: resp.payload[2],
    })
}

/// Set direction on masked pins (dir bit=1 output); returns new direction.
pub async fn gpio_dir(state: &AppState, mask: u8, dir: u8) -> Result<u8, String> {
    if mask == 0 {
        return Err("方向掩码为空".to_string());
    }
    let resp = transact(state, GPIO_OP_DIR, &[mask, dir]).await?;
    require_ok(&resp)?;
    resp.payload.first().copied().ok_or_else(|| "方向响应过短".to_string())
}

/// Write output levels on masked pins; returns the output latch.
pub async fn gpio_set(state: &AppState, mask: u8, val: u8) -> Result<u8, String> {
    if mask == 0 {
        return Err("写入掩码为空".to_string());
    }
    let resp = transact(state, GPIO_OP_SET, &[mask, val]).await?;
    require_ok(&resp)?;
    resp.payload.first().copied().ok_or_else(|| "电平响应过短".to_string())
}

/// Read back current pin levels (bit0/1/2).
pub async fn gpio_get(state: &AppState) -> Result<u8, String> {
    let resp = transact(state, GPIO_OP_GET, &[]).await?;
    require_ok(&resp)?;
    resp.payload.first().copied().ok_or_else(|| "电平响应过短".to_string())
}
