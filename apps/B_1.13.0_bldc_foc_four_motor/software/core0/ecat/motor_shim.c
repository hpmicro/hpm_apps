/*
 * Copyright (c) 2024 HPMicro
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Motor shim layer - bridges CIA402 (bldc_foc.h interface) to shared-memory
 * motor control on core1. Supports up to 4 motors independently.
 */

#include "motor_shim.h"
#include "motor_ipc_shm.h"
#include "diag_log.h"
#include <stdio.h>

/* CiA402 velocity units are a master/drive contract, not an encoder property.
 * ;速度单位是主站与固件的协议约定，不由 QEI/RS485、DMA 或采样频率决定。
 *
 * Origin of 80 in the supplied TwinCAT template (verified on 3.1.4610.0):
 *   DS402/MDP742 drive type = 16, DS402/MDP513 encoder type = 19.
 *   S  = Encoder Scaling Factor Numerator / Denominator = 0.0001 / 1.
 *   M  = Encoder Sub Mask = Inc.RefSoftSyncMask = 0xFFFFF (NOT MaxCount).
 *   Kv = Drive Output Scaling Factor (Velocity) = Analog.VeloScale = 1.
 *   raw velocity units/(mm/s) = 139.8101333333 * 60 * Kv / (S * (M + 1))
 *                            = 139.8101333333 * 60 / (0.0001 * 1048576)
 *                            ~= 80.
 * ;139.8101333333 与 60 来自本机 TwinCAT DS402 速度路径的内部换算；
 * ;S、M、Kv 是 NC 轴参数，已在配套模板中显式保存。M 为主站参数，
 * ;不是实际 RS485 编码器的分辨率，也不是总位置掩码 0xFFFFFFFF。
 * ;当前 1 mm = 1 机械转，因此约定 80 原始单位/(r/s)，即 1 单位 =
 * ;0.0125 r/s；5 r/s 对应约 400。位置另约定为 10000 单位/转。
 *
 * ;上述常数/公式不是 CiA402 对所有主站的统一规定。更换驱动类型、
 * ;位置比例、机械比例、子掩码或速度输出比例后，必须重新匹配协议单位。
 * ;Reference Velocity 不参与当前 DS402 速度缩放；ESI/DC 周期倍率、
 * ;NC 周期及编码器 2/4/8/16 kHz 读取频率不是这里 80 的来源。
 * ;收到 0x60FF 乘下方系数得到机械 r/s，发布 0x606C 除以同一系数；
 * ;必须双向一致。CSV 的主站位置补偿会改变命令，不能只看稳态转速。
 *
 * ;配套工程/参数表：templates/TwinCAT_RS485_SDM_16K/。
 * ;详细定位：doc/CSV速度单位80来源与客户配置说明_2026-10-12.md。
 * ;只通过源码宏覆盖，不需要修改 CMake 或重新生成 SEGGER 工程。
 */
/* One protocol scale for ALL motor/encoder profiles.
 * ;QEI、RS485 及后续编码器统一使用同一 EtherCAT 速度单位；
 * ;不得按 BLDC_FOC_MOTOR_PROFILE 选择不同系数。QEI 实机待回归验证。
 * ;SDK 虚拟位置模型：IncFactor = 0.0010922 * cycle_us，每转 10000 单位，
 * ;故 0.0010922 * 1000000 / 10000 = 0.10922 r/s/原始单位。
 * ;这仅解释历史 SDK 系数，本工程不再使用该系数。旧 QEI 主站配置需
 * ;同步核对/更新为配套模板的协议单位，不能假定旧配置仍兼容。 */
#ifndef MOTOR_CIA402_VELOCITY_UNITS_PER_RPS
#define MOTOR_CIA402_VELOCITY_UNITS_PER_RPS (80.0f)
#endif
#define CIA402_SPEED_COEFFICIENT (1.0f / MOTOR_CIA402_VELOCITY_UNITS_PER_RPS)

