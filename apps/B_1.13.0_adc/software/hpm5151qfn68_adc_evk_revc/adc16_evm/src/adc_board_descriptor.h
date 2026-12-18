#ifndef ADC_BOARD_DESCRIPTOR_H
#define ADC_BOARD_DESCRIPTOR_H

#include <stdbool.h>
#include <stdint.h>

#include "adc_hid_protocol.h"
#include "hpm_adc16_drv.h"

#define ADC_BOARD_DESCRIPTOR_SCHEMA_MAJOR (1U)
#define ADC_BOARD_DESCRIPTOR_SCHEMA_MINOR (2U)
#define ADC_BOARD_ID_HPM5151_ADC_EVK_REVC  (0x5151U)
#define ADC_BOARD_ADC_COUNT                (4U)
#define ADC_BOARD_MAX_ADC_CLOCK_HZ         (60000000UL)
#define ADC_BOARD_MAX_SAMPLE_RATE_HZ       (6000000UL)

#define ADC_DESCRIPTOR_FLAG_SINGLE_ENDED   (1U << 0)
#define ADC_DESCRIPTOR_FLAG_DIFFERENTIAL   (1U << 1)
#define ADC_DESCRIPTOR_FLAG_DIFF_MASTER    (1U << 2)
#define ADC_DESCRIPTOR_FLAG_DIFF_SLAVE     (1U << 3)

#define ADC_CHANNEL_FLAG_EXTERNAL_PIN      (1U << 0)
#define ADC_CHANNEL_FLAG_ANALOG_CAPABLE    (1U << 1)

typedef struct {
    uint8_t channel;
    uint16_t pad;
    const char *pin_name;
    uint8_t flags;
} adc_channel_descriptor_t;

typedef struct {
    uint8_t index;
    ADC16_Type *base;
    const char *name;
    uint8_t flags;
    uint8_t differential_partner;
    const adc_channel_descriptor_t *channels;
    uint8_t channel_count;
} adc_instance_descriptor_t;

const adc_instance_descriptor_t *adc_board_get_adc(uint8_t adc_index);
const adc_channel_descriptor_t *adc_board_get_channel(uint8_t adc_index,
                                                       uint8_t channel);
uint16_t adc_board_get_channel_mask(uint8_t adc_index);
bool adc_board_is_valid_pair(uint8_t positive_adc, uint8_t negative_adc);
bool adc_board_configure_analog_pin(uint8_t adc_index, uint8_t channel);
uint32_t adc_board_get_bus_clock_hz(void);

uint8_t adc_board_encode_board_descriptor(uint8_t *payload,
                                          uint8_t payload_capacity);
uint8_t adc_board_encode_adc_descriptor(uint8_t adc_index,
                                        uint8_t *payload,
                                        uint8_t payload_capacity);
uint8_t adc_board_encode_channel_descriptor(uint8_t adc_index,
                                            uint8_t channel,
                                            uint8_t *payload,
                                            uint8_t payload_capacity);

#endif /* ADC_BOARD_DESCRIPTOR_H */
