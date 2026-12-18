#ifndef ADC_HID_PROTOCOL_H
#define ADC_HID_PROTOCOL_H

#include <stdint.h>

#define ADC_HID_REPORT_ID          (1U)
#define ADC_HID_REPORT_SIZE        (64U)
#define ADC_HID_DATA_SIZE          (63U)
#define ADC_HID_PROTOCOL_VERSION   (1U)
#define ADC_HID_MAX_PAYLOAD_SIZE   (58U)

#define ADC_USB_VID                (0x34B7U)
#define ADC_USB_PID                (0xADCEU)
#define ADC_USB_USAGE_PAGE         (0xFF00U)
#define ADC_USB_USAGE              (0x0001U)

#define ADC_RESPONSE_BIT           (0x80U)
#define ADC_CONFIG_WIRE_SIZE       (24U)
#define ADC_CONFIG_SCHEMA_VERSION  (2U)
/* Schema v2: flags[1:0], zero preserves the legacy offset-binary mode. */
#define ADC_CONFIG_DIFF_MODE_MASK  (3UL)
#define ADC_DIFF_MODE_POSITIVE     (0U)
#define ADC_DIFF_MODE_FULL         (1U)
#define ADC_DIFF_MODE_SIGNED       (2U)

typedef enum {
    adc_cmd_get_device_info = 0x01U,
    adc_cmd_get_board_descriptor = 0x02U,
    adc_cmd_get_adc_descriptor = 0x03U,
    adc_cmd_get_channel_descriptor = 0x04U,
    adc_cmd_get_adc_config = 0x10U,
    adc_cmd_validate_adc_config = 0x11U,
    adc_cmd_set_adc_config = 0x12U,
    adc_cmd_start_bulk_stream = 0x13U,
    adc_cmd_stop_bulk_stream = 0x14U,
    adc_cmd_get_bulk_status = 0x15U,
    adc_cmd_ping = 0x20U,
} adc_command_id_t;

typedef enum {
    adc_status_ok = 0x00U,
    adc_status_invalid_command = 0x01U,
    adc_status_invalid_parameter = 0x02U,
    adc_status_out_of_range = 0x03U,
    adc_status_unsupported = 0x04U,
    adc_status_hardware_error = 0x05U,
    adc_status_busy = 0x06U,
    adc_status_bad_version = 0x07U,
    adc_status_bad_crc = 0x08U,
    adc_status_pin_conflict = 0x09U,
    adc_status_invalid_pair = 0x0AU,
} adc_protocol_status_t;

typedef enum {
    adc_config_field_none = 0U,
    adc_config_field_mode = 1U,
    adc_config_field_positive_adc = 2U,
    adc_config_field_positive_channel = 3U,
    adc_config_field_negative_adc = 4U,
    adc_config_field_negative_channel = 5U,
    adc_config_field_resolution = 6U,
    adc_config_field_oversampling_mode = 7U,
    adc_config_field_oversampling_factor = 8U,
    adc_config_field_clock_divider = 9U,
    adc_config_field_sample_cycles = 10U,
    adc_config_field_sample_rate = 11U,
    adc_config_field_reference_voltage = 12U,
    adc_config_field_differential_mode = 13U,
} adc_config_field_t;

typedef enum {
    adc_sampling_single_ended = 0U,
    adc_sampling_differential = 1U,
} adc_sampling_mode_t;

typedef enum {
    adc_oversampling_none = 0U,
    adc_oversampling_software = 1U,
    adc_oversampling_hardware = 2U,
} adc_oversampling_mode_t;

typedef struct {
    uint8_t schema_version;
    uint8_t sampling_mode;
    uint8_t positive_adc;
    uint8_t positive_channel;
    uint8_t negative_adc;
    uint8_t negative_channel;
    uint8_t resolution_bits;
    uint8_t oversampling_mode;
    uint8_t oversampling_factor;
    uint8_t adc_clock_divider;
    uint16_t sample_cycles;
    uint32_t sample_rate_hz;
    uint32_t reference_voltage_uv;
    uint32_t flags;
} adc_runtime_config_t;

#endif /* ADC_HID_PROTOCOL_H */
