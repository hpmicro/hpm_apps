#ifndef ADC_USB_DEVICE_H
#define ADC_USB_DEVICE_H

#include <stdbool.h>
#include <stdint.h>

bool adc_usb_device_init(void);
void adc_usb_device_task(void);
bool adc_usb_device_mounted(void);
bool adc_usb_device_take_disconnect(void);

bool adc_usb_hid_take_request(uint8_t *request, uint32_t request_size);
bool adc_usb_hid_send_response(const uint8_t *response,
                               uint32_t response_size);

bool adc_usb_bulk_ready(void);
bool adc_usb_bulk_submit(const uint8_t *data, uint32_t length);

#endif /* ADC_USB_DEVICE_H */
