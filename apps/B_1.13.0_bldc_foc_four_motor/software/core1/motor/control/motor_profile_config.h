#ifndef MOTOR_PROFILE_CONFIG_H
#define MOTOR_PROFILE_CONFIG_H

/**
 * @brief No SDK includes: real-time translation units need the profile before SDK
 * inline definitions are parsed, even in the SES Debug (-O0) configuration.
 *        ;不包含 SDK 头文件，确保实时编译单元在解析 SDK 内联定义前取得电机档位，兼容 SES Debug。
 */
#include "motor_profile_select.h"
#endif
