#ifndef ADC_CAPTURE_H
#define ADC_CAPTURE_H

#include <stdbool.h>
#include <stdint.h>

#include "adc_hid_protocol.h"
#include "hpm_common.h"

enum {
    adc_capture_event_none = 0U,
    adc_capture_event_overrun = (1U << 0),
    adc_capture_event_hardware_error = (1U << 1),
};

void adc_capture_init(void);
hpm_stat_t adc_capture_start(const adc_runtime_config_t *config,
                             uint32_t output_sample_count);
void adc_capture_stop(void);
bool adc_capture_active(void);
uint32_t adc_capture_available_samples(void);
uint32_t adc_capture_read_samples(uint16_t *destination,
                                  uint32_t sample_count);
uint32_t adc_capture_overrun_count(void);
uint32_t adc_capture_hardware_error_count(void);
uint16_t adc_capture_take_events(void);

#endif /* ADC_CAPTURE_H */
