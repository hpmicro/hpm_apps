/*
 * Copyright (c) 2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Dual-core shared-memory IPC interface; 双核共享内存 IPC 接口。
 *
 * Shared snapshots for the EtherCAT (core0) <-> motor control (core1) path; EtherCAT（Core0）与电机控制（Core1）通过共享快照交换数据。
 * The shared buffer is placed in SHARE_RAM (0x012FC000, 16KB), which is
 * configured as non-cacheable by the board PMP setup. Both cores access the
 * same physical memory without cache maintenance.
 */

#ifndef MOTOR_IPC_SHM_H
#define MOTOR_IPC_SHM_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "feature_config.h"
#include "motor_axis_policy.h"
#include "motor_monitor_ipc.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Shared-memory placement.
 *        ;共享内存位置。
 * @note Both cores use the complete 16 KB SHARE_RAM window at 0x012FC000.
 *       No message-pool reservation is needed. The startup Mailbox event
 *       is independent of this memory layout. Both core images must be
 *       rebuilt and deployed together after an address/layout change.
 *       两核使用完整的 16 KB 共享区；启动 Mailbox 通知不占用消息池。
 *       修改地址或布局后，必须配套构建并更新两个核的镜像。
 */
#define MOTOR_IPC_SHARE_RAM_BASE   (0x012FC000U)
#define MOTOR_IPC_SHARE_RAM_SIZE   (16U * 1024U)
#define MOTOR_IPC_SHM_BASE      (MOTOR_IPC_SHARE_RAM_BASE)
#define MOTOR_IPC_MAX_MOTORS    MOTOR_AXIS_COUNT
#define MOTOR_IPC_PROTOCOL_MAGIC   (0x4D495043UL) /* "MIPC" ;共享区标识字符串 MIPC。 */
/**
 * @brief Shared-layout revision.
 *        ;共享区布局版本。
 * @note Bump whenever a field is added, removed or resized.  A mismatched
 *       core0/core1 pair then fails the validity handshake instead of reading
 *       a shifted layout as if it were valid; 任何字段增删或改尺寸都必须递增。版本不一致时 core0/core1 会在有效性握手上失败，而不是把错位的布局当成有效数据读取。
 */
#define MOTOR_IPC_PROTOCOL_VERSION (14U)
#define MOTOR_IPC_SHM_CAPACITY     (MOTOR_IPC_SHARE_RAM_SIZE)
#define MOTOR_IPC_RT_SLOT_COUNT    (3U)

/**
 * @brief Slot ownership is transferred with an aligned 32-bit atomic operation.
 * A producer writes only FREE slots; a consumer reads only READING slots.
 * READY slots are complete immutable snapshots and may be discarded by the
 * producer when a newer frame arrives.  This is a latest-value mailbox, not
 * a FIFO: executing an old CSP/CSV sample is less safe than dropping it.
 *        ;槽所有权使用对齐的 32 位原子操作转交；生产者只写空闲槽，消费者只读已占有槽。完整旧帧可被新帧替换，此处为最新值邮箱而非 FIFO。
 */
#define MOTOR_IPC_SLOT_FREE         (0U)
#define MOTOR_IPC_SLOT_READY        (1U)
#define MOTOR_IPC_SLOT_READING      (2U)

/**
 * @brief Shared-memory ownership contract.
 *        ;共享内存写入所有权约定。
 * @note Keep this flat layout stable. Each block has one writer except the split health block: Core1 writes raw ADC values and Core0 writes converted/trip values. Call MOTOR_IPC_MEM_BARRIER() before reading a multi-field snapshot; 保持该扁平布局稳定。除健康块外每个块只有一个写入方；健康块中 Core1 写 ADC 原始值，Core0 写换算值和跳闸状态。读取多字段快照前必须调用 MOTOR_IPC_MEM_BARRIER()。
 */

/* Shared-memory units and CiA402 boundary conversion:
 *  - position: MOTOR_IPC_POS_UNITS_PER_REV user units per mechanical revolution
 *  - speed command/feedback in shared memory: mechanical r/s, NOT raw 0x60FF.
 *    core0/ecat/motor_shim.c converts at the EtherCAT boundary in both directions.
 *    ALL profiles (QEI/RS485): 80 raw velocity units/(r/s), coefficient 1/80.
 *    This coefficient is not an inherent property of the encoder or an ESI
 *    velocity exponent; the master and firmware must agree on the units.
 * Position is the more dangerous of the two: it is converted to encoder counts
 * on the way out (the selected encoder counts/rev / this constant) and
 * the feedback is published in these units, so changing one side of the
 * conversion without the other silently rescales every position.
 * ;位置单位继承原参考工程：每机械转 10000 用户单位；当前 1 转 = 1 mm，
 * ;所以 TwinCAT 位置比例 S = 1/10000 = 0.0001 mm/单位。
 * ;共享内存速度为机械 r/s，原始 CiA402 速度单位只在 motor_shim.c 中换算。
 * ;QEI/RS485 统一协议单位 80，来自配套模板的 TwinCAT DS402 内部常数及轴参数：
 * ;139.8101333333 * 60 * Kv / [S * (M + 1)]，Kv=1，M=0xFFFFF，S=0.0001。
 * ;M 是主站单圈子掩码，不是这里的每转位置单位，也不是物理编码器分辨率。
 * ;位置下发、反馈和主站比例必须配套修改，只改其中一侧会静默地重缩放。
 * ;不再保留 QEI 独立系数；旧 QEI 主站配置需核对，实机回归待硬件到位。
 * ;更换机械比例/主站配置时参照 templates/TwinCAT_RS485_SDM_16K/ 参数表。 */
