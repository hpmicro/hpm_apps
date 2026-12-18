#ifndef ADC_HID_DEVICE_H
#define ADC_HID_DEVICE_H

#include <stdbool.h>

bool adc_hid_device_init(void);
void adc_hid_device_task(void);
bool adc_hid_device_mounted(void);

#endif /* ADC_HID_DEVICE_H */
