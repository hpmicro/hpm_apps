#include "motor_hardware_config.h"
/*
 * Copyright (c) 2023-2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#include "motor_profile_config.h"
#if defined(__GNUC__) && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
#pragma GCC optimize ("O3")
#endif
#include "motor_drv_pwm.h"
#include "feature_config.h"
#include "bldc_foc.h"
#include "motor_drv_sdm.h"
#include "motor_ipc_shm.h"

int32_t motor_clock_hz;

/* Prepared only while bridges are off. The sole four-axis ISR visits the
 * earliest local reload first; equal phases retain axis order. */
static uint8_t s_pwm_control_order[MOTOR_AXIS_CAPACITY] = {0U, 1U, 2U, 3U};
const uint8_t *motor_pwm_control_order(void)
{
    return s_pwm_control_order;
}


/* CMP21/shadow25 is reserved for the all-SDM control tick. CMP22/shadow26
 * starts SDM acquisition; CMP23/shadow27 synchronizes slave PWMs. */
SDK_DECLARE_EXT_ISR_M(MOTOR_CONTROL_PWM_IRQ, isr_pwm_motor_control)
void isr_pwm_motor_control(void)
{
#if MOTOR_CONTROL_TICK_USES_PWM
    const uint32_t mask = 1UL << MOTOR_CONTROL_PWM_CMP;
    if (pwmv2_get_cmp_irq_status(MOTOR0_BLDC_PWM) & mask) {
        /* Acknowledge only our compare: do not erase hardware FAULT evidence. */
        pwmv2_clear_cmp_irq_status(MOTOR0_BLDC_PWM, mask);
#if MOTOR_CONTROL_TICK_USES_SDM
        motor_sdm_control_deadline();
#else
        motor_control_tick();
#endif
    }
#endif
}

void motor_pwm_control_tick_enable(void)
{
#if MOTOR_CONTROL_TICK_USES_PWM
    pwmv2_cmp_config_t cmp = {0};
    cmp.cmp = 1U;
    cmp.cmp_source = cmp_value_from_shadow_val;
    cmp.cmp_source_index = MOTOR_CONTROL_PWM_SHADOW;
    cmp.update_trigger = pwm_shadow_register_update_on_reload;
    pwmv2_config_cmp(MOTOR0_BLDC_PWM, MOTOR_CONTROL_PWM_CMP, &cmp);
    pwmv2_cmp_select_counter(MOTOR0_BLDC_PWM, MOTOR_CONTROL_PWM_CMP, pwm_counter_0);
    pwmv2_issue_shadow_register_lock_event(MOTOR0_BLDC_PWM);
    pwmv2_clear_cmp_irq_status(MOTOR0_BLDC_PWM, 1UL << MOTOR_CONTROL_PWM_CMP);
    (void)pwmv2_enable_cmp_irq(MOTOR0_BLDC_PWM, MOTOR_CONTROL_PWM_CMP);
    intc_m_enable_irq_with_priority(MOTOR_CONTROL_PWM_IRQ, 3);
#endif
}

void motor_pwm_sdm_trigger_route(bool enable)
{
    trgm_output_t route = {0};
    route.input = enable ? MOTOR_SDM_TRIGGER_TRGM_INPUT : HPM_TRGM0_INPUT_SRC_VSS;
    route.type = trgm_output_same_as_input;
    if (enable) {
        pwmv2_cmp_config_t cmp = {0};
        /* The control reference (ADC TRGO0 or SDM control CMP21) is count 1.
         * Do NOT reopen SDM wait-sync at that same
         * edge while the previous FIFO_DR is still pending. Split the slack
         * around this project's conservative 3-output acquisition budget:
         * old FIFO read/ack -> SYNC -> acquisition -> next control ISR.
         * Use actual modulator clock (integer GPTMR division), not requested
         * Hz. Default 10MHz/OSR128: phase~12.05us, budget38.4us, tail~12.05us.
         * Slower valid clocks leave less ISR-jitter margin; stress-test them.
         * No change to PWM/FOC frequency or the SDM gain/OSR. */
        uint32_t hz = g_sdm_m0_monitor.clock_hz;
        uint32_t period = PWM_RELOAD + 1U;
        uint32_t budget = hz ? (uint32_t)(((uint64_t)SDM_OUTPUTS_PER_ACQUISITION * SDM_OSR * motor_clock_hz + hz - 1U) / hz) : period;
        if (budget >= period) return; /* No legal acquisition window. */
        cmp.cmp = (period - budget) / 2U;
        cmp.cmp_source = cmp_value_from_shadow_val;
        cmp.cmp_source_index = MOTOR_SDM_TRIGGER_PWM_SHADOW;
        cmp.update_trigger = pwm_shadow_register_update_on_reload;
        pwmv2_config_cmp(MOTOR0_BLDC_PWM, MOTOR_SDM_TRIGGER_PWM_CMP, &cmp);
        pwmv2_cmp_select_counter(MOTOR0_BLDC_PWM, MOTOR_SDM_TRIGGER_PWM_CMP, pwm_counter_0);
        pwmv2_set_trigout_cmp_index(MOTOR0_BLDC_PWM, MOTOR_SDM_TRIGGER_PWM_TRGO, MOTOR_SDM_TRIGGER_PWM_CMP);
        pwmv2_issue_shadow_register_lock_event(MOTOR0_BLDC_PWM);
    }
    trgm_output_config(HPM_TRGM0,
        HPM_TRGM0_OUTPUT_SRC_SDM_PWM_SOC0 + SDM_PWM_SYNC_SOURCE, &route);
}
void motor_pwm_sync_all(void)
{
#if MOTOR_PWM_SYNC_ENABLE
    PWMV2_Type *const slaves[MOTOR_AXIS_CAPACITY - 1U] = {MOTOR1_BLDC_PWM, MOTOR2_BLDC_PWM, MOTOR3_BLDC_PWM};
    const uint32_t outputs[MOTOR_AXIS_CAPACITY - 1U] = {HPM_TRGM0_OUTPUT_SRC_PWM1_TRIG_IN7,
        HPM_TRGM0_OUTPUT_SRC_PWM2_TRIG_IN7, HPM_TRGM0_OUTPUT_SRC_PWM3_TRIG_IN7};
    /* Reserve CMP23/shadow27/TRGO7, separate from ADC CMP16/TRGO0.
     * Route one master-cycle pulse to every slave's hardware reload input. */
    pwmv2_cmp_config_t cmp = {0};
    cmp.cmp = 1U; /* A compare inside the period, not at its reload boundary. */
    cmp.cmp_source = cmp_value_from_shadow_val;
    cmp.cmp_source_index = MOTOR_SYNC_PWM_SHADOW;
    cmp.update_trigger = pwm_shadow_register_update_on_reload;
    pwmv2_config_cmp(MOTOR0_BLDC_PWM, MOTOR_SYNC_PWM_CMP, &cmp);
    pwmv2_cmp_select_counter(MOTOR0_BLDC_PWM, MOTOR_SYNC_PWM_CMP, pwm_counter_0);
    pwmv2_set_trigout_cmp_index(MOTOR0_BLDC_PWM, MOTOR_SYNC_PWM_TRGO, MOTOR_SYNC_PWM_CMP);
    pwmv2_issue_shadow_register_lock_event(MOTOR0_BLDC_PWM);
    trgm_output_t cfg = {0};
    cfg.input = MOTOR_SYNC_PWM_TRGM_INPUT;
    cfg.type = trgm_output_pulse_at_input_rising_edge;
    for (uint32_t axis = 0U; axis + 1U < MOTOR_AXIS_COUNT; axis++) {
        trgm_output_config(HPM_TRGM0, outputs[axis], &cfg);
        for (uint32_t c = 0U; c < MOTOR_PWM_PHASE_COUNT; c++) {
            pwmv2_set_counter_reload_trigmux_index(slaves[axis], (pwm_counter_t)c, MOTOR_SYNC_PWM_TRIGGER_INPUT);
            pwmv2_counter_enable_reload_by_trig(slaves[axis], (pwm_counter_t)c);
        }
    }
    board_delay_us(MOTOR_PWM_SYNC_SETTLE_US);
#endif
}


/* The released QEI machine uses phase-shifted PWM synchronisation.  The
 * validated SH60/RS485 machine uses the unmodified PWM counter/ADC timing. */
#if FEATURE_PWM_SYNC && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE) && !MOTOR_CURRENT_ALL_SDM
static uint32_t pwm_phase_tick(float d)
{
    while (d < 0.0f) d += MOTOR_DEGREES_PER_TURN;
    while (d >= MOTOR_DEGREES_PER_TURN) d -= MOTOR_DEGREES_PER_TURN;
    return (uint32_t)(((float)(PWM_RELOAD + 1U) * d / MOTOR_DEGREES_PER_TURN) + 0.5f);
}