#define MOTOR_IPC_POS_UNITS_PER_REV (10000.0f)

#define MOTOR_IPC_LOOP_SPEED        (0U)
#define MOTOR_IPC_LOOP_POSITION     (1U)
#define MOTOR_IPC_LOOP_BOTH_ON      (2U)
#define MOTOR_IPC_LOOP_BOTH_OFF     (3U)
#define MOTOR_IPC_LOOP_INVALID      (0xFFU)

#define MOTOR_IPC_STATIC_ASSERT(name, condition) \
    typedef char motor_ipc_static_assert_##name[(condition) ? 1 : -1]

#define MOTOR_IPC_MEM_BARRIER() __asm volatile("fence" ::: "memory")

#define MOTOR_RS485_FIRST_BAD_DIAG_ENABLE 1U


/**
 * @brief Core0-to-Core1 command snapshot.
 *        ;Core0 到 Core1 的命令快照。
 */
typedef struct {
    float target_speed[MOTOR_AXIS_CAPACITY];
    float target_position[MOTOR_AXIS_CAPACITY];
    uint32_t target_speed_enable[MOTOR_AXIS_CAPACITY];
    uint32_t target_position_enable[MOTOR_AXIS_CAPACITY];
    uint32_t motor_enable[MOTOR_AXIS_CAPACITY];
    monitor_motor_cfg_t monitor_cfg[MOTOR_AXIS_CAPACITY];
    uint32_t monitor_cfg_sequence[MOTOR_AXIS_CAPACITY];
} motor_ipc_command_t;

/**
 * @brief Compact, deterministic control frame.  It deliberately excludes Monitor
 * PID configuration and verbose diagnostics: it is consumed at 1 kHz from
 * the selected ADC/PWM/SDM FOC ISR for enabled motors.  Position remains int32
 * until Core1 applies it, so the transport itself cannot lose low bits after
 * a long one-direction CSP run.
 *        ;紧凑确定的实时控制帧，不含 Monitor 参数和冗长诊断；公共 FOC 中断按 1 kHz 消费，位置在 Core1 使用前保持 int32，避免长行程精度丢失。
 */
typedef struct {
    float target_speed[MOTOR_AXIS_CAPACITY];
    int32_t target_position[MOTOR_AXIS_CAPACITY];
    uint32_t target_speed_enable[MOTOR_AXIS_CAPACITY];
    uint32_t target_position_enable[MOTOR_AXIS_CAPACITY];
    uint32_t motor_enable[MOTOR_AXIS_CAPACITY];
    uint32_t sequence;
} motor_ipc_rt_command_t;

typedef struct {
    float actual_speed[MOTOR_AXIS_CAPACITY];
    float actual_position[MOTOR_AXIS_CAPACITY];
    uint32_t motor_isr_count[MOTOR_AXIS_CAPACITY];
    uint32_t sequence;
} motor_ipc_rt_feedback_t;

typedef struct {
    volatile uint32_t state;
    volatile motor_ipc_rt_command_t value;
} motor_ipc_rt_command_slot_t;

typedef struct {
    volatile uint32_t state;
    volatile motor_ipc_rt_feedback_t value;
} motor_ipc_rt_feedback_slot_t;

typedef enum {
    MOTOR_IPC_FAULT_NONE = 0U,
    MOTOR_IPC_FAULT_COMMAND_TIMEOUT = 1U,
    MOTOR_IPC_FAULT_CORE1_ADC_STOP = 2U,
    MOTOR_IPC_FAULT_FOC = 3U,
    MOTOR_IPC_FAULT_PROTOCOL = 4U,
    MOTOR_IPC_FAULT_ENCODER_TRANSPORT = 5U,
} motor_ipc_fault_code_t;

enum {
    MOTOR_INIT_PROTECTION = 1U, MOTOR_INIT_SDM_ZERO, MOTOR_INIT_SDM_SYNC,
    MOTOR_INIT_ENCODER_FIRST, MOTOR_INIT_ALIGN_ENABLE, MOTOR_INIT_ALIGN_SDK,
    MOTOR_INIT_ALIGN_VERIFY, MOTOR_INIT_MECHANICAL_ZERO, MOTOR_INIT_ALIGN_PREPOSITION
};

/**
 * @brief Source-only diagnostic switch; never bypasses encoder validation or stops.
 * Append-only shared records let Core0 log and J-Link read without Core1
 * cache ambiguity. Rebuild BOTH cores after changing this layout.
 *        ;源码诊断开关不绕过编码器验证或停机；追加记录供 Core0 日志和调试器读取，修改布局后必须重编双核。
 */

