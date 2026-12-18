#include "motor_hardware_config.h"
#include "motor_profile_config.h"
#if defined(__GNUC__) && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
#pragma GCC optimize ("O3")
#endif
#include "motor_drv_sdm.h"
#include "hpm_sdm_drv.h"
#include "motor_rt_timing.h"
#include <limits.h>
#if MOTOR_CONTROL_TICK_USES_SDM
#include "hpm_sdm_drv.h"
#include "motor_ipc_shm.h"
#endif

#define SDM_CONTROL_READY_IRQ_MASK (SDM_INT_EN_CH0DRY_MASK | SDM_INT_EN_CH1DRY_MASK | \
    SDM_INT_EN_CH2DRY_MASK | SDM_INT_EN_CH3DRY_MASK)

hpm_mcl_stat_t motor_sdm_analog_init(void)
{
    /* SDM clock, module and zero calibration run once, after all PWM
     * peripherals are ready and forced off. No current ADC is required. */
    return mcl_success;
}
#if defined(__GNUC__) && (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
/* Source-local real-time optimization; keep SES/CMake and QEI unchanged. */
#pragma GCC optimize ("O3")
#endif

ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile sdm_feedback_t g_sdm_m0_feedback;
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile sdm_feedback_t g_sdm_m1_feedback;
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile sdm_feedback_t g_sdm_m2_feedback;
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile sdm_feedback_t g_sdm_m3_feedback;
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile sdm_cycle_fault_diag_t g_sdm_cycle_fault_diag;
volatile sdm_control_irq_diag_t g_sdm_control_irq_diag;

#if SDM_M0_MONITOR_ENABLE || SDM_M1_MONITOR_ENABLE || SDM_M2_MONITOR_ENABLE || SDM_M3_MONITOR_ENABLE
typedef struct {
    SDM_Type *base;
    uint8_t channel;
} motor_sdm_channel_config_t;
/* Software order is axis U/V; hardware instance/channel is board wiring. */
static const motor_sdm_channel_config_t s_sdm_channel[MOTOR_CURRENT_CHANNEL_CAPACITY] = {
    {MOTOR0_SDM_BASE, MOTOR0_SDM_U_CHANNEL},
    {MOTOR0_SDM_BASE, MOTOR0_SDM_V_CHANNEL},
    {MOTOR1_SDM_BASE, MOTOR1_SDM_U_CHANNEL},
    {MOTOR1_SDM_BASE, MOTOR1_SDM_V_CHANNEL},
    {MOTOR2_SDM_BASE, MOTOR2_SDM_U_CHANNEL},
    {MOTOR2_SDM_BASE, MOTOR2_SDM_V_CHANNEL},
    {MOTOR3_SDM_BASE, MOTOR3_SDM_U_CHANNEL},
    {MOTOR3_SDM_BASE, MOTOR3_SDM_V_CHANNEL},
 };
#endif

#if MOTOR_CONTROL_TICK_USES_SDM
static volatile bool sdm_control_irq_armed, sdm_control_completed;


static void sdm_control_irq_mask(void)
{
    /* Do not gate the SDM hardware interrupt/event path while FIFO_DR is
     * pending: it participates in wait-sync auto-close on the target.
     * Only mask CPU delivery at PLIC. */
    intc_m_disable_irq(IRQn_SDM0);
    intc_m_disable_irq(IRQn_SDM1);
}

static uint32_t sdm_control_required_channels(void)
{
    /* axis_fault_mask is published only after that bridge has been forced
     * off and its loop disabled. Ordinary Disable is not a terminal fault:
     * healthy disabled axes must keep collecting startup/enable evidence. */
    uint32_t faults = motor_ipc_shm_get()->axis_fault_mask;
    uint32_t required = 0U;
    for (uint32_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++) {
        if (!(faults & (1U << axis))) required |= ((1U << MOTOR_CURRENT_PHASE_COUNT) - 1U) << (MOTOR_CURRENT_PHASE_COUNT * axis);
    }
    g_sdm_control_irq_diag.required_mask = required;
    return required;
}

static bool sdm_control_module_used(SDM_Type *base)
{
    for (uint32_t i = 0U; i < MOTOR_CURRENT_CHANNEL_COUNT; i++)
        if (s_sdm_channel[i].base == base) return true;
    return false;
}

static void sdm_control_irq_rearm(void)
{
    /* Keep SDM event enables stable through acquisition; mask CPU delivery
     * at PLIC instead. Clear/consume FIFO status only in cycle_begin. */
    uint32_t required = sdm_control_required_channels();
    uint32_t masks[2] = {0U, 0U};
    for (uint32_t i = 0U; i < MOTOR_CURRENT_CHANNEL_COUNT; i++) {
        if (required & (1U << i))
            masks[s_sdm_channel[i].base == HPM_SDM1 ? 1U : 0U] |=
                SDM_INT_EN_CH0DRY_MASK << s_sdm_channel[i].channel;
    }
    /* A one/two-axis build may initialize only SDM1. Do not access an
     * unused/unclocked module merely to write a zero interrupt mask. */
    if (sdm_control_module_used(HPM_SDM0)) {
        HPM_SDM0->INT_EN = (HPM_SDM0->INT_EN & ~SDM_CONTROL_READY_IRQ_MASK) | masks[0];
        sdm_enable_module_interrupt(HPM_SDM0, true);
        intc_m_enable_irq(IRQn_SDM0);
    }
    if (sdm_control_module_used(HPM_SDM1)) {
        HPM_SDM1->INT_EN = (HPM_SDM1->INT_EN & ~SDM_CONTROL_READY_IRQ_MASK) | masks[1];
        sdm_enable_module_interrupt(HPM_SDM1, true);
        intc_m_enable_irq(IRQn_SDM1);
    }
}

static void sdm_control_ready_isr(uint32_t module)
{
    if (!sdm_control_irq_armed) return;
    if (sdm_control_completed) {
        /* At most one ready-driven FOC between consecutive PWM deadlines.
         * Leave unexpected extra data for the existing count/error checks. */
        sdm_control_irq_mask();
        return;
    }
    /* At most one CPU notification per module and PWM cycle. A rare
     * partially ready module is resolved by the other notification or the
     * PWM deadline; hardware event generation remains untouched. */
    intc_m_disable_irq(module ? IRQn_SDM1 : IRQn_SDM0);
    g_sdm_control_irq_diag.interrupts++;
    uint32_t ready = 0U;
    for (uint32_t i = 0U; i < MOTOR_CURRENT_CHANNEL_COUNT; i++) {
        SDM_Type *base = s_sdm_channel[i].base;
        uint8_t ch = s_sdm_channel[i].channel;
        uint32_t status = sdm_get_channel_filter_status(base, ch);
        if (status & SDM_CH_SDST_FIFO_DR_MASK) {
            if (SDM_CH_SDST_FILL_GET(status)) ready |= 1U << i;
            /* Leave FIFO, event enables and error evidence intact. */
        }
    }
    g_sdm_control_irq_diag.ready_mask = ready;
    uint32_t required = sdm_control_required_channels();
    /* No healthy axes: keep IPC/protection ticking from the deadline path,
     * not from a zero-input ready interrupt. Never clear terminal faults. */
    if (!required || (ready & required) != required) return;
    sdm_control_irq_mask();
    sdm_control_completed = true;
    g_sdm_control_irq_diag.completed++;
    motor_control_tick();
    /* Next PWM boundary rearms routing after the completed cycle is retired. */
}
SDK_DECLARE_EXT_ISR_M(IRQn_SDM0, isr_sdm0_motor_control)
void isr_sdm0_motor_control(void) { sdm_control_ready_isr(0U); }
SDK_DECLARE_EXT_ISR_M(IRQn_SDM1, isr_sdm1_motor_control)
void isr_sdm1_motor_control(void) { sdm_control_ready_isr(1U); }
#endif

