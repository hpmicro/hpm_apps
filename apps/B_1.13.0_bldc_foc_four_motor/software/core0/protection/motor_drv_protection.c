#include "motor_drv_protection.h"
#include "protection_config.h"
#include "board.h"
#include "motor_hardware_config.h"
#include "hpm_gptmr_drv.h"
#include "hpm_gpio_drv.h"
#include "hpm_ioc_regs.h"
#include "hpm_interrupt.h"
#include "hpm_plb_drv.h"
#include "hpm_trgm_drv.h"
#include "hpm_pwmv2_drv.h"
#include "motor_ipc_shm.h"
#include <stdio.h>
#if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
#include "diag_log.h"
#endif

/* PWMv2 has no input deglitch filter. PLB Type-B qualifies comparator LOW
 * for OCP_PLB_QUALIFY_US microseconds before PWM sync FAULT, entirely in HW. */
#define OCP_SW_QUALIFY_MS     (2U)
#define OCP_BOOT_IDLE_MS (20U)
#define OCP_BOOT_WAIT_MS (80U)

#if FEATURE_PROTECTION_STAGE1
#define OCP_PAD_ENTRY(pad, mux, pin, input) pad,
#define OCP_MUX_ENTRY(pad, mux, pin, input) mux,
#define OCP_PIN_ENTRY(pad, mux, pin, input) pin,
#define OCP_INPUT_ENTRY(pad, mux, pin, input) input,
static const uint16_t s_ocp_pad[OCP_INPUT_COUNT] = { BOARD_OCP_INPUTS(OCP_PAD_ENTRY) };
static const uint32_t s_ocp_trgm_func[OCP_INPUT_COUNT] = { BOARD_OCP_INPUTS(OCP_MUX_ENTRY) };
static const uint8_t s_ocp_gpio_pin[OCP_INPUT_COUNT] = { BOARD_OCP_INPUTS(OCP_PIN_ENTRY) };
static const uint16_t s_ocp_trgm_input[OCP_INPUT_COUNT] = { BOARD_OCP_INPUTS(OCP_INPUT_ENTRY) };
#undef OCP_PAD_ENTRY
#undef OCP_MUX_ENTRY
#undef OCP_PIN_ENTRY
#undef OCP_INPUT_ENTRY
/* Logical axis -> U/V/VBUS entries in the hardware table. */
static const uint8_t s_ocp_axis_pad_index[MOTOR_AXIS_CAPACITY][OCP_INPUTS_PER_AXIS] = {
    {MOTOR0_OCP_U_INPUT, MOTOR0_OCP_V_INPUT, MOTOR0_OCP_VBUS_INPUT},
    {MOTOR1_OCP_U_INPUT, MOTOR1_OCP_V_INPUT, MOTOR1_OCP_VBUS_INPUT},
    {MOTOR2_OCP_U_INPUT, MOTOR2_OCP_V_INPUT, MOTOR2_OCP_VBUS_INPUT},
    {MOTOR3_OCP_U_INPUT, MOTOR3_OCP_V_INPUT, MOTOR3_OCP_VBUS_INPUT},
 };
static const uint32_t s_ocp_axis_pwm_output[MOTOR_AXIS_CAPACITY][OCP_INPUTS_PER_AXIS] = {
    {MOTOR0_OCP_U_PWM_TRGM_OUTPUT, MOTOR0_OCP_V_PWM_TRGM_OUTPUT, MOTOR0_OCP_VBUS_PWM_TRGM_OUTPUT},
    {MOTOR1_OCP_U_PWM_TRGM_OUTPUT, MOTOR1_OCP_V_PWM_TRGM_OUTPUT, MOTOR1_OCP_VBUS_PWM_TRGM_OUTPUT},
    {MOTOR2_OCP_U_PWM_TRGM_OUTPUT, MOTOR2_OCP_V_PWM_TRGM_OUTPUT, MOTOR2_OCP_VBUS_PWM_TRGM_OUTPUT},
    {MOTOR3_OCP_U_PWM_TRGM_OUTPUT, MOTOR3_OCP_V_PWM_TRGM_OUTPUT, MOTOR3_OCP_VBUS_PWM_TRGM_OUTPUT},
};
static PWMV2_Type *const s_pwm[MOTOR_AXIS_CAPACITY] = {MOTOR0_BLDC_PWM, MOTOR1_BLDC_PWM, MOTOR2_BLDC_PWM, MOTOR3_BLDC_PWM};
/* Fixed debugger layout: four immediate fault snapshots, four after the
 * arming wait, then raw TRGM input-register snapshots. Not active-axis count. */
