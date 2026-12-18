//! SYS channel (TUN_ID 0x00): device diagnostics.
//!
//! The UART tunnel is a plain CDC byte pipe with no frame protocol, so its
//! counters (dropped bytes / congestion / backlog) cannot be reported inside
//! that tunnel. SYS frames use the same `[id][op][len]` framing and ride on
//! the GPIO endpoints (0x08 / 0x88), so no extra interface or endpoint is
//! needed on the device.

pub const SYS_OP_STATS: u8 = 0x01;
pub const SYS_OP_CLEAR: u8 = 0x02;

pub const SYS_ST_OK: u8 = 0x00;
pub const SYS_ST_ERR: u8 = 0xFF;

/// rx_bytes(4)|rx_overrun(4)|rx_stall(4)|rx_high_water(4)
pub const SYS_STATS_LEN: usize = 16;
