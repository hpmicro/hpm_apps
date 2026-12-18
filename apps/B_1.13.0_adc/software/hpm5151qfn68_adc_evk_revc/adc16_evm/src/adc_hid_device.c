#include "adc_hid_device.h"

#include <stdio.h>
#include <string.h>

#include "adc_bulk_protocol.h"
#include "adc_bulk_stream.h"
#include "adc_board_descriptor.h"
#include "adc_control.h"
#include "adc_hid_protocol.h"
#include "adc_usb_device.h"

#define PACKET_VERSION_INDEX      (0U)
#define PACKET_COMMAND_INDEX      (1U)
#define PACKET_SEQUENCE_INDEX     (2U)
#define PACKET_LENGTH_INDEX       (3U)
#define PACKET_PAYLOAD_INDEX      (4U)
#define PACKET_CRC_INDEX          (62U)

static uint8_t s_response[ADC_HID_DATA_SIZE];
static bool s_response_pending;

static uint8_t adc_crc8(const uint8_t *data, uint32_t length)
{
    uint8_t crc = 0U;

    for (uint32_t i = 0U; i < length; i++) {
        crc ^= data[i];
        for (uint32_t bit = 0U; bit < 8U; bit++) {
            crc = (crc & 0x80U) != 0U
                      ? (uint8_t)((crc << 1) ^ 0x07U)
                      : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

static void response_begin(uint8_t command, uint8_t sequence)
{
    memset(s_response, 0, sizeof(s_response));
    s_response[PACKET_VERSION_INDEX] = ADC_HID_PROTOCOL_VERSION;
    s_response[PACKET_COMMAND_INDEX] = command | ADC_RESPONSE_BIT;
    s_response[PACKET_SEQUENCE_INDEX] = sequence;
}

static void response_finish(uint8_t payload_length)
{
    s_response[PACKET_LENGTH_INDEX] = payload_length;
    s_response[PACKET_CRC_INDEX] =
        adc_crc8(s_response, PACKET_CRC_INDEX);
    s_response_pending = true;
}

static void response_status_only(uint8_t command,
                                 uint8_t sequence,
                                 adc_protocol_status_t status)
{
    response_begin(command, sequence);
    s_response[PACKET_PAYLOAD_INDEX] = (uint8_t)status;
    response_finish(1U);
}

static uint32_t read_u32_le(const uint8_t *data)
{
    return (uint32_t)data[0]
           | ((uint32_t)data[1] << 8U)
           | ((uint32_t)data[2] << 16U)
           | ((uint32_t)data[3] << 24U);
}

static void process_get_device_info(uint8_t command, uint8_t sequence)
{
    static const char product_name[] = "HPM ADC Evaluation Board";
    uint8_t name_length = (uint8_t)(sizeof(product_name) - 1U);
    uint8_t *payload;

    response_begin(command, sequence);
    payload = &s_response[PACKET_PAYLOAD_INDEX];
    payload[0] = adc_status_ok;
    payload[1] = 2U; /* ADC evaluation board */
    payload[2] = 1U;
    payload[3] = 0U;
    payload[4] = 0U;
    payload[5] = ADC_HID_PROTOCOL_VERSION;
    payload[6] = 0x1FU; /* descriptor, config and bulk streaming */
    payload[7] = name_length;
    memcpy(&payload[8], product_name, name_length);
    response_finish((uint8_t)(8U + name_length));
}

static void process_get_board_descriptor(uint8_t command, uint8_t sequence)
{
    uint8_t length;

    response_begin(command, sequence);
    s_response[PACKET_PAYLOAD_INDEX] = adc_status_ok;
    length = adc_board_encode_board_descriptor(
        &s_response[PACKET_PAYLOAD_INDEX + 1U],
        ADC_HID_MAX_PAYLOAD_SIZE - 1U);
    if (length == 0U) {
        response_status_only(command, sequence, adc_status_hardware_error);
        return;
    }
    response_finish((uint8_t)(length + 1U));
}

static void process_get_adc_descriptor(uint8_t command,
                                       uint8_t sequence,
                                       const uint8_t *payload,
                                       uint8_t payload_length)
{
    uint8_t length;

    if (payload_length != 1U) {
        response_status_only(command, sequence, adc_status_invalid_parameter);
        return;
    }
    response_begin(command, sequence);
    s_response[PACKET_PAYLOAD_INDEX] = adc_status_ok;
    length = adc_board_encode_adc_descriptor(
        payload[0], &s_response[PACKET_PAYLOAD_INDEX + 1U],
        ADC_HID_MAX_PAYLOAD_SIZE - 1U);
    if (length == 0U) {
        response_status_only(command, sequence, adc_status_out_of_range);
        return;
    }
    response_finish((uint8_t)(length + 1U));
}

static void process_get_channel_descriptor(uint8_t command,
                                           uint8_t sequence,
                                           const uint8_t *payload,
                                           uint8_t payload_length)
{
    uint8_t length;

    if (payload_length != 2U) {
        response_status_only(command, sequence, adc_status_invalid_parameter);
        return;
    }
    response_begin(command, sequence);
    s_response[PACKET_PAYLOAD_INDEX] = adc_status_ok;
    length = adc_board_encode_channel_descriptor(
        payload[0], payload[1],
        &s_response[PACKET_PAYLOAD_INDEX + 1U],
        ADC_HID_MAX_PAYLOAD_SIZE - 1U);
    if (length == 0U) {
        response_status_only(command, sequence, adc_status_out_of_range);
        return;
    }
    response_finish((uint8_t)(length + 1U));
}

static void process_get_config(uint8_t command, uint8_t sequence)
{
    response_begin(command, sequence);
    s_response[PACKET_PAYLOAD_INDEX] = adc_status_ok;
    adc_control_encode_config(
        &s_response[PACKET_PAYLOAD_INDEX + 1U],
        adc_control_get_config());
    response_finish(ADC_CONFIG_WIRE_SIZE + 1U);
}

static void process_validate_or_set(uint8_t command,
                                    uint8_t sequence,
                                    const uint8_t *payload,
                                    uint8_t payload_length)
{
    adc_runtime_config_t requested;
    adc_config_field_t invalid_field = adc_config_field_none;
    adc_protocol_status_t status;

    if (!adc_control_decode_config(&requested, payload, payload_length)) {
        printf("[ADC CONFIG] Decode failed: payload length=%u\n",
               payload_length);
        response_status_only(command, sequence, adc_status_invalid_parameter);
        return;
    }
    status = command == adc_cmd_set_adc_config
                 ? adc_control_set_config(&requested, &invalid_field)
                 : adc_control_validate(&requested, &invalid_field);
    if (command == adc_cmd_validate_adc_config) {
        printf("[ADC CONFIG] Validation %s: status=%u, field=%u\n",
               status == adc_status_ok ? "passed" : "failed",
               (unsigned int)status,
               (unsigned int)invalid_field);
    } else if (status != adc_status_ok) {
        printf("[ADC CONFIG] Apply failed: status=%u, field=%u\n",
               (unsigned int)status,
               (unsigned int)invalid_field);
    }

    response_begin(command, sequence);
    s_response[PACKET_PAYLOAD_INDEX] = (uint8_t)status;
    s_response[PACKET_PAYLOAD_INDEX + 1U] = (uint8_t)invalid_field;
    adc_control_encode_config(
        &s_response[PACKET_PAYLOAD_INDEX + 2U],
        status == adc_status_ok && command == adc_cmd_validate_adc_config
            ? &requested : adc_control_get_config());
    response_finish(ADC_CONFIG_WIRE_SIZE + 2U);
}

static void process_start_bulk_stream(uint8_t command,
                                      uint8_t sequence,
                                      const uint8_t *payload,
                                      uint8_t payload_length)
{
    uint32_t requested_sample_count;
    hpm_stat_t status;

    /*
     * A four-byte sample count makes the ADC snapshot finite before USB
     * upload begins. Keep an empty payload compatible with older host tools.
     */
    if (payload_length == 0U) {
        requested_sample_count = 65536U;
    } else if (payload_length == 4U) {
        requested_sample_count = read_u32_le(payload);
    } else {
        response_status_only(command, sequence, adc_status_invalid_parameter);
        return;
    }
    status = adc_bulk_stream_start(requested_sample_count);
    if (status != status_success) {
        response_status_only(
            command,
            sequence,
            status == status_invalid_argument
                ? adc_status_out_of_range
                : adc_status_hardware_error);
        return;
    }
    adc_control_set_busy(true);
    response_status_only(command, sequence, adc_status_ok);
}

static void process_stop_bulk_stream(uint8_t command,
                                     uint8_t sequence,
                                     uint8_t payload_length)
{
    if (payload_length != 0U) {
        response_status_only(command, sequence, adc_status_invalid_parameter);
        return;
    }
    adc_bulk_stream_stop();
    adc_control_set_busy(false);
    response_status_only(command, sequence, adc_status_ok);
}

static void process_get_bulk_status(uint8_t command,
                                    uint8_t sequence,
                                    uint8_t payload_length)
{
    uint8_t length;

    if (payload_length != 0U) {
        response_status_only(command, sequence, adc_status_invalid_parameter);
        return;
    }
    response_begin(command, sequence);
    s_response[PACKET_PAYLOAD_INDEX] = adc_status_ok;
    length = adc_bulk_stream_encode_status(
        &s_response[PACKET_PAYLOAD_INDEX + 1U],
        ADC_HID_MAX_PAYLOAD_SIZE - 1U);
    if (length != ADC_BULK_STATUS_WIRE_SIZE) {
        response_status_only(command, sequence, adc_status_hardware_error);
        return;
    }
    response_finish((uint8_t)(length + 1U));
}

static void process_request(const uint8_t *buffer, uint16_t size)
{
    uint8_t command = size > PACKET_COMMAND_INDEX
                          ? buffer[PACKET_COMMAND_INDEX] : 0U;
    uint8_t sequence = size > PACKET_SEQUENCE_INDEX
                           ? buffer[PACKET_SEQUENCE_INDEX] : 0U;
    uint8_t payload_length;
    const uint8_t *payload;

    if (size != ADC_HID_DATA_SIZE) {
        response_status_only(command, sequence, adc_status_invalid_parameter);
        return;
    }
    if (buffer[PACKET_VERSION_INDEX] != ADC_HID_PROTOCOL_VERSION) {
        response_status_only(command, sequence, adc_status_bad_version);
        return;
    }
    if (adc_crc8(buffer, PACKET_CRC_INDEX)
        != buffer[PACKET_CRC_INDEX]) {
        response_status_only(command, sequence, adc_status_bad_crc);
        return;
    }
    payload_length = buffer[PACKET_LENGTH_INDEX];
    if (payload_length > ADC_HID_MAX_PAYLOAD_SIZE) {
        response_status_only(command, sequence, adc_status_invalid_parameter);
        return;
    }
    payload = &buffer[PACKET_PAYLOAD_INDEX];

    switch (command) {
    case adc_cmd_get_device_info:
        process_get_device_info(command, sequence);
        break;
    case adc_cmd_get_board_descriptor:
        process_get_board_descriptor(command, sequence);
        break;
    case adc_cmd_get_adc_descriptor:
        process_get_adc_descriptor(command, sequence,
                                   payload, payload_length);
        break;
    case adc_cmd_get_channel_descriptor:
        process_get_channel_descriptor(command, sequence,
                                       payload, payload_length);
        break;
    case adc_cmd_get_adc_config:
        process_get_config(command, sequence);
        break;
    case adc_cmd_validate_adc_config:
    case adc_cmd_set_adc_config:
        process_validate_or_set(command, sequence,
                                payload, payload_length);
        break;
    case adc_cmd_start_bulk_stream:
        process_start_bulk_stream(command, sequence,
                                  payload, payload_length);
        break;
    case adc_cmd_stop_bulk_stream:
        process_stop_bulk_stream(command, sequence, payload_length);
        break;
    case adc_cmd_get_bulk_status:
        process_get_bulk_status(command, sequence, payload_length);
        break;
    case adc_cmd_ping:
        response_begin(command, sequence);
        s_response[PACKET_PAYLOAD_INDEX] = adc_status_ok;
        if (payload_length > ADC_HID_MAX_PAYLOAD_SIZE - 1U) {
            payload_length = ADC_HID_MAX_PAYLOAD_SIZE - 1U;
        }
        memcpy(&s_response[PACKET_PAYLOAD_INDEX + 1U],
               payload, payload_length);
        response_finish((uint8_t)(payload_length + 1U));
        break;
    default:
        response_status_only(command, sequence, adc_status_invalid_command);
        break;
    }
}

bool adc_hid_device_init(void)
{
    adc_control_init();
    adc_bulk_stream_init();
    return adc_usb_device_init();
}

void adc_hid_device_task(void)
{
    uint8_t request[ADC_HID_DATA_SIZE];

    adc_usb_device_task();
    if (adc_usb_device_take_disconnect()) {
        adc_bulk_stream_stop();
        adc_control_set_busy(false);
    }
    if (adc_usb_hid_take_request(request, sizeof(request))) {
        process_request(request, sizeof(request));
    }
    if (s_response_pending
        && adc_usb_hid_send_response(s_response,
                                     sizeof(s_response))) {
        s_response_pending = false;
    }
    adc_bulk_stream_task();
}

bool adc_hid_device_mounted(void)
{
    return adc_usb_device_mounted();
}
