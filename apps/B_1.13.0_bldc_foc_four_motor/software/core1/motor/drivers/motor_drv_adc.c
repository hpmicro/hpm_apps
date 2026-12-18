#include "motor_hardware_config.h"
/*
 * Copyright (c) 2023-2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#include "motor_profile_config.h"
#if defined(__GNUC__) && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
/* Include SDK inline bodies under the same optimization as their callers.
 * A pragma after headers leaves those bodies at Debug -O0. */
#pragma GCC optimize ("O3")
#endif
#include "motor_drv_adc.h"
#include "bldc_foc.h"
#include "feature_config.h"
#if defined(__GNUC__) && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
/* Source-local real-time optimization; keep SES/CMake and QEI unchanged. */
#pragma GCC optimize ("O3")
#endif
#ifdef CORE1_BUILD
#include "motor_ipc_shm.h"
#endif



ATTR_PLACE_AT_FAST_RAM_INIT uint32_t adc_u_midpoint_motor0, adc_v_midpoint_motor0;
ATTR_PLACE_AT_FAST_RAM_INIT uint32_t adc_u_midpoint_motor1, adc_v_midpoint_motor1;
ATTR_PLACE_AT_FAST_RAM_INIT uint32_t adc_u_midpoint_motor2, adc_v_midpoint_motor2;
ATTR_PLACE_AT_FAST_RAM_INIT uint32_t adc_u_midpoint_motor3, adc_v_midpoint_motor3;
volatile ATTR_PLACE_AT_FAST_RAM_WITH_ALIGNMENT(ADC_SOC_DMA_ADDR_ALIGNMENT) uint32_t adc_buff[MOTOR_AXIS_CAPACITY][PMSM_BLDC_ADC_DMA_SIZE_IN_4BYTES];

adc_type hpm_adc_u_motor0 = {
    #if PMSM_BLDC_ADC_MODE == ADCX_MODULE_ADC12
    .adc_base.adc12 = BOARD_BLDC_ADC_U_BASE,
#else
    .adc_base.adc16 = PMSM_BLDC_ADC_BASE_MOTOR0,
    #endif
    .module = PMSM_BLDC_ADC_MODE
};
adc_type hpm_adc_u_motor1 = {
    #if PMSM_BLDC_ADC_MODE == ADCX_MODULE_ADC12
    .adc_base.adc12 = BOARD_BLDC_ADC_U_BASE,
#else
    .adc_base.adc16 = PMSM_BLDC_ADC_BASE_MOTOR1,
    #endif
    .module = PMSM_BLDC_ADC_MODE
};
adc_type hpm_adc_u_motor2 = {
    #if PMSM_BLDC_ADC_MODE == ADCX_MODULE_ADC12
    .adc_base.adc12 = BOARD_BLDC_ADC_U_BASE,
#else
    .adc_base.adc16 = PMSM_BLDC_ADC_BASE_MOTOR2,
    #endif
    .module = PMSM_BLDC_ADC_MODE
};
adc_type hpm_adc_u_motor3 = {
    #if PMSM_BLDC_ADC_MODE == ADCX_MODULE_ADC12
    .adc_base.adc12 = BOARD_BLDC_ADC_U_BASE,
#else
    .adc_base.adc16 = PMSM_BLDC_ADC_BASE_MOTOR3,
    #endif
    .module = PMSM_BLDC_ADC_MODE
};

/* Startup-only table: phase sampling queues remain separate from board
 * health queues. The single ADC3 ISR is independent of these four entries. */
typedef struct {
    ADC16_Type *base;
    TRGM_Type *trgm;
    uint16_t trigger_input, trigger_output;
    uint8_t trigger, channel_u, channel_v;
} motor_adc_config_t;

