/*
 * Copyright (c) 2026 HPMicro four-axis FOC project
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * PC 上位机 <-> MCU EtherCAT 主站 的二进制桥接协议。
 * 与 tool/host_pc/master_backend.py、protocol.md 三者必须保持一致。
 *
 * 设计目标：完全绕开 TwinCAT。上位机不再发 ADS，只发本协议的帧；
 * MCU 侧把帧翻译成 CiA402 PDO 给定，1 ms 周期由 CherryECAT 承担。
 */
#ifndef HOST_PROTOCOL_H
#define HOST_PROTOCOL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 帧：magic(2) ver(1) cmd(1) seq(2) len(2) payload(len) crc16(2)
 * 全部小端。CRC 为 CRC-16/CCITT-FALSE，初值 0xFFFF，多项式 0x1021，
 * 计算范围从 magic 到 payload 最后一个字节（不含 CRC 自身）。
 */
#define HOST_MAGIC              0x4D48U   /* 'H' 'M' */
#define HOST_PROTO_VERSION      1U
#define HOST_HEAD_SIZE          8U
#define HOST_CRC_SIZE           2U
#define HOST_MAX_PAYLOAD        256U
#define HOST_MAX_FRAME          (HOST_HEAD_SIZE + HOST_MAX_PAYLOAD + HOST_CRC_SIZE)
#define HOST_INVALID_SEQ        0U

/* PC -> MCU */
#define HOST_CMD_PING           0x01U
#define HOST_CMD_GET_STATUS     0x02U
#define HOST_CMD_ACK_ERROR      0x03U
#define HOST_CMD_ENABLE         0x04U
#define HOST_CMD_DISABLE        0x05U
#define HOST_CMD_STOP_ALL       0x06U
#define HOST_CMD_SET_TARGET     0x07U
#define HOST_CMD_SET_MODE       0x08U

/* MCU -> PC */
#define HOST_RSP_ACK            0x81U
#define HOST_RSP_STATUS         0x82U
#define HOST_RSP_NACK           0xFFU

/* 运行模式，取值与 CiA402 0x6060 一致 */
#define HOST_MODE_CSP           8U
#define HOST_MODE_CSV           9U

/* 主站状态 */
#define HOST_STATE_IDLE         0U
#define HOST_STATE_SCANNING     1U
#define HOST_STATE_PREOP        2U
#define HOST_STATE_SAFEOP       3U
#define HOST_STATE_OP           4U
#define HOST_STATE_FAULT        5U

/* 故障标志位 */
#define HOST_ERR_NO_SLAVE       0x00000001U
#define HOST_ERR_WKC            0x00000002U
#define HOST_ERR_AL_STATUS      0x00000004U
#define HOST_ERR_LINK_DOWN      0x00000008U
#define HOST_ERR_WATCHDOG       0x00000010U   /* 上位机命令超时，已自动收尾 */
#define HOST_ERR_AXIS_FAULT     0x00000020U

/* NACK 错误码 */
#define HOST_NACK_BAD_CRC       0x0001U
#define HOST_NACK_BAD_FRAME     0x0002U
#define HOST_NACK_UNKNOWN_CMD   0x0003U
#define HOST_NACK_BAD_PAYLOAD   0x0004U
#define HOST_NACK_NOT_OP        0x0005U
#define HOST_NACK_BUSY          0x0006U

/* watchdog：超过该时间没收到任何上位机命令，主站自动清速度给定并去使能 */
#define HOST_WATCHDOG_MS        500U

/* 单轴状态，24 字节，严格按此顺序小端打包 */
typedef struct __attribute__((packed)) {
    uint16_t statusword;      /* 0x6041 */
    int8_t   mode_display;    /* 0x6061 */
    uint8_t  flags;           /* bit0 enabled, bit1 fault, bit2 target_reached */
    int32_t  actual_pos;      /* 0x6064，原始单位 */
    int32_t  actual_vel;      /* 0x606C，原始单位 */
    int32_t  target_pos;      /* 0x607A，原始单位 */
    int32_t  target_vel;      /* 0x60FF，原始单位 */
    uint16_t error_code;      /* AL Status / 轴故障字 */
    uint16_t reserved;
} host_axis_status_t;

/* 主站状态，20 + 4*24 = 116 字节 */
typedef struct __attribute__((packed)) {
    uint8_t  state;
    uint8_t  slave_count;
    uint16_t wkc_expected;
    uint16_t wkc_actual;
    uint16_t reserved;
    uint32_t cycle_count;     /* 1 ms 周期计数 */
    uint32_t al_status;
    uint32_t error_flags;
    host_axis_status_t axis[4];
} host_master_status_t;

/* SET_TARGET 载荷：mask(1) mode(1) + 4*(pos i32, vel i32) = 34 字节 */
typedef struct __attribute__((packed)) {
    uint8_t mask;
    uint8_t mode;
    int32_t pos[4];
    int32_t vel[4];
} host_set_target_t;

/* ACK 载荷首字节为被确认的 cmd；GET_STATUS 的 ACK 载荷是 host_master_status_t */
typedef struct __attribute__((packed)) {
    uint8_t cmd;
    uint8_t payload[HOST_MAX_PAYLOAD - 1];
} host_ack_t;

/* CRC-16/CCITT-FALSE */
uint16_t host_crc16(const uint8_t *data, uint32_t len);

#ifdef __cplusplus
}
#endif

#endif /* HOST_PROTOCOL_H */
