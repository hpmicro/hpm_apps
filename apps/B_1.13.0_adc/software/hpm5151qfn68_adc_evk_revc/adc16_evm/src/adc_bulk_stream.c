#include "adc_bulk_stream.h"

#include <stdio.h>
#include <string.h>

#include "adc_bulk_protocol.h"
#include "adc_capture.h"
#include "adc_control.h"
#include "adc_usb_device.h"
#include "usb_config.h"

#define ADC_BULK_FRAMES_PER_TRANSFER (2U)
#define ADC_BULK_TRANSFER_SIZE \
    (ADC_BULK_FRAME_SIZE * ADC_BULK_FRAMES_PER_TRANSFER)
#define ADC_BULK_MAX_REQUESTED_SAMPLES (134217728UL)

static USB_NOCACHE_RAM_SECTION
__attribute__((aligned(CONFIG_USB_ALIGN_SIZE)))
uint8_t s_transfers[2][ADC_BULK_TRANSFER_SIZE];
static uint32_t s_crc_table[256];
static uint32_t s_frame_sequence;
static uint32_t s_next_sample;
static uint32_t s_frames_sent;
static uint32_t s_bytes_sent;
static uint32_t s_last_crc;
static bool s_streaming;
static uint8_t s_fill_transfer_index;
static uint8_t s_filled_frames;
static uint32_t s_requested_samples;
static uint32_t s_snapshot_samples;