static const motor_adc_config_t s_motor_adc[MOTOR_AXIS_CAPACITY] = {
    { PMSM_BLDC_ADC_BASE_MOTOR0, PMSM_BLDCPWM_TRGM_MOTOR0,
      PMSM_MOTOR0_PWM_TRG_ADC, PMSM_BLDC_TRG_ADC_MOTOR0,
      PMSM_BLDC_ADC_TRG_MOTOR0, PMSM_BLDC_ADC_CHAN_MOTOR0_U, PMSM_BLDC_ADC_CHAN_MOTOR0_V },
    { PMSM_BLDC_ADC_BASE_MOTOR1, PMSM_BLDCPWM_TRGM_MOTOR1,
      PMSM_MOTOR1_PWM_TRG_ADC, PMSM_BLDC_TRG_ADC_MOTOR1,
      PMSM_BLDC_ADC_TRG_MOTOR1, PMSM_BLDC_ADC_CHAN_MOTOR1_U, PMSM_BLDC_ADC_CHAN_MOTOR1_V },
    { PMSM_BLDC_ADC_BASE_MOTOR2, PMSM_BLDCPWM_TRGM_MOTOR2,
      PMSM_MOTOR2_PWM_TRG_ADC, PMSM_BLDC_TRG_ADC_MOTOR2,
      PMSM_BLDC_ADC_TRG_MOTOR2, PMSM_BLDC_ADC_CHAN_MOTOR2_U, PMSM_BLDC_ADC_CHAN_MOTOR2_V },
    { PMSM_BLDC_ADC_BASE_MOTOR3, PMSM_BLDCPWM_TRGM_MOTOR3,
      PMSM_MOTOR3_PWM_TRG_ADC, PMSM_BLDC_TRG_ADC_MOTOR3,
      PMSM_BLDC_ADC_TRG_MOTOR3, PMSM_BLDC_ADC_CHAN_MOTOR3_U, PMSM_BLDC_ADC_CHAN_MOTOR3_V },
};

void init_adc_pins(motor_id_t motor_id)
{
    if (motor_id == MOTOR_ID_0)
    {
        HPM_IOC->PAD[MOTOR0_ADC_U_PAD].FUNC_CTL = IOC_PAD_FUNC_CTL_ANALOG_MASK;
        HPM_IOC->PAD[MOTOR0_ADC_V_PAD].FUNC_CTL = IOC_PAD_FUNC_CTL_ANALOG_MASK;
    }else if(motor_id == MOTOR_ID_1){
       /* Motor1: ADC_U PF13(ADC1 CH4), ADC_V PF14(ADC1 CH6) */
      HPM_IOC->PAD[MOTOR1_ADC_U_PAD].FUNC_CTL = IOC_PAD_FUNC_CTL_ANALOG_MASK;
      HPM_IOC->PAD[MOTOR1_ADC_V_PAD].FUNC_CTL = IOC_PAD_FUNC_CTL_ANALOG_MASK;

    }else if(motor_id == MOTOR_ID_2){
      /* Motor2: ADC_U PF26(ADC2 CH1), ADC_V PF20(ADC2 CH3) */
      HPM_IOC->PAD[MOTOR2_ADC_U_PAD].FUNC_CTL = IOC_PAD_FUNC_CTL_ANALOG_MASK;
      HPM_IOC->PAD[MOTOR2_ADC_V_PAD].FUNC_CTL = IOC_PAD_FUNC_CTL_ANALOG_MASK;
    }else if(motor_id == MOTOR_ID_3){
      /* Motor3: ADC0 PF10(CH1), PF2(CH11) 鈥?妯℃嫙杈撳叆 */
      HPM_IOC->PAD[MOTOR3_ADC_U_PAD].FUNC_CTL = IOC_PAD_FUNC_CTL_ANALOG_MASK;
      HPM_IOC->PAD[MOTOR3_ADC_V_PAD].FUNC_CTL = IOC_PAD_FUNC_CTL_ANALOG_MASK;
    }
}

