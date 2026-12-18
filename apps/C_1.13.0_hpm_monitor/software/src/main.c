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

ATTR_PLACE_AT_FAST_RAM_INIT_WITH_ALIGNMENT(4) int test_square_array[1024];
ATTR_PLACE_AT_FAST_RAM_INIT_WITH_ALIGNMENT(4) float test_sine_array[1024];

ATTR_PLACE_AT_FAST_RAM_INIT_WITH_ALIGNMENT(4) float test_triangule_wave = 0;
ATTR_PLACE_AT_FAST_RAM_INIT_WITH_ALIGNMENT(4) float test_sine_wave = 0;
ATTR_PLACE_AT_FAST_RAM_INIT_WITH_ALIGNMENT(4) int test_square_wave = 0;
ATTR_PLACE_AT_FAST_RAM_INIT_WITH_ALIGNMENT(4) float test_sawtooth_wave = 0;
ATTR_PLACE_AT_FAST_RAM_INIT_WITH_ALIGNMENT(4) int test_int = 0;
ATTR_PLACE_AT_FAST_RAM_INIT_WITH_ALIGNMENT(4) bool test_bool = false;
ATTR_PLACE_AT_FAST_RAM_INIT_WITH_ALIGNMENT(4) bool register_test = false;
ATTR_PLACE_AT_FAST_RAM_INIT_WITH_ALIGNMENT(4) float test_float = 0;



#define SAMPLE_RATE 44100
#define FREQUENCY   440
#define AMPLITUDE   500

MONITOR_DEFINE_GLOBAL_VAR(test_triangule_wave, 0, float, 100, 0);
MONITOR_DEFINE_GLOBAL_VAR(test_sawtooth_wave, 1, float, 100, 0);
MONITOR_DEFINE_GLOBAL_VAR(test_square_wave, 2, int32_t, 100, 1024);
MONITOR_DEFINE_GLOBAL_VAR(test_sine_wave, 3, float, 100, 1024);

typedef struct {
    float triangule_wave;
    float sawtooth_wave;
    int32_t square_wave;
    float sine_wave;
} monitor_test_t;

monitor_test_t monitor_tests = { 0 };

#define MONITOR_STRUCT_TRIANGULE monitor_tests.triangule_wave
#define MONITOR_STRUCT_SAWTOOTH monitor_tests.sawtooth_wave
#define MONITOR_STRUCT_SQUARE monitor_tests.square_wave
#define MONITOR_STRUCT_SINE monitor_tests.sine_wave
MONITOR_DEFINE_GLOBAL_VAR(MONITOR_STRUCT_TRIANGULE, 4, float, 100, 0);
MONITOR_DEFINE_GLOBAL_VAR(MONITOR_STRUCT_SAWTOOTH, 5, float, 100, 0);
MONITOR_DEFINE_GLOBAL_VAR(MONITOR_STRUCT_SQUARE, 6, int32_t, 100, 0);
MONITOR_DEFINE_GLOBAL_VAR(MONITOR_STRUCT_SINE, 7, float, 100, 0);

static void triangule_wave_handle(void)
{
    static int i = 0;
    float t;
    if (i > SAMPLE_RATE)
        i = 0;
    t = (float)((float)i / SAMPLE_RATE);
    test_triangule_wave = (float)(AMPLITUDE * (2.0 * fabs(2.0 * t * FREQUENCY - floor(2.0 * t * FREQUENCY + 0.5)) - 1.0));
    i++;
    monitor_tests.triangule_wave = test_triangule_wave;
}

static void sine_wave_handle(void)
{
    static int i = 0;
    float t;
    if (i > SAMPLE_RATE)
        i = 0;
    t = (float)((float)i / SAMPLE_RATE);
    test_sine_wave = (float)(AMPLITUDE * sin(2.0 * M_PI * FREQUENCY * t));
    i++;
    monitor_tests.sine_wave = test_sine_wave;
}

static void square_ware_handle(void)
{
    static int i = 0;
    float t;
    if (i > SAMPLE_RATE)
        i = 0;
    t = (float)((float)i / SAMPLE_RATE);
    test_square_wave = (fmod(t * FREQUENCY, 1.0) < 0.5) ? AMPLITUDE : -AMPLITUDE;
    i++;
    monitor_tests.square_wave = test_square_wave;
}

static void sawtooth_ware_handle(void)
{
    static int i = 0;
    float t;
    if (i > SAMPLE_RATE)
        i = 0;
    t = (float)((float)i / SAMPLE_RATE);
    test_sawtooth_wave = (float)(AMPLITUDE * (t * FREQUENCY - floor(t * FREQUENCY)));
    i++;
    monitor_tests.sawtooth_wave = test_sawtooth_wave;
}

static void timer_cb(void)
{
    static uint32_t index1 = 0;
    static uint32_t index2 = 0;
    static uint32_t count = 0;

    monitor_channel_add_data(0, &test_triangule_wave);
    monitor_channel_add_data(1, &test_sawtooth_wave);
    monitor_channel_add_data(4, &MONITOR_STRUCT_TRIANGULE);
    monitor_channel_add_data(5, &MONITOR_STRUCT_SAWTOOTH);
    monitor_channel_add_data(6, &MONITOR_STRUCT_SQUARE);
    monitor_channel_add_data(7, &MONITOR_STRUCT_SINE);

    triangule_wave_handle();
    sine_wave_handle();
    square_ware_handle();
    sawtooth_ware_handle();

    test_square_array[index1++] = test_square_wave;
    test_sine_array[index2++] = test_sine_wave;
    if (index1 >= 1024) {
        index1 = 0;
        monitor_channel_report_array(2, test_square_array, 1024);
    }
    if (index2 >= 1024) {
        index2 = 0;
        monitor_channel_report_array(3, test_sine_array, 1024);
    }

    count ++;
    if (count == 20){
        count = 0;
        if (register_test == false){
            board_led_toggle();
        }
        
    }
}

int main(void)
{
    uint64_t time = 0;

    board_init();
    board_init_led_pins();
    printf("HPM Monitor V3 demo!\r\n");
    printf("__DATE__:%s, __TIME__:%s\r\n", __DATE__, __TIME__);

    monitor_init();

    while (1) {
        if (tick_time_ms_read32() - time >= 10) {
            time = tick_time_ms_read32();
            timer_cb();
        }
        monitor_handle();
    }
    return 0;
}
