//! I2C tunnel business: SCAN / READ / WRITE / STATUS (firmware tun_i2c.c).
//!
//! I2C0 = PB02(SCL)/PB03(SDA), 400kHz master, register-style access.
//! READ payload: addr|reg_len|reg[reg_len LE]|rd_len; empty reg = raw read.

use std::time::Duration;

use serde::Serialize;

use crate::proto::{self, i2c::*, RespFrame, TUN_ID_I2C, TUN_MAX_PAYLOAD};
use crate::state::AppState;
use crate::tunnel;

/// WINUSB_INTERFACES index: 3 = interface 5 (I2C).
pub const I2C_INTF_INDEX: usize = 3;
pub const I2C_EP_OUT: u8 = 0x07;
pub const I2C_EP_IN: u8 = 0x87;

const TUNNEL_TIMEOUT: Duration = Duration::from_millis(1000);

#[derive(Debug, Clone, Serialize)]
pub struct I2cStatusResp {
    pub clk_khz: u16,
    pub last_err: u8,
}

/// I2C diagnostics counters (STATUS tail; absent on older firmware).
#[derive(Debug, Clone, Serialize)]
pub struct I2cStats {
    pub ok_cnt: u32,
    pub nack_cnt: u16,
    pub timeout_cnt: u16,
    pub bytes: u32,
}

fn require_ok(resp: &RespFrame) -> Result<(), String> {
    if resp.is_ok() {
        Ok(())
    } else if resp.status == I2C_ST_NACK {
        Err("设备无应答 (NACK)：地址或寄存器不存在".to_string())
    } else {
        Err("I2C 操作失败".to_string())
    }
}

/// Read back bus status (clock + last error code).
pub async fn i2c_status(state: &AppState) -> Result<I2cStatusResp, String> {
    let frame = proto::build_cmd(TUN_ID_I2C, I2C_OP_STATUS, &[]);
    let resp =
        tunnel::tunnel_transact(state, I2C_INTF_INDEX, I2C_EP_OUT, I2C_EP_IN, &frame, TUNNEL_TIMEOUT)
            .await?;
    require_ok(&resp)?;
    if resp.payload.len() < I2C_STATUS_HEAD_LEN {
        return Err("状态响应过短".to_string());
    }
    let p = &resp.payload;
    Ok(I2cStatusResp {
        clk_khz: u16::from_le_bytes([p[0], p[1]]),
        last_err: p[2],
    })
}

/// Read the I2C diagnostics counters (STATUS diagnostics block).
///
/// `None` when the firmware predates the counters (3-byte response).
pub async fn i2c_stats(state: &AppState) -> Result<Option<I2cStats>, String> {
    let frame = proto::build_cmd(TUN_ID_I2C, I2C_OP_STATUS, &[]);
    let resp =
        tunnel::tunnel_transact(state, I2C_INTF_INDEX, I2C_EP_OUT, I2C_EP_IN, &frame, TUNNEL_TIMEOUT)
            .await?;
    require_ok(&resp)?;
    if resp.payload.len() < I2C_STATUS_RESP_LEN {
        return Ok(None);
    }
    let p = &resp.payload;
    Ok(Some(I2cStats {
        ok_cnt: u32::from_le_bytes([p[4], p[5], p[6], p[7]]),
        nack_cnt: u16::from_le_bytes([p[8], p[9]]),
        timeout_cnt: u16::from_le_bytes([p[10], p[11]]),
        bytes: u32::from_le_bytes([p[12], p[13], p[14], p[15]]),
    }))
}

/// Probe 0x03..=0x77 for ACK; returns the found 7-bit addresses.
pub async fn i2c_scan(state: &AppState) -> Result<Vec<u8>, String> {
    let frame = proto::build_cmd(TUN_ID_I2C, I2C_OP_SCAN, &[]);
    let resp =
        tunnel::tunnel_transact(state, I2C_INTF_INDEX, I2C_EP_OUT, I2C_EP_IN, &frame, TUNNEL_TIMEOUT)
            .await?;
    require_ok(&resp)?;
    Ok(resp.payload)
}

/// Build the common addr|reg_len|reg prefix for READ/WRITE.
fn reg_prefix(addr: u8, reg: &[u8]) -> Result<Vec<u8>, String> {
    if reg.len() > I2C_MAX_REG_LEN {
        return Err(format!("寄存器地址过长: {} 字节（上限 {}）", reg.len(), I2C_MAX_REG_LEN));
    }
    let mut p = Vec::with_capacity(2 + reg.len());
    p.push(addr);
    p.push(reg.len() as u8);
    p.extend_from_slice(reg);
    Ok(p)
}

/// Register read; empty `reg` performs a raw read.
pub async fn i2c_read(
    state: &AppState,
    addr: u8,
    reg: &[u8],
    rd_len: u8,
) -> Result<Vec<u8>, String> {
    if rd_len == 0 || rd_len as usize > TUN_MAX_PAYLOAD {
        return Err(format!("读取长度无效: {}", rd_len));
    }
    let mut payload = reg_prefix(addr, reg)?;
    payload.push(rd_len);
    let frame = proto::build_cmd(TUN_ID_I2C, I2C_OP_READ, &payload);
    let resp =
        tunnel::tunnel_transact(state, I2C_INTF_INDEX, I2C_EP_OUT, I2C_EP_IN, &frame, TUNNEL_TIMEOUT)
            .await?;
    require_ok(&resp)?;
    Ok(resp.payload)
}

/// Register write; empty `reg` performs a raw write.
pub async fn i2c_write(state: &AppState, addr: u8, reg: &[u8], data: &[u8]) -> Result<(), String> {
    if data.len() > TUN_MAX_PAYLOAD {
        return Err(format!("数据过长: {} 字节（上限 {}）", data.len(), TUN_MAX_PAYLOAD));
    }
    let mut payload = reg_prefix(addr, reg)?;
    payload.extend_from_slice(data);
    let frame = proto::build_cmd(TUN_ID_I2C, I2C_OP_WRITE, &payload);
    let resp =
        tunnel::tunnel_transact(state, I2C_INTF_INDEX, I2C_EP_OUT, I2C_EP_IN, &frame, TUNNEL_TIMEOUT)
            .await?;
    require_ok(&resp)
}