/* Common ADC module ownership: initialize each physical block and its DMA
 * destination once, independently of current-feedback selection. Board health
 * owns ADC2 CH11 / ADC0 CH6 and software-triggered queues 2B / 3B. Current
 * acquisition owns only its phase channels and A queues. Never reset a shared
 * block when adding the second client. No ADC IRQ is needed for board health. */
static void adc_module_init(uint32_t axis)
{
    static bool initialized[MOTOR_AXIS_CAPACITY];
    adc_type *const adc[MOTOR_AXIS_CAPACITY] = {&hpm_adc_u_motor0, &hpm_adc_u_motor1,
                            &hpm_adc_u_motor2, &hpm_adc_u_motor3};
    if (initialized[axis]) return;
    adc_config_t cfg;
    cfg.module = PMSM_BLDC_ADC_MODE;
    hpm_adc_init_default_config(&cfg);
    cfg.adc_base.adc16 = adc[axis]->adc_base.adc16;
    board_init_adc_clock(cfg.adc_base.adc16, true);
    cfg.config.adc16.res = adc16_res_16_bits;
    cfg.config.adc16.conv_mode = adc16_conv_mode_preemption;
    cfg.config.adc16.adc_clk_div = adc16_clock_divider_4;
    cfg.config.adc16.sel_sync_ahb = false;
    cfg.config.adc16.adc_ahb_en = true;
    hpm_adc_init(&cfg);
    hpm_adc_init_pmt_dma(adc[axis], core_local_mem_to_sys_address(
        BOARD_RUNNING_CORE, (uint32_t)adc_buff[axis]));
    initialized[axis] = true;
}






static volatile bool board_health_adc_ready;

static void board_health_adc_configure(ADC16_Type *base, uint8_t channel, uint8_t trigger)
{
    adc16_channel_config_t channel_cfg;
    adc16_pmt_config_t trigger_cfg = {0};
    adc16_get_channel_default_config(&channel_cfg);
    channel_cfg.ch = channel;
    channel_cfg.sample_cycle = PMSM_BLDC_ADC_HEALTH_SAMPLE_CYCLES;
    (void)adc16_init_channel(base, &channel_cfg);
    trigger_cfg.trig_ch = trigger;
    trigger_cfg.trig_len = 1U;
    trigger_cfg.adc_ch[0] = channel;
    (void)adc16_set_pmt_config(base, &trigger_cfg);
    (void)adc16_enable_pmt_queue(base, trigger);
}

void board_health_adc_init(void)
{
#if FEATURE_BOARD_HEALTH_ACQUISITION
    /* Must run after setup_all_motors() because board init configures PF19. */
    adc_module_init(MOTOR_ID_2);
    HPM_IOC->PAD[BOARD_VBUS_ADC_PAD].FUNC_CTL = IOC_PAD_FUNC_CTL_ANALOG_MASK;
    board_health_adc_configure(BOARD_VBUS_ADC_BASE, BOARD_VBUS_ADC_CHANNEL,
                               BOARD_VBUS_ADC_TRIGGER);
#if FEATURE_BOARD_TEMP_ACQUISITION
    adc_module_init(MOTOR_ID_3);
    HPM_IOC->PAD[BOARD_TEMP_ADC_PAD].FUNC_CTL = IOC_PAD_FUNC_CTL_ANALOG_MASK;
    board_health_adc_configure(BOARD_TEMP_ADC_BASE, BOARD_TEMP_ADC_CHANNEL,
                               BOARD_TEMP_ADC_TRIGGER);
#endif
    /* Publish only after module, DMA and both owned queues are configured.
     * The control IRQ can already be running during startup. */
    __asm volatile("fence rw,rw" ::: "memory");
    board_health_adc_ready = true;
#endif
}

