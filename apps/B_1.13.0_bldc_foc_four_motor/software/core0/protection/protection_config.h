#ifndef PROTECTION_CONFIG_H
#define PROTECTION_CONFIG_H

/**
 * @brief Keep Core0 protection on the same source-selected motor/voltage profile
 * as Core1, even when an existing SES project still defines the old profile.
 *        ;Core0 与 Core1 使用同一源码选择的电机和电压档位，避免旧 SES 宏造成双核配置不一致。
 */
#include "motor_profile_select.h"
#include "motor_control_config.h"
#include "motor_current_config.h"

/**
 * @brief Core0-only safety policy.
 *        ;仅供 Core0 使用的安全策略，Core1 不包含此文件。
 */

/**
 * @brief Comparator-to-PLB-to-PWMv2 hardware FAULT path.
 *        ;比较器至 PLB 再至 PWMv2 的硬件 FAULT 链路。
 */
#define FEATURE_PROTECTION_STAGE1           1
#ifndef FEATURE_OCP_PWM_FAULT
#define FEATURE_OCP_PWM_FAULT               1
#endif
#define FEATURE_OCP_VBUS_PWM_FAULT          1
/**
 * @brief Existing reference circuit: Vref = offset + duty * supply / scale.
 * These three values describe the analog circuit, not the motor tuning.
 *        ;参考电路关系为偏置加占空比乘供电再除比例；参数描述模拟电路，与电机调参独立。
 */
#define OCP_REFERENCE_OFFSET_V             (1.65f)
#define OCP_REFERENCE_SUPPLY_V             (3.3f)
#define OCP_REFERENCE_DUTY_SCALE           (2.0f)
#define OCP_REFERENCE_V                     (1.7f)
#define OCP_REFERENCE_PWM_HZ                8000U
/**
 * @brief Continuous comparator fault qualification, in microseconds, handled by PLB
 * hardware independently of the 16 kHz FOC interrupt. Each motor profile has
 * its own qualification interval; select the value validated on that hardware.
 * 5 ms = 5000U, 100 ms = 100000U. Counter limit: us * PLB_Hz / 1000000
 * must fit in 32 bits; rounding is upward to a whole PLB clock cycle.
 * This is the qualification interval, excluding signal propagation delays.
 *        ;PLB 硬件按微秒确认持续比较器故障，独立于 FOC 中断；时长转换向上取整到 PLB 时钟周期，需适配电机档位并避免 32 位计数溢出。
 */
#define OCP_PLB_QUALIFY_RS485_US            50U
#define OCP_PLB_QUALIFY_QEI_US              1500U
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
#define OCP_PLB_QUALIFY_US                  OCP_PLB_QUALIFY_RS485_US
#else
#define OCP_PLB_QUALIFY_US                  OCP_PLB_QUALIFY_QEI_US
#endif
#define OCP_PWM_FAULT_UV_ARM_DELAY_MS       0U

/**
 * @brief Software diagnostic settings only.
 *        ;仅软件诊断设置，OCP 仍以硬件 PWM FAULT 为准。
 */
#define FEATURE_OCP_SW_QUALIFIED_TRIP       0
#define OCP_DIAG_CAPTURE_WINDOW_MS          10000U

/**
 * @brief Board ADC policy.
 *        ;板级 ADC 策略，Core1 仅采集原始值。
 */
#define FEATURE_BOARD_HEALTH_POLICY         1
#define FEATURE_VBUS_ADC_TRIP               1
#define PROTECTION_FEATURE_TEMP_ADC_TRIP    0
#define FEATURE_VBUS_ADC_DIAGNOSTIC         0
/**
 * @brief Legacy voltage gain represented as
 * 22.255. The nominal (100k + 4.7k)/4.7k ratio is about 22.2766;
 * the origin of the small difference is not recorded. Preserve the existing
 * coefficient here and validate against the actual divider when porting.
 *        ;保留既有 22.255 系数；标称电阻计算约为 22.2766，差异来源未记录，换电路时应按实物验证并成组更新分子和分母。
 */
#define VBUS_DIVIDER_NUM                    22255U
#define VBUS_DIVIDER_DEN                    1000U
#if BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485
/* SH60/RS485 motor is supplied from a nominal 48 V bus. ;RS485/SH60 默认使用标称 48 V 母线。 */
#define VBUS_UV_MV                          30000U
#define VBUS_OV_MV                          55000U
#else
/* Released Wildfire/QEI policy is unchanged. ;保留已发布的 QEI/Wildfire 保护策略。 */
#define VBUS_UV_MV                          18000U
#define VBUS_OV_MV                          35000U
#endif
/**
 * @brief Board NTC transfer curve: ADC raw code, temperature in 0.1 deg C.
 * 10k pull-up / 10k NTC, beta 3380. Move the whole curve when adapting the
 * thermistor/divider; values are calibration data, not generic constants.
 *        ;板级温度表两列分别为 ADC 码和 0.1 摄氏度；对应 10k 上拉、10k NTC 和 beta3380，更换电路或热敏电阻时需整体更新。
 */
#define BOARD_TEMP_LOOKUP_POINTS(X) \
    X(3585, -100) \
    X(3100,    0) \
    X(2048,  250) \
    X(1080,  500) \
    X( 614,  750) \
    X( 386, 1000) \
    X( 258, 1250)
#define BOARD_TEMP_FALLBACK_DECI_C 250 /* 25.0 deg C; out-of-table fallback ;表外回退温度为 25.0 摄氏度。 */
#define TEMP_OT_DECI_C                      850
#define BOARD_HEALTH_FAULT_UNDERVOLTAGE (1U << 0U)
#define BOARD_HEALTH_FAULT_OVERVOLTAGE  (1U << 1U)
#define BOARD_HEALTH_FAULT_OVERTEMP     (1U << 2U)
#define BOARD_HEALTH_FAULT_VOLTAGE (BOARD_HEALTH_FAULT_UNDERVOLTAGE | BOARD_HEALTH_FAULT_OVERVOLTAGE)
#define BOARD_HEALTH_SETTLE_MS              1000U
#define BOARD_HEALTH_QUALIFY_SAMPLES        100U
#define BOARD_HEALTH_FILTER_OLD_WEIGHT      7
#define BOARD_HEALTH_FILTER_DENOMINATOR     8
#define BOARD_HEALTH_LOG_INTERVAL_SAMPLES   (MOTOR_MS_PER_SECOND / MOTOR_HEALTH_SAMPLE_PERIOD_MS)
#define OCP_INPUTS_PER_AXIS                 (3U) /* U, V and VBUS; not U/V/W. ;每轴三个保护输入分别为 U、V、VBUS，不是 U、V、W。 */
#define OCP_INPUT_COUNT                     (MOTOR_AXIS_CAPACITY * OCP_INPUTS_PER_AXIS)
#define OCP_PWM_CHANNELS_PER_AXIS           MOTOR_PWM_OUTPUT_COUNT
#define OCP_UV_PWM_CHANNEL_COUNT            (MOTOR_CURRENT_PHASE_COUNT * MOTOR_PWM_OUTPUTS_PER_PHASE)

#endif /* PROTECTION_CONFIG_H */
