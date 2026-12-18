//! Tunnel transport: per-tunnel WinUSB interface pair, executed as a
//! command-frame OUT + response-frame IN transaction with a timeout.
//!
//! Transactions are serialized per WinUSB interface. The device-state lock is
//! held only briefly to clone the Arc interface.

use std::sync::OnceLock;
use std::time::Duration;

use nusb::transfer::RequestBuffer;
use tokio::sync::Mutex as AsyncMutex;

use crate::proto::{self, RespFrame};
use crate::state::AppState;

/// One transfer lock per WinUSB interface. Requests on different interfaces
/// can proceed concurrently while requests on the same endpoint pair remain
/// ordered.
static TX_LOCKS: [OnceLock<AsyncMutex<()>>; 5] = [
    OnceLock::new(),
    OnceLock::new(),
    OnceLock::new(),
    OnceLock::new(),
    OnceLock::new(),
];

/// Send `frame` on `out_ep`, receive the response on `in_ep`, parse it.
pub async fn tunnel_transact(
    state: &AppState,
    intf_idx: usize,
    out_ep: u8,
    in_ep: u8,
    frame: &[u8],
    timeout: Duration,
) -> Result<RespFrame, String> {
    let lock = TX_LOCKS
        .get(intf_idx)
        .ok_or_else(|| "接口索引无效".to_string())?;
    let _tx = lock.get_or_init(|| AsyncMutex::new(())).lock().await;

    // Clone the interface (Arc) while holding the state lock briefly.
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
            .get(intf_idx)
            .ok_or_else(|| "接口未打开".to_string())?
            .clone()
    };

    let sent = tokio::time::timeout(timeout, intf.bulk_out(out_ep, frame.to_vec()))
        .await
        .map_err(|_| format!("发送命令超时（{}ms）", timeout.as_millis()))?
        .into_result()
        .map_err(|e| format!("发送命令失败: {}", e))?;
    if sent.actual_length() != frame.len() {
        return Err(format!(
            "发送不完整: {} / {} 字节",
            sent.actual_length(),
            frame.len()
        ));
    }

    let data = tokio::time::timeout(timeout, intf.bulk_in(in_ep, RequestBuffer::new(1024)))
        .await
        .map_err(|_| format!("接收响应超时（{}ms）", timeout.as_millis()))?
        .into_result()
        .map_err(|e| format!("接收响应失败: {}", e))?;
    if data.is_empty() {
        return Err("收到空响应".to_string());
    }

    let resp = proto::parse_resp(&data).ok_or_else(|| "响应帧解析失败".to_string())?;
    if data.len() != proto::TUN_RESP_HEADER_LEN + resp.payload.len() {
        return Err("响应帧长度不一致".to_string());
    }
    if frame.len() < proto::TUN_HEADER_LEN || resp.tun_id != frame[0] || resp.op != frame[1] {
        return Err("响应帧隧道或操作码不匹配".to_string());
    }
    Ok(resp)
}
