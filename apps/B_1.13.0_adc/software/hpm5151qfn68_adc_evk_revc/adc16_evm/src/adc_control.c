#include "adc_control.h"

#include <stdio.h>
#include <string.h>

#include "adc_board_descriptor.h"
#include "board.h"
#include "hpm_adc16_drv.h"

#define ADC_CALIBRATION_SETTLE_MS (150U)
#define ADC_HOST_RECALIBRATION_DELAY_MS (500U)

typedef struct {
    bool initialized;
    uint8_t resolution_bits;
    uint8_t adc_clock_divider;
} adc_instance_state_t;

static adc_runtime_config_t s_config;
static uint32_t s_adc_clock_hz[ADC_BOARD_ADC_COUNT];
static adc_instance_state_t s_adc_state[ADC_BOARD_ADC_COUNT];
static bool s_first_host_config_pending;
static bool s_busy;

static const char *sampling_mode_name(uint8_t mode)
{
    return mode == adc_sampling_differential
               ? "Differential" : "Single Ended";
}

static const char *oversampling_mode_name(uint8_t mode)
{
    switch (mode) {
    case adc_oversampling_software:
        return "Software";
    case adc_oversampling_hardware:
        return "Hardware";
    default:
        return "None";
    }
}

static void print_input_config(const char *label,
                               uint8_t adc_index,
                               uint8_t channel)
{
    const adc_instance_descriptor_t *adc = adc_board_get_adc(adc_index);
    const adc_channel_descriptor_t *input =
        adc_board_get_channel(adc_index, channel);

    printf("  %-14s: %s CH%u (%s)\n",
           label,
           adc != NULL ? adc->name : "ADC?",
           channel,
           input != NULL ? input->pin_name : "unknown pin");
}

static void print_applied_config(const adc_runtime_config_t *config)
{
    uint32_t reference_uv = config->reference_voltage_uv;
    uint32_t sample_rate_hz = config->sample_rate_hz;

    printf("\n[ADC CONFIG] Applied successfully\n");
    printf("  Sampling mode : %s\n",
           sampling_mode_name(config->sampling_mode));
    print_input_config("Positive input",
                       config->positive_adc,
                       config->positive_channel);
    if (config->sampling_mode == adc_sampling_differential) {
        print_input_config("Negative input",
                           config->negative_adc,
                           config->negative_channel);
    }
    printf("  Resolution    : %u-bit\n", config->resolution_bits);
    printf("  Oversampling  : %s, %ux\n",
           oversampling_mode_name(config->oversampling_mode),
           config->oversampling_factor);
    printf("  ADC clock     : %lu Hz, divider %u\n",
           (unsigned long)s_adc_clock_hz[config->positive_adc],
           config->adc_clock_divider);
    printf("  Sample cycles : %u cycles\n", config->sample_cycles);
    printf("  Sample rate   : %lu Hz (%lu kSPS)\n",
           (unsigned long)sample_rate_hz,
           (unsigned long)(sample_rate_hz / 1000UL));
    printf("  Ref voltage   : %lu uV (%lu.%03lu V)\n",
           (unsigned long)reference_uv,
           (unsigned long)(reference_uv / 1000000UL),
           (unsigned long)((reference_uv % 1000000UL) / 1000UL));
    printf("  Flags         : 0x%08lx\n\n",
           (unsigned long)config->flags);
}

static uint16_t read_u16_le(const uint8_t *data)
{
    return (uint16_t)data[0] | ((uint16_t)data[1] << 8);
}

static uint32_t read_u32_le(const uint8_t *data)
{
    return (uint32_t)data[0]
           | ((uint32_t)data[1] << 8)
           | ((uint32_t)data[2] << 16)
           | ((uint32_t)data[3] << 24);
}

static void write_u16_le(uint8_t *data, uint16_t value)
{
    data[0] = (uint8_t)value;
    data[1] = (uint8_t)(value >> 8);
}