/* ---- INT32 narrowing -----------------------------------------------------
 * Both helpers answer the same question - "narrow this float into the INT32 the
 * CiA402 objects carry" - but a plain cast is undefined behaviour once the
 * value leaves the INT32 range, and the correct explicit narrowing depends on
 * what the value *means*.  The two cases are therefore kept apart instead of
 * sharing one policy.
 * ;两个辅助函数回答同一个问题——"把这个 float 收窄成 CiA402 对象所用的 INT32"——
 * ;但一旦超出 INT32 范围，直接强转即为未定义行为，而正确的显式收窄方式取决于这个值的
 * ;含义，因此两种情况分开处理，而不共用一种策略。
 *
 * VELOCITY - motor_shim_sat_i32(): speed is bounded by the drive's own limits,
 * so a value outside INT32 means the signal is broken and clamping is the
 * honest answer.
 * ;速度——motor_shim_sat_i32()：速度受驱动器自身限幅约束，超出 INT32 说明信号坏了，
 * ;钳位才是诚实的答案。
 *
 * POSITION - motor_shim_wrap_i32(): the multi-turn accumulator grows without
 * bound by design, so leaving the INT32 range is NORMAL and must never become a
 * clamp.  That is the fix for the frozen-axis failure; see the wrap function.
 * ;位置——motor_shim_wrap_i32()：多圈累加器按设计无限增长，超出 INT32 属正常现象，
 * ;绝不能变成钳位。这正是"轴停死"故障的修复，详见回绕函数处的说明。
 * ------------------------------------------------------------------------ */
static int32_t motor_shim_sat_i32(float v)
{
    /* NaN is answered first, and explicitly.  Every comparison below is false
     * for a NaN, so without this the function falls through to the cast - and
     * converting a NaN to an integer is undefined behaviour: RISC-V saturates
     * it to INT32_MAX.  That is a very large *positive position* to everything
     * downstream, including the CiA402 software-limit check, which then reads
     * "past the upper limit" from an encoder that merely failed to produce a
     * number.  Reporting 0 instead keeps a failed measurement from being
     * mistaken for a position, and the implausible-position diagnostic in the
     * CiA402 application names the axis that produced it.
     * ;先显式处理 NaN：下方所有比较对 NaN 均为假，不拦就会落到强转，而把 NaN 转成整数是
     * ;未定义行为——RISC-V 会把它饱和成 INT32_MAX。对下游而言那是一个很大的正向位置，
     * ;其中包括 CiA402 软件限位判断，于是"只是没给出数"的编码器会被读成"已越过上限"。
     * ;改报 0，使失败的测量不会被误当成位置；具体是哪根轴由 CiA402 应用侧的位置可信性
     * ;诊断点名。 */
    if (!(v == v)) {
        return 0;
    }

    if (v >= 2147483647.0f) {
        return (int32_t)2147483647L;
    }
    if (v <= -2147483648.0f) {
        return (int32_t)(-2147483647L - 1L);
    }
    return (int32_t)v;
}

