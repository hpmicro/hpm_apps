/*
 * Copyright (c) 2026 HPMicro four-axis FOC project
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * 四轴 CiA402 主站侧逻辑：状态机、1 ms 给定下发、反馈解析、故障联锁。
 * 本文件只依赖 <stdint.h>，不依赖 HPM SDK 或 CherryECAT，便于在上位机
 * 侧用同样的规则做离线仿真与自测。
 */
#ifndef CIA402_FOUR_AXIS_H
#define CIA402_FOUR_AXIS_H

#include <stdint.h>
#include <stdbool.h>
#include "master_config.h"
#include "host_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FOUR_AXIS_COUNT 4

/* 每轴 RxPDO 0x1600 / TxPDO 0x1A0 0 的字节布局，共 12 字节，
 * 与 software/core0/ecat/SSC/Src/cia402appl.h:544 / :513 一致。 */
typedef struct __attribute__((packed)) {
    uint16_t controlword;       /* 0x6040 */
    int32_t  target_pos;        /* 0x607A */
    int32_t  target_vel;        /* 0x60FF */
    int16_t  modes_of_operation;/* 0x6060，INT16 不是 INT8 */
} four_axis_rx_pdo_t;

typedef struct __attribute__((packed)) {
    uint16_t statusword;        /* 0x6041 */
    int32_t  actual_pos;        /* 0x6064 */
    int32_t  actual_vel;        /* 0x606C */
    int16_t  modes_display;     /* 0x6061 */
} four_axis_tx_pdo_t;

typedef enum {
    AXIS_SM_DISABLED = 0,   /* 发 0x0000，不使能 */
    AXIS_SM_SHUTDOWN,       /* 发 0x0006 */
    AXIS_SM_SWITCH_ON,      /* 发 0x0007 */
    AXIS_SM_ENABLE_OP,      /* 发 0x000F */
    AXIS_SM_FAULT_RESET,    /* 发 0x0080 */
    AXIS_SM_QUICK_STOP      /* 发 0x0002 */
} axis_sm_step_t;

typedef struct {
    /* 上位机给定（原始单位） */
    int32_t  cmd_pos;
    int32_t  cmd_vel;
    uint8_t  cmd_mode;
    bool     enable_request;
    bool     fault_reset_request;
    bool     fresh_command;     /* 收到新命令，用于 watchdog 刷新 */
    /* 反馈 */
    uint16_t statusword;
    int16_t  modes_display;
    int32_t  actual_pos;
    int32_t  actual_vel;
    /* 状态机 */
    axis_sm_step_t step;
    uint32_t step_ticks;        /* 当前步已持续的 1 ms 周期数 */
} axis_ctrl_t;

typedef struct {
    axis_ctrl_t axis[FOUR_AXIS_COUNT];
    uint32_t cycle_count;       /* 1 ms 周期计数 */
    uint32_t watchdog_ms;       /* 距上次命令的毫秒数 */
    uint32_t error_flags;
    uint8_t  master_state;
    uint8_t  slave_count;
    uint16_t wkc_expected;
    uint16_t wkc_actual;
    uint32_t al_status;
} four_axis_state_t;

extern four_axis_state_t g_four_axis;

/* 生命周期 */
void four_axis_init(void);
void four_axis_set_master_info(uint8_t state, uint8_t slave_count,
                               uint16_t wkc_exp, uint16_t wkc_act,
                               uint32_t al_status);

/* 1 ms 周期调用一次：output 指向从站 RxPDO 映像，input 指向 TxPDO 映像。
 * 返回 0 正常，非 0 表示本周期应触发安全收尾。 */
int four_axis_on_cycle(uint8_t *output, uint32_t osize,
                       const uint8_t *input, uint32_t isize);

/* 命令接口（由 host_bridge 调用，可在非周期上下文调用） */
void four_axis_set_target(uint8_t mask, uint8_t mode,
                          const int32_t pos[FOUR_AXIS_COUNT],
                          const int32_t vel[FOUR_AXIS_COUNT]);
void four_axis_enable(uint8_t mask, uint8_t mode);
void four_axis_disable(uint8_t mask);
void four_axis_ack_error(uint8_t mask);
void four_axis_stop_all(void);
void four_axis_set_mode(uint8_t mask, uint8_t mode);

/* 填充上位机状态帧 */
void four_axis_fill_status(host_master_status_t *st);

/* 供离线自测使用的纯计算函数 */
uint16_t four_axis_next_controlword(const axis_ctrl_t *ax);
int32_t  four_axis_clamp_vel(int32_t v);
int32_t  four_axis_clamp_pos(int32_t p);

#ifdef __cplusplus
}
#endif

#endif /* CIA402_FOUR_AXIS_H */
