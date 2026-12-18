//! CAN tunnel business (TUN_ID 0x02) - the only asynchronous tunnel.
//!
//! RX notifications (CAN_OP_RX) are pushed as "can-rx" events by a
//! dedicated IN-endpoint reader task; command responses (TX/CONFIG/STATUS)
//! are queued by the same reader and consumed by the waiting command.
//! CAN commands are serialized by a per-tunnel lock (one reader consumer).
//!
//! MCAN3 = PY04(RXD)/PY05(TXD); default mode loopback_internal, 500 kbit/s.

use std::collections::VecDeque;
use std::sync::{Arc, Mutex, OnceLock};
use std::time::{Duration, Instant};

use nusb::transfer::RequestBuffer;
use serde::Serialize;
use tauri::{AppHandle, Emitter};
use tokio::sync::Mutex as AsyncMutex;

use crate::proto::{self, can::*, RespFrame, TUN_ID_CAN};
use crate::state::AppState;

/// WINUSB_INTERFACES index: 2 = interface 4 (CAN).
pub const CAN_INTF_INDEX: usize = 2;
pub const CAN_EP_OUT: u8 = 0x06;
pub const CAN_EP_IN: u8 = 0x86;

const TUNNEL_TIMEOUT: Duration = Duration::from_millis(1000);

/// Background IN reader + shared response queue, one per device session.
#[derive(Default)]
pub struct CanState {
    listener: Arc<Mutex<Option<tokio::task::JoinHandle<()>>>>,
    resp_queue: Arc<Mutex<VecDeque<RespFrame>>>,
}

/// A CAN frame received on the bus (board -> PC, "can-rx" event).
#[derive(Debug, Clone, Serialize)]
pub struct CanRxEvent {
    pub ext: bool,
    pub rtr: bool,
    pub canfd: bool,
    pub brs: bool,
    pub id: u32,
    pub dlc: u8,
    /// Firmware-side arrival timestamp, microseconds since boot (0 = n/a).
    /// Sampled in the CAN RX interrupt, so it is far more accurate than the
    /// host arrival time (USB scheduling jitter is milliseconds).
    pub ts_us: u32,
    pub data: Vec<u8>,
}

/// An asynchronous bus event (board -> PC, "can-event").
#[derive(Debug, Clone, Serialize)]
pub struct CanEvent {
    /// CAN_EVT_* type.
    pub kind: u8,
    pub code: u8,
    pub ts_us: u32,
    /// Interpretation depends on `kind`; see proto::can::CAN_EVT_*.
    pub value: u32,
}

/// CONFIG readback: mode / baudrate / CAN-FD enabled / FD data-phase baudrate.
#[derive(Debug, Clone, Serialize)]
pub struct CanConfigResp {
    pub mode: u8,
    pub baudrate: u32,
    pub canfd: bool,
    pub baudrate_fd: u32,
}

/// STATUS readback: error counters / bus activity / TX-RX statistics.
#[derive(Debug, Clone, Serialize)]
pub struct CanStatusResp {
    pub tx_err: u8,
    pub rx_err: u8,
    pub activity: u8,
    /// Frames accepted into the MCU TX FIFO.
    pub tx_cnt: u32,
    pub rx_cnt: u32,
    pub drop: u32,
    /// Frames actually transmitted on the bus (ACKed). Enables the UI to
    /// distinguish "queued" from "really sent".
    pub tx_done: u32,
    /// Frames lost to an RX FIFO overrun.
    pub rx_lost: u32,
}

/// DLC -> data length for CAN 2.0 / CAN FD (dlc 9..=15 are FD lengths).
pub fn dlc_to_len(dlc: u8) -> usize {
    match dlc {
        0..=8 => dlc as usize,
        9 => 12,
        10 => 16,
        11 => 20,
        12 => 24,
        13 => 32,
        14 => 48,
        _ => 64,
    }
}

/// Data length -> DLC, choosing the smallest FD length that fits.
fn len_to_dlc(len: usize) -> u8 {
    if len <= 8 {
        return len as u8;
    }
    for (dlc, l) in [(9, 12), (10, 16), (11, 20), (12, 24), (13, 32), (14, 48), (15, 64)] {
        if len <= l {
            return dlc;
        }
    }
    15
}

fn parse_rx_frame(payload: &[u8]) -> Option<CanRxEvent> {
    if payload.len() < CAN_RX_PAYLOAD_FIXED {
        return None;
    }
    let flags = payload[0];
    let id = u32::from_le_bytes([payload[1], payload[2], payload[3], payload[4]]);
    let dlc = payload[5];
    let ts_us = u32::from_le_bytes([payload[6], payload[7], payload[8], payload[9]]);
    let dlen = dlc_to_len(dlc);
    let data = payload[CAN_RX_PAYLOAD_FIXED..]
        .get(..dlen)
        .unwrap_or(&[])
        .to_vec();
    Some(CanRxEvent {
        ext: flags & CAN_FLAG_EXT_ID != 0,
        rtr: flags & CAN_FLAG_RTR != 0,
        canfd: flags & CAN_FLAG_CANFD != 0,
        brs: flags & CAN_FLAG_BRS != 0,
        id,
        dlc,
        ts_us,
        data,
    })
}

