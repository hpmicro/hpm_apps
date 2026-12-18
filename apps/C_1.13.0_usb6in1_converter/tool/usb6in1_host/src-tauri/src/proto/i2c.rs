//! I2C tunnel (TUN_ID 0x04).

pub const I2C_OP_READ: u8 = 0x01;
pub const I2C_OP_WRITE: u8 = 0x02;
pub const I2C_OP_SCAN: u8 = 0x03;
pub const I2C_OP_STATUS: u8 = 0x04;

pub const I2C_ST_OK: u8 = 0x00;
pub const I2C_ST_NACK: u8 = 0x01;
pub const I2C_ST_ERR: u8 = 0xFF;

pub const I2C_MAX_REG_LEN: usize = 4;
pub const I2C_DEFAULT_KHZ: u16 = 400;

/// STATUS = clock/last_err head + diagnostics counters (firmware >= 2026-10-28).
/// clk_khz(2)|last_err(1)|rsvd(1)|ok_cnt(4)|nack_cnt(2)|timeout_cnt(2)|bytes(4)
pub const I2C_STATUS_HEAD_LEN: usize = 3;
pub const I2C_STATUS_RESP_LEN: usize = 16;