void board_health_adc_sample_10ms(void)
{
#if FEATURE_BOARD_HEALTH_ACQUISITION && defined(CORE1_BUILD)
    if (!board_health_adc_ready) return;
    static uint8_t primed;
    motor_ipc_shared_t *shm = motor_ipc_shm_get();
    /* Read the result from the previous 10 ms software trigger. */
    if (primed != 0U) {
        shm->board_vbus_adc_raw = MCL_GET_ADC_12BIT_VALID_DATA(
            adc_buff[MOTOR_ID_2][BOARD_VBUS_ADC_TRIGGER * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS]);
#if FEATURE_BOARD_TEMP_ACQUISITION
        shm->board_temp_adc_raw = MCL_GET_ADC_12BIT_VALID_DATA(
            adc_buff[MOTOR_ID_3][BOARD_TEMP_ADC_TRIGGER * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS]);
#else
        /* Temperature monitor is disabled; retain a neutral diagnostic
         * value so it cannot be mistaken for an ADC conversion. */
        shm->board_temp_adc_raw = MOTOR_HEALTH_TEMP_DISABLED_RAW;
#endif
        shm->board_health_sample_ms = shm->adc_1ms_tick;
        MOTOR_IPC_MEM_BARRIER();
        shm->board_health_sequence++;
        shm->board_health_valid = 1U;
        MOTOR_IPC_MEM_BARRIER();
    }
    (void)adc16_trigger_pmt_by_sw(BOARD_VBUS_ADC_BASE, BOARD_VBUS_ADC_TRIGGER);
#if FEATURE_BOARD_TEMP_ACQUISITION
    (void)adc16_trigger_pmt_by_sw(BOARD_TEMP_ADC_BASE, BOARD_TEMP_ADC_TRIGGER);
#endif
    primed = 1U;
#endif
}

/* Same ADC control source as V1.0: motor0 / ADC3 processes all four axes.
 * The other three ADCs continue sampling into DMA without interrupts.
 * All-SDM boards use PWM or SDM-ready control, never a dummy ADC tick. */
#if !MOTOR_CONTROL_TICK_USES_PWM
SDK_DECLARE_EXT_ISR_M(PMSM_BLDC_ADC_IRQn_MOTOR0, isr_adc_motor0)
void isr_adc_motor0(void)
{
    uint32_t status;

    status = hpm_adc_get_status_flags(&hpm_adc_u_motor0);
    if ((status & PMSM_BLDC_ADC_TRIG_FLAG) != 0) {
        hpm_adc_clear_status_flags(&hpm_adc_u_motor0, PMSM_BLDC_ADC_TRIG_FLAG);
        motor_control_tick();
    }
}
#endif

void init_trigger_cfg(ADC16_Type *ptr,uint8_t trig_ch, uint8_t channel_u,uint8_t channel_v)
{
    /* Only the final V conversion may interrupt. In particular, inten[0]
     * must not inherit stack contents and fire before the U/V pair is ready. */
    adc_pmt_config_t pmt_cfg = {0};

    pmt_cfg.module = PMSM_BLDC_ADC_MODE;
#if PMSM_BLDC_ADC_MODE == ADCX_MODULE_ADC12
    pmt_cfg.config.adc12.trig_ch   = trig_ch;
    pmt_cfg.config.adc12.trig_len  = BOARD_BLDC_ADC_PREEMPT_TRIG_LEN;
    pmt_cfg.config.adc12.inten[0] = inten;
#else
    pmt_cfg.config.adc16.trig_ch   = trig_ch;
    pmt_cfg.config.adc16.trig_len  = PMSM_BLDC_ADC_TRIG_LEN;
#if !MOTOR_CONTROL_TICK_USES_PWM
    pmt_cfg.config.adc16.inten[1] = (ptr == PMSM_BLDC_ADC_BASE_MOTOR0);
#endif
#endif
#if PMSM_BLDC_ADC_MODE == ADCX_MODULE_ADC12
    pmt_cfg.config.adc12.adc_ch[0] = BOARD_BLDC_ADC_CH_V;
    pmt_cfg.adc_base.adc12 = BOARD_BLDC_ADC_V_BASE;
#else
    pmt_cfg.config.adc16.adc_ch[1] = channel_v;
#endif
#if PMSM_BLDC_ADC_MODE == ADCX_MODULE_ADC12
    pmt_cfg.config.adc12.adc_ch[0] = BOARD_BLDC_ADC_CH_U;
    pmt_cfg.adc_base.adc12 = BOARD_BLDC_ADC_U_BASE;
#else
    pmt_cfg.config.adc16.adc_ch[0] = channel_u;
    pmt_cfg.adc_base.adc16 = ptr;
#endif
    hpm_adc_set_preempt_config(&pmt_cfg);
}

