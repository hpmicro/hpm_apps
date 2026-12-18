/*
 * Copyright (c) 2026 HPMicro four-axis FOC project
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * 上位机协议桥：把串口/UDP 收到的帧解析成四轴主站命令。
 * 传输层用回调注入，便于换板、换接口或在上位机侧做离线仿真。
 */
#ifndef HOST_BRIDGE_H
#define HOST_BRIDGE_H

#include <stdint.h>
#include <stdbool.h>
#include "host_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 返回实际读到的字节数（0 表示暂无数据）；tx 返回写入的字节数 */
typedef int32_t (*host_bridge_read_fn)(uint8_t *buf, uint32_t cap, void *ctx);
typedef int32_t (*host_bridge_write_fn)(const uint8_t *buf, uint32_t len, void *ctx);
typedef uint32_t (*host_bridge_time_ms_fn)(void *ctx);

typedef struct {
    host_bridge_read_fn    read;
    host_bridge_write_fn   write;
    host_bridge_time_ms_fn now_ms;
    void                  *ctx;
} host_bridge_io_t;

typedef struct {
    uint32_t frames_ok;
    uint32_t frames_bad_crc;
    uint32_t frames_bad_format;
    uint32_t frames_unknown_cmd;
    uint32_t last_cmd_ms;
} host_bridge_stats_t;

void host_bridge_init(const host_bridge_io_t *io);
const host_bridge_stats_t *host_bridge_get_stats(void);

/* 在非实时任务里循环调用；处理一批输入并返回一帧 ACK/NACK */
void host_bridge_poll(void);

/* 可选：主动推送状态帧（上位机也可用 GET_STATUS 轮询） */
void host_bridge_push_status(void);

/* 供桥接任务查询 watchdog 是否已触发；触发后应停止下发给定 */
bool host_bridge_watchdog_active(void);

#ifdef __cplusplus
}
#endif

#endif /* HOST_BRIDGE_H */
