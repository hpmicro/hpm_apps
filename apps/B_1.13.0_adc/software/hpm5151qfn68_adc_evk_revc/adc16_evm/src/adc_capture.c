#include "adc_capture.h"

#include <stdio.h>
#include <string.h>

#include "adc_board_descriptor.h"
#include "board.h"
#include "hpm_adc16_drv.h"
#include "hpm_pwm_drv.h"
#include "hpm_trgm_drv.h"
#include "hpm_trgmmux_src.h"

#define ADC_CAPTURE_DMA_RING_CAPACITY      (65536U)
#define ADC_CAPTURE_PWM_COUNTER            (0U)
#define ADC_CAPTURE_PWM_COMPARE            BOARD_APP_ADC_PMT_PWM_REFCH_A
#define ADC_CAPTURE_PRIME_DURATION_US       (50000U)
#define ADC_CAPTURE_PRIME_MIN_SAMPLES       (256U)
#define ADC_CAPTURE_PRIME_MAX_SAMPLES       ADC_CAPTURE_DMA_RING_CAPACITY
#define ADC_CAPTURE_CONDITIONING_MS         (100U)
#define ADC_CAPTURE_ADC0_CH6_SEQUENCE_PRIME_MS (1U)
#define ADC_CAPTURE_ADC0_CH6_PRIME_CHANNEL     (5U)

/*
 * Streaming ring buffer.
 *
 * The HPM5151 linker places .fast in the 256 KiB ILM. Sequence DMA writes
 * raw 16-bit results into this ring while the main loop uploads completed
 * regions over USB Bulk. SEQ_WR_ADDR and SEQ_CFG0.CYCLE provide the producer
 * position. The consumer position is maintained independently in software.
 */
__attribute__((section(".fast"), aligned(ADC_SOC_DMA_ADDR_ALIGNMENT)))
static volatile uint16_t s_snapshot_buffer[
    ADC_CAPTURE_DMA_RING_CAPACITY];

static ADC16_Type *s_adc;
static ADC16_Type *s_adc_slave;
static uint64_t s_raw_sample_target;
static uint64_t s_discard_raw_samples;
static uint32_t s_prime_output_samples;
static uint64_t s_produced_raw_samples;
static uint64_t s_consumed_raw_samples;
static uint32_t s_last_dma_index;
static uint8_t s_last_dma_cycle;
static uint8_t s_software_average;
static bool s_signed_differential;
static bool s_differential;
static bool s_sampling;
static bool s_snapshot_ready;
static bool s_power_on_channel_conditioning_pending;
static uint32_t s_overrun_count;
static uint32_t s_hardware_error_count;
static uint16_t s_pending_events;

static uint8_t oversampling_factor_to_exponent(uint8_t factor)
{
    uint8_t exponent = 0U;

    while (factor > 1U) {
        factor >>= 1U;
        exponent++;
    }
    return exponent;
}

static hpm_stat_t reapply_capture_channel(
    ADC16_Type *adc,
    uint8_t channel,
    const adc_runtime_config_t *config)
{
    adc16_channel_config_t channel_config;
    adc16_seq_config_t sequence_config;
    hpm_stat_t status;

    adc16_get_channel_default_config(&channel_config);
    channel_config.ch = channel;
    channel_config.sample_cycle = config->sample_cycles;
#if defined(HPM_IP_FEATURE_ADC16_HAS_ADC_LOOP) && HPM_IP_FEATURE_ADC16_HAS_ADC_LOOP
    channel_config.adc_loop_exp =
        config->oversampling_mode == adc_oversampling_hardware
            ? oversampling_factor_to_exponent(
                  config->oversampling_factor)
            : 0U;
#endif
    status = adc16_init_channel(adc, &channel_config);
    if (status != status_success) {
        return status;
    }

    memset(&sequence_config, 0, sizeof(sequence_config));
    sequence_config.seq_len = 1U;
    sequence_config.restart_en = false;
    sequence_config.cont_en = false;
    sequence_config.sw_trig_en = false;
    sequence_config.hw_trig_en = true;
    sequence_config.queue[0].ch = channel;
    sequence_config.queue[0].seq_int_en = false;
    return adc16_set_seq_config(adc, &sequence_config);
}