typedef struct {
    uint32_t reason; /**
 * @brief publish last: 0=none, 1=protocol window, 2=delta,
 * 3=DMA-copy race, 4=no accepted frame at timeout,
 * 5=accepted sequence wrapped to zero with a fresh frame
 *        ;最后发布的原因字段：0 无事件，1 协议窗口错误，2 位移异常，3 DMA 拷贝竞争，4 超时前无有效帧，5 收到新帧时序号回卷至零。
 */
    uint32_t cycle, age_ticks, previous, candidate;
    int32_t delta;
    uint32_t limit, rx, ok, left_before, left_after, dst_before, dst_after;
    uint32_t frame_valid, crc_calc, crc_rx;
    uint8_t block[6], frame[6], previous_frame[6];
} motor_rs485_bad_event_t;
typedef struct {
    uint32_t stop_cycle, stop_age_ticks, rx_at_stop, ok_at_stop;
    uint32_t protocol_count, delta_count, race_count;
    motor_rs485_bad_event_t first, episode;
} motor_rs485_bad_diag_t;

/* First-fault record. It persists until the next Core0 boot. ;首故障记录保留到下次 Core0 启动。 */
typedef struct {
    volatile uint32_t latched;
    volatile uint32_t code;
    volatile uint32_t detail;
    volatile uint32_t count;
    volatile uint32_t adc_1ms_tick;
    volatile uint32_t core1_rt_sequence;
    volatile uint32_t core0_cmd_sequence;
    volatile uint32_t core1_cmd_sequence;
    volatile uint32_t feedback_sequence;
    volatile uint32_t foc_fault_mask;
    volatile uint32_t shutdown_reason;
    volatile uint32_t feedback_source, feedback_cycle, pwm_irq, sdm_fault, adc_valid;
    volatile int32_t adc_u_ma, adc_v_ma;
    volatile uint32_t loop_status, encoder_status, analog_status, driver_status;
    volatile uint32_t ecat_app_count, ecat_pdo_count, ecat_app_gap, ecat_pdo_gap;
    volatile uint32_t ecat_state, ecat_sync_flags, cmd_drop_count, cmd_slot_states;
    volatile uint32_t commanded_enable_mask;
    /* IPC snapshot phase: may already be after protective software shutdown. ;IPC 快照可能在软件保护停机后采集。 */
    volatile uint32_t pwm_fault_channels[MOTOR_AXIS_CAPACITY], pwm_force_channels[MOTOR_AXIS_CAPACITY];
    /* Frozen acquisition evidence; matched Core0/Core1 pair required. CPU1 ticks. ;冻结的采集证据，要求双核固件匹配，时间单位为 Core1 时钟周期。 */
    volatile uint32_t sdm_bad_mask, sdm_gap_ticks, sdm_capture_ticks, sdm_check_ticks;
    volatile uint32_t sdm_count[8], sdm_status[8], sdm_read_ticks[8];
    volatile uint32_t previous_isr_ticks, previous_ipc_ticks;
} motor_ipc_fault_snapshot_t;