void init_trigger_mux(TRGM_Type * ptr,uint16_t input,uint16_t output)
{
    trgm_output_t trgm_output_cfg;

    trgm_output_cfg.invert = false;
    trgm_output_cfg.type   = trgm_output_same_as_input;
    trgm_output_cfg.input  = input;
    trgm_output_config(ptr, output, &trgm_output_cfg);
}

static hpm_mcl_stat_t adc_init_axis(uint32_t axis)
{
    if (axis >= MOTOR_AXIS_COUNT) return mcl_fail;
    if (motor_current_uses_sdm(axis)) return mcl_success;
    const motor_adc_config_t *cfg = &s_motor_adc[axis];
    adc_module_init(axis);
    adc_channel_config_t ch_cfg;
    ch_cfg.module = PMSM_BLDC_ADC_MODE;
    hpm_adc_init_channel_default_config(&ch_cfg);
    ch_cfg.config.adc16_ch.sample_cycle = PMSM_BLDC_ADC_CURRENT_SAMPLE_CYCLES;
    ch_cfg.adc_base.adc16 = cfg->base;
    ch_cfg.config.adc16_ch.ch = cfg->channel_u;
    hpm_adc_channel_init(&ch_cfg);
    ch_cfg.adc_base.adc16 = cfg->base;
    ch_cfg.config.adc16_ch.ch = cfg->channel_v;
    hpm_adc_channel_init(&ch_cfg);
    init_trigger_mux(cfg->trgm, cfg->trigger_input, cfg->trigger_output);
    init_trigger_cfg(cfg->base, cfg->trigger, cfg->channel_u, cfg->channel_v);
    adc16_enable_pmt_queue(cfg->base, cfg->trigger);
#if defined(HW_CURRENT_FOC_ENABLE)
    if (axis == 0U) adc16_enable_motor(cfg->base);
#endif
    return mcl_success;
}

/* Keep the four MCL callbacks specialized to constant DMA indices. This
 * shares source without adding a runtime configuration lookup to FOC. */
static inline __attribute__((always_inline)) hpm_mcl_stat_t adc_value_get_axis(
    uint32_t axis, uint32_t trigger, uint32_t midpoint_u, uint32_t midpoint_v,
    mcl_analog_chn_t chn, int32_t *value)
{
    switch (chn) {
    case analog_a_current:
        *value = MCL_GET_ADC_12BIT_VALID_DATA(adc_buff[axis][trigger * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS]) - midpoint_u;
        break;
    case analog_b_current:
        *value = MCL_GET_ADC_12BIT_VALID_DATA(adc_buff[axis][trigger * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS + 1U]) - midpoint_v;
        break;
    default:
        return mcl_fail;
    }
    return mcl_success;
}

hpm_mcl_stat_t adc_init_motor0(void) { return adc_init_axis(0U); }

hpm_mcl_stat_t adc_value_get_motor0(mcl_analog_chn_t chn, int32_t *value)
{
    return adc_value_get_axis(0U, PMSM_BLDC_ADC_TRG_MOTOR0,
        adc_u_midpoint_motor0, adc_v_midpoint_motor0, chn, value);
}