static void pwm_sync_apply(PWMV2_Type *pwm, float d)
{
    static const uint32_t sh[MOTOR_PWM_PHASE_COUNT] = { PWMV2_SHADOW_INDEX(20), PWMV2_SHADOW_INDEX(21), PWMV2_SHADOW_INDEX(22) };
    static const uint32_t cal[MOTOR_PWM_PHASE_COUNT] = { PWMV2_CALCULATE_INDEX(0), PWMV2_CALCULATE_INDEX(1), PWMV2_CALCULATE_INDEX(2) };
    uint32_t off = pwm_phase_tick(d);
    static uint32_t phase_ticks[MOTOR_AXIS_CAPACITY];
    PWMV2_Type *const axis_pwm[MOTOR_AXIS_CAPACITY] = {MOTOR0_BLDC_PWM, MOTOR1_BLDC_PWM, MOTOR2_BLDC_PWM, MOTOR3_BLDC_PWM};
    uint8_t order[MOTOR_AXIS_CAPACITY] = {0U, 1U, 2U, 3U};
    for (uint32_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++) {
        if (pwm == axis_pwm[axis]) phase_ticks[axis] = off;
    }
    /* A positive offset advances the carrier: larger phase => less time to
     * its next reload. Never defer that axis behind a later deadline. */
    for (uint32_t i = 1U; i < MOTOR_AXIS_COUNT; i++) {
        uint8_t axis = order[i];
        uint32_t j = i;
        while (j > 0U && phase_ticks[order[j - 1U]] < phase_ticks[axis]) {
            order[j] = order[j - 1U];
            j--;
        }
        order[j] = axis;
    }
    uint32_t irq_state = disable_global_irq(CSR_MSTATUS_MIE_MASK);
    for (uint32_t i = 0U; i < MOTOR_AXIS_COUNT; i++) s_pwm_control_order[i] = order[i];
    enable_global_irq(irq_state);

    for (uint32_t c = 0; c < MOTOR_PWM_PHASE_COUNT; c++) {
        pwmv2_shadow_register_unlock(pwm);
        pwmv2_set_shadow_val(pwm, sh[c], off, 0, false);
        pwmv2_calculate_set_period_parameter(pwm, cal[c], 0);
        pwmv2_calculate_set_dac_value_parameter(pwm, cal[c], 0);
        pwmv2_calculate_select_counter_calculate_index(pwm, cal[c], c);
        pwmv2_calculate_select_in_offset(pwm, cal[c], sh[c]);
        pwmv2_counter_update_trig0(pwm, (pwm_counter_t)c, PWM_SYNC_TRIG_INDEX);
        pwmv2_counter_enable_update_trig0(pwm, (pwm_counter_t)c);
        pwmv2_counter_set_trig0_calculate_cell_index(pwm, (pwm_counter_t)c, cal[c]);
        pwmv2_shadow_register_lock(pwm);
    }
}

void pwm_sync_all_init(void)
{
    trgm_output_t route = {0};
    gptmr_channel_config_t timer_cfg = {0};
    uint32_t timer_clk_hz;

    /* FOC already initialized all PWM/ADC paths. Add only the free TRIG_IN3. */
    route.invert = false;
    route.type = trgm_output_pulse_at_input_rising_edge;
    route.input = PWM_SYNC_TRGM_INPUT;
    trgm_output_config(HPM_TRGM0, HPM_TRGM0_OUTPUT_SRC_PWM0_TRIG_IN3, &route);
    trgm_output_config(HPM_TRGM0, HPM_TRGM0_OUTPUT_SRC_PWM1_TRIG_IN3, &route);
    trgm_output_config(HPM_TRGM0, HPM_TRGM0_OUTPUT_SRC_PWM2_TRIG_IN3, &route);
    trgm_output_config(HPM_TRGM0, HPM_TRGM0_OUTPUT_SRC_PWM3_TRIG_IN3, &route);

    clock_add_to_group(PWM_SYNC_GPTMR_CLOCK, 0);
    timer_clk_hz = clock_get_frequency(PWM_SYNC_GPTMR_CLOCK);
    gptmr_channel_get_default_config(PWM_SYNC_GPTMR, &timer_cfg);
    timer_cfg.debug_mode = 0;
    timer_cfg.enable_opmode = true; /* One synchronization pulse after init. */
    timer_cfg.enable_cmp_output = true;
    timer_cfg.cmp_initial_polarity_high = false;
    timer_cfg.reload = (uint32_t)((uint64_t)timer_clk_hz *
        PWM_SYNC_PULSE_RELOAD_US / PWM_SYNC_TIMER_TIMEBASE_HZ);
    timer_cfg.cmp[0] = (uint32_t)((uint64_t)timer_clk_hz *
        PWM_SYNC_PULSE_CLEAR_US / PWM_SYNC_TIMER_TIMEBASE_HZ);
    timer_cfg.cmp[1] = (uint32_t)((uint64_t)timer_clk_hz *
        PWM_SYNC_PULSE_RISE_US / PWM_SYNC_TIMER_TIMEBASE_HZ);
    gptmr_channel_config(PWM_SYNC_GPTMR, PWM_SYNC_GPTMR_CH, &timer_cfg, false);
}

void pwm_sync_all_start(void)
{
    /* One-shot completion leaves CNT at reload. Re-arm from zero so a second
     * synchronization request also crosses CMP1 and emits a fresh edge. */
    gptmr_stop_counter(PWM_SYNC_GPTMR, PWM_SYNC_GPTMR_CH);
    gptmr_channel_reset_count(PWM_SYNC_GPTMR, PWM_SYNC_GPTMR_CH);
    gptmr_start_counter(PWM_SYNC_GPTMR, PWM_SYNC_GPTMR_CH);
}

#else
void pwm_sync_all_init(void) {
#if (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485) || MOTOR_CURRENT_ALL_SDM
    motor_pwm_sync_all();
#endif
}
void pwm_sync_all_start(void) {}
#endif
void init_pmsm_pwm_pins(motor_id_t motor_id)
{
    if (motor_id == MOTOR_ID_0)
    {
        HPM_IOC->PAD[MOTOR0_PWM_UH_PAD].FUNC_CTL = MOTOR0_PWM_UH_MUX;
        HPM_IOC->PAD[MOTOR0_PWM_UL_PAD].FUNC_CTL = MOTOR0_PWM_UL_MUX;
        HPM_IOC->PAD[MOTOR0_PWM_VH_PAD].FUNC_CTL = MOTOR0_PWM_VH_MUX;
        HPM_IOC->PAD[MOTOR0_PWM_VL_PAD].FUNC_CTL = MOTOR0_PWM_VL_MUX;
        HPM_IOC->PAD[MOTOR0_PWM_WH_PAD].FUNC_CTL = MOTOR0_PWM_WH_MUX;
        HPM_IOC->PAD[MOTOR0_PWM_WL_PAD].FUNC_CTL = MOTOR0_PWM_WL_MUX;
    }else if(motor_id == MOTOR_ID_1){
        HPM_IOC->PAD[MOTOR1_PWM_UH_PAD].FUNC_CTL = MOTOR1_PWM_UH_MUX;
        HPM_IOC->PAD[MOTOR1_PWM_UL_PAD].FUNC_CTL = MOTOR1_PWM_UL_MUX;
        HPM_IOC->PAD[MOTOR1_PWM_VH_PAD].FUNC_CTL = MOTOR1_PWM_VH_MUX;
        HPM_IOC->PAD[MOTOR1_PWM_VL_PAD].FUNC_CTL = MOTOR1_PWM_VL_MUX;
        HPM_IOC->PAD[MOTOR1_PWM_WH_PAD].FUNC_CTL = MOTOR1_PWM_WH_MUX;
        HPM_IOC->PAD[MOTOR1_PWM_WL_PAD].FUNC_CTL = MOTOR1_PWM_WL_MUX;
    }else if(motor_id == MOTOR_ID_2){
        /* Motor2: PWM2 PC16~PC21 (PWM2_P_0~5) */
        HPM_IOC->PAD[MOTOR2_PWM_UH_PAD].FUNC_CTL = MOTOR2_PWM_UH_MUX;
        HPM_IOC->PAD[MOTOR2_PWM_UL_PAD].FUNC_CTL = MOTOR2_PWM_UL_MUX;
        HPM_IOC->PAD[MOTOR2_PWM_VH_PAD].FUNC_CTL = MOTOR2_PWM_VH_MUX;
        HPM_IOC->PAD[MOTOR2_PWM_VL_PAD].FUNC_CTL = MOTOR2_PWM_VL_MUX;
        HPM_IOC->PAD[MOTOR2_PWM_WH_PAD].FUNC_CTL = MOTOR2_PWM_WH_MUX;
        HPM_IOC->PAD[MOTOR2_PWM_WL_PAD].FUNC_CTL = MOTOR2_PWM_WL_MUX;
    }else if(motor_id == MOTOR_ID_3){
        /* Motor3: PWM3 PC24~PC29 (PWM3_P_0~5 = UH/UL/VH/VL/WH/WL) */
        HPM_IOC->PAD[MOTOR3_PWM_UH_PAD].FUNC_CTL = MOTOR3_PWM_UH_MUX;
        HPM_IOC->PAD[MOTOR3_PWM_UL_PAD].FUNC_CTL = MOTOR3_PWM_UL_MUX;
        HPM_IOC->PAD[MOTOR3_PWM_VH_PAD].FUNC_CTL = MOTOR3_PWM_VH_MUX;
        HPM_IOC->PAD[MOTOR3_PWM_VL_PAD].FUNC_CTL = MOTOR3_PWM_VL_MUX;
        HPM_IOC->PAD[MOTOR3_PWM_WH_PAD].FUNC_CTL = MOTOR3_PWM_WH_MUX;
        HPM_IOC->PAD[MOTOR3_PWM_WL_PAD].FUNC_CTL = MOTOR3_PWM_WL_MUX;
    }
}

