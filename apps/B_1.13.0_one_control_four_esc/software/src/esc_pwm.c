/*
 * Copyright (c) 2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#include "board.h"
#include "hpm_pwm_drv.h"
#include "hpm_trgm_drv.h"
#include "hpm_synt_drv.h"
#include "hpm_adc16_drv.h"
#include "over_zero.h"
#include "config.h"
#include "esc_adc.h"
#include "esc_pwm.h"

void esc_pwm_init(PWM_Type *ptr, uint8_t uh, uint8_t ul, uint8_t vh, uint8_t vl, uint8_t wh, uint8_t wl)
{
    pwm_cmp_config_t cmp_config;
    pwm_config_t pwm_config;

    pwm_deinit(ptr);
    pwm_stop_counter(ptr);
    pwm_set_reload(ptr, 0, PWM_RELOAD);
    pwm_enable_reload_at_synci(ptr);
    pwm_set_start_count(ptr, 0, 0);

    pwm_get_default_cmp_config(ptr, &cmp_config);
    cmp_config.mode = pwm_cmp_mode_output_compare;
    cmp_config.cmp = PWM_RELOADO;
    cmp_config.update_trigger = pwm_shadow_register_update_on_modify;

    pwm_get_default_pwm_config(ptr, &pwm_config);
    pwm_config.enable_output = true;
    pwm_config.dead_zone_in_half_cycle = 0;
    pwm_config.invert_output = false;

    if (status_success != pwm_setup_waveform(ptr, uh, &pwm_config, BOARD_MOTOR_UH_PWM_CMP_INDEX, &cmp_config, 1)) {
        printf("failed to setup waveform\n");
    }
    if (status_success != pwm_setup_waveform(ptr, ul, &pwm_config, BOARD_MOTOR_UL_PWM_CMP_INDEX, &cmp_config, 1)) {
        printf("failed to setup waveform\n");
    }
    if (status_success != pwm_setup_waveform(ptr, vh, &pwm_config, BOARD_MOTOR_VH_PWM_CMP_INDEX, &cmp_config, 1)) {
        printf("failed to setup waveform\n");
    }
    if (status_success != pwm_setup_waveform(ptr, vl, &pwm_config, BOARD_MOTOR_VL_PWM_CMP_INDEX, &cmp_config, 1)) {
        printf("failed to setup waveform\n");
    }
    if (status_success != pwm_setup_waveform(ptr, wh, &pwm_config, BOARD_MOTOR_WH_PWM_CMP_INDEX, &cmp_config, 1)) {
        printf("failed to setup waveform\n");
    }
    if (status_success != pwm_setup_waveform(ptr, wl, &pwm_config, BOARD_MOTOR_WL_PWM_CMP_INDEX, &cmp_config, 1)) {
        printf("failed to setup waveform\n");
    }
    
    cmp_config.cmp = PWM_RELOAD;
    cmp_config.update_trigger = pwm_shadow_register_update_on_shlk;

    pwm_load_cmp_shadow_on_match(ptr, BOARD_MOROT_HW_EVENT_CMP_INDEX, &cmp_config);

    pwm_start_counter(ptr);
    
}

void esc_pwm_set_duty_forward(PWM_Type *ptr, uint16_t duty, uint8_t step)
{
    switch(step)
    {
        case interval_w_down:
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_WH_PWM_CMP_INDEX,  PWM_RELOADO,        0);
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_UH_PWM_CMP_INDEX, (PWM_RELOAD - duty), 0);
        break;
        case interval_v_up:
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_VL_PWM_CMP_INDEX,  PWM_RELOADO,        0);
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_WL_PWM_CMP_INDEX, (PWM_RELOAD - duty), 0);            
        break;
        case interval_u_down:
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_UH_PWM_CMP_INDEX,  PWM_RELOADO,        0);
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_VH_PWM_CMP_INDEX, (PWM_RELOAD - duty), 0);
        break;
        case interval_w_up:
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_WL_PWM_CMP_INDEX,  PWM_RELOADO,        0);
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_UL_PWM_CMP_INDEX, (PWM_RELOAD - duty), 0);
        break;
        case interval_v_down:
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_VH_PWM_CMP_INDEX,  PWM_RELOADO,        0);
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_WH_PWM_CMP_INDEX, (PWM_RELOAD - duty), 0);
        break;
        case interval_u_up:
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_UL_PWM_CMP_INDEX,  PWM_RELOADO,        0);
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_VL_PWM_CMP_INDEX, (PWM_RELOAD - duty), 0);
        break;
    }
}

void esc_pwm_set_duty_reverse(PWM_Type *ptr, uint16_t duty, uint8_t step)
{
    switch(step)
    {
        case interval_w_down:
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_WL_PWM_CMP_INDEX,  PWM_RELOADO,        0);
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_VL_PWM_CMP_INDEX, (PWM_RELOAD - duty), 0);
        break;
        case interval_v_up:
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_VH_PWM_CMP_INDEX,  PWM_RELOADO,        0);
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_UH_PWM_CMP_INDEX, (PWM_RELOAD - duty), 0);            
        break;
        case interval_u_down:
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_UL_PWM_CMP_INDEX,  PWM_RELOADO,        0);
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_WL_PWM_CMP_INDEX, (PWM_RELOAD - duty), 0);
        break;
        case interval_w_up:
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_WH_PWM_CMP_INDEX,  PWM_RELOADO,        0);
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_VH_PWM_CMP_INDEX, (PWM_RELOAD - duty), 0);
        break;
        case interval_v_down:
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_VL_PWM_CMP_INDEX,  PWM_RELOADO,        0);
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_UL_PWM_CMP_INDEX, (PWM_RELOAD - duty), 0);
        break;
        case interval_u_up:
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_UH_PWM_CMP_INDEX,  PWM_RELOADO,        0);
        pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_WH_PWM_CMP_INDEX, (PWM_RELOAD - duty), 0);
        break;
    }
}

void esc_pwm_disable(PWM_Type *ptr)
{
    pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_UH_PWM_CMP_INDEX,  PWM_RELOADO, 0);
    pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_UL_PWM_CMP_INDEX,  PWM_RELOADO, 0);
    pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_VH_PWM_CMP_INDEX,  PWM_RELOADO, 0);
    pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_VL_PWM_CMP_INDEX,  PWM_RELOADO, 0);
    pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_WH_PWM_CMP_INDEX,  PWM_RELOADO, 0);
    pwm_cmp_update_cmp_value(ptr, BOARD_MOTOR_WL_PWM_CMP_INDEX,  PWM_RELOADO, 0);
}

void esc_pwm_synt_init(void)
{
    trgm_output_t trgm_output_cfg;

    trgm_output_cfg.invert = false;
    trgm_output_cfg.type   = trgm_output_same_as_input;
    trgm_output_cfg.input  = BOARD_MOTOR1_PWM_SYNT_TRG_INPUT;
    trgm_output_config(BOARD_MOTOR_TRGM, BOARD_MOTOR1_PWM_SYNT_TRG_OUTPUT, &trgm_output_cfg);
    trgm_output_cfg.input  = BOARD_MOTOR2_PWM_SYNT_TRG_INPUT;
    trgm_output_config(BOARD_MOTOR_TRGM, BOARD_MOTOR2_PWM_SYNT_TRG_OUTPUT, &trgm_output_cfg);
    trgm_output_cfg.input  = BOARD_MOTOR3_PWM_SYNT_TRG_INPUT;
    trgm_output_config(BOARD_MOTOR_TRGM, BOARD_MOTOR3_PWM_SYNT_TRG_OUTPUT, &trgm_output_cfg);
    trgm_output_cfg.input  = BOARD_MOTOR4_PWM_SYNT_TRG_INPUT;
    trgm_output_config(BOARD_MOTOR_TRGM, BOARD_MOTOR4_PWM_SYNT_TRG_OUTPUT, &trgm_output_cfg);

    synt_reset_counter(BOARD_MOTOR_SYNT);
    synt_set_reload(BOARD_MOTOR_SYNT, 2999);
    synt_set_comparator(BOARD_MOTOR_SYNT, SYNT_CMP_0, 0);
    synt_set_comparator(BOARD_MOTOR_SYNT, SYNT_CMP_1, 200);
    synt_set_comparator(BOARD_MOTOR_SYNT, SYNT_CMP_2, 400);
    synt_set_comparator(BOARD_MOTOR_SYNT, SYNT_CMP_3, 600);
    BOARD_MOTOR_SYNT->GCR |=SYNT_GCR_TIMER_ONESHOT_MASK;
    synt_enable_counter(BOARD_MOTOR_SYNT, true);
}

void esc_pwm_out_by_trgm_init(void)
{
    trgm_output_t trgm_output_cfg;

    trgm_output_cfg.invert = false;
    trgm_output_cfg.type   = trgm_output_same_as_input;

    trgm_output_cfg.input  = HPM_TRGM0_INPUT_SRC_PWM1_TRIGO_9;
    trgm_output_config(BOARD_MOTOR_TRGM, HPM_TRGM0_OUTPUT_SRC_TRGM0_P09, &trgm_output_cfg);
    trgm_output_cfg.input  = HPM_TRGM0_INPUT_SRC_PWM2_TRIGO_13;
    trgm_output_config(BOARD_MOTOR_TRGM, HPM_TRGM0_OUTPUT_SRC_TRGM0_P13, &trgm_output_cfg);
    trgm_output_cfg.input  = HPM_TRGM0_INPUT_SRC_PWM3_TRIGO_8;
    trgm_output_config(BOARD_MOTOR_TRGM, HPM_TRGM0_OUTPUT_SRC_TRGM0_P08, &trgm_output_cfg);
    trgm_output_cfg.input  = HPM_TRGM0_INPUT_SRC_PWM3_TRIGO_14;
    trgm_output_config(BOARD_MOTOR_TRGM, HPM_TRGM0_OUTPUT_SRC_TRGM0_P14, &trgm_output_cfg);
    trgm_output_cfg.input  = HPM_TRGM0_INPUT_SRC_PWM3_TRIGO_15;
    trgm_output_config(BOARD_MOTOR_TRGM, HPM_TRGM0_OUTPUT_SRC_TRGM0_P15, &trgm_output_cfg);
    trgm_enable_io_output(BOARD_MOTOR_TRGM, 1<<8);
    trgm_enable_io_output(BOARD_MOTOR_TRGM, 1<<9);
    trgm_enable_io_output(BOARD_MOTOR_TRGM, 1<<13);
    trgm_enable_io_output(BOARD_MOTOR_TRGM, 1<<14);
    trgm_enable_io_output(BOARD_MOTOR_TRGM, 1<<15);
}

void esc_pwm_trigger_adc_by_trgm_init(PWM_Type *ptr, uint8_t trgm_input, uint8_t trgm_output)
{
    pwm_cmp_config_t cmp_config[4] = {0};
    pwm_config_t pwm_config;
    trgm_output_t trgm_output_cfg;

    pwm_get_default_cmp_config(ptr, &cmp_config[0]);
    pwm_get_default_cmp_config(ptr, &cmp_config[1]);
    pwm_get_default_cmp_config(ptr, &cmp_config[2]);
    pwm_get_default_cmp_config(ptr, &cmp_config[3]);

    cmp_config[0].mode = pwm_cmp_mode_output_compare;
    cmp_config[0].cmp = PWM_RELOAD - MOTOR_PWM_TRIGGER_ADC_TRGM_UP_OFFSET1;
    cmp_config[0].update_trigger = pwm_shadow_register_update_on_modify;

    cmp_config[1].mode = pwm_cmp_mode_output_compare;
    cmp_config[1].cmp = PWM_RELOAD - MOTOR_PWM_TRIGGER_ADC_TRGM_DOWN_OFFSET1;
    cmp_config[1].update_trigger = pwm_shadow_register_update_on_modify;

    cmp_config[2].mode = pwm_cmp_mode_output_compare;
    cmp_config[2].cmp = PWM_RELOAD - MOTOR_PWM_TRIGGER_ADC_TRGM_UP_OFFSET2;
    cmp_config[2].update_trigger = pwm_shadow_register_update_on_modify;

    cmp_config[3].mode = pwm_cmp_mode_output_compare;
    cmp_config[3].cmp = PWM_RELOAD - MOTOR_PWM_TRIGGER_ADC_TRGM_UP_OFFSET2;
    cmp_config[3].update_trigger = pwm_shadow_register_update_on_modify;

    pwm_get_default_pwm_config(ptr, &pwm_config);
    pwm_config.enable_output = true;
    pwm_config.dead_zone_in_half_cycle = 0;
    pwm_config.invert_output = false;

    if (status_success != pwm_setup_waveform(ptr, 
                                             BOARD_MOTOR_PWM_TRIGGER_ADC_PWM_CH, 
                                             &pwm_config, 
                                             BOARD_MOTOR_PWM_TRIGGER_ADC_CMP_INDEX, 
                                             cmp_config, 
                                             4)) {
        printf("failed to setup waveform\n");
    }

    trgm_output_cfg.invert = false;
    trgm_output_cfg.type   = trgm_output_same_as_input;
    trgm_output_cfg.input  = trgm_input;
    trgm_output_config(BOARD_MOTOR_TRGM, trgm_output, &trgm_output_cfg);
}

void esc_pwm_set_duty(volatile esc_para_t *para, volatile over_zero_cfg_t *cfg)
{
    if (cfg->motor_dir == motor_dir_forward) {
        esc_pwm_set_duty_forward(para->pwm_ptr, para->duty, cfg->interval);
    } else {
        esc_pwm_set_duty_reverse(para->pwm_ptr, para->duty, cfg->interval);
    }
}

void esc_pwm_sound(PWM_Type *ptr, uint8_t uh, uint8_t vl, uint16_t beep_freq)
{
    pwm_cmp_config_t cmp_config;
    pwm_config_t pwm_config;

    uint32_t freq = clock_get_frequency(clock_emds);

    pwm_deinit(ptr);
    pwm_stop_counter(ptr);
    pwm_set_reload(ptr, 0, freq/beep_freq-1);
    pwm_enable_reload_at_synci(ptr);
    pwm_set_start_count(ptr, 0, 0);

    pwm_get_default_cmp_config(ptr, &cmp_config);
    cmp_config.mode = pwm_cmp_mode_output_compare;
    cmp_config.cmp = freq/beep_freq;
    cmp_config.update_trigger = pwm_shadow_register_update_on_hw_event;

    pwm_get_default_pwm_config(ptr, &pwm_config);
    pwm_config.enable_output = true;
    pwm_config.dead_zone_in_half_cycle = 0;
    pwm_config.invert_output = false;

    if (status_success != pwm_setup_waveform(ptr, uh, &pwm_config, BOARD_MOTOR_UH_PWM_CMP_INDEX, &cmp_config, 1)) {
        printf("failed to setup waveform\n");
    }
    if (status_success != pwm_setup_waveform(ptr, vl, &pwm_config, BOARD_MOTOR_VL_PWM_CMP_INDEX, &cmp_config, 1)) {
        printf("failed to setup waveform\n");
    }
    
    cmp_config.cmp = freq/beep_freq-1;
    cmp_config.update_trigger = pwm_shadow_register_update_on_shlk;

    pwm_load_cmp_shadow_on_match(ptr, BOARD_MOROT_HW_EVENT_CMP_INDEX, &cmp_config);

    pwm_start_counter(ptr);
}