void motor_adc_midpoint_motor0(void)
{
    uint32_t adc_u_sum = 0;
    uint32_t adc_v_sum = 0;
    uint32_t times = 0;

    do {
        adc_u_sum += MCL_GET_ADC_12BIT_VALID_DATA(adc_buff[MOTOR_ID_0][PMSM_BLDC_ADC_TRG_MOTOR0 * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS]);
        adc_v_sum += MCL_GET_ADC_12BIT_VALID_DATA(adc_buff[MOTOR_ID_0][PMSM_BLDC_ADC_TRG_MOTOR0 * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS + 1]);
        times++;
        board_delay_ms(PMSM_BLDC_ADC_ZERO_SAMPLE_INTERVAL_MS);
        if (times >= PMSM_BLDC_ADC_ZERO_SAMPLE_COUNT) {
            break;
        }
    } while (1);
    adc_u_midpoint_motor0 = adc_u_sum / PMSM_BLDC_ADC_ZERO_SAMPLE_COUNT;
    adc_v_midpoint_motor0 = adc_v_sum / PMSM_BLDC_ADC_ZERO_SAMPLE_COUNT;
}

void adc_isr_enable(void)
{
    /* Mask all four IRQs first. All-SDM must not touch unclocked current ADCs. */
    intc_m_disable_irq(PMSM_BLDC_ADC_IRQn_MOTOR0);
    intc_m_disable_irq(PMSM_BLDC_ADC_IRQn_MOTOR1);
    intc_m_disable_irq(PMSM_BLDC_ADC_IRQn_MOTOR2);
    intc_m_disable_irq(PMSM_BLDC_ADC_IRQn_MOTOR3);
#if !MOTOR_CONTROL_TICK_USES_PWM
    /* V1.0: motor1/2/3 are DMA-only; only motor0 / ADC3 drives the FOC ISR. */
    hpm_adc_disable_interrupts(&hpm_adc_u_motor0, PMSM_BLDC_ADC_TRIG_FLAG);
    hpm_adc_disable_interrupts(&hpm_adc_u_motor1, PMSM_BLDC_ADC_TRIG_FLAG);
    hpm_adc_disable_interrupts(&hpm_adc_u_motor2, PMSM_BLDC_ADC_TRIG_FLAG);
    hpm_adc_disable_interrupts(&hpm_adc_u_motor3, PMSM_BLDC_ADC_TRIG_FLAG);
    hpm_adc_clear_status_flags(&hpm_adc_u_motor0, PMSM_BLDC_ADC_TRIG_FLAG);
    hpm_adc_clear_status_flags(&hpm_adc_u_motor1, PMSM_BLDC_ADC_TRIG_FLAG);
    hpm_adc_clear_status_flags(&hpm_adc_u_motor2, PMSM_BLDC_ADC_TRIG_FLAG);
    hpm_adc_clear_status_flags(&hpm_adc_u_motor3, PMSM_BLDC_ADC_TRIG_FLAG);
    hpm_adc_enable_interrupts(&hpm_adc_u_motor0, PMSM_BLDC_ADC_TRIG_FLAG);
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
    intc_m_enable_irq_with_priority(PMSM_BLDC_ADC_IRQn_MOTOR0, 3);
#else
    intc_m_enable_irq_with_priority(PMSM_BLDC_ADC_IRQn_MOTOR0, 1);
#endif
#endif
}



////////////////////////////////////////////////////////////////////////////////////
hpm_mcl_stat_t adc_init_motor1(void) { return adc_init_axis(1U); }

hpm_mcl_stat_t adc_value_get_motor1(mcl_analog_chn_t chn, int32_t *value)
{
    return adc_value_get_axis(1U, PMSM_BLDC_ADC_TRG_MOTOR1,
        adc_u_midpoint_motor1, adc_v_midpoint_motor1, chn, value);
}

