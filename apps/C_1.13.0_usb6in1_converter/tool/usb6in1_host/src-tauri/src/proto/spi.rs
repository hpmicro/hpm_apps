//! SPI tunnel protocol constants (TUN_ID 0x01).

pub const SPI_OP_XFER: u8 = 0x01;
pub const SPI_OP_CONFIG: u8 = 0x02;
pub const SPI_OP_STATUS: u8 = 0x03;

pub const SPI_ST_OK: u8 = 0x00;
pub const SPI_ST_ERR: u8 = 0xFF;

pub const SPI_CFG_PAYLOAD_LEN: usize = 7; // sclk(4B LE)|cpol|cpha|lsb_first
/// Parameter block only (CONFIG response, and the head of STATUS).
pub const SPI_PARAMS_LEN: usize = 8; // sclk(4B LE)|cpol|cpha|lsb_first|bits
/// STATUS = parameters + diagnostics counters (firmware >= 2026-10-28).
pub const SPI_STATUS_RESP_LEN: usize = 20; // params(8)|xfer_cnt(4)|timeout_cnt(2)|err_cnt(2)|bytes(4)

/// Firmware boot defaults for SPI2.
pub const SPI_DEFAULT_SCLK_HZ: u32 = 500_000;
pub const SPI_DEFAULT_CPOL: u8 = 0;
pub const SPI_DEFAULT_CPHA: u8 = 0;
pub const SPI_DEFAULT_LSB_FIRST: u8 = 0;
pub const SPI_DEFAULT_BITS: u8 = 8;