static void init_crc32_table(void)
{
    for (uint32_t value = 0U; value < 256U; value++) {
        uint32_t crc = value;

        for (uint32_t bit = 0U; bit < 8U; bit++) {
            crc = (crc & 1U) != 0U
                      ? (crc >> 1U) ^ 0xEDB88320UL
                      : crc >> 1U;
        }
        s_crc_table[value] = crc;
    }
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

static uint32_t crc32_ieee(const uint8_t *data, uint32_t length)
{
    uint32_t crc = 0xFFFFFFFFUL;

    for (uint32_t i = 0U; i < length; i++) {
        crc = (crc >> 8U)
              ^ s_crc_table[(crc ^ data[i]) & 0xFFU];
    }
    return ~crc;
}

static bool build_frame(uint8_t *frame)
{
    const uint16_t sample_count = ADC_BULK_SAMPLES_PER_FRAME;
    const uint32_t payload_bytes =
        (uint32_t)sample_count * ADC_BULK_SAMPLE_SIZE;
    const uint32_t crc_offset = ADC_BULK_HEADER_SIZE + payload_bytes;
    uint16_t capture_events;
    uint16_t frame_flags = 0U;

    /*
     * HPM5151 is little-endian and the wire sample is uint16 little-endian.
     * Write conversion results directly into the aligned frame payload to
     * avoid a second 2034-sample copy/packing pass for every USB frame.
     */
    if (adc_capture_read_samples(
            (uint16_t *)&frame[ADC_BULK_HEADER_SIZE],
            sample_count) != sample_count) {
        return false;
    }
    capture_events = adc_capture_take_events();
    if ((capture_events & adc_capture_event_overrun) != 0U) {
        frame_flags |= adc_bulk_flag_adc_overrun;
    }
    if ((capture_events & adc_capture_event_hardware_error) != 0U) {
        frame_flags |= adc_bulk_flag_adc_error;
    }

    write_u32_le(&frame[adc_bulk_offset_magic], ADC_BULK_FRAME_MAGIC);
    frame[adc_bulk_offset_version] = ADC_BULK_PROTOCOL_VERSION;
    frame[adc_bulk_offset_header_size] = ADC_BULK_HEADER_SIZE;
    write_u16_le(&frame[adc_bulk_offset_flags], frame_flags);
    write_u32_le(&frame[adc_bulk_offset_frame_sequence],
                 s_frame_sequence);
    write_u32_le(&frame[adc_bulk_offset_first_sample], s_next_sample);
    write_u16_le(&frame[adc_bulk_offset_sample_count], sample_count);
    frame[adc_bulk_offset_sample_size] = ADC_BULK_SAMPLE_SIZE;
    frame[adc_bulk_offset_channel_count] = 1U;
    write_u32_le(&frame[adc_bulk_offset_payload_bytes], payload_bytes);

    s_last_crc = crc32_ieee(frame, crc_offset);
    write_u32_le(&frame[crc_offset], s_last_crc);
    return true;
}

void adc_bulk_stream_init(void)
{
    init_crc32_table();
    adc_capture_init();
    memset(s_transfers, 0, sizeof(s_transfers));
    s_frame_sequence = 0U;
    s_next_sample = 0U;
    s_frames_sent = 0U;
    s_bytes_sent = 0U;
    s_last_crc = 0U;
    s_streaming = false;
    s_fill_transfer_index = 0U;
    s_filled_frames = 0U;
    s_requested_samples = 0U;
    s_snapshot_samples = 0U;
}

hpm_stat_t adc_bulk_stream_start(uint32_t requested_sample_count)
{
    hpm_stat_t status;
    uint32_t frame_count;

    if (s_streaming) {
        return status_success;
    }
    if (requested_sample_count == 0U
        || requested_sample_count
               > ADC_BULK_MAX_REQUESTED_SAMPLES) {
        return status_invalid_argument;
    }
    frame_count =
        (requested_sample_count + ADC_BULK_SAMPLES_PER_FRAME - 1U)
        / ADC_BULK_SAMPLES_PER_FRAME;
    /*
     * Keep every device transfer at two 4096-byte frames. A lone final frame
     * is an exact multiple of the 512-byte HS max packet and does not complete
     * the host's larger asynchronous read without an extra ZLP. Capturing one
     * padding frame keeps every normal transfer at 8 KiB and lets the host
     * discard samples beyond its exact requested limit.
     */
    if ((frame_count & 1U) != 0U) {
        frame_count++;
    }
    s_snapshot_samples = frame_count * ADC_BULK_SAMPLES_PER_FRAME;
    status = adc_capture_start(adc_control_get_config(),
                               s_snapshot_samples);
    if (status != status_success) {
        printf("[ADC BULK] Streaming capture failed: status=%ld\n",
               (long)status);
        return status;
    }

    s_frame_sequence = 0U;
    s_next_sample = 0U;
    s_frames_sent = 0U;
    s_bytes_sent = 0U;
    s_last_crc = 0U;
    s_streaming = true;
    s_filled_frames = 0U;
    s_requested_samples = requested_sample_count;
    printf("[ADC BULK] Concurrent capture/upload started: "
           "requested=%lu, captured=%lu, frame=%u bytes, samples/frame=%u\n",
           (unsigned long)s_requested_samples,
           (unsigned long)s_snapshot_samples,
           ADC_BULK_FRAME_SIZE,
           ADC_BULK_SAMPLES_PER_FRAME);
    return status_success;
}

void adc_bulk_stream_stop(void)
{
    if (!s_streaming) {
        adc_capture_stop();
        return;
    }
    s_streaming = false;
    adc_capture_stop();
    printf("[ADC BULK] Stream stopped: frames=%lu, bytes=%lu, "
           "samples=%lu, overruns=%lu, hardware_errors=%lu\n",
           (unsigned long)s_frames_sent,
           (unsigned long)s_bytes_sent,
           (unsigned long)s_next_sample,
           (unsigned long)adc_capture_overrun_count(),
           (unsigned long)adc_capture_hardware_error_count());
}

void adc_bulk_stream_task(void)
{
    uint8_t *frame;
    uint8_t frames_to_submit;
    uint32_t transfer_size;

    if (!s_streaming || !adc_usb_device_mounted()) {
        return;
    }

    while (s_filled_frames < ADC_BULK_FRAMES_PER_TRANSFER
           && adc_capture_available_samples()
                  >= ADC_BULK_SAMPLES_PER_FRAME) {
        frame = &s_transfers[s_fill_transfer_index]
                            [s_filled_frames * ADC_BULK_FRAME_SIZE];
        if (!build_frame(frame)) {
            break;
        }
        s_filled_frames++;
        s_frame_sequence++;
        s_next_sample += ADC_BULK_SAMPLES_PER_FRAME;
    }
    /*
     * Streaming normally submits two frames per USB transfer. A finite
     * snapshot can end with one frame, so flush that final frame as soon as
     * the captured sample store is exhausted.
     */
    if (s_filled_frames > 0U
        && (s_filled_frames == ADC_BULK_FRAMES_PER_TRANSFER
            || adc_capture_available_samples()
                   < ADC_BULK_SAMPLES_PER_FRAME)
        && adc_usb_bulk_ready()) {
        frames_to_submit = s_filled_frames;
        transfer_size =
            (uint32_t)frames_to_submit * ADC_BULK_FRAME_SIZE;
        if (adc_usb_bulk_submit(s_transfers[s_fill_transfer_index],
                                transfer_size)) {
            s_fill_transfer_index ^= 1U;
            s_filled_frames = 0U;
            s_frames_sent += frames_to_submit;
            s_bytes_sent += transfer_size;
        }
    }
}

bool adc_bulk_stream_active(void)
{
    return s_streaming;
}

uint8_t adc_bulk_stream_encode_status(uint8_t *payload,
                                      uint8_t payload_capacity)
{
    if (payload == NULL || payload_capacity < ADC_BULK_STATUS_WIRE_SIZE) {
        return 0U;
    }

    memset(payload, 0, ADC_BULK_STATUS_WIRE_SIZE);
    payload[0] = s_streaming ? 1U : 0U;
    payload[1] = ADC_BULK_PROTOCOL_VERSION;
    write_u16_le(&payload[2], ADC_BULK_FRAME_SIZE);
    write_u32_le(&payload[4], s_frames_sent);
    write_u32_le(&payload[8], s_bytes_sent);
    write_u32_le(&payload[12], s_frame_sequence);
    write_u32_le(&payload[16], s_next_sample);
    write_u32_le(&payload[20], s_last_crc);
    return ADC_BULK_STATUS_WIRE_SIZE;
}