typedef struct {
    /**
 * @brief Startup ownership and validity handshake.  Core0 is the sole owner of
 * clearing this block.  It writes all fields, then core0_valid and magic
 * last.  Core1 must not touch command fields until these match.
 *        ;Core0 独占清零和初始化共享区，最后发布有效标志与魔数；Core1 仅在握手匹配后读取命令。
 */
    volatile uint32_t protocol_magic;
    volatile uint32_t protocol_version;
    volatile uint32_t boot_epoch;
    volatile uint32_t core0_valid;

    /* Core0 -> Core1: command block. Core1 never writes these fields. ;Core0 写入、Core1 只读的命令区。 */
    volatile float target_speed[MOTOR_AXIS_CAPACITY];
    volatile float target_position[MOTOR_AXIS_CAPACITY];
    volatile uint32_t target_speed_enable[MOTOR_AXIS_CAPACITY];
    volatile uint32_t target_position_enable[MOTOR_AXIS_CAPACITY];
    volatile uint32_t motor_enable[MOTOR_AXIS_CAPACITY];
    /* Ping-pong downlink plus its publish sequence. The legacy command mirror
     * above remains Core0-owned for protection logic; Core1 consumes only
     * cmd[cmd_seq & 1U].
     *
     * cmd_seq is monotonic, not a 0/1 index. Core0 always writes
     * cmd[(cmd_seq + 1U) & 1U] and advances cmd_seq afterwards, so a reader
     * that samples cmd_seq, copies the buffer and re-samples cmd_seq detects
     * every interleaved publish. A 0/1 index cannot do that: two publishes
     * between the two samples would restore the original value and let a torn
     * snapshot through.
     * cmd_seq 为单调序列号而非 0/1 索引。Core0 只写 cmd[(cmd_seq+1)&1] 并随后递增 cmd_seq，读方"取序号→整块拷贝→复核序号"即可发现任何交错发布；0/1 索引做不到这点：两次发布会让索引回到原值，撕裂的快照会被误判为有效。 */
    volatile motor_ipc_command_t cmd[2];
    volatile uint32_t cmd_seq;

    /**
 * @brief Real-time Core0 -> Core1 latest-value mailbox.  The old cmd[] block
 * remains the low-rate Monitor configuration path; motor control never
 * reads it in the foreground any more.
 *        ;Core0 到 Core1 的实时最新值邮箱；旧命令区仅用于低频 Monitor 配置，前台不再从旧区读取实时控制命令。
 */
    volatile motor_ipc_rt_command_slot_t rt_cmd[MOTOR_IPC_RT_SLOT_COUNT];
    volatile uint32_t rt_cmd_publish_sequence;
    volatile uint32_t rt_cmd_drop_count;
    volatile uint32_t rt_cmd_consumed_sequence;

    /**
 * @brief Real-time Core1 -> Core0 feedback mailbox.  EtherCAT actual
 * position/velocity reads this block, so a stalled Core1 foreground loop
 * cannot freeze PDO feedback while the ADC ISR is still alive.
 *        ;Core1 到 Core0 的实时反馈邮箱；EtherCAT 位置和速度读取此区，前台阻塞时 FOC 中断仍可更新 PDO 反馈。
 */
    volatile motor_ipc_rt_feedback_slot_t rt_fb[MOTOR_IPC_RT_SLOT_COUNT];
    volatile uint32_t rt_fb_publish_sequence;
    volatile uint32_t rt_fb_drop_count;
    volatile uint32_t rt_fb_consumed_sequence;

    /* Core1 -> Core0: motor runtime and FOC diagnostic block. ;Core1 发布到 Core0 的电机运行和 FOC 诊断区。 */
    volatile uint32_t motor_mode[MOTOR_AXIS_CAPACITY];       /* 0=none,1=speed,2=position ;模式：0 无，1 速度，2 位置。 */
    volatile uint32_t motor_stall_cycles[MOTOR_AXIS_CAPACITY]; /* consecutive stalled cycles ;连续停滞周期数。 */
    volatile uint32_t motor_enabled_flag[MOTOR_AXIS_CAPACITY]; /* core1 internal enable state ;Core1 内部使能状态。 */

    /**
 * @brief core1 -> core0: FOC subsystem status (FW15+)
 * Status values: 0=init/idle, 1=running/ok, 3=fail
 * See hpm_mcl_loop.h / hpm_mcl_encoder.h / hpm_mcl_analog.h / hpm_mcl_drivers.h
 *        ;Core1 发布 FOC 子系统状态：0 初始化或空闲，1 正常运行，3 失败；具体枚举参见 SDK 的 MCL 头文件。
 */
    volatile uint32_t motor_foc_loop_status[MOTOR_AXIS_CAPACITY];     /* mcl_loop_status_t ;MCL 控制环状态枚举。 */
    volatile uint32_t motor_foc_encoder_status[MOTOR_AXIS_CAPACITY];  /* mcl_encoder_status_t ;MCL 编码器状态枚举。 */
    volatile uint32_t motor_foc_analog_status[MOTOR_AXIS_CAPACITY];   /* mcl_analog_status_t ;MCL 模拟采样状态枚举。 */
    volatile uint32_t motor_foc_drivers_status[MOTOR_AXIS_CAPACITY];  /* mcl_drivers_status_t ;MCL 输出驱动状态枚举。 */
    volatile uint32_t motor_foc_fault_triggered[MOTOR_AXIS_CAPACITY]; /* 1 if detect callback fired ;检测回调触发时置 1。 */
    volatile uint32_t motor_foc_fault_count[MOTOR_AXIS_CAPACITY];     /* detect callback fire count ;检测回调累计触发次数。 */
    /* FOC loop internal state (FW16+) ;FOC 控制环内部状态。 */
    volatile uint32_t motor_loop_enable[MOTOR_AXIS_CAPACITY];   /* loop->enable flag ;控制环 enable 标志。 */
    volatile uint32_t motor_ref_speed_en[MOTOR_AXIS_CAPACITY];  /* ref_speed.enable flag ;速度参考 enable 标志。 */
    volatile float motor_ref_speed_val[MOTOR_AXIS_CAPACITY];    /* ref_speed.value (rad/s) ;参考速度，单位 rad/s。 */
    volatile float motor_exec_iq[MOTOR_AXIS_CAPACITY];          /* exec_ref.iq (q-axis current, A) ;执行参考的 q 轴电流，单位 A。 */
    volatile float motor_exec_speed[MOTOR_AXIS_CAPACITY];       /* exec_ref.speed (rad/s) ;执行参考速度，单位 rad/s。 */
    volatile float motor_spd_pid_int[MOTOR_AXIS_CAPACITY];      /* speed PID integral term ;速度 PID 积分项。 */
    volatile float motor_encoder_theta[MOTOR_AXIS_CAPACITY];    /* electrical angle (rad) ;电角度，单位 rad。 */

    /* FOC ISR execution count and raw encoder (FW18+) ;FOC 中断执行次数和编码器原始数据。 */
    volatile uint32_t motor_isr_count[MOTOR_AXIS_CAPACITY];     /* ADC ISR fire count ;公共控制中断计数，保留 ADC 历史字段名。 */
    volatile int32_t motor_qei_phcnt[MOTOR_AXIS_CAPACITY];      /* raw QEI phase count ;QEI 原始相位计数。 */
    volatile int32_t motor_qei_zcnt[MOTOR_AXIS_CAPACITY];       /* raw QEI revolution count ;QEI 原始圈数计数。 */

    /**
 * @brief HPM Monitor bridge. Core1 publishes status. Monitor configuration is
 * carried by the Core0-to-Core1 cmd ping-pong buffers above.
 *        ;HPM Monitor 桥接区；Core1 发布状态，Core0 通过命令双缓冲传递配置。
 */
    volatile monitor_motor_t monitor_status[MOTOR_AXIS_CAPACITY];
    /* Core1-to-Core0 Monitor feedback ping-pong snapshot. Core1 writes
     * monitor_fb[(monitor_fb_seq + 1U) & 1U] for all four axes and then
     * advances monitor_fb_seq; Core0 readers validate the sequence the same
     * way as cmd_seq. Core1 is the only writer here.
     * Core1 向 monitor_fb[(seq+1)&1] 写全四轴后递增 monitor_fb_seq；Core0 读方按与 cmd_seq 相同的方式校验序号。本块只有 Core1 一个写入方。 */
    volatile monitor_motor_t monitor_fb[2][MOTOR_AXIS_CAPACITY];
    volatile uint32_t monitor_fb_seq;
    volatile uint32_t monitor_cfg_applied_sequence[MOTOR_AXIS_CAPACITY];

    /* Core1 -> Core0: ready state and timing/synchronisation block. ;Core1 发布就绪状态、时序和同步信息。 */
    volatile uint32_t core1_ready;
    /* PWM programmed and forced off: Core0 may now configure FAULT routing. ;PWM 已配置并强制关闭，Core0 可开始配置 FAULT 路由。 */
    volatile uint32_t motor_peripherals_ready;

    /**
 * @brief core1 -> core0: 1-second tick counter, incremented by Core1 FOC ISR
 * every PWM_FREQUENCY (16000) cycles.  Core0 polls this to control
 * print rate (1 print per second).
 *        ;Core1 公共控制中断每秒递增一次，Core0 用于限制日志频率；字段名保留 ADC 历史命名。
 */
    volatile uint32_t adc_1s_tick;

    /**
 * @brief core1 -> core0: 1-millisecond tick counter, incremented every 16
 * control cycles (PWM_FREQUENCY/1000).  Used by core0 to simulate the
 * 1 ms EtherCAT PDO cycle.
 *        ;Core1 每毫秒递增一次，Core0 用于毫秒调度；字段名保留 ADC 历史命名。
 */
    volatile uint32_t adc_1ms_tick;

    /**
 * @brief core1 -> core0: Core1 firmware version encoded as 0xMMNN (e.g. 0x0135 = 1.35).
 * Set by core1 at init, read and printed by core0.
 *        ;Core1 启动时发布 0xMMNN 编码版本，由 Core0 读取并按主、次版本打印。
 */
    volatile uint32_t core1_fw_version;
    volatile uint32_t ocp_stage1_ready;
    volatile uint32_t ocp_ref_mv;
    volatile uint32_t ocp_duty_permille;
    volatile uint32_t ocp_pad_level; /* bit0..11=PE20..31, 1=idle high ;按保护输入配置表排列的 12 个状态位，1 表示空闲高电平；默认对应 PE20～PE31。 */
    volatile uint32_t ocp_gpio_irq_count; /* falling-edge diagnostic events ;下降沿诊断事件。 */
    volatile uint32_t ocp_gpio_irq_mask;  /* accumulated bit0..11=PE20..31 ;按保护输入配置表排列的累计事件位，默认对应 PE20～PE31。 */
    /**
 * @brief First-event capture.  State: 0=waiting, 1=capturing, 2=complete.
 * All times are core1 adc_1ms_tick units.
 *        ;首事件采集状态：0 等待，1 采集中，2 完成；时间单位与 Core1 毫秒计数一致。
 */
    volatile uint32_t ocp_capture_state;
    volatile uint32_t ocp_capture_window_ms;
    volatile uint32_t ocp_capture_start_ms;
    volatile uint32_t ocp_capture_end_ms;
    volatile uint32_t ocp_capture_first_edge_ms;
    volatile uint32_t ocp_capture_last_edge_ms;
    volatile uint32_t ocp_capture_sample_count;
    volatile uint32_t ocp_capture_low_samples[12];
    volatile uint32_t ocp_capture_edge_count[12];
    /**
 * @brief Core0 protection block. bit0..3 map to motor0..3. The PWM IRQ status
 * exposes channel bits: ch0/1=U, ch2/3=V, ch4/5=VBUS.
 *        ;Core0 保护区；轴掩码对应 M0～M3，PWM 通道 0/1、2/3、4/5 分别对应 U、V 和 VBUS 保护路径。
 */
    volatile uint32_t ocp_fault_armed_mask;
    volatile uint32_t ocp_fault_uv_armed_mask;
    volatile uint32_t ocp_fault_vbus_armed_mask;
    volatile uint32_t ocp_fault_latched_mask;
    volatile uint32_t ocp_fault_irq_status[MOTOR_AXIS_CAPACITY];
    volatile uint32_t ocp_vbus_low_seen_mask; /* sampled low since axis enable; bit0..3=motor0..3 ;本次使能以来检测到的低电平，位 0～3 对应 M0～M3。 */
    volatile uint32_t ocp_vbus_low_first_ms[MOTOR_AXIS_CAPACITY];
    volatile uint32_t ocp_vbus_low_count_ms[MOTOR_AXIS_CAPACITY];
    /**
 * @brief GPIO qualification diagnostics.  A phase input is a U or V comparator
 * only; the third axis pin is VBUS and is deliberately excluded while
 * VBUS PWM FAULT remains disabled.
 *        ;GPIO 确认诊断中相输入仅指 U/V 比较器；VBUS 输入单独处理，不并入 U/V 统计。
 */
    volatile uint32_t ocp_uv_low_consecutive_ms[MOTOR_AXIS_CAPACITY];
    volatile uint32_t ocp_uv_low_max_consecutive_ms[MOTOR_AXIS_CAPACITY];
    volatile uint32_t ocp_uv_qualified_mask; /* >= OCP_SW_QUALIFY_MS, diagnostic only ;达到软件确认时间的诊断计数，不单独作为硬件保护依据。 */
    /**
 * @brief Split health block: Core1 writes raw ADC data and increments sequence
 * last; Core0 writes the converted values and trip policy result.
 *        ;Core1 发布原始健康 ADC 数据并最后递增序号；Core0 负责换算值和保护策略。
 */
    volatile uint32_t board_health_valid;
    volatile uint32_t board_health_sequence;
    volatile uint32_t board_vbus_adc_raw;
    volatile uint32_t board_temp_adc_raw;
    volatile uint32_t board_health_sample_ms;
    /* Core0 filtered diagnostics: mV, 0.1 C, and trip bits UV/OV/OT. ;Core0 滤波诊断值：毫伏、0.1 摄氏度以及欠压、过压、过温标志。 */
    volatile uint32_t board_vbus_mv;
    volatile int32_t board_temp_deci_c;
    volatile uint32_t board_health_trip_mask;
    volatile uint32_t board_health_bad_count;

    /**
 * @brief Core1 poll liveness.  Unlike adc_1ms_tick (which is driven from the ADC
 * ISR), these counters advance only when the Core1 foreground poll reaches
 * a complete, coherent command snapshot.
 *        ;Core1 前台活性计数，仅在获得完整一致的命令快照后递增，与中断驱动的毫秒心跳不同。
 */
    volatile uint32_t core1_poll_sequence;
    volatile uint32_t core1_cmd_snapshot_retry_count;
    volatile uint32_t core1_cmd_snapshot_retry_exhausted;
    volatile uint32_t core1_last_consumed_cmd_seq;

    volatile uint32_t core1_rt_sequence;
    volatile uint32_t core1_rt_command_timeout_count;
    volatile motor_ipc_fault_snapshot_t fault;
    /**
 * @brief Core1 publishes its actual build configuration before READY; Core0
 * prints it once on the console without using any RS485 UART on Core1.
 * Append-only: existing command/feedback offsets remain unchanged.
 *        ;Core1 在 READY 前发布实际构建配置，Core0 只打印一次；追加字段不改变已有命令和反馈偏移。
 */
    char motor_config_summary[128];
    /* Diagnostics only; never used to refresh the command watchdog. ;仅用于诊断，不刷新命令看门狗。 */
    volatile uint32_t ecat_app_count, ecat_pdo_count, ecat_state, ecat_sync_flags;
    /* Live startup/enable diagnostics, not command authority. ;启动和使能的只读诊断信息，不具有命令控制权。 */
    volatile uint32_t runtime_alignment_mask, runtime_startup_ready, runtime_shutdown;
    volatile uint32_t runtime_sdm_valid_mask, runtime_sdm_ready_mask;
    volatile uint32_t enable_reject_reason[MOTOR_AXIS_CAPACITY];
    /**
 * @brief Reserved former CSV startup diagnostic space: no runtime producer or
 * logger. Keep layout unchanged for the existing shared-memory ABI.
 *        ;保留旧 CSV 启动诊断空间，正常运行不再写入或打印；保持共享 ABI 布局。
 */
    volatile struct {
        uint32_t sequence, ms, stop, peak_ms, rx, ok, reject, age_us;
        float first, cmd_peak, ref_peak, act_peak, act_end;
    } csv_start[MOTOR_AXIS_CAPACITY];
    /**
 * @brief First error this enable and first error since last ACCEPTED frame.
 * stop_cycle freezes each affected channel until reset; no ISR printf.
 *        ;记录本次使能和最近有效帧后的首个错误；停机周期冻结到复位，中断内不打印。
 */
    volatile motor_rs485_bad_diag_t rs485_bad_diag[MOTOR_AXIS_CAPACITY];
    /**
 * @brief Core1 main publishes FAILURE only, even sequence stable. No UART/ISR
 * formatting. Append-only; rebuild both cores for protocol 10.
 *        ;Core1 前台仅发布失败，偶数序号表示稳定；不在串口或中断内格式化，布局追加后需重编双核。
 */
    volatile struct {
        uint32_t sequence, axis, stage, reason, status, quality, probe_phase;
        uint32_t frames_before, frames_after;
        float response, return_error, tail_delta, peak_current;
    } init_failure;
    /**
 * @brief Core1 writes first failure per axis, reason published last. Never
 * cleared by Disable/FaultReset or reconnect; requires initialization.
 * Core0 logs each axis once and reports only that axis as CiA402 FAULT.
 *        ;Core1 按轴记录首个失败并最后发布原因；Disable、FaultReset 和重连不会清除，需重新初始化，Core0 只报告对应轴故障。
 */
    volatile uint32_t axis_fault_mask;
    volatile struct {
        uint32_t stage, status, cycle, pwm_irq;
        uint32_t reason;
    } axis_fault[MOTOR_AXIS_CAPACITY];
} motor_ipc_shared_t;

