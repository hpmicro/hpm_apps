/*
 * Copyright (c) 2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#include "board.h"
#include "hpm_adc16_drv.h"
#include "hpm_pwm_drv.h"
#include "hpm_trgm_drv.h"
#include "over_zero.h"
#include "config.h"
#include "esc_adc.h"
#include "esc_pwm.h"

extern ATTR_PLACE_AT_FAST_RAM_WITH_ALIGNMENT(4) volatile over_zero_cfg_t motor_cfg[4];
extern ATTR_PLACE_AT_FAST_RAM_WITH_ALIGNMENT(4) volatile over_zero_pi_para_t motor_pi[4];
extern ATTR_PLACE_AT_FAST_RAM_WITH_ALIGNMENT(4) volatile esc_adc_para_t motor_adc_para[4];
extern ATTR_PLACE_AT_FAST_RAM_WITH_ALIGNMENT(4) volatile esc_para_t motor_para[4];

static void esc_open_run(volatile esc_para_t *para, volatile over_zero_cfg_t *cfg)
{
    static uint32_t ramp_step_idx[4]       = {0};
    static uint32_t ramp_tick[4]           = {0};
    static uint32_t ramp_interval_ticks[4] = {0};
    static uint8_t  current_step[4]        = {0};

    uint8_t motor = para->motor;
    uint8_t step;
    uint16_t duty_align = para->align_duty;
    uint16_t duty_ramp = para->ramp_duty;

    if(cfg->motor_dir == motor_dir_forward) {
        step = interval_w_down;
    } else {
        step = interval_w_up;
    }

    cfg->open_tick++;

    uint32_t align_target = (uint32_t)(OVER_ZERO_ALIGN_MS * 1e-3f * PWM_FREQUENCY);

    /* Phase 1: ALIGN */
    if (cfg->open_tick <= align_target) {
        if(cfg->motor_dir == motor_dir_forward) {
            esc_pwm_set_duty_forward(para->pwm_ptr, duty_align, step);
        } else {
            esc_pwm_set_duty_reverse(para->pwm_ptr, duty_align, step);
        }
        return;
    }

    /* Phase 2: RAMP */
    if (!cfg->last_interval_tick) { //only as flag
        cfg->last_interval_tick    = 1;
        ramp_step_idx[motor]       = 0;
        ramp_tick[motor]           = 0;
        current_step[motor]        = step;
        ramp_interval_ticks[motor] = (uint32_t)(OVER_ZERO_RAMP_START_US * 1e-6f * PWM_FREQUENCY);
    }

    ramp_tick[motor]++;
        if(cfg->motor_dir == motor_dir_forward) {
            esc_pwm_set_duty_forward(para->pwm_ptr, duty_ramp, current_step[motor]);
        } else {
            esc_pwm_set_duty_reverse(para->pwm_ptr, duty_ramp, current_step[motor]);
        }

    if (ramp_tick[motor] >= ramp_interval_ticks[motor]) {
        ramp_tick[motor] = 0;
        ramp_step_idx[motor]++;
        if(cfg->motor_dir == motor_dir_forward) {
            current_step[motor] = (current_step[motor] % 6) + 1;
        } else {
            current_step[motor] = (current_step[motor] % 6) - 1;
            if (current_step[motor] == 0) {
            current_step[motor] = interval_u_up;
            }
        }

        if (ramp_step_idx[motor] >= OVER_ZERO_RAMP_STEPS) {
            ramp_interval_ticks[motor] = (uint32_t)(OVER_ZERO_RAMP_END_US * 1e-6f * PWM_FREQUENCY);
        } else {
            float a  = (float)ramp_step_idx[motor] / (float)OVER_ZERO_RAMP_STEPS;
            float us = (1.0f - a) * (float)OVER_ZERO_RAMP_START_US
                     +         a  * (float)OVER_ZERO_RAMP_END_US;
            ramp_interval_ticks[motor] = (uint32_t)(us * 1e-6f * PWM_FREQUENCY);
        }
    }
}