/// Parse a CAN_OP_EVENT payload: type(1)|code(1)|rsvd(2)|ts_us(4)|value(4).
fn parse_event(payload: &[u8]) -> Option<CanEvent> {
    if payload.len() < CAN_EVENT_PAYLOAD_LEN {
        return None;
    }
    Some(CanEvent {
        kind: payload[0],
        code: payload[1],
        ts_us: u32::from_le_bytes([payload[4], payload[5], payload[6], payload[7]]),
        value: u32::from_le_bytes([payload[8], payload[9], payload[10], payload[11]]),
    })
}

/// Start (or keep alive) the IN-endpoint reader for this session.
fn ensure_listener(app: &AppHandle, state: &AppState, can: &CanState) -> Result<(), String> {
    let alive = can
        .listener
        .lock()
        .unwrap()
        .as_ref()
        .map(|h| !h.is_finished())
        .unwrap_or(false);
    if alive {
        return Ok(());
    }

    let intf = {
        let guard = state
            .0
            .lock()
            .map_err(|_| "设备状态锁异常".to_string())?;
        let opened = guard
            .as_ref()
            .ok_or_else(|| "设备未连接，请先连接设备".to_string())?;
        opened
            .interfaces
            .get(CAN_INTF_INDEX)
            .ok_or_else(|| "CAN 接口未打开".to_string())?
            .clone()
    };

    let app = app.clone();
    let resp_queue = can.resp_queue.clone();
    let handle = tokio::spawn(async move {
        loop {
            match intf.bulk_in(CAN_EP_IN, RequestBuffer::new(1024)).await.into_result() {
                Ok(data) => {
                    if let Some(frame) = proto::parse_resp(&data) {
                        match frame.op {
                            // Bus frame: rendered as a row in the frame list.
                            CAN_OP_RX => {
                                if let Some(evt) = parse_rx_frame(&frame.payload) {
                                    let _ = app.emit("can-rx", evt);
                                }
                            }
                            // Bus state change (overflow / bus-off / error state):
                            // a distinct event so the UI can flag it instead of
                            // silently losing it.
                            CAN_OP_EVENT => {
                                if let Some(evt) = parse_event(&frame.payload) {
                                    let _ = app.emit("can-event", evt);
                                }
                            }
                            _ => resp_queue.lock().unwrap().push_back(frame),
                        }
                    }
                }
                Err(_) => break, // device unplugged / interface closed
            }
        }
    });
    *can.listener.lock().unwrap() = Some(handle);
    Ok(())
}

/// Stop the background reader and release its interface handle on disconnect.
pub fn stop_listener(can: &CanState) {
    if let Some(handle) = can.listener.lock().unwrap().take() {
        handle.abort();
    }
    can.resp_queue.lock().unwrap().clear();
}

/// Send one CAN command and wait for its response from the reader task.
async fn can_transact(
    app: &AppHandle,
    state: &AppState,
    can: &CanState,
    op: u8,
    payload: &[u8],
) -> Result<RespFrame, String> {
    // CAN commands are serialized: the response queue has one consumer.
    static CAN_LOCK: OnceLock<AsyncMutex<()>> = OnceLock::new();
    let _guard = CAN_LOCK.get_or_init(|| AsyncMutex::new(())).lock().await;

    ensure_listener(app, state, can)?;

    let intf = {
        let guard = state
            .0
            .lock()
            .map_err(|_| "设备状态锁异常".to_string())?;
        let opened = guard
            .as_ref()
            .ok_or_else(|| "设备未连接，请先连接设备".to_string())?;
        opened
            .interfaces
            .get(CAN_INTF_INDEX)
            .ok_or_else(|| "CAN 接口未打开".to_string())?
            .clone()
    };

    let frame = proto::build_cmd(TUN_ID_CAN, op, payload);
    let sent = tokio::time::timeout(TUNNEL_TIMEOUT, intf.bulk_out(CAN_EP_OUT, frame.clone()))
        .await
        .map_err(|_| format!("发送命令超时（{}ms）", TUNNEL_TIMEOUT.as_millis()))?
        .into_result()
        .map_err(|e| format!("发送命令失败: {}", e))?;
    if sent.actual_length() != frame.len() {
        return Err(format!(
            "发送不完整: {} / {} 字节",
            sent.actual_length(),
            frame.len()
        ));
    }

    // Poll the shared queue for the matching response while preserving any
    // response that belongs to a different in-flight or stale request.
    let deadline = Instant::now() + TUNNEL_TIMEOUT;
    loop {
        let matching = {
            let mut queue = can.resp_queue.lock().unwrap();
            queue
                .iter()
                .position(|f| f.tun_id == TUN_ID_CAN && f.op == op)
                .and_then(|index| queue.remove(index))
        };
        if let Some(f) = matching {
            return Ok(f);
        }
        if Instant::now() >= deadline {
            return Err(format!("CAN 响应超时（{}ms）", TUNNEL_TIMEOUT.as_millis()));
        }
        tokio::time::sleep(Duration::from_millis(2)).await;
    }
}