hpm_mcl_stat_t enable_all_pwm_output_motor0(void)
{
    if (0U >= MOTOR_AXIS_COUNT) return mcl_fail;
    uint32_t irq_state = disable_global_irq(CSR_MSTATUS_MIE_MASK);
    if (motor_ipc_shm_get()->axis_fault[0].reason) {
        (void)disable_all_pwm_output_motor0();
        enable_global_irq(irq_state);
        return mcl_fail;
    }
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    if (g_rs485_shutdown_reason) {
        (void)disable_all_pwm_output_motor0();
        enable_global_irq(irq_state);
        return mcl_fail;
    }
#endif
#if MOTOR_PROTECTION_BEFORE_ALIGNMENT
    /* Hardware FAULT must be armed before releasing software force. */
    motor_ipc_shared_t *shm = motor_ipc_shm_get();
    MOTOR_IPC_MEM_BARRIER();
    if ((shm->ocp_fault_latched_mask & (1U << 0U)) ||
        pwmv2_get_fault_irq_status(MOTOR0_BLDC_PWM) ||
        motor_foc_get_fault_triggered(MOTOR_ID_0) || !shm->ocp_stage1_ready || !(shm->ocp_fault_armed_mask & (1U << 0U)) ||
        (motor_current_uses_sdm(0U) && !motor_sdm_feedback_start(0U))) {
        (void)disable_all_pwm_output_motor0();
        enable_global_irq(irq_state);
        return mcl_fail;
    }
#endif
#if defined(HPMSOC_HAS_HPMSDK_PWM)
    pwm_disable_sw_force(MOTOR0_BLDC_PWM);
#endif
#if defined(HPMSOC_HAS_HPMSDK_PWMV2)
    pwmv2_disable_software_force(MOTOR0_BLDC_PWM, PMSM_MOTOR0_UH_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR0_BLDC_PWM, PMSM_MOTOR0_UL_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR0_BLDC_PWM, PMSM_MOTOR0_VH_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR0_BLDC_PWM, PMSM_MOTOR0_VL_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR0_BLDC_PWM, PMSM_MOTOR0_WH_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR0_BLDC_PWM, PMSM_MOTOR0_WL_PWM_OUTPIN);
#endif
    enable_global_irq(irq_state);
    return mcl_success;
}