void esc_adc_init(ADC16_Type *ptr, volatile uint32_t *adc_buff, uint8_t ch_a, uint8_t ch_b, uint8_t ch_c, uint8_t ch_d)
{
    adc16_config_t cfg;
    adc16_channel_config_t ch_cfg;

    uint8_t adc_ch[4] = {ch_a, ch_b, ch_c, ch_d};

    board_init_adc_clock(ptr, true);

    /* ADC common config: preemption mode, div 3 */
    adc16_get_default_config(&cfg);
    cfg.res         = adc16_res_12_bits;
    cfg.conv_mode   = adc16_conv_mode_preemption;
    cfg.adc_clk_div = adc16_clock_divider_3;
    /* ADC init */
    adc16_init(ptr, &cfg);

    /* Channel default config */
    adc16_get_channel_default_config(&ch_cfg);
    ch_cfg.sample_cycle       = 1;
    ch_cfg.sample_cycle_shift = 1;
    ch_cfg.adc_loop_exp       = 0;

    for (int i = 0; i < 4; i++) {
        ch_cfg.ch = adc_ch[i];
        adc16_init_channel(ptr, &ch_cfg);
    }

    adc16_pmt_config_t pmt_cfg;

    /* Configure PMT trigger: 4 channels per trigger group */
    for (int i = 0; i < 4; i++) {
        pmt_cfg.trig_ch  = ADC16_CONFIG_TRG0A + i;
        pmt_cfg.trig_len = 1;
        pmt_cfg.inten[0]  = false;
        pmt_cfg.adc_ch[0] = adc_ch[i];
        adc16_set_pmt_config(ptr, &pmt_cfg);
        adc16_enable_pmt_queue(ptr, ADC16_CONFIG_TRG0A + i);
    }
    adc16_init_pmt_dma(ptr, core_local_mem_to_sys_address(BOARD_RUNNING_CORE, (uint32_t)adc_buff));
}