static uint8_t adc_trigger_output(uint8_t adc_index)
{
    static const uint8_t outputs[ADC_BOARD_ADC_COUNT] = {
        TRGM_TRGOCFG_ADC0_STRGI,
        TRGM_TRGOCFG_ADC1_STRGI,
        TRGM_TRGOCFG_ADC2_STRGI,
        TRGM_TRGOCFG_ADC3_STRGI,
    };

    return outputs[adc_index];
}

static void configure_trigger_route(uint8_t adc_index)
{
    trgm_output_t output;

    output.invert = false;
    output.type = trgm_output_same_as_input;
    output.input = BOARD_TRGM_SRC_PWM_CH;
    trgm_output_config(BOARD_APP_ADC_TRIG_TRGM,
                       adc_trigger_output(adc_index),
                       &output);
}

static hpm_stat_t configure_trigger_source(uint32_t sample_rate_hz,
                                           uint32_t *actual_rate_hz)
{
    pwm_cmp_config_t compare;
    pwm_output_channel_t channel;
    uint32_t pwm_clock_hz = clock_get_frequency(clock_pwm0);
    uint32_t period_ticks;

    if (sample_rate_hz == 0U || pwm_clock_hz < sample_rate_hz) {
        return status_invalid_argument;
    }
    period_ticks = pwm_clock_hz / sample_rate_hz;
    if (period_ticks < 2U) {
        return status_invalid_argument;
    }

    pwm_stop_counter(BOARD_APP_ADC_TRIG_PWM);
    pwm_set_reload(BOARD_APP_ADC_TRIG_PWM,
                   ADC_CAPTURE_PWM_COUNTER,
                   period_ticks - 1U);

    memset(&compare, 0, sizeof(compare));
    compare.enable_ex_cmp = false;
    compare.mode = pwm_cmp_mode_output_compare;
    compare.update_trigger = pwm_shadow_register_update_on_shlk;
    compare.cmp = (period_ticks / 2U) - 1U;
    pwm_config_cmp(BOARD_APP_ADC_TRIG_PWM,
                   ADC_CAPTURE_PWM_COMPARE,
                   &compare);

    channel.cmp_start_index = ADC_CAPTURE_PWM_COMPARE;
    channel.cmp_end_index = ADC_CAPTURE_PWM_COMPARE;
    channel.invert_output = false;
    pwm_config_output_channel(BOARD_APP_ADC_TRIG_PWM,
                              ADC_CAPTURE_PWM_COMPARE,
                              &channel);
    pwm_issue_shadow_register_lock_event(BOARD_APP_ADC_TRIG_PWM);

    *actual_rate_hz = pwm_clock_hz / period_ticks;
    return status_success;
}

static void stop_hardware_capture(void)
{
    pwm_stop_counter(BOARD_APP_ADC_TRIG_PWM);
    if (s_adc != NULL) {
        adc16_seq_disable_hw_trigger(s_adc);
    }
    if (s_adc_slave != NULL) {
        adc16_seq_disable_hw_trigger(s_adc_slave);
    }
    s_sampling = false;
}

