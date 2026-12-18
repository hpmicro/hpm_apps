/*
 * Copyright (c) 2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "board.h"
#include "hpm_synt_drv.h"
#include "hpm_adc16_drv.h"
#include "hpm_gpio_drv.h"
#include "hpm_pwm_drv.h"
#include "hpm_trgm_drv.h"
#include "hpm_gptmrv2_drv.h"
#include "over_zero.h"
#include "config.h"
#include "esc_pwm.h"
#include "esc_adc.h"
#include "esc_dshot.h"
#include "esc_speed.h"
#include "version.h"

ATTR_PLACE_AT_FAST_RAM_WITH_ALIGNMENT(4) volatile uint32_t adc_buff[4][20];
ATTR_PLACE_AT_FAST_RAM_WITH_ALIGNMENT(4) volatile uint32_t motor_clock_hz;
ATTR_PLACE_AT_FAST_RAM_WITH_ALIGNMENT(4) volatile over_zero_cfg_t motor_cfg[4];
ATTR_PLACE_AT_FAST_RAM_WITH_ALIGNMENT(4) volatile over_zero_pi_para_t motor_pi[4];
ATTR_PLACE_AT_FAST_RAM_WITH_ALIGNMENT(4) volatile over_zero_spd_para_t motor_speed[4];
ATTR_PLACE_AT_FAST_RAM_WITH_ALIGNMENT(4) volatile esc_adc_para_t motor_adc_para[4];
ATTR_PLACE_AT_FAST_RAM_WITH_ALIGNMENT(4) volatile esc_para_t motor_para[4];
ATTR_PLACE_AT_FAST_RAM_WITH_ALIGNMENT(4) volatile float last_outval[4] = {0};
volatile uint8_t power_flag = 0;

void check_outval(volatile esc_para_t *para, volatile esc_adc_para_t *adc_para, volatile over_zero_cfg_t *cfg, volatile over_zero_pi_para_t *pi_para)
{
    if(last_outval[para->motor] != pi_para->outval) {
        last_outval[para->motor] = pi_para->outval;
        
        if((pi_para->outval) && (adc_para->step <= 2) && !power_flag) {
            adc16_enable_interrupts(para->adc_ptr, ADC16_INT_STS_TRIG_CMPT_MASK);
        }

        if(pi_para->outval <= 0.0) {
            adc16_disable_interrupts(para->adc_ptr, ADC16_INT_STS_TRIG_CMPT_MASK);
            esc_pwm_disable(para->pwm_ptr);
            ESC_OVER_ZERO_PARA_INIT(cfg, pi_para);
            adc_para->step = 0;
            adc_para->timers = 0;
            if(para->motor == MOTOR1) {
                ESC_PARA_INIT(&motor_para[MOTOR1], 1);
                esc_pwm_trigger_adc_by_trgm_init(BOARD_MOTOR1_PWM_TRIGGER_ADC_PWM, BOARD_MOTOR1_PWM_TRIGGER_ADC_TRGM_INPUT, BOARD_MOTOR1_PWM_TRIGGER_ADC_TRGM_OUTPUT);
            } else if(para->motor == MOTOR2) {
                ESC_PARA_INIT(&motor_para[MOTOR2], 2);
                esc_pwm_trigger_adc_by_trgm_init(BOARD_MOTOR2_PWM_TRIGGER_ADC_PWM, BOARD_MOTOR2_PWM_TRIGGER_ADC_TRGM_INPUT, BOARD_MOTOR2_PWM_TRIGGER_ADC_TRGM_OUTPUT);
            } else if(para->motor == MOTOR3) {
                ESC_PARA_INIT(&motor_para[MOTOR3], 3);
                esc_pwm_trigger_adc_by_trgm_init(BOARD_MOTOR3_PWM_TRIGGER_ADC_PWM, BOARD_MOTOR3_PWM_TRIGGER_ADC_TRGM_INPUT, BOARD_MOTOR3_PWM_TRIGGER_ADC_TRGM_OUTPUT);
            } else if(para->motor == MOTOR4) {
                ESC_PARA_INIT(&motor_para[MOTOR4], 4);
                esc_pwm_trigger_adc_by_trgm_init(BOARD_MOTOR4_PWM_TRIGGER_ADC_PWM, BOARD_MOTOR4_PWM_TRIGGER_ADC_TRGM_INPUT, BOARD_MOTOR4_PWM_TRIGGER_ADC_TRGM_OUTPUT);
            }
        }
    }
}

int main(void)
{
    board_init();
    printf("version:%s\r\n", VERSION_STRING);
    board_motor_pins_init();
    esc_pwm_out_by_trgm_init();

    motor_clock_hz = clock_get_frequency(clock_emds);

    esc_pwm_sound(BOARD_MOTOR1_PWM, BOARD_MOTOR1_UH_PWM_OUTPIN, BOARD_MOTOR1_VL_PWM_OUTPIN, 440);
    esc_pwm_sound(BOARD_MOTOR2_PWM, BOARD_MOTOR2_UH_PWM_OUTPIN, BOARD_MOTOR2_VL_PWM_OUTPIN, 440);
    esc_pwm_sound(BOARD_MOTOR3_PWM, BOARD_MOTOR3_UH_PWM_OUTPIN, BOARD_MOTOR3_VL_PWM_OUTPIN, 440);
    esc_pwm_sound(BOARD_MOTOR4_PWM, BOARD_MOTOR4_UH_PWM_OUTPIN, BOARD_MOTOR4_VL_PWM_OUTPIN, 440);
    esc_pwm_synt_init();
    pwm_cmp_update_cmp_value(BOARD_MOTOR1_PWM, BOARD_MOTOR_UH_PWM_CMP_INDEX, motor_clock_hz/440-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR1_PWM, BOARD_MOTOR_VL_PWM_CMP_INDEX, motor_clock_hz/440-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR2_PWM, BOARD_MOTOR_UH_PWM_CMP_INDEX, motor_clock_hz/440-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR2_PWM, BOARD_MOTOR_VL_PWM_CMP_INDEX, motor_clock_hz/440-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR3_PWM, BOARD_MOTOR_UH_PWM_CMP_INDEX, motor_clock_hz/440-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR3_PWM, BOARD_MOTOR_VL_PWM_CMP_INDEX, motor_clock_hz/440-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR4_PWM, BOARD_MOTOR_UH_PWM_CMP_INDEX, motor_clock_hz/440-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR4_PWM, BOARD_MOTOR_VL_PWM_CMP_INDEX, motor_clock_hz/440-4000, 0);
    board_delay_ms(180);
    esc_pwm_sound(BOARD_MOTOR1_PWM, BOARD_MOTOR1_UH_PWM_OUTPIN, BOARD_MOTOR1_VL_PWM_OUTPIN, 494);
    esc_pwm_sound(BOARD_MOTOR2_PWM, BOARD_MOTOR2_UH_PWM_OUTPIN, BOARD_MOTOR2_VL_PWM_OUTPIN, 494);
    esc_pwm_sound(BOARD_MOTOR3_PWM, BOARD_MOTOR3_UH_PWM_OUTPIN, BOARD_MOTOR3_VL_PWM_OUTPIN, 494);
    esc_pwm_sound(BOARD_MOTOR4_PWM, BOARD_MOTOR4_UH_PWM_OUTPIN, BOARD_MOTOR4_VL_PWM_OUTPIN, 494);
    esc_pwm_synt_init();
    pwm_cmp_update_cmp_value(BOARD_MOTOR1_PWM, BOARD_MOTOR_UH_PWM_CMP_INDEX, motor_clock_hz/494-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR1_PWM, BOARD_MOTOR_VL_PWM_CMP_INDEX, motor_clock_hz/494-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR2_PWM, BOARD_MOTOR_UH_PWM_CMP_INDEX, motor_clock_hz/494-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR2_PWM, BOARD_MOTOR_VL_PWM_CMP_INDEX, motor_clock_hz/494-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR3_PWM, BOARD_MOTOR_UH_PWM_CMP_INDEX, motor_clock_hz/494-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR3_PWM, BOARD_MOTOR_VL_PWM_CMP_INDEX, motor_clock_hz/494-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR4_PWM, BOARD_MOTOR_UH_PWM_CMP_INDEX, motor_clock_hz/494-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR4_PWM, BOARD_MOTOR_VL_PWM_CMP_INDEX, motor_clock_hz/494-4000, 0);
    board_delay_ms(180);
    esc_pwm_sound(BOARD_MOTOR1_PWM, BOARD_MOTOR1_UH_PWM_OUTPIN, BOARD_MOTOR1_VL_PWM_OUTPIN, 554);
    esc_pwm_sound(BOARD_MOTOR2_PWM, BOARD_MOTOR2_UH_PWM_OUTPIN, BOARD_MOTOR2_VL_PWM_OUTPIN, 554);
    esc_pwm_sound(BOARD_MOTOR3_PWM, BOARD_MOTOR3_UH_PWM_OUTPIN, BOARD_MOTOR3_VL_PWM_OUTPIN, 554);
    esc_pwm_sound(BOARD_MOTOR4_PWM, BOARD_MOTOR4_UH_PWM_OUTPIN, BOARD_MOTOR4_VL_PWM_OUTPIN, 554);
    esc_pwm_synt_init();
    pwm_cmp_update_cmp_value(BOARD_MOTOR1_PWM, BOARD_MOTOR_UH_PWM_CMP_INDEX, motor_clock_hz/554-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR1_PWM, BOARD_MOTOR_VL_PWM_CMP_INDEX, motor_clock_hz/554-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR2_PWM, BOARD_MOTOR_UH_PWM_CMP_INDEX, motor_clock_hz/554-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR2_PWM, BOARD_MOTOR_VL_PWM_CMP_INDEX, motor_clock_hz/554-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR3_PWM, BOARD_MOTOR_UH_PWM_CMP_INDEX, motor_clock_hz/554-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR3_PWM, BOARD_MOTOR_VL_PWM_CMP_INDEX, motor_clock_hz/554-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR4_PWM, BOARD_MOTOR_UH_PWM_CMP_INDEX, motor_clock_hz/554-4000, 0);
    pwm_cmp_update_cmp_value(BOARD_MOTOR4_PWM, BOARD_MOTOR_VL_PWM_CMP_INDEX, motor_clock_hz/554-4000, 0);
    board_delay_ms(180);
    pwm_deinit(BOARD_MOTOR1_PWM);
    pwm_deinit(BOARD_MOTOR2_PWM);
    pwm_deinit(BOARD_MOTOR3_PWM);
    pwm_deinit(BOARD_MOTOR4_PWM);
    board_delay_ms(100);

    ESC_PARA_INIT_ALL(motor_para);
    ESC_ADC_PARA_INIT_ALL(motor_adc_para, adc_buff);
    ESC_OVER_ZERO_PARA_INIT_ALL(motor_cfg, motor_pi);

    ESC_PWM_INIT_ALL();
    esc_pwm_synt_init();

    esc_adc_init(HPM_ADC0, motor_adc_para[0].adc_buff, BOARD_MOTOR1_ADC_U_CH,  BOARD_MOTOR2_ADC_W_CH,  BOARD_MOTOR3_ADC_W_CH,  BOARD_MOTOR4_ADC_W_CH);
    esc_adc_init(HPM_ADC1, motor_adc_para[1].adc_buff, BOARD_MOTOR1_ADC_V_CH,  BOARD_MOTOR2_ADC_V_CH,  BOARD_MOTOR3_ADC_V_CH,  BOARD_MOTOR_OC_ADC_CH2);
    esc_adc_init(HPM_ADC2, motor_adc_para[2].adc_buff, BOARD_MOTOR1_ADC_W_CH,  BOARD_MOTOR2_ADC_U_CH,  BOARD_MOTOR3_ADC_U_CH,  BOARD_MOTOR4_ADC_U_CH);
    esc_adc_init(HPM_ADC3, motor_adc_para[3].adc_buff, BOARD_MOTOR_OC_ADC_CH1, BOARD_MOTOR_OC_ADC_CH1, BOARD_MOTOR_OC_ADC_CH1, BOARD_MOTOR4_ADC_V_CH);

    HPM_ADC0->CONFIG[ADC16_CONFIG_TRG0A] |= 1<<5;
    HPM_ADC1->CONFIG[ADC16_CONFIG_TRG0B] |= 1<<5;
    HPM_ADC2->CONFIG[ADC16_CONFIG_TRG0C] |= 1<<5;
    HPM_ADC3->CONFIG[ADC16_CONFIG_TRG1A] |= 1<<5;

    esc_pwm_trigger_adc_by_trgm_init(BOARD_MOTOR1_PWM_TRIGGER_ADC_PWM, BOARD_MOTOR1_PWM_TRIGGER_ADC_TRGM_INPUT, BOARD_MOTOR1_PWM_TRIGGER_ADC_TRGM_OUTPUT);
    esc_pwm_trigger_adc_by_trgm_init(BOARD_MOTOR2_PWM_TRIGGER_ADC_PWM, BOARD_MOTOR2_PWM_TRIGGER_ADC_TRGM_INPUT, BOARD_MOTOR2_PWM_TRIGGER_ADC_TRGM_OUTPUT);
    esc_pwm_trigger_adc_by_trgm_init(BOARD_MOTOR3_PWM_TRIGGER_ADC_PWM, BOARD_MOTOR3_PWM_TRIGGER_ADC_TRGM_INPUT, BOARD_MOTOR3_PWM_TRIGGER_ADC_TRGM_OUTPUT);
    esc_pwm_trigger_adc_by_trgm_init(BOARD_MOTOR4_PWM_TRIGGER_ADC_PWM, BOARD_MOTOR4_PWM_TRIGGER_ADC_TRGM_INPUT, BOARD_MOTOR4_PWM_TRIGGER_ADC_TRGM_OUTPUT);
    
    intc_m_enable_irq_with_priority(IRQn_ADC0, 5);
    intc_m_enable_irq_with_priority(IRQn_ADC1, 5);
    intc_m_enable_irq_with_priority(IRQn_ADC2, 5);
    intc_m_enable_irq_with_priority(IRQn_ADC3, 5);

    esc_dshot_init();

    while(1)
    {
        for(int ch = 0; ch < 4; ch++) {
                int16_t data = esc_dshot_get(ch);
                if(data != -1) {
                    motor_pi[ch].outval = (float)(((uint16_t)data >> 5)*(PWM_RELOADO-50)/2047);
                }
        }
        
        for(int ch = 0; ch < 4; ch++) {
            check_outval(&motor_para[ch], &motor_adc_para[ch], &motor_cfg[ch], &motor_pi[ch]);
        }

        int32_t cur = 
        (((motor_adc_para[3].adc_buff[0] & 0xffff)>>4) +
        ((motor_adc_para[3].adc_buff[4] & 0xffff)>>4) +
        ((motor_adc_para[3].adc_buff[8] & 0xffff)>>4) +
        ((motor_adc_para[1].adc_buff[12] & 0xffff)>>4))/4;
        if(cur > 3000) { //限流241A
            power_flag = 1;
            esc_pwm_disable(BOARD_MOTOR1_PWM);
            esc_pwm_disable(BOARD_MOTOR2_PWM);
            esc_pwm_disable(BOARD_MOTOR3_PWM);
            esc_pwm_disable(BOARD_MOTOR4_PWM);
            pwm_deinit(BOARD_MOTOR1_PWM);
            pwm_deinit(BOARD_MOTOR2_PWM);
            pwm_deinit(BOARD_MOTOR3_PWM);
            pwm_deinit(BOARD_MOTOR4_PWM);
            adc16_disable_interrupts(BOARD_MOTOR1_ADC, ADC16_INT_STS_TRIG_CMPT_MASK);
            adc16_disable_interrupts(BOARD_MOTOR2_ADC, ADC16_INT_STS_TRIG_CMPT_MASK);
            adc16_disable_interrupts(BOARD_MOTOR3_ADC, ADC16_INT_STS_TRIG_CMPT_MASK);
            adc16_disable_interrupts(BOARD_MOTOR4_ADC, ADC16_INT_STS_TRIG_CMPT_MASK);
        }
    }

    return 0;
}