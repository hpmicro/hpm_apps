#ifndef ADC_CONTROL_H
#define ADC_CONTROL_H

#include <stdbool.h>
#include <stdint.h>

#include "adc_hid_protocol.h"

void adc_control_init(void);
void adc_control_set_busy(bool busy);
const adc_runtime_config_t *adc_control_get_config(void);
adc_protocol_status_t adc_control_validate(
    const adc_runtime_config_t *config,
    adc_config_field_t *invalid_field);
adc_protocol_status_t adc_control_set_config(
    const adc_runtime_config_t *config,
    adc_config_field_t *invalid_field);

void adc_control_encode_config(uint8_t *payload,
                               const adc_runtime_config_t *config);
bool adc_control_decode_config(adc_runtime_config_t *config,
                               const uint8_t *payload,
                               uint8_t payload_length);

#endif /* ADC_CONTROL_H */
