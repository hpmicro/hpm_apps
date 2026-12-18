/* Core0-owned HPM Monitor proxy. The similarly named Core1 objects remain
 * private FAST RAM objects; these are safe Monitor-facing mirrors. */
#include "motor_monitor_proxy.h"
#include "motor_ipc_shm.h"
#include "feature_config.h"
#include "motor_current_config.h"
#include <string.h>

volatile monitor_motor_t motor0;
volatile monitor_motor_t motor1;
volatile monitor_motor_t motor2;
volatile monitor_motor_t motor3;
#define MONITOR_PID_ARRAY_DEF(name) \
volatile float monitor_##name##_kp[MOTOR_AXIS_CAPACITY]; \
volatile float monitor_##name##_ki[MOTOR_AXIS_CAPACITY]; \
volatile float monitor_##name##_kd[MOTOR_AXIS_CAPACITY]; \
volatile float monitor_##name##_integral_max[MOTOR_AXIS_CAPACITY]; \
volatile float monitor_##name##_integral_min[MOTOR_AXIS_CAPACITY]; \
volatile float monitor_##name##_output_max[MOTOR_AXIS_CAPACITY]; \
volatile float monitor_##name##_output_min[MOTOR_AXIS_CAPACITY]
MONITOR_PID_ARRAY_DEF(currentd_pid);
MONITOR_PID_ARRAY_DEF(currentq_pid);
MONITOR_PID_ARRAY_DEF(speed_pid);
MONITOR_PID_ARRAY_DEF(position_pid);
#undef MONITOR_PID_ARRAY_DEF

#define PID_ARRAY_TO_CFG(name, cfg, i) do { \
    (cfg).kp = monitor_##name##_kp[i]; (cfg).ki = monitor_##name##_ki[i]; \
    (cfg).kd = monitor_##name##_kd[i]; (cfg).integral_max = monitor_##name##_integral_max[i]; \
    (cfg).integral_min = monitor_##name##_integral_min[i]; (cfg).output_max = monitor_##name##_output_max[i]; \
    (cfg).output_min = monitor_##name##_output_min[i]; } while (0)
#define PID_CFG_TO_ARRAY(name, cfg, i) do { \
    monitor_##name##_kp[i] = (cfg).kp; monitor_##name##_ki[i] = (cfg).ki; \
    monitor_##name##_kd[i] = (cfg).kd; monitor_##name##_integral_max[i] = (cfg).integral_max; \
    monitor_##name##_integral_min[i] = (cfg).integral_min; monitor_##name##_output_max[i] = (cfg).output_max; \
    monitor_##name##_output_min[i] = (cfg).output_min; } while (0)

static volatile monitor_motor_t *const s_motor_proxy[MOTOR_AXIS_CAPACITY] = {
    &motor0, &motor1, &motor2, &motor3,
};
static monitor_motor_cfg_t s_last_cfg[MOTOR_AXIS_CAPACITY];
static uint8_t s_proxy_initialized[MOTOR_AXIS_CAPACITY];
static monitor_motor_t s_last_feedback[MOTOR_AXIS_CAPACITY];
static uint8_t s_have_feedback[MOTOR_AXIS_CAPACITY];
volatile uint32_t g_monitor_fb_snapshot_retry_exhausted;

