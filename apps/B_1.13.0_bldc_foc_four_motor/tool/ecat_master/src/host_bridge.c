/*
 * Copyright (c) 2026 HPMicro four-axis FOC project
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * 帧解析与命令分发。安全约定：
 *   - STOP_ALL / DISABLE / PING / GET_STATUS 在任何主站状态下都可用；
 *   - ENABLE / SET_TARGET / SET_MODE 只在 OP 状态接受；
 *   - 帧长度、CRC、payload 长度任一不对就丢弃并回 NACK，不改动任何给定。
 */
#include <string.h>
#include "host_bridge.h"
#include "cia402_four_axis.h"

#define POLL_CHUNK 128U

static host_bridge_io_t s_io;
static host_bridge_stats_t s_stats;
static uint8_t s_frame[HOST_MAX_FRAME];
static uint32_t s_pos;
static uint32_t s_expected;
static uint16_t s_seq;
static uint8_t  s_pending_cmd;

uint16_t host_crc16(const uint8_t *data, uint32_t len)
{
    uint16_t crc = 0xFFFFU;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (uint32_t b = 0; b < 8U; b++) {
            crc = ((crc & 0x8000U) != 0U)
                  ? (uint16_t)((crc << 1) ^ 0x1021U)
                  : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

void host_bridge_init(const host_bridge_io_t *io)
{
    memset(&s_io, 0, sizeof(s_io));
    if (io != NULL) {
        s_io = *io;
    }
    memset(&s_stats, 0, sizeof(s_stats));
    s_pos = 0;
    s_expected = 0;
    s_seq = 0;
    s_pending_cmd = 0;
}

const host_bridge_stats_t *host_bridge_get_stats(void)
{
    return &s_stats;
}

bool host_bridge_watchdog_active(void)
{
    return (g_four_axis.error_flags & HOST_ERR_WATCHDOG) != 0U;
}

static void send_frame(uint8_t cmd, const uint8_t *payload, uint16_t len,
                       uint16_t seq)
{
    if (s_io.write == NULL || len > HOST_MAX_PAYLOAD) {
        return;
    }
    uint8_t out[HOST_MAX_FRAME];
    uint32_t n = 0;
    out[n++] = (uint8_t)(HOST_MAGIC & 0xFFU);
    out[n++] = (uint8_t)(HOST_MAGIC >> 8);
    out[n++] = HOST_PROTO_VERSION;
    out[n++] = cmd;
    out[n++] = (uint8_t)(seq & 0xFFU);
    out[n++] = (uint8_t)(seq >> 8);
    out[n++] = (uint8_t)(len & 0xFFU);
    out[n++] = (uint8_t)(len >> 8);
    if (len > 0U && payload != NULL) {
        memcpy(&out[n], payload, len);
        n += len;
    }
    uint16_t crc = host_crc16(out, n);
    out[n++] = (uint8_t)(crc & 0xFFU);
    out[n++] = (uint8_t)(crc >> 8);
    (void)s_io.write(out, n, s_io.ctx);
}

static void send_ack(uint8_t origin_cmd, uint16_t seq,
                     const uint8_t *extra, uint16_t extra_len)
{
    uint8_t payload[HOST_MAX_PAYLOAD];
    payload[0] = origin_cmd;
    if (extra_len > 0U && extra != NULL) {
        if (extra_len > HOST_MAX_PAYLOAD - 1U) {
            extra_len = HOST_MAX_PAYLOAD - 1U;
        }
        memcpy(&payload[1], extra, extra_len);
    }
    send_frame(HOST_RSP_ACK, payload, (uint16_t)(1U + extra_len), seq);
}

static void send_nack(uint16_t code, uint8_t origin_cmd, uint16_t seq)
{
    uint8_t payload[3];
    payload[0] = (uint8_t)(code & 0xFFU);
    payload[1] = (uint8_t)(code >> 8);
    payload[2] = origin_cmd;
    send_frame(HOST_RSP_NACK, payload, 3, seq);
}

static bool motion_allowed(void)
{
    return g_four_axis.master_state == HOST_STATE_OP &&
           (g_four_axis.error_flags & (HOST_ERR_NO_SLAVE | HOST_ERR_WKC |
                                       HOST_ERR_AL_STATUS)) == 0U;
}

static void dispatch(uint8_t cmd, const uint8_t *payload, uint16_t len,
                     uint16_t seq)
{
    host_master_status_t st;
    uint8_t info[8] = { HOST_PROTO_VERSION, 'H', 'P', 'M', '4', 'A', 'X', 'S' };

    switch (cmd) {
        case HOST_CMD_PING:
            send_ack(cmd, seq, info, sizeof(info));
            break;

        case HOST_CMD_GET_STATUS:
            four_axis_fill_status(&st);
            send_ack(cmd, seq, (const uint8_t *)&st, (uint16_t)sizeof(st));
            break;

        /* 以下命令始终允许：急停优先于任何状态检查 */
        case HOST_CMD_STOP_ALL:
            four_axis_stop_all();
            send_ack(cmd, seq, NULL, 0);
            break;

        case HOST_CMD_DISABLE:
            if (len < 1U) {
                send_nack(HOST_NACK_BAD_PAYLOAD, cmd, seq);
                break;
            }
            four_axis_disable(payload[0]);
            send_ack(cmd, seq, NULL, 0);
            break;

        case HOST_CMD_ACK_ERROR:
            if (len < 1U) {
                send_nack(HOST_NACK_BAD_PAYLOAD, cmd, seq);
                break;
            }
            four_axis_ack_error(payload[0]);
            send_ack(cmd, seq, NULL, 0);
            break;

        case HOST_CMD_ENABLE:
            if (len < 1U) {
                send_nack(HOST_NACK_BAD_PAYLOAD, cmd, seq);
                break;
            }
            if (!motion_allowed()) {
                send_nack(HOST_NACK_NOT_OP, cmd, seq);
                break;
            }
            four_axis_enable(payload[0], len >= 2U ? payload[1] : MODE_CSV);
            send_ack(cmd, seq, NULL, 0);
            break;

        case HOST_CMD_SET_MODE:
            if (len < 2U) {
                send_nack(HOST_NACK_BAD_PAYLOAD, cmd, seq);
                break;
            }
            if (!motion_allowed()) {
                send_nack(HOST_NACK_NOT_OP, cmd, seq);
                break;
            }
            four_axis_set_mode(payload[0], payload[1]);
            send_ack(cmd, seq, NULL, 0);
            break;

        case HOST_CMD_SET_TARGET:
            if (len != (uint16_t)sizeof(host_set_target_t)) {
                send_nack(HOST_NACK_BAD_PAYLOAD, cmd, seq);
                break;
            }
            if (!motion_allowed()) {
                send_nack(HOST_NACK_NOT_OP, cmd, seq);
                break;
            }
            {
                /* payload 是字节流，host_set_target_t 又是 packed，
                 * 直接把 t->pos / t->vel 的地址传给函数会在 RISC-V 上
                 * 产生潜在的未对齐访问；先复制到对齐的局部数组。 */
                int32_t pos[4];
                int32_t vel[4];
                uint8_t mask = payload[0];
                uint8_t mode = payload[1];
                memcpy(pos, &payload[2], sizeof(pos));
                memcpy(vel, &payload[18], sizeof(vel));
                four_axis_set_target(mask, mode, pos, vel);
            }
            send_ack(cmd, seq, NULL, 0);
            break;

        default:
            s_stats.frames_unknown_cmd++;
            send_nack(HOST_NACK_UNKNOWN_CMD, cmd, seq);
            break;
    }
}

static void handle_frame(void)
{
    uint16_t len = (uint16_t)(s_frame[6] | ((uint16_t)s_frame[7] << 8));
    uint32_t total = HOST_HEAD_SIZE + len + HOST_CRC_SIZE;
    uint16_t got = (uint16_t)(s_frame[total - 2U] |
                              ((uint16_t)s_frame[total - 1U] << 8));
    uint16_t calc = host_crc16(s_frame, total - HOST_CRC_SIZE);
    uint8_t cmd = s_frame[3];
    uint16_t seq = (uint16_t)(s_frame[4] | ((uint16_t)s_frame[5] << 8));

    if (got != calc) {
        s_stats.frames_bad_crc++;
        send_nack(HOST_NACK_BAD_CRC, cmd, seq);
        return;
    }
    s_stats.frames_ok++;
    s_seq = seq;
    s_pending_cmd = cmd;
    if (s_io.now_ms != NULL) {
        s_stats.last_cmd_ms = s_io.now_ms(s_io.ctx);
    }
    g_four_axis.error_flags &= ~HOST_ERR_WATCHDOG;
    dispatch(cmd, &s_frame[HOST_HEAD_SIZE], len, seq);
}

static void feed(uint8_t byte)
{
    /* magic 重同步：任何时刻遇到 0x48 0x4D 都从头开始 */
    if (s_pos < 2U) {
        uint8_t want = s_pos == 0U ? (uint8_t)(HOST_MAGIC & 0xFFU)
                                   : (uint8_t)(HOST_MAGIC >> 8);
        if (byte != want) {
            s_pos = 0;
            if (byte == (uint8_t)(HOST_MAGIC & 0xFFU)) {
                s_frame[s_pos++] = byte;
            }
            return;
        }
        s_frame[s_pos++] = byte;
        return;
    }

    s_frame[s_pos++] = byte;
    if (s_pos == HOST_HEAD_SIZE) {
        uint16_t len = (uint16_t)(s_frame[6] | ((uint16_t)s_frame[7] << 8));
        if (s_frame[2] != HOST_PROTO_VERSION || len > HOST_MAX_PAYLOAD) {
            s_stats.frames_bad_format++;
            s_pos = 0;
            return;
        }
        s_expected = HOST_HEAD_SIZE + len + HOST_CRC_SIZE;
    }
    if (s_expected != 0U && s_pos >= s_expected) {
        handle_frame();
        s_pos = 0;
        s_expected = 0;
    }
}

void host_bridge_poll(void)
{
    if (s_io.read == NULL) {
        return;
    }
    uint8_t chunk[POLL_CHUNK];
    int32_t n = s_io.read(chunk, POLL_CHUNK, s_io.ctx);
    if (n <= 0) {
        return;
    }
    if ((uint32_t)n > POLL_CHUNK) {
        n = POLL_CHUNK;
    }
    for (int32_t i = 0; i < n; i++) {
        feed(chunk[i]);
    }
}

void host_bridge_push_status(void)
{
    host_master_status_t st;
    four_axis_fill_status(&st);
    send_frame(HOST_RSP_STATUS, (const uint8_t *)&st,
               (uint16_t)sizeof(st), s_seq);
}
