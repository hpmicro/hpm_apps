#ifndef ADC_BULK_PROTOCOL_H
#define ADC_BULK_PROTOCOL_H

#include <stdint.h>

#define ADC_BULK_FRAME_MAGIC          (0x42434441UL) /* "ADCB" */
#define ADC_BULK_PROTOCOL_VERSION     (1U)
#define ADC_BULK_HEADER_SIZE          (24U)
#define ADC_BULK_CRC_SIZE             (4U)
#define ADC_BULK_FRAME_SIZE           (4096U)
#define ADC_BULK_SAMPLE_SIZE          (2U)
#define ADC_BULK_SAMPLES_PER_FRAME    \
    ((ADC_BULK_FRAME_SIZE - ADC_BULK_HEADER_SIZE - ADC_BULK_CRC_SIZE) \
     / ADC_BULK_SAMPLE_SIZE)

#define ADC_BULK_STATUS_WIRE_SIZE     (24U)

enum {
    adc_bulk_flag_test_pattern = (1U << 0),
    adc_bulk_flag_adc_overrun = (1U << 1),
    adc_bulk_flag_adc_error = (1U << 2),
};

enum {
    adc_bulk_offset_magic = 0U,
    adc_bulk_offset_version = 4U,
    adc_bulk_offset_header_size = 5U,
    adc_bulk_offset_flags = 6U,
    adc_bulk_offset_frame_sequence = 8U,
    adc_bulk_offset_first_sample = 12U,
    adc_bulk_offset_sample_count = 16U,
    adc_bulk_offset_sample_size = 18U,
    adc_bulk_offset_channel_count = 19U,
    adc_bulk_offset_payload_bytes = 20U,
};

#endif /* ADC_BULK_PROTOCOL_H */