/* ---- Position feedback: wrap, never clamp --------------------------------
 * The multi-turn accumulator on core1 is an int64 and is meant to grow for as
 * long as the axis turns.  0x6064 (and the input-mapped copy of it) is INT32,
 * so under this firmware's 10000 user units/rev the value MUST leave the INT32
 * range after 214748 revolutions.  Clamping there - which is what this used to
 * do - produces a one-way latch with a very recognisable signature:
 *
 *   - 0x6064 freezes at exactly +214748.3647 units (= INT32_MAX / 10000) and
 *     stops responding, so the master sees an axis that has stopped;
 *   - the master's position error then grows without bound, and a CSP master
 *     corrects it with full velocity in the opposite direction - which is how
 *     "the axis stood still" becomes "the axis ran backwards at -10 r/s";
 *   - the master's own arithmetic is INT32 too, so its 0x607A target overflows
 *     as well (measured on the bench at -2146479653): the master wraps, the
 *     slave clamps, and the two disagree by roughly 2^31 units.
 *
 * Wrapping in two's complement is what the object is for, and - the part that
 * matters here - it puts the slave back in agreement with the master: both
 * sides wrap at the same magnitude in the same units, so the constant offset
 * between target and actual survives the wrap and the following error does not
 * jump.
 *
 * A plain cast is NOT the fix: on RISC-V fcvt.w.s SATURATES, so converting an
 * out-of-range float yields INT32_MAX - precisely the clamp being removed.  The
 * modulo has to be explicit, which is what this function does.
 *
 * ;位置反馈：回绕，绝不钳位。
 * ;Core1 的多圈累加器是 int64，按设计会随轴一直转动而增长；而 0x6064（以及它的输入映射
 * ;副本）是 INT32，故在本固件 10000 用户单位/转下，转过 214748 转后该值*必然*离开 INT32
 * ;范围。在此处钳位——也就是本代码原先的做法——会形成单向锁存，症状极为典型：
 * ;  - 0x6064 冻在 +214748.3647 单位（= INT32_MAX / 10000）不再变化，主站看到"轴停了"；
 * ;  - 随后主站位置误差无界增长，CSP 主站以满速反向纠正——"轴不动"就此变成"-10 转/s 倒转"；
 * ;  - 主站自己的算术同样是 INT32，它的 0x607A 目标也溢出（现场实测 -2146479653）：主站回绕、
 * ;    从站钳位，两者相差约 2^31 单位。
 * ;二补码回绕正是该对象本来的语义，而关键在于它让从站重新与主站一致：两侧以同一量级、同一
 * ;单位回绕，因此目标与实际之间那个恒定偏移跨过回绕点后保持不变，跟随误差不会跳变。
 * ;注意直接强转不是修复：RISC-V 的 fcvt.w.s 是饱和指令，把越界 float 强转得到的正是要消除的
 * ;INT32_MAX。取模必须显式写出，这就是本函数做的事。
 *
 * Set MOTOR_SHIM_POSITION_WRAP to 0 to go back to clamping.  That is only
 * useful if the master turns out NOT to wrap its own position objects: the
 * slave then has to match the master's behaviour either way, and clamping at
 * least keeps the fault visible in 0x6064.
 * ;把 MOTOR_SHIM_POSITION_WRAP 置 0 可退回钳位。只有当主站自身的位置对象并不回绕时才
 * ;有用：那种情况下从站无论如何都要与主站一致，而钳位至少让故障在 0x6064 上可见。
 * ------------------------------------------------------------------------ */
#ifndef MOTOR_SHIM_POSITION_WRAP
#define MOTOR_SHIM_POSITION_WRAP        (1)
#endif

/* Report, once per axis, the moment the feedback leaves the INT32 range.
 *
 * This is intended behaviour, not a fault, so it must not become recurring
 * noise: one line per axis per boot.  What it buys is visibility for the exact
 * event that used to freeze the axes - nothing else in the system shows it, and
 * 0x6064 just changes sign.
 * ;每轴上报一次反馈离开 INT32 范围的时刻。这是预期行为而非故障，因此不能变成反复出现的
 * ;噪声：每轴每次上电只一行。它换来的是那个曾经让轴停死的事件第一次发生时可见——系统里
 * ;其它任何地方都看不到它，0x6064 也只是换个符号。
 *
 * The decision is made on the RAW float, not on the INT32 result: it has to fire
 * on the edge into the out-of-range band, and because the accumulator keeps
 * growing that crossing happens exactly once per axis.
 * ;判据取自原始 float 而非 INT32 结果：必须在"进入越界带"的边沿触发；由于累加器持续增长，
 * ;该跨越每轴只发生一次。
 *
 * motor_shim.c runs inside the EtherCAT ISR, so this must NOT printf() - it
 * hands the line to the deferred queue and MainLoop() prints it.  Set
 * MOTOR_SHIM_LOG_POSWRAP to 0 for a strictly anomaly-only soak test.
 * ;motor_shim.c 运行于 EtherCAT 中断内，因此绝不能 printf()：只把该行交给延迟队列，由
 * ;MainLoop() 打印。严格"仅异常"拷机可把 MOTOR_SHIM_LOG_POSWRAP 置 0。
 */
