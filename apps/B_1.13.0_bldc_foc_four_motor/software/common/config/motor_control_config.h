#ifndef MOTOR_CONTROL_CONFIG_H
#define MOTOR_CONTROL_CONFIG_H

/**
 * @brief Shared compile-time configuration for both cores. Timing changes require
 * new sampling/encoder/FOC validation; enabled axis count is bounded below.
 *        ;双核共用编译配置；改变时序后需重新验证采样、编码器和 FOC，启用轴数受容量限制。
 */
/**
 * @brief Board capacity is fixed; enabled motors are the first COUNT logical axes.
 * Change COUNT in this header, rebuild both cores, and update the master PDO
 * configuration. Storage stays at board capacity so health ADC and force-off
 * can still address every physical peripheral.
 *        ;固定容量用于存储和物理资源，COUNT 启用前 N 个逻辑轴；修改后重编双核并同步主站 PDO，板级 ADC 和强制关断仍可访问全部资源。
 */
#define MOTOR_AXIS_CAPACITY                      (4U)
#ifndef MOTOR_AXIS_COUNT
#define MOTOR_AXIS_COUNT                         MOTOR_AXIS_CAPACITY
#endif
#if (MOTOR_AXIS_COUNT < 1U) || (MOTOR_AXIS_COUNT > MOTOR_AXIS_CAPACITY)
#error "MOTOR_AXIS_COUNT must be in 1..MOTOR_AXIS_CAPACITY"
#endif
#define MOTOR_HARDWARE_AXIS_MASK                 ((1U << MOTOR_AXIS_CAPACITY) - 1U)
#define MOTOR_ALL_AXIS_MASK                      ((1U << MOTOR_AXIS_COUNT) - 1U)
#define MOTOR_CURRENT_PHASE_COUNT                (2U)
#define MOTOR_CURRENT_CHANNEL_CAPACITY           (MOTOR_AXIS_CAPACITY * MOTOR_CURRENT_PHASE_COUNT)
#define MOTOR_CURRENT_CHANNEL_COUNT              (MOTOR_AXIS_COUNT * MOTOR_CURRENT_PHASE_COUNT)

#define MOTOR_CONTROL_FREQUENCY_HZ               (16000)
#define MOTOR_SPEED_LOOP_DIVIDER                 (5U)
#define MOTOR_POSITION_LOOP_DIVIDER              (20U)
#define MOTOR_QEI_INPUT_FILTER_LENGTH           (100U) /* QEIv2 filter-counter ticks, not us ;QEIv2 滤波计数器长度，单位不是微秒。 */
#define MOTOR_QEI_SPEED_WINDOW_SAMPLES           (64U)
#define MOTOR_PWM_PHASE_COUNT                    (3U) /* U/V/W bridge legs ;三相桥臂 U、V、W。 */
#define MOTOR_PWM_OUTPUTS_PER_PHASE              (2U) /* complementary high/low ;每相包含互补的上、下桥输出。 */
#define MOTOR_PWM_OUTPUT_COUNT                   (MOTOR_PWM_PHASE_COUNT * MOTOR_PWM_OUTPUTS_PER_PHASE)
#define MOTOR_PWM_ALL_COUNTER_MASK               ((1U << MOTOR_PWM_PHASE_COUNT) - 1U)
#define MOTOR_PWM_SYNC_SETTLE_US                  (200U)
#define MOTOR_PWM_ALL_OUTPUT_MASK                ((1U << MOTOR_PWM_OUTPUT_COUNT) - 1U)
#define MOTOR_ENCODER_IIR_SECTIONS               (2U)

/* Unit conversions and mathematical constants; not hardware tuning knobs. ;单位换算和数学常数，不是硬件调试参数。 */
#define MOTOR_RADIANS_PER_TURN                   (6.2831853071795864769)
#define MOTOR_DEGREES_PER_TURN                   (360.0f)
#define MOTOR_SECONDS_PER_MINUTE                 (60U)
#define MOTOR_MS_PER_SECOND                      (1000U)
#define MOTOR_US_PER_SECOND                      (1000000UL)
#define MOTOR_IPC_SERVICE_HZ                      (1000U)
#define MOTOR_IPC_TICKS_PER_SERVICE               (MOTOR_CONTROL_FREQUENCY_HZ / MOTOR_IPC_SERVICE_HZ)
#define MOTOR_IPC_FEEDBACK_PHASE_TICKS            (MOTOR_IPC_TICKS_PER_SERVICE / 2U)
#define MOTOR_HEALTH_PHASE_TICKS                  (MOTOR_IPC_TICKS_PER_SERVICE / 4U)
#define MOTOR_IPC_COMMAND_TIMEOUT_MS              (20U)
#define MOTOR_IPC_SNAPSHOT_MAX_ATTEMPTS           (3U)
#define MOTOR_HEALTH_SAMPLE_PERIOD_MS             (10U)

/* Explicit bench build only; never enabled by a production default. ;仅显式台架构建启用，生产配置默认关闭。 */
#ifndef MOTOR_STANDALONE_TEST_ENABLE
#define MOTOR_STANDALONE_TEST_ENABLE 0
#endif

#ifndef MOTOR_STANDALONE_TEST_MOTION_ENABLE
#define MOTOR_STANDALONE_TEST_MOTION_ENABLE 0
#endif

#if MOTOR_STANDALONE_TEST_MOTION_ENABLE && !MOTOR_STANDALONE_TEST_ENABLE
#error "Standalone motion requires the bounded standalone test owner"
#endif

/* Startup polling runs only with every bridge forced off. ;启动轮询仅在所有桥臂强制关闭时执行。 */
#define MOTOR_STARTUP_POLL_INTERVAL_US            (10U)
#define MOTOR_PROTECTION_READY_TIMEOUT_US         (100000U)
#define MOTOR_ENCODER_FIRST_FRAME_TIMEOUT_US      (20000U)

/**
 * @brief Board-health ADC uses 12-bit effective data, independently of the current
 * frontend. Keep integer mV for the overflow-safe Core0 conversion.
 *        ;板级健康 ADC 使用独立的 12 位有效数据；Core0 采用整数毫伏和宽位运算避免溢出。
 */
#define MOTOR_HEALTH_ADC_REFERENCE_MV             (3300U)
#define MOTOR_HEALTH_ADC_FULL_SCALE               (4095U)
#define MOTOR_HEALTH_TEMP_DISABLED_RAW            (2048U)

/**
 * @brief Frequency remains fixed at the released 16 kHz timing. Axis-count builds
 * still need hardware validation and a matching master PDO configuration.
 *        ;保持已发布的 16 kHz 控制频率；改变轴数仍需实板验证和匹配的主站 PDO。
 */
#if MOTOR_CONTROL_FREQUENCY_HZ != 16000
#error "Revalidate control timing before changing the 16 kHz frequency"
#endif
#if (MOTOR_CONTROL_FREQUENCY_HZ % MOTOR_IPC_SERVICE_HZ) != 0U
#error "IPC service must divide the control frequency"
#endif
#if (MOTOR_IPC_TICKS_PER_SERVICE % 4U) != 0U
#error "IPC/health phases require a quarter-service control tick"
#endif

#endif /* MOTOR_CONTROL_CONFIG_H */
