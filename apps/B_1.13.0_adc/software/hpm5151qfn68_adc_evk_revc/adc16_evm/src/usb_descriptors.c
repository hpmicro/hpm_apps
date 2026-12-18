#include "adc_usb_device.h"

#include <stdio.h>
#include <string.h>

#include "adc_hid_protocol.h"
#include "board.h"
#include "hpm_otp_drv.h"
#include "usb_config.h"
#include "usbd_core.h"
#include "usbd_hid.h"

#define ADC_USB_BUS_ID             (0U)
#define ADC_HID_INTERFACE          (0U)
#define ADC_VENDOR_INTERFACE       (1U)
#define ADC_INTERFACE_COUNT        (2U)

#define ADC_HID_OUT_ENDPOINT       (0x01U)
#define ADC_HID_IN_ENDPOINT        (0x81U)
#define ADC_VENDOR_OUT_ENDPOINT    (0x02U)
#define ADC_VENDOR_IN_ENDPOINT     (0x82U)

#define ADC_HID_ENDPOINT_SIZE      (64U)
#define ADC_HID_INTERVAL           (1U)
#define ADC_VENDOR_OUT_BUFFER_SIZE (512U)

#define ADC_MS_OS_20_VENDOR_CODE   (0x20U)
#define ADC_MS_OS_20_LENGTH        (0xB2U)
#define ADC_HID_DESCRIPTOR_LENGTH  (29U)
#define ADC_CONFIG_TOTAL_LENGTH \
    (9U + HID_CUSTOM_INOUT_DESCRIPTOR_LEN + 9U + 7U + 7U)

static const uint8_t s_device_descriptor[] = {
    USB_DEVICE_DESCRIPTOR_INIT(USB_2_1, 0x00, 0x00, 0x00,
                               ADC_USB_VID, ADC_USB_PID, 0x0104, 0x01),
};

static const uint8_t s_hid_report_descriptor[] = {
    0x06, 0x00, 0xFF,       /* Usage Page (Vendor Defined 0xFF00) */
    0x09, 0x01,             /* Usage (0x01) */
    0xA1, 0x01,             /* Collection (Application) */
    0x85, ADC_HID_REPORT_ID,/* Report ID */
    0x09, 0x01,             /* Usage */
    0x15, 0x00,             /* Logical Minimum (0) */
    0x26, 0xFF, 0x00,       /* Logical Maximum (255) */
    0x75, 0x08,             /* Report Size (8) */
    0x95, ADC_HID_DATA_SIZE,/* Report Count (63) */
    0x81, 0x02,             /* Input (Data, Variable, Absolute) */
    0x09, 0x01,             /* Usage */
    0x95, ADC_HID_DATA_SIZE,/* Report Count (63) */
    0x91, 0x02,             /* Output (Data, Variable, Absolute) */
    0xC0,                   /* End Collection */
};