static uint64_t refresh_produced_samples(void)
{
    const uint32_t error_mask =
        adc16_event_dma_fifo_full | adc16_event_seq_hw_conflict;
    uint32_t status;
    uint32_t dma_index;
    uint32_t delta;
    uint8_t dma_cycle;
    uint8_t verify_cycle;

    if (s_adc == NULL || !s_snapshot_ready) {
        return 0U;
    }

    status = adc16_get_status_flags(s_adc);
    if ((status & error_mask) != 0U) {
        adc16_clear_status_flags(s_adc, status & error_mask);
        s_hardware_error_count++;
        s_pending_events |= adc_capture_event_hardware_error;
    }

    if ((status & adc16_event_seq_dma_abort) != 0U) {
        adc16_clear_status_flags(s_adc, adc16_event_seq_dma_abort);
    }

    if (!s_sampling) {
        return s_produced_raw_samples;
    }

    /*
     * Read the cycle bit around the write pointer. If DMA wraps between the
     * two reads, repeat so index and cycle describe the same producer state.
     */
    do {
        dma_cycle =
            (uint8_t)ADC16_SEQ_CFG0_CYCLE_GET(s_adc->SEQ_CFG0);
        dma_index =
            ADC16_SEQ_WR_ADDR_SEQ_WR_POINTER_GET(s_adc->SEQ_WR_ADDR);
        verify_cycle =
            (uint8_t)ADC16_SEQ_CFG0_CYCLE_GET(s_adc->SEQ_CFG0);
    } while (dma_cycle != verify_cycle);

    if (dma_index >= ADC_CAPTURE_DMA_RING_CAPACITY) {
        s_hardware_error_count++;
        s_pending_events |= adc_capture_event_hardware_error;
        stop_hardware_capture();
        return s_produced_raw_samples;
    }

    if (dma_cycle != s_last_dma_cycle) {
        delta = (ADC_CAPTURE_DMA_RING_CAPACITY - s_last_dma_index)
                + dma_index;
    } else if (dma_index >= s_last_dma_index) {
        delta = dma_index - s_last_dma_index;
    } else {
        /*
         * A backwards pointer without a cycle transition means software did
         * not observe at least one complete wrap. Mark it as an overrun.
         */
        delta = (ADC_CAPTURE_DMA_RING_CAPACITY - s_last_dma_index)
                + dma_index;
        s_overrun_count++;
        s_pending_events |= adc_capture_event_overrun;
    }

    s_last_dma_index = dma_index;
    s_last_dma_cycle = dma_cycle;
    s_produced_raw_samples += delta;

    /*
     * Do not expose the first conversions after a channel/sequence change.
     * They pre-charge the ADC sampling network and absorb trigger/DMA startup
     * transients before the samples used for FFT and THD are retained.
     */
    if (s_consumed_raw_samples < s_discard_raw_samples
        && s_produced_raw_samples >= s_discard_raw_samples) {
        s_consumed_raw_samples = s_discard_raw_samples;
    }

    if (s_produced_raw_samples >= s_raw_sample_target) {
        stop_hardware_capture();
        s_produced_raw_samples = s_raw_sample_target;
        printf("[ADC STREAM] Requested capture complete: raw=%llu\n",
               (unsigned long long)s_raw_sample_target);
    }

    if (s_produced_raw_samples - s_consumed_raw_samples
        > ADC_CAPTURE_DMA_RING_CAPACITY) {
        s_overrun_count++;
        s_pending_events |= adc_capture_event_overrun;
        s_consumed_raw_samples =
            s_produced_raw_samples - ADC_CAPTURE_DMA_RING_CAPACITY;
        if (s_software_average > 1U) {
            uint64_t remainder =
                s_consumed_raw_samples % s_software_average;
            if (remainder != 0U) {
                s_consumed_raw_samples +=
                    s_software_average - remainder;
            }
        }
    }
    return s_produced_raw_samples;
}

static uint16_t consume_one_output_sample(void)
{
    int32_t accumulator = 0;

    for (uint8_t i = 0U; i < s_software_average; i++) {
        uint32_t ring_index =
            (uint32_t)(s_consumed_raw_samples
                       % ADC_CAPTURE_DMA_RING_CAPACITY);
        uint16_t sample = s_snapshot_buffer[ring_index];

        /* Decode two's complement before averaging across zero. */
        accumulator += s_signed_differential && sample >= 0x8000U
            ? (int32_t)sample - 0x10000L : (int32_t)sample;
        s_consumed_raw_samples++;
    }

    int32_t rounding = s_software_average / 2U;
    return (uint16_t)((accumulator + (accumulator < 0 ? -rounding : rounding))
                     / (int32_t)s_software_average);
}

