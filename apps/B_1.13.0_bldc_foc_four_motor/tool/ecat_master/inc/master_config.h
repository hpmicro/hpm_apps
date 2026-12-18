/*
 * Copyright (c) 2026 HPMicro four-axis FOC project
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * MCU EtherCAT 主站的可核验常量。
 * 数据来源：
 *   - tool/templates/TwinCAT/ESI/ECAT_FOE_CIA402_MOTOR_FOUR.xml
 *   - software/core0/ecat/SSC/Src/cia402appl.c
 *   - software/common/config/motor_ipc_shm.h
 * 改动任何一项前，请先核对上述文件，勿凭印象修改。
 */
#ifndef MASTER_CONFIG_H
#define MASTER_CONFIG_H

#include <stdint.h>

/* ---------- 本项目从站身份（ESI: Vendor / Type / Device） ---------- */
#define SLAVE_VENDOR_ID             0x0048504DU   /* HPMicro */
#define SLAVE_PRODUCT_CODE          0x00000009U   /* ECAT_FOE_CIA402_MOTOR_FOUR */
#define SLAVE_REVISION_NO           0x00000001U
#define SLAVE_AXIS_COUNT            4U

/* ---------- 四轴对象字典偏移（cia402appl.c:120 / :2619） ---------- */
#define CIA402_INDEX_STEP           0x0800U   /* 每轴对象索引步进 */
#define CIA402_PDO_STEP             0x0010U   /* 每轴 PDO 索引步进（:1990） */
#define CIA402_BASE_CTRL_WORD       0x6040U
#define CIA402_BASE_STATUS_WORD     0x6041U
#define CIA402_BASE_TARGET_POS      0x607AU
#define CIA402_BASE_TARGET_VEL      0x60FFU
#define CIA402_BASE_MODES_OF_OP     0x6060U
#define CIA402_BASE_MODES_DISPLAY   0x6061U
#define CIA402_BASE_ACTUAL_POS      0x6064U
#define CIA402_BASE_ACTUAL_VEL      0x606CU

#define CIA402_RXPDO_BASE           0x1600U
#define CIA402_TXPDO_BASE           0x1A00U

/* 按轴号推导对象索引 */
#define CIA402_OBJ(base, axis)      ((uint16_t)((base) + (CIA402_INDEX_STEP * (axis))))
#define CIA402_RXPDO(axis)          ((uint16_t)(CIA402_RXPDO_BASE + (CIA402_PDO_STEP * (axis))))
#define CIA402_TXPDO(axis)          ((uint16_t)(CIA402_TXPDO_BASE + (CIA402_PDO_STEP * (axis))))

/* ---------- 单位（tool/templates/TwinCAT/CSV速度单位与TwinCAT参数说明.md） ---------- */
#define UNITS_POS_PER_REV           10000
#define UNITS_VEL_PER_RPS           80
#define UNITS_MM_PER_REV            1.0f

/* ---------- 周期与 DC（ESI: Dc / OpMode） ---------- */
#define MASTER_CYCLE_TIME_US        1000U     /* 必须 1 ms：从站 IPC 与 FOC tick 硬对齐 */
#define MASTER_DC_ASSIGN_ACTIVATE   0x0300U   /* ESI: <OpMode><Name>DC</Name> #x300 */
#define MASTER_DC_SHIFT_NS          1000000U  /* Sync0 相移 1 ms，与官方例程一致 */
#define MASTER_SHIFT_RATIO          0.2f

/* ---------- 状态机与 CiA402 控制字 ---------- */
#define CW_SHUTDOWN                 0x0006U
#define CW_SWITCH_ON                0x0007U
#define CW_ENABLE_OPERATION         0x000FU
#define CW_DISABLE_VOLTAGE          0x0000U
#define CW_QUICK_STOP               0x0002U
#define CW_FAULT_RESET              0x0080U

#define SW_READY_TO_SWITCH_ON       0x0001U
#define SW_SWITCHED_ON              0x0002U
#define SW_OPERATION_ENABLED        0x0004U
#define SW_FAULT                    0x0008U
#define SW_VOLTAGE_ENABLED          0x0010U
#define SW_QUICK_STOP               0x0020U
#define SW_SWITCH_ON_DISABLED       0x0040U
#define SW_TARGET_REACHED           0x0400U

#define MODE_CSP                    8U
#define MODE_CSV                    9U

/* 单轴最大速度给定（原始单位），主站侧硬限幅；上位机另有自己的限幅 */
#define MASTER_VEL_RAW_LIMIT        8000      /* = 100 r/s @ 80/(r/s) */
#define MASTER_POS_RAW_LIMIT        200000000 /* 防止 int32 溢出 */

#endif /* MASTER_CONFIG_H */