enum {
    OCP_INIT_DIAG_IMMEDIATE_BASE = 0U,
    OCP_INIT_DIAG_AFTER_WAIT_BASE = 4U,
    OCP_INIT_DIAG_TRGM_WORD3 = 8U,
    OCP_INIT_DIAG_TRGM_WORD5 = 9U,
    OCP_INIT_DIAG_CAPACITY = 16U
};
#define OCP_INIT_DIAG_ARM_WAIT_MS 6U
ATTR_PLACE_AT_NONCACHEABLE_BSS volatile uint32_t g_protect_init_diag[OCP_INIT_DIAG_CAPACITY];
void motor_protection_log_pwm_state(void)
{
    printf("[PROTECT-CFG] hw=%u ref_mV=%lu filter_us=%lu adc_guard=0\r\n",
           (unsigned)FEATURE_OCP_PWM_FAULT, (unsigned long)(OCP_REFERENCE_V * 1000.0f + 0.5f),
           (unsigned long)OCP_PLB_QUALIFY_US);
    for (uint32_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++) {
        if (!pwmv2_get_fault_irq_status(s_pwm[axis])) continue;
        printf("[FAIL] M%lu boot: hardware PWM FAULT already latched\r\n", (unsigned long)axis);
        printf("[PWM-STATE] phase=boot axis=%lu fault=0x%lX force=0x%lX glb=0x%lX irq=0x%lX\r\n",
               (unsigned long)axis, (unsigned long)pwmv2_get_fault_irq_status(s_pwm[axis]),
               (unsigned long)PWMV2_GLB_CTRL_SW_FORCE_GET(s_pwm[axis]->GLB_CTRL),
               (unsigned long)s_pwm[axis]->GLB_CTRL, (unsigned long)s_pwm[axis]->IRQ_STS);
    }
}
/* PE order is M1, M0, M2, M3; these are the VBUS pin bit positions. */
static const uint8_t s_ocp_vbus_pad_bit[MOTOR_AXIS_CAPACITY] = {MOTOR0_OCP_VBUS_INPUT, MOTOR1_OCP_VBUS_INPUT, MOTOR2_OCP_VBUS_INPUT, MOTOR3_OCP_VBUS_INPUT};
/* Motor order is M0,M1,M2,M3; PE order on the board is M1,M0,M2,M3. */
static uint8_t s_uv_fault_armed[MOTOR_AXIS_CAPACITY];
static uint8_t s_vbus_fault_armed[MOTOR_AXIS_CAPACITY];
#if !MOTOR_PROTECTION_BEFORE_ALIGNMENT || !FEATURE_OCP_PWM_FAULT
static uint8_t s_motor_enabled_prev[MOTOR_AXIS_CAPACITY];
#endif
#if !MOTOR_PROTECTION_BEFORE_ALIGNMENT && FEATURE_OCP_PWM_FAULT
static uint32_t s_motor_enable_ms[MOTOR_AXIS_CAPACITY];
#endif

/* SDK PLB stable-low filter: raw high is idle; a continuous raw low makes
 * PLB OUT0 low after threshold_cycles. No ISR or software sampling is used. */
static void ocp_plb_stable_low_config(uint8_t channel, uint8_t input_source,
                                      uint32_t pwm_fault_output,
                                      uint32_t threshold_cycles)
{
    trgm_output_t route = {
        .invert = false,
        .type = trgm_output_same_as_input,
        .input = input_source,
    };
    uint32_t plb_in = PLB_SOC_TYPEB_TRGM_INPUT0 + ((uint32_t)channel * 4U);
    uint32_t plb_out = PLB_SOC_TYPEB_TRGM_OUTPUT0 + ((uint32_t)channel * 4U);

    trgm_output_config(HPM_TRGM0, plb_in, &route);
    route.input = (uint8_t)plb_out;
    trgm_output_config(HPM_TRGM0, plb_in + 1U, &route);
    route.input = HPM_TRGM0_INPUT_SRC_VSS;
    trgm_output_config(HPM_TRGM0, plb_in + 2U, &route);
    trgm_output_config(HPM_TRGM0, plb_in + 3U, &route);

    for (uint8_t slice = 0U; slice < 16U; slice++) {
        plb_type_b_set_lut(HPM_PLB, (plb_chn_t)channel,
                           (plb_type_b_lut_slice_t)slice, plb_slice_opt_keep);
    }
    plb_type_b_set_lut(HPM_PLB, (plb_chn_t)channel, plb_type_b_slice_1, plb_slice_opt_get_cmp1_val);
    plb_type_b_set_lut(HPM_PLB, (plb_chn_t)channel, plb_type_b_slice_2, plb_slice_opt_add_one);
    plb_type_b_set_lut(HPM_PLB, (plb_chn_t)channel, plb_type_b_slice_3, plb_slice_opt_get_cmp1_val);
    plb_type_b_set_cmp_mode(HPM_PLB, (plb_chn_t)channel, plb_type_b_cmp0, plb_cmp_mode_lt);
    plb_type_b_set_cmp_val(HPM_PLB, (plb_chn_t)channel, plb_type_b_cmp0, threshold_cycles);
    plb_type_b_set_cmp_val(HPM_PLB, (plb_chn_t)channel, plb_type_b_cmp1, 0U);
    plb_type_b_inject_by_sw(HPM_PLB, (plb_chn_t)channel, threshold_cycles);

    /* Filtered low becomes the high-true PWM sync FAULT request. */
    route.invert = true;
    route.type = trgm_output_same_as_input;
    route.input = (uint8_t)plb_out;
    trgm_output_config(HPM_TRGM0, pwm_fault_output, &route);
}