void motor_sdm_control_irq_enable(void)
{
#if MOTOR_CONTROL_TICK_USES_SDM
    sdm_control_irq_mask();
    sdm_control_completed = false;
    g_sdm_control_irq_diag.interrupts = g_sdm_control_irq_diag.ready_mask = 0U;
    g_sdm_control_irq_diag.completed = g_sdm_control_irq_diag.deadline_fallbacks = 0U;
    sdm_control_irq_armed = true;
    intc_m_enable_irq_with_priority(IRQn_SDM0, 3);
    intc_m_enable_irq_with_priority(IRQn_SDM1, 3);
    sdm_control_irq_rearm();
#endif
}

void motor_sdm_control_deadline(void)
{
#if MOTOR_CONTROL_TICK_USES_SDM
    if (!sdm_control_irq_armed) return;
    if (!sdm_control_completed) {
        sdm_control_irq_mask();
        g_sdm_control_irq_diag.deadline_fallbacks++;
        /* Missing data must still reach the existing per-axis validity/Stop
         * path. Never run an unchecked FOC using an old cached SDM sample. */
        motor_control_tick();
    }
    sdm_control_completed = false;
    sdm_control_irq_rearm();
#endif
}

#if SDM_M0_MONITOR_ENABLE || SDM_M1_MONITOR_ENABLE || SDM_M2_MONITOR_ENABLE || SDM_M3_MONITOR_ENABLE
#include "board.h"
#include "hpm_clock_drv.h"
#include "hpm_gptmr_drv.h"
#include "hpm_sdm_drv.h"
#include "motor_drv_adc.h"

/* Board Rev A: PE0 drives both modulator clocks through R431/R432.
 * PB1/PB2 = M0 U data/clock (SDM1 CH3); PB4/PB5 = M0 V (CH2). */

ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile sdm_monitor_t g_sdm_m0_monitor;
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile sdm_monitor_t g_sdm_m1_monitor;
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile sdm_monitor_t g_sdm_m2_monitor;
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile sdm_monitor_t g_sdm_m3_monitor;

static bool sdm1_module_initialized;
static bool sdm0_module_initialized;
static bool pwm_receive_enabled;
static uint32_t pwm_previous_valid[MOTOR_CURRENT_CHANNEL_CAPACITY];
static volatile uint32_t pwm_ready_cycles[MOTOR_AXIS_CAPACITY];
ATTR_PLACE_AT_NONCACHEABLE_BSS_WITH_ALIGNMENT(4)
volatile sdm_pwm_cycle_stats_t g_sdm_pwm_cycle_stats;
static uint32_t feedback_overflow_u[MOTOR_AXIS_CAPACITY], feedback_overflow_v[MOTOR_AXIS_CAPACITY];
static uint32_t feedback_saturation_u[MOTOR_AXIS_CAPACITY], feedback_saturation_v[MOTOR_AXIS_CAPACITY];
static uint32_t cycle_begin_tick, cycle_previous_begin_tick;
static uint32_t read_status_before[MOTOR_CURRENT_CHANNEL_CAPACITY], read_status_after[MOTOR_CURRENT_CHANNEL_CAPACITY];
static uint32_t read_fifo_count[MOTOR_CURRENT_CHANNEL_CAPACITY];
static uint32_t read_begin_tick[MOTOR_CURRENT_CHANNEL_CAPACITY], read_end_tick[MOTOR_CURRENT_CHANNEL_CAPACITY];
static bool cycle_capture_valid;
static int32_t cycle_sample[MOTOR_CURRENT_CHANNEL_CAPACITY];
static uint32_t cycle_status[MOTOR_CURRENT_CHANNEL_CAPACITY], cycle_count[MOTOR_CURRENT_CHANNEL_CAPACITY];
static uint32_t capture_budget_ticks;

/* Consume all eight hardware FIFOs BEFORE trace/monitor/axis processing.
 * FIFO_DR also drives the hardware wait-sync auto-close event. Leaving a
 * late axis unread across the next output can keep that event asserted and
 * admit extra decimations. A snapshot must not be replaced by "latest wins".
 * The fixed count and original error bits are checked without relaxation. */
static void capture_channel(SDM_Type *base, uint8_t ch, uint32_t index)
{
    read_begin_tick[index] = motor_rt_tick32();
    uint32_t status = sdm_get_channel_filter_status(base, ch);
    uint32_t n = SDM_CH_SDST_FILL_GET(status);
    cycle_status[index] = status;
    cycle_count[index] = n;
    read_status_before[index] = status;
    read_fifo_count[index] = n;
    while (n-- != 0U) cycle_sample[index] = sdm_get_channel_fifo_data(base, ch);
    sdm_clean_channel_filter_status(base, ch, SDM_CH_SDST_FIFO_DR_MASK |
        (status & (SDM_CH_SDST_DOV_ERR_MASK | SDM_CH_SDST_DSAT_ERR_MASK)));
    read_status_after[index] = sdm_get_channel_filter_status(base, ch);
    read_end_tick[index] = motor_rt_tick32();
}

void motor_sdm_cycle_begin(void)
{
    cycle_previous_begin_tick = cycle_begin_tick;
    cycle_begin_tick = motor_rt_tick32();
    cycle_capture_valid = false;
    if (!pwm_receive_enabled) return;
    /* Nest-safe: protect only the short hardware acquisition, not FOC/trace. */
    uint32_t irq_state = disable_global_irq(CSR_MSTATUS_MIE_MASK);
    for (uint32_t i = 0U; i < MOTOR_CURRENT_CHANNEL_COUNT; i++) {
        capture_channel(s_sdm_channel[i].base, s_sdm_channel[i].channel, i);
    }
    cycle_capture_valid = true;
    enable_global_irq(irq_state);
}

static volatile sdm_feedback_t *const feedback[MOTOR_AXIS_CAPACITY] = {
    &g_sdm_m0_feedback, &g_sdm_m1_feedback, &g_sdm_m2_feedback, &g_sdm_m3_feedback
};
static volatile sdm_monitor_t *const monitors[MOTOR_AXIS_CAPACITY] = {
    &g_sdm_m0_monitor, &g_sdm_m1_monitor, &g_sdm_m2_monitor, &g_sdm_m3_monitor
};
static void (*const sample_axis[MOTOR_AXIS_CAPACITY])(void) = {
    motor_sdm_m0_monitor_sample, motor_sdm_m1_monitor_sample,
    motor_sdm_m2_monitor_sample, motor_sdm_m3_monitor_sample
};

static void init_sdm_module_once(SDM_Type *base)
{
    sdm_control_t control;
    bool *initialized = (base == HPM_SDM1) ? &sdm1_module_initialized : &sdm0_module_initialized;
    if (*initialized) return;
    clock_add_to_group((base == HPM_SDM1) ? clock_sdm1 : clock_sdm0, BOARD_RUNNING_CORE & 1U);
    sdm_get_default_module_control(base, &control);
    control.interrupt_en = false;
    sdm_init_module(base, &control);
    *initialized = true;
}

