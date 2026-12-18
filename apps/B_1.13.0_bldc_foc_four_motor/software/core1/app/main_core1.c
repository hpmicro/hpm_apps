/*
 * Copyright (c) 2022-2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#include <stdio.h>
#include <string.h>
#include <math.h>
#include "board.h"
#include "hpm_debug_console.h"
#include "hpm_ipc_event_mgr.h"
#include "hpm_gpio_drv.h"
#include "hpm_pmp_drv.h"
#include "bldc_foc_core1.h"
#include "motor_ipc_shm.h"
#include "motor_drv_pwm.h"
#include "motor_drv_adc.h"
#include "motor_drv_sdm.h"
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
#include "motor_sei_drv.h"
#endif
#include "firmware_version.h"


static void publish_motor_config_summary(void)
{
    motor_ipc_shared_t *shm = motor_ipc_shm_get();
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    const char *model = "SH60";
#else
    const char *model = "Wildfire";
#endif
#if BLDC_FOC_ENCODER_TYPE == BLDC_FOC_ENCODER_TYPE_SEI
    const char *encoder = "RS485";
#if SEI_READ_MODE == SEI_READ_MODE_DMA_CHAIN
    const char *transport = "DMA-chain(TX/DE/RX)";
#elif SEI_READ_MODE == SEI_READ_MODE_UART_DMA
    const char *transport = "UART-DMA";
#else
    const char *transport = "blocking";
#endif
    uint32_t read_hz = motor_sei_get_read_frequency_hz();
#else
    const char *encoder = "QEI";
    const char *transport = "HW-counter";
    uint32_t read_hz = PWM_FREQUENCY;
#endif
    /* Only format memory here: Core1's console must remain disabled. */
    (void)snprintf(shm->motor_config_summary, sizeof(shm->motor_config_summary),
        "model=%s current[M0..M3]=%s/%s/%s/%s enc=%s %s read=%luHz",
        model, motor_current_uses_sdm(0U) ? "SDM" : "ADC",
        motor_current_uses_sdm(1U) ? "SDM" : "ADC",
        motor_current_uses_sdm(2U) ? "SDM" : "ADC",
        motor_current_uses_sdm(3U) ? "SDM" : "ADC",
        encoder, transport, (unsigned long)read_hz);
#if MOTOR_CURRENT_ALL_SDM
    /* Main context only, after SDM init; Core0 prints the shared summary.
     * Expose actual clock separately from the user's integer-Hz request. */
    size_t used = strlen(shm->motor_config_summary);
    (void)snprintf(shm->motor_config_summary + used,
        sizeof(shm->motor_config_summary) - used,
        " sdmHz=%lu(req=%lu) osr=%u",
        (unsigned long)g_sdm_m0_monitor.clock_hz,
        (unsigned long)SDM_CLOCK_HZ, (unsigned int)SDM_OSR);
#endif
    MOTOR_IPC_MEM_BARRIER();
}

/*******************************************************************************
 * Definitions
 ******************************************************************************/
#define APP_CORE1_READY_EVENT_DATA (1U)


/*******************************************************************************
 * Code
 ******************************************************************************/

static void SignalReady(void)
{
    /* Signal core0 that core1 is ready via the IPC event manager. */
    (void)ipc_tigger_event(ipc_remote_start_event, APP_CORE1_READY_EVENT_DATA);
}

int main(void)
{
    board_init_core1();

    /* IPC init */
    ipc_init();

    /* Initialize shared-memory IPC area before core0 starts using it. */
    motor_ipc_shm_core1_init();



    /* Publish the actual Core1 image version for Core0 diagnostics. */
    {
        motor_ipc_shared_t *shm = motor_ipc_shm_get();
        shm->core1_fw_version = CORE1_FW_VERSION;
        MOTOR_IPC_MEM_BARRIER();
    }

    /* Initialize all four FOC motors. */
    setup_all_motors();
    publish_motor_config_summary();
    board_health_adc_init();
    force_all_motor_pwm_off();
    board_delay_ms(5);
    /* Give the FOC loops a moment to settle after alignment. */
    board_delay_ms(100);

    /* Notify core0 that shared memory is ready. */
    motor_ipc_shm_signal_ready();
    SignalReady();



    while (1) {
        if (g_motor_ipc_cycle_flag != 0U) {
            g_motor_ipc_cycle_flag = 0U;
            motor_ipc_shm_poll();
        }
        __asm volatile("wfi" ::: "memory");
    }

    return 0;
}
