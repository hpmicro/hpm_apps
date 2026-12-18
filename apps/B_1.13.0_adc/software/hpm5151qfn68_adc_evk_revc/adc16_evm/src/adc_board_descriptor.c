#include "adc_board_descriptor.h"

#include <string.h>

#include "board.h"
#include "hpm_ioc_regs.h"
#include "hpm_soc.h"

#define ADC_ARRAY_SIZE(a) ((uint8_t)(sizeof(a) / sizeof((a)[0])))

static const adc_channel_descriptor_t s_adc0_channels[] = {
    { 0U, IOC_PAD_PY01, "PY01", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 1U, IOC_PAD_PC06, "PC06", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 2U, IOC_PAD_PC05, "PC05", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 3U, IOC_PAD_PC04, "PC04", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 4U, IOC_PAD_PC03, "PC03", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 5U, IOC_PAD_PC02, "PC02", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 6U, IOC_PAD_PC01, "PC01", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 7U, IOC_PAD_PC00, "PC00", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 8U, IOC_PAD_PY00, "PY00", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 9U, IOC_PAD_PA01, "PA01", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 10U, IOC_PAD_PA03, "PA03", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 11U, IOC_PAD_PA08, "PA08", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 12U, IOC_PAD_PY07, "PY07", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 13U, IOC_PAD_PA00, "PA00", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 14U, IOC_PAD_PA02, "PA02", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 15U, IOC_PAD_PC07, "PC07", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
};

static const adc_channel_descriptor_t s_adc1_channels[] = {
    { 0U, IOC_PAD_PA14, "PA14", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 1U, IOC_PAD_PC06, "PC06", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 2U, IOC_PAD_PC05, "PC05", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 3U, IOC_PAD_PC04, "PC04", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 4U, IOC_PAD_PC03, "PC03", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 5U, IOC_PAD_PC02, "PC02", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 6U, IOC_PAD_PC01, "PC01", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 7U, IOC_PAD_PC00, "PC00", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 8U, IOC_PAD_PA15, "PA15", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 9U, IOC_PAD_PA12, "PA12", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 10U, IOC_PAD_PA10, "PA10", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 11U, IOC_PAD_PA09, "PA09", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 12U, IOC_PAD_PA24, "PA24", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 13U, IOC_PAD_PA13, "PA13", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 14U, IOC_PAD_PA11, "PA11", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 15U, IOC_PAD_PC07, "PC07", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
};

static const adc_channel_descriptor_t s_adc2_channels[] = {
    { 0U, IOC_PAD_PB06, "PB06", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 1U, IOC_PAD_PC14, "PC14", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 2U, IOC_PAD_PC13, "PC13", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 3U, IOC_PAD_PC12, "PC12", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 4U, IOC_PAD_PC11, "PC11", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 5U, IOC_PAD_PC10, "PC10", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 6U, IOC_PAD_PC09, "PC09", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 7U, IOC_PAD_PC08, "PC08", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 8U, IOC_PAD_PB05, "PB05", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 9U, IOC_PAD_PB12, "PB12", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 12U, IOC_PAD_PB04, "PB04", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 13U, IOC_PAD_PB07, "PB07", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 15U, IOC_PAD_PC15, "PC15", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
};

static const adc_channel_descriptor_t s_adc3_channels[] = {
    { 0U, IOC_PAD_PB02, "PB02", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 1U, IOC_PAD_PC14, "PC14", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 2U, IOC_PAD_PC13, "PC13", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 3U, IOC_PAD_PC12, "PC12", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 4U, IOC_PAD_PC11, "PC11", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 5U, IOC_PAD_PC10, "PC10", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 6U, IOC_PAD_PC09, "PC09", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 7U, IOC_PAD_PC08, "PC08", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 8U, IOC_PAD_PB01, "PB01", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 9U, IOC_PAD_PB08, "PB08", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 10U, IOC_PAD_PB10, "PB10", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 11U, IOC_PAD_PB11, "PB11", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 12U, IOC_PAD_PB00, "PB00", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 13U, IOC_PAD_PB03, "PB03", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 14U, IOC_PAD_PB09, "PB09", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
    { 15U, IOC_PAD_PC15, "PC15", ADC_CHANNEL_FLAG_EXTERNAL_PIN | ADC_CHANNEL_FLAG_ANALOG_CAPABLE },
};

static const adc_instance_descriptor_t s_adc_instances[] = {
    { 0U, HPM_ADC0, "ADC0",
      ADC_DESCRIPTOR_FLAG_SINGLE_ENDED | ADC_DESCRIPTOR_FLAG_DIFFERENTIAL
          | ADC_DESCRIPTOR_FLAG_DIFF_MASTER,
      1U, s_adc0_channels, ADC_ARRAY_SIZE(s_adc0_channels) },
    { 1U, HPM_ADC1, "ADC1",
      ADC_DESCRIPTOR_FLAG_SINGLE_ENDED | ADC_DESCRIPTOR_FLAG_DIFFERENTIAL
          | ADC_DESCRIPTOR_FLAG_DIFF_SLAVE,
      0U, s_adc1_channels, ADC_ARRAY_SIZE(s_adc1_channels) },
    { 2U, HPM_ADC2, "ADC2",
      ADC_DESCRIPTOR_FLAG_SINGLE_ENDED | ADC_DESCRIPTOR_FLAG_DIFFERENTIAL
          | ADC_DESCRIPTOR_FLAG_DIFF_MASTER,
      3U, s_adc2_channels, ADC_ARRAY_SIZE(s_adc2_channels) },
    { 3U, HPM_ADC3, "ADC3",
      ADC_DESCRIPTOR_FLAG_SINGLE_ENDED | ADC_DESCRIPTOR_FLAG_DIFFERENTIAL
          | ADC_DESCRIPTOR_FLAG_DIFF_SLAVE,
      2U, s_adc3_channels, ADC_ARRAY_SIZE(s_adc3_channels) },
};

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

const adc_instance_descriptor_t *adc_board_get_adc(uint8_t adc_index)
{
    if (adc_index >= ADC_ARRAY_SIZE(s_adc_instances)) {
        return NULL;
    }
    return &s_adc_instances[adc_index];
}

const adc_channel_descriptor_t *adc_board_get_channel(uint8_t adc_index,
                                                       uint8_t channel)
{
    const adc_instance_descriptor_t *adc = adc_board_get_adc(adc_index);

    if (adc == NULL) {
        return NULL;
    }
    for (uint8_t i = 0U; i < adc->channel_count; i++) {
        if (adc->channels[i].channel == channel) {
            return &adc->channels[i];
        }
    }
    return NULL;
}

uint16_t adc_board_get_channel_mask(uint8_t adc_index)
{
    const adc_instance_descriptor_t *adc = adc_board_get_adc(adc_index);
    uint16_t mask = 0U;

    if (adc == NULL) {
        return 0U;
    }
    for (uint8_t i = 0U; i < adc->channel_count; i++) {
        mask |= (uint16_t)(1UL << adc->channels[i].channel);
    }
    return mask;
}

bool adc_board_is_valid_pair(uint8_t positive_adc, uint8_t negative_adc)
{
    const adc_instance_descriptor_t *positive = adc_board_get_adc(positive_adc);

    return positive != NULL
           && positive->differential_partner == negative_adc
           && (positive->flags & ADC_DESCRIPTOR_FLAG_DIFF_MASTER) != 0U;
}

bool adc_board_configure_analog_pin(uint8_t adc_index, uint8_t channel)
{
    const adc_channel_descriptor_t *descriptor =
        adc_board_get_channel(adc_index, channel);

    if (descriptor == NULL) {
        return false;
    }
    switch (descriptor->pad) {
    case IOC_PAD_PY00:
        HPM_PIOC->PAD[IOC_PAD_PY00].FUNC_CTL =
            PIOC_PY00_FUNC_CTL_SOC_GPIO_Y_00;
        break;
    case IOC_PAD_PY01:
        HPM_PIOC->PAD[IOC_PAD_PY01].FUNC_CTL =
            PIOC_PY01_FUNC_CTL_SOC_GPIO_Y_01;
        break;
    case IOC_PAD_PY07:
        HPM_PIOC->PAD[IOC_PAD_PY07].FUNC_CTL =
            PIOC_PY07_FUNC_CTL_SOC_GPIO_Y_07;
        break;
    default:
        break;
    }
    HPM_IOC->PAD[descriptor->pad].FUNC_CTL = IOC_PAD_FUNC_CTL_ANALOG_MASK;
    return true;
}

uint32_t adc_board_get_bus_clock_hz(void)
{
    return clock_get_frequency(clock_ahb);
}

uint8_t adc_board_encode_board_descriptor(uint8_t *payload,
                                          uint8_t payload_capacity)
{
    static const char board_name[] = "HPM5151QFN68ADCEVKRevC";
    static const char mcu_name[] = "HPM5151";
    uint8_t board_length = (uint8_t)(sizeof(board_name) - 1U);
    uint8_t mcu_length = (uint8_t)(sizeof(mcu_name) - 1U);
    uint8_t required = (uint8_t)(23U + board_length + mcu_length);
    uint8_t offset = 0U;

    if (payload_capacity < required) {
        return 0U;
    }
    payload[offset++] = ADC_BOARD_DESCRIPTOR_SCHEMA_MAJOR;
    payload[offset++] = ADC_BOARD_DESCRIPTOR_SCHEMA_MINOR;
    write_u16_le(&payload[offset], ADC_BOARD_ID_HPM5151_ADC_EVK_REVC);
    offset += 2U;
    payload[offset++] = 1U; /* firmware major */
    payload[offset++] = 0U; /* firmware minor */
    payload[offset++] = 0U; /* firmware patch */
    payload[offset++] = ADC_BOARD_ADC_COUNT;
    payload[offset++] = 0x03U; /* single-ended and differential */
    write_u32_le(&payload[offset], ADC_BOARD_MAX_SAMPLE_RATE_HZ);
    offset += 4U;
    payload[offset++] = board_length;
    memcpy(&payload[offset], board_name, board_length);
    offset += board_length;
    payload[offset++] = mcu_length;
    memcpy(&payload[offset], mcu_name, mcu_length);
    offset += mcu_length;
    write_u32_le(&payload[offset], adc_board_get_bus_clock_hz());
    offset += 4U;
    write_u32_le(&payload[offset], ADC_BOARD_MAX_ADC_CLOCK_HZ);
    offset += 4U;
    return offset;
}

uint8_t adc_board_encode_adc_descriptor(uint8_t adc_index,
                                        uint8_t *payload,
                                        uint8_t payload_capacity)
{
    const adc_instance_descriptor_t *adc = adc_board_get_adc(adc_index);
    uint8_t name_length;
    uint8_t required;
    uint8_t offset = 0U;

    if (adc == NULL) {
        return 0U;
    }
    name_length = (uint8_t)strlen(adc->name);
    required = (uint8_t)(13U + name_length);
    if (payload_capacity < required) {
        return 0U;
    }
    payload[offset++] = adc->index;
    payload[offset++] = adc->flags;
    payload[offset++] = 0x17U; /* 8, 10, 12 and 16 bit */
    payload[offset++] = 0x07U; /* none, software and hardware oversampling */
    payload[offset++] = 0x7FU; /* 1, 2, 4, 8, 16, 32 and 64 */
    write_u16_le(&payload[offset], adc_board_get_channel_mask(adc_index));
    offset += 2U;
    payload[offset++] = adc->differential_partner;
    write_u32_le(&payload[offset], ADC_BOARD_MAX_SAMPLE_RATE_HZ);
    offset += 4U;
    payload[offset++] = name_length;
    memcpy(&payload[offset], adc->name, name_length);
    offset += name_length;
    return offset;
}

uint8_t adc_board_encode_channel_descriptor(uint8_t adc_index,
                                            uint8_t channel,
                                            uint8_t *payload,
                                            uint8_t payload_capacity)
{
    const adc_channel_descriptor_t *descriptor =
        adc_board_get_channel(adc_index, channel);
    uint8_t name_length;
    uint8_t required;

    if (descriptor == NULL) {
        return 0U;
    }
    name_length = (uint8_t)strlen(descriptor->pin_name);
    required = (uint8_t)(5U + name_length);
    if (payload_capacity < required) {
        return 0U;
    }
    payload[0] = adc_index;
    payload[1] = channel;
    payload[2] = descriptor->flags;
    payload[3] = name_length;
    memcpy(&payload[4], descriptor->pin_name, name_length);
    return (uint8_t)(4U + name_length);
}
