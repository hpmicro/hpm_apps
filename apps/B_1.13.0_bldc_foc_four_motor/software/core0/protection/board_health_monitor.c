#include <stdio.h>
#include "board_health_monitor.h"
#include "protection_config.h"
#include "motor_ipc_shm.h"
#include "motor_shim.h"

/* PF19 divider: 100K / 4.7K. PF05: 10K pullup, 10K NTC beta 3380.
 * Protection is qualified for a full second, never from one ADC frame. */
static uint32_t s_last_sequence, s_first_sample_ms, s_good_vbus_mv, s_filter_valid;
static int32_t s_good_temp_deci_c;
static uint32_t s_bad_count, s_trip_reported;
static uint32_t s_reported_fault_mask;

static uint32_t vbus_raw_to_mv(uint32_t raw)
{
    /* Add half the denominator to round a positive quotient to nearest.
     * The numerator is about 1.2e11 at full scale, so this must remain
     * 64-bit; a 32-bit intermediate falsely reports an under-voltage. */
    return (uint32_t)(((uint64_t)raw * MOTOR_HEALTH_ADC_REFERENCE_MV * VBUS_DIVIDER_NUM +
                       (MOTOR_HEALTH_ADC_FULL_SCALE * VBUS_DIVIDER_DEN / 2U)) /
                      (MOTOR_HEALTH_ADC_FULL_SCALE * VBUS_DIVIDER_DEN));
}

/* Monotonic NTC lookup: temperature reporting is within a few C around the
 * protection range; the trip remains conservative at the 85 C boundary. */
static int32_t temp_raw_to_deci_c(uint32_t raw)
{
    #define TEMP_RAW_POINT(raw, temperature) raw,
#define TEMP_C_POINT(raw, temperature) temperature,
    static const uint16_t code[] = {BOARD_TEMP_LOOKUP_POINTS(TEMP_RAW_POINT)};
    static const int16_t deci_c[] = {BOARD_TEMP_LOOKUP_POINTS(TEMP_C_POINT)};
#undef TEMP_RAW_POINT
#undef TEMP_C_POINT
    if (raw >= code[0]) return deci_c[0];
    if (raw <= code[(sizeof(code) / sizeof(code[0])) - 1U]) return deci_c[(sizeof(deci_c) / sizeof(deci_c[0])) - 1U];
    for (uint32_t i = 0; i + 1U < (sizeof(code) / sizeof(code[0])); i++) {
        if (raw <= code[i] && raw >= code[i + 1U]) {
            int32_t n = ((int32_t)code[i] - (int32_t)raw) *
                        ((int32_t)deci_c[i + 1U] - (int32_t)deci_c[i]);
            return deci_c[i] + n / ((int32_t)code[i] - (int32_t)code[i + 1U]);
        }
    }
    return BOARD_TEMP_FALLBACK_DECI_C;
}

void board_health_monitor_init(void)
{
    s_last_sequence = s_first_sample_ms = s_filter_valid = s_bad_count = s_trip_reported = 0U;
    s_reported_fault_mask = 0U;
}