static const uint8_t s_configuration_descriptor_hs[] = {
    USB_CONFIG_DESCRIPTOR_INIT(ADC_CONFIG_TOTAL_LENGTH,
                               ADC_INTERFACE_COUNT, 0x01,
                               USB_CONFIG_BUS_POWERED, 100),
    HID_CUSTOM_INOUT_DESCRIPTOR_INIT(
        ADC_HID_INTERFACE, 0x00, ADC_HID_DESCRIPTOR_LENGTH,
        ADC_HID_OUT_ENDPOINT, ADC_HID_IN_ENDPOINT,
        ADC_HID_ENDPOINT_SIZE, ADC_HID_INTERVAL),
    USB_INTERFACE_DESCRIPTOR_INIT(
        ADC_VENDOR_INTERFACE, 0x00, 0x02, 0xFF, 0x00, 0x00, 0x04),
    USB_ENDPOINT_DESCRIPTOR_INIT(
        ADC_VENDOR_OUT_ENDPOINT, USB_ENDPOINT_TYPE_BULK,
        USB_BULK_EP_MPS_HS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(
        ADC_VENDOR_IN_ENDPOINT, USB_ENDPOINT_TYPE_BULK,
        USB_BULK_EP_MPS_HS, 0x00),
};

static const uint8_t s_configuration_descriptor_fs[] = {
    USB_CONFIG_DESCRIPTOR_INIT(ADC_CONFIG_TOTAL_LENGTH,
                               ADC_INTERFACE_COUNT, 0x01,
                               USB_CONFIG_BUS_POWERED, 100),
    HID_CUSTOM_INOUT_DESCRIPTOR_INIT(
        ADC_HID_INTERFACE, 0x00, ADC_HID_DESCRIPTOR_LENGTH,
        ADC_HID_OUT_ENDPOINT, ADC_HID_IN_ENDPOINT,
        ADC_HID_ENDPOINT_SIZE, ADC_HID_INTERVAL),
    USB_INTERFACE_DESCRIPTOR_INIT(
        ADC_VENDOR_INTERFACE, 0x00, 0x02, 0xFF, 0x00, 0x00, 0x04),
    USB_ENDPOINT_DESCRIPTOR_INIT(
        ADC_VENDOR_OUT_ENDPOINT, USB_ENDPOINT_TYPE_BULK,
        USB_BULK_EP_MPS_FS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(
        ADC_VENDOR_IN_ENDPOINT, USB_ENDPOINT_TYPE_BULK,
        USB_BULK_EP_MPS_FS, 0x00),
};

static const uint8_t s_device_qualifier_descriptor[] = {
    USB_DEVICE_QUALIFIER_DESCRIPTOR_INIT(
        USB_2_0, 0x00, 0x00, 0x00, 0x01),
};

static const uint8_t s_other_speed_descriptor_hs[] = {
    USB_OTHER_SPEED_CONFIG_DESCRIPTOR_INIT(
        ADC_CONFIG_TOTAL_LENGTH, ADC_INTERFACE_COUNT, 0x01,
        USB_CONFIG_BUS_POWERED, 100),
    HID_CUSTOM_INOUT_DESCRIPTOR_INIT(
        ADC_HID_INTERFACE, 0x00, ADC_HID_DESCRIPTOR_LENGTH,
        ADC_HID_OUT_ENDPOINT, ADC_HID_IN_ENDPOINT,
        ADC_HID_ENDPOINT_SIZE, ADC_HID_INTERVAL),
    USB_INTERFACE_DESCRIPTOR_INIT(
        ADC_VENDOR_INTERFACE, 0x00, 0x02, 0xFF, 0x00, 0x00, 0x04),
    USB_ENDPOINT_DESCRIPTOR_INIT(
        ADC_VENDOR_OUT_ENDPOINT, USB_ENDPOINT_TYPE_BULK,
        USB_BULK_EP_MPS_FS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(
        ADC_VENDOR_IN_ENDPOINT, USB_ENDPOINT_TYPE_BULK,
        USB_BULK_EP_MPS_FS, 0x00),
};

static const uint8_t s_other_speed_descriptor_fs[] = {
    USB_OTHER_SPEED_CONFIG_DESCRIPTOR_INIT(
        ADC_CONFIG_TOTAL_LENGTH, ADC_INTERFACE_COUNT, 0x01,
        USB_CONFIG_BUS_POWERED, 100),
    HID_CUSTOM_INOUT_DESCRIPTOR_INIT(
        ADC_HID_INTERFACE, 0x00, ADC_HID_DESCRIPTOR_LENGTH,
        ADC_HID_OUT_ENDPOINT, ADC_HID_IN_ENDPOINT,
        ADC_HID_ENDPOINT_SIZE, ADC_HID_INTERVAL),
    USB_INTERFACE_DESCRIPTOR_INIT(
        ADC_VENDOR_INTERFACE, 0x00, 0x02, 0xFF, 0x00, 0x00, 0x04),
    USB_ENDPOINT_DESCRIPTOR_INIT(
        ADC_VENDOR_OUT_ENDPOINT, USB_ENDPOINT_TYPE_BULK,
        USB_BULK_EP_MPS_HS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(
        ADC_VENDOR_IN_ENDPOINT, USB_ENDPOINT_TYPE_BULK,
        USB_BULK_EP_MPS_HS, 0x00),
};

/*
 * Keep the existing Microsoft OS 2.0 descriptor and interface GUID so
 * Windows continues to bind interface 1 to WinUSB after the stack migration.
 */
static const uint8_t s_ms_os_20_descriptor[] = {
    0x0A, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x03, 0x06,
    ADC_MS_OS_20_LENGTH, 0x00,
    0x08, 0x00, 0x01, 0x00,
    0x00, 0x00, 0xA8, 0x00,
    0x08, 0x00, 0x02, 0x00,
    ADC_VENDOR_INTERFACE, 0x00, 0xA0, 0x00,
    0x14, 0x00, 0x03, 0x00,
    'W', 'I', 'N', 'U', 'S', 'B', 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x84, 0x00, 0x04, 0x00,
    0x07, 0x00, 0x2A, 0x00,
    'D', 0x00, 'e', 0x00, 'v', 0x00, 'i', 0x00,
    'c', 0x00, 'e', 0x00, 'I', 0x00, 'n', 0x00,
    't', 0x00, 'e', 0x00, 'r', 0x00, 'f', 0x00,
    'a', 0x00, 'c', 0x00, 'e', 0x00, 'G', 0x00,
    'U', 0x00, 'I', 0x00, 'D', 0x00, 's', 0x00,
    0x00, 0x00,
    0x50, 0x00,
    '{', 0x00, 'A', 0x00, 'D', 0x00, 'C', 0x00,
    '8', 0x00, '4', 0x00, '1', 0x00, '1', 0x00,
    '1', 0x00,
    '-', 0x00, '5', 0x00, '1', 0x00, '5', 0x00,
    '1', 0x00, '-', 0x00, '4', 0x00, '0', 0x00,
    '1', 0x00, '9', 0x00, '-', 0x00, '8', 0x00,
    '2', 0x00, '0', 0x00, '1', 0x00, '-', 0x00,
    '4', 0x00, '8', 0x00, '4', 0x00, 'D', 0x00,
    '4', 0x00, '3', 0x00, '4', 0x00, '2', 0x00,
    '5', 0x00, '5', 0x00, '4', 0x00, 'C', 0x00,
    '}', 0x00, 0x00, 0x00, 0x00, 0x00,
};

static const uint8_t s_bos_descriptor[] = {
    USB_BOS_HEADER_DESCRIPTOR_INIT(
        5 + USB_BOS_CAP_PLATFORM_WINUSB_DESCRIPTOR_LEN, 1),
    USB_BOS_CAP_PLATFORM_WINUSB_DESCRIPTOR_INIT(
        ADC_MS_OS_20_VENDOR_CODE, ADC_MS_OS_20_LENGTH),
};

static const struct usb_msosv2_descriptor s_msosv2 = {
    .compat_id = s_ms_os_20_descriptor,
    .compat_id_len = sizeof(s_ms_os_20_descriptor),
    .vendor_code = ADC_MS_OS_20_VENDOR_CODE,
};

static const struct usb_bos_descriptor s_bos = {
    .string = s_bos_descriptor,
    .string_len = sizeof(s_bos_descriptor),
};

static char s_serial_number[33];
static const char *s_string_descriptors[] = {
    (const char[]){0x09, 0x04},
    "HPMicro",
    "HPM ADC Evaluation Board",
    s_serial_number,
    "ADC Bulk Stream",
};

static USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX
uint8_t s_hid_out_buffer[ADC_HID_REPORT_SIZE];
static USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX
uint8_t s_hid_in_buffer[ADC_HID_REPORT_SIZE];
static USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX
uint8_t s_vendor_out_buffer[ADC_VENDOR_OUT_BUFFER_SIZE];
static uint8_t s_hid_request[ADC_HID_DATA_SIZE];

static volatile bool s_mounted;
static volatile bool s_disconnect_event;
static volatile bool s_configured_event;
static volatile bool s_hid_request_pending;
static volatile bool s_hid_in_busy;
static volatile bool s_bulk_in_busy;
static volatile uint8_t s_port_speed;

static struct usbd_interface s_hid_interface;
static struct usbd_interface s_vendor_interface;

static void make_serial_number(void)
{
    static const char hex[] = "0123456789ABCDEF";
    uint32_t uuid[4];
    const uint8_t *bytes = (const uint8_t *)uuid;

    for (uint32_t i = 0U; i < 4U; i++) {
        uuid[i] = otp_read_from_shadow(88U + i);
    }
    for (uint32_t i = 0U; i < sizeof(uuid); i++) {
        s_serial_number[i * 2U] = hex[bytes[i] >> 4U];
        s_serial_number[i * 2U + 1U] = hex[bytes[i] & 0x0FU];
    }
    s_serial_number[sizeof(uuid) * 2U] = '\0';
}

static const uint8_t *device_descriptor_callback(uint8_t speed)
{
    (void)speed;
    return s_device_descriptor;
}

static const uint8_t *configuration_descriptor_callback(uint8_t speed)
{
    if (speed == USB_SPEED_HIGH) {
        return s_configuration_descriptor_hs;
    }
    if (speed == USB_SPEED_FULL) {
        return s_configuration_descriptor_fs;
    }
    return NULL;
}

static const uint8_t *qualifier_descriptor_callback(uint8_t speed)
{
    (void)speed;
    return s_device_qualifier_descriptor;
}

static const uint8_t *other_speed_descriptor_callback(uint8_t speed)
{
    if (speed == USB_SPEED_HIGH) {
        return s_other_speed_descriptor_hs;
    }
    if (speed == USB_SPEED_FULL) {
        return s_other_speed_descriptor_fs;
    }
    return NULL;
}

static const char *string_descriptor_callback(uint8_t speed, uint8_t index)
{
    (void)speed;
    if (index >= (sizeof(s_string_descriptors)
                  / sizeof(s_string_descriptors[0]))) {
        return NULL;
    }
    return s_string_descriptors[index];
}

static const struct usb_descriptor s_descriptor = {
    .device_descriptor_callback = device_descriptor_callback,
    .config_descriptor_callback = configuration_descriptor_callback,
    .device_quality_descriptor_callback = qualifier_descriptor_callback,
    .other_speed_descriptor_callback = other_speed_descriptor_callback,
    .string_descriptor_callback = string_descriptor_callback,
    .msosv2_descriptor = &s_msosv2,
    .bos_descriptor = &s_bos,
};

static void queue_hid_request(const uint8_t *data, uint32_t length,
                              uint8_t report_id)
{
    const uint8_t *payload = data;
    uint32_t payload_length = length;

    if (s_hid_request_pending) {
        return;
    }
    if (payload_length == ADC_HID_REPORT_SIZE
        && payload[0] == ADC_HID_REPORT_ID) {
        payload++;
        payload_length--;
    } else if (report_id != ADC_HID_REPORT_ID) {
        return;
    }
    if (payload_length != ADC_HID_DATA_SIZE) {
        return;
    }
    memcpy(s_hid_request, payload, ADC_HID_DATA_SIZE);
    s_hid_request_pending = true;
}

static void hid_out_callback(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    queue_hid_request(s_hid_out_buffer, nbytes, ADC_HID_REPORT_ID);
    (void)usbd_ep_start_read(busid, ep, s_hid_out_buffer,
                             sizeof(s_hid_out_buffer));
}

static void hid_in_callback(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    (void)busid;
    (void)ep;
    (void)nbytes;
    s_hid_in_busy = false;
}

static void vendor_out_callback(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    (void)nbytes;
    (void)usbd_ep_start_read(busid, ep, s_vendor_out_buffer,
                             sizeof(s_vendor_out_buffer));
}

static void vendor_in_callback(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    (void)busid;
    (void)ep;
    (void)nbytes;
    s_bulk_in_busy = false;
}

static struct usbd_endpoint s_hid_out_endpoint = {
    .ep_addr = ADC_HID_OUT_ENDPOINT,
    .ep_cb = hid_out_callback,
};

static struct usbd_endpoint s_hid_in_endpoint = {
    .ep_addr = ADC_HID_IN_ENDPOINT,
    .ep_cb = hid_in_callback,
};

static struct usbd_endpoint s_vendor_out_endpoint = {
    .ep_addr = ADC_VENDOR_OUT_ENDPOINT,
    .ep_cb = vendor_out_callback,
};

static struct usbd_endpoint s_vendor_in_endpoint = {
    .ep_addr = ADC_VENDOR_IN_ENDPOINT,
    .ep_cb = vendor_in_callback,
};

static void usb_event_handler(uint8_t busid, uint8_t event)
{
    switch (event) {
    case USBD_EVENT_RESET:
        s_mounted = false;
        s_hid_in_busy = false;
        s_bulk_in_busy = false;
        break;
    case USBD_EVENT_DISCONNECTED:
        s_mounted = false;
        s_hid_in_busy = false;
        s_bulk_in_busy = false;
        s_disconnect_event = true;
        break;
    case USBD_EVENT_CONFIGURED:
        s_mounted = true;
        s_port_speed = usbd_get_port_speed(busid);
        s_configured_event = true;
        s_hid_in_busy = false;
        s_bulk_in_busy = false;
        (void)usbd_ep_start_read(busid, ADC_HID_OUT_ENDPOINT,
                                 s_hid_out_buffer,
                                 sizeof(s_hid_out_buffer));
        (void)usbd_ep_start_read(busid, ADC_VENDOR_OUT_ENDPOINT,
                                 s_vendor_out_buffer,
                                 sizeof(s_vendor_out_buffer));
        break;
    default:
        break;
    }
}

void usbd_hid_get_report(uint8_t busid, uint8_t intf, uint8_t report_id,
                         uint8_t report_type, uint8_t **data, uint32_t *len)
{
    (void)busid;
    (void)intf;
    (void)report_type;
    if (report_id == ADC_HID_REPORT_ID) {
        *data = &s_hid_in_buffer[1];
        *len = ADC_HID_DATA_SIZE;
    } else {
        *len = 0U;
    }
}

void usbd_hid_set_report(uint8_t busid, uint8_t intf, uint8_t report_id,
                         uint8_t report_type, uint8_t *report,
                         uint32_t report_len)
{
    (void)busid;
    (void)intf;
    (void)report_type;
    queue_hid_request(report, report_len, report_id);
}

bool adc_usb_device_init(void)
{
    make_serial_number();
    memset(s_hid_out_buffer, 0, sizeof(s_hid_out_buffer));
    memset(s_hid_in_buffer, 0, sizeof(s_hid_in_buffer));
    memset(s_vendor_out_buffer, 0, sizeof(s_vendor_out_buffer));
    s_mounted = false;
    s_disconnect_event = false;
    s_configured_event = false;
    s_hid_request_pending = false;
    s_hid_in_busy = false;
    s_bulk_in_busy = false;
    s_port_speed = USB_SPEED_UNKNOWN;

    board_init_usb((USB_Type *)CONFIG_HPM_USBD_BASE);
    intc_set_irq_priority(CONFIG_HPM_USBD_IRQn, 1);

    usbd_desc_register(ADC_USB_BUS_ID, &s_descriptor);
    usbd_add_interface(
        ADC_USB_BUS_ID,
        usbd_hid_init_intf(ADC_USB_BUS_ID, &s_hid_interface,
                           s_hid_report_descriptor,
                           sizeof(s_hid_report_descriptor)));
    usbd_add_endpoint(ADC_USB_BUS_ID, &s_hid_out_endpoint);
    usbd_add_endpoint(ADC_USB_BUS_ID, &s_hid_in_endpoint);
    usbd_add_interface(ADC_USB_BUS_ID, &s_vendor_interface);
    usbd_add_endpoint(ADC_USB_BUS_ID, &s_vendor_out_endpoint);
    usbd_add_endpoint(ADC_USB_BUS_ID, &s_vendor_in_endpoint);

    return usbd_initialize(ADC_USB_BUS_ID, CONFIG_HPM_USBD_BASE,
                           usb_event_handler) == 0;
}

void adc_usb_device_task(void)
{
    if (s_configured_event) {
        uint8_t speed = s_port_speed;

        s_configured_event = false;
        printf("[USB] CherryUSB configured at %s speed, Bulk MPS=%u\n",
               speed == USB_SPEED_HIGH ? "High" : "Full",
               (unsigned int)usbd_get_ep_mps(
                   ADC_USB_BUS_ID, ADC_VENDOR_IN_ENDPOINT));
    }
}

bool adc_usb_device_mounted(void)
{
    return s_mounted && usb_device_is_configured(ADC_USB_BUS_ID);
}

bool adc_usb_device_take_disconnect(void)
{
    bool occurred = s_disconnect_event;

    s_disconnect_event = false;
    return occurred;
}

bool adc_usb_hid_take_request(uint8_t *request, uint32_t request_size)
{
    if (!s_hid_request_pending || request == NULL
        || request_size < ADC_HID_DATA_SIZE) {
        return false;
    }
    memcpy(request, s_hid_request, ADC_HID_DATA_SIZE);
    s_hid_request_pending = false;
    return true;
}

bool adc_usb_hid_send_response(const uint8_t *response,
                               uint32_t response_size)
{
    int result;

    if (!adc_usb_device_mounted() || s_hid_in_busy
        || response == NULL || response_size != ADC_HID_DATA_SIZE) {
        return false;
    }
    s_hid_in_buffer[0] = ADC_HID_REPORT_ID;
    memcpy(&s_hid_in_buffer[1], response, ADC_HID_DATA_SIZE);
    s_hid_in_busy = true;
    result = usbd_ep_start_write(ADC_USB_BUS_ID, ADC_HID_IN_ENDPOINT,
                                 s_hid_in_buffer,
                                 sizeof(s_hid_in_buffer));
    if (result < 0) {
        s_hid_in_busy = false;
        return false;
    }
    return true;
}

bool adc_usb_bulk_ready(void)
{
    return adc_usb_device_mounted() && !s_bulk_in_busy;
}

bool adc_usb_bulk_submit(const uint8_t *data, uint32_t length)
{
    int result;

    if (!adc_usb_bulk_ready() || data == NULL || length == 0U) {
        return false;
    }
    s_bulk_in_busy = true;
    result = usbd_ep_start_write(ADC_USB_BUS_ID,
                                 ADC_VENDOR_IN_ENDPOINT,
                                 data, length);
    if (result < 0) {
        s_bulk_in_busy = false;
        return false;
    }
    return true;
}
