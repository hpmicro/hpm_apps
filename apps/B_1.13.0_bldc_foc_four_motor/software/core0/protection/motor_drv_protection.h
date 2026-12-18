#ifndef MOTOR_DRV_PROTECTION_H
#define MOTOR_DRV_PROTECTION_H

/**
 * @brief Initialize the comparator, PLB and PWM FAULT hardware path.
 *        ;初始化比较器、PLB 及 PWM FAULT 硬件链路。
 */
void motor_protection_stage1_init(void);

/**
 * @brief Sample and publish protection status.
 *        ;采样并发布保护状态。
 */
void motor_protection_stage1_sample(void);

/**
 * @brief Process latched hardware PWM FAULT events.
 *        ;处理锁存的硬件 PWM FAULT 事件。
 */
void motor_protection_ocp_fault_update(void);
/* Read-only startup diagnostics; does not clear/arm any fault. ;只读启动诊断，不清除故障，也不使能保护。 */
void motor_protection_log_pwm_state(void);

#endif /* MOTOR_DRV_PROTECTION_H */