static void ocp_plb_axis_fault_config(uint8_t axis, uint32_t threshold_cycles)
{
    trgm_output_t route = {.invert = false, .type = trgm_output_same_as_input};
    uint32_t typea_in = PLB_SOC_TYPEA_TRGM_INPUT0 + ((uint32_t)axis * 4U);
    uint8_t typea_out = (uint8_t)(PLB_SOC_TYPEA_TRGM_OUTPUT0 + ((uint32_t)axis * 4U));

    /* OUT0 = U_idle AND V_idle AND VBUS_idle. Any low is an axis fault. */
    for (uint8_t input = 0U; input < OCP_INPUTS_PER_AXIS; input++) {
        route.input = (uint8_t)(s_ocp_trgm_input[s_ocp_axis_pad_index[axis][input]]);
        trgm_output_config(HPM_TRGM0, typea_in + input, &route);
    }
    route.input = HPM_TRGM0_INPUT_SRC_VSS;
    trgm_output_config(HPM_TRGM0, typea_in + 3U, &route);
    {
        /* PLB truth bit index is the binary input combination. Bits 7 and
         * 15 mean inputs 0/1/2 high regardless of input 3. Fixed truth table. */
        plb_type_a_truth_t truth = {.val = (1U << 7U) | (1U << 15U)};
        plb_type_a_set_lut(HPM_PLB, (plb_chn_t)axis, plb_type_a_table0, &truth);
    }
    for (uint8_t pwm_input = 0U; pwm_input < OCP_INPUTS_PER_AXIS; pwm_input++) {
        ocp_plb_stable_low_config(axis, typea_out,
                                  s_ocp_axis_pwm_output[axis][pwm_input], threshold_cycles);
    }
}

#if !FEATURE_OCP_PWM_FAULT
static void ocp_capture_begin(motor_ipc_shared_t *s, uint32_t now_ms)
{
    s->ocp_capture_state = 1U;
    s->ocp_capture_start_ms = now_ms;
    s->ocp_capture_end_ms = 0U;
    s->ocp_capture_first_edge_ms = 0U;
    s->ocp_capture_last_edge_ms = 0U;
    s->ocp_capture_sample_count = 0U;
    s->ocp_gpio_irq_count = 0U;
    s->ocp_gpio_irq_mask = 0U;
    for (uint32_t i = 0; i < OCP_INPUT_COUNT; i++) {
        s->ocp_capture_low_samples[i] = 0U;
        s->ocp_capture_edge_count[i] = 0U;
    }
}
#endif

static void ocp_fault_set_axis(uint32_t motor, bool uv_enable, bool vbus_enable)
{
    PWMV2_Type *pwm = s_pwm[motor];
    for (uint32_t ch = 0; ch < OCP_PWM_CHANNELS_PER_AXIS; ch++) {
        /* The PLB input is the combined U/V/VBUS fault.  Therefore every
         * PWM output is protected by the same hardware-qualified request. */
        bool enable = (ch < OCP_UV_PWM_CHANNEL_COUNT) ? uv_enable : vbus_enable;
        if (enable) {
            pwmv2_set_fault_mode(pwm, (pwm_channel_t)ch, pwm_fault_output_high_z);
            pwmv2_set_fault_recovery_time(pwm, (pwm_channel_t)ch, pwm_fault_recovery_on_fault_clear);
            pwmv2_clear_fault_event(pwm, (pwm_channel_t)ch);
            pwmv2_enable_sync_fault(pwm, (pwm_channel_t)ch);
        } else {
            pwmv2_disable_sync_fault(pwm, (pwm_channel_t)ch);
            pwmv2_clear_fault_event(pwm, (pwm_channel_t)ch);
        }
    }
    pwmv2_clear_fault_irq_status(pwm, MOTOR_PWM_ALL_OUTPUT_MASK);
}

