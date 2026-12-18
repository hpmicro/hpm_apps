#ifndef MOTOR_AXIS_POLICY_H
#define MOTOR_AXIS_POLICY_H

#include <stdint.h>
#include "motor_control_config.h"

/* 0: retain axis-local PWM FAULT; 1: runtime PWM FAULT disables all axes.
 * Startup/alignment remains axis-local. Other fault classes are unchanged.
 * 两核共用配置；开启后仅运行期 PWM FAULT 软件联停四轴。 */
#ifndef MOTOR_PWM_FAULT_LINK_ALL_ENABLE
#define MOTOR_PWM_FAULT_LINK_ALL_ENABLE (0)
#endif
#if (MOTOR_PWM_FAULT_LINK_ALL_ENABLE != 0) && (MOTOR_PWM_FAULT_LINK_ALL_ENABLE != 1)
#error "MOTOR_PWM_FAULT_LINK_ALL_ENABLE must be 0 or 1"
#endif

#define MOTOR_AXIS_CIA402_ERROR_BASE (0xFF00U) /* Manufacturer-specific 0x603F. ;制造商自定义的 CiA402 错误码对象 0x603F。 */
/* Published stop reason classes: preserve numeric values for existing tools. ;已发布的停机原因分类；保持数值兼容现有诊断工具。 */
#define MOTOR_STOP_CLASS_MASK          0xF00U
#define MOTOR_STOP_DETAIL_MASK         0xFFU
#define MOTOR_STOP_ENCODER_FIRST       0x001U
#define MOTOR_STOP_ALIGNMENT_BASE      0x010U
#define MOTOR_STOP_DMA_CHAIN           0x100U
#define MOTOR_STOP_ENCODER_STALE       0x200U
#define MOTOR_STOP_CURRENT             0x300U
#define MOTOR_STOP_PROTECTION          0x400U
#define MOTOR_STOP_SDM_ZERO            0x500U
#define MOTOR_STOP_SDM_SYNC            0x600U
#define MOTOR_STOP_MECHANICAL_ZERO     0x700U
#define MOTOR_STOP_DIAGNOSTIC          0x7FFU


/* Axis-local, reset-latched failures. Shared timing/IPC/bus failures are
 * deliberately outside this table and retain board-wide shutdown authority.
 * 单轴故障只封本轴；公共时钟、IPC、母线故障仍可整板停机。 */
enum {
    MOTOR_AXIS_FAULT_NONE = 0U,
    MOTOR_AXIS_FAULT_ENCODER_MISSING,
    MOTOR_AXIS_FAULT_ALIGNMENT,
    MOTOR_AXIS_FAULT_MECHANICAL_ZERO,
    MOTOR_AXIS_FAULT_SDM_ZERO,
    MOTOR_AXIS_FAULT_SDM_SYNC,
    MOTOR_AXIS_FAULT_CURRENT,
    MOTOR_AXIS_FAULT_ENCODER_STALE,
    MOTOR_AXIS_FAULT_PWM,
    MOTOR_AXIS_FAULT_FOC,
    MOTOR_AXIS_FAULT_PWM_LINK, /* status: originating PWM fault axis bit. ;状态字段保存最初发生 PWM 故障的轴位。 */
};

typedef enum {
    MOTOR_ENABLE_REJECT_NONE = 0U,
    MOTOR_ENABLE_REJECT_ALIGNMENT = 1U,
    MOTOR_ENABLE_REJECT_STARTUP = 2U,
    MOTOR_ENABLE_REJECT_FOC = 3U,
    MOTOR_ENABLE_REJECT_PROTECTION_READY = 4U,
    MOTOR_ENABLE_REJECT_PROTECTION_ARMED = 5U,
    MOTOR_ENABLE_REJECT_SDM_INVALID = 6U,
    MOTOR_ENABLE_REJECT_SDM_SYNC = 7U,
    MOTOR_ENABLE_REJECT_PWM = 8U,
    MOTOR_ENABLE_REJECT_AXIS_LATCH = 9U,
} motor_enable_reject_t;

static inline uint32_t motor_axis_ready_mask(uint32_t candidates,
                                             uint32_t aligned,
                                             uint32_t faults)
{
    return candidates & aligned & ~faults & MOTOR_ALL_AXIS_MASK;
}

/* SEI channel order is independent of M0..M3. Always translate masks. ;编码器物理通道顺序与逻辑轴独立，使用时必须转换掩码。 */
static inline uint32_t motor_axis_encoder_mask(uint32_t axes,
                                                const uint8_t channels[MOTOR_AXIS_CAPACITY])
{
    uint32_t encoders = 0U;
    for (uint32_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++)
        if (axes & (1U << axis)) encoders |= 1U << channels[axis];
    return encoders;
}

static inline uint32_t motor_axis_from_encoder_mask(uint32_t encoders,
                                                     const uint8_t channels[MOTOR_AXIS_CAPACITY])
{
    uint32_t axes = 0U;
    for (uint32_t axis = 0U; axis < MOTOR_AXIS_COUNT; axis++)
        if (encoders & (1U << channels[axis])) axes |= 1U << axis;
    return axes;
}

#endif
