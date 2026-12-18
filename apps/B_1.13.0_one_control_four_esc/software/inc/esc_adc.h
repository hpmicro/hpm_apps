/*
 * Copyright (c) 2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#ifndef ESC_ADC_H
#define ESC_ADC_H

#include "board.h"
#include "hpm_adc16_drv.h"
#include "over_zero.h"

typedef struct esc_para esc_para_t;

typedef struct {
    volatile uint32_t *adc_buff;
    uint16_t  step;
    uint16_t  timers;
} esc_adc_para_t;

/**
 * @brief Initialize a single motor's ADC parameter structure.
 *
 * @param[out] para  Pointer to esc_adc_para_t to fill.
 * @param[in]  buff  Pointer to the ADC DMA buffer for this motor.
 */
#define ESC_ADC_PARA_INIT(para, buff)   \
    do {                                \
        (para)->adc_buff = (buff);      \
        (para)->step     = 0;           \
        (para)->timers   = 0;           \
    } while (0)

/**
 * @brief Initialize ADC parameters for all four motors at once.
 *
 * @param[out] para_array  esc_adc_para_t array with at least 4 elements.
 * @param[in]  buff_array  2D ADC buffer array (uint32_t[N][3]).
 */
#define ESC_ADC_PARA_INIT_ALL(para_array, buff_array)         \
    do {                                                      \
        ESC_ADC_PARA_INIT(&(para_array)[0], (buff_array)[0]); \
        ESC_ADC_PARA_INIT(&(para_array)[1], (buff_array)[1]); \
        ESC_ADC_PARA_INIT(&(para_array)[2], (buff_array)[2]); \
        ESC_ADC_PARA_INIT(&(para_array)[3], (buff_array)[3]); \
    } while (0)

/**
 * @brief Initialize the ADC sequencer with DMA for 3-phase motor current sampling.
 *
 * @param[in] ptr      Pointer to the ADC16 peripheral instance.
 * @param[in] adc_buff Pointer to the DMA buffer for ADC results.
 * @param[in] ch_a     ADC channel for phase A.
 * @param[in] ch_b     ADC channel for phase B.
 * @param[in] ch_c     ADC channel for phase C.
 * @param[in] ch_d     ADC channel for phase D.
 */
void esc_adc_init(ADC16_Type *ptr, volatile uint32_t *adc_buff, uint8_t ch_a, uint8_t ch_b, uint8_t ch_c, uint8_t ch_d);

#endif /* ESC_ADC_H */