/* A falling edge is the diagnostic representation of the active-low OCP
 * output. It records one event without the interrupt storm caused by a
 * persistent low-level fault. PWM FAULT remains disconnected in this stage. */
SDK_DECLARE_EXT_ISR_M(BOARD_OCP_GPIO_IRQ, motor_ocp_gpio_isr)
void motor_ocp_gpio_isr(void)
{
    uint32_t flags = gpio_get_port_interrupt_flags(BOARD_OCP_GPIO, BOARD_OCP_GPIO_PORT);
    uint32_t ocp_flags = 0U, clear_flags = 0U;
    for (uint32_t input = 0U; input < OCP_INPUT_COUNT; input++) {
        uint32_t pin_mask = 1U << s_ocp_gpio_pin[input];
        if (flags & pin_mask) {
            ocp_flags |= 1U << input;
            clear_flags |= pin_mask;
        }
    }
    if (ocp_flags != 0U) {
        gpio_clear_port_interrupt_flags_with_mask(BOARD_OCP_GPIO, BOARD_OCP_GPIO_PORT,
                                                  clear_flags);
        motor_ipc_shared_t *s = motor_ipc_shm_get();
        bool any_motor_enabled = false;
        for (uint32_t motor = 0; motor < MOTOR_AXIS_COUNT; motor++) {
            if (s->motor_enable[motor] != 0U) {
                any_motor_enabled = true;
                break;
            }
        }
        /* Comparator/reference settling at boot is not a motor OCP event. */
        if (!any_motor_enabled) return;
        uint32_t now_ms = s->adc_1ms_tick;
        s->ocp_gpio_irq_mask |= ocp_flags;
        s->ocp_gpio_irq_count++;
        if (s->ocp_capture_first_edge_ms == 0U) {
            s->ocp_capture_first_edge_ms = now_ms;
        }
        if (s->ocp_capture_state == 1U) {
            s->ocp_capture_last_edge_ms = now_ms;
            for (uint32_t i = 0; i < OCP_INPUT_COUNT; i++) {
                if ((ocp_flags & (1U << i)) != 0U) s->ocp_capture_edge_count[i]++;
            }
        }
        MOTOR_IPC_MEM_BARRIER();
    }
}