static void config_channel(SDM_Type *base, uint8_t ch)
{
    sdm_channel_common_config_t common = {
        .sampling_mode = SDM_SAMPLE_ON_FALLING_EDGE ? sdm_sampling_falling_clk_edge : sdm_sampling_rising_clk_edge,
        .enable_err_interrupt = false,
        .enable_data_ready_interrupt = false
    };
    sdm_filter_config_t filter;
    sdm_config_channel_common_setting(base, ch, &common);
    sdm_get_channel_default_filter_config(base, &filter);
    filter.filter_type = (sdm_filter_type_t)(SDM_FILTER_ORDER - 1U);
    filter.oversampling_rate = SDM_OSR;
    filter.ignore_invalid_samples = SDM_INITIAL_OUTPUTS_TO_SKIP;
    filter.output_32bit = true;
    filter.output_offset = 0U;
    filter.data_ready_flag_by_fifo = true;
    filter.fifo_threshold = 0U;
    filter.en_data_ready_int = false;
    filter.en_data_overflow_int = false;
    filter.en_cic_data_saturation_int = false;
    filter.pwm_signal_sync = false;
    if (pwm_receive_enabled) {
        filter.sync_source = SDM_PWM_SYNC_SOURCE;
        filter.ignore_invalid_samples = SDM_INITIAL_OUTPUTS_TO_SKIP;
        /* Keep the tested internal trigger route without extra double sync. */
        filter.pwm_signal_sync = false;
        filter.wtsyncen = 1U;
        filter.wtsynaclr = 1U;
        filter.en_data_ready_int = true; /* Needed by the hardware auto-close event.
                                        * Module/PLIC IRQ remains disabled. */
        /* Never erase unconsumed data silently at the next trigger. */
        filter.fifo_clean_on_sync = 0U;
    }
    filter.enable = true;
    sdm_config_channel_filter(base, ch, &filter);
    sdm_enable_channel(base, ch, true);
}

void motor_sdm_pwm_receive_config(bool enable)
{
    pwm_receive_enabled = enable;
    cycle_capture_valid = false;
    capture_budget_ticks = clock_get_frequency(clock_cpu1) / MOTOR_CONTROL_FREQUENCY_HZ;
    /* Called only at PWM-off initialization; explicitly clear retained NC RAM. */
    g_sdm_cycle_fault_diag.latched = 0U;
    cycle_begin_tick = cycle_previous_begin_tick = 0U;
    for (uint32_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++) pwm_ready_cycles[axis] = 0U;
    for (uint32_t i = 0U; i < MOTOR_CURRENT_CHANNEL_COUNT; i++) {
        SDM_Type *base = s_sdm_channel[i].base;
        uint8_t ch = s_sdm_channel[i].channel;
        config_channel(base, ch);
        int32_t discarded = 0;
        uint32_t n = sdm_get_channel_fifo_data_count(base, ch);
        while (n-- != 0U) discarded = sdm_get_channel_fifo_data(base, ch);
        (void)discarded;
        sdm_clean_channel_filter_status(base, ch,
            SDM_CH_SDST_DOV_ERR_MASK | SDM_CH_SDST_DSAT_ERR_MASK | SDM_CH_SDST_FIFO_DR_MASK);
    }
    for (uint32_t ch = 0U; ch < MOTOR_CURRENT_CHANNEL_COUNT; ch++)
        pwm_previous_valid[ch] = (ch & 1U) ? monitors[ch / MOTOR_CURRENT_PHASE_COUNT]->valid_v : monitors[ch / MOTOR_CURRENT_PHASE_COUNT]->valid_u;
}

void motor_sdm_pwm_cycle_check(void)
{
    if (!pwm_receive_enabled) return;
    bool complete = true, duplicated = false;
    bool axis_complete[MOTOR_AXIS_CAPACITY] = {true, true, true, true};
    uint32_t deltas[MOTOR_CURRENT_CHANNEL_CAPACITY], bad_mask = 0U, active_mask = 0U;
    /* A delayed control tick is not repaired by accepting a fresh FIFO value.
     * Refuse to run FOC when acquisition/processing already used one period. */
    bool deadline_missed = capture_budget_ticks &&
        (uint32_t)(motor_rt_tick32() - cycle_begin_tick) >= capture_budget_ticks;
    g_sdm_pwm_cycle_stats.cycles++;
    for (uint32_t ch = 0U; ch < MOTOR_CURRENT_CHANNEL_COUNT; ch++) {
        uint32_t n = (ch & 1U) ? monitors[ch / MOTOR_CURRENT_PHASE_COUNT]->valid_v : monitors[ch / MOTOR_CURRENT_PHASE_COUNT]->valid_u;
        uint32_t delta = n - pwm_previous_valid[ch];
        deltas[ch] = delta;
        if (feedback[ch / MOTOR_CURRENT_PHASE_COUNT]->active) active_mask |= 1U << (ch / MOTOR_CURRENT_PHASE_COUNT);
        if (feedback[ch / MOTOR_CURRENT_PHASE_COUNT]->active && delta != 1U) bad_mask |= 1U << ch;
        if (feedback[ch / MOTOR_CURRENT_PHASE_COUNT]->active && deadline_missed) {
            bad_mask |= 1U << ch;
            axis_complete[ch / MOTOR_CURRENT_PHASE_COUNT] = false;
            complete = false;
            feedback[ch / MOTOR_CURRENT_PHASE_COUNT]->fault_mask |= SDM_FAULT_DEADLINE;
        }
        if (delta != 1U) axis_complete[ch / MOTOR_CURRENT_PHASE_COUNT] = false;
        pwm_previous_valid[ch] = n;
        g_sdm_pwm_cycle_stats.received[ch] += delta;
        if (!delta) { g_sdm_pwm_cycle_stats.missing[ch]++; complete = false; }
        if (delta > 1U) { g_sdm_pwm_cycle_stats.extra[ch] += delta - 1U; duplicated = true; }
        /* In SDM feedback mode, never accept a mixed or duplicate cycle. */
        if (feedback[ch / MOTOR_CURRENT_PHASE_COUNT]->active && delta != 1U) feedback[ch / MOTOR_CURRENT_PHASE_COUNT]->fault_mask |= SDM_FAULT_CYCLE_COUNT;
    }
    if (bad_mask && !g_sdm_cycle_fault_diag.latched) {
        g_sdm_cycle_fault_diag.cycle = g_sdm_pwm_cycle_stats.cycles;
        g_sdm_cycle_fault_diag.active_mask = active_mask;
        g_sdm_cycle_fault_diag.bad_mask = bad_mask;
        g_sdm_cycle_fault_diag.begin_tick = cycle_begin_tick;
        g_sdm_cycle_fault_diag.previous_begin_tick = cycle_previous_begin_tick;
        g_sdm_cycle_fault_diag.end_tick = motor_rt_tick32();
        g_sdm_cycle_fault_diag.previous_isr_ticks = g_motor_isr_timing[0];
        g_sdm_cycle_fault_diag.previous_ipc_ticks = g_motor_isr_timing[1];
        for (uint32_t i = 0U; i < 6U; i++)
            g_motor_isr_stage[8U + i] = g_motor_isr_stage[i];
        for (uint32_t ch = 0U; ch < MOTOR_CURRENT_CHANNEL_COUNT; ch++) {
            g_sdm_cycle_fault_diag.delta[ch] = deltas[ch];
            g_sdm_cycle_fault_diag.status_before[ch] = read_status_before[ch];
            g_sdm_cycle_fault_diag.status_after[ch] = read_status_after[ch];
            g_sdm_cycle_fault_diag.fifo_count[ch] = read_fifo_count[ch];
            g_sdm_cycle_fault_diag.read_begin[ch] = read_begin_tick[ch];
            g_sdm_cycle_fault_diag.read_end[ch] = read_end_tick[ch];
        }
        __asm volatile("fence rw,rw" ::: "memory");
        g_sdm_cycle_fault_diag.latched = 1U;
    }
    if (complete && !duplicated) g_sdm_pwm_cycle_stats.complete++;
    else {
        g_sdm_pwm_cycle_stats.incomplete++;
        if (!g_sdm_pwm_cycle_stats.first_incomplete_cycle)
            g_sdm_pwm_cycle_stats.first_incomplete_cycle = g_sdm_pwm_cycle_stats.cycles;
        g_sdm_pwm_cycle_stats.last_incomplete_cycle = g_sdm_pwm_cycle_stats.cycles;
    }
    if (duplicated) g_sdm_pwm_cycle_stats.duplicates++;
    for (uint32_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++) {
        if (!axis_complete[axis]) pwm_ready_cycles[axis] = 0U;
        else if (pwm_ready_cycles[axis] < SDM_PWM_READY_CYCLES) pwm_ready_cycles[axis]++;
    }
    cycle_capture_valid = false;
}