static void write_u32_le(uint8_t *data, uint32_t value)
{
    data[0] = (uint8_t)value;
    data[1] = (uint8_t)(value >> 8);
    data[2] = (uint8_t)(value >> 16);
    data[3] = (uint8_t)(value >> 24);
}

static bool is_supported_resolution(uint8_t resolution)
{
    return resolution == 8U || resolution == 10U
           || resolution == 12U || resolution == 16U;
}

static bool is_supported_oversampling_factor(uint8_t factor)
{
    return factor == 1U || factor == 2U || factor == 4U
           || factor == 8U || factor == 16U || factor == 32U
           || factor == 64U;
}

static uint8_t resolution_to_driver(uint8_t resolution)
{
    switch (resolution) {
    case 8U:
        return adc16_res_8_bits;
    case 10U:
        return adc16_res_10_bits;
    case 12U:
        return adc16_res_12_bits;
    default:
        return adc16_res_16_bits;
    }
}

static uint8_t factor_to_exponent(uint8_t factor)
{
    uint8_t exponent = 0U;

    while (factor > 1U) {
        factor >>= 1U;
        exponent++;
    }
    return exponent;
}

/*
 * INL/DNL characterization calibration.
 *
 * adc16_init() performs the SDK's default calibration first.  This second
 * pass uses the 64-run averaging and parameter corrections validated by the
 * dedicated adc16_inl_dnl application, and overwrites the default parameters
 * before channel and sequence configuration.
 */