void motor_adc_midpoint_motor1(void)
{
    uint32_t adc_u_sum = 0;
    uint32_t adc_v_sum = 0;
    uint32_t times = 0;

    do {
        adc_u_sum += MCL_GET_ADC_12BIT_VALID_DATA(adc_buff[MOTOR_ID_1][PMSM_BLDC_ADC_TRG_MOTOR1 * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS]);
        adc_v_sum += MCL_GET_ADC_12BIT_VALID_DATA(adc_buff[MOTOR_ID_1][PMSM_BLDC_ADC_TRG_MOTOR1 * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS + 1]);
        times++;
        board_delay_ms(PMSM_BLDC_ADC_ZERO_SAMPLE_INTERVAL_MS);
        if (times >= PMSM_BLDC_ADC_ZERO_SAMPLE_COUNT) {
            break;
        }
    } while (1);
    adc_u_midpoint_motor1 = adc_u_sum / PMSM_BLDC_ADC_ZERO_SAMPLE_COUNT;
    adc_v_midpoint_motor1 = adc_v_sum / PMSM_BLDC_ADC_ZERO_SAMPLE_COUNT;
}

////////////////////////////////////////////////////////////////////////////////////
hpm_mcl_stat_t adc_init_motor2(void) { return adc_init_axis(2U); }

hpm_mcl_stat_t adc_value_get_motor2(mcl_analog_chn_t chn, int32_t *value)
{
    return adc_value_get_axis(2U, PMSM_BLDC_ADC_TRG_MOTOR2,
        adc_u_midpoint_motor2, adc_v_midpoint_motor2, chn, value);
}

void motor_adc_midpoint_motor2(void)
{
    uint32_t adc_u_sum = 0;
    uint32_t adc_v_sum = 0;
    uint32_t times = 0;

    do {
        adc_u_sum += MCL_GET_ADC_12BIT_VALID_DATA(adc_buff[MOTOR_ID_2][PMSM_BLDC_ADC_TRG_MOTOR2 * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS]);
        adc_v_sum += MCL_GET_ADC_12BIT_VALID_DATA(adc_buff[MOTOR_ID_2][PMSM_BLDC_ADC_TRG_MOTOR2 * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS + 1]);
        times++;
        board_delay_ms(PMSM_BLDC_ADC_ZERO_SAMPLE_INTERVAL_MS);
        if (times >= PMSM_BLDC_ADC_ZERO_SAMPLE_COUNT) {
            break;
        }
    } while (1);
    adc_u_midpoint_motor2 = adc_u_sum / PMSM_BLDC_ADC_ZERO_SAMPLE_COUNT;
    adc_v_midpoint_motor2 = adc_v_sum / PMSM_BLDC_ADC_ZERO_SAMPLE_COUNT;
}

////////////////////////////////////////////////////////////////////////////////////
hpm_mcl_stat_t adc_init_motor3(void) { return adc_init_axis(3U); }

hpm_mcl_stat_t adc_value_get_motor3(mcl_analog_chn_t chn, int32_t *value)
{
    return adc_value_get_axis(3U, PMSM_BLDC_ADC_TRG_MOTOR3,
        adc_u_midpoint_motor3, adc_v_midpoint_motor3, chn, value);
}

void motor_adc_midpoint_motor3(void)
{
    uint32_t adc_u_sum = 0;
    uint32_t adc_v_sum = 0;
    uint32_t times = 0;

    do {
        adc_u_sum += MCL_GET_ADC_12BIT_VALID_DATA(adc_buff[MOTOR_ID_3][PMSM_BLDC_ADC_TRG_MOTOR3 * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS]);
        adc_v_sum += MCL_GET_ADC_12BIT_VALID_DATA(adc_buff[MOTOR_ID_3][PMSM_BLDC_ADC_TRG_MOTOR3 * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS + 1]);
        times++;
        board_delay_ms(PMSM_BLDC_ADC_ZERO_SAMPLE_INTERVAL_MS);
        if (times >= PMSM_BLDC_ADC_ZERO_SAMPLE_COUNT) {
            break;
        }
    } while (1);
    adc_u_midpoint_motor3 = adc_u_sum / PMSM_BLDC_ADC_ZERO_SAMPLE_COUNT;
    adc_v_midpoint_motor3 = adc_v_sum / PMSM_BLDC_ADC_ZERO_SAMPLE_COUNT;
}