bool motor_sdm_pwm_ready(uint32_t axis)
{
    return axis < MOTOR_AXIS_COUNT && (!pwm_receive_enabled ||
        pwm_ready_cycles[axis] >= SDM_PWM_READY_CYCLES);
}

/* GPTMR1 is also used during PWM synchronization: do not retune its shared
 * root clock here. Pick the nearest realizable rate, with a legal CLKIN duty
 * and enough time for three decimated outputs in each 62.5 us PWM cycle.
 * Ceil(period/2) keeps odd-period duty above 50% (7 ticks => 57.14%). */
static bool sdm_clock_period(uint32_t *timer_hz, uint32_t *period)
{
    clock_add_to_group(MOTOR_SDM_CLOCK_ROOT, BOARD_RUNNING_CORE & 1U);
    *timer_hz = clock_get_frequency(MOTOR_SDM_CLOCK_ROOT);
    uint32_t best = 0U;
    uint64_t best_error = UINT64_MAX;
    for (uint32_t n = SDM_CLOCK_MIN_PERIOD_TICKS; n <= *timer_hz / SDM_INPUT_CLOCK_MIN_HZ; n++) {
        uint32_t high = (n + 1U) / 2U; /* ceil: high pulse gets the odd tick */
        if (((uint64_t)high * SDM_CLOCK_DUTY_SCALE < (uint64_t)n * SDM_CLOCK_DUTY_MIN_PERMILLE) || ((uint64_t)high * SDM_CLOCK_DUTY_SCALE > (uint64_t)n * SDM_CLOCK_DUTY_MAX_PERMILLE)) continue;
        if ((uint64_t)*timer_hz > (uint64_t)SDM_INPUT_CLOCK_MAX_HZ * n) continue;
        if ((uint64_t)*timer_hz <= (uint64_t)SDM_OUTPUTS_PER_ACQUISITION * SDM_OSR * MOTOR_CONTROL_FREQUENCY_HZ * n) continue;
        uint64_t wanted = (uint64_t)SDM_CLOCK_HZ * n;
        uint64_t error = (wanted > *timer_hz) ? wanted - *timer_hz : *timer_hz - wanted;
        /* Compare error/n without truncation; ties keep the faster clock. */
        if (!best || error * best < best_error * n) {
            best = n;
            best_error = error;
        }
    }
    *period = best;
    return best != 0U;
}

void motor_sdm_m0_monitor_init(void)
{
    if (0U >= MOTOR_AXIS_COUNT || !SDM_M0_MONITOR_ENABLE) return;
    gptmr_channel_config_t timer;
    uint32_t timer_hz, period;

    if (!sdm_clock_period(&timer_hz, &period)) return;

    HPM_IOC->PAD[MOTOR0_SDM_CLOCK_OUT_PAD].FUNC_CTL = MOTOR0_SDM_CLOCK_OUT_MUX;
    HPM_IOC->PAD[MOTOR0_SDM_U_DATA_PAD].FUNC_CTL = MOTOR0_SDM_U_DATA_MUX;
    HPM_IOC->PAD[MOTOR0_SDM_U_CLOCK_PAD].FUNC_CTL = MOTOR0_SDM_U_CLOCK_MUX;
    HPM_IOC->PAD[MOTOR0_SDM_V_DATA_PAD].FUNC_CTL = MOTOR0_SDM_V_DATA_MUX;
    HPM_IOC->PAD[MOTOR0_SDM_V_CLOCK_PAD].FUNC_CTL = MOTOR0_SDM_V_CLOCK_MUX;

    gptmr_channel_get_default_config(MOTOR0_SDM_CLOCK_TIMER, &timer);
    timer.debug_mode = false; /* SDM clock must survive debugger/Core0 halt. */
    timer.mode = gptmr_work_mode_no_capture;
    /* Driver writes reload-1 to RLD internally. */
    timer.reload = period;
    timer.cmp[0] = (period + 1U) / 2U;
    timer.cmp[1] = period;
    timer.cmp_initial_polarity_high = true;
    timer.enable_cmp_output = true;
    if (gptmr_channel_config(MOTOR0_SDM_CLOCK_TIMER, MOTOR0_SDM_CLOCK_CHANNEL, &timer, true) != status_success) return;

    init_sdm_module_once(MOTOR0_SDM_BASE);
    config_channel(MOTOR0_SDM_BASE, MOTOR0_SDM_U_CHANNEL);
    config_channel(MOTOR0_SDM_BASE, MOTOR0_SDM_V_CHANNEL);
    gptmr_start_counter(MOTOR0_SDM_CLOCK_TIMER, MOTOR0_SDM_CLOCK_CHANNEL);
    g_sdm_m0_monitor.clock_hz = timer_hz / period;
    g_sdm_m0_monitor.initialized = 1U;
}