void board_health_monitor_service(void)
{
#if FEATURE_BOARD_HEALTH_POLICY
    motor_ipc_shared_t *shm = motor_ipc_shm_get();
    MOTOR_IPC_MEM_BARRIER();
    uint32_t sequence = shm->board_health_sequence;
    if (shm->board_health_valid == 0U || sequence == s_last_sequence) return;
    s_last_sequence = sequence;
    uint32_t sample_ms = shm->board_health_sample_ms;
    uint32_t vbus_mv = vbus_raw_to_mv(shm->board_vbus_adc_raw);
    int32_t temp_deci_c = temp_raw_to_deci_c(shm->board_temp_adc_raw);
    if (s_filter_valid == 0U) {
        s_good_vbus_mv = vbus_mv; s_good_temp_deci_c = temp_deci_c;
        s_filter_valid = 1U; s_first_sample_ms = sample_ms;
    } else {
        s_good_vbus_mv = (s_good_vbus_mv * BOARD_HEALTH_FILTER_OLD_WEIGHT + vbus_mv) / BOARD_HEALTH_FILTER_DENOMINATOR;
        s_good_temp_deci_c = (s_good_temp_deci_c * BOARD_HEALTH_FILTER_OLD_WEIGHT + temp_deci_c) / BOARD_HEALTH_FILTER_DENOMINATOR;
    }
    shm->board_vbus_mv = s_good_vbus_mv;
    shm->board_temp_deci_c = s_good_temp_deci_c;
    uint32_t fault = 0U;
#if FEATURE_VBUS_ADC_TRIP
    if (s_good_vbus_mv < VBUS_UV_MV) fault |= BOARD_HEALTH_FAULT_UNDERVOLTAGE;
    if (s_good_vbus_mv > VBUS_OV_MV) fault |= BOARD_HEALTH_FAULT_OVERVOLTAGE;
#endif
#if PROTECTION_FEATURE_TEMP_ADC_TRIP
    if (s_good_temp_deci_c > TEMP_OT_DECI_C) fault |= BOARD_HEALTH_FAULT_OVERTEMP;
#endif
    uint32_t enabled = 0U;
    for (uint32_t axis = 0; axis < MOTOR_IPC_MAX_MOTORS; axis++) enabled |= shm->motor_enable[axis];
    if (fault != 0U && enabled != 0U &&
        (sample_ms - s_first_sample_ms) >= BOARD_HEALTH_SETTLE_MS) s_bad_count++;
    else if (fault == 0U || enabled == 0U) s_bad_count = 0U;
    shm->board_health_bad_count = s_bad_count;
    /* Report each present fault type once per initialization, keeping the
     * previous 1 Hz observation cadence.  trip_mask is historical evidence,
     * not the present fault; recovery must not replay a latched failure.
     * 每种当前故障初始化后只报一次；恢复静默，不因历史锁存重复报错。
     * 仅日志去重，不清除保护记录、不改变停机判定、不自动重新使能。 */
    uint32_t why = fault & ~s_reported_fault_mask;
    if (((sequence % BOARD_HEALTH_LOG_INTERVAL_SAMPLES) == 0U) && s_bad_count != 0U && why != 0U) {
        s_reported_fault_mask |= why;
        printf("[FAIL] board health: %s%s%s\r\n", (why & BOARD_HEALTH_FAULT_UNDERVOLTAGE) ? "bus undervoltage " : "",
            (why & BOARD_HEALTH_FAULT_OVERVOLTAGE) ? "bus overvoltage " : "", (why & BOARD_HEALTH_FAULT_OVERTEMP) ? "overtemperature" : "");
        printf("HEALTH: vbus=%lumV raw=%lu temp=%.1fC raw=%lu bad=%lu trip=0x%X\r\n",
               (unsigned long)s_good_vbus_mv, (unsigned long)shm->board_vbus_adc_raw,
               (double)s_good_temp_deci_c / 10.0, (unsigned long)shm->board_temp_adc_raw,
               (unsigned long)s_bad_count, (unsigned)shm->board_health_trip_mask);
    }
    if (s_bad_count < BOARD_HEALTH_QUALIFY_SAMPLES || fault == 0U || s_trip_reported != 0U) return;
    if (enabled == 0U) return;
    uint32_t allowed = 0U;
#if FEATURE_VBUS_ADC_TRIP
    allowed |= fault & BOARD_HEALTH_FAULT_VOLTAGE;
#endif
#if PROTECTION_FEATURE_TEMP_ADC_TRIP
    allowed |= fault & BOARD_HEALTH_FAULT_OVERTEMP;
#endif
    if (allowed == 0U) return;
    for (uint8_t axis = 0; axis < MOTOR_IPC_MAX_MOTORS; axis++) motor_disable(axis);
    shm->board_health_trip_mask = allowed;
    s_trip_reported = 1U;
    printf("HEALTH-TRIP: mask=0x%X vbus=%lumV temp=%.1fC; all PWM disabled\r\n",
           (unsigned)allowed, (unsigned long)s_good_vbus_mv, (double)s_good_temp_deci_c / 10.0);
#endif
}