void adc_capture_init(void)
{
    s_adc = NULL;
    s_adc_slave = NULL;
    s_raw_sample_target = 0U;
    s_discard_raw_samples = 0U;
    s_prime_output_samples = 0U;
    s_produced_raw_samples = 0U;
    s_consumed_raw_samples = 0U;
    s_last_dma_index = 0U;
    s_last_dma_cycle = 0U;
    s_software_average = 1U;
    s_signed_differential = false;
    s_differential = false;
    s_sampling = false;
    s_snapshot_ready = false;
    s_power_on_channel_conditioning_pending = true;
    s_overrun_count = 0U;
    s_hardware_error_count = 0U;
    s_pending_events = adc_capture_event_none;
}

hpm_stat_t adc_capture_start(const adc_runtime_config_t *config,
                             uint32_t output_sample_count)
{
    const adc_instance_descriptor_t *primary;
    const adc_instance_descriptor_t *secondary = NULL;
    adc16_dma_config_t dma;
    uint64_t requested_raw_samples;
    uint32_t trigger_rate_hz;
    uint32_t actual_rate_hz;
    uint32_t system_address;
    uint32_t conditioning_ms = ADC_CAPTURE_CONDITIONING_MS;
    uint8_t conditioning_channel;
    hpm_stat_t status;

    if (config == NULL || output_sample_count == 0U
        || s_sampling || s_snapshot_ready) {
        return status_invalid_argument;
    }
    primary = adc_board_get_adc(config->positive_adc);
    if (primary == NULL) {
        return status_invalid_argument;
    }
    if (config->sampling_mode == adc_sampling_differential) {
        secondary = adc_board_get_adc(config->negative_adc);
        if (secondary == NULL) {
            return status_invalid_argument;
        }
    }

    s_adc = primary->base;
    s_adc_slave = secondary != NULL ? secondary->base : NULL;
    s_differential =
        config->sampling_mode == adc_sampling_differential;
    s_signed_differential = config->sampling_mode == adc_sampling_differential
        && (config->flags & ADC_CONFIG_DIFF_MODE_MASK) == ADC_DIFF_MODE_SIGNED;
    s_software_average =
        config->oversampling_mode == adc_oversampling_software
            ? config->oversampling_factor
            : 1U;
    requested_raw_samples =
        (uint64_t)output_sample_count * s_software_average;
    s_prime_output_samples =
        (uint32_t)(((uint64_t)config->sample_rate_hz
                    * ADC_CAPTURE_PRIME_DURATION_US)
                   / 1000000ULL);
    if (s_prime_output_samples < ADC_CAPTURE_PRIME_MIN_SAMPLES) {
        s_prime_output_samples = ADC_CAPTURE_PRIME_MIN_SAMPLES;
    } else if (s_prime_output_samples
               > ADC_CAPTURE_PRIME_MAX_SAMPLES) {
        s_prime_output_samples = ADC_CAPTURE_PRIME_MAX_SAMPLES;
    }
    s_discard_raw_samples =
        (uint64_t)s_prime_output_samples
        * s_software_average;
    s_raw_sample_target =
        requested_raw_samples + s_discard_raw_samples;
    trigger_rate_hz = config->sample_rate_hz * s_software_average;

    status = configure_trigger_source(trigger_rate_hz, &actual_rate_hz);
    if (status != status_success) {
        s_adc = NULL;
        s_adc_slave = NULL;
        return status;
    }
    configure_trigger_route(config->positive_adc);
    if (secondary != NULL) {
        configure_trigger_route(config->negative_adc);
    }

#if defined(HPM_IP_FEATURE_ADC16_HAS_DMA_SEQ16BIT) \
    && HPM_IP_FEATURE_ADC16_HAS_DMA_SEQ16BIT
    adc16_enable_seq_dma_16bit(s_adc);
#else
#error "ADC streaming capture requires ADC16 sequence DMA"
#endif
    system_address = core_local_mem_to_sys_address(
        BOARD_RUNNING_CORE, (uint32_t)s_snapshot_buffer);
    memset(&dma, 0, sizeof(dma));
    dma.start_addr = (uint32_t *)system_address;
    dma.buff_len_in_2bytes = ADC_CAPTURE_DMA_RING_CAPACITY;
    dma.stop_en = false;
    dma.stop_pos = ADC_CAPTURE_DMA_RING_CAPACITY - 1U;
    status = adc16_init_seq_dma(s_adc, &dma);
    if (status != status_success) {
        s_adc = NULL;
        s_adc_slave = NULL;
        return status;
    }

    conditioning_channel = config->positive_channel;
    /*
     * On HPM5151, the first sequence-mode acquisition after a true power-on
     * can leave ADC0/CH6 (PC01) at approximately -84 dB THD even though the
     * documented registers, calibration and transport are correct. Register
     * writes, delays and a read-mode conversion do not clear the condition;
     * a short sequence-mode conversion on another channel does. Prime CH5
     * for 1 ms once per boot, reset sequence DMA, then acquire CH6. This
     * restored the measured cold-start THD to -98.72 dB.
     */
    if (s_power_on_channel_conditioning_pending
        && config->sampling_mode == adc_sampling_single_ended
        && config->positive_adc == 0U
        && config->positive_channel == 6U) {
        if (!adc_board_configure_analog_pin(
                0U, ADC_CAPTURE_ADC0_CH6_PRIME_CHANNEL)) {
            s_adc = NULL;
            s_adc_slave = NULL;
            return status_invalid_argument;
        }
        status = reapply_capture_channel(
            s_adc, ADC_CAPTURE_ADC0_CH6_PRIME_CHANNEL, config);
        if (status != status_success) {
            s_adc = NULL;
            s_adc_slave = NULL;
            return status;
        }
        conditioning_channel = ADC_CAPTURE_ADC0_CH6_PRIME_CHANNEL;
        conditioning_ms = ADC_CAPTURE_ADC0_CH6_SEQUENCE_PRIME_MS;
        printf("[ADC STREAM] Cold-start sequence prime: ADC0 CH%u for %u ms "
               "before CH6\n",
               conditioning_channel,
               (unsigned int)conditioning_ms);
    }

    /*
     * A true power-on previously produced poorer first-capture distortion
     * until the user completed another capture and returned to the desired
     * channel. Reproduce the useful part of that sequence internally: run
     * the selected channel long enough to establish the ADC input network,
     * then stop the trigger and reset the sequence DMA before retaining any
     * data. This is deliberately a separate acquisition cycle rather than
     * only skipping samples from the beginning of the retained cycle.
     */
    adc16_clear_status_flags(s_adc, 0xFFFFFFFFUL);
    adc16_seq_enable_hw_trigger(s_adc);
    if (s_adc_slave != NULL) {
        adc16_clear_status_flags(s_adc_slave, 0xFFFFFFFFUL);
        adc16_seq_enable_hw_trigger(s_adc_slave);
    }
    pwm_start_counter(BOARD_APP_ADC_TRIG_PWM);
    board_delay_ms(conditioning_ms);
    pwm_stop_counter(BOARD_APP_ADC_TRIG_PWM);
    adc16_seq_disable_hw_trigger(s_adc);
    if (s_adc_slave != NULL) {
        adc16_seq_disable_hw_trigger(s_adc_slave);
    }
    adc16_clear_status_flags(s_adc, 0xFFFFFFFFUL);
    if (s_adc_slave != NULL) {
        adc16_clear_status_flags(s_adc_slave, 0xFFFFFFFFUL);
    }
    status = reapply_capture_channel(
        s_adc, config->positive_channel, config);
    if (status != status_success) {
        s_adc = NULL;
        s_adc_slave = NULL;
        return status;
    }
    if (s_adc_slave != NULL) {
        status = reapply_capture_channel(
            s_adc_slave, config->negative_channel, config);
        if (status != status_success) {
            s_adc = NULL;
            s_adc_slave = NULL;
            return status;
        }
    }
    status = adc16_init_seq_dma(s_adc, &dma);
    if (status != status_success) {
        s_adc = NULL;
        s_adc_slave = NULL;
        return status;
    }
    printf("[ADC STREAM] Conditioning capture complete: %u ms\n",
           (unsigned int)conditioning_ms);
    s_power_on_channel_conditioning_pending = false;

    s_produced_raw_samples = 0U;
    s_consumed_raw_samples = 0U;
    s_overrun_count = 0U;
    s_hardware_error_count = 0U;
    s_pending_events = adc_capture_event_none;
    s_snapshot_ready = true;
    adc16_clear_status_flags(s_adc, 0xFFFFFFFFUL);
    adc16_seq_enable_hw_trigger(s_adc);
    if (s_adc_slave != NULL) {
        adc16_seq_enable_hw_trigger(s_adc_slave);
    }

    s_last_dma_index =
        ADC16_SEQ_WR_ADDR_SEQ_WR_POINTER_GET(s_adc->SEQ_WR_ADDR);
    s_last_dma_cycle =
        (uint8_t)ADC16_SEQ_CFG0_CYCLE_GET(s_adc->SEQ_CFG0);

    printf("[ADC STREAM] Armed: ADC%u CH%u, %s, output=%lu, raw=%llu, "
           "prime=%u, "
           "requested=%lu Hz, trigger=%lu Hz, actual=%lu Hz, ILM=%p\n",
           config->positive_adc,
           config->positive_channel,
           s_differential ? "differential" : "single-ended",
           (unsigned long)output_sample_count,
           (unsigned long long)s_raw_sample_target,
           (unsigned int)s_prime_output_samples,
           (unsigned long)config->sample_rate_hz,
           (unsigned long)trigger_rate_hz,
           (unsigned long)actual_rate_hz,
           (void *)s_snapshot_buffer);

    s_sampling = true;
    /*
     * The standalone high-SINAD application waits 150 ms between ADC
     * configuration/calibration and the first PWM trigger.
     */
    board_delay_ms(150U);
    /* USB remains active; the main loop uploads completed DMA regions. */
    pwm_start_counter(BOARD_APP_ADC_TRIG_PWM);
    printf("[ADC STREAM] ADC sampling and USB Bulk upload now run together.\n");
    return status_success;
}