static void adc_calibration(ADC16_Type *ptr)
{
    uint32_t i, j;
    uint32_t clk_div_temp;
    int32_t adc16_params[ADC16_SOC_PARAMS_LEN];
    int32_t param01;
    uint32_t param02;
    uint64_t param64;
    uint32_t param32;
    uint32_t temp;

    /* Get input clock divider */
    clk_div_temp = ADC16_CONV_CFG1_CLOCK_DIVIDER_GET(ptr->CONV_CFG1);

    /* Set input clock divider temporarily */
    ptr->CONV_CFG1 = (ptr->CONV_CFG1
                      & ~ADC16_CONV_CFG1_CLOCK_DIVIDER_MASK)
                     | ADC16_CONV_CFG1_CLOCK_DIVIDER_SET(1);

    /* Enable ADC config clock */
    ptr->ANA_CTRL0 |= ADC16_ANA_CTRL0_ADC_CLK_ON_MASK;

    for (i = 0; i < ADC16_SOC_PARAMS_LEN; i++) {
        adc16_params[i] = 0;
    }

    /* Enable reg_en and bandgap_en */
    ptr->ADC16_CONFIG0 |= ADC16_ADC16_CONFIG0_REG_EN_MASK
                          | ADC16_ADC16_CONFIG0_BANDGAP_EN_MASK;

    /* Set cal_avg_cfg */
    ptr->ADC16_CONFIG0 =
        (ptr->ADC16_CONFIG0 & ~ADC16_ADC16_CONFIG0_CAL_AVG_CFG_MASK)
        | ADC16_ADC16_CONFIG0_CAL_AVG_CFG_SET(5);

    /* Enable ahb_en */
    ptr->ADC_CFG0 |= ADC16_ADC_CFG0_ADC_AHB_EN_MASK;

    /* Disable ADC config clock */
    ptr->ANA_CTRL0 &= ~ADC16_ANA_CTRL0_ADC_CLK_ON_MASK;

    /* Recover input clock divider */
    ptr->CONV_CFG1 = (ptr->CONV_CFG1
                      & ~ADC16_CONV_CFG1_CLOCK_DIVIDER_MASK)
                     | ADC16_CONV_CFG1_CLOCK_DIVIDER_SET(clk_div_temp);

    for (j = 0; j < 64U; j++) {
        /* Set and clear startcal */
        ptr->ANA_CTRL0 |= ADC16_ANA_CTRL0_STARTCAL_MASK;
        ptr->ANA_CTRL0 &= ~ADC16_ANA_CTRL0_STARTCAL_MASK;

        /* Poll calibration status */
        while (ADC16_ANA_STATUS_CALON_GET(ptr->ANA_STATUS)) {
        }

        /* Accumulate calibration parameters */
        for (i = 0; i < ADC16_SOC_PARAMS_LEN; i++) {
            adc16_params[i] +=
                ADC16_ADC16_PARAMS_PARAM_VAL_GET(ptr->ADC16_PARAMS[i]);
        }

#ifdef PRINT_CALIBRATION_PARAM
        for (i = 0; i < ADC16_SOC_PARAMS_LEN; i++) {
            printf("%lx ",
                   (unsigned long)
                       (ADC16_ADC16_PARAMS_PARAM_VAL_GET(
                            ptr->ADC16_PARAMS[i])
                        >> 5));
        }
        printf("%2lu\n", (unsigned long)j);
#endif
    }

    adc16_params[ADC16_ADC16_PARAMS_ADC16_PARA33] -= 0x9000;

    param01 =
        adc16_params[ADC16_ADC16_PARAMS_ADC16_PARA32]
        - adc16_params[ADC16_ADC16_PARAMS_ADC16_PARA33];

    adc16_params[ADC16_ADC16_PARAMS_ADC16_PARA32] =
        adc16_params[ADC16_ADC16_PARAMS_ADC16_PARA00]
        - adc16_params[ADC16_ADC16_PARAMS_ADC16_PARA33]
        + 0x800;

    adc16_params[ADC16_ADC16_PARAMS_ADC16_PARA16] += 0x1800;
    adc16_params[ADC16_ADC16_PARAMS_ADC16_PARA08] += 0x1000;
    adc16_params[ADC16_ADC16_PARAMS_ADC16_PARA24] += 0x1000;
    adc16_params[ADC16_ADC16_PARAMS_ADC16_PARA28] += 0x800;
    adc16_params[ADC16_ADC16_PARAMS_ADC16_PARA04] += 0x800;
    adc16_params[ADC16_ADC16_PARAMS_ADC16_PARA00] = 0;

    for (i = 1; i < ADC16_SOC_PARAMS_LEN - 2U; i++) {
        adc16_params[i] =
            adc16_params[ADC16_ADC16_PARAMS_ADC16_PARA32]
            + adc16_params[i]
            - adc16_params[ADC16_ADC16_PARAMS_ADC16_PARA33]
            + adc16_params[i - 1U];
    }

    param02 =
        (uint32_t)((param01
                    + adc16_params[ADC16_ADC16_PARAMS_ADC16_PARA31]
                    + adc16_params[ADC16_ADC16_PARAMS_ADC16_PARA32])
                   >> 10);
    param64 = 0x10000ULL * param02;
    param64 /= 0x20000U - param02 / 2U;
    param32 = (uint32_t)param64;

    for (i = 0; i < ADC16_SOC_PARAMS_LEN; i++) {
        adc16_params[i] >>= 10;
    }

    /* Enable ADC config clock and use divider 1 while writing parameters */
    ptr->ANA_CTRL0 |= ADC16_ANA_CTRL0_ADC_CLK_ON_MASK;
    ptr->CONV_CFG1 = (ptr->CONV_CFG1
                      & ~ADC16_CONV_CFG1_CLOCK_DIVIDER_MASK)
                     | ADC16_CONV_CFG1_CLOCK_DIVIDER_SET(1);

    for (i = 0; i < ADC16_SOC_PARAMS_LEN; i++) {
        ptr->ADC16_PARAMS[i] = (uint32_t)adc16_params[i];
    }

#ifdef PRINT_CALIBRATION_PARAM
    printf("\n");
    for (i = 0; i < ADC16_SOC_PARAMS_LEN; i++) {
        printf("%lx ", (unsigned long)adc16_params[i]);
    }
    printf("slope = %lx\n", (unsigned long)param32);
#endif

    temp = ptr->ADC16_CONFIG0;
    temp &= ~(ADC16_ADC16_CONFIG0_CAL_AVG_CFG_MASK
              | ADC16_ADC16_CONFIG0_CONV_PARAM_MASK);
    temp |= ADC16_ADC16_CONFIG0_REG_EN_MASK
            | ADC16_ADC16_CONFIG0_BANDGAP_EN_MASK
            | ADC16_ADC16_CONFIG0_CAL_AVG_CFG_MASK
            | ADC16_ADC16_CONFIG0_CONV_PARAM_SET(param32);
    ptr->ADC16_CONFIG0 = temp;

    /* Recover input clock divider and disable ADC config clock */
    ptr->CONV_CFG1 = (ptr->CONV_CFG1
                      & ~ADC16_CONV_CFG1_CLOCK_DIVIDER_MASK)
                     | ADC16_CONV_CFG1_CLOCK_DIVIDER_SET(clk_div_temp);
    ptr->ANA_CTRL0 &= ~ADC16_ANA_CTRL0_ADC_CLK_ON_MASK;
}

