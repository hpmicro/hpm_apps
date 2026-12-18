//! Wire protocol, mirroring the firmware tun_proto.h.
//!
//! Command frame: 4-byte header [TUN_ID][op][len_lo][len_hi] + payload.
//! Response frame: 5-byte header [TUN_ID][op][status][len_lo][len_hi] + payload.
//!
//! Protocol constants are part of the wire spec even where the matching
//! tunnel is not implemented yet, so dead_code is allowed here.
#![allow(dead_code)]

pub mod can;
pub mod gpio;
pub mod i2c;
pub mod pwm;
pub mod spi;
pub mod sys;

/// Command header length (without payload).
pub const TUN_HEADER_LEN: usize = 4;
/// Response header length (without payload).
pub const TUN_RESP_HEADER_LEN: usize = 5;
pub const TUN_MAX_PAYLOAD: usize = 512;

/// Tunnel IDs.
pub const TUN_ID_SYS: u8 = 0x00;
pub const TUN_ID_SPI: u8 = 0x01;
pub const TUN_ID_CAN: u8 = 0x02;
pub const TUN_ID_PWM: u8 = 0x03;
pub const TUN_ID_I2C: u8 = 0x04;
pub const TUN_ID_GPIO: u8 = 0x05;

/// Build a command frame (PC -> board).
pub fn build_cmd(tun_id: u8, op: u8, payload: &[u8]) -> Vec<u8> {
    debug_assert!(payload.len() <= TUN_MAX_PAYLOAD);
    let len = payload.len() as u16;
    let mut frame = Vec::with_capacity(TUN_HEADER_LEN + payload.len());
    frame.push(tun_id);
    frame.push(op);
    frame.push((len & 0xFF) as u8);
    frame.push((len >> 8) as u8);
    frame.extend_from_slice(payload);
    frame
}

/// Parsed response frame (board -> PC).
#[derive(Debug, Clone)]
pub struct RespFrame {
    pub tun_id: u8,
    pub op: u8,
    pub status: u8,
    pub payload: Vec<u8>,
}

impl RespFrame {
    pub fn is_ok(&self) -> bool {
        self.status == 0x00
    }
}

/// Parse a response frame; returns None on malformed data.
pub fn parse_resp(data: &[u8]) -> Option<RespFrame> {
    if data.len() < TUN_RESP_HEADER_LEN {
        return None;
    }
    let len = u16::from_le_bytes([data[3], data[4]]) as usize;
    if data.len() < TUN_RESP_HEADER_LEN + len {
        return None;
    }
    Some(RespFrame {
        tun_id: data[0],
        op: data[1],
        status: data[2],
        payload: data[5..5 + len].to_vec(),
    })
}