SDK_DECLARE_EXT_ISR_M(BOARD_MOTOR1_ADC_IRQ, isr_adc_motor1)
void isr_adc_motor1(void)
{   
    int8_t location = -1;

    BOARD_MOTOR1_ADC->INT_STS = ADC16_INT_STS_TRIG_CMPT_MASK;

    over_zero_step_get_samples(&motor_cfg[MOTOR1],  (motor_adc_para[0].adc_buff[0] & 0xffff)>>4,
                                                    (motor_adc_para[1].adc_buff[0] & 0xffff)>>4,
                                                    (motor_adc_para[2].adc_buff[0] & 0xffff)>>4);

    if(motor_pi[MOTOR1].outval > 0.0) {
        if(motor_adc_para[MOTOR1].step == 4) {
            over_zero_step_get(&motor_cfg[MOTOR1], motor_para[MOTOR1].filter_num, motor_para[MOTOR1].degree_30_offset);
            motor_adc_para[MOTOR1].timers++;
            if(motor_pi[MOTOR1].outval == motor_para[MOTOR1].duty) {

            } else {
                if(motor_pi[MOTOR1].outval > motor_para[MOTOR1].duty) {
                    motor_para[MOTOR1].duty += 1;
                } else {
                    motor_para[MOTOR1].duty -= 1;
                }
            }
            esc_pwm_set_duty(&motor_para[MOTOR1], &motor_cfg[MOTOR1]);
            if(motor_cfg[MOTOR1].interval_tick >= 2000) {
                esc_pwm_disable(motor_para[MOTOR1].pwm_ptr);
                motor_adc_para[MOTOR1].step = 0;
                motor_cfg[MOTOR1].open_tick = 0;
                motor_cfg[MOTOR1].interval_tick = 0;
                motor_cfg[MOTOR1].last_interval_tick = 0;
            }
            if(motor_para[MOTOR1].duty <= motor_para[MOTOR1].switch_low_duty){
                motor_adc_para[MOTOR1].step = 3;
                motor_adc_para[MOTOR1].timers = 0;
                pwm_cmp_update_cmp_value(BOARD_MOTOR1_PWM_TRIGGER_ADC_PWM, BOARD_MOTOR_PWM_TRIGGER_ADC_CMP_INDEX+3,  PWM_RELOAD - MOTOR_PWM_TRIGGER_ADC_TRGM_UP_OFFSET2, 0);
            }
        } else if(motor_adc_para[MOTOR1].step == 3) {
            over_zero_step_get(&motor_cfg[MOTOR1], motor_para[MOTOR1].filter_num, motor_para[MOTOR1].degree_30_offset);
            if(motor_pi[MOTOR1].outval == motor_para[MOTOR1].duty) {

            } else {
                if(motor_pi[MOTOR1].outval > motor_para[MOTOR1].duty) {
                    motor_para[MOTOR1].duty += 2;
                } else {
                    motor_para[MOTOR1].duty -= 2;
                }
            }
            esc_pwm_set_duty(&motor_para[MOTOR1], &motor_cfg[MOTOR1]);
            if(motor_cfg[MOTOR1].interval_tick >= 2000) {
                esc_pwm_disable(motor_para[MOTOR1].pwm_ptr);
                motor_adc_para[MOTOR1].step = 0;
                motor_cfg[MOTOR1].open_tick = 0;
                motor_cfg[MOTOR1].interval_tick = 0;
                motor_cfg[MOTOR1].last_interval_tick = 0;
            }
            if(motor_para[MOTOR1].duty >= motor_para[MOTOR1].switch_high_duty && motor_cfg[MOTOR1].interval_tick == 0) {
                motor_cfg[MOTOR1].last_interval_tick <<= 1;
                motor_adc_para[MOTOR1].step = 4;
                motor_adc_para[MOTOR1].timers = 0;
                pwm_cmp_update_cmp_value(BOARD_MOTOR1_PWM_TRIGGER_ADC_PWM, BOARD_MOTOR_PWM_TRIGGER_ADC_CMP_INDEX+3, PWM_RELOAD - MOTOR_PWM_TRIGGER_ADC_TRGM_DOWN_OFFSET2, 0);
            }
        } else if(motor_adc_para[MOTOR1].step == 2) {
            over_zero_step_get(&motor_cfg[MOTOR1], motor_para[MOTOR1].filter_num, motor_para[MOTOR1].degree_30_offset);
            motor_para[MOTOR1].duty = OVER_ZERO_INIT_DUTY_MOTOR1;
            motor_adc_para[MOTOR1].timers++;
            if(motor_adc_para[MOTOR1].timers >= OVER_ZERO_RAMP_PRE_NUM) {
                motor_adc_para[MOTOR1].timers = 0;
                motor_adc_para[MOTOR1].step = 3;
            }
            esc_pwm_set_duty(&motor_para[MOTOR1], &motor_cfg[MOTOR1]);
        } else if(motor_adc_para[MOTOR1].step == 1) {
            esc_open_run(&motor_para[MOTOR1], &motor_cfg[MOTOR1]);
                location = over_zero_location(&motor_cfg[MOTOR1]);
                if(!location) {
                    motor_pi[MOTOR1].mem = motor_para[MOTOR1].ramp_duty;
                    motor_adc_para[MOTOR1].step = 2;
                    motor_adc_para[MOTOR1].timers = 0;
                }
        } else if(!motor_adc_para[MOTOR1].step) {
            motor_adc_para[MOTOR1].step = 1;
            if(motor_cfg[MOTOR1].motor_dir == motor_dir_forward) {
                pwm_cmp_update_cmp_value(motor_para[MOTOR1].pwm_ptr, BOARD_MOTOR_UH_PWM_CMP_INDEX,  (PWM_RELOAD - motor_para[MOTOR1].align_duty), 0);
                pwm_cmp_update_cmp_value(motor_para[MOTOR1].pwm_ptr, BOARD_MOTOR_VL_PWM_CMP_INDEX,  (PWM_RELOAD - motor_para[MOTOR1].align_duty), 0);      
            } else {
                pwm_cmp_update_cmp_value(motor_para[MOTOR1].pwm_ptr, BOARD_MOTOR_UL_PWM_CMP_INDEX,  (PWM_RELOAD - motor_para[MOTOR1].align_duty), 0);
                pwm_cmp_update_cmp_value(motor_para[MOTOR1].pwm_ptr, BOARD_MOTOR_VH_PWM_CMP_INDEX,  (PWM_RELOAD - motor_para[MOTOR1].align_duty), 0);  
            }
        }
    }
}