static hpm_stat_t initialize_adc_instance(
    const adc_runtime_config_t *config,
    uint8_t adc_index,
    uint8_t channel)
{
    const adc_instance_descriptor_t *descriptor =
        adc_board_get_adc(adc_index);
    adc16_config_t common;
    adc16_channel_config_t channel_config;
    adc16_seq_config_t sequence_config;
    adc_instance_state_t *state;
    bool requires_global_init;

    if (descriptor == NULL) {
        return status_invalid_argument;
    }

    state = &s_adc_state[adc_index];
    requires_global_init =
        !state->initialized
        || state->resolution_bits != config->resolution_bits
        || state->adc_clock_divider != config->adc_clock_divider;

    if (requires_global_init) {
        s_adc_clock_hz[adc_index] =
            board_init_adc_clock(descriptor->base, true);
        (void)adc16_deinit(descriptor->base);
        adc16_get_default_config(&common);
        common.res = resolution_to_driver(config->resolution_bits);
        common.conv_mode = adc16_conv_mode_sequence;
        common.adc_clk_div = config->adc_clock_divider;
#if defined(HPM_IP_FEATURE_ADC16_HAS_DMA_SEQ16BIT) && HPM_IP_FEATURE_ADC16_HAS_DMA_SEQ16BIT
        common.dma_seq16bit = false;
#endif
        if (adc16_init(descriptor->base, &common) != status_success) {
            return status_fail;
        }

        /*
         * adc16_init() enables and calibrates the analog block immediately.
         * Let the internal regulator, bandgap and reference path settle before
         * the custom 64-run calibration overwrites those default parameters.
         */
        printf("[ADC CAL] ADC%u analog settle %u ms before calibration\n",
               adc_index,
               ADC_CALIBRATION_SETTLE_MS);
        board_delay_ms(ADC_CALIBRATION_SETTLE_MS);
        printf("[ADC CAL] ADC%u custom 64-run calibration start\n",
               adc_index);
        adc_calibration(descriptor->base);
        printf("[ADC CAL] ADC%u custom calibration complete\n",
               adc_index);

        state->initialized = true;
        state->resolution_bits = config->resolution_bits;
        state->adc_clock_divider = config->adc_clock_divider;
    } else {
        printf("[ADC CAL] ADC%u reuse calibrated global configuration\n",
               adc_index);
    }

    adc16_get_channel_default_config(&channel_config);
    channel_config.ch = channel;
    channel_config.sample_cycle = config->sample_cycles;
#if defined(HPM_IP_FEATURE_ADC16_HAS_ADC_LOOP) && HPM_IP_FEATURE_ADC16_HAS_ADC_LOOP
    channel_config.adc_loop_exp =
        config->oversampling_mode == adc_oversampling_hardware
            ? factor_to_exponent(config->oversampling_factor)
            : 0U;
#endif
    if (adc16_init_channel(descriptor->base, &channel_config)
        != status_success) {
        return status_fail;
    }

    memset(&sequence_config, 0, sizeof(sequence_config));
    sequence_config.seq_len = 1U;
    sequence_config.restart_en = false;
    /*
     * Match the validated SINAD reference: each hardware trigger advances
     * exactly one sequence entry.  With a one-channel queue this prevents
     * continuous queue processing from overlapping the next PWM trigger.
     */
    sequence_config.cont_en = false;
    sequence_config.sw_trig_en = false;
    sequence_config.hw_trig_en = true;
    sequence_config.queue[0].ch = channel;
    sequence_config.queue[0].seq_int_en = false;
    return adc16_set_seq_config(descriptor->base, &sequence_config);
}