/**
 * @brief C99-compatible shared-memory layout checks.
 *        ;兼容 C99 的共享内存布局检查。
 * @note The block starts at SHARE_RAM origin and must fit its full window.
 *       共享结构体从 SHARE_RAM 起始地址开始，大小不得超过完整共享窗口。
 */
MOTOR_IPC_STATIC_ASSERT(base_offset, offsetof(motor_ipc_shared_t, protocol_magic) == 0U);
MOTOR_IPC_STATIC_ASSERT(capacity, sizeof(motor_ipc_shared_t) <= MOTOR_IPC_SHM_CAPACITY);
MOTOR_IPC_STATIC_ASSERT(share_ram_origin,
                        MOTOR_IPC_SHM_BASE == (MOTOR_IPC_SHARE_RAM_BASE));
MOTOR_IPC_STATIC_ASSERT(share_ram_fit,
                        (MOTOR_IPC_SHM_BASE + MOTOR_IPC_SHM_CAPACITY) <=
                        (MOTOR_IPC_SHARE_RAM_BASE + MOTOR_IPC_SHARE_RAM_SIZE));



/**
 * @brief Full compiler and RISC-V memory fence.
 *        ;编译器和 RISC-V 内核的完整内存屏障。
 */


static inline motor_ipc_shared_t *motor_ipc_shm_get(void)
{
    return (motor_ipc_shared_t *)MOTOR_IPC_SHM_BASE;
}