#ifndef MOTOR_SHIM_LOG_POSWRAP
#define MOTOR_SHIM_LOG_POSWRAP          (1)
#endif

#if MOTOR_SHIM_LOG_POSWRAP
static bool s_pos_out_of_range[MOTOR_SHIM_MAX_MOTORS];
#endif

static void motor_shim_note_pos_wrap(uint8_t motor_id, float raw)
{
#if MOTOR_SHIM_LOG_POSWRAP
    bool out = (raw >= 2147483648.0f) || (raw < -2147483648.0f);

    if (out && !s_pos_out_of_range[motor_id]) {
        /* No %f: diag_log_printf() goes through vsnprintf, and whether float
         * formatting is linked in depends on the newlib-nano options.  The
         * direction is what matters and it formats safely.
         * ;不用 %f：diag_log_printf() 走 vsnprintf，而 float 格式化是否被链接进来取决于
         * ;newlib-nano 选项。这里真正有意义的是方向，它格式化是安全的。 */
        diag_log_printf("[ECAT-POSWRAP] axis=%u feedback left INT32 range dir=%d;"
                        " wrapping\r\n",
                        (unsigned)motor_id, (raw >= 0.0f) ? 1 : -1);
    }
    s_pos_out_of_range[motor_id] = out;
#else
    (void)motor_id;
    (void)raw;
#endif
}

/* Two's-complement wrap of a float position into the INT32 the CiA402 objects
 * carry.  See the block comment above for why this is not a clamp. */
#if MOTOR_SHIM_POSITION_WRAP
static int32_t motor_shim_wrap_i32(float v)
{
    double d;

    if (!(v == v)) {
        return 0;                       /* NaN: a broken measurement, not a position */
    }

    d = (double)v;

    /* 2^53 is where double stops representing consecutive integers, so the fold
     * below would no longer be exact beyond it; nothing legitimate comes close
     * (2^53 user units is 9.0e11 revolutions) and +-Inf lands here too.  Both
     * are broken measurements and are reported as 0, exactly like NaN.
     * ;2^53 是 double 无法再精确表示连续整数的位置，超过它下方的折返运算不再精确；没有
     * ;任何合法位置会接近（2^53 用户单位 = 9.0e11 转），±Inf 也落在这里。两者都是坏测量，
     * ;与 NaN 一样报 0。 */
    if (!(d > -9007199254740992.0) || !(d < 9007199254740992.0)) {
        return 0;
    }

    /* In range is the common case and must stay bit-identical to the cast this
     * replaced. ;范围内是常见情况，必须与此前那条强转逐位一致。 */
    if ((d >= -2147483648.0) && (d <= 2147483647.0)) {
        return (int32_t)d;
    }

    /* Fold back into range by subtracting whole multiples of 2^32.  The
     * quotient is forced non-negative on both sides so that int64 truncation
     * toward zero is the floor the fold needs - no libm, and no rounding mode
     * to reason about.
     * ;用减去 2^32 整数倍的方式折回范围。两侧都先把商变成非负，使 int64 的"向零截断"正好
     * ;就是我们需要的 floor——不引入 libm，也无需考虑舍入模式。 */
    if (d >= 0.0) {
        d -= 4294967296.0 * (double)(int64_t)(d * (1.0 / 4294967296.0));
    } else {
        d += 4294967296.0 * ((double)(int64_t)(-d * (1.0 / 4294967296.0)) + 1.0);
    }

    if (d >= 2147483648.0) {
        d -= 4294967296.0;
    }
    return (int32_t)d;
}
#endif /* MOTOR_SHIM_POSITION_WRAP */


motor_shim_state_t g_motor_state[MOTOR_SHIM_MAX_MOTORS];

volatile uint32_t g_motor_speed_set_count = 0;
volatile uint32_t g_motor_position_set_count = 0;