void adc_control_init(void)
{
    memset(&s_config, 0, sizeof(s_config));
    memset(s_adc_clock_hz, 0, sizeof(s_adc_clock_hz));
    memset(s_adc_state, 0, sizeof(s_adc_state));
    s_first_host_config_pending = true;
    s_config.schema_version = ADC_CONFIG_SCHEMA_VERSION;
    s_config.sampling_mode = adc_sampling_single_ended;
    s_config.positive_adc = 0U;
    s_config.positive_channel = 2U;
    s_config.negative_adc = 0xFFU;
    s_config.negative_channel = 0xFFU;
    s_config.resolution_bits = 16U;
    s_config.oversampling_mode = adc_oversampling_hardware;
    s_config.oversampling_factor = 1U;
    s_config.adc_clock_divider = 3U;
    s_config.sample_cycles = 9U;
    s_config.sample_rate_hz = 2000000UL;
    s_config.reference_voltage_uv = 3300000UL;
    s_busy = false;
    /*
     * Keep the defaults as protocol state only.  Do not initialize/calibrate
     * the ADC here: the first host SET_ADC_CONFIG selects the actual channel
     * and performs the one and only hardware initialization.  adc16_deinit()
     * only disables interrupts and does not reset the ADC analog/sequence
     * state, so applying defaults here and reinitializing after enumeration
     * leaves undocumented analog state behind.
     */
    printf("[ADC CONFIG] Defaults loaded; hardware initialization deferred "
           "until first host configuration\n");
}

void adc_control_set_busy(bool busy)
{
    s_busy = busy;
}

const adc_runtime_config_t *adc_control_get_config(void)
{
    return &s_config;
}

