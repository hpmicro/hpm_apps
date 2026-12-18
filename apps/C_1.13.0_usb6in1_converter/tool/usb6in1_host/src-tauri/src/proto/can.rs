//! CAN tunnel (TUN_ID 0x02) - the only asynchronous tunnel.

pub const CAN_OP_TX: u8 = 0x01;
pub const CAN_OP_RX: u8 = 0x02; // board -> PC notification
pub const CAN_OP_CONFIG: u8 = 0x03;
pub const CAN_OP_STATUS: u8 = 0x04;
pub const CAN_OP_EVENT: u8 = 0x05; // board -> PC event push

pub const CAN_ST_OK: u8 = 0x00;
pub const CAN_ST_ERR: u8 = 0xFF;

/// CONFIG sub-commands.
pub const CAN_SUB_MODE: u8 = 0x01; // param mode(1B): 0=normal 1=loopback_int 2=loopback_ext 3=listen_only
pub const CAN_SUB_BAUDRATE: u8 = 0x02; // param 4B LE
pub const CAN_SUB_GET: u8 = 0x03;
pub const CAN_SUB_CANFD: u8 = 0x04; // param 1B: 0=classic CAN 1=CAN FD
pub const CAN_SUB_DATA_BAUD: u8 = 0x05; // param 4B LE: FD data-phase baudrate

/// PC -> board TX command: flags(1)|id(4 LE)|dlc(1)|data[]
pub const CAN_TX_PAYLOAD_FIXED: usize = 6;
/// Board -> PC RX notification: flags(1)|id(4 LE)|dlc(1)|ts_us(4 LE)|data[]
pub const CAN_RX_PAYLOAD_FIXED: usize = 10;
/// CAN_OP_EVENT: type(1)|code(1)|rsvd(2)|ts_us(4 LE)|value(4 LE)
pub const CAN_EVENT_PAYLOAD_LEN: usize = 12;
pub const CAN_FD_MAX_DATA: usize = 64;

/// Event types (CAN_OP_EVENT payload byte 0).
/// State events use code 0 for entered/active and 1 for exited/recovered.
pub const CAN_EVT_RX_OVERFLOW: u8 = 0x01; // value = frames lost so far
pub const CAN_EVT_BUS_OFF: u8 = 0x02; // value = tec<<8 | rec
pub const CAN_EVT_ERR_WARNING: u8 = 0x03; // value = tec<<8 | rec
pub const CAN_EVT_ERR_PASSIVE: u8 = 0x04; // value = tec<<8 | rec

/// STATUS: base 15 bytes + tx_done(4) + rx_lost(4) on firmware >= 2026-10-28.
pub const CAN_STATUS_BASE_LEN: usize = 15;
pub const CAN_STATUS_FULL_LEN: usize = 23;

pub const CAN_FLAG_EXT_ID: u8 = 0x01;
pub const CAN_FLAG_RTR: u8 = 0x02;
pub const CAN_FLAG_CANFD: u8 = 0x04;
pub const CAN_FLAG_BRS: u8 = 0x08;

pub const CAN_MODE_NORMAL: u8 = 0;
pub const CAN_MODE_LOOPBACK_INTERNAL: u8 = 1;
// 2 = external loopback: removed from the firmware because it could fake a
// successful transmission with no other node on the bus. The value is kept
// reserved so 3 (listen-only) does not change its wire number.
pub const CAN_MODE_LISTEN_ONLY: u8 = 3;