void motor_protection_stage1_init(void)
{
#if FEATURE_OCP_PWM_FAULT && MOTOR_PROTECTION_BEFORE_ALIGNMENT
    /* Boot only: Core1 has programmed PWM and is blocked on stage1_ready.
     * Keep bridges forced OFF while reference/pinmux/PLB are being changed.
     * Old routing/latches can survive a debugger reset; never configure a
     * live FAULT path piecemeal and mistake its transient for motor OCP. */
    for (uint32_t motor = 0U; motor < MOTOR_AXIS_COUNT; motor++) {
        if ((PWMV2_GLB_CTRL_SW_FORCE_GET(s_pwm[motor]->GLB_CTRL) & MOTOR_PWM_ALL_OUTPUT_MASK) != MOTOR_PWM_ALL_OUTPUT_MASK) {
            printf("[PROTECT-INIT] refused: PWM%lu not forced off\r\n", (unsigned long)motor);
            return;
        }
    }
    for (uint32_t motor = 0U; motor < MOTOR_AXIS_COUNT; motor++) ocp_fault_set_axis(motor, false, false);
#endif
    gptmr_channel_config_t cfg = {0};
    uint32_t clk, reload, cmp;
    float duty = ((OCP_REFERENCE_V - OCP_REFERENCE_OFFSET_V) * OCP_REFERENCE_DUTY_SCALE) / OCP_REFERENCE_SUPPLY_V;
    if (duty < 0.0f) duty = 0.0f;
    if (duty > 1.0f) duty = 1.0f;

    /* PE18 = GPTMR3 CH1 comparator output; GPTMR3 is otherwise unused. */
    clock_add_to_group(BOARD_OCP_REFERENCE_CLOCK, 0);
    HPM_IOC->PAD[BOARD_OCP_REFERENCE_PAD].FUNC_CTL = BOARD_OCP_REFERENCE_MUX;
    clk = clock_get_frequency(BOARD_OCP_REFERENCE_CLOCK);
    reload = (clk / OCP_REFERENCE_PWM_HZ) - 1U;
    cmp = (uint32_t)((float)reload * duty);
    gptmr_channel_get_default_config(BOARD_OCP_REFERENCE_TIMER, &cfg);
    /* Analog protection reference must stay at 1.7 V during debugger feature
     * detection / Core0 halt. SDK defaults to stopping the timer on halt. */
    cfg.debug_mode = false;
    cfg.reload = reload;
    cfg.cmp[0] = cmp;
    cfg.cmp[1] = reload;
    gptmr_channel_config(BOARD_OCP_REFERENCE_TIMER, BOARD_OCP_REFERENCE_CHANNEL, &cfg, true);
    gptmr_enable_cmp_output(BOARD_OCP_REFERENCE_TIMER, BOARD_OCP_REFERENCE_CHANNEL);
    gptmr_start_counter(BOARD_OCP_REFERENCE_TIMER, BOARD_OCP_REFERENCE_CHANNEL);

    /* Combine active-low U/V/VBUS comparators per axis, qualify a continuous
     * low level in PLB, then route the result to PWM sync FAULT. Inversion is
     * required because PWM sync FAULT asserts high. */
#if FEATURE_OCP_PWM_FAULT
    uint32_t plb_clk = clock_get_frequency(clock_plb0);
    /* Multiply before division; 64-bit arithmetic also supports long delays
     * such as 100 ms without overflowing the intermediate product. */
    uint32_t qualify_cycles = (uint32_t)(((uint64_t)plb_clk *
        OCP_PLB_QUALIFY_US + MOTOR_US_PER_SECOND - 1ULL) / MOTOR_US_PER_SECOND);
    if (qualify_cycles == 0U) qualify_cycles = 1U;
    for (uint32_t i = 0; i < OCP_INPUT_COUNT; i++) {
        HPM_IOC->PAD[s_ocp_pad[i]].FUNC_CTL = s_ocp_trgm_func[i];
        /* Preserve legacy pad bit 0 (drive strength, not input enable).
         * TRGM input is selected by FUNC_CTL; SDK 1.13 has no IOC driver shim. */
        HPM_IOC->PAD[s_ocp_pad[i]].PAD_CTL |= IOC_PAD_PAD_CTL_DS_SET(1U);
    }
    for (uint8_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++) {
        ocp_plb_axis_fault_config(axis, qualify_cycles);
    }
#if MOTOR_PROTECTION_BEFORE_ALIGNMENT
    /* Qualify each axis independently; physical pad order differs from M order.
     * A bad comparator stays latched off without blocking healthy bridges. */
    uint32_t stable_ms[MOTOR_AXIS_CAPACITY] = {0U};
    uint32_t idle_mask = 0U;
    for (uint32_t waited = 0U; waited < OCP_BOOT_WAIT_MS; waited++) {
        board_delay_ms(1U);
        idle_mask = 0U;
        for (uint32_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++) {
            bool idle = trgm_input_get_signal_status(HPM_TRGM0,
                PLB_SOC_TYPEB_TRGM_OUTPUT0 + axis * 4U) == 1;
            for (uint32_t input = 0U; input < OCP_INPUTS_PER_AXIS; input++)
                if (trgm_input_get_signal_status(HPM_TRGM0,
                    s_ocp_trgm_input[s_ocp_axis_pad_index[axis][input]]) != 1) idle = false;
            stable_ms[axis] = idle ? stable_ms[axis] + 1U : 0U;
            if (stable_ms[axis] >= OCP_BOOT_IDLE_MS) idle_mask |= 1U << axis;
        }
        if (idle_mask == MOTOR_ALL_AXIS_MASK) break;
    }
    motor_ipc_shm_get()->ocp_fault_latched_mask |= MOTOR_ALL_AXIS_MASK & ~idle_mask;
    for (uint32_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++)
        if (!(idle_mask & (1U << axis)))
            printf("[FAIL] M%lu hardware protection init: inputs not idle; only this axis blocked\r\n", (unsigned long)axis);

#endif
    for (uint32_t motor = 0; motor < MOTOR_AXIS_COUNT; motor++) {
#if MOTOR_PROTECTION_BEFORE_ALIGNMENT
        /* Keep protection armed through calibration, alignment and run. */
        ocp_fault_set_axis(motor, true, true);
        g_protect_init_diag[OCP_INIT_DIAG_IMMEDIATE_BASE + motor] = pwmv2_get_fault_irq_status(s_pwm[motor]);
        s_uv_fault_armed[motor] = s_vbus_fault_armed[motor] = 1U;
#else
        ocp_fault_set_axis(motor, false, false);
#endif
    }
#if MOTOR_PROTECTION_BEFORE_ALIGNMENT
    board_delay_ms(OCP_INIT_DIAG_ARM_WAIT_MS);
    for (uint32_t motor = 0U; motor < MOTOR_AXIS_COUNT; motor++) g_protect_init_diag[OCP_INIT_DIAG_AFTER_WAIT_BASE + motor] = pwmv2_get_fault_irq_status(s_pwm[motor]);
    g_protect_init_diag[OCP_INIT_DIAG_TRGM_WORD3] = HPM_TRGM0->TRGM_IN[3];
    g_protect_init_diag[OCP_INIT_DIAG_TRGM_WORD5] = HPM_TRGM0->TRGM_IN[5];
    motor_ipc_shm_get()->ocp_fault_armed_mask = MOTOR_ALL_AXIS_MASK;
    motor_ipc_shm_get()->ocp_fault_uv_armed_mask = MOTOR_ALL_AXIS_MASK;
    motor_ipc_shm_get()->ocp_fault_vbus_armed_mask = MOTOR_ALL_AXIS_MASK;
#endif
#else
    /* Diagnostic-only GPIO input mode. Explicitly disconnect the hardware
     * FAULT input from every PWM channel for this commissioning variant. */
    for (uint32_t motor = 0; motor < MOTOR_AXIS_COUNT; motor++) {
        ocp_fault_set_axis(motor, false, false);
    }
    for (uint32_t i = 0; i < OCP_INPUT_COUNT; i++) {
        HPM_IOC->PAD[s_ocp_pad[i]].FUNC_CTL = IOC_PAD_FUNC_CTL_ALT_SELECT_SET(0);
        /* Preserve legacy pad bit 0 (drive strength, not input enable).
         * TRGM input is selected by FUNC_CTL; SDK 1.13 has no IOC driver shim. */
        HPM_IOC->PAD[s_ocp_pad[i]].PAD_CTL |= IOC_PAD_PAD_CTL_DS_SET(1U);
        gpio_set_pin_input(BOARD_OCP_GPIO, BOARD_OCP_GPIO_PORT, s_ocp_gpio_pin[i]);
        gpio_config_pin_interrupt(BOARD_OCP_GPIO, BOARD_OCP_GPIO_PORT, s_ocp_gpio_pin[i],
                                  gpio_interrupt_trigger_edge_falling);
        gpio_clear_pin_interrupt_flag(BOARD_OCP_GPIO, BOARD_OCP_GPIO_PORT, s_ocp_gpio_pin[i]);
        gpio_enable_pin_interrupt(BOARD_OCP_GPIO, BOARD_OCP_GPIO_PORT, s_ocp_gpio_pin[i]);
    }
    intc_m_enable_irq_with_priority(BOARD_OCP_GPIO_IRQ, 1U);
#endif
    motor_ipc_shared_t *s = motor_ipc_shm_get();
    s->ocp_ref_mv = (uint32_t)(OCP_REFERENCE_V * 1000.0f);
    s->ocp_duty_permille = (uint32_t)(duty * 1000.0f + 0.5f);
    s->ocp_capture_window_ms = OCP_DIAG_CAPTURE_WINDOW_MS;
    MOTOR_IPC_MEM_BARRIER();
    s->ocp_stage1_ready = 1U;
}

