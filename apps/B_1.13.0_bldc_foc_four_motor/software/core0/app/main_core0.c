/*
 * Copyright (c) 2022-2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#include <stdio.h>
#include "board.h"
#include "hpm_ipc_event_mgr.h"
#include "hpm_pmp_drv.h"
#include "multicore_common.h"
#include "motor_ipc_shm.h"
#include "board_health_monitor.h"
#include "motor_drv_protection.h"
#include "ecat_foe.h"
#include "firmware_version.h"
#include "feature_config.h"
#include "motor_current_config.h"
#include "diag_log.h"
#if FEATURE_HPM_MONITOR
#include "monitor.h"
#endif

#define APP_CORE1_READY_EVENT_DATA (1U)

static volatile uint16_t core1ReadyEventData;

static void Core1ReadyEventHandler(uint16_t eventData, void *context)
{
    (void)context;
    core1ReadyEventData = eventData;
}

static void PrintFirmwareVersion(void)
{
    motor_ipc_shared_t *shm = motor_ipc_shm_get();
    uint32_t core1_version;

    MOTOR_IPC_MEM_BARRIER();
    core1_version = shm->core1_fw_version;
    printf("FW: build=0x%08lX core0=%lX.%02lX core1=%lX.%02lX%s\r\n",
           (unsigned long)FW_BUILD_ID,
           (unsigned long)FW_VERSION_MAJOR(CORE0_FW_VERSION),
           (unsigned long)FW_VERSION_MINOR(CORE0_FW_VERSION),
           (unsigned long)FW_VERSION_MAJOR(core1_version),
           (unsigned long)FW_VERSION_MINOR(core1_version),
           (core1_version == CORE1_FW_VERSION) ? "" : " (Core1 version mismatch)");
}

int main(void)
{
    board_init();
    printf("[FW] id=%s built=%s %s\r\n", FW_RELEASE_ID, __DATE__, __TIME__);
    printf("\r\nCore0: Four-motor dual-core EtherCAT control starting...\r\n");

#if FEATURE_HPM_MONITOR
    /* Initialize USB before Core1 restores the PF19 ADC function. USB0 DP/DN
     * do not need IOC mux setup on this board. */
    (void)monitor_init();
#endif

    ipc_init();
    ipc_enable_event_interrupt(2);
    (void)ipc_register_event(ipc_remote_start_event, Core1ReadyEventHandler, NULL);

    multicore_hold_cpu(HPM_CORE1);
    motor_ipc_shm_init();
    multicore_release_cpu(HPM_CORE1, SEC_CORE_IMG_START);

#if MOTOR_PROTECTION_BEFORE_ALIGNMENT
    /* Core1 must not align before the hardware protection is configured. */
    while (motor_ipc_shm_get()->motor_peripherals_ready == 0U) {
        MOTOR_IPC_MEM_BARRIER();
        diag_log_init_failure_service();
        (void)diag_log_drain();
    }
    motor_protection_stage1_init();
    motor_protection_stage1_sample();
#endif
    while (core1ReadyEventData != APP_CORE1_READY_EVENT_DATA) {
        diag_log_init_failure_service();
        (void)diag_log_drain();
    }
    diag_log_init_failure_service();
    (void)diag_log_drain();

    motor_ipc_shm_wait_for_ready();
    PrintFirmwareVersion();
    printf("Motor: %.127s\r\n", motor_ipc_shm_get()->motor_config_summary);
#if !MOTOR_PROTECTION_BEFORE_ALIGNMENT
    motor_protection_stage1_init();
#endif
    motor_protection_stage1_sample();
    board_health_monitor_init();
    motor_protection_log_pwm_state();

    /* Match the QEI release startup order: expose ESC only once alignment
     * has completed and all bridges are forced OFF. Board pinmux preserves
     * PE02 for SDM; no multi-second EEPROM service gap remains. */
    hpm_ecat_foe_task();
    return 0;
}