fn require_ok(resp: &RespFrame) -> Result<(), String> {
    if resp.is_ok() {
        Ok(())
    } else {
        Err("CAN 操作失败".to_string())
    }
}

/// Transmit one frame. `data` length selects the DLC (CAN 2.0 <= 8B, else FD).
pub async fn can_tx(
    app: &AppHandle,
    state: &AppState,
    can: &CanState,
    ext: bool,
    rtr: bool,
    canfd: bool,
    brs: bool,
    id: u32,
    data: Vec<u8>,
) -> Result<(), String> {
    if ext {
        if id > 0x1FFFFFFF {
            return Err("扩展帧 ID 超出范围（最大 0x1FFFFFFF）".to_string());
        }
    } else if id > 0x7FF {
        return Err("标准帧 ID 超出范围（最大 0x7FF）".to_string());
    }
    if rtr && canfd {
        return Err("CAN FD 不支持 RTR 帧".to_string());
    }
    if rtr && !data.is_empty() {
        return Err("RTR 帧不能携带数据".to_string());
    }
    if data.len() > CAN_FD_MAX_DATA {
        return Err(format!("数据过长: {} 字节（上限 {}）", data.len(), CAN_FD_MAX_DATA));
    }
    let mut flags = 0u8;
    if ext {
        flags |= CAN_FLAG_EXT_ID;
    }
    if rtr {
        flags |= CAN_FLAG_RTR;
    }
    if canfd {
        flags |= CAN_FLAG_CANFD;
    }
    if brs {
        flags |= CAN_FLAG_BRS;
    }
    let mut payload = Vec::with_capacity(CAN_TX_PAYLOAD_FIXED + data.len());
    payload.push(flags);
    payload.extend_from_slice(&id.to_le_bytes());
    payload.push(len_to_dlc(data.len()));
    payload.extend_from_slice(&data);

    let resp = can_transact(app, state, can, CAN_OP_TX, &payload).await?;
    require_ok(&resp)
}

/// Configure mode and/or baudrate (None keeps the current value) and read
/// back the effective config.
pub async fn can_config(
    app: &AppHandle,
    state: &AppState,
    can: &CanState,
    mode: Option<u8>,
    baudrate: Option<u32>,
    canfd: Option<bool>,
    data_baudrate: Option<u32>,
) -> Result<CanConfigResp, String> {
    let payload = if let Some(m) = mode {
        vec![CAN_SUB_MODE, m]
    } else if let Some(br) = baudrate {
        let mut p = Vec::with_capacity(5);
        p.push(CAN_SUB_BAUDRATE);
        p.extend_from_slice(&br.to_le_bytes());
        p
    } else if let Some(fd) = canfd {
        vec![CAN_SUB_CANFD, if fd { 1 } else { 0 }]
    } else if let Some(br) = data_baudrate {
        let mut p = Vec::with_capacity(5);
        p.push(CAN_SUB_DATA_BAUD);
        p.extend_from_slice(&br.to_le_bytes());
        p
    } else {
        vec![CAN_SUB_GET]
    };

    let resp = can_transact(app, state, can, CAN_OP_CONFIG, &payload).await?;
    require_ok(&resp)?;
    if resp.payload.len() < 10 {
        return Err("配置响应过短".to_string());
    }
    let p = &resp.payload;
    Ok(CanConfigResp {
        mode: p[0],
        baudrate: u32::from_le_bytes([p[1], p[2], p[3], p[4]]),
        canfd: p[5] != 0,
        baudrate_fd: u32::from_le_bytes([p[6], p[7], p[8], p[9]]),
    })
}

/// Read back error counters / bus activity / TX-RX statistics.
pub async fn can_status(
    app: &AppHandle,
    state: &AppState,
    can: &CanState,
) -> Result<CanStatusResp, String> {
    let resp = can_transact(app, state, can, CAN_OP_STATUS, &[]).await?;
    require_ok(&resp)?;
    if resp.payload.len() < CAN_STATUS_BASE_LEN {
        return Err("状态响应过短".to_string());
    }
    let p = &resp.payload;
    // tx_done / rx_lost are appended by firmware >= 2026-10-28; an older
    // firmware simply reports zero for them.
    let (tx_done, rx_lost) = if p.len() >= CAN_STATUS_FULL_LEN {
        (
            u32::from_le_bytes([p[15], p[16], p[17], p[18]]),
            u32::from_le_bytes([p[19], p[20], p[21], p[22]]),
        )
    } else {
        (0, 0)
    };
    Ok(CanStatusResp {
        tx_err: p[0],
        rx_err: p[1],
        activity: p[2],
        tx_cnt: u32::from_le_bytes([p[3], p[4], p[5], p[6]]),
        rx_cnt: u32::from_le_bytes([p[7], p[8], p[9], p[10]]),
        drop: u32::from_le_bytes([p[11], p[12], p[13], p[14]]),
        tx_done,
        rx_lost,
    })
}