void motor_protection_stage1_sample(void)
{
    static uint32_t s_last_sample_ms;
#if MOTOR_PROTECTION_BEFORE_ALIGNMENT
    static bool sampled;
    motor_ipc_shared_t *sample_shm = motor_ipc_shm_get();
    /* These are diagnostics, not the continuous PLB/PWM protection path.
     * Avoid twelve bus reads on every EtherCAT foreground iteration. */
    if (sampled && sample_shm->adc_1ms_tick == s_last_sample_ms) return;
    sampled = true;
#endif
    uint32_t level = 0;
    /* PE20..PE31: comparator output HIGH is idle; LOW is active OCP fault. */
    for (uint32_t i = 0; i < OCP_INPUT_COUNT; i++) {
#if FEATURE_OCP_PWM_FAULT
        if (trgm_input_get_signal_status(HPM_TRGM0,
                                         s_ocp_trgm_input[i])) level |= 1U << i;
#else
        if (gpio_read_pin(BOARD_OCP_GPIO, BOARD_OCP_GPIO_PORT, s_ocp_gpio_pin[i])) level |= 1U << i;
#endif
    }
    motor_ipc_shared_t *s = motor_ipc_shm_get();
    s->ocp_pad_level = level;

    /* A 1-ms snapshot supplements the edge IRQ: short comparator pulses are
     * counted by the ISR, while this counter shows how long a pin stays low. */
    uint32_t now_ms = s->adc_1ms_tick;
    if (now_ms == s_last_sample_ms) return;
    s_last_sample_ms = now_ms;
    for (uint32_t motor = 0; motor < MOTOR_AXIS_COUNT; motor++) {
        if (s->motor_enable[motor] != 0U &&
            (level & (1U << s_ocp_vbus_pad_bit[motor])) == 0U) {
            if ((s->ocp_vbus_low_seen_mask & (1U << motor)) == 0U) {
                s->ocp_vbus_low_seen_mask |= 1U << motor;
                s->ocp_vbus_low_first_ms[motor] = now_ms;
            }
            s->ocp_vbus_low_count_ms[motor]++;
        }

        /* This is diagnostic-only 1-ms sampling. The protection decision is
         * made only by the PLB continuous-low hardware qualifier, including
         * U, V and VBUS. */
        if (s->motor_enable[motor] != 0U) {
            uint32_t uv_bits = (1U << s_ocp_axis_pad_index[motor][0]) | (1U << s_ocp_axis_pad_index[motor][1]);
            if ((level & uv_bits) != uv_bits) {
                uint32_t consecutive = ++s->ocp_uv_low_consecutive_ms[motor];
                if (consecutive > s->ocp_uv_low_max_consecutive_ms[motor]) {
                    s->ocp_uv_low_max_consecutive_ms[motor] = consecutive;
                }
                if (consecutive >= OCP_SW_QUALIFY_MS) {
                    s->ocp_uv_qualified_mask |= 1U << motor;
                }
            } else {
                s->ocp_uv_low_consecutive_ms[motor] = 0U;
            }
        } else {
            s->ocp_uv_low_consecutive_ms[motor] = 0U;
        }
    }
    if (s->ocp_capture_state == 1U) {
        s->ocp_capture_sample_count++;
        for (uint32_t i = 0; i < OCP_INPUT_COUNT; i++) {
            if ((level & (1U << i)) == 0U) s->ocp_capture_low_samples[i]++;
        }
        if ((uint32_t)(now_ms - s->ocp_capture_start_ms) >= s->ocp_capture_window_ms) {
            s->ocp_capture_end_ms = now_ms;
            MOTOR_IPC_MEM_BARRIER();
            s->ocp_capture_state = 2U;
        }
    }
}