SDK_DECLARE_EXT_ISR_M(BOARD_MOTOR2_ADC_IRQ, isr_adc_motor2)
void isr_adc_motor2(void)
{   
    int8_t location = -1;

    BOARD_MOTOR2_ADC->INT_STS = ADC16_INT_STS_TRIG_CMPT_MASK;

    over_zero_step_get_samples(&motor_cfg[MOTOR2],  (motor_adc_para[2].adc_buff[4] & 0xffff)>>4,
                                                    (motor_adc_para[1].adc_buff[4] & 0xffff)>>4,
                                                    (motor_adc_para[0].adc_buff[4] & 0xffff)>>4);

    if(motor_pi[MOTOR2].outval > 0.0) {
        if(motor_adc_para[MOTOR2].step == 4) {
            over_zero_step_get(&motor_cfg[MOTOR2], motor_para[MOTOR2].filter_num, motor_para[MOTOR2].degree_30_offset);
            motor_adc_para[MOTOR2].timers++;
            if(motor_pi[MOTOR2].outval == motor_para[MOTOR2].duty) {

            } else {
                if(motor_pi[MOTOR2].outval > motor_para[MOTOR2].duty) {
                    motor_para[MOTOR2].duty += 1;
                } else {
                    motor_para[MOTOR2].duty -= 1;
                }
            }
            esc_pwm_set_duty(&motor_para[MOTOR2], &motor_cfg[MOTOR2]);
            if(motor_cfg[MOTOR2].interval_tick >= 2000) {
                esc_pwm_disable(motor_para[MOTOR2].pwm_ptr);
                motor_adc_para[MOTOR2].step = 0;
                motor_cfg[MOTOR2].open_tick = 0;
                motor_cfg[MOTOR2].interval_tick = 0;
                motor_cfg[MOTOR2].last_interval_tick = 0;
            }
            if(motor_para[MOTOR2].duty <= motor_para[MOTOR2].switch_low_duty){
                motor_adc_para[MOTOR2].step = 3;
                motor_adc_para[MOTOR2].timers = 0;
                pwm_cmp_update_cmp_value(BOARD_MOTOR2_PWM_TRIGGER_ADC_PWM, BOARD_MOTOR_PWM_TRIGGER_ADC_CMP_INDEX+3,  PWM_RELOAD - MOTOR_PWM_TRIGGER_ADC_TRGM_UP_OFFSET2, 0);
            }
        } else if(motor_adc_para[MOTOR2].step == 3) {
            over_zero_step_get(&motor_cfg[MOTOR2], motor_para[MOTOR2].filter_num, motor_para[MOTOR2].degree_30_offset);
            if(motor_pi[MOTOR2].outval == motor_para[MOTOR2].duty) {

            } else {
                if(motor_pi[MOTOR2].outval > motor_para[MOTOR2].duty) {
                    motor_para[MOTOR2].duty += 2;
                } else {
                    motor_para[MOTOR2].duty -= 2;
                }
            }
            esc_pwm_set_duty(&motor_para[MOTOR2], &motor_cfg[MOTOR2]);
            if(motor_cfg[MOTOR2].interval_tick >= 2000) {
                esc_pwm_disable(motor_para[MOTOR2].pwm_ptr);
                motor_adc_para[MOTOR2].step = 0;
                motor_cfg[MOTOR2].open_tick = 0;
                motor_cfg[MOTOR2].interval_tick = 0;
                motor_cfg[MOTOR2].last_interval_tick = 0;
            }
            if(motor_para[MOTOR2].duty >= motor_para[MOTOR2].switch_high_duty && motor_cfg[MOTOR2].interval_tick == 0) {
                motor_cfg[MOTOR2].last_interval_tick <<= 1;
                motor_adc_para[MOTOR2].step = 4;
                motor_adc_para[MOTOR2].timers = 0;
                pwm_cmp_update_cmp_value(BOARD_MOTOR2_PWM_TRIGGER_ADC_PWM, BOARD_MOTOR_PWM_TRIGGER_ADC_CMP_INDEX+3, PWM_RELOAD - MOTOR_PWM_TRIGGER_ADC_TRGM_DOWN_OFFSET2, 0);
            }
        } else if(motor_adc_para[MOTOR2].step == 2) {
            over_zero_step_get(&motor_cfg[MOTOR2], motor_para[MOTOR2].filter_num, motor_para[MOTOR2].degree_30_offset);
            motor_para[MOTOR2].duty = OVER_ZERO_INIT_DUTY_MOTOR2;
            motor_adc_para[MOTOR2].timers++;
            if(motor_adc_para[MOTOR2].timers >= OVER_ZERO_RAMP_PRE_NUM) {
                motor_adc_para[MOTOR2].timers = 0;
                motor_adc_para[MOTOR2].step = 3;
            }
            esc_pwm_set_duty(&motor_para[MOTOR2], &motor_cfg[MOTOR2]);
        } else if(motor_adc_para[MOTOR2].step == 1) {
            esc_open_run(&motor_para[MOTOR2], &motor_cfg[MOTOR2]);
                location = over_zero_location(&motor_cfg[MOTOR2]);
                if(!location) {
                    motor_pi[MOTOR2].mem = motor_para[MOTOR2].ramp_duty;
                    motor_adc_para[MOTOR2].step = 2;
                    motor_adc_para[MOTOR2].timers = 0;
                }
        } else if(!motor_adc_para[MOTOR2].step) {
            motor_adc_para[MOTOR2].step = 1;
            if(motor_cfg[MOTOR2].motor_dir == motor_dir_forward) {
                pwm_cmp_update_cmp_value(motor_para[MOTOR2].pwm_ptr, BOARD_MOTOR_UH_PWM_CMP_INDEX,  (PWM_RELOAD - motor_para[MOTOR2].align_duty), 0);
                pwm_cmp_update_cmp_value(motor_para[MOTOR2].pwm_ptr, BOARD_MOTOR_VL_PWM_CMP_INDEX,  (PWM_RELOAD - motor_para[MOTOR2].align_duty), 0);      
            } else {
                pwm_cmp_update_cmp_value(motor_para[MOTOR2].pwm_ptr, BOARD_MOTOR_UL_PWM_CMP_INDEX,  (PWM_RELOAD - motor_para[MOTOR2].align_duty), 0);
                pwm_cmp_update_cmp_value(motor_para[MOTOR2].pwm_ptr, BOARD_MOTOR_VH_PWM_CMP_INDEX,  (PWM_RELOAD - motor_para[MOTOR2].align_duty), 0);  
            }
        }
    }
}