/* --- Closed-loop selection diagnostics -----------------------------------
 * The speed/position enable pair had two writers in the same configuration:
 * the init functions reached from APPL_OutputMapping, and the set functions
 * reached from CiA402_DummyMotionControl - both of them inside the EtherCAT
 * ISR, but at different points of it, and neither atomic.  The two sides
 * disagreeing, or the pair being torn, is exactly what used to freeze one axis
 * while driving another backwards, so it is worth catching explicitly.  The
 * writers are now atomic (motor_ipc_shm_set_loop_mode) and the per-cycle init
 * call is edge-triggered, so this only fires if something else breaks them.
 * ;闭环选择诊断。速度/位置使能对在同一配置里曾有两个写入方：APPL_OutputMapping 到达的
 * ;init 函数，以及 CiA402_DummyMotionControl 到达的 set 函数——两者都在 EtherCAT 中断内，
 * ;但在中断的不同位置，且都不是原子的。两侧不一致、或这一对被撕裂，正是过去"一根轴停死、
 * ;另一根轴倒转"的成因，值得显式抓出来。现在写入方已是原子的
 * ;（motor_ipc_shm_set_loop_mode），且每周期一次的 init 调用改为边沿触发，所以这里只会在
 * ;别的环节出问题时才触发。
 *
 * printf must never be used on the ISR side - it blocks on the UART and would
 * wreck the PDO timing.  Note that in the synchronous configurations the set
 * functions are ISR-side too (the shim's callers run inside PDI_Isr), so the
 * report is not printed here either: it goes through diag_log, which only
 * queues the line, and MainLoop() prints it.  Nothing at all is produced while
 * the two sides agree.
 * ;中断侧绝不能 printf（会在 UART 上阻塞、破坏 PDO 时序）。注意在同步配置下 set 函数
 * ;也在中断侧（本层的调用方运行于 PDI_Isr 内），所以这里也不直接打印：改经 diag_log
 * ;只入队，由 MainLoop() 输出。两侧一致时不产生任何内容。
 *
 * MOTOR_IPC_LOOP_BOTH_OFF is deliberately NOT counted: "both loops off" is also
 * the legitimate state after motor_disable(), and with the pair now written
 * atomically no writer can produce it by accident.  The symptom it would cause
 * (axis frozen) is covered by the CiA402 motion watchdog anyway.
 * ;BOTH_OFF 刻意不计入：它同时也是 motor_disable() 之后的合法状态，而这一对现在
 * ;是原子写入的，没有写入方会误产生它；它导致的症状（轴停死）由 CiA402 运动看门狗
 * ;覆盖。
 * ------------------------------------------------------------------------ */
#define MOTOR_SHIM_LOOP_LOG_MAX     (6U)

typedef struct {
    uint32_t conflicts;     /* selections that disagreed with the caller */
    uint32_t ambiguous;     /* torn pair (both loops on) observed        */
    uint32_t reported;      /* lines already printed for this axis       */
    uint8_t  last_prev;     /* last observed selection                   */
    uint8_t  last_want;     /* what the last caller wanted               */
} motor_shim_loopdiag_t;

static motor_shim_loopdiag_t s_loopdiag[MOTOR_SHIM_MAX_MOTORS];

static const char *motor_shim_loop_name(uint8_t mode)
{
    switch (mode) {
    case MOTOR_IPC_LOOP_SPEED:    return "speed";
    case MOTOR_IPC_LOOP_POSITION: return "position";
    case MOTOR_IPC_LOOP_BOTH_ON:  return "BOTH-ON";
    case MOTOR_IPC_LOOP_BOTH_OFF: return "BOTH-OFF";
    default:                      return "invalid";
    }
}