void motor_monitor_proxy_service(void)
{
    motor_ipc_shared_t *shm = motor_ipc_shm_get();
    bool cfg_changed = false;

    if (shm->core1_ready == 0U) {
        return;
    }
#if (BLDC_FOC_MOTOR_PROFILE == BLDC_FOC_MOTOR_PROFILE_SH60_RS485) || MOTOR_CURRENT_ALL_SDM
    /* Core1 publishes at 1 ms. Re-copying the same large noncached record
     * in an unbounded foreground loop starves its 16 kHz SDM/FOC bus access.
     * USB configuration edits are still applied on the next millisecond. */
    static bool serviced;
    static uint32_t last_ms;
    uint32_t now_ms = shm->adc_1ms_tick;
    if (serviced && now_ms == last_ms) return;
    serviced = true;
    last_ms = now_ms;
#endif

    for (uint32_t i = 0U; i < MOTOR_IPC_MAX_MOTORS; i++) {
        volatile monitor_motor_t *proxy = s_motor_proxy[i];
        monitor_motor_t snapshot;
        uint32_t seq_a;
        uint32_t seq_b;

        /* Monitor is low-rate, but it must never spin forever if Core1 keeps
         * publishing while this large record is copied.  Retain the last
         * coherent record after a bounded attempt budget. */
        bool coherent = false;
        for (uint32_t attempt = 0U; attempt < 3U; attempt++) {
            seq_a = shm->monitor_fb_seq;
            MOTOR_IPC_MEM_BARRIER();
            snapshot = shm->monitor_fb[(seq_a & 1U)][i];
            MOTOR_IPC_MEM_BARRIER();
            seq_b = shm->monitor_fb_seq;
            if (seq_a == seq_b) {
                coherent = true;
                break;
            }
        }
        if (coherent) {
            s_last_feedback[i] = snapshot;
            s_have_feedback[i] = 1U;
        } else {
            g_monitor_fb_snapshot_retry_exhausted++;
            if (s_have_feedback[i] == 0U) {
                continue;
            }
            snapshot = s_last_feedback[i];
        }

        if (s_proxy_initialized[i] == 0U) {
            proxy->cfg = snapshot.cfg;
            PID_CFG_TO_ARRAY(currentd_pid, proxy->cfg.control.currentd_pid_cfg, i);
            PID_CFG_TO_ARRAY(currentq_pid, proxy->cfg.control.currentq_pid_cfg, i);
            PID_CFG_TO_ARRAY(speed_pid, proxy->cfg.control.speed_pid_cfg, i);
            PID_CFG_TO_ARRAY(position_pid, proxy->cfg.control.position_pid_cfg, i);
            s_last_cfg[i] = proxy->cfg;
            s_proxy_initialized[i] = 1U;
        }

        /* monitor_handle() runs before this function. Detect its edits,
         * then publish a complete configuration with the sequence last. */
        PID_ARRAY_TO_CFG(currentd_pid, proxy->cfg.control.currentd_pid_cfg, i);
        PID_ARRAY_TO_CFG(currentq_pid, proxy->cfg.control.currentq_pid_cfg, i);
        PID_ARRAY_TO_CFG(speed_pid, proxy->cfg.control.speed_pid_cfg, i);
        PID_ARRAY_TO_CFG(position_pid, proxy->cfg.control.position_pid_cfg, i);
        if (memcmp((const void *)&proxy->cfg, &s_last_cfg[i], sizeof(s_last_cfg[i])) != 0) {
            motor_ipc_shm_set_monitor_cfg((uint8_t)i, (const monitor_motor_cfg_t *)&proxy->cfg);
            s_last_cfg[i] = proxy->cfg;
            cfg_changed = true;
        }

        /* cfg is Core0-owned and must not be overwritten by the status copy. */
        proxy->valid = snapshot.valid;
        proxy->update_sequence = snapshot.update_sequence;
        proxy->actual_speed = snapshot.actual_speed;
        proxy->actual_position = snapshot.actual_position;
        proxy->exec_iq = snapshot.exec_iq;
        proxy->exec_speed = snapshot.exec_speed;
        proxy->speed_pid_integral = snapshot.speed_pid_integral;
        proxy->encoder_theta = snapshot.encoder_theta;
        proxy->qei_phcnt = snapshot.qei_phcnt;
        proxy->qei_zcnt = snapshot.qei_zcnt;
        proxy->mode = snapshot.mode;
        proxy->enabled = snapshot.enabled;
        proxy->loop_enable = snapshot.loop_enable;
        proxy->ref_speed_enable = snapshot.ref_speed_enable;
        proxy->ref_speed_value = snapshot.ref_speed_value;
        proxy->foc_loop_status = snapshot.foc_loop_status;
        proxy->foc_encoder_status = snapshot.foc_encoder_status;
        proxy->foc_analog_status = snapshot.foc_analog_status;
        proxy->foc_drivers_status = snapshot.foc_drivers_status;
        proxy->foc_fault_triggered = snapshot.foc_fault_triggered;
        proxy->foc_fault_count = snapshot.foc_fault_count;
        proxy->isr_count = snapshot.isr_count;
    }

    /* One Monitor service pass is one coherent downlink generation, even if
     * several axes were edited before monitor_handle() returned. */
    if (cfg_changed) {
        motor_ipc_shm_publish_monitor_config();
    }
}
