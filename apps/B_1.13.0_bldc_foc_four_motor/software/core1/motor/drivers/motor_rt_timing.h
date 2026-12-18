#ifndef MOTOR_RT_TIMING_H
#define MOTOR_RT_TIMING_H
#include "hpm_csr_drv.h"

/**
 * @brief All users measure short intervals with unsigned 32-bit subtraction. Reading
 * MCYCLE once is sufficient across low-word rollover; constructing an unused
 * 64-bit timestamp at every acquisition/trace point adds ISR overhead.
 *        ;使用无符号 32 位差测量短时间间隔，可处理低位计数回卷；避免在每次采集处构造无用的 64 位时间戳。
 */
static inline __attribute__((always_inline)) uint32_t motor_rt_tick32(void)
{
    return (uint32_t)read_csr(CSR_MCYCLE);
}
#endif
