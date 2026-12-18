#include <stdio.h>

#include "adc_hid_device.h"
#include "board.h"

int main(void)
{
    board_init();
    printf("HPM ADC Evaluation firmware starting\n");

    /*
     * adc_hid_device_init() applies the default ADC configuration before USB
     * enumeration. Later SET_ADC_CONFIG requests may select another ADC and
     * channel. Sampling itself starts only after START_BULK_STREAM.
     */
    if (!adc_hid_device_init()) {
        printf("ADC USB device initialization failed\n");
        while (1) {
        }
    }

    printf("ADC HID control and real ADC Bulk capture are ready "
           "(VID:PID 34B7:ADCE).\n");
    while (1) {
        adc_hid_device_task();
    }
}