/* ISR-safe: record only, never print. ;中断安全：只记账，不打印。 */
static void motor_shim_note_loop(uint8_t motor_id, uint8_t prev, bool position_mode)
{
    uint8_t want;
    motor_shim_loopdiag_t *d;

    if (prev == MOTOR_IPC_LOOP_INVALID) {
        return;
    }

    d = &s_loopdiag[motor_id];

    if (prev == MOTOR_IPC_LOOP_BOTH_ON) {
        d->ambiguous++;
        d->last_prev = prev;
        d->last_want = position_mode ? MOTOR_IPC_LOOP_POSITION
                                     : MOTOR_IPC_LOOP_SPEED;
        return;
    }

    if (prev == MOTOR_IPC_LOOP_BOTH_OFF) {
        return;     /* legitimate disabled state, see the note above */
    }

    want = position_mode ? MOTOR_IPC_LOOP_POSITION : MOTOR_IPC_LOOP_SPEED;
    if (prev != want) {
        d->conflicts++;
        d->last_prev = prev;
        d->last_want = want;
    }
}

/* Report the findings.  Called from motor_*_loop_set(), which in a synchronous
 * configuration runs inside the EtherCAT ISR - so this must NOT printf().  It
 * hands the line to the deferred queue instead; MainLoop() prints it.  Nothing
 * is queued while the two sides agree.
 * ;上报发现。本函数由 motor_*_loop_set() 调用，而后者在同步配置下运行于 EtherCAT
 * ;中断内，因此绝不能 printf()；改为把该行交给延迟队列，由 MainLoop() 打印。两侧一致
 * ;时不入队任何内容。 */
static void motor_shim_report_loop(uint8_t motor_id)
{
    motor_shim_loopdiag_t *d = &s_loopdiag[motor_id];
    uint32_t total = d->ambiguous + d->conflicts;

    if ((total == 0U) || (total == d->reported)) {
        return;
    }

    d->reported = total;

    if (d->reported <= MOTOR_SHIM_LOOP_LOG_MAX) {
        diag_log_printf("[ECAT-LOOP] axis=%u loop-selection anomaly torn=%lu "
                        "contested=%lu prev=%s want=%s\r\n",
                        (unsigned)motor_id,
                        (unsigned long)d->ambiguous,
                        (unsigned long)d->conflicts,
                        motor_shim_loop_name(d->last_prev),
                        motor_shim_loop_name(d->last_want));
    }
}

void motor_enable(uint8_t motor_id)
{
    if (motor_id >= MOTOR_SHIM_MAX_MOTORS) return;

    /* Tell core1 that this motor is allowed to run.  The actual FOC loops are
     * initialised by core1 at boot; this flag gates setpoint application. */
    motor_ipc_shm_set_motor_enable(motor_id, true);
    g_motor_state[motor_id].initialized = true;
}

void motor_disable(uint8_t motor_id)
{
    if (motor_id >= MOTOR_SHIM_MAX_MOTORS) return;

    /* HPM_MOD - clear the enable pair and the loop pair as single critical
     * sections.  Writing them one flag at a time could be interleaved by the
     * EtherCAT ISR, which publishes the same flags from motor_*_loop_set(),
     * and a torn pair means "both loops on" (core1 runs the wrong loop) or
     * "both off" (the axis freezes).  motor_disable() also has to actually
     * stick: while APPL_OutputMapping re-selected the loop unconditionally on
     * every PDO cycle, a disable was undone one cycle later.
     * HPM_MOD：把使能对与闭环对各自在一个临界区内清零。逐个写入会被 EtherCAT 中断
     * 插入——中断里的 motor_*_loop_set() 也在发布同一组标志——撕裂后即"两个环都开"
     * （core1 跑错环）或"都关"（轴停死）。同时 motor_disable() 现在真的能生效：过去
     * APPL_OutputMapping 每周期无条件重选闭环，关闭会在一个周期后被撤销。 */
    motor_ipc_shm_set_speed(motor_id, 0.0f);
    motor_ipc_shm_set_loop_disabled(motor_id);
    motor_ipc_shm_set_motor_enable(motor_id, false);
    g_motor_state[motor_id].speed.enable = false;
    g_motor_state[motor_id].position.enable = false;
    g_motor_state[motor_id].initialized = false;
}

void motor_stop(uint8_t motor_id)
{
    motor_disable(motor_id);
}

