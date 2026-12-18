/*
 * Copyright (c) 2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#include <stdio.h>
#include "board.h"
#include "ecat_def.h"
#include "ecatappl.h"
#include "ecatslv.h"
#include "applInterface.h"
#include "hpm_ecat_hw.h"
#include "hpm_ecat_foe.h"

#include "ecat_foe.h"
#include "cia402appl.h"
#include "board_health_monitor.h"
#include "motor_drv_protection.h"
#include "feature_config.h"
#include "core0_debug_config.h"
#include "motor_ipc_shm.h"
#include "diag_log.h"
#if FEATURE_HPM_MONITOR
#include "monitor.h"
#include "motor_monitor_proxy.h"
#endif


extern bool foe_reset_request;

/* Report the physical Core1 enable result, not just CiA402's logical state.
 * Emit only changed requests/results; never print inside the FOC ISR. */
static void MotorEnableDiagnosticService(void)
{
    motor_ipc_shared_t *s = motor_ipc_shm_get();
    static uint32_t previous[MOTOR_AXIS_CAPACITY], reported_reasons[MOTOR_AXIS_CAPACITY], last_ms;
    uint32_t now = s->adc_1ms_tick;
    if (now - last_ms < 10U) return;
    last_ms = now;
    for (uint32_t i = 0U; i < MOTOR_AXIS_COUNT; i++) {
        uint32_t req = s->motor_enable[i] != 0U;
        uint32_t enabled = s->motor_enabled_flag[i] != 0U;
        uint32_t reason = s->enable_reject_reason[i];
        /* Only an actual successful enable rearms this episode. Repeated
         * master disable/enable requests must not flood a latched failure. */
        if (req && enabled && reason == 0U) reported_reasons[i] = 0U;
        uint32_t state = req | (enabled << 1U) | (reason << 8U);
        if (state == previous[i]) continue;
        previous[i] = state;
        if (!req || !reason) continue; /* No normal enable/disable success logs. */
        uint32_t reason_bit = 1U << (reason < 31U ? reason : 31U);
        if (reported_reasons[i] & reason_bit) continue;
        reported_reasons[i] |= reason_bit;
        diag_log_printf("[FAIL] M%lu enable rejected: %s\r\n",
            (unsigned long)i, diag_log_enable_reason(reason));
        PWMV2_Type *const pwm[MOTOR_AXIS_CAPACITY] = {HPM_PWM0, HPM_PWM1, HPM_PWM2, HPM_PWM3};
        diag_log_printf("[ENABLE-STATE] axis=%lu req=%lu actual=%lu reject=%lu align=0x%lX ready=%lu stop=0x%lX sdm=0x%lX/0x%lX fault=0x%lX force=0x%lX\r\n",
            (unsigned long)i, (unsigned long)req, (unsigned long)enabled, (unsigned long)reason,
            (unsigned long)s->runtime_alignment_mask, (unsigned long)s->runtime_startup_ready,
            (unsigned long)s->runtime_shutdown, (unsigned long)s->runtime_sdm_valid_mask,
            (unsigned long)s->runtime_sdm_ready_mask,
            (unsigned long)pwm[i]->IRQ_STS_FAULT,
            (unsigned long)PWMV2_GLB_CTRL_SW_FORCE_GET(pwm[i]->GLB_CTRL));
    }
}


static bool s_ecat_services_prepared;
static bool s_ecat_application_prepared;
int hpm_ecat_foe_init(void)
{
    if (s_ecat_services_prepared) return 0;
    if (ecat_hardware_init(HPM_ESC) != status_success) return -1;
    if (foe_support_init() != status_success) return -1;
    s_ecat_services_prepared = true;
    return 0;
}
int hpm_ecat_foe_cia402_init(void)
{
    if (s_ecat_application_prepared) return 0;
    board_init_ethercat(HPM_ESC);
    printf("ECAT FOE Four-Motor Function\n");

    if (hpm_ecat_foe_init() != 0) {
        printf("Init ESC peripheral and related devices(EEPROM/PHY) failed!\n");
        return -1;
    }

    MainInit();


    pAPPL_FoeRead = foe_read;
    pAPPL_FoeReadData = foe_read_data;
    pAPPL_FoeWrite = foe_write;
    pAPPL_FoeWriteData = foe_write_data;

#if defined(ESC_EEPROM_EMULATION) && ESC_EEPROM_EMULATION
    pAPPL_EEPROM_Read  = ecat_eeprom_emulation_read;
    pAPPL_EEPROM_Write = ecat_eeprom_emulation_write;
    pAPPL_EEPROM_Reload = ecat_eeprom_emulation_reload;
    pAPPL_EEPROM_Store  = ecat_eeprom_emulation_store;
#endif
    CiA402_Init();
    APPL_GenerateMapping(&nPdInputSize, &nPdOutputSize);

    bRunApplication = TRUE;
    s_ecat_application_prepared = true;

    return 0;
}

int hpm_ecat_foe_task(void)
{
    int res;
    res = hpm_ecat_foe_cia402_init();

#if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
    if (res) {
        printf("ECAT init failed!\n");
    }
    printf("Four motors controlled via shared memory IPC.\n");
    printf("ecat cia402 with four motors!\n");
#endif



    while (bRunApplication == TRUE) {
        motor_protection_stage1_sample();
        motor_protection_ocp_fault_update();
        if (foe_reset_request) {
            printf("system reset...\n");
            foe_support_soc_reset();
        }
        MotorEnableDiagnosticService();
        diag_log_init_failure_service();
        MainLoop();

        board_health_monitor_service();
#if FEATURE_HPM_MONITOR
        monitor_handle();
        motor_monitor_proxy_service();
#endif
    }
    CiA402_DeallocateAxis();
    return res;
}