/**
 * @brief Core0 shared-memory API.
 *        ;Core0 共享内存接口。
 */
/**
 * @brief Clear and publish the Core0 shared-memory protocol.
 *        ;清零并发布 Core0 共享内存协议。
 */
void motor_ipc_shm_init(void);
/**
 * @brief Wait until Core1 publishes its ready marker.
 *        ;等待 Core1 发布就绪标志。
 */
void motor_ipc_shm_wait_for_ready(void);
/**
 * @brief Stage one axis speed command in r/s.
 *        ;暂存单轴速度命令，单位 r/s。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 * @param [in] speed Speed command in r/s. ;速度指令，单位 r/s。
 */
void motor_ipc_shm_set_speed(uint8_t motor_id, float speed);
/**
 * @brief Stage one axis position command.
 *        ;暂存单轴位置命令。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 * @param [in] position Position command in CiA402 user units, i.e.
 *                      MOTOR_IPC_POS_UNITS_PER_REV units per mechanical
 *                      revolution - NOT encoder counts.  Core1 converts it to
 *                      counts (and then to radians) using
 *                      BLDC_FOC_ENCODER_COUNTS_PER_REV /
 *                      MOTOR_IPC_POS_UNITS_PER_REV.  The feedback published in
 *                      monitor_fb[].actual_position is in these same units, so
 *                      the two are directly comparable.
 *                      ;位置指令，单位 CiA402 用户单位（每机械转
 *                      MOTOR_IPC_POS_UNITS_PER_REV 个单位），不是编码器计数。Core1 用
 *                      BLDC_FOC_ENCODER_COUNTS_PER_REV /
 *                      MOTOR_IPC_POS_UNITS_PER_REV 换算成计数（再换算成弧度）。
 *                      monitor_fb[].actual_position 用的是同一套单位，两者可直接比较。
 */
