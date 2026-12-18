#ifndef CORE0_DEBUG_CONFIG_H
#define CORE0_DEBUG_CONFIG_H

/**
 * @brief Enable OCP diagnostic logs without changing safety behavior.
 *        ;使能 OCP 诊断日志，不改变保护行为。
 */
#define CORE0_LOG_OCP_DIAGNOSTICS 0


/**
 * @brief Bench self-test: run all four axes at a fixed speed after start-up.
 *        ;台架自检：启动完成后四轴以固定转速运行。
 * @note Test-only, does not need an EtherCAT master. 1 = Core0 commands the
 *       four axes to 5.0 once, immediately after
 *       initialisation, using the same shared-memory fields an EtherCAT master
 *       writes in CSV mode; Core1 then re-applies that image every 1 ms.
 *       0 = normal EtherCAT control.  Set it back to 0 (or delete the bench
 *       block in core0/ecat/ecat_foe.c) when the bench test is finished.
 *       仅用于测试，无需 EtherCAT 主站。1 = Core0 在初始化完成后一次性把四轴指令
 *       设为 5.0，所用共享内存字段与主站 CSV 模式相同，由
 *       Core1 每 1 ms 复现；0 = 正常 EtherCAT 控制。测试完成后改回 0（或删除
 *       core0/ecat/ecat_foe.c 中的 bench 段落）。
 */

/**
 * @brief Test-only exclusive command source: J-Link trigger, no auto-run on boot.
 * 0 restores normal EtherCAT. No CMake/SES regeneration is required.
 *        ;测试专用独占命令源，仅由调试器触发，不在上电自动运动；0 恢复正常 EtherCAT 命令源。
 */
/**
 * @brief ADC board short-test variant: explicit axis mask, CSV, simultaneous start.
 * Triggered by J-Link only; no motor run is started automatically at boot.
 *        ;ADC 短测配置，显式轴掩码、CSV 和同时启动，仅由调试器触发。
 */

/**
 * @brief Bench self-test speed in mechanical revolutions per second.
 *        ;台架自检转速，单位 r/s（机械转每秒）。
 * @note Use 1.0f while the mechanical assembly is not proven yet; the active
 *       motor profile allows up to BLDC_FOC_MOTOR_MAX_RPM (3500 rpm).
 *       机械装配尚未验证时先用 1.0f；当前电机配置上限为 3500 rpm。
 */

#endif /* CORE0_DEBUG_CONFIG_H */