void motor_sdm_m1_monitor_init(void)
{
    if (1U >= MOTOR_AXIS_COUNT || !SDM_M1_MONITOR_ENABLE) return;
    gptmr_channel_config_t timer;
    uint32_t timer_hz, period;

    if (!sdm_clock_period(&timer_hz, &period)) return;

    /* Board Rev A: PE2 -> R429/R430 -> M1 U/V modulator and PB7/PB9 clocks. */
    HPM_IOC->PAD[MOTOR1_SDM_CLOCK_OUT_PAD].FUNC_CTL = MOTOR1_SDM_CLOCK_OUT_MUX;
    HPM_IOC->PAD[MOTOR1_SDM_U_DATA_PAD].FUNC_CTL = MOTOR1_SDM_U_DATA_MUX;
    HPM_IOC->PAD[MOTOR1_SDM_U_CLOCK_PAD].FUNC_CTL = MOTOR1_SDM_U_CLOCK_MUX;
    HPM_IOC->PAD[MOTOR1_SDM_V_DATA_PAD].FUNC_CTL = MOTOR1_SDM_V_DATA_MUX;
    HPM_IOC->PAD[MOTOR1_SDM_V_CLOCK_PAD].FUNC_CTL = MOTOR1_SDM_V_CLOCK_MUX;

    gptmr_channel_get_default_config(MOTOR1_SDM_CLOCK_TIMER, &timer);
    timer.debug_mode = false;
    timer.mode = gptmr_work_mode_no_capture;
    timer.reload = period;
    timer.cmp[0] = (period + 1U) / 2U;
    timer.cmp[1] = period;
    timer.cmp_initial_polarity_high = true;
    timer.enable_cmp_output = true;
    if (gptmr_channel_config(MOTOR1_SDM_CLOCK_TIMER, MOTOR1_SDM_CLOCK_CHANNEL, &timer, true) != status_success) return;

    init_sdm_module_once(MOTOR1_SDM_BASE);
    config_channel(MOTOR1_SDM_BASE, MOTOR1_SDM_U_CHANNEL);
    config_channel(MOTOR1_SDM_BASE, MOTOR1_SDM_V_CHANNEL);
    gptmr_start_counter(MOTOR1_SDM_CLOCK_TIMER, MOTOR1_SDM_CLOCK_CHANNEL);
    g_sdm_m1_monitor.clock_hz = timer_hz / period;
    g_sdm_m1_monitor.initialized = 1U;
}

void motor_sdm_m2_monitor_init(void)
{
    if (2U >= MOTOR_AXIS_COUNT || !SDM_M2_MONITOR_ENABLE) return;
    gptmr_channel_config_t timer;
    uint32_t timer_hz, period;

    if (!sdm_clock_period(&timer_hz, &period)) return;

    /* Board Rev A: PE5 -> R427/R428 -> M2 U/V clock; SDM0 CH3/CH2. */
    HPM_IOC->PAD[MOTOR2_SDM_CLOCK_OUT_PAD].FUNC_CTL = MOTOR2_SDM_CLOCK_OUT_MUX;
    HPM_IOC->PAD[MOTOR2_SDM_U_DATA_PAD].FUNC_CTL = MOTOR2_SDM_U_DATA_MUX;
    HPM_IOC->PAD[MOTOR2_SDM_U_CLOCK_PAD].FUNC_CTL = MOTOR2_SDM_U_CLOCK_MUX;
    HPM_IOC->PAD[MOTOR2_SDM_V_DATA_PAD].FUNC_CTL = MOTOR2_SDM_V_DATA_MUX;
    HPM_IOC->PAD[MOTOR2_SDM_V_CLOCK_PAD].FUNC_CTL = MOTOR2_SDM_V_CLOCK_MUX;

    gptmr_channel_get_default_config(MOTOR2_SDM_CLOCK_TIMER, &timer);
    timer.debug_mode = false;
    timer.mode = gptmr_work_mode_no_capture;
    timer.reload = period;
    timer.cmp[0] = (period + 1U) / 2U;
    timer.cmp[1] = period;
    timer.cmp_initial_polarity_high = true;
    timer.enable_cmp_output = true;
    if (gptmr_channel_config(MOTOR2_SDM_CLOCK_TIMER, MOTOR2_SDM_CLOCK_CHANNEL, &timer, true) != status_success) return;

    init_sdm_module_once(MOTOR2_SDM_BASE);
    config_channel(MOTOR2_SDM_BASE, MOTOR2_SDM_U_CHANNEL);
    config_channel(MOTOR2_SDM_BASE, MOTOR2_SDM_V_CHANNEL);
    gptmr_start_counter(MOTOR2_SDM_CLOCK_TIMER, MOTOR2_SDM_CLOCK_CHANNEL);
    g_sdm_m2_monitor.clock_hz = timer_hz / period;
    g_sdm_m2_monitor.initialized = 1U;
}

void motor_sdm_m3_monitor_init(void)
{
    if (3U >= MOTOR_AXIS_COUNT || !SDM_M3_MONITOR_ENABLE) return;
    gptmr_channel_config_t timer;
    uint32_t timer_hz, period;

    if (!sdm_clock_period(&timer_hz, &period)) return;

    /* Board Rev A: PE13 -> R425/R426 -> M3 U/V clock; SDM0 CH1/CH0. */
    HPM_IOC->PAD[MOTOR3_SDM_CLOCK_OUT_PAD].FUNC_CTL = MOTOR3_SDM_CLOCK_OUT_MUX;
    HPM_IOC->PAD[MOTOR3_SDM_U_DATA_PAD].FUNC_CTL = MOTOR3_SDM_U_DATA_MUX;
    HPM_IOC->PAD[MOTOR3_SDM_U_CLOCK_PAD].FUNC_CTL = MOTOR3_SDM_U_CLOCK_MUX;
    HPM_IOC->PAD[MOTOR3_SDM_V_DATA_PAD].FUNC_CTL = MOTOR3_SDM_V_DATA_MUX;
    HPM_IOC->PAD[MOTOR3_SDM_V_CLOCK_PAD].FUNC_CTL = MOTOR3_SDM_V_CLOCK_MUX;

    gptmr_channel_get_default_config(MOTOR3_SDM_CLOCK_TIMER, &timer);
    timer.debug_mode = false;
    timer.mode = gptmr_work_mode_no_capture;
    timer.reload = period;
    timer.cmp[0] = (period + 1U) / 2U;
    timer.cmp[1] = period;
    timer.cmp_initial_polarity_high = true;
    timer.enable_cmp_output = true;
    if (gptmr_channel_config(MOTOR3_SDM_CLOCK_TIMER, MOTOR3_SDM_CLOCK_CHANNEL, &timer, true) != status_success) return;

    init_sdm_module_once(MOTOR3_SDM_BASE);
    config_channel(MOTOR3_SDM_BASE, MOTOR3_SDM_U_CHANNEL);
    config_channel(MOTOR3_SDM_BASE, MOTOR3_SDM_V_CHANNEL);
    gptmr_start_counter(MOTOR3_SDM_CLOCK_TIMER, MOTOR3_SDM_CLOCK_CHANNEL);
    g_sdm_m3_monitor.clock_hz = timer_hz / period;
    g_sdm_m3_monitor.initialized = 1U;
}

static inline void drain(uint32_t index, SDM_Type *base, uint8_t ch, volatile int32_t *last,
                         volatile uint32_t *count, volatile uint32_t *overflow,
                         volatile uint32_t *saturation)
{
    if (cycle_capture_valid) {
        uint32_t status = cycle_status[index];
        if (status & SDM_CH_SDST_DOV_ERR_MASK) (*overflow)++;
        if (status & SDM_CH_SDST_DSAT_ERR_MASK) (*saturation)++;
        if (cycle_count[index]) *last = cycle_sample[index];
        *count += cycle_count[index];
        return;
    }
    bool capture = !g_sdm_cycle_fault_diag.latched;
    if (capture) read_begin_tick[index] = motor_rt_tick32();
    uint32_t status = sdm_get_channel_filter_status(base, ch);
    if (capture) read_status_before[index] = status;
    if (status & SDM_CH_SDST_DOV_ERR_MASK) {
        (*overflow)++;
        sdm_clean_channel_filter_status(base, ch, SDM_CH_SDST_DOV_ERR_MASK);
    }
    if (status & SDM_CH_SDST_DSAT_ERR_MASK) {
        (*saturation)++;
        sdm_clean_channel_filter_status(base, ch, SDM_CH_SDST_DSAT_ERR_MASK);
    }
    uint8_t available = sdm_get_channel_fifo_data_count(base, ch);
    if (capture) read_fifo_count[index] = available;
    while (available-- != 0U) {
        *last = sdm_get_channel_fifo_data(base, ch);
        (*count)++;
    }
    if (pwm_receive_enabled) sdm_clean_channel_filter_status(base, ch, SDM_CH_SDST_FIFO_DR_MASK);
    if (capture) {
        read_status_after[index] = sdm_get_channel_filter_status(base, ch);
        read_end_tick[index] = motor_rt_tick32();
    }
}