void motor_protection_ocp_fault_update(void)
{
#if FEATURE_OCP_PWM_FAULT
    motor_ipc_shared_t *s = motor_ipc_shm_get();
#if MOTOR_PROTECTION_BEFORE_ALIGNMENT
    static bool sampled;
    static uint32_t last_ms;
    uint32_t sample_ms = s->adc_1ms_tick;
    if (sampled && sample_ms == last_ms) return;
    sampled = true;
    last_ms = sample_ms;
#endif
#if !MOTOR_PROTECTION_BEFORE_ALIGNMENT
    uint32_t now_ms = s->adc_1ms_tick;
#endif
    uint32_t uv_armed_mask = 0U;
    uint32_t vbus_armed_mask = 0U;
    for (uint32_t motor = 0; motor < MOTOR_AXIS_COUNT; motor++) {
        bool enabled = s->motor_enable[motor] != 0U;
#if MOTOR_PROTECTION_BEFORE_ALIGNMENT
        /* Hardware latches are not automatically cleared on disable/enable. */
        (void)enabled;
#else
        if (enabled && !s_motor_enabled_prev[motor]) {
            s_motor_enable_ms[motor] = now_ms;
            s_motor_enabled_prev[motor] = 1U;
            s_uv_fault_armed[motor] = 0U;
            s_vbus_fault_armed[motor] = 0U;
            s->ocp_fault_irq_status[motor] = 0U;
            s->ocp_fault_latched_mask &= ~(1U << motor);
            s->ocp_vbus_low_seen_mask &= ~(1U << motor);
            s->ocp_vbus_low_first_ms[motor] = 0U;
            s->ocp_vbus_low_count_ms[motor] = 0U;
            s->ocp_uv_low_consecutive_ms[motor] = 0U;
            s->ocp_uv_low_max_consecutive_ms[motor] = 0U;
            s->ocp_uv_qualified_mask &= ~(1U << motor);
            ocp_fault_set_axis(motor, false, false);
        } else if (!enabled && s_motor_enabled_prev[motor]) {
            s_motor_enabled_prev[motor] = 0U;
            s_uv_fault_armed[motor] = 0U;
            s_vbus_fault_armed[motor] = 0U;
            ocp_fault_set_axis(motor, false, false);
        } else if (enabled) {
#if OCP_PWM_FAULT_UV_ARM_DELAY_MS != 0U
            uint32_t age_ms = now_ms - s_motor_enable_ms[motor];
#endif
            if (!s_uv_fault_armed[motor]
#if OCP_PWM_FAULT_UV_ARM_DELAY_MS != 0U
                && age_ms >= OCP_PWM_FAULT_UV_ARM_DELAY_MS
#endif
                ) {
                ocp_fault_set_axis(motor, true, true);
                s_uv_fault_armed[motor] = 1U;
                /* R39 has one combined PLB chain per motor.  U/V and VBUS
                 * must arm atomically, otherwise the same hardware input
                 * could see two different protection windows. */
                s_vbus_fault_armed[motor] = 1U;
            }
        }
 #endif
        if (s_uv_fault_armed[motor]) uv_armed_mask |= 1U << motor;
        if (s_vbus_fault_armed[motor]) vbus_armed_mask |= 1U << motor;
        if (s_uv_fault_armed[motor] || s_vbus_fault_armed[motor]) {
            uint32_t irq = pwmv2_get_fault_irq_status(s_pwm[motor]) & MOTOR_PWM_ALL_OUTPUT_MASK;
            s->ocp_fault_irq_status[motor] = irq;
            if (irq != 0U) {
#if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
                if (!(s->ocp_fault_latched_mask & (1U << motor))) {
                    diag_log_printf("[FAIL] M%lu hardware protection: PWM FAULT input latched; channels=0x%lX\r\n",
                        (unsigned long)motor, (unsigned long)irq);
                    diag_log_printf("[PWM-HW-FAULT] axis=%lu channels=0x%lX force=0x%lX tick=%lu\r\n",
                                    (unsigned long)motor, (unsigned long)irq,
                                    (unsigned long)PWMV2_GLB_CTRL_SW_FORCE_GET(s_pwm[motor]->GLB_CTRL),
                                    (unsigned long)s->adc_1ms_tick);
                }
#endif
                s->ocp_fault_latched_mask |= 1U << motor;
            }
        }
    }
    s->ocp_fault_uv_armed_mask = uv_armed_mask;
    s->ocp_fault_vbus_armed_mask = vbus_armed_mask;
    s->ocp_fault_armed_mask = uv_armed_mask | vbus_armed_mask;
    MOTOR_IPC_MEM_BARRIER();
#else
    /* In monitor-only mode retain a fresh per-enable VBUS observation
     * window, without touching any PWM or TRGM resource. */
    motor_ipc_shared_t *s = motor_ipc_shm_get();
    for (uint32_t motor = 0; motor < MOTOR_AXIS_COUNT; motor++) {
        bool enabled = s->motor_enable[motor] != 0U;
        if (enabled && !s_motor_enabled_prev[motor]) {
            s_motor_enabled_prev[motor] = 1U;
            s->ocp_vbus_low_seen_mask &= ~(1U << motor);
            s->ocp_vbus_low_first_ms[motor] = 0U;
            s->ocp_vbus_low_count_ms[motor] = 0U;
            /* Test one axis at a time: begin an independent post-enable
             * capture before CSV acceleration can generate a transient.
             *
             * ocp_capture_begin() clears counters that motor_ocp_gpio_isr()
             * also updates, and the enable edge is exactly when that ISR starts
             * firing.  Mask interrupts across the reset so a concurrently
             * counted edge cannot be lost; the section is a handful of stores.
             * ocp_capture_begin() 清零的计数器同时被 motor_ocp_gpio_isr() 更新，而使能边沿正是该中断开始触发的时刻。复位期间屏蔽中断，避免并发计到的边沿被清除丢失；该区间只有几条存储指令。 */
            uint32_t saved = read_csr(CSR_MSTATUS) & CSR_MSTATUS_MIE_MASK;
            clear_csr(CSR_MSTATUS, CSR_MSTATUS_MIE_MASK);
            ocp_capture_begin(s, s->adc_1ms_tick);
            if (saved != 0U) {
                set_csr(CSR_MSTATUS, CSR_MSTATUS_MIE_MASK);
            }
        } else if (!enabled) {
            s_motor_enabled_prev[motor] = 0U;
        }
    }
    MOTOR_IPC_MEM_BARRIER();
#endif
}
#else
void motor_protection_stage1_init(void) {}
void motor_protection_stage1_sample(void) {}
void motor_protection_ocp_fault_update(void) {}
void motor_protection_log_pwm_state(void) {}
#endif

