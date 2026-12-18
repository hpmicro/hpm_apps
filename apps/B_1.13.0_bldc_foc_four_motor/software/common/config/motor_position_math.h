#ifndef MOTOR_POSITION_MATH_H
#define MOTOR_POSITION_MATH_H
#include <stdint.h>
#define MOTOR_POSITION_UNITS_PER_REV 10000LL
#define MOTOR_POSITION_RS485_COUNTS_PER_REV 131072LL

/**
 * @brief Extend the CiA402 32-bit user coordinate into the nearest continuous
 * coordinate. Consecutive commands must move less than 2^31 user units.
 * This is external PDO wrap, NOT the old 16384-turn encoder-count wrap.
 *        ;将 CiA402 的 32 位坐标扩展为最近的连续坐标；相邻命令位移必须小于 2^31 用户单位，这是外部 PDO 回卷处理。
 */
static inline int64_t motor_position_extend(int32_t raw, int64_t previous)
{
    uint32_t bits = (uint32_t)raw - (uint32_t)previous;
    int64_t delta = bits <= INT32_MAX ? (int64_t)bits : (int64_t)bits - 4294967296LL;
    return previous + delta;
}

static inline int64_t motor_position_units(int64_t counts)
{
    return (counts / MOTOR_POSITION_RS485_COUNTS_PER_REV) * MOTOR_POSITION_UNITS_PER_REV +
           (counts % MOTOR_POSITION_RS485_COUNTS_PER_REV) * MOTOR_POSITION_UNITS_PER_REV /
           MOTOR_POSITION_RS485_COUNTS_PER_REV;
}

/**
 * @brief Subtract large integer coordinates BEFORE conversion to floating point.
 * Keep fractional encoder counts: one user unit is 13.1072 counts.
 *        ;先计算大整数坐标差再转换浮点数，并保留编码器小数计数；一个用户单位对应 13.1072 个计数。
 */
static inline double motor_position_error_counts(int64_t units, int64_t actual_counts)
{
    int64_t whole = (units / MOTOR_POSITION_UNITS_PER_REV) * MOTOR_POSITION_RS485_COUNTS_PER_REV;
    int64_t partial = (units % MOTOR_POSITION_UNITS_PER_REV) * MOTOR_POSITION_RS485_COUNTS_PER_REV;
    return (double)(whole + partial / MOTOR_POSITION_UNITS_PER_REV - actual_counts) +
           (double)(partial % MOTOR_POSITION_UNITS_PER_REV) / MOTOR_POSITION_UNITS_PER_REV;
}
#endif
