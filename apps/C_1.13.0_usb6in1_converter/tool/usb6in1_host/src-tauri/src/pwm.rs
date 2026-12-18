//! PWM tunnel business: CONFIG / SET_DUTY / STATUS (firmware tun_pwm.c).
//!
//! PA26/PA27 are permanently owned by PWM (P2/P3); SPI uses SPI2, so no
//! pin arbitration exists.

use std::time::Duration;

use serde::Serialize;

use crate::proto::{self, pwm::*, RespFrame, TUN_ID_PWM};
use crate::state::AppState;
use crate::tunnel;

/// WINUSB_INTERFACES index: 1 = interface 3 (PWM).
pub const PWM_INTF_INDEX: usize = 1;
pub const PWM_EP_OUT: u8 = 0x05;
pub const PWM_EP_IN: u8 = 0x85;

const TUNNEL_TIMEOUT: Duration = Duration::from_millis(1000);

#[derive(Debug, Clone, Serialize)]
pub struct PwmChannelStatus {
    pub ch: u8,
    pub enabled: bool,
    pub freq: u32,
    pub duty: u8,
    pub invert: bool,
}

#[derive(Debug, Clone, Serialize)]
pub struct PwmStatusResp {
    pub pwm_clk: u32,
    pub channels: Vec<PwmChannelStatus>,
}

fn require_ok(resp: &RespFrame) -> Result<(), String> {
    if resp.is_ok() {
        Ok(())
    } else {
        Err("固件返回错误".to_string())
    }
}

/// Configure a channel (freq / duty / invert / enable in one shot).
pub async fn pwm_config(
    state: &AppState,
    ch: u8,
    freq: u32,
    duty: u8,
    invert: bool,
    enable: bool,
) -> Result<(), String> {
    if ch >= PWM_CH_MAX {
        return Err(format!("通道号无效: {}", ch));
    }
    if duty > 100 {
        return Err(format!("占空比无效: {}（0-100）", duty));
    }
    let mut payload = Vec::with_capacity(PWM_CONFIG_PAYLOAD_LEN);
    payload.push(ch);
    payload.extend_from_slice(&freq.to_le_bytes());
    payload.push(duty);
    payload.push(invert as u8);
    payload.push(enable as u8);
    let frame = proto::build_cmd(TUN_ID_PWM, PWM_OP_CONFIG, &payload);
    let resp =
        tunnel::tunnel_transact(state, PWM_INTF_INDEX, PWM_EP_OUT, PWM_EP_IN, &frame, TUNNEL_TIMEOUT)
            .await?;
    require_ok(&resp)
}

/// Change duty on the fly.
pub async fn pwm_set_duty(state: &AppState, ch: u8, duty: u8) -> Result<(), String> {
    if duty > 100 {
        return Err(format!("占空比无效: {}（0-100）", duty));
    }
    let frame = proto::build_cmd(TUN_ID_PWM, PWM_OP_SET_DUTY, &[ch, duty]);
    let resp =
        tunnel::tunnel_transact(state, PWM_INTF_INDEX, PWM_EP_OUT, PWM_EP_IN, &frame, TUNNEL_TIMEOUT)
            .await?;
    require_ok(&resp)
}

/// Read back the PWM clock and all configured channels.
pub async fn pwm_status(state: &AppState) -> Result<PwmStatusResp, String> {
    let frame = proto::build_cmd(TUN_ID_PWM, PWM_OP_STATUS, &[]);
    let resp =
        tunnel::tunnel_transact(state, PWM_INTF_INDEX, PWM_EP_OUT, PWM_EP_IN, &frame, TUNNEL_TIMEOUT)
            .await?;
    require_ok(&resp)?;

    let p = &resp.payload;
    if p.len() < PWM_STATUS_FIXED_LEN {
        return Err(format!("状态响应过短: {} 字节", p.len()));
    }
    let pwm_clk = u32::from_le_bytes([p[0], p[1], p[2], p[3]]);
    let ch_cnt = p[4] as usize;
    let need = PWM_STATUS_FIXED_LEN + ch_cnt * PWM_STATUS_PER_CH;
    if p.len() < need {
        return Err(format!("状态响应长度不符: 期望 {} 实际 {}", need, p.len()));
    }
    let mut channels = Vec::with_capacity(ch_cnt);
    for i in 0..ch_cnt {
        let q = &p[PWM_STATUS_FIXED_LEN + i * PWM_STATUS_PER_CH..];
        channels.push(PwmChannelStatus {
            ch: q[0],
            enabled: q[1] != 0,
            freq: u32::from_le_bytes([q[2], q[3], q[4], q[5]]),
            duty: q[6],
            invert: q[7] != 0,
        });
    }
    Ok(PwmStatusResp { pwm_clk, channels })
}