void motor_speed_loop_init(uint8_t motor_id)
{
    uint8_t prev;

    if (motor_id >= MOTOR_SHIM_MAX_MOTORS) return;

    /* Atomic closed-loop switch.  This function is reached from
     * APPL_OutputMapping (EtherCAT ISR) while motor_*_loop_set() publishes the
     * same mutually exclusive pair from the CiA402 application - two separate
     * stores for the pair could tear.
     * The prev/set pair itself is not atomic; it only feeds the diagnostic, so
     * a concurrent writer can at worst make one diagnostic line stale.
     * ;闭环切换必须原子：本函数来自 APPL_OutputMapping（EtherCAT 中断），而
     * ;motor_*_loop_set() 也从 CiA402 应用发布同一对互斥标志，分两次写会撕裂。prev 的
     * ;读取与随后的写入本身不是原子的，但它只供诊断使用，并发写入方最多让某一行诊断过期。 */
    prev = motor_ipc_shm_get_loop_mode(motor_id);
    motor_ipc_shm_set_loop_mode(motor_id, false);
    motor_shim_note_loop(motor_id, prev, false);

    g_motor_state[motor_id].speed.enable = true;
    g_motor_state[motor_id].position.enable = false;
}

void motor_postion_loop_init(uint8_t motor_id)
{
    uint8_t prev;

    if (motor_id >= MOTOR_SHIM_MAX_MOTORS) return;

    /* Atomic closed-loop switch - see motor_speed_loop_init(). */
    prev = motor_ipc_shm_get_loop_mode(motor_id);
    motor_ipc_shm_set_loop_mode(motor_id, true);
    motor_shim_note_loop(motor_id, prev, true);

    g_motor_state[motor_id].position.enable = true;
    g_motor_state[motor_id].speed.enable = false;
}

void motor_speed_loop_set(uint8_t motor_id, int32_t target_speed)
{
    uint8_t prev;

    if (motor_id >= MOTOR_SHIM_MAX_MOTORS) return;

    /* TwinCAT calls this every PDO cycle when in CSV mode.  Make sure the
     * speed loop is enabled and the position loop is disabled, otherwise
     * core1 never acts on the setpoint.  The pair is switched atomically because
     * the EtherCAT-ISR side (motor_speed_loop_init) writes it too. */
    /* 0x60FF raw units -> mechanical r/s; RS485 template: raw / 80.
     * ;单位换算，不是 PI 增益、限速或加减速滤波。 */
    float speed_rps = (float)target_speed * CIA402_SPEED_COEFFICIENT;

    prev = motor_ipc_shm_get_loop_mode(motor_id);
    motor_ipc_shm_set_loop_mode(motor_id, false);
    motor_ipc_shm_set_speed(motor_id, speed_rps);
    motor_shim_note_loop(motor_id, prev, false);
    g_motor_state[motor_id].speed.enable = true;
    g_motor_state[motor_id].speed.value = speed_rps;
    g_motor_state[motor_id].position.enable = false;

    /* Diagnostic counter only, and only ever written from this same context
     * (the CiA402 application), so the non-atomic increment cannot lose an
     * event that anyone observes.
     * ;仅诊断计数，且只由本上下文（CiA402 应用）写入，故非原子自增不会丢掉任何被观察的
     * ;事件。 */
    g_motor_speed_set_count++;

    motor_shim_report_loop(motor_id);
}

void motor_position_loop_set(uint8_t motor_id, int32_t target_position)
{
    uint8_t prev;

    if (motor_id >= MOTOR_SHIM_MAX_MOTORS) return;

    /* TwinCAT calls this every PDO cycle when in CSP mode.  Make sure the
     * position loop is enabled and the speed loop is disabled.  Atomic switch,
     * same reason as motor_speed_loop_set(). */
    prev = motor_ipc_shm_get_loop_mode(motor_id);
    motor_ipc_shm_set_loop_mode(motor_id, true);
    motor_ipc_shm_set_position(motor_id, target_position);
    motor_shim_note_loop(motor_id, prev, true);

    g_motor_state[motor_id].position.enable = true;
    g_motor_state[motor_id].position.value = (float)target_position;
    g_motor_state[motor_id].speed.enable = false;

    /* Diagnostic counter only - see motor_speed_loop_set(). ;仅诊断计数，见上。 */
    g_motor_position_set_count++;

    motor_shim_report_loop(motor_id);
}

