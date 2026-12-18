//! GPIO tunnel (TUN_ID 0x05).

pub const GPIO_OP_DIR: u8 = 0x01;
pub const GPIO_OP_SET: u8 = 0x02;
pub const GPIO_OP_GET: u8 = 0x03;
pub const GPIO_OP_STATUS: u8 = 0x04;

pub const GPIO_ST_OK: u8 = 0x00;
pub const GPIO_ST_ERR: u8 = 0xFF;

pub const GPIO_NUM_PINS: usize = 3;
pub const GPIO_BIT_P0: u8 = 0x01; // PA12 (P1[11])
pub const GPIO_BIT_P1: u8 = 0x02; // PA10 (P1[12])
pub const GPIO_BIT_P2: u8 = 0x04; // PA31 (P1[13])