void motor_ipc_shm_set_position(uint8_t motor_id, int32_t position);
/**
 * @brief Stage the speed-loop enable state of one axis.
 *        ;暂存单轴速度环使能状态。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 * @param [in] enable True to enable the speed loop. ;为 true 时使能速度环。
 */
void motor_ipc_shm_set_speed_enable(uint8_t motor_id, bool enable);
/**
 * @brief Stage the position-loop enable state of one axis.
 *        ;暂存单轴位置环使能状态。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 * @param [in] enable True to enable the position loop. ;为 true 时使能位置环。
 */
void motor_ipc_shm_set_position_enable(uint8_t motor_id, bool enable);
/**
 * @brief Atomically select the closed loop of one axis (speed or position).
 *        ;原子地选择单轴闭环（速度环 / 位置环）。
 *
 * The speed/position enable flags are a mutually exclusive PAIR.  Staging them
 * with two separate calls is not atomic, so an EtherCAT-ISR writer and a Core0
 * main-loop writer can interleave and publish a torn pair: both loops disabled
 * (the axis freezes while the master keeps ramping its target) or both enabled
 * (core1 runs the wrong loop, i.e. reversed / negative motion).  Use this
 * function whenever the loop of a live axis is switched.
 * ;速度/位置使能是一对互斥标志，分两次写不是原子的：EtherCAT 中断侧的写入方与
 * ;Core0 主循环侧的写入方可能交错，发布出"两个都关"（轴停死、主站目标继续涨）
 * ;或"两个都开"（跑错环，出现反向/负速度）的撕裂状态。切换在线轴闭环时必须用
 * ;本函数。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 * @param [in] position_mode True selects the position loop. ;true 选择位置环。
 */
void motor_ipc_shm_set_loop_mode(uint8_t motor_id, bool position_mode);
/**
 * @brief Atomically clear both loops of one axis (the disabled state).
 *        ;原子地清掉单轴的两个闭环（即关闭状态）。
 *
 * The counterpart of motor_ipc_shm_set_loop_mode() for motor_disable(): the
 * pair must be cleared as one critical section, because the disable call comes
 * from the Core0 main loop while the set_* helpers run in the EtherCAT ISR.
 * ;与 motor_ipc_shm_set_loop_mode() 相对应，供 motor_disable() 使用：这一对必须
 * 在同一个临界区内清零，因为关闭调用来自 Core0 主循环，而 set_* 辅助函数运行于
 * EtherCAT 中断。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 */