hpm_mcl_stat_t disable_all_pwm_output_motor0(void)
{
    motor_sdm_feedback_stop(0U);
#if defined(HPMSOC_HAS_HPMSDK_PWM)
    pwm_config_force_cmd_timing(MOTOR0_BLDC_PWM, pwm_force_immediately);
    pwm_enable_pwm_sw_force_output(MOTOR0_BLDC_PWM, PMSM_MOTOR0_UH_PWM_OUTPIN);
    pwm_enable_pwm_sw_force_output(MOTOR0_BLDC_PWM, PMSM_MOTOR0_UL_PWM_OUTPIN);
    pwm_enable_pwm_sw_force_output(MOTOR0_BLDC_PWM, PMSM_MOTOR0_VH_PWM_OUTPIN);
    pwm_enable_pwm_sw_force_output(MOTOR0_BLDC_PWM, PMSM_MOTOR0_VL_PWM_OUTPIN);
    pwm_enable_pwm_sw_force_output(MOTOR0_BLDC_PWM, PMSM_MOTOR0_WH_PWM_OUTPIN);
    pwm_enable_pwm_sw_force_output(MOTOR0_BLDC_PWM, PMSM_MOTOR0_WL_PWM_OUTPIN);
    pwm_set_force_output(MOTOR0_BLDC_PWM,
                        PWM_FORCE_OUTPUT(PMSM_MOTOR0_UH_PWM_OUTPIN, pwm_output_0)
                        | PWM_FORCE_OUTPUT(PMSM_MOTOR0_UL_PWM_OUTPIN, pwm_output_0)
                        | PWM_FORCE_OUTPUT(PMSM_MOTOR0_VH_PWM_OUTPIN, pwm_output_0)
                        | PWM_FORCE_OUTPUT(PMSM_MOTOR0_VL_PWM_OUTPIN, pwm_output_0)
                        | PWM_FORCE_OUTPUT(PMSM_MOTOR0_WH_PWM_OUTPIN, pwm_output_0)
                        | PWM_FORCE_OUTPUT(PMSM_MOTOR0_WL_PWM_OUTPIN, pwm_output_0));
    pwm_enable_sw_force(MOTOR0_BLDC_PWM);
#endif
#if defined(HPMSOC_HAS_HPMSDK_PWMV2)
    pwmv2_set_force_update_time(MOTOR0_BLDC_PWM, PMSM_MOTOR0_UH_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR0_BLDC_PWM, PMSM_MOTOR0_UL_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR0_BLDC_PWM, PMSM_MOTOR0_VH_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR0_BLDC_PWM, PMSM_MOTOR0_VL_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR0_BLDC_PWM, PMSM_MOTOR0_WH_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR0_BLDC_PWM, PMSM_MOTOR0_WL_PWM_OUTPIN, pwm_force_immediately);

    pwmv2_force_update_time_by_shadow(MOTOR0_BLDC_PWM, PMSM_MOTOR0_UH_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR0_BLDC_PWM, PMSM_MOTOR0_UL_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR0_BLDC_PWM, PMSM_MOTOR0_VH_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR0_BLDC_PWM, PMSM_MOTOR0_VL_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR0_BLDC_PWM, PMSM_MOTOR0_WH_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR0_BLDC_PWM, PMSM_MOTOR0_WL_PWM_OUTPIN, pwm_force_update_shadow_immediately);

    pwmv2_enable_force_by_software(MOTOR0_BLDC_PWM, PMSM_MOTOR0_UH_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR0_BLDC_PWM, PMSM_MOTOR0_UL_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR0_BLDC_PWM, PMSM_MOTOR0_VH_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR0_BLDC_PWM, PMSM_MOTOR0_VL_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR0_BLDC_PWM, PMSM_MOTOR0_WH_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR0_BLDC_PWM, PMSM_MOTOR0_WL_PWM_OUTPIN);

    pwmv2_enable_software_force(MOTOR0_BLDC_PWM, PMSM_MOTOR0_UH_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR0_BLDC_PWM, PMSM_MOTOR0_UL_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR0_BLDC_PWM, PMSM_MOTOR0_VH_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR0_BLDC_PWM, PMSM_MOTOR0_VL_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR0_BLDC_PWM, PMSM_MOTOR0_WH_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR0_BLDC_PWM, PMSM_MOTOR0_WL_PWM_OUTPIN);

    pwmv2_shadow_register_unlock(MOTOR0_BLDC_PWM);
    pwmv2_force_output(MOTOR0_BLDC_PWM, PMSM_MOTOR0_UH_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR0_BLDC_PWM, PMSM_MOTOR0_UL_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR0_BLDC_PWM, PMSM_MOTOR0_VH_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR0_BLDC_PWM, PMSM_MOTOR0_VL_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR0_BLDC_PWM, PMSM_MOTOR0_WH_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR0_BLDC_PWM, PMSM_MOTOR0_WL_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_shadow_register_lock(MOTOR0_BLDC_PWM);
#endif
    return mcl_success;
}

#if defined(HPMSOC_HAS_HPMSDK_PWMV2)

#if !defined(HW_CURRENT_FOC_ENABLE)

void pwm_init_motor0(void)
{
    pwmv2_cmp_config_t cmp_cfg[2] = {0};
    pwmv2_pair_config_t pwm_cfg = {0};

    cmp_cfg[0].cmp = PWM_RELOAD;
    cmp_cfg[0].enable_half_cmp = false;
    cmp_cfg[0].enable_hrcmp = false;
    cmp_cfg[0].cmp_source = cmp_value_from_shadow_val;
    cmp_cfg[0].cmp_source_index = PWMV2_SHADOW_INDEX(1);
    cmp_cfg[0].update_trigger = pwm_shadow_register_update_on_reload;
    cmp_cfg[1].cmp = PWM_RELOAD;
    cmp_cfg[1].enable_half_cmp = false;
    cmp_cfg[1].enable_hrcmp = false;
    cmp_cfg[1].cmp_source = cmp_value_from_shadow_val;
    cmp_cfg[1].cmp_source_index = PWMV2_SHADOW_INDEX(2);
    cmp_cfg[1].update_trigger = pwm_shadow_register_update_on_reload;

    pwmv2_get_default_config(&pwm_cfg.pwm[0]);
    pwmv2_get_default_config(&pwm_cfg.pwm[1]);
    pwm_cfg.pwm[0].enable_output = true;
    pwm_cfg.pwm[0].enable_async_fault = false;
    pwm_cfg.pwm[0].enable_sync_fault = false;
    pwm_cfg.pwm[0].invert_output = false;
    pwm_cfg.pwm[0].enable_four_cmp = false;
    pwm_cfg.pwm[0].update_trigger = pwm_reload_update_on_reload;
    pwm_cfg.pwm[0].dead_zone_in_half_cycle = PWM_DEAD_AREA_TICK;
    pwm_cfg.pwm[1].enable_output = true;
    pwm_cfg.pwm[1].enable_async_fault = false;
    pwm_cfg.pwm[1].enable_sync_fault = false;
    pwm_cfg.pwm[1].invert_output = false;
    pwm_cfg.pwm[1].enable_four_cmp = false;
    pwm_cfg.pwm[1].update_trigger = pwm_reload_update_on_reload;
    pwm_cfg.pwm[1].dead_zone_in_half_cycle = PWM_DEAD_AREA_TICK;

    pwmv2_disable_counter(MOTOR0_BLDC_PWM, pwm_counter_0);
    pwmv2_reset_counter(MOTOR0_BLDC_PWM, pwm_counter_0);

    pwmv2_shadow_register_unlock(MOTOR0_BLDC_PWM);
    pwmv2_set_shadow_val(MOTOR0_BLDC_PWM, PWMV2_SHADOW_INDEX(0), PWM_RELOAD, 0, false);
    pwmv2_set_shadow_val(MOTOR0_BLDC_PWM, PWMV2_SHADOW_INDEX(9), 1, 0, false);
    pwmv2_shadow_register_lock(MOTOR0_BLDC_PWM);

    pwmv2_setup_waveform_in_pair(MOTOR0_BLDC_PWM, pwm_channel_0, &pwm_cfg, PWMV2_CMP_INDEX(0), &cmp_cfg[0], 2);
    cmp_cfg[0].cmp_source_index = PWMV2_SHADOW_INDEX(3);
    cmp_cfg[1].cmp_source_index = PWMV2_SHADOW_INDEX(4);
    pwmv2_setup_waveform_in_pair(MOTOR0_BLDC_PWM, pwm_channel_2, &pwm_cfg, PWMV2_CMP_INDEX(4), &cmp_cfg[0], 2);
    cmp_cfg[0].cmp_source_index = PWMV2_SHADOW_INDEX(5);
    cmp_cfg[1].cmp_source_index = PWMV2_SHADOW_INDEX(6);
    pwmv2_setup_waveform_in_pair(MOTOR0_BLDC_PWM, pwm_channel_4, &pwm_cfg, PWMV2_CMP_INDEX(8), &cmp_cfg[0], 2);

    pwmv2_counter_select_data_offset_from_shadow_value(MOTOR0_BLDC_PWM, pwm_counter_0, PWMV2_SHADOW_INDEX(0));
    pwmv2_counter_burst_disable(MOTOR0_BLDC_PWM, pwm_counter_0);
    pwmv2_set_reload_update_time(MOTOR0_BLDC_PWM, pwm_counter_0, pwm_reload_update_on_reload);

    pwmv2_counter_select_data_offset_from_shadow_value(MOTOR0_BLDC_PWM, pwm_counter_1, PWMV2_SHADOW_INDEX(0));
    pwmv2_counter_burst_disable(MOTOR0_BLDC_PWM, pwm_counter_1);
    pwmv2_set_reload_update_time(MOTOR0_BLDC_PWM, pwm_counter_1, pwm_reload_update_on_reload);

    pwmv2_counter_select_data_offset_from_shadow_value(MOTOR0_BLDC_PWM, pwm_counter_2, PWMV2_SHADOW_INDEX(0));
    pwmv2_counter_burst_disable(MOTOR0_BLDC_PWM, pwm_counter_2);
    pwmv2_set_reload_update_time(MOTOR0_BLDC_PWM, pwm_counter_2, pwm_reload_update_on_reload);

    if (!motor_current_uses_sdm(0U)) {
        pwmv2_select_cmp_source(MOTOR0_BLDC_PWM, BOARD_BLDCPWM_CMP_TRIG_CMP, cmp_value_from_shadow_val, PWMV2_SHADOW_INDEX(9));
        pwmv2_set_trigout_cmp_index(MOTOR0_BLDC_PWM, BOARD_BLDC_PWM_TRIG_OUT_CHN, BOARD_BLDCPWM_CMP_TRIG_CMP);
        pwmv2_cmp_select_counter(MOTOR0_BLDC_PWM, BOARD_BLDCPWM_CMP_TRIG_CMP, pwm_counter_0);
    }
    pwmv2_issue_shadow_register_lock_event(MOTOR0_BLDC_PWM);

    pwmv2_enable_multi_counter_sync(MOTOR0_BLDC_PWM, MOTOR_PWM_ALL_COUNTER_MASK);
    pwmv2_start_pwm_output_sync(MOTOR0_BLDC_PWM, MOTOR_PWM_ALL_COUNTER_MASK);
#if FEATURE_PWM_SYNC && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE) && !MOTOR_CURRENT_ALL_SDM
    pwm_sync_apply(MOTOR0_BLDC_PWM, 0.0f * PWM_SYNC_PHASE_STEP_DEG);
#endif
}
#endif
#endif

hpm_mcl_stat_t pwm_duty_set_motor0(mcl_drivers_channel_t chn, float duty)
{
#if !defined(HW_CURRENT_FOC_ENABLE)
    uint32_t pwm_reload;
    uint32_t pwm_cmp_half, pwm_reload_half;
    uint32_t index0, index1;

    if (duty > PWM_DUTY_MAX) duty = PWM_DUTY_MAX;
    if (duty < PWM_DUTY_MIN) duty = PWM_DUTY_MIN;
    pwm_reload = (int32_t)(PWM_RELOAD * PWM_DUTY_SCALE_RATIO);
    pwm_cmp_half = (uint32_t)(duty * pwm_reload) >> 1;
    pwm_reload_half =  PWM_RELOAD >> 1;
    switch (chn) {
    case mcl_drivers_chn_a:
            index0 = BOARD_BLDCPWM_CMP_INDEX_0;
            index1 = BOARD_BLDCPWM_CMP_INDEX_1;
        break;
    case mcl_drivers_chn_b:
            index0 = BOARD_BLDCPWM_CMP_INDEX_2;
            index1 = BOARD_BLDCPWM_CMP_INDEX_3;
        break;
    case mcl_drivers_chn_c:
            index0 = BOARD_BLDCPWM_CMP_INDEX_4;
            index1 = BOARD_BLDCPWM_CMP_INDEX_5;
        break;
    default:
        return mcl_fail;
    }
#if defined(HPMSOC_HAS_HPMSDK_PWMV2)
    pwmv2_shadow_register_unlock(MOTOR0_BLDC_PWM);
    pwmv2_set_shadow_val(MOTOR0_BLDC_PWM, (index0 + 1), (pwm_reload_half - pwm_cmp_half), 0, false);
    pwmv2_set_shadow_val(MOTOR0_BLDC_PWM, (index1 + 1), (pwm_reload_half + pwm_cmp_half), 0, false);
    pwmv2_shadow_register_lock(MOTOR0_BLDC_PWM);
#endif
#else
    (void)chn;
    (void)duty;
#endif
    return mcl_success;
}

///////////////////////////////////////////////////////////////////////////////////////////////////

hpm_mcl_stat_t enable_all_pwm_output_motor1(void)
{
    if (1U >= MOTOR_AXIS_COUNT) return mcl_fail;
    uint32_t irq_state = disable_global_irq(CSR_MSTATUS_MIE_MASK);
    if (motor_ipc_shm_get()->axis_fault[1].reason) {
        (void)disable_all_pwm_output_motor1();
        enable_global_irq(irq_state);
        return mcl_fail;
    }
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    if (g_rs485_shutdown_reason) {
        (void)disable_all_pwm_output_motor1();
        enable_global_irq(irq_state);
        return mcl_fail;
    }
#endif
#if MOTOR_PROTECTION_BEFORE_ALIGNMENT
    /* Hardware FAULT must be armed before releasing software force. */
    motor_ipc_shared_t *shm = motor_ipc_shm_get();
    MOTOR_IPC_MEM_BARRIER();
    if ((shm->ocp_fault_latched_mask & (1U << 1U)) ||
        pwmv2_get_fault_irq_status(MOTOR1_BLDC_PWM) ||
        motor_foc_get_fault_triggered(MOTOR_ID_1) || !shm->ocp_stage1_ready || !(shm->ocp_fault_armed_mask & (1U << 1U)) ||
        (motor_current_uses_sdm(1U) && !motor_sdm_feedback_start(1U))) {
        (void)disable_all_pwm_output_motor1();
        enable_global_irq(irq_state);
        return mcl_fail;
    }
#endif

    pwmv2_disable_software_force(MOTOR1_BLDC_PWM, PMSM_MOTOR1_UH_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR1_BLDC_PWM, PMSM_MOTOR1_UL_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR1_BLDC_PWM, PMSM_MOTOR1_VH_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR1_BLDC_PWM, PMSM_MOTOR1_VL_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR1_BLDC_PWM, PMSM_MOTOR1_WH_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR1_BLDC_PWM, PMSM_MOTOR1_WL_PWM_OUTPIN);

    enable_global_irq(irq_state);
    return mcl_success;
}

hpm_mcl_stat_t disable_all_pwm_output_motor1(void)
{
    motor_sdm_feedback_stop(1U);

    pwmv2_set_force_update_time(MOTOR1_BLDC_PWM, PMSM_MOTOR1_UH_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR1_BLDC_PWM, PMSM_MOTOR1_UL_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR1_BLDC_PWM, PMSM_MOTOR1_VH_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR1_BLDC_PWM, PMSM_MOTOR1_VL_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR1_BLDC_PWM, PMSM_MOTOR1_WH_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR1_BLDC_PWM, PMSM_MOTOR1_WL_PWM_OUTPIN, pwm_force_immediately);

    pwmv2_force_update_time_by_shadow(MOTOR1_BLDC_PWM, PMSM_MOTOR1_UH_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR1_BLDC_PWM, PMSM_MOTOR1_UL_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR1_BLDC_PWM, PMSM_MOTOR1_VH_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR1_BLDC_PWM, PMSM_MOTOR1_VL_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR1_BLDC_PWM, PMSM_MOTOR1_WH_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR1_BLDC_PWM, PMSM_MOTOR1_WL_PWM_OUTPIN, pwm_force_update_shadow_immediately);

    pwmv2_enable_force_by_software(MOTOR1_BLDC_PWM, PMSM_MOTOR1_UH_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR1_BLDC_PWM, PMSM_MOTOR1_UL_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR1_BLDC_PWM, PMSM_MOTOR1_VH_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR1_BLDC_PWM, PMSM_MOTOR1_VL_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR1_BLDC_PWM, PMSM_MOTOR1_WH_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR1_BLDC_PWM, PMSM_MOTOR1_WL_PWM_OUTPIN);

    pwmv2_enable_software_force(MOTOR1_BLDC_PWM, PMSM_MOTOR1_UH_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR1_BLDC_PWM, PMSM_MOTOR1_UL_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR1_BLDC_PWM, PMSM_MOTOR1_VH_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR1_BLDC_PWM, PMSM_MOTOR1_VL_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR1_BLDC_PWM, PMSM_MOTOR1_WH_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR1_BLDC_PWM, PMSM_MOTOR1_WL_PWM_OUTPIN);

    pwmv2_shadow_register_unlock(MOTOR1_BLDC_PWM);
    pwmv2_force_output(MOTOR1_BLDC_PWM, PMSM_MOTOR1_UH_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR1_BLDC_PWM, PMSM_MOTOR1_UL_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR1_BLDC_PWM, PMSM_MOTOR1_VH_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR1_BLDC_PWM, PMSM_MOTOR1_VL_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR1_BLDC_PWM, PMSM_MOTOR1_WH_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR1_BLDC_PWM, PMSM_MOTOR1_WL_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_shadow_register_lock(MOTOR1_BLDC_PWM);

    return mcl_success;
}
void pwm_init_motor1(void)
{
    pwmv2_cmp_config_t cmp_cfg[2] = {0};
    pwmv2_pair_config_t pwm_cfg = {0};

    cmp_cfg[0].cmp = PWM_RELOAD;
    cmp_cfg[0].enable_half_cmp = false;
    cmp_cfg[0].enable_hrcmp = false;
    cmp_cfg[0].cmp_source = cmp_value_from_shadow_val;
    cmp_cfg[0].cmp_source_index = PWMV2_SHADOW_INDEX(1);
    cmp_cfg[0].update_trigger = pwm_shadow_register_update_on_reload;
    cmp_cfg[1].cmp = PWM_RELOAD;
    cmp_cfg[1].enable_half_cmp = false;
    cmp_cfg[1].enable_hrcmp = false;
    cmp_cfg[1].cmp_source = cmp_value_from_shadow_val;
    cmp_cfg[1].cmp_source_index = PWMV2_SHADOW_INDEX(2);
    cmp_cfg[1].update_trigger = pwm_shadow_register_update_on_reload;

    pwmv2_get_default_config(&pwm_cfg.pwm[0]);
    pwmv2_get_default_config(&pwm_cfg.pwm[1]);
    pwm_cfg.pwm[0].enable_output = true;
    pwm_cfg.pwm[0].enable_async_fault = false;
    pwm_cfg.pwm[0].enable_sync_fault = false;
    pwm_cfg.pwm[0].invert_output = false;
    pwm_cfg.pwm[0].enable_four_cmp = false;
    pwm_cfg.pwm[0].update_trigger = pwm_reload_update_on_reload;
    pwm_cfg.pwm[0].dead_zone_in_half_cycle = PWM_DEAD_AREA_TICK;
    pwm_cfg.pwm[1].enable_output = true;
    pwm_cfg.pwm[1].enable_async_fault = false;
    pwm_cfg.pwm[1].enable_sync_fault = false;
    pwm_cfg.pwm[1].invert_output = false;
    pwm_cfg.pwm[1].enable_four_cmp = false;
    pwm_cfg.pwm[1].update_trigger = pwm_reload_update_on_reload;
    pwm_cfg.pwm[1].dead_zone_in_half_cycle = PWM_DEAD_AREA_TICK;

    pwmv2_disable_counter(MOTOR1_BLDC_PWM, pwm_counter_0);
    pwmv2_reset_counter(MOTOR1_BLDC_PWM, pwm_counter_0);

    pwmv2_shadow_register_unlock(MOTOR1_BLDC_PWM);
    pwmv2_set_shadow_val(MOTOR1_BLDC_PWM, PWMV2_SHADOW_INDEX(0), PWM_RELOAD, 0, false);
    pwmv2_set_shadow_val(MOTOR1_BLDC_PWM, PWMV2_SHADOW_INDEX(9), 1, 0, false);
    pwmv2_shadow_register_lock(MOTOR1_BLDC_PWM);

    pwmv2_setup_waveform_in_pair(MOTOR1_BLDC_PWM, pwm_channel_0, &pwm_cfg, PWMV2_CMP_INDEX(0), &cmp_cfg[0], 2);
    cmp_cfg[0].cmp_source_index = PWMV2_SHADOW_INDEX(3);
    cmp_cfg[1].cmp_source_index = PWMV2_SHADOW_INDEX(4);
    pwmv2_setup_waveform_in_pair(MOTOR1_BLDC_PWM, pwm_channel_2, &pwm_cfg, PWMV2_CMP_INDEX(4), &cmp_cfg[0], 2);
    cmp_cfg[0].cmp_source_index = PWMV2_SHADOW_INDEX(5);
    cmp_cfg[1].cmp_source_index = PWMV2_SHADOW_INDEX(6);
    pwmv2_setup_waveform_in_pair(MOTOR1_BLDC_PWM, pwm_channel_4, &pwm_cfg, PWMV2_CMP_INDEX(8), &cmp_cfg[0], 2);

    pwmv2_counter_select_data_offset_from_shadow_value(MOTOR1_BLDC_PWM, pwm_counter_0, PWMV2_SHADOW_INDEX(0));
    pwmv2_counter_burst_disable(MOTOR1_BLDC_PWM, pwm_counter_0);
    pwmv2_set_reload_update_time(MOTOR1_BLDC_PWM, pwm_counter_0, pwm_reload_update_on_reload);

    pwmv2_counter_select_data_offset_from_shadow_value(MOTOR1_BLDC_PWM, pwm_counter_1, PWMV2_SHADOW_INDEX(0));
    pwmv2_counter_burst_disable(MOTOR1_BLDC_PWM, pwm_counter_1);
    pwmv2_set_reload_update_time(MOTOR1_BLDC_PWM, pwm_counter_1, pwm_reload_update_on_reload);

    pwmv2_counter_select_data_offset_from_shadow_value(MOTOR1_BLDC_PWM, pwm_counter_2, PWMV2_SHADOW_INDEX(0));
    pwmv2_counter_burst_disable(MOTOR1_BLDC_PWM, pwm_counter_2);
    pwmv2_set_reload_update_time(MOTOR1_BLDC_PWM, pwm_counter_2, pwm_reload_update_on_reload);

    if (!motor_current_uses_sdm(1U)) {
        pwmv2_select_cmp_source(MOTOR1_BLDC_PWM, BOARD_BLDCPWM_CMP_TRIG_CMP, cmp_value_from_shadow_val, PWMV2_SHADOW_INDEX(9));
        pwmv2_set_trigout_cmp_index(MOTOR1_BLDC_PWM, BOARD_BLDC_PWM_TRIG_OUT_CHN, BOARD_BLDCPWM_CMP_TRIG_CMP);
        pwmv2_cmp_select_counter(MOTOR1_BLDC_PWM, BOARD_BLDCPWM_CMP_TRIG_CMP, pwm_counter_0);
    }
    pwmv2_issue_shadow_register_lock_event(MOTOR1_BLDC_PWM);

    pwmv2_enable_multi_counter_sync(MOTOR1_BLDC_PWM, MOTOR_PWM_ALL_COUNTER_MASK);
    pwmv2_start_pwm_output_sync(MOTOR1_BLDC_PWM, MOTOR_PWM_ALL_COUNTER_MASK);
#if FEATURE_PWM_SYNC && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE) && !MOTOR_CURRENT_ALL_SDM
    pwm_sync_apply(MOTOR1_BLDC_PWM, 1.0f * PWM_SYNC_PHASE_STEP_DEG);
#endif
}

hpm_mcl_stat_t pwm_duty_set_motor1(mcl_drivers_channel_t chn, float duty)
{
    uint32_t pwm_reload;
    uint32_t pwm_cmp_half, pwm_reload_half;
    uint32_t index0, index1;

    if (duty > PWM_DUTY_MAX) duty = PWM_DUTY_MAX;
    if (duty < PWM_DUTY_MIN) duty = PWM_DUTY_MIN;
    pwm_reload = (int32_t)(PWM_RELOAD * PWM_DUTY_SCALE_RATIO);
    pwm_cmp_half = (uint32_t)(duty * pwm_reload) >> 1;
    pwm_reload_half =  PWM_RELOAD >> 1;
    switch (chn) {
    case mcl_drivers_chn_a:
            index0 = BOARD_BLDCPWM_CMP_INDEX_0;
            index1 = BOARD_BLDCPWM_CMP_INDEX_1;
        break;
    case mcl_drivers_chn_b:
            index0 = BOARD_BLDCPWM_CMP_INDEX_2;
            index1 = BOARD_BLDCPWM_CMP_INDEX_3;
        break;
    case mcl_drivers_chn_c:
            index0 = BOARD_BLDCPWM_CMP_INDEX_4;
            index1 = BOARD_BLDCPWM_CMP_INDEX_5;
        break;
    default:
        return mcl_fail;
    }

    pwmv2_shadow_register_unlock(MOTOR1_BLDC_PWM);
    pwmv2_set_shadow_val(MOTOR1_BLDC_PWM, (index0 + 1), (pwm_reload_half - pwm_cmp_half), 0, false);
    pwmv2_set_shadow_val(MOTOR1_BLDC_PWM, (index1 + 1), (pwm_reload_half + pwm_cmp_half), 0, false);
    pwmv2_shadow_register_lock(MOTOR1_BLDC_PWM);

    return mcl_success;
}

///////////////////////////////////////////////////////////////////////////////////////////////////

hpm_mcl_stat_t enable_all_pwm_output_motor2(void)
{
    if (2U >= MOTOR_AXIS_COUNT) return mcl_fail;
    uint32_t irq_state = disable_global_irq(CSR_MSTATUS_MIE_MASK);
    if (motor_ipc_shm_get()->axis_fault[2].reason) {
        (void)disable_all_pwm_output_motor2();
        enable_global_irq(irq_state);
        return mcl_fail;
    }
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    if (g_rs485_shutdown_reason) {
        (void)disable_all_pwm_output_motor2();
        enable_global_irq(irq_state);
        return mcl_fail;
    }
#endif
#if MOTOR_PROTECTION_BEFORE_ALIGNMENT
    /* Hardware FAULT must be armed before releasing software force. */
    motor_ipc_shared_t *shm = motor_ipc_shm_get();
    MOTOR_IPC_MEM_BARRIER();
    if ((shm->ocp_fault_latched_mask & (1U << 2U)) ||
        pwmv2_get_fault_irq_status(MOTOR2_BLDC_PWM) ||
        motor_foc_get_fault_triggered(MOTOR_ID_2) || !shm->ocp_stage1_ready || !(shm->ocp_fault_armed_mask & (1U << 2U)) ||
        (motor_current_uses_sdm(2U) && !motor_sdm_feedback_start(2U))) {
        (void)disable_all_pwm_output_motor2();
        enable_global_irq(irq_state);
        return mcl_fail;
    }
#endif

    pwmv2_disable_software_force(MOTOR2_BLDC_PWM, PMSM_MOTOR2_UH_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR2_BLDC_PWM, PMSM_MOTOR2_UL_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR2_BLDC_PWM, PMSM_MOTOR2_VH_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR2_BLDC_PWM, PMSM_MOTOR2_VL_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR2_BLDC_PWM, PMSM_MOTOR2_WH_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR2_BLDC_PWM, PMSM_MOTOR2_WL_PWM_OUTPIN);

    enable_global_irq(irq_state);
    return mcl_success;
}

hpm_mcl_stat_t disable_all_pwm_output_motor2(void)
{
    motor_sdm_feedback_stop(2U);

    pwmv2_set_force_update_time(MOTOR2_BLDC_PWM, PMSM_MOTOR2_UH_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR2_BLDC_PWM, PMSM_MOTOR2_UL_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR2_BLDC_PWM, PMSM_MOTOR2_VH_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR2_BLDC_PWM, PMSM_MOTOR2_VL_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR2_BLDC_PWM, PMSM_MOTOR2_WH_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR2_BLDC_PWM, PMSM_MOTOR2_WL_PWM_OUTPIN, pwm_force_immediately);

    pwmv2_force_update_time_by_shadow(MOTOR2_BLDC_PWM, PMSM_MOTOR2_UH_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR2_BLDC_PWM, PMSM_MOTOR2_UL_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR2_BLDC_PWM, PMSM_MOTOR2_VH_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR2_BLDC_PWM, PMSM_MOTOR2_VL_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR2_BLDC_PWM, PMSM_MOTOR2_WH_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR2_BLDC_PWM, PMSM_MOTOR2_WL_PWM_OUTPIN, pwm_force_update_shadow_immediately);

    pwmv2_enable_force_by_software(MOTOR2_BLDC_PWM, PMSM_MOTOR2_UH_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR2_BLDC_PWM, PMSM_MOTOR2_UL_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR2_BLDC_PWM, PMSM_MOTOR2_VH_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR2_BLDC_PWM, PMSM_MOTOR2_VL_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR2_BLDC_PWM, PMSM_MOTOR2_WH_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR2_BLDC_PWM, PMSM_MOTOR2_WL_PWM_OUTPIN);

    pwmv2_enable_software_force(MOTOR2_BLDC_PWM, PMSM_MOTOR2_UH_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR2_BLDC_PWM, PMSM_MOTOR2_UL_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR2_BLDC_PWM, PMSM_MOTOR2_VH_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR2_BLDC_PWM, PMSM_MOTOR2_VL_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR2_BLDC_PWM, PMSM_MOTOR2_WH_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR2_BLDC_PWM, PMSM_MOTOR2_WL_PWM_OUTPIN);

    pwmv2_shadow_register_unlock(MOTOR2_BLDC_PWM);
    pwmv2_force_output(MOTOR2_BLDC_PWM, PMSM_MOTOR2_UH_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR2_BLDC_PWM, PMSM_MOTOR2_UL_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR2_BLDC_PWM, PMSM_MOTOR2_VH_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR2_BLDC_PWM, PMSM_MOTOR2_VL_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR2_BLDC_PWM, PMSM_MOTOR2_WH_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR2_BLDC_PWM, PMSM_MOTOR2_WL_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_shadow_register_lock(MOTOR2_BLDC_PWM);

    return mcl_success;
}
void pwm_init_motor2(void)
{
    pwmv2_cmp_config_t cmp_cfg[2] = {0};
    pwmv2_pair_config_t pwm_cfg = {0};

    cmp_cfg[0].cmp = PWM_RELOAD;
    cmp_cfg[0].enable_half_cmp = false;
    cmp_cfg[0].enable_hrcmp = false;
    cmp_cfg[0].cmp_source = cmp_value_from_shadow_val;
    cmp_cfg[0].cmp_source_index = PWMV2_SHADOW_INDEX(1);
    cmp_cfg[0].update_trigger = pwm_shadow_register_update_on_reload;
    cmp_cfg[1].cmp = PWM_RELOAD;
    cmp_cfg[1].enable_half_cmp = false;
    cmp_cfg[1].enable_hrcmp = false;
    cmp_cfg[1].cmp_source = cmp_value_from_shadow_val;
    cmp_cfg[1].cmp_source_index = PWMV2_SHADOW_INDEX(2);
    cmp_cfg[1].update_trigger = pwm_shadow_register_update_on_reload;

    pwmv2_get_default_config(&pwm_cfg.pwm[0]);
    pwmv2_get_default_config(&pwm_cfg.pwm[1]);
    pwm_cfg.pwm[0].enable_output = true;
    pwm_cfg.pwm[0].enable_async_fault = false;
    pwm_cfg.pwm[0].enable_sync_fault = false;
    pwm_cfg.pwm[0].invert_output = false;
    pwm_cfg.pwm[0].enable_four_cmp = false;
    pwm_cfg.pwm[0].update_trigger = pwm_reload_update_on_reload;
    pwm_cfg.pwm[0].dead_zone_in_half_cycle = PWM_DEAD_AREA_TICK;
    pwm_cfg.pwm[1].enable_output = true;
    pwm_cfg.pwm[1].enable_async_fault = false;
    pwm_cfg.pwm[1].enable_sync_fault = false;
    pwm_cfg.pwm[1].invert_output = false;
    pwm_cfg.pwm[1].enable_four_cmp = false;
    pwm_cfg.pwm[1].update_trigger = pwm_reload_update_on_reload;
    pwm_cfg.pwm[1].dead_zone_in_half_cycle = PWM_DEAD_AREA_TICK;

    pwmv2_disable_counter(MOTOR2_BLDC_PWM, pwm_counter_0);
    pwmv2_reset_counter(MOTOR2_BLDC_PWM, pwm_counter_0);

    pwmv2_shadow_register_unlock(MOTOR2_BLDC_PWM);
    pwmv2_set_shadow_val(MOTOR2_BLDC_PWM, PWMV2_SHADOW_INDEX(0), PWM_RELOAD, 0, false);
    pwmv2_set_shadow_val(MOTOR2_BLDC_PWM, PWMV2_SHADOW_INDEX(9), 1, 0, false);
    pwmv2_shadow_register_lock(MOTOR2_BLDC_PWM);

    pwmv2_setup_waveform_in_pair(MOTOR2_BLDC_PWM, pwm_channel_0, &pwm_cfg, PWMV2_CMP_INDEX(0), &cmp_cfg[0], 2);
    cmp_cfg[0].cmp_source_index = PWMV2_SHADOW_INDEX(3);
    cmp_cfg[1].cmp_source_index = PWMV2_SHADOW_INDEX(4);
    pwmv2_setup_waveform_in_pair(MOTOR2_BLDC_PWM, pwm_channel_2, &pwm_cfg, PWMV2_CMP_INDEX(4), &cmp_cfg[0], 2);
    cmp_cfg[0].cmp_source_index = PWMV2_SHADOW_INDEX(5);
    cmp_cfg[1].cmp_source_index = PWMV2_SHADOW_INDEX(6);
    pwmv2_setup_waveform_in_pair(MOTOR2_BLDC_PWM, pwm_channel_4, &pwm_cfg, PWMV2_CMP_INDEX(8), &cmp_cfg[0], 2);

    pwmv2_counter_select_data_offset_from_shadow_value(MOTOR2_BLDC_PWM, pwm_counter_0, PWMV2_SHADOW_INDEX(0));
    pwmv2_counter_burst_disable(MOTOR2_BLDC_PWM, pwm_counter_0);
    pwmv2_set_reload_update_time(MOTOR2_BLDC_PWM, pwm_counter_0, pwm_reload_update_on_reload);

    pwmv2_counter_select_data_offset_from_shadow_value(MOTOR2_BLDC_PWM, pwm_counter_1, PWMV2_SHADOW_INDEX(0));
    pwmv2_counter_burst_disable(MOTOR2_BLDC_PWM, pwm_counter_1);
    pwmv2_set_reload_update_time(MOTOR2_BLDC_PWM, pwm_counter_1, pwm_reload_update_on_reload);

    pwmv2_counter_select_data_offset_from_shadow_value(MOTOR2_BLDC_PWM, pwm_counter_2, PWMV2_SHADOW_INDEX(0));
    pwmv2_counter_burst_disable(MOTOR2_BLDC_PWM, pwm_counter_2);
    pwmv2_set_reload_update_time(MOTOR2_BLDC_PWM, pwm_counter_2, pwm_reload_update_on_reload);

    if (!motor_current_uses_sdm(2U)) {
        pwmv2_select_cmp_source(MOTOR2_BLDC_PWM, BOARD_BLDCPWM_CMP_TRIG_CMP, cmp_value_from_shadow_val, PWMV2_SHADOW_INDEX(9));
        pwmv2_set_trigout_cmp_index(MOTOR2_BLDC_PWM, BOARD_BLDC_PWM_TRIG_OUT_CHN, BOARD_BLDCPWM_CMP_TRIG_CMP);
        pwmv2_cmp_select_counter(MOTOR2_BLDC_PWM, BOARD_BLDCPWM_CMP_TRIG_CMP, pwm_counter_0);
    }
    pwmv2_issue_shadow_register_lock_event(MOTOR2_BLDC_PWM);

    pwmv2_enable_multi_counter_sync(MOTOR2_BLDC_PWM, MOTOR_PWM_ALL_COUNTER_MASK);
    pwmv2_start_pwm_output_sync(MOTOR2_BLDC_PWM, MOTOR_PWM_ALL_COUNTER_MASK);
#if FEATURE_PWM_SYNC && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE) && !MOTOR_CURRENT_ALL_SDM
    pwm_sync_apply(MOTOR2_BLDC_PWM, 2.0f * PWM_SYNC_PHASE_STEP_DEG);
#endif
}

hpm_mcl_stat_t pwm_duty_set_motor2(mcl_drivers_channel_t chn, float duty)
{
    uint32_t pwm_reload;
    uint32_t pwm_cmp_half, pwm_reload_half;
    uint32_t index0, index1;

    if (duty > PWM_DUTY_MAX) duty = PWM_DUTY_MAX;
    if (duty < PWM_DUTY_MIN) duty = PWM_DUTY_MIN;
    pwm_reload = (int32_t)(PWM_RELOAD * PWM_DUTY_SCALE_RATIO);
    pwm_cmp_half = (uint32_t)(duty * pwm_reload) >> 1;
    pwm_reload_half =  PWM_RELOAD >> 1;
    switch (chn) {
    case mcl_drivers_chn_a:
            index0 = BOARD_BLDCPWM_CMP_INDEX_0;
            index1 = BOARD_BLDCPWM_CMP_INDEX_1;
        break;
    case mcl_drivers_chn_b:
            index0 = BOARD_BLDCPWM_CMP_INDEX_2;
            index1 = BOARD_BLDCPWM_CMP_INDEX_3;
        break;
    case mcl_drivers_chn_c:
            index0 = BOARD_BLDCPWM_CMP_INDEX_4;
            index1 = BOARD_BLDCPWM_CMP_INDEX_5;
        break;
    default:
        return mcl_fail;
    }

    pwmv2_shadow_register_unlock(MOTOR2_BLDC_PWM);
    pwmv2_set_shadow_val(MOTOR2_BLDC_PWM, (index0 + 1), (pwm_reload_half - pwm_cmp_half), 0, false);
    pwmv2_set_shadow_val(MOTOR2_BLDC_PWM, (index1 + 1), (pwm_reload_half + pwm_cmp_half), 0, false);
    pwmv2_shadow_register_lock(MOTOR2_BLDC_PWM);

    return mcl_success;
}

///////////////////////////////////////////////////////////////////////////////////////////////////

hpm_mcl_stat_t enable_all_pwm_output_motor3(void)
{
    if (3U >= MOTOR_AXIS_COUNT) return mcl_fail;
    uint32_t irq_state = disable_global_irq(CSR_MSTATUS_MIE_MASK);
    if (motor_ipc_shm_get()->axis_fault[3].reason) {
        (void)disable_all_pwm_output_motor3();
        enable_global_irq(irq_state);
        return mcl_fail;
    }
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    if (g_rs485_shutdown_reason) {
        (void)disable_all_pwm_output_motor3();
        enable_global_irq(irq_state);
        return mcl_fail;
    }
#endif
#if MOTOR_PROTECTION_BEFORE_ALIGNMENT
    /* Hardware FAULT must be armed before releasing software force. */
    motor_ipc_shared_t *shm = motor_ipc_shm_get();
    MOTOR_IPC_MEM_BARRIER();
    if ((shm->ocp_fault_latched_mask & (1U << 3U)) ||
        pwmv2_get_fault_irq_status(MOTOR3_BLDC_PWM) ||
        motor_foc_get_fault_triggered(MOTOR_ID_3) || !shm->ocp_stage1_ready || !(shm->ocp_fault_armed_mask & (1U << 3U)) ||
        (motor_current_uses_sdm(3U) && !motor_sdm_feedback_start(3U))) {
        (void)disable_all_pwm_output_motor3();
        enable_global_irq(irq_state);
        return mcl_fail;
    }
#endif

    pwmv2_disable_software_force(MOTOR3_BLDC_PWM, PMSM_MOTOR3_UH_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR3_BLDC_PWM, PMSM_MOTOR3_UL_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR3_BLDC_PWM, PMSM_MOTOR3_VH_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR3_BLDC_PWM, PMSM_MOTOR3_VL_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR3_BLDC_PWM, PMSM_MOTOR3_WH_PWM_OUTPIN);
    pwmv2_disable_software_force(MOTOR3_BLDC_PWM, PMSM_MOTOR3_WL_PWM_OUTPIN);

    enable_global_irq(irq_state);
    return mcl_success;
}

hpm_mcl_stat_t disable_all_pwm_output_motor3(void)
{
    motor_sdm_feedback_stop(3U);

    pwmv2_set_force_update_time(MOTOR3_BLDC_PWM, PMSM_MOTOR3_UH_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR3_BLDC_PWM, PMSM_MOTOR3_UL_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR3_BLDC_PWM, PMSM_MOTOR3_VH_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR3_BLDC_PWM, PMSM_MOTOR3_VL_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR3_BLDC_PWM, PMSM_MOTOR3_WH_PWM_OUTPIN, pwm_force_immediately);
    pwmv2_set_force_update_time(MOTOR3_BLDC_PWM, PMSM_MOTOR3_WL_PWM_OUTPIN, pwm_force_immediately);

    pwmv2_force_update_time_by_shadow(MOTOR3_BLDC_PWM, PMSM_MOTOR3_UH_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR3_BLDC_PWM, PMSM_MOTOR3_UL_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR3_BLDC_PWM, PMSM_MOTOR3_VH_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR3_BLDC_PWM, PMSM_MOTOR3_VL_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR3_BLDC_PWM, PMSM_MOTOR3_WH_PWM_OUTPIN, pwm_force_update_shadow_immediately);
    pwmv2_force_update_time_by_shadow(MOTOR3_BLDC_PWM, PMSM_MOTOR3_WL_PWM_OUTPIN, pwm_force_update_shadow_immediately);

    pwmv2_enable_force_by_software(MOTOR3_BLDC_PWM, PMSM_MOTOR3_UH_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR3_BLDC_PWM, PMSM_MOTOR3_UL_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR3_BLDC_PWM, PMSM_MOTOR3_VH_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR3_BLDC_PWM, PMSM_MOTOR3_VL_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR3_BLDC_PWM, PMSM_MOTOR3_WH_PWM_OUTPIN);
    pwmv2_enable_force_by_software(MOTOR3_BLDC_PWM, PMSM_MOTOR3_WL_PWM_OUTPIN);

    pwmv2_enable_software_force(MOTOR3_BLDC_PWM, PMSM_MOTOR3_UH_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR3_BLDC_PWM, PMSM_MOTOR3_UL_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR3_BLDC_PWM, PMSM_MOTOR3_VH_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR3_BLDC_PWM, PMSM_MOTOR3_VL_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR3_BLDC_PWM, PMSM_MOTOR3_WH_PWM_OUTPIN);
    pwmv2_enable_software_force(MOTOR3_BLDC_PWM, PMSM_MOTOR3_WL_PWM_OUTPIN);

    pwmv2_shadow_register_unlock(MOTOR3_BLDC_PWM);
    pwmv2_force_output(MOTOR3_BLDC_PWM, PMSM_MOTOR3_UH_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR3_BLDC_PWM, PMSM_MOTOR3_UL_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR3_BLDC_PWM, PMSM_MOTOR3_VH_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR3_BLDC_PWM, PMSM_MOTOR3_VL_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR3_BLDC_PWM, PMSM_MOTOR3_WH_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_force_output(MOTOR3_BLDC_PWM, PMSM_MOTOR3_WL_PWM_OUTPIN, pwm_force_output_1, false);
    pwmv2_shadow_register_lock(MOTOR3_BLDC_PWM);

    return mcl_success;
}
void pwm_init_motor3(void)
{
    pwmv2_cmp_config_t cmp_cfg[2] = {0};
    pwmv2_pair_config_t pwm_cfg = {0};

    cmp_cfg[0].cmp = PWM_RELOAD;
    cmp_cfg[0].enable_half_cmp = false;
    cmp_cfg[0].enable_hrcmp = false;
    cmp_cfg[0].cmp_source = cmp_value_from_shadow_val;
    cmp_cfg[0].cmp_source_index = PWMV2_SHADOW_INDEX(1);
    cmp_cfg[0].update_trigger = pwm_shadow_register_update_on_reload;
    cmp_cfg[1].cmp = PWM_RELOAD;
    cmp_cfg[1].enable_half_cmp = false;
    cmp_cfg[1].enable_hrcmp = false;
    cmp_cfg[1].cmp_source = cmp_value_from_shadow_val;
    cmp_cfg[1].cmp_source_index = PWMV2_SHADOW_INDEX(2);
    cmp_cfg[1].update_trigger = pwm_shadow_register_update_on_reload;

    pwmv2_get_default_config(&pwm_cfg.pwm[0]);
    pwmv2_get_default_config(&pwm_cfg.pwm[1]);
    pwm_cfg.pwm[0].enable_output = true;
    pwm_cfg.pwm[0].enable_async_fault = false;
    pwm_cfg.pwm[0].enable_sync_fault = false;
    pwm_cfg.pwm[0].invert_output = false;
    pwm_cfg.pwm[0].enable_four_cmp = false;
    pwm_cfg.pwm[0].update_trigger = pwm_reload_update_on_reload;
    pwm_cfg.pwm[0].dead_zone_in_half_cycle = PWM_DEAD_AREA_TICK;
    pwm_cfg.pwm[1].enable_output = true;
    pwm_cfg.pwm[1].enable_async_fault = false;
    pwm_cfg.pwm[1].enable_sync_fault = false;
    pwm_cfg.pwm[1].invert_output = false;
    pwm_cfg.pwm[1].enable_four_cmp = false;
    pwm_cfg.pwm[1].update_trigger = pwm_reload_update_on_reload;
    pwm_cfg.pwm[1].dead_zone_in_half_cycle = PWM_DEAD_AREA_TICK;

    pwmv2_disable_counter(MOTOR3_BLDC_PWM, pwm_counter_0);
    pwmv2_reset_counter(MOTOR3_BLDC_PWM, pwm_counter_0);

    pwmv2_shadow_register_unlock(MOTOR3_BLDC_PWM);
    pwmv2_set_shadow_val(MOTOR3_BLDC_PWM, PWMV2_SHADOW_INDEX(0), PWM_RELOAD, 0, false);
    pwmv2_set_shadow_val(MOTOR3_BLDC_PWM, PWMV2_SHADOW_INDEX(9), 1, 0, false);
    pwmv2_shadow_register_lock(MOTOR3_BLDC_PWM);

    pwmv2_setup_waveform_in_pair(MOTOR3_BLDC_PWM, pwm_channel_0, &pwm_cfg, PWMV2_CMP_INDEX(0), &cmp_cfg[0], 2);
    cmp_cfg[0].cmp_source_index = PWMV2_SHADOW_INDEX(3);
    cmp_cfg[1].cmp_source_index = PWMV2_SHADOW_INDEX(4);
    pwmv2_setup_waveform_in_pair(MOTOR3_BLDC_PWM, pwm_channel_2, &pwm_cfg, PWMV2_CMP_INDEX(4), &cmp_cfg[0], 2);
    cmp_cfg[0].cmp_source_index = PWMV2_SHADOW_INDEX(5);
    cmp_cfg[1].cmp_source_index = PWMV2_SHADOW_INDEX(6);
    pwmv2_setup_waveform_in_pair(MOTOR3_BLDC_PWM, pwm_channel_4, &pwm_cfg, PWMV2_CMP_INDEX(8), &cmp_cfg[0], 2);

    pwmv2_counter_select_data_offset_from_shadow_value(MOTOR3_BLDC_PWM, pwm_counter_0, PWMV2_SHADOW_INDEX(0));
    pwmv2_counter_burst_disable(MOTOR3_BLDC_PWM, pwm_counter_0);
    pwmv2_set_reload_update_time(MOTOR3_BLDC_PWM, pwm_counter_0, pwm_reload_update_on_reload);

    pwmv2_counter_select_data_offset_from_shadow_value(MOTOR3_BLDC_PWM, pwm_counter_1, PWMV2_SHADOW_INDEX(0));
    pwmv2_counter_burst_disable(MOTOR3_BLDC_PWM, pwm_counter_1);
    pwmv2_set_reload_update_time(MOTOR3_BLDC_PWM, pwm_counter_1, pwm_reload_update_on_reload);

    pwmv2_counter_select_data_offset_from_shadow_value(MOTOR3_BLDC_PWM, pwm_counter_2, PWMV2_SHADOW_INDEX(0));
    pwmv2_counter_burst_disable(MOTOR3_BLDC_PWM, pwm_counter_2);
    pwmv2_set_reload_update_time(MOTOR3_BLDC_PWM, pwm_counter_2, pwm_reload_update_on_reload);

    if (!motor_current_uses_sdm(3U)) {
        pwmv2_select_cmp_source(MOTOR3_BLDC_PWM, BOARD_BLDCPWM_CMP_TRIG_CMP, cmp_value_from_shadow_val, PWMV2_SHADOW_INDEX(9));
        pwmv2_set_trigout_cmp_index(MOTOR3_BLDC_PWM, BOARD_BLDC_PWM_TRIG_OUT_CHN, BOARD_BLDCPWM_CMP_TRIG_CMP);
        pwmv2_cmp_select_counter(MOTOR3_BLDC_PWM, BOARD_BLDCPWM_CMP_TRIG_CMP, pwm_counter_0);
    }
    pwmv2_issue_shadow_register_lock_event(MOTOR3_BLDC_PWM);

    pwmv2_enable_multi_counter_sync(MOTOR3_BLDC_PWM, MOTOR_PWM_ALL_COUNTER_MASK);
    pwmv2_start_pwm_output_sync(MOTOR3_BLDC_PWM, MOTOR_PWM_ALL_COUNTER_MASK);
#if FEATURE_PWM_SYNC && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_WILDFIRE) && !MOTOR_CURRENT_ALL_SDM
    pwm_sync_apply(MOTOR3_BLDC_PWM, 3.0f * PWM_SYNC_PHASE_STEP_DEG);
#endif
}

hpm_mcl_stat_t pwm_duty_set_motor3(mcl_drivers_channel_t chn, float duty)
{
    uint32_t pwm_reload;
    uint32_t pwm_cmp_half, pwm_reload_half;
    uint32_t index0, index1;

    if (duty > PWM_DUTY_MAX) duty = PWM_DUTY_MAX;
    if (duty < PWM_DUTY_MIN) duty = PWM_DUTY_MIN;
    pwm_reload = (int32_t)(PWM_RELOAD * PWM_DUTY_SCALE_RATIO);
    pwm_cmp_half = (uint32_t)(duty * pwm_reload) >> 1;
    pwm_reload_half =  PWM_RELOAD >> 1;
    switch (chn) {
    case mcl_drivers_chn_a:
            index0 = BOARD_BLDCPWM_CMP_INDEX_0;
            index1 = BOARD_BLDCPWM_CMP_INDEX_1;
        break;
    case mcl_drivers_chn_b:
            index0 = BOARD_BLDCPWM_CMP_INDEX_2;
            index1 = BOARD_BLDCPWM_CMP_INDEX_3;
        break;
    case mcl_drivers_chn_c:
            index0 = BOARD_BLDCPWM_CMP_INDEX_4;
            index1 = BOARD_BLDCPWM_CMP_INDEX_5;
        break;
    default:
        return mcl_fail;
    }

    pwmv2_shadow_register_unlock(MOTOR3_BLDC_PWM);
    pwmv2_set_shadow_val(MOTOR3_BLDC_PWM, (index0 + 1), (pwm_reload_half - pwm_cmp_half), 0, false);
    pwmv2_set_shadow_val(MOTOR3_BLDC_PWM, (index1 + 1), (pwm_reload_half + pwm_cmp_half), 0, false);
    pwmv2_shadow_register_lock(MOTOR3_BLDC_PWM);

    return mcl_success;
}