SDK_DECLARE_EXT_ISR_M(BOARD_MOTOR3_ADC_IRQ, isr_adc_motor3)
void isr_adc_motor3(void)
{   
    int8_t location = -1;

    BOARD_MOTOR3_ADC->INT_STS = ADC16_INT_STS_TRIG_CMPT_MASK;

    over_zero_step_get_samples(&motor_cfg[MOTOR3],  (motor_adc_para[2].adc_buff[8] & 0xffff)>>4,
                                                    (motor_adc_para[1].adc_buff[8] & 0xffff)>>4,
                                                    (motor_adc_para[0].adc_buff[8] & 0xffff)>>4);

    if(motor_pi[MOTOR3].outval > 0.0) {
        if(motor_adc_para[MOTOR3].step == 4) {
            over_zero_step_get(&motor_cfg[MOTOR3], motor_para[MOTOR3].filter_num, motor_para[MOTOR3].degree_30_offset);
            motor_adc_para[MOTOR3].timers++;
            if(motor_pi[MOTOR3].outval == motor_para[MOTOR3].duty) {

            } else {
                if(motor_pi[MOTOR3].outval > motor_para[MOTOR3].duty) {
                    motor_para[MOTOR3].duty += 1;
                } else {
                    motor_para[MOTOR3].duty -= 1;
                }
            }
            esc_pwm_set_duty(&motor_para[MOTOR3], &motor_cfg[MOTOR3]);
            if(motor_cfg[MOTOR3].interval_tick >= 2000) {
                esc_pwm_disable(motor_para[MOTOR3].pwm_ptr);
                motor_adc_para[MOTOR3].step = 0;
                motor_cfg[MOTOR3].open_tick = 0;
                motor_cfg[MOTOR3].interval_tick = 0;
                motor_cfg[MOTOR3].last_interval_tick = 0;
            }
            if(motor_cfg[MOTOR3].interval_tick == 0 && motor_cfg[MOTOR3].last_interval_tick > 12) {
                motor_adc_para[MOTOR3].step = 3;
                motor_adc_para[MOTOR3].timers = 0;
                pwm_cmp_update_cmp_value(BOARD_MOTOR3_PWM_TRIGGER_ADC_PWM, BOARD_MOTOR_PWM_TRIGGER_ADC_CMP_INDEX+3,  PWM_RELOAD - MOTOR_PWM_TRIGGER_ADC_TRGM_UP_OFFSET2, 0);
            }
        } else if(motor_adc_para[MOTOR3].step == 3) {
            over_zero_step_get(&motor_cfg[MOTOR3], motor_para[MOTOR3].filter_num, motor_para[MOTOR3].degree_30_offset);
            if(motor_pi[MOTOR3].outval == motor_para[MOTOR3].duty) {

            } else {
                if(motor_pi[MOTOR3].outval > motor_para[MOTOR3].duty) {
                    motor_para[MOTOR3].duty += 2;
                } else {
                    motor_para[MOTOR3].duty -= 2;
                }
            }
            esc_pwm_set_duty(&motor_para[MOTOR3], &motor_cfg[MOTOR3]);
            if(motor_cfg[MOTOR3].interval_tick >= 2000) {
                esc_pwm_disable(motor_para[MOTOR3].pwm_ptr);
                motor_adc_para[MOTOR3].step = 0;
                motor_cfg[MOTOR3].open_tick = 0;
                motor_cfg[MOTOR3].interval_tick = 0;
                motor_cfg[MOTOR3].last_interval_tick = 0;
            }
            if(motor_para[MOTOR3].duty >= motor_para[MOTOR3].switch_high_duty && motor_cfg[MOTOR3].interval_tick == 0 ) {
                motor_cfg[MOTOR3].last_interval_tick <<= 1;
                motor_adc_para[MOTOR3].step = 4;
                motor_adc_para[MOTOR3].timers = 0;
                pwm_cmp_update_cmp_value(BOARD_MOTOR3_PWM_TRIGGER_ADC_PWM, BOARD_MOTOR_PWM_TRIGGER_ADC_CMP_INDEX+3, PWM_RELOAD - MOTOR_PWM_TRIGGER_ADC_TRGM_DOWN_OFFSET2, 0);
            }
        } else if(motor_adc_para[MOTOR3].step == 2) {
            over_zero_step_get(&motor_cfg[MOTOR3], motor_para[MOTOR3].filter_num, motor_para[MOTOR3].degree_30_offset);
            motor_para[MOTOR3].duty = OVER_ZERO_INIT_DUTY_MOTOR3;
            motor_adc_para[MOTOR3].timers++;
            if(motor_adc_para[MOTOR3].timers >= OVER_ZERO_RAMP_PRE_NUM) {
                motor_adc_para[MOTOR3].timers = 0;
                motor_adc_para[MOTOR3].step = 3;
            }
            esc_pwm_set_duty(&motor_para[MOTOR3], &motor_cfg[MOTOR3]);
        } else if(motor_adc_para[MOTOR3].step == 1) {
            esc_open_run(&motor_para[MOTOR3], &motor_cfg[MOTOR3]);
                location = over_zero_location(&motor_cfg[MOTOR3]);
                if(!location) {
                    motor_pi[MOTOR3].mem = motor_para[MOTOR3].ramp_duty;
                    motor_adc_para[MOTOR3].step = 2;
                    motor_adc_para[MOTOR3].timers = 0;
                }
        } else if(!motor_adc_para[MOTOR3].step) {
            motor_adc_para[MOTOR3].step = 1;
            if(motor_cfg[MOTOR3].motor_dir == motor_dir_forward) {
                pwm_cmp_update_cmp_value(motor_para[MOTOR3].pwm_ptr, BOARD_MOTOR_UH_PWM_CMP_INDEX,  (PWM_RELOAD - motor_para[MOTOR3].align_duty), 0);
                pwm_cmp_update_cmp_value(motor_para[MOTOR3].pwm_ptr, BOARD_MOTOR_VL_PWM_CMP_INDEX,  (PWM_RELOAD - motor_para[MOTOR3].align_duty), 0);      
            } else {
                pwm_cmp_update_cmp_value(motor_para[MOTOR3].pwm_ptr, BOARD_MOTOR_UL_PWM_CMP_INDEX,  (PWM_RELOAD - motor_para[MOTOR3].align_duty), 0);
                pwm_cmp_update_cmp_value(motor_para[MOTOR3].pwm_ptr, BOARD_MOTOR_VH_PWM_CMP_INDEX,  (PWM_RELOAD - motor_para[MOTOR3].align_duty), 0);  
            }
        }
    }
}

