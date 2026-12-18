/*
 * Copyright (c) 2026 HPMicro four-axis FOC project
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * 本项目四轴从站的 PDO 映射表，供 CherryECAT 的 ec_slave_config_t 使用。
 *
 * 关键适配（官方 ecat_master_motor_control 例程是单轴，不能直接套用）：
 *   1. 一个从站 = 四根轴，SM2 挂 4 个 RxPDO、SM3 挂 4 个 TxPDO，
 *      因此 CONFIG_EC_PER_SM_MAX_PDOS 必须从默认 3 提到 >= 4；
 *   2. 对象索引按 0x800/轴递增，PDO 索引按 0x10/轴递增，
 *      依据 cia402appl.c:120 / :1990 / :2619；
 *   3. 采用混合 PDO 0x1600/0x1A00（同时含位置、速度、模式字），
 *      与从站运行时自写的 0x1C12/0x1C13 默认值一致；
 *   4. 0x6060/0x6061 是 INT16，bitlen 必须是 16，不是 8。
 *
 * 若要改用纯 CSP (0x1601/0x1A01) 或纯 CSV (0x1602/0x1A02)，
 * 见 README 的「运行模式切换」一节。
 */
#include "ec_master.h"
#include "cia402_four_axis.h"

/* 每轴一组 entry 表；宏只是避免四份重复，展开后都是编译期常量 */
#define DEFINE_AXIS_ENTRIES(n)                                                    \
    static ec_pdo_entry_info_t rx_entries_##n[] = {                              \
        { CIA402_OBJ(CIA402_BASE_CTRL_WORD, n),   0x00, 0x10 },                 \
        { CIA402_OBJ(CIA402_BASE_TARGET_POS, n),  0x00, 0x20 },                 \
        { CIA402_OBJ(CIA402_BASE_TARGET_VEL, n),  0x00, 0x20 },                 \
        { CIA402_OBJ(CIA402_BASE_MODES_OF_OP, n), 0x00, 0x10 },                 \
    };                                                                            \
    static ec_pdo_entry_info_t tx_entries_##n[] = {                              \
        { CIA402_OBJ(CIA402_BASE_STATUS_WORD,   n), 0x00, 0x10 },                \
        { CIA402_OBJ(CIA402_BASE_ACTUAL_POS,    n), 0x00, 0x20 },                \
        { CIA402_OBJ(CIA402_BASE_ACTUAL_VEL,    n), 0x00, 0x20 },                \
        { CIA402_OBJ(CIA402_BASE_MODES_DISPLAY, n), 0x00, 0x10 },                \
    }

DEFINE_AXIS_ENTRIES(0);
DEFINE_AXIS_ENTRIES(1);
DEFINE_AXIS_ENTRIES(2);
DEFINE_AXIS_ENTRIES(3);

static ec_pdo_info_t s_rx_pdos[] = {
    { CIA402_RXPDO(0), 4, rx_entries_0 },
    { CIA402_RXPDO(1), 4, rx_entries_1 },
    { CIA402_RXPDO(2), 4, rx_entries_2 },
    { CIA402_RXPDO(3), 4, rx_entries_3 },
};

static ec_pdo_info_t s_tx_pdos[] = {
    { CIA402_TXPDO(0), 4, tx_entries_0 },
    { CIA402_TXPDO(1), 4, tx_entries_1 },
    { CIA402_TXPDO(2), 4, tx_entries_2 },
    { CIA402_TXPDO(3), 4, tx_entries_3 },
};

/* 显式给出 watchdog_mode：去 TwinCAT 后主站是自研的，启用 SM watchdog
 * 可以在周期帧意外中断时让从站硬件自行停机，不依赖主机软件收尾。 */
static ec_sync_info_t s_syncs[] = {
    { 2, EC_DIR_OUTPUT, 4, s_rx_pdos, EC_WD_ENABLE },
    { 3, EC_DIR_INPUT,  4, s_tx_pdos, EC_WD_ENABLE },
};

ec_sync_info_t *four_axis_get_syncs(uint8_t *count)
{
    if (count != NULL) {
        *count = (uint8_t)(sizeof(s_syncs) / sizeof(s_syncs[0]));
    }
    return s_syncs;
}

/* 四轴混合 PDO 的映像长度：4 * 12 = 48 字节（输入/输出各 48） */
uint32_t four_axis_process_image_size(void)
{
    return (uint32_t)(FOUR_AXIS_COUNT * sizeof(four_axis_rx_pdo_t));
}
