#ifndef MOTOR_PROFILE_SELECT_H
#define MOTOR_PROFILE_SELECT_H

/**
 * @brief Shared source-only board selection for BOTH cores; no SDK dependencies.
 * 0 keeps legacy generated-project selection; 1 = QEI/Wildfire;
 * 2 = RS485/SH60. Nonzero overrides old generated -D profile flags.
 *        ;双核共用且不依赖 SDK 的源码选择项；0 沿用生成工程设置，1 为 QEI/Wildfire，2 为 RS485/SH60，非零值覆盖旧工程宏。
 */
#define BLDC_FOC_MOTOR_PROFILE_WILDFIRE (1U)
#define BLDC_FOC_MOTOR_PROFILE_SH60_RS485 (2U)
#ifndef BLDC_FOC_MOTOR_PROFILE_SOURCE_OVERRIDE
#define BLDC_FOC_MOTOR_PROFILE_SOURCE_OVERRIDE BLDC_FOC_MOTOR_PROFILE_SH60_RS485
#endif
#if BLDC_FOC_MOTOR_PROFILE_SOURCE_OVERRIDE != 0U
#undef BLDC_FOC_MOTOR_PROFILE
#define BLDC_FOC_MOTOR_PROFILE BLDC_FOC_MOTOR_PROFILE_SOURCE_OVERRIDE
#endif
#ifndef BLDC_FOC_MOTOR_PROFILE
#define BLDC_FOC_MOTOR_PROFILE BLDC_FOC_MOTOR_PROFILE_SH60_RS485
#endif
#if (BLDC_FOC_MOTOR_PROFILE != BLDC_FOC_MOTOR_PROFILE_WILDFIRE) && \
    (BLDC_FOC_MOTOR_PROFILE != BLDC_FOC_MOTOR_PROFILE_SH60_RS485)
#error "Unsupported motor profile"
#endif
#endif
