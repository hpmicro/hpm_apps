/*
 * Copyright (c) 2022 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#include "board.h"
#include <math.h>
#include "hpm_common.h"
#include "monitor_profile.h"
#include "monitor_report.h"
#include "monitor.h"
#include "monitor_ticktime.h"
#include "adc_16_pmt.h"

#define ADC_SAMPLE_FREQ  (200000UL)

/*--------------------------------------------------------------------------
 * V3 Channel registration for host discovery and NOTIFY.
 * CH 0: ADC raw data (uint16_t array), reported via DMA double-buffer.
 * The bound variable is a placeholder — the real value lives in the DMA
 * buffer, so a per-channel GET handler overrides the default memory read.
 *--------------------------------------------------------------------------*/
static uint16_t adc_ch;
MONITOR_DEFINE_GLOBAL_VAR(adc_ch, 0, uint16_t, ADC_SAMPLE_FREQ, APP_ADC16_DMA_BUFF_LEN_IN_BYTES);

/*--------------------------------------------------------------------------
 * V3 GET handler: host can poll the latest ADC sample on demand.
 *--------------------------------------------------------------------------*/
static uint16_t app_channel_get(uint16_t channel, uint8_t type,
                                 uint8_t *data, uint16_t data_len)
{
    (void)channel;
    (void)type;
    (void)data_len;
    /* Return latest ADC value (first element of whichever buffer is current) */
    if (adc_get_buf_addr_point(0) != NULL)
        *(uint16_t *)data = *(uint16_t *)adc_get_buf_addr_point(0);
    else
        *(uint16_t *)data = 0;
    return RESULT_SUCCESS;
}

/*--------------------------------------------------------------------------
 * ADC data pump: check dual-buffer DMA completion, push entire array
 * via monitor_channel_report_array when buffer is ready.
 *--------------------------------------------------------------------------*/
static void monitor_adc_handle(void)
{
    if (adc_get_done(0) && adc_get_done(1)) {
        printf("adc dual buff full up!\r\n");
    }

    if (monitor_report_ch_is_released(0)) {
        if (adc_get_done(0)) {
            adc_clear_done(0);
            monitor_channel_report_array(0, adc_get_buf_addr_point(0),
                                         APP_ADC16_DMA_BUFF_LEN_IN_BYTES);
        }
        if (adc_get_done(1)) {
            adc_clear_done(1);
            monitor_channel_report_array(0, adc_get_buf_addr_point(1),
                                         APP_ADC16_DMA_BUFF_LEN_IN_BYTES);
        }
    }
}

int main(void)
{
    board_init();
    printf("HPM Monitor ADC V3 demo!\r\n");
    printf("__DATE__:%s, __TIME__:%s\r\n", __DATE__, __TIME__);

    adc_pmt_auto_config(ADC_SAMPLE_FREQ);
    /* Initialize monitor and register V3 channel handler */
    monitor_init();
    monitor_channel_register_handler(0, app_channel_get, NULL);

    while (1) {
        monitor_adc_handle();
        monitor_handle();
    }
    return 0;
}
