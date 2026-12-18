/*
 * Copyright (c) 2026 HPMicro four-axis FOC project
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * MCU EtherCAT 主站入口：完全替代 TwinCAT XAR / NC 轴。
 *
 *   PC 上位机 --(自定义帧)--> 本固件 --(EtherCAT 1 ms DC)--> 四轴 CiA402 从站
 *
 * 1 ms 周期 PDO 由 CherryECAT 在实时任务里驱动，pdo_callback 只做
 * 状态机与给定填充；上位机桥接跑在低优先级任务，绝不阻塞周期任务。
 */
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "ec_master.h"
#include "cia402_four_axis.h"
#include "host_bridge.h"
#include "master_config.h"
#include <FreeRTOS.h>
#include <task.h>

/* 由 bridge_io_uart.c 提供；换传输层时替换这两个函数即可 */
extern void bridge_uart_init(void);
extern host_bridge_io_t bridge_uart_io(void);
extern ec_sync_info_t *four_axis_get_syncs(uint8_t *count);

ATTR_PLACE_AT_FAST_RAM_BSS static ec_master_t g_ec_master;

/* CherryECAT 例程要求主站侧提供一个 SII 缓存区，这里沿用官方写法 */
unsigned char cherryecat_eepromdata[2048];

static ec_slave_config_t s_slave_cfg;

static void ec_pdo_callback(ec_slave_t *slave, uint8_t *output, uint8_t *input)
{
    ec_master_t *m = slave->master;
    four_axis_set_master_info(
        HOST_STATE_OP,
        (uint8_t)m->slave_count,
        (uint16_t)m->expected_working_counter,
        (uint16_t)m->actual_working_counter,
        slave->alstatus_code);

    (void)four_axis_on_cycle(output, slave->odata_size,
                             input, slave->idata_size);
}

static int configure_slaves(void)
{
    memset(&s_slave_cfg, 0, sizeof(s_slave_cfg));

    /* 与本项目 ESI 的 DC-Synchron 完全一致：AssignActivate = 0x300 */
    s_slave_cfg.dc_assign_activate = MASTER_DC_ASSIGN_ACTIVATE;
    s_slave_cfg.dc_sync[0].cycle_time = MASTER_CYCLE_TIME_US * 1000U;  /* ns */
    s_slave_cfg.dc_sync[0].shift_time = MASTER_DC_SHIFT_NS;
    s_slave_cfg.dc_sync[1].cycle_time = 0;
    s_slave_cfg.dc_sync[1].shift_time = 0;

    uint8_t sync_count = 0;
    s_slave_cfg.sync = four_axis_get_syncs(&sync_count);
    s_slave_cfg.sync_count = sync_count;
    s_slave_cfg.pdo_callback = ec_pdo_callback;

    for (uint32_t i = 0; i < g_ec_master.slave_count; i++) {
        ec_slave_t *s = &g_ec_master.slaves[i];
        if (s->sii.vendor_id != SLAVE_VENDOR_ID ||
            s->sii.product_code != SLAVE_PRODUCT_CODE) {
            printf("[MASTER] unexpected slave %lu: vendor=0x%08lX product=0x%08lX\r\n",
                   (unsigned long)i,
                   (unsigned long)s->sii.vendor_id,
                   (unsigned long)s->sii.product_code);
            return -1;
        }
        s->config = &s_slave_cfg;
    }
    return 0;
}

static void bridge_task(void *param)
{
    (void)param;
    host_bridge_io_t io = bridge_uart_io();
    host_bridge_init(&io);
    uint32_t last_push = 0;

    for (;;) {
        host_bridge_poll();
        uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
        if (now - last_push >= 50U) {
            host_bridge_push_status();
            last_push = now;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
}

static void master_task(void *param)
{
    (void)param;
    four_axis_init();

    printf("[MASTER] four-axis EtherCAT master, no TwinCAT required\r\n");
    printf("[MASTER] target: vendor=0x%08lX product=0x%08lX cycle=%lu us DC=0x%04X\r\n",
           (unsigned long)SLAVE_VENDOR_ID, (unsigned long)SLAVE_PRODUCT_CODE,
           (unsigned long)MASTER_CYCLE_TIME_US,
           (unsigned int)MASTER_DC_ASSIGN_ACTIVATE);

#ifdef CONFIG_EC_CMD_ENABLE
    ec_master_cmd_init(&g_ec_master);
#endif
    if (ec_master_init(&g_ec_master, 0) != 0) {
        printf("[MASTER] ec_master_init failed\r\n");
        g_four_axis.master_state = HOST_STATE_FAULT;
        g_four_axis.error_flags |= HOST_ERR_LINK_DOWN;
        vTaskDelete(NULL);
        return;
    }

    /* 等扫描完成；CherryECAT 内部有 scan 线程与热插拔检测 */
    g_four_axis.master_state = HOST_STATE_SCANNING;
    for (uint32_t retry = 0; retry < 500U; retry++) {
        if (g_ec_master.scan_done && g_ec_master.slave_count > 0U) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
        if (retry % 50U == 0U) {
            printf("[MASTER] waiting for slaves... count=%lu\r\n",
                   (unsigned long)g_ec_master.slave_count);
        }
    }

    if (g_ec_master.slave_count == 0U) {
        printf("[MASTER] no slave found; check EtherCAT cable and slave power\r\n");
        g_four_axis.master_state = HOST_STATE_FAULT;
        g_four_axis.error_flags |= HOST_ERR_NO_SLAVE;
        vTaskDelete(NULL);
        return;
    }

    g_four_axis.slave_count = (uint8_t)g_ec_master.slave_count;
    if (configure_slaves() != 0) {
        g_four_axis.master_state = HOST_STATE_FAULT;
        vTaskDelete(NULL);
        return;
    }

    /* 周期必须是 1 ms：从站 u32CycleTime 读 Sync0 周期自适应，
     * Core0 的 IPC 双相位与 1 ms FOC tick 硬对齐，改周期会破坏跟随误差预算。 */
    g_ec_master.cycle_time = MASTER_CYCLE_TIME_US * 1000U;  /* ns */
    g_ec_master.shift_time = (int32_t)(MASTER_CYCLE_TIME_US * 1000U *
                                       MASTER_SHIFT_RATIO);
    g_ec_master.dc_sync_with_dc_ref_enable = true;

    if (ec_master_start(&g_ec_master) != 0) {
        printf("[MASTER] ec_master_start failed\r\n");
        g_four_axis.master_state = HOST_STATE_FAULT;
        vTaskDelete(NULL);
        return;
    }

    g_four_axis.master_state = HOST_STATE_OP;
    printf("[MASTER] OP, %lu slave(s), 1 ms DC-Sync active\r\n",
           (unsigned long)g_ec_master.slave_count);

    vTaskDelete(NULL);
}

int main(void)
{
    board_init();
    bridge_uart_init();

    if (xTaskCreate(bridge_task, "host_bridge", 2048U, NULL, 3, NULL) != pdPASS ||
        xTaskCreate(master_task, "ec_master", 4096U, NULL,
                    configMAX_PRIORITIES - 2U, NULL) != pdPASS) {
        printf("[MASTER] task creation failed\r\n");
        for (;;) {
        }
    }
    vTaskStartScheduler();
    for (;;) {
    }
    return 0;
}
