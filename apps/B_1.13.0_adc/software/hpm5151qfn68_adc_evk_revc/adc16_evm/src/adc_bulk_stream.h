#ifndef ADC_BULK_STREAM_H
#define ADC_BULK_STREAM_H

#include <stdbool.h>
#include <stdint.h>

#include "hpm_common.h"

void adc_bulk_stream_init(void);
hpm_stat_t adc_bulk_stream_start(uint32_t requested_sample_count);
void adc_bulk_stream_stop(void);
void adc_bulk_stream_task(void);
bool adc_bulk_stream_active(void);
uint8_t adc_bulk_stream_encode_status(uint8_t *payload,
                                      uint8_t payload_capacity);

#endif /* ADC_BULK_STREAM_H */
