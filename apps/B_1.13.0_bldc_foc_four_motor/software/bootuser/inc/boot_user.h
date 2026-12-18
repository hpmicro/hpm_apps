/*
 * Copyright (c) 2024 HPMicro
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef __BOOT_USER_H
#define __BOOT_USER_H

#include <stdbool.h>

/**
 * @brief Check the on-board user button at power-on.
 * @return true if the button is held (force upgrade/recovery mode).
 *        ;检查上电时板载用户按键；按住时返回 true，强制进入升级或恢复模式。
 */
bool bootuser_check_pbutn_bootmode(void);

/**
 * @brief Select the firmware bank to run.
 * @param pbutn_enable allow the user button to force recovery mode
 * @return HPM_APP1 / HPM_APP2 index, or -1 if no valid app is found.
 *        ;选择运行固件分区；允许按键强制恢复时设置 pbutn_enable，返回 APP1、APP2 或无有效应用时的 -1。
 */
int bootuser_check_jump_app(bool pbutn_enable);

#endif /* __BOOT_USER_H */


