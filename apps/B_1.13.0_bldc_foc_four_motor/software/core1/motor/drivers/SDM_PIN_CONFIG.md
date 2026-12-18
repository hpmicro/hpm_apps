# SDM (Sigma-Delta Modulator) 引脚配置说明

## 概述
本文档描述了4电机SDM电流采样系统的引脚配置和时钟方案。

## 时钟配置方案

### 时钟源
- **定时器**: TIMER1 (GPTMR1) Channel 0
- **时钟频率**: 10 MHz
- **输出方式**: 通过TRGM (Trigger Manager) 路由到GPIO引脚

### 时钟生成原理
1. GPTMR1配置为比较输出模式，产生10MHz方波
2. 通过TRGM模块将GPTMR1的输出信号路由到4个不同的GPIO引脚
3. 每个GPIO引脚为对应的电机SDM传感器提供时钟

## 电机引脚分配

### Motor0 (SDM1 Channel 2,3)
| 信号类型 | 引脚 | SDM通道 | 功能说明 |
|---------|------|---------|----------|
| 时钟输出 | PE0 | - | TRGM P00输出，通过TRGM连接到PB2和PB5 |
| 数据输入 | PB1 | SDM1 CH2 | U相电流采样 |
| 数据输入 | PB4 | SDM1 CH3 | V相电流采样 |
| 时钟输入 | PB2 | SDM1 CH3 | SDM1 CLK3 |
| 时钟输入 | PB5 | SDM1 CH2 | SDM1 CLK2 |

**连接关系**:
- PE0 (TRGM输出) → 外部连接到 PB2 和 PB5
- PB1: SDM1_DATA3 (U相)
- PB4: SDM1_DATA2 (V相)

### Motor1 (SDM1 Channel 0,1)
| 信号类型 | 引脚 | SDM通道 | 功能说明 |
|---------|------|---------|----------|
| 时钟输出 | PE2 | - | TRGM P02输出，通过TRGM连接到PB7和PB9 |
| 数据输入 | PB6 | SDM1 CH1 | U相电流采样 |
| 数据输入 | PB8 | SDM1 CH0 | V相电流采样 |
| 时钟输入 | PB7 | SDM1 CH1 | SDM1 CLK1 |
| 时钟输入 | PB9 | SDM1 CH0 | SDM1 CLK0 |

**连接关系**:
- PE2 (TRGM输出) → 外部连接到 PB7 和 PB9
- PB6: SDM1_DATA1 (U相)
- PB8: SDM1_DATA0 (V相)

### Motor2 (SDM0 Channel 2,3)
| 信号类型 | 引脚 | SDM通道 | 功能说明 |
|---------|------|---------|----------|
| 时钟输出 | PE5 | - | TRGM P05输出，通过TRGM连接到PB24和PB26 |
| 数据输入 | PB25 | SDM0 CH2 | U相电流采样 |
| 数据输入 | PB27 | SDM0 CH3 | V相电流采样 |
| 时钟输入 | PB24 | SDM0 CH3 | SDM0 CLK3 |
| 时钟输入 | PB26 | SDM0 CH2 | SDM0 CLK2 |

**连接关系**:
- PE5 (TRGM输出) → 外部连接到 PB24 和 PB26
- PB25: SDM0_DATA3 (U相)
- PB27: SDM0_DATA2 (V相)

### Motor3 (SDM0 Channel 0,1)
| 信号类型 | 引脚 | SDM通道 | 功能说明 |
|---------|------|---------|----------|
| 时钟输出 | PE13 | - | TRGM P13输出，通过TRGM连接到PB28和PB30 |
| 数据输入 | PB29 | SDM0 CH1 | U相电流采样 |
| 数据输入 | PB31 | SDM0 CH0 | V相电流采样 |
| 时钟输入 | PB28 | SDM0 CH1 | SDM0 CLK1 |
| 时钟输入 | PB30 | SDM0 CH0 | SDM0 CLK0 |

**连接关系**:
- PE13 (TRGM输出) → 外部连接到 PB28 和 PB30
- PB29: SDM0_DATA1 (U相)
- PB31: SDM0_DATA0 (V相)

## 硬件连接说明

### 时钟分配方式
每个电机的SDM时钟采用"一拖二"方式：
- 1个GPIO输出引脚 (PE0/PE2/PE5/PE13)
- 通过TRGM模块输出GPTMR1的10MHz时钟
- 外部硬件连接到2个SDM时钟输入引脚
- 为2个SDM通道提供同步时钟

### 关键特性
1. **同步时钟**: 所有4个电机共享同一个10MHz时钟源，确保采样同步
2. **独立通道**: 每个电机使用独立的SDM通道，互不干扰
3. **双SDM模块**: 
   - SDM0: Motor2 (CH2,3) 和 Motor3 (CH0,1)
   - SDM1: Motor0 (CH2,3) 和 Motor1 (CH0,1)

## 软件配置

### 时钟初始化
```c
// GPTMR1 Channel 0 配置为10MHz输出
gptmr_channel_config_t config;
config.mode = gptmr_work_mode_no_capture;
config.reload = (clock_get_frequency(clock_gptmr1) / 10000000) - 1;
config.cmp[0] = config.reload / 2;
config.cmp_initial_polarity_high = true;
config.enable_cmp_output = true;
```

### TRGM路由配置
```c
// 将GPTMR1输出路由到PE0 (TRGM P00)
trgm_output_config(SDM_TRGM, TRGM_TRGOCFG_TRGM0_P00, 
                  (trgm_output_t){.invert = false, .type = trgm_output_type_pass});
trgm_output_update_source(SDM_TRGM, TRGM_TRGOCFG_TRGM0_P00, 
                         HPM_TRGM0_INPUT_SRC_GPTMR1_OUT0);
```

## SDM参数配置

### 滤波器配置
- **滤波器类型**: SINC2
- **过采样率**: 32
- **FIFO阈值**: 1
- **输出格式**: 32位有符号整数

### 中断配置
- **数据就绪中断**: 使能
- **中断优先级**: 1
- **触发条件**: FIFO达到阈值

## 校准说明

### 中点校准
每个电机需要独立进行中点校准：
```c
void motor_sdm_midpoint_motorX(void);
```
- 采样时间: CURRENT_SET_TIME_MS (默认100ms)
- 计算方法: 采样期间的平均值
- 存储位置: sdm_x_midpoint_motorX

### 电流读取
```c
hpm_mcl_stat_t sdm_value_get_motorX(mcl_analog_chn_t chn, int32_t *value);
```
- `analog_a_current`: U相电流 (减去中点)
- `analog_b_current`: V相电流 (减去中点)

## 注意事项

1. **引脚复用**: 确保没有其他外设使用这些引脚
2. **时钟同步**: 所有电机共享时钟源，确保同时启动
3. **初始化顺序**: 
   - 先初始化GPTMR1时钟
   - 再配置TRGM路由
   - 最后初始化SDM模块
4. **中断处理**: SDM0和SDM1有独立的中断服务例程

## 参考文档
- HPM6E80 Datasheet
- SDM Peripheral User Manual
- TRGM Peripheral User Manual
- GPTMR Peripheral User Manual