static void monitor_feedback(uint32_t axis, volatile sdm_monitor_t *m,
                             uint32_t previous_u, uint32_t previous_v)
{
    if (feedback[axis]->active) {
        volatile sdm_feedback_t *f = feedback[axis];
        /* This Core1 ISR is the sole running writer. Cache each diagnostic
         * value once instead of repeatedly accessing uncached SRAM. Identical
         * validity thresholds and latch semantics; no diagnostic decimation. */
        uint32_t old_u = f->stale_u, old_v = f->stale_v;
        uint32_t stale_u = (m->valid_u != previous_u) ? 0U : old_u + 1U;
        uint32_t stale_v = (m->valid_v != previous_v) ? 0U : old_v + 1U;
        if (stale_u != old_u) f->stale_u = stale_u;
        if (stale_v != old_v) f->stale_v = stale_v;
        if (stale_u > f->max_stale_u) f->max_stale_u = stale_u;
        if (stale_v > f->max_stale_v) f->max_stale_v = stale_v;
        if (stale_u >= SDM_STALE_TRIP_TICKS) f->fault_mask |= SDM_FAULT_STALE_U;
        if (stale_v >= SDM_STALE_TRIP_TICKS) f->fault_mask |= SDM_FAULT_STALE_V;
        if ((m->fifo_overflow_u != feedback_overflow_u[axis]) ||
            (m->fifo_overflow_v != feedback_overflow_v[axis])) f->fault_mask |= SDM_FAULT_OVERFLOW;
        if ((m->saturation_u != feedback_saturation_u[axis]) ||
            (m->saturation_v != feedback_saturation_v[axis])) f->fault_mask |= SDM_FAULT_SATURATION;
        int32_t last_u = m->last_u, last_v = m->last_v;
        if ((last_u > (int32_t)(SDM_NATIVE_FULL_SCALE / 2U)) ||
            (last_u < -(int32_t)(SDM_NATIVE_FULL_SCALE / 2U)) ||
            (last_v > (int32_t)(SDM_NATIVE_FULL_SCALE / 2U)) ||
            (last_v < -(int32_t)(SDM_NATIVE_FULL_SCALE / 2U))) f->fault_mask |= SDM_FAULT_HALF_SCALE;
    }
}

void motor_sdm_m0_monitor_sample(void)
{
    volatile sdm_monitor_t *m = &g_sdm_m0_monitor;
    if (!m->initialized) return;
    uint32_t previous_u = m->valid_u, previous_v = m->valid_v;
    drain(0U, MOTOR0_SDM_BASE, MOTOR0_SDM_U_CHANNEL, &m->last_u, &m->valid_u, &m->fifo_overflow_u, &m->saturation_u);
    drain(1U, MOTOR0_SDM_BASE, MOTOR0_SDM_V_CHANNEL, &m->last_v, &m->valid_v, &m->fifo_overflow_v, &m->saturation_v);
    monitor_feedback(0U, m, previous_u, previous_v);
    m->cycles++;
    bool capture_spike = false;
    if (m->trace_enabled && (((m->cycles % SDM_TRACE_DECIMATION) == 0U) || capture_spike)) {
        uint32_t index = m->trace_write;
        volatile sdm_trace_sample_t *s = &m->trace[index];
        s->sdm_u = m->last_u;
        s->sdm_v = m->last_v;
        /* No parallel current ADC in SDM mode; retain trace ABI as zero. */
        if (!motor_current_uses_sdm(0U)) {
            s->adc_u = (int32_t)MCL_GET_ADC_12BIT_VALID_DATA(
                adc_buff[0][PMSM_BLDC_ADC_TRG_MOTOR0 * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS]) - (int32_t)adc_u_midpoint_motor0;
            s->adc_v = (int32_t)MCL_GET_ADC_12BIT_VALID_DATA(
                adc_buff[0][PMSM_BLDC_ADC_TRG_MOTOR0 * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS + 1U]) - (int32_t)adc_v_midpoint_motor0;
        } else {
            s->adc_u = s->adc_v = 0;
        }
        s->cycle = m->cycles;
        m->trace_write = (index + 1U) % SDM_TRACE_SIZE;
        if (m->trace_count < SDM_TRACE_SIZE) m->trace_count++;
        if (capture_spike) m->trace_enabled = 0U;
    }
}

bool motor_sdm_calibrate_zero(uint32_t axis)
{
    if (axis >= MOTOR_AXIS_COUNT) return false;
    volatile sdm_feedback_t *f = feedback[axis];
    volatile sdm_monitor_t *m = monitors[axis];
    int64_t sum_u = 0, sum_v = 0;
    int32_t min_u = INT32_MAX, max_u = INT32_MIN;
    int32_t min_v = INT32_MAX, max_v = INT32_MIN;
    f->selected_source = motor_current_uses_sdm(axis) ? MOTOR_CURRENT_FEEDBACK_SDM : MOTOR_CURRENT_FEEDBACK_ADC;
    f->active = 0U;
    f->calibrated = 0U;
    f->zero_samples_u = f->zero_samples_v = 0U;
    if (!m->initialized) { f->fault_mask |= SDM_FAULT_CALIBRATION; return false; }
    /* Called with PWM forced off and before the control IRQ is enabled.
     * Drain retained FIFO data, then discard settling data. */
    for (uint32_t t = 0U; t < SDM_ZERO_SETTLE_POLLS; t++) {
        sample_axis[axis]();
        board_delay_us(SDM_ZERO_POLL_INTERVAL_US);
    }
    for (uint32_t t = 0U; t < SDM_ZERO_MAX_POLLS; t++) {
        uint32_t previous_u = m->valid_u, previous_v = m->valid_v;
        sample_axis[axis]();
        if ((m->valid_u != previous_u) && (f->zero_samples_u < SDM_ZERO_SAMPLES)) {
            int32_t x = m->last_u;
            sum_u += x;
            if (x < min_u) min_u = x;
            if (x > max_u) max_u = x;
            f->zero_samples_u++;
        }
        if ((m->valid_v != previous_v) && (f->zero_samples_v < SDM_ZERO_SAMPLES)) {
            int32_t x = m->last_v;
            sum_v += x;
            if (x < min_v) min_v = x;
            if (x > max_v) max_v = x;
            f->zero_samples_v++;
        }
        if ((f->zero_samples_u == SDM_ZERO_SAMPLES) &&
            (f->zero_samples_v == SDM_ZERO_SAMPLES)) break;
        board_delay_us(SDM_ZERO_POLL_INTERVAL_US);
    }
    if ((f->zero_samples_u != SDM_ZERO_SAMPLES) ||
        (f->zero_samples_v != SDM_ZERO_SAMPLES)) {
        f->fault_mask |= SDM_FAULT_CALIBRATION;
        return false;
    }
    f->zero_u = (int32_t)(sum_u / SDM_ZERO_SAMPLES);
    f->zero_v = (int32_t)(sum_v / SDM_ZERO_SAMPLES);
    if ((f->zero_u > (int32_t)SDM_ZERO_MAX_ABS_COUNT) ||
        (f->zero_u < -(int32_t)SDM_ZERO_MAX_ABS_COUNT) ||
        (f->zero_v > (int32_t)SDM_ZERO_MAX_ABS_COUNT) ||
        (f->zero_v < -(int32_t)SDM_ZERO_MAX_ABS_COUNT) ||
        ((int64_t)max_u - min_u > (int64_t)SDM_ZERO_MAX_SPAN_COUNT) ||
        ((int64_t)max_v - min_v > (int64_t)SDM_ZERO_MAX_SPAN_COUNT)) {
        f->fault_mask |= SDM_FAULT_CALIBRATION;
        return false;
    }
    f->calibrated = 1U;
    return f->fault_mask == 0U;
}