adc_protocol_status_t adc_control_validate(
    const adc_runtime_config_t *config,
    adc_config_field_t *invalid_field)
{
#define INVALID(status_value, field_value) \
    do { \
        *invalid_field = (field_value); \
        return (status_value); \
    } while (false)

    *invalid_field = adc_config_field_none;
    if (config == NULL || (config->schema_version != 1U
                          && config->schema_version != ADC_CONFIG_SCHEMA_VERSION)) {
        INVALID(adc_status_invalid_parameter, adc_config_field_none);
    }
    if ((config->flags & ADC_CONFIG_DIFF_MODE_MASK) > ADC_DIFF_MODE_SIGNED
        || (config->schema_version == 1U
            && (config->flags & ADC_CONFIG_DIFF_MODE_MASK) != ADC_DIFF_MODE_POSITIVE)) {
        INVALID(adc_status_invalid_parameter, adc_config_field_differential_mode);
    }
    if (config->sampling_mode > adc_sampling_differential) {
        INVALID(adc_status_invalid_parameter, adc_config_field_mode);
    }
    if (adc_board_get_adc(config->positive_adc) == NULL) {
        INVALID(adc_status_out_of_range, adc_config_field_positive_adc);
    }
    if (adc_board_get_channel(config->positive_adc,
                              config->positive_channel) == NULL) {
        INVALID(adc_status_out_of_range,
                adc_config_field_positive_channel);
    }
    if (config->sampling_mode == adc_sampling_differential) {
        if (!adc_board_is_valid_pair(config->positive_adc,
                                     config->negative_adc)) {
            INVALID(adc_status_invalid_pair,
                    adc_config_field_negative_adc);
        }
        if (adc_board_get_channel(config->negative_adc,
                                  config->negative_channel) == NULL) {
            INVALID(adc_status_out_of_range,
                    adc_config_field_negative_channel);
        }
    }
    if (!is_supported_resolution(config->resolution_bits)) {
        INVALID(adc_status_unsupported, adc_config_field_resolution);
    }
    if (config->oversampling_mode > adc_oversampling_hardware) {
        INVALID(adc_status_unsupported,
                adc_config_field_oversampling_mode);
    }
    if (!is_supported_oversampling_factor(config->oversampling_factor)
        || (config->oversampling_mode == adc_oversampling_none
            && config->oversampling_factor != 1U)) {
        INVALID(adc_status_out_of_range,
                adc_config_field_oversampling_factor);
    }
    if (config->adc_clock_divider < 1U
        || config->adc_clock_divider > 16U) {
        INVALID(adc_status_out_of_range,
                adc_config_field_clock_divider);
    }
    if (adc_board_get_bus_clock_hz()
        > ADC_BOARD_MAX_ADC_CLOCK_HZ * config->adc_clock_divider) {
        INVALID(adc_status_out_of_range,
                adc_config_field_clock_divider);
    }
    if (config->sample_cycles == 0U) {
        INVALID(adc_status_out_of_range,
                adc_config_field_sample_cycles);
    }
    if (config->sample_rate_hz == 0U
        || config->sample_rate_hz > ADC_BOARD_MAX_SAMPLE_RATE_HZ) {
        INVALID(adc_status_out_of_range,
                adc_config_field_sample_rate);
    }
    if (config->oversampling_mode != adc_oversampling_none
        && config->sample_rate_hz
               > ADC_BOARD_MAX_SAMPLE_RATE_HZ
                     / config->oversampling_factor) {
        INVALID(adc_status_out_of_range,
                adc_config_field_sample_rate);
    }
    {
        uint32_t oversampling_factor =
            config->oversampling_mode == adc_oversampling_none
                ? 1U : config->oversampling_factor;
        uint64_t clocks_per_output =
            (uint64_t)(resolution_to_driver(config->resolution_bits)
                       + config->sample_cycles)
            * config->adc_clock_divider
            * oversampling_factor;
        uint32_t maximum_sample_rate =
            (uint32_t)(adc_board_get_bus_clock_hz()
                       / clocks_per_output);

        if (config->sample_rate_hz > maximum_sample_rate) {
            INVALID(adc_status_out_of_range,
                    adc_config_field_sample_cycles);
        }
    }
    if (config->reference_voltage_uv == 0U
        || config->reference_voltage_uv > 5000000UL) {
        INVALID(adc_status_out_of_range,
                adc_config_field_reference_voltage);
    }
    return adc_status_ok;
#undef INVALID
}