int32_t motor_get_actual_speed(uint8_t motor_id)
{
    if (motor_id >= MOTOR_SHIM_MAX_MOTORS) return 0;

    /* Convert internal r/s back to the same units used by 0x60FF.
     * ;0x606C 必须与命令同单位：RS485 模板为机械 r/s * 80；
     * ;对象存在不代表已映射到当前 TxPDO，映射由主站/ESI 配置决定。 */
    return motor_shim_sat_i32(motor_ipc_shm_get_speed(motor_id) / CIA402_SPEED_COEFFICIENT);
}

bool motor_position_feedback_valid(uint8_t motor_id)
{
    if (motor_id >= MOTOR_SHIM_MAX_MOTORS) return false;
    double raw = (double)motor_ipc_shm_get_position(motor_id);
#if MOTOR_SHIM_POSITION_WRAP
    /* Same numeric domain as motor_shim_wrap_i32. Ordered comparisons reject
     * NaN and +/-Inf; a valid signed-PDO wrap is NOT a saturated measurement.
     * 2^53 is a conversion precision guard, not a configured travel limit. */
    return raw > -9007199254740992.0 && raw < 9007199254740992.0;
#else
    /* Legacy non-wrapping conversion must not pass saturated endpoints. */
    return raw > -2147483648.0 && raw < 2147483647.0;
#endif
}

int32_t motor_get_actual_position(uint8_t motor_id)
{
    float raw;

    if (motor_id >= MOTOR_SHIM_MAX_MOTORS) return 0;

    /* Already in CiA402 user units: the shared snapshot is published as
     * theta/2*pi * MOTOR_IPC_POS_UNITS_PER_REV, i.e. 10000 units per
     * revolution, while the setpoint path converts user units -> counts with
     * the selected encoder counts/rev / the same constant.  Both sides
     * therefore agree on 10000 units/rev; do not rescale only one of them.
     * ;已是 CiA402 用户单位：共享快照按 theta/2π * MOTOR_IPC_POS_UNITS_PER_REV 发布，
     * ;即 10000 单位/转；设定值方向用对应编码器每转计数 / 同一常数
     * ;把用户单位换算成计数。两侧因此一致取 10000 单位/转，切勿只改其中一侧。 */
    /* One caveat came with the wrap fix: this float is the transport, and
     * float32 keeps only 24 bits of significand, so near the INT32 limit the
     * feedback is quantised to a few hundred units (about 2% of a revolution).
     * That is inherent to carrying an unbounded position in a float and is
     * unchanged by this fix - it is merely no longer fatal.  Keeping the value
     * in the integer domain from core1 all the way to the object would remove
     * it, and is the follow-up if sub-revolution position accuracy is ever
     * needed beyond ~100k revolutions.
     * ;随回绕修复一并记录一个前提：这里用 float 作为传输媒介，而 float32 只有 24 位有效位，
     * ;因此在接近 INT32 上限时反馈被量化到几百个单位（约 2% 转）。这是"用 float 承载无界
     * ;位置"的固有限制，本次修复不改变它——只是它不再致命。若将来需要在 10 万转以上保持
     * ;亚转级位置精度，后续应改为从 Core1 到对象全程保持整数域。 */
    raw = motor_ipc_shm_get_position(motor_id);
    motor_shim_note_pos_wrap(motor_id, raw);

#if MOTOR_SHIM_POSITION_WRAP
    /* Wrap instead of clamping - see motor_shim_wrap_i32(). ;回绕而非钳位。 */
    return motor_shim_wrap_i32(raw);
#else
    return motor_shim_sat_i32(raw);
#endif
}