void adc_capture_stop(void)
{
    stop_hardware_capture();
    s_snapshot_ready = false;
    s_raw_sample_target = 0U;
    s_discard_raw_samples = 0U;
    s_prime_output_samples = 0U;
    s_produced_raw_samples = 0U;
    s_consumed_raw_samples = 0U;
}

bool adc_capture_active(void)
{
    return s_sampling || s_snapshot_ready;
}

uint32_t adc_capture_available_samples(void)
{
    uint64_t produced = refresh_produced_samples();
    uint64_t available;

    /*
     * The priming conversions are deliberately not part of the requested
     * capture.  Do not expose a partially completed priming region to the
     * Bulk task: refresh_produced_samples() advances the consumer to
     * s_discard_raw_samples only after the whole region has been produced.
     *
     * Without this guard, a 2 MSPS capture leaked the first 65088 priming
     * samples (32 complete 2034-sample Bulk frames), then skipped the final
     * 448 samples when the 65536-sample priming boundary was reached.  That
     * appeared as a repeatable waveform discontinuity at 32.544 ms.
     */
    if (!s_snapshot_ready
        || produced < s_discard_raw_samples
        || s_consumed_raw_samples >= produced) {
        return 0U;
    }
    available =
        (produced - s_consumed_raw_samples) / s_software_average;
    return available > UINT32_MAX ? UINT32_MAX : (uint32_t)available;
}

uint32_t adc_capture_read_samples(uint16_t *destination,
                                  uint32_t sample_count)
{
    uint32_t available;
    uint32_t count;

    if (destination == NULL || sample_count == 0U || !s_snapshot_ready) {
        return 0U;
    }
    available = adc_capture_available_samples();
    count = available < sample_count ? available : sample_count;
    for (uint32_t i = 0U; i < count; i++) {
        destination[i] = consume_one_output_sample();
    }
    return count;
}

uint32_t adc_capture_overrun_count(void)
{
    return s_overrun_count;
}

uint32_t adc_capture_hardware_error_count(void)
{
    return s_hardware_error_count;
}

uint16_t adc_capture_take_events(void)
{
    uint16_t events = s_pending_events;

    s_pending_events = adc_capture_event_none;
    return events;
}