bool motor_sdm_feedback_active(uint32_t axis)
{
    return axis < MOTOR_AXIS_COUNT && feedback[axis]->active;
}

bool motor_sdm_feedback_valid(uint32_t axis)
{
    return (axis < MOTOR_AXIS_COUNT) && feedback[axis]->calibrated && (feedback[axis]->fault_mask == 0U);
}

uint32_t motor_sdm_feedback_fault_mask(uint32_t axis)
{
    return axis < MOTOR_AXIS_COUNT ? feedback[axis]->fault_mask : SDM_FAULT_CALIBRATION;
}

bool motor_sdm_feedback_start(uint32_t axis)
{
    if (!motor_sdm_feedback_valid(axis) || !motor_sdm_pwm_ready(axis)) return false;
    /* Preserve a fault latch across all subsequent enable attempts. */
    if (!feedback[axis]->active) {
        /* FIFO ownership remains in the selected control ISR after calibration. */
        feedback_overflow_u[axis] = monitors[axis]->fifo_overflow_u;
        feedback_overflow_v[axis] = monitors[axis]->fifo_overflow_v;
        feedback_saturation_u[axis] = monitors[axis]->saturation_u;
        feedback_saturation_v[axis] = monitors[axis]->saturation_v;
        feedback[axis]->stale_u = feedback[axis]->stale_v = 0U;
        feedback[axis]->active = 1U;
    }
    return true;
}

void motor_sdm_feedback_stop(uint32_t axis)
{
    if (axis < MOTOR_AXIS_COUNT) feedback[axis]->active = 0U;
}

static hpm_mcl_stat_t sdm_value_get(uint32_t axis, mcl_analog_chn_t chn, int32_t *value)
{
    if (!value || !motor_sdm_feedback_valid(axis)) return mcl_fail;
    switch (chn) {
    case analog_a_current:
        *value = monitors[axis]->last_u - feedback[axis]->zero_u;
        feedback[axis]->value_calls_u++;
        break;
    case analog_b_current:
        *value = monitors[axis]->last_v - feedback[axis]->zero_v;
        feedback[axis]->value_calls_v++;
        break;
    default: return mcl_fail;
    }
    return mcl_success;
}


/* MCL requires one callback per motor; all share the same guarded driver. */
hpm_mcl_stat_t motor_sdm_m0_value_get(mcl_analog_chn_t chn, int32_t *value)
{ return sdm_value_get(0U, chn, value); }
hpm_mcl_stat_t motor_sdm_m1_value_get(mcl_analog_chn_t chn, int32_t *value)
{ return sdm_value_get(1U, chn, value); }
hpm_mcl_stat_t motor_sdm_m2_value_get(mcl_analog_chn_t chn, int32_t *value)
{ return sdm_value_get(2U, chn, value); }
hpm_mcl_stat_t motor_sdm_m3_value_get(mcl_analog_chn_t chn, int32_t *value)
{ return sdm_value_get(3U, chn, value); }
bool motor_sdm_m0_calibrate_zero(void) { return motor_sdm_calibrate_zero(0U); }
bool motor_sdm_m0_feedback_valid(void) { return motor_sdm_feedback_valid(0U); }
bool motor_sdm_m0_feedback_start(void) { return motor_sdm_feedback_start(0U); }
void motor_sdm_m0_feedback_stop(void) { motor_sdm_feedback_stop(0U); }

void motor_sdm_monitor_trace_enable(uint32_t enable)
{
    volatile sdm_monitor_t *m = &g_sdm_m0_monitor;
    if (enable) {
        m->trace_count = 0U;
        m->trace_write = 0U;
    }
    m->trace_enabled = enable ? 1U : 0U;
}

void motor_sdm_m1_monitor_sample(void)
{
    volatile sdm_monitor_t *m = &g_sdm_m1_monitor;
    if (!m->initialized) return;
    uint32_t previous_u = m->valid_u, previous_v = m->valid_v;
    drain(2U, MOTOR1_SDM_BASE, MOTOR1_SDM_U_CHANNEL, &m->last_u, &m->valid_u, &m->fifo_overflow_u, &m->saturation_u);
    drain(3U, MOTOR1_SDM_BASE, MOTOR1_SDM_V_CHANNEL, &m->last_v, &m->valid_v, &m->fifo_overflow_v, &m->saturation_v);
    monitor_feedback(1U, m, previous_u, previous_v);
    m->cycles++;
    bool capture_spike = false;
    if (m->trace_enabled && (((m->cycles % SDM_TRACE_DECIMATION) == 0U) || capture_spike)) {
        uint32_t index = m->trace_write;
        volatile sdm_trace_sample_t *s = &m->trace[index];
        s->sdm_u = m->last_u;
        s->sdm_v = m->last_v;
        /* No parallel current ADC in SDM mode; retain trace ABI as zero. */
        if (!motor_current_uses_sdm(1U)) {
            s->adc_u = (int32_t)MCL_GET_ADC_12BIT_VALID_DATA(
                adc_buff[1][PMSM_BLDC_ADC_TRG_MOTOR1 * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS]) - (int32_t)adc_u_midpoint_motor1;
            s->adc_v = (int32_t)MCL_GET_ADC_12BIT_VALID_DATA(
                adc_buff[1][PMSM_BLDC_ADC_TRG_MOTOR1 * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS + 1U]) - (int32_t)adc_v_midpoint_motor1;
        } else {
            s->adc_u = s->adc_v = 0;
        }
        s->cycle = m->cycles;
        m->trace_write = (index + 1U) % SDM_TRACE_SIZE;
        if (m->trace_count < SDM_TRACE_SIZE) m->trace_count++;
        if (capture_spike) m->trace_enabled = 0U;
    }
}

void motor_sdm_m1_monitor_trace_enable(uint32_t enable)
{
    volatile sdm_monitor_t *m = &g_sdm_m1_monitor;
    if (enable) {
        m->trace_count = 0U;
        m->trace_write = 0U;
    }
    m->trace_enabled = enable ? 1U : 0U;
}

