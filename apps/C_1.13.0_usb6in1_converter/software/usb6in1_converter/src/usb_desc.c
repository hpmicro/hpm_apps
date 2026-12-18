/**
 * @file usb_desc.c
 * @brief USB composite descriptors and Windows interface discovery.
 */

/*
 * usb6in1_converter USB composite device descriptors
 *
 * Structure: device descriptor + config descriptor (CDC intf 0-1 + SPI 2 +
 * PWM 3 + CAN 4 + I2C 5 + GPIO 6) + MS OS 2.0 multi-interface WinUSB
 * (5 subsets) + BOS.
 *
 * Driverless principle: the MS OS 2.0 descriptor (vendor code 0x17)
 * declares interfaces 2-6 as WinUSB-compatible, so Windows 8.1+ installs
 * the WinUSB driver automatically, no .inf required.
 */

#include "usbd_core.h"
#include "usbd_cdc_acm.h"
#include "usb_desc.h"
#include "cdc_acm.h"

#define USBD_WINUSB_VENDOR_CODE 0x17

#define USB_CONFIG_SIZE (9 + CDC_ACM_DESCRIPTOR_LEN + 5 * 23)
#define INTF_NUM 7 /* 0/1 CDC, 2 SPI, 3 PWM, 4 CAN, 5 I2C, 6 GPIO */

/* ======================= MS OS 2.0 (multi-interface WinUSB) =================== */
static const uint8_t winusb_compat_id_desc[] = {
    USB_MSOSV2_COMP_ID_SET_HEADER_DESCRIPTOR_INIT(WINUSB_DESCRIPTOR_SET_HEADER_SIZE +
                                                  5 * USB_MSOSV2_COMP_ID_FUNCTION_WINUSB_MULTI_DESCRIPTOR_LEN),
    USB_MSOSV2_COMP_ID_FUNCTION_WINUSB_MULTI_DESCRIPTOR_INIT(INTF_SPI),
    USB_MSOSV2_COMP_ID_FUNCTION_WINUSB_MULTI_DESCRIPTOR_INIT(INTF_PWM),
    USB_MSOSV2_COMP_ID_FUNCTION_WINUSB_MULTI_DESCRIPTOR_INIT(INTF_CAN),
    USB_MSOSV2_COMP_ID_FUNCTION_WINUSB_MULTI_DESCRIPTOR_INIT(INTF_I2C),
    USB_MSOSV2_COMP_ID_FUNCTION_WINUSB_MULTI_DESCRIPTOR_INIT(INTF_GPIO),
};

static const uint8_t bos_descriptor_bytes[] = {
    USB_BOS_HEADER_DESCRIPTOR_INIT(5 + USB_BOS_CAP_PLATFORM_WINUSB_DESCRIPTOR_LEN, 1),
    USB_BOS_CAP_PLATFORM_WINUSB_DESCRIPTOR_INIT(USBD_WINUSB_VENDOR_CODE, sizeof(winusb_compat_id_desc)),
};

const struct usb_msosv2_descriptor msosv2_desc = {
    .vendor_code = USBD_WINUSB_VENDOR_CODE,
    .compat_id = winusb_compat_id_desc,
    .compat_id_len = sizeof(winusb_compat_id_desc),
};

const struct usb_bos_descriptor bos_desc = {.string = bos_descriptor_bytes,
                                            .string_len = sizeof(bos_descriptor_bytes)};

/* ======================= Device descriptor ======================= */
static const uint8_t device_descriptor[] = {
    USB_DEVICE_DESCRIPTOR_INIT(USB_2_1, 0xEF, 0x02, 0x01, USBD_VID, USBD_PID_USB6IN1, 0x0100, 0x01),
};

/* ======================= Config descriptor (HS) ======================= */
static const uint8_t config_descriptor_hs[] = {
    USB_CONFIG_DESCRIPTOR_INIT(USB_CONFIG_SIZE, INTF_NUM, 0x01, USB_CONFIG_BUS_POWERED, USBD_MAX_POWER),
    /* CDC ACM: intf 0-1 (IAD auto), EP 0x83 INT IN / 0x02 OUT / 0x81 IN */
    CDC_ACM_DESCRIPTOR_INIT(0x00, CDC_INT_EP, CDC_OUT_EP, CDC_IN_EP, USB_BULK_EP_MPS_HS, 0x00),
    /* SPI: intf 2, WinUSB bulk 0x84 IN / 0x01 OUT */
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_SPI, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_SPI_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_SPI_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
    /* PWM: intf 3, WinUSB bulk 0x85 IN / 0x05 OUT */
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_PWM, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_PWM_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_PWM_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
    /* CAN: intf 4, WinUSB bulk 0x86 IN / 0x06 OUT */
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_CAN, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_CAN_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_CAN_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
    /* I2C: intf 5, WinUSB bulk 0x87 IN / 0x07 OUT */
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_I2C, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_I2C_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_I2C_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
    /* GPIO: intf 6, WinUSB bulk 0x88 IN / 0x08 OUT */
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_GPIO, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_GPIO_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_GPIO_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
};