void motor_ipc_shm_set_loop_disabled(uint8_t motor_id);
/* Values returned by motor_ipc_shm_get_loop_mode().  BOTH_ON / BOTH_OFF are the
 * torn states of the mutually exclusive pair and are never a legitimate
 * selection; they mean two writers disagreed (or one writer was interrupted).
 * ;motor_ipc_shm_get_loop_mode() 的返回值。BOTH_ON / BOTH_OFF 是互斥对撕裂后的
 * ;状态，永远不是合法的选择结果，意味着两个写入方不一致（或某次写入被打断）。 */


/**
 * @brief Read back the closed loop actually published for one axis.
 *        ;读回单轴实际发布的闭环选择。
 *
 * Read inside the same critical section the writers use, so the result is a
 * consistent snapshot of the pair rather than two separately-torn flags.  This
 * is what the diagnostics use to catch a torn or contested selection.
 * ;在与写入方相同的临界区内读取，得到的是一对标志的一致快照，而不是两次可能被
 * ;撕裂的独立读取。诊断代码用它来发现撕裂或被争抢的闭环选择。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 * @return MOTOR_IPC_LOOP_* value. ;MOTOR_IPC_LOOP_* 之一。
 */
uint8_t motor_ipc_shm_get_loop_mode(uint8_t motor_id);
/**
 * @brief Stage the motor enable state of one axis.
 *        ;暂存单轴电机使能状态。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 * @param [in] enable True to enable PWM output. ;为 true 时允许 PWM 输出。
 */
void motor_ipc_shm_set_motor_enable(uint8_t motor_id, bool enable);
/**
 * @brief Stage one axis HPM Monitor PID configuration.
 *        ;暂存单轴 HPM Monitor PID 配置。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 * @param [in] cfg PID configuration snapshot. ;PID 配置快照。
 */
void motor_ipc_shm_set_monitor_cfg(uint8_t motor_id, const monitor_motor_cfg_t *cfg);
/**
 * @brief Publish the complete staged command image.
 *        ;发布完整的暂存命令镜像。
 */
void motor_ipc_shm_publish_commands(void);
/**
 * @brief Publish only low-rate Monitor configuration; does not refresh the real-time
 * PDO command heartbeat.
 *        ;仅发布低频 Monitor 配置，不刷新实时 PDO 命令心跳。
 */
void motor_ipc_shm_publish_monitor_config(void);

/**
 * @brief Consume the compact command mailbox and publish compact feedback.
 *        Called only at the 1 ms phase of Core1's shared FOC ISR.
 *        ;消费紧凑命令邮箱并发布反馈，只在 Core1 公共 FOC 中断的毫秒相位调用。
 */
void motor_ipc_shm_rt_tick_isr(void);
/* SH60: 1 kHz feedback, staggered from the unchanged 1 kHz command/watchdog. ;RS485 的 1 kHz 反馈与命令、看门狗相位错开。 */
void motor_ipc_shm_rt_feedback_isr(void);

/**
 * @brief Retrieve a newly latched first-fault record once on Core0.
 * @return true when a previously unseen fault was copied to @p out.
 *        ;Core0 每次获取一个新锁存的首故障；成功复制到 out 时返回 true。
 */
bool motor_ipc_shm_fault_take(motor_ipc_fault_snapshot_t *out);

/**
 * @brief Get measured axis speed in r/s.
 *        ;获取轴实测速度，单位 r/s。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 * @return Measured speed in r/s. ;实测速度，单位 r/s。
 */
float motor_ipc_shm_get_speed(uint8_t motor_id);
/**
 * @brief Get measured axis position.
 *        ;获取轴实测位置。
 *
 * @param [in] motor_id Target axis index. ;目标轴索引。
 * @return Measured position in encoder counts. ;实测位置，单位编码器计数。
 */
float motor_ipc_shm_get_position(uint8_t motor_id);

/**
 * @brief Core1 shared-memory API.
 *        ;Core1 共享内存接口。
 */
/**
 * @brief Initialize Core1-owned shared-memory state.
 *        ;初始化 Core1 所有的共享内存状态。
 */
void motor_ipc_shm_core1_init(void);
/**
 * @brief Publish that Core1 motor initialization is complete.
 *        ;发布 Core1 电机初始化完成状态。
 */
void motor_ipc_shm_signal_ready(void);
/**
 * @brief Consume Core0 commands and publish Core1 feedback.
 *        ;消费 Core0 命令并发布 Core1 反馈。
 */
void motor_ipc_shm_poll(void);
/**
 * @brief Check whether Core0 has published a valid protocol block.
 *        ;检查 Core0 是否已发布有效协议块。
 *
 * @return True when the Core0 protocol block is valid. ;Core0 协议块有效时返回 true。
 */
bool motor_ipc_shm_is_core0_valid(void);
/**
 * @brief Set by Core1 ADC ISR once per 1 ms IPC period.
 *        ;由 Core1 ADC ISR 每 1 ms 置位一次。
 */
extern volatile uint8_t g_motor_ipc_cycle_flag;

#ifdef __cplusplus
}
#endif

#endif /* MOTOR_IPC_SHM_H */