adc_protocol_status_t adc_control_set_config(
    const adc_runtime_config_t *config,
    adc_config_field_t *invalid_field)
{
    adc_protocol_status_t status =
        adc_control_validate(config, invalid_field);

    if (status != adc_status_ok) {
        return status;
    }
    if (s_busy) {
        return adc_status_busy;
    }
    if (!adc_board_configure_analog_pin(config->positive_adc,
                                        config->positive_channel)) {
        *invalid_field = adc_config_field_positive_channel;
        return adc_status_pin_conflict;
    }
    if (config->sampling_mode == adc_sampling_differential
        && !adc_board_configure_analog_pin(config->negative_adc,
                                           config->negative_channel)) {
        *invalid_field = adc_config_field_negative_channel;
        return adc_status_pin_conflict;
    }

    if (s_first_host_config_pending) {
        /*
         * USB enumeration normally provides ample power-on settling time.
         * Keep an explicit delay so analog initialization does not depend on
         * host enumeration speed.
         */
        printf("[ADC CAL] First host configuration: wait %u ms then "
               "initialize selected ADC once\n",
               ADC_HOST_RECALIBRATION_DELAY_MS);
        board_delay_ms(ADC_HOST_RECALIBRATION_DELAY_MS);
    }

    if (initialize_adc_instance(config, config->positive_adc,
                                config->positive_channel)
        != status_success) {
        return adc_status_hardware_error;
    }

#if defined(HPM_IP_FEATURE_ADC16_HAS_DIFF_MODE) && HPM_IP_FEATURE_ADC16_HAS_DIFF_MODE
    if (config->sampling_mode == adc_sampling_differential) {
        const adc_instance_descriptor_t *positive =
            adc_board_get_adc(config->positive_adc);
        const adc_instance_descriptor_t *negative =
            adc_board_get_adc(config->negative_adc);
        adc16_diff_config_t master_config;
        adc16_diff_config_t slave_config;

        if (initialize_adc_instance(config, config->negative_adc,
                                    config->negative_channel)
            != status_success) {
            return adc_status_hardware_error;
        }
        adc16_get_default_diff_mode_config(positive->base, &master_config);
        master_config.master = true;
        uint32_t diff_mode = config->flags & ADC_CONFIG_DIFF_MODE_MASK;
        /* UM 49.2.11: FULL_RESOLUTION overrides POS_MODE. */
        master_config.full_resolution = diff_mode == ADC_DIFF_MODE_FULL ? 1U : 0U;
        master_config.position_mode = diff_mode == ADC_DIFF_MODE_SIGNED ? 0U : 1U;
        printf("[ADC DIFF] mode=%lu FULL_RESOLUTION=%u POS_MODE=%u\n",
               (unsigned long)diff_mode, master_config.full_resolution,
               master_config.position_mode);
        adc16_get_default_diff_mode_config(negative->base, &slave_config);
        slave_config.master = false;
        adc16_enable_diff_mode(positive->base, &master_config);
        adc16_enable_diff_mode(negative->base, &slave_config);
    } else {
        const adc_instance_descriptor_t *positive =
            adc_board_get_adc(config->positive_adc);
        adc16_disable_diff_mode(positive->base);
    }
#endif

    s_config = *config;
    s_config.schema_version = ADC_CONFIG_SCHEMA_VERSION;
    s_first_host_config_pending = false;
    *invalid_field = adc_config_field_none;
    print_applied_config(&s_config);
    return adc_status_ok;
}

void adc_control_encode_config(uint8_t *payload,
                               const adc_runtime_config_t *config)
{
    payload[0] = config->schema_version;
    payload[1] = config->sampling_mode;
    payload[2] = config->positive_adc;
    payload[3] = config->positive_channel;
    payload[4] = config->negative_adc;
    payload[5] = config->negative_channel;
    payload[6] = config->resolution_bits;
    payload[7] = config->oversampling_mode;
    payload[8] = config->oversampling_factor;
    payload[9] = config->adc_clock_divider;
    write_u16_le(&payload[10], config->sample_cycles);
    write_u32_le(&payload[12], config->sample_rate_hz);
    write_u32_le(&payload[16], config->reference_voltage_uv);
    write_u32_le(&payload[20], config->flags);
}

bool adc_control_decode_config(adc_runtime_config_t *config,
                               const uint8_t *payload,
                               uint8_t payload_length)
{
    if (config == NULL || payload == NULL
        || payload_length != ADC_CONFIG_WIRE_SIZE) {
        return false;
    }
    config->schema_version = payload[0];
    config->sampling_mode = payload[1];
    config->positive_adc = payload[2];
    config->positive_channel = payload[3];
    config->negative_adc = payload[4];
    config->negative_channel = payload[5];
    config->resolution_bits = payload[6];
    config->oversampling_mode = payload[7];
    config->oversampling_factor = payload[8];
    config->adc_clock_divider = payload[9];
    config->sample_cycles = read_u16_le(&payload[10]);
    config->sample_rate_hz = read_u32_le(&payload[12]);
    config->reference_voltage_uv = read_u32_le(&payload[16]);
    config->flags = read_u32_le(&payload[20]);
    return true;
}