SDK_DECLARE_EXT_ISR_M(BOARD_MOTOR4_ADC_IRQ, isr_adc_motor4)
void isr_adc_motor4(void)
{   
    int8_t location = -1;

    BOARD_MOTOR4_ADC->INT_STS = ADC16_INT_STS_TRIG_CMPT_MASK;

    over_zero_step_get_samples(&motor_cfg[MOTOR4],  (motor_adc_para[2].adc_buff[12] & 0xffff)>>4,
                                                    (motor_adc_para[3].adc_buff[12] & 0xffff)>>4,
                                                    (motor_adc_para[0].adc_buff[12] & 0xffff)>>4);

    if(motor_pi[MOTOR4].outval > 0.0) {
        if(motor_adc_para[MOTOR4].step == 4) {
            over_zero_step_get(&motor_cfg[MOTOR4], motor_para[MOTOR4].filter_num, motor_para[MOTOR4].degree_30_offset);
            motor_adc_para[MOTOR4].timers++;
            if(motor_pi[MOTOR4].outval == motor_para[MOTOR4].duty) {

            } else {
                if(motor_pi[MOTOR4].outval > motor_para[MOTOR4].duty) {
                    motor_para[MOTOR4].duty += 1;
                } else {
                    motor_para[MOTOR4].duty -= 1;
                }
            }
            esc_pwm_set_duty(&motor_para[MOTOR4], &motor_cfg[MOTOR4]);
            if(motor_cfg[MOTOR4].interval_tick >= 2000) {
                esc_pwm_disable(motor_para[MOTOR4].pwm_ptr);
                motor_adc_para[MOTOR4].step = 0;
                motor_cfg[MOTOR4].open_tick = 0;
                motor_cfg[MOTOR4].interval_tick = 0;
                motor_cfg[MOTOR4].last_interval_tick = 0;
            }
            if(motor_para[MOTOR4].duty <= motor_para[MOTOR4].switch_low_duty){
                motor_adc_para[MOTOR4].step = 3;
                motor_adc_para[MOTOR4].timers = 0;
                pwm_cmp_update_cmp_value(BOARD_MOTOR4_PWM_TRIGGER_ADC_PWM, BOARD_MOTOR_PWM_TRIGGER_ADC_CMP_INDEX+3,  PWM_RELOAD - MOTOR_PWM_TRIGGER_ADC_TRGM_UP_OFFSET2, 0);
            }
        } else if(motor_adc_para[MOTOR4].step == 3) {
            over_zero_step_get(&motor_cfg[MOTOR4], motor_para[MOTOR4].filter_num, motor_para[MOTOR4].degree_30_offset);
            if(motor_pi[MOTOR4].outval == motor_para[MOTOR4].duty) {

            } else {
                if(motor_pi[MOTOR4].outval > motor_para[MOTOR4].duty) {
                    motor_para[MOTOR4].duty += 2;
                } else {
                    motor_para[MOTOR4].duty -= 2;
                }
            }
            esc_pwm_set_duty(&motor_para[MOTOR4], &motor_cfg[MOTOR4]);
            if(motor_cfg[MOTOR4].interval_tick >= 2000) {
                esc_pwm_disable(motor_para[MOTOR4].pwm_ptr);
                motor_adc_para[MOTOR4].step = 0;
                motor_cfg[MOTOR4].open_tick = 0;
                motor_cfg[MOTOR4].interval_tick = 0;
                motor_cfg[MOTOR4].last_interval_tick = 0;
            }
            if(motor_para[MOTOR4].duty >= motor_para[MOTOR4].switch_high_duty && motor_cfg[MOTOR4].interval_tick == 0) {
                motor_cfg[MOTOR4].last_interval_tick <<= 1;
                motor_adc_para[MOTOR4].step = 4;
                motor_adc_para[MOTOR4].timers = 0;
                pwm_cmp_update_cmp_value(BOARD_MOTOR4_PWM_TRIGGER_ADC_PWM, BOARD_MOTOR_PWM_TRIGGER_ADC_CMP_INDEX+3, PWM_RELOAD - MOTOR_PWM_TRIGGER_ADC_TRGM_DOWN_OFFSET2, 0);
            }
        } else if(motor_adc_para[MOTOR4].step == 2) {
            over_zero_step_get(&motor_cfg[MOTOR4], motor_para[MOTOR4].filter_num, motor_para[MOTOR4].degree_30_offset);
            motor_para[MOTOR4].duty = OVER_ZERO_INIT_DUTY_MOTOR4;
            motor_adc_para[MOTOR4].timers++;
            if(motor_adc_para[MOTOR4].timers >= OVER_ZERO_RAMP_PRE_NUM) {
                motor_adc_para[MOTOR4].timers = 0;
                motor_adc_para[MOTOR4].step = 3;
            }
            esc_pwm_set_duty(&motor_para[MOTOR4], &motor_cfg[MOTOR4]);
        } else if(motor_adc_para[MOTOR4].step == 1) {
            esc_open_run(&motor_para[MOTOR4], &motor_cfg[MOTOR4]);
                location = over_zero_location(&motor_cfg[MOTOR4]);
                if(!location) {
                    motor_pi[MOTOR4].mem = motor_para[MOTOR4].ramp_duty;
                    motor_adc_para[MOTOR4].step = 2;
                    motor_adc_para[MOTOR4].timers = 0;
                }
        } else if(!motor_adc_para[MOTOR4].step) {
            motor_adc_para[MOTOR4].step = 1;
            if(motor_cfg[MOTOR4].motor_dir == motor_dir_forward) {
                pwm_cmp_update_cmp_value(motor_para[MOTOR4].pwm_ptr, BOARD_MOTOR_UH_PWM_CMP_INDEX,  (PWM_RELOAD - motor_para[MOTOR4].align_duty), 0);
                pwm_cmp_update_cmp_value(motor_para[MOTOR4].pwm_ptr, BOARD_MOTOR_VL_PWM_CMP_INDEX,  (PWM_RELOAD - motor_para[MOTOR4].align_duty), 0);      
            } else {
                pwm_cmp_update_cmp_value(motor_para[MOTOR4].pwm_ptr, BOARD_MOTOR_UL_PWM_CMP_INDEX,  (PWM_RELOAD - motor_para[MOTOR4].align_duty), 0);
                pwm_cmp_update_cmp_value(motor_para[MOTOR4].pwm_ptr, BOARD_MOTOR_VH_PWM_CMP_INDEX,  (PWM_RELOAD - motor_para[MOTOR4].align_duty), 0);  
            }
        }
    }
}