void motor_sdm_m2_monitor_sample(void)
{
    volatile sdm_monitor_t *m = &g_sdm_m2_monitor;
    if (!m->initialized) return;
    uint32_t previous_u = m->valid_u, previous_v = m->valid_v;
    drain(4U, MOTOR2_SDM_BASE, MOTOR2_SDM_U_CHANNEL, &m->last_u, &m->valid_u, &m->fifo_overflow_u, &m->saturation_u);
    drain(5U, MOTOR2_SDM_BASE, MOTOR2_SDM_V_CHANNEL, &m->last_v, &m->valid_v, &m->fifo_overflow_v, &m->saturation_v);
    monitor_feedback(2U, m, previous_u, previous_v);
    m->cycles++;
    if (m->trace_enabled && ((m->cycles % SDM_TRACE_DECIMATION) == 0U)) {
        uint32_t index = m->trace_write;
        volatile sdm_trace_sample_t *s = &m->trace[index];
        s->sdm_u = m->last_u;
        s->sdm_v = m->last_v;
        /* No parallel current ADC in SDM mode; retain trace ABI as zero. */
        if (!motor_current_uses_sdm(2U)) {
            s->adc_u = (int32_t)MCL_GET_ADC_12BIT_VALID_DATA(
                adc_buff[2][PMSM_BLDC_ADC_TRG_MOTOR2 * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS]) - (int32_t)adc_u_midpoint_motor2;
            s->adc_v = (int32_t)MCL_GET_ADC_12BIT_VALID_DATA(
                adc_buff[2][PMSM_BLDC_ADC_TRG_MOTOR2 * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS + 1U]) - (int32_t)adc_v_midpoint_motor2;
        } else {
            s->adc_u = s->adc_v = 0;
        }
        s->cycle = m->cycles;
        m->trace_write = (index + 1U) % SDM_TRACE_SIZE;
        if (m->trace_count < SDM_TRACE_SIZE) m->trace_count++;
    }
}

void motor_sdm_m2_monitor_trace_enable(uint32_t enable)
{
    volatile sdm_monitor_t *m = &g_sdm_m2_monitor;
    if (enable) {
        m->trace_count = 0U;
        m->trace_write = 0U;
    }
    m->trace_enabled = enable ? 1U : 0U;
}

void motor_sdm_m3_monitor_sample(void)
{
    volatile sdm_monitor_t *m = &g_sdm_m3_monitor;
    if (!m->initialized) return;
    uint32_t previous_u = m->valid_u, previous_v = m->valid_v;
    drain(6U, MOTOR3_SDM_BASE, MOTOR3_SDM_U_CHANNEL, &m->last_u, &m->valid_u, &m->fifo_overflow_u, &m->saturation_u);
    drain(7U, MOTOR3_SDM_BASE, MOTOR3_SDM_V_CHANNEL, &m->last_v, &m->valid_v, &m->fifo_overflow_v, &m->saturation_v);
    monitor_feedback(3U, m, previous_u, previous_v);
    m->cycles++;
    if (m->trace_enabled && ((m->cycles % SDM_TRACE_DECIMATION) == 0U)) {
        uint32_t index = m->trace_write;
        volatile sdm_trace_sample_t *s = &m->trace[index];
        s->sdm_u = m->last_u;
        s->sdm_v = m->last_v;
        /* No parallel current ADC in SDM mode; retain trace ABI as zero. */
        if (!motor_current_uses_sdm(3U)) {
            s->adc_u = (int32_t)MCL_GET_ADC_12BIT_VALID_DATA(
                adc_buff[3][PMSM_BLDC_ADC_TRG_MOTOR3 * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS]) - (int32_t)adc_u_midpoint_motor3;
            s->adc_v = (int32_t)MCL_GET_ADC_12BIT_VALID_DATA(
                adc_buff[3][PMSM_BLDC_ADC_TRG_MOTOR3 * PMSM_BLDC_ADC_TRIGGER_STRIDE_WORDS + 1U]) - (int32_t)adc_v_midpoint_motor3;
        } else {
            s->adc_u = s->adc_v = 0;
        }
        s->cycle = m->cycles;
        m->trace_write = (index + 1U) % SDM_TRACE_SIZE;
        if (m->trace_count < SDM_TRACE_SIZE) m->trace_count++;
    }
}

void motor_sdm_m3_monitor_trace_enable(uint32_t enable)
{
    volatile sdm_monitor_t *m = &g_sdm_m3_monitor;
    if (enable) {
        m->trace_count = 0U;
        m->trace_write = 0U;
    }
    m->trace_enabled = enable ? 1U : 0U;
}
#else
volatile sdm_pwm_cycle_stats_t g_sdm_pwm_cycle_stats;
void motor_sdm_pwm_receive_config(bool enable) { (void)enable; }
void motor_sdm_cycle_begin(void) { }
void motor_sdm_pwm_cycle_check(void) { }
bool motor_sdm_pwm_ready(uint32_t axis) { (void)axis; return false; }
bool motor_sdm_calibrate_zero(uint32_t axis) { (void)axis; return false; }
bool motor_sdm_feedback_start(uint32_t axis) { (void)axis; return false; }
void motor_sdm_feedback_stop(uint32_t axis) { (void)axis; }
bool motor_sdm_feedback_valid(uint32_t axis) { (void)axis; return false; }
bool motor_sdm_feedback_active(uint32_t axis) { (void)axis; return false; }
uint32_t motor_sdm_feedback_fault_mask(uint32_t axis) { (void)axis; return 1U; }
hpm_mcl_stat_t motor_sdm_m1_value_get(mcl_analog_chn_t chn, int32_t *value)
{ (void)chn; (void)value; return mcl_fail; }
hpm_mcl_stat_t motor_sdm_m2_value_get(mcl_analog_chn_t chn, int32_t *value)
{ (void)chn; (void)value; return mcl_fail; }
hpm_mcl_stat_t motor_sdm_m3_value_get(mcl_analog_chn_t chn, int32_t *value)
{ (void)chn; (void)value; return mcl_fail; }
bool motor_sdm_m0_calibrate_zero(void) { return false; }
bool motor_sdm_m0_feedback_start(void) { return false; }
void motor_sdm_m0_feedback_stop(void) { }
bool motor_sdm_m0_feedback_valid(void) { return false; }
hpm_mcl_stat_t motor_sdm_m0_value_get(mcl_analog_chn_t chn, int32_t *value)
{ (void)chn; (void)value; return mcl_fail; }
volatile sdm_monitor_t g_sdm_m0_monitor;
volatile sdm_monitor_t g_sdm_m1_monitor;
volatile sdm_monitor_t g_sdm_m2_monitor;
volatile sdm_monitor_t g_sdm_m3_monitor;
void motor_sdm_m0_monitor_init(void) { }
void motor_sdm_m0_monitor_sample(void) { }
void motor_sdm_monitor_trace_enable(uint32_t enable) { (void)enable; }
void motor_sdm_m1_monitor_init(void) { }
void motor_sdm_m1_monitor_sample(void) { }
void motor_sdm_m1_monitor_trace_enable(uint32_t enable) { (void)enable; }
void motor_sdm_m2_monitor_init(void) { }
void motor_sdm_m2_monitor_sample(void) { }
void motor_sdm_m2_monitor_trace_enable(uint32_t enable) { (void)enable; }
void motor_sdm_m3_monitor_init(void) { }
void motor_sdm_m3_monitor_sample(void) { }
void motor_sdm_m3_monitor_trace_enable(uint32_t enable) { (void)enable; }
#endif
