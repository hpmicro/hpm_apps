//! PWM tunnel (TUN_ID 0x03).

pub const PWM_OP_CONFIG: u8 = 0x01;
pub const PWM_OP_SET_DUTY: u8 = 0x02;
pub const PWM_OP_STATUS: u8 = 0x03;

pub const PWM_ST_OK: u8 = 0x00;
pub const PWM_ST_ERR: u8 = 0xFF;

pub const PWM_CH_MAX: u8 = 6;

pub const PWM_CONFIG_PAYLOAD_LEN: usize = 8; // ch|freq(4 LE)|duty|invert|enable
pub const PWM_CONFIG_RESP_LEN: usize = 8;
pub const PWM_SET_DUTY_LEN: usize = 2;
pub const PWM_STATUS_FIXED_LEN: usize = 5; // pwm_clk(4 LE)|ch_cnt
pub const PWM_STATUS_PER_CH: usize = 8;