/* ======================= Config descriptor (FS) ======================= */
static const uint8_t config_descriptor_fs[] = {
    USB_CONFIG_DESCRIPTOR_INIT(USB_CONFIG_SIZE, INTF_NUM, 0x01, USB_CONFIG_BUS_POWERED, USBD_MAX_POWER),
    CDC_ACM_DESCRIPTOR_INIT(0x00, CDC_INT_EP, CDC_OUT_EP, CDC_IN_EP, USB_BULK_EP_MPS_FS, 0x00),
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_SPI, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_SPI_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_SPI_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_PWM, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_PWM_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_PWM_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_CAN, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_CAN_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_CAN_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_I2C, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_I2C_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_I2C_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_GPIO, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_GPIO_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_GPIO_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
};

static const uint8_t device_quality_descriptor[] = {
    USB_DEVICE_QUALIFIER_DESCRIPTOR_INIT(USB_2_0, 0xEF, 0x02, 0x01, 0x01),
};

/* ======================= Other-speed config ======================= */
static const uint8_t other_speed_config_descriptor_hs[] = {
    USB_OTHER_SPEED_CONFIG_DESCRIPTOR_INIT(USB_CONFIG_SIZE, INTF_NUM, 0x01, USB_CONFIG_BUS_POWERED, USBD_MAX_POWER),
    CDC_ACM_DESCRIPTOR_INIT(0x00, CDC_INT_EP, CDC_OUT_EP, CDC_IN_EP, USB_BULK_EP_MPS_FS, 0x00),
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_SPI, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_SPI_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_SPI_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_PWM, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_PWM_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_PWM_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_CAN, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_CAN_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_CAN_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_I2C, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_I2C_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_I2C_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_GPIO, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_GPIO_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_GPIO_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_FS, 0x00),
};

static const uint8_t other_speed_config_descriptor_fs[] = {
    USB_OTHER_SPEED_CONFIG_DESCRIPTOR_INIT(USB_CONFIG_SIZE, INTF_NUM, 0x01, USB_CONFIG_BUS_POWERED, USBD_MAX_POWER),
    CDC_ACM_DESCRIPTOR_INIT(0x00, CDC_INT_EP, CDC_OUT_EP, CDC_IN_EP, USB_BULK_EP_MPS_HS, 0x00),
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_SPI, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_SPI_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_SPI_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_PWM, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_PWM_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_PWM_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_CAN, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_CAN_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_CAN_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_I2C, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_I2C_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_I2C_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
    USB_INTERFACE_DESCRIPTOR_INIT(INTF_GPIO, 0x00, 0x02, 0xff, 0xff, 0x00, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_GPIO_IN, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(EP_GPIO_OUT, USB_ENDPOINT_TYPE_BULK, USB_BULK_EP_MPS_HS, 0x00),
};

/* ======================= String descriptors ======================= */
static const char *string_descriptors[] = {
    (const char[]){0x09, 0x04}, /* Langid */
    "HPMicro",                  /* Manufacturer */
    "usb6in1_converter",       /* Product */
    "20260909",                 /* Serial Number */
};

/* ======================= Callbacks ======================= */
static const uint8_t *device_descriptor_callback(uint8_t speed)
{
    (void)speed;
    return device_descriptor;
}

static const uint8_t *config_descriptor_callback(uint8_t speed)
{
    if (speed == USB_SPEED_HIGH) {
        return config_descriptor_hs;
    } else if (speed == USB_SPEED_FULL) {
        return config_descriptor_fs;
    } else {
        return NULL;
    }
}

static const uint8_t *device_quality_descriptor_callback(uint8_t speed)
{
    (void)speed;
    return device_quality_descriptor;
}

static const uint8_t *other_speed_config_descriptor_callback(uint8_t speed)
{
    if (speed == USB_SPEED_HIGH) {
        return other_speed_config_descriptor_hs;
    } else if (speed == USB_SPEED_FULL) {
        return other_speed_config_descriptor_fs;
    } else {
        return NULL;
    }
}

static const char *string_descriptor_callback(uint8_t speed, uint8_t index)
{
    (void)speed;
    if (index >= (sizeof(string_descriptors) / sizeof(char *))) {
        return NULL;
    }
    return string_descriptors[index];
}

const struct usb_descriptor usb6in1_descriptor = {
    .device_descriptor_callback = device_descriptor_callback,
    .config_descriptor_callback = config_descriptor_callback,
    .device_quality_descriptor_callback = device_quality_descriptor_callback,
    .other_speed_descriptor_callback = other_speed_config_descriptor_callback,
    .string_descriptor_callback = string_descriptor_callback,
    .msosv2_descriptor = &msosv2_desc,
    .bos_descriptor = &bos_desc,
};
