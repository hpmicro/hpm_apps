# HPM Monitor 调试协议 V2

---

## 1. 概述

HPM Monitor 是 HPMicro 的嵌入式调试中间件，提供上位机与 MCU 之间的变量监控、示波器数据采集等功能。通信协议基于私有二进制帧格式，支持 UART/USB/ENET 多种物理通道。

### 1.1 核心概念

- **上位机 (Host)**：PC端调试工具，通过解析 ELF 文件获取全局变量的符号信息（名称、地址、类型、大小），通过协议读写 MCU 内存中的变量。
- **MCU (Device)**：运行 HPM Monitor 中间件的目标芯片，响应上位机的读/写/采样等命令。
- **Channel**：通道，用于上层 App 上报自定义数据（如数组采样），通过特定前缀常量注册到中间件。

### 1.2 通信模型

- 上位机与 MCU 通信遵循 **Polling（轮询）** 方式，禁止中断方式，尽量减少对主程序的影响。
- 支持的物理通道：UART、USB、ENET（TCP）。
- 协议不区分物理通信通道，统一使用私有帧格式。

---

## 2. ELF 文件解析

上位机通过解析 ELF 文件，获取符号表（symbol table）中的所有全局变量信息：

- **变量名称**
- **变量地址**（内存绝对地址）
- **变量大小**（占用字节数）
- **变量类型**

上位机根据变量大小自动推断变量类型：

| 大小 (bytes) | 推断类型 |
|:---:|:---|
| 1 | uint8_t / int8_t / bool |
| 2 | uint16_t / int16_t |
| 4 | uint32_t / int32_t / float |
| 8 | uint64_t / int64_t / double |
| >8 | array / struct（数组/结构体） |

上位机仅支持 32 位 MCU 架构。

---

## 3. DEBUG 私有协议帧格式

### 3.1 帧结构总览

```
+--------+--------+--------+----------+----------+--------+--------+----------+----------+----------+----------+---------+--------+
| START  | MAGIC  |  VER   | EXTEND1  |   CRC32  | INDEX  |  CMD   |  RESULT  |  TIMING  | EXTEND2  |  LENGTH  | PAYLOAD |  END   |
| 16bit  | 16bit  | 16bit  |  32bit   |  32bit   | 16bit  | 16bit  |  16bit   |  32bit   |  32bit   |  32bit   |  n bit  | 16bit  |
+--------+--------+--------+----------+----------+--------+--------+----------+----------+----------+----------+---------+--------+
|<------------- 帧头 ------------>|         |<------------------- CRC32 校验范围 ------------------->|         |         |
                                  |<-- CRC 起始位置                                                    |
```

> **注意**：与旧版协议文档不同，TIMING 为 32bit（非 64bit），其后有一个独立的 EXTEND2 字段（32bit）。

### 3.2 各字段详解

| 字段 | 偏移 | 大小 | 说明 |
|:---|:---:|:---:|:---|
| **START** | 0 | 16bit | 起始标识，固定值 `0x4850` |
| **MAGIC** | 2 | 16bit | 标识符，固定值 `0x4D44` |
| **VER** | 4 | 16bit | 协议版本号，格式 Major(8bit).Minor(8bit)，当前为 `0x0002` (V2.0) |
| **EXTEND1** | 6 | 32bit | 协议扩展预留，当前为 `0x00000000` |
| **CRC32** | 10 | 32bit | CRC32 校验值，校验范围从 INDEX 到 PAYLOAD 末尾 |
| **INDEX** | 14 | 16bit | 帧序号，范围 0~65535，用于收发同步和重发机制 |
| **CMD** | 16 | 16bit | 命令字，最高位为 1 表示上位机 → MCU，为 0 表示 MCU → 上位机 |
| **RESULT** | 18 | 16bit | 结果/状态码，最高位为 1 表示 ACK 反馈，为 0 表示主动上报 |
| **TIMING** | 20 | 32bit | 时间戳，单位 μs，仅在 NOTIFY/STREAM/BUFFER 主动上报时有效 |
| **EXTEND2** | 24 | 32bit | 协议扩展预留，当前为 `0x00000000` |
| **LENGTH** | 28 | 32bit | PAYLOAD 长度（字节），可以为 0（纯 ACK 响应） |
| **PAYLOAD** | 32 | n bit | 数据载荷，格式见第 4 节 |
| **END** | 32+n | 16bit | 结束标识，固定值 `0xA55A` |

### 3.3 最小/最大帧长

- **最小帧**：32 字节（PAYLOAD 长度为 0 时）
- **最大帧**：由 `MONITOR_PROFILE_MAXSIZE` 宏定义（默认 4096 字节），PAYLOAD 最大为 `MAXSIZE - 32`

### 3.4 CRC32 算法

- 多项式：`0xBEA5AA5`
- 初始值：`0xFFFFFFFF`
- 校验范围：从 INDEX 字段开始，到 PAYLOAD 末尾（不含 START/MAGIC/VER/EXTEND1/CRC32 本身，含 END）
- 校验位置：帧头的 CRC32 字段

---

## 4. CMD 命令枚举

### 4.1 上位机 → MCU 命令 (Host CMD)

| 枚举名 | 命令值 | 说明 |
|:---|:---:|:---|
| CMD_INVALID | `0x8000` | 无效指令 |
| CMD_CONNECT | `0x8001` | 连接握手指令 |
| CMD_GETINFO | `0x8002` | 获取协议/设备信息 |
| CMD_GETVALUE | `0x80A0` | 读变量数据 |
| CMD_SETVALUE | `0x80A1` | 写变量数据 |
| CMD_NOTIFY | `0x8A00` | 主动上报数据设置（CPU 采样） |
| CMD_STREAM | `0x8B00` | Stream 类型 DMA 采样设置 |
| CMD_BUFFER | `0x8C00` | Buffer 类型 DMA 采样设置 |
| CMD_TRIGGER | `0x8D00` | Trigger 触发条件设置 |

### 4.2 MCU → 上位机命令 (Device CMD)

| 枚举名 | 命令值 | 说明 |
|:---|:---:|:---|
| CMD_INVALID | `0x0000` | 无效指令（或版本不兼容） |
| CMD_CONNECT | `0x0001` | 连接握手响应 |
| CMD_GETINFO | `0x0002` | 设备信息响应 |
| CMD_GETVALUE | `0x00A0` | 读数据响应 |
| CMD_SETVALUE | `0x00A1` | 写数据结果 |
| CMD_NOTIFY | `0x0A00` | 主动上报数据 |
| CMD_STREAM | `0x0B00` | Stream 采样数据上报 |
| CMD_BUFFER | `0x0C00` | Buffer 采样数据上报 |
| CMD_TRIGGER | `0x0D00` | Trigger 条件设置结果 |

**规则**：上位机命令 = MCU 命令 | `0x8000`，即通过最高位区分方向。

---

## 5. RESULT 状态码

### 5.1 状态码结构

- 16bit，最高位（bit15）为 ACK 标识：
  - `1`：ACK 反馈（应答帧）
  - `0`：主动上报帧
- ACK 掩码：`RESULT_ACK_MASK = 0x8000`

### 5.2 错误状态码

| 枚举名 | 值 | 说明 |
|:---|:---:|:---|
| RESULT_BAD | `0x0001` | 错误指令 |
| RESULT_HEAD_ERR | `0x0002` | 头部信息错误（START/MAGIC/END 不匹配） |
| RESULT_VER_ERR | `0x0003` | 协议版本号不兼容 |
| RESULT_CRC_ERR | `0x0004` | CRC32 校验错误 |
| RESULT_PAYLOAD_ERR | `0x0005` | PAYLOAD 格式错误 |
| RESULT_GET_ERR | `0x0006` | GET 读取错误 |
| RESULT_SET_ERR | `0x0007` | SET 写入错误 |
| RESULT_DATA_LEN_ERR | `0x0008` | PAYLOAD 数据长度错误 |
| RESULT_DATA_TYPE_ERR | `0x0009` | PAYLOAD 数据类型错误 |
| RESULT_PROFILE_OVERFLOW | `0x000A` | 协议栈缓冲区超过最大值 |
| RESULT_CMD_ERR | `0x000B` | CMD 命令错误 |
| RESULT_CONFIG_ERR | `0x000C` | 配置出错 |
| RESULT_RUNNING_ERR | `0x000D` | 运行出错 |

### 5.3 成功/状态码

| 枚举名 | 值 | 说明 |
|:---|:---:|:---|
| RESULT_SUCCESS | `0x00FF` | 操作成功 |
| RESULT_ON | `0x02FF` | 功能已使能 |
| RESULT_OFF | `0x01FF` | 功能已关闭 |
| RESULT_LOSS | `0x0FFF` | 数据丢失告警 |

---

## 6. PAYLOAD 协议

### 6.1 Payload 通用头部

当前 V2 协议使用 **V1.1 格式** 的 Payload 头部（V0.1 格式已废弃）：

```
+------------+--------+--------+------------+------------+-------------------+
| PKT_COUNT  | RSVD1  |  FLAG  | DAT_COUNT  |    FREQ    |   DATA_PAYLOAD[]  |
|   16bit    |  8bit  |  8bit  |   32bit    |   32bit    |   (可变数组)       |
+------------+--------+--------+------------+------------+-------------------+
```

| 字段 | 大小 | 说明 |
|:---|:---:|:---|
| PKT_COUNT | 16bit | 数据包个数。NOTIFY/STREAM/BUFFER 最大 16，GET/SET 不超过包长 |
| RSVD1 | 8bit | 保留 |
| FLAG | 8bit | 数据包标识。0: 每包含1个DATA（仅GET/SET）；1: 每包含多个DATA头+数据在尾部交织（NOTIFY强制，STREAM/BUFFER通道多时使用） |
| DAT_COUNT | 32bit | 数据个数。GET/SET下发为1，NOTIFY下发为0，STREAM表示单帧长度，BUFFER表示采样深度 |
| FREQ | 32bit | 采样频率(Hz)。上位机下发期望频率，下位机回报真实频率 |
| DATA_PAYLOAD[] | 可变 | 数据描述体数组，见 6.2 节 |

### 6.2 数据描述体 (data_payload_t)

```
+--------+--------+----------+--------------+--------+
|  TYPE  | RSVD1  |  RSVD2   | ADDR_OR_CH   |  DATA  |
|  8bit  |  8bit  |  16bit   |    32bit     | SIZE   |
+--------+--------+----------+--------------+--------+
```

| 字段 | 大小 | 说明 |
|:---|:---:|:---|
| TYPE | 8bit | 数据类型枚举（见 7.1 节） |
| RSVD1 | 8bit | 保留 |
| RSVD2 | 16bit | 保留 |
| ADDR_OR_CH | 32bit | **地址模式**：ELF 解析出的全局变量内存地址（32位）；**Channel 模式**：高 16 位为 `0xFFFF`，低 16 位为通道序号 (0~15) |
| DATA | SIZE | 数据值。GET/SET 下发/上报固定1个；NOTIFY/STREAM/BUFFER 根据 FLAG 决定 |

### 6.3 Channel 通道机制

当 ADDR_OR_CH 字段的高 16 位为 `0xFFFF` 时，表示这是一个 **Channel 通道** 而非内存地址。

```
Channel 标记: (addr_or_ch & 0xFFFF0000) == 0xFFFF0000
通道序号:     addr_or_ch & 0x0000FFFF
```

Channel 通道用于上层 App 自行管理数据采样和上报，不依赖 ELF 的地址信息。通道通过编译期的常量前缀注册：

> **注意**：本节描述 V2 时代的用法。当前中间件中 `MONITOR_DEFINE_GLOBAL_VAR` 的第一个参数必须是已声明的实际 C 变量（绑定地址供中间件自动读写），详见 V3 文档。

```c
// 在用户代码中注册通道（V2 时代的签名）
MONITOR_DEFINE_GLOBAL_VAR(my_signal,     // 变量名
                          0,              // 通道号 (0~15)
                          float,          // 数据类型
                          1000,           // 采样频率 (Hz)
                          100);           // 采样点数 (0=自动计算)
```

这会在编译期生成一个编码常量 `c1f8a3d2b7e1de45a8f1c4b32e3f0b7d_my_signal`，其值为：
```
0xCCCCCCCCDDDDBBAA
  CCCCCCCC = frequency (Hz)
  DDDD     = count (采样点数)
  BB       = TYPE_INDEX (类型索引)
  AA       = channel (通道号)
```

### 6.4 FLAG 详解

#### FLAG = 0：单数据模式（GET/SET 使用）

每个数据描述体后面紧跟 DATA 值：

```
PKT_COUNT=2, FLAG=0
+--------+--------+---------+--------+--------+---------+
| TYPE_0 | RSVD   | ADDR_0  | DATA_0 | TYPE_1 | ADDR_1  | DATA_1 |
+--------+--------+---------+--------+--------+---------+
```

#### FLAG = 1：组合数据模式（NOTIFY/STREAM/BUFFER 使用）

先排列所有数据描述体（无 DATA），DATA 值在尾部顺次交织存储：

```
PKT_COUNT=2, FLAG=1
+--------+--------+--------+--------+----------+----------+-----+
| TYPE_0 | ADDR_0 | TYPE_1 | ADDR_1 | DATA[0]_0| DATA[0]_1| ... |
+--------+--------+--------+--------+----------+----------+-----+
                                     |<-- 第1个采样点 -->|
```

每个采样周期的数据按 PKT_COUNT 个变量顺序排列，共 DAT_COUNT 个采样周期。

### 6.5 DATA 在内存布局中的说明

在 MCU 内存中，`monitor_payload_t` 结构体中的 `data_payload` 是一个 **指针**（4字节，指向实际数据的起始地址）。当我们描述 Payload 协议时，"DATA 字段"指的是 data_payload_t 中 member `data` 指向的实际数据，而不是这个指针本身。

在协议帧的字节流中：
- **GET/SET**：DATA 紧跟在每个 data_payload_t 的固定字段之后，是实际数值
- **NOTIFY/STREAM/BUFFER (FLAG=1)**：所有 data_payload_t 的固定字段排列完之后，DATA 数组紧随其后

---

## 7. 数据类型与枚举

### 7.1 TYPE 数据类型枚举

| 枚举名 | 值 | 大小 | 说明 |
|:---|:---:|:---:|:---|
| TYPE_BOOL | `0x00` | 1 byte | 布尔型 |
| TYPE_UINT8 | `0x01` | 1 byte | 无符号 8 位整数 |
| TYPE_INT8 | `0x02` | 1 byte | 有符号 8 位整数 |
| TYPE_UINT16 | `0x03` | 2 byte | 无符号 16 位整数 |
| TYPE_INT16 | `0x04` | 2 byte | 有符号 16 位整数 |
| TYPE_UINT32 | `0x05` | 4 byte | 无符号 32 位整数 |
| TYPE_INT32 | `0x06` | 4 byte | 有符号 32 位整数 |
| TYPE_UINT64 | `0x07` | 8 byte | 无符号 64 位整数 |
| TYPE_INT64 | `0x08` | 8 byte | 有符号 64 位整数 |
| TYPE_FLOAT | `0x09` | 4 byte | 单精度浮点 |
| TYPE_DOUBLE | `0x0A` | 8 byte | 双精度浮点 |
| TYPE_STRUCT | `0x0B` | 变长 | 结构体（预留） |
| TYPE_ARRAY_STRUCT | `0x0C` | 变长 | 结构体数组（预留） |
| TYPE_ARRAY_UINT8 | `0x0D` | 变长 | uint8 数组（预留） |
| TYPE_ARRAY_INT8 | `0x0E` | 变长 | int8 数组（预留） |
| TYPE_ARRAY_UINT16 | `0x0F` | 变长 | uint16 数组（预留） |
| TYPE_ARRAY_INT16 | `0x10` | 变长 | int16 数组（预留） |
| TYPE_ARRAY_UINT32 | `0x11` | 变长 | uint32 数组（预留） |
| TYPE_ARRAY_INT32 | `0x12` | 变长 | int32 数组（预留） |
| TYPE_ARRAY_UINT64 | `0x13` | 变长 | uint64 数组（预留） |
| TYPE_ARRAY_INT64 | `0x14` | 变长 | int64 数组（预留） |
| TYPE_ARRAY_FLOAT | `0x15` | 变长 | float 数组（预留） |
| TYPE_ARRAY_DOUBLE | `0x16` | 变长 | double 数组（预留） |
| TYPE_UNKNOWN | `0xA0` | - | 未知类型 |

> **注意**：0x0B~0x16 的数组/结构体类型已定义但当前固件未实现运行时处理，属于预留扩展。

### 7.2 TRIGGER MODE 枚举

| 枚举名 | 值 | 说明 |
|:---|:---:|:---|
| TRIGGER_MODE_EDGE_BOTH | `0x00` | 双边沿触发（上升沿或下降沿） |
| TRIGGER_MODE_EDGE_RISING | `0x01` | 上升沿触发（小于 → 大于等于目标值）|
| TRIGGER_MODE_EDGE_FALLING | `0x02` | 下降沿触发（大于 → 小于等于目标值）|
| TRIGGER_MODE_LEVEL_LOW | `0x03` | 低电平触发（小于等于目标值）|
| TRIGGER_MODE_LEVEL_HIGH | `0x04` | 高电平触发（大于等于目标值）|

### 7.3 TRIGGER EXPR 枚举

| 枚举名 | 值 | 说明 |
|:---|:---:|:---|
| TRIGGER_EXPR_AND | `0x00` | 与（&&）逻辑组合 |
| TRIGGER_EXPR_OR | `0x01` | 或（||）逻辑组合 |

> **注意**：协议文档中提及的 `NOT (0x02)` 表达式在当前固件中未实现。

---

## 8. 命令交互流程

### 8.1 CONNECT - 连接握手

```
上位机                              MCU
  |                                  |
  |--- CMD_CONNECT (0x8001) -------->|
  |    INDEX=N, LENGTH=0             |
  |                                  |
  |<--- CMD_CONNECT (0x0001) --------|
  |    INDEX=N, RESULT=SUCCESS|ACK   |
```

上位机发送空 Payload 的 CONNECT 命令，MCU 回复 ACK。用于验证通信链路和协议版本兼容性。

### 8.2 GETINFO - 获取设备信息

```
上位机                              MCU
  |                                  |
  |--- CMD_GETINFO (0x8002) -------->|
  |    LENGTH=0                      |
  |                                  |
  |<--- CMD_GETINFO (0x0002) --------|
  |    PAYLOAD = monitor_info_t      |
```

**响应 Payload (monitor_info_t)：**

```
+--------+--------+-------------------+----------+----------+-----------+-----------+
|  VID   |  PID   |  MONITOR_VERSION  | MAXSIZE  | MEMSIZE  | MAX_COUNT | THRESHOLD |
| 16bit  | 16bit  |      64bit        |  32bit   |  32bit   |   16bit   |   16bit   |
+--------+--------+-------------------+----------+----------+-----------+-----------+
```

| 字段 | 说明 |
|:---|:---|
| VID | Vendor ID (`0x34B7` = HPMicro) |
| PID | Product ID |
| MONITOR_VERSION | 编译时间戳，格式 `YYYYMMDDHHMMSS`，用于检测 ELF 是否有变化 |
| MAXSIZE | 单帧最大 Payload 大小（字节） |
| MEMSIZE | 内存池总大小（字节） |
| MAX_COUNT | 同时采样的最大通道数 |
| THRESHOLD | 临界通道数，超过此值限制可选采样率 |

### 8.3 GETVALUE - 读取变量

```
上位机                              MCU
  |                                  |
  |--- CMD_GETVALUE (0x80A0) ------->|
  |    PKT_COUNT=N, FLAG=0           |
  |    TYPE_i, ADDR_i (×N)           |
  |                                  |
  |<--- CMD_GETVALUE (0x00A0) -------|
  |    PKT_COUNT=N, FLAG=0           |
  |    TYPE_i, ADDR_i, DATA_i (×N)   |
```

- GET 通过 ELF 解析出的内存地址直接读取变量值。
- 使用 FLAG=0 模式，每个变量的 DATA 紧跟其 TYPE/ADDR 之后。
- 多个变量可以在同一帧中批量读取。

GETVALUE **不支持 Channel 通道** —— Channel 只用于数据上报（NOTIFY/STREAM/BUFFER），不用于单独的点读取。

### 8.4 SETVALUE - 写入变量

```
上位机                              MCU
  |                                  |
  |--- CMD_SETVALUE (0x80A1) ------->|
  |    PKT_COUNT=N, FLAG=0           |
  |    TYPE_i, ADDR_i, DATA_i (×N)   |
  |                                  |
  |<--- CMD_SETVALUE (0x00A1) -------|
  |    PKT_COUNT=N, FLAG=0           |
  |    TYPE_i, ADDR_i, DATA_i (×N)   |
```

- SET 直接通过内存地址写入变量值。
- MCU 写入后回读该地址的值，作为写入确认返回。
- SETVALUE 同样**不支持 Channel 通道**。

### 8.5 NOTIFY - 主动上报（CPU 采样）

NOTIFY 由 CPU 在软件中完成采样，适用于低频采样场景。

**流程：**

1. **使能**：上位机发送 NOTIFY + RESULT_ON

```
上位机                              MCU
  |                                  |
  |--- CMD_NOTIFY (0x8A00) --------->|
  |    RESULT=RESULT_ON              |
  |    PKT_COUNT=N, FLAG=1           |
  |    DAT_COUNT=0, FREQ=Hz          |
  |    TYPE_i, ADDR/CH_i (×N)        |    (数据描述体不含DATA)
  |                                  |
  |<--- CMD_NOTIFY (0x0A00) ---------|
  |    RESULT=SUCCESS|ACK            |
```

2. **数据上报**：MCU 按设定频率持续采样并上报

```
MCU                               上位机
  |                                  |
  |--- CMD_NOTIFY (0x0A00) --------->|
  |    RESULT=SUCCESS                |    (bit15=0，主动上报)
  |    TIMING=timestamp              |
  |    PKT_COUNT=N, FLAG=1           |
  |    DAT_COUNT=M                   |
  |    TYPE_i, ADDR/CH_i (×N)        |    (仅头部)
  |    DATA[0..M-1][0..N-1]          |    (交织数据)
```

- CPU 按 FREQ 指定的频率采样，累积到一定数量后上报。
- 数据在尾部按通道顺序交织存储：`[ch0_sample0, ch1_sample0, ..., ch0_sample1, ch1_sample1, ...]`
- NOTIFY 模式下，上位机通过 RESULT 控制开关：RESULT_ON 使能、RESULT_OFF 关闭。
- 可以通过 RESULT_OFF + LENGTH=0 快速关闭。

**NOTIFY 支持两种数据源：**
- **地址模式**：通过内存地址由中间件自动采样（需要 ELF 信息）
- **Channel 模式**：由上层 App 通过 `monitor_channel_add_data()` 或 `monitor_channel_report_array()` API 主动推送数据

### 8.6 STREAM - DMA 流式采样

STREAM 由 DMA 硬件完成采样，支持高频、高精度采样，但要求数据位于 non-cache 内存。

**与 NOTIFY 的核心区别：**
- NOTIFY：CPU 采样，单缓冲或双缓冲
- STREAM：DMA 采样，双缓冲循环，持续上报

**流程同 NOTIFY，命令为 CMD_STREAM (0x8B00/0x0B00)。**

FLAG 使用规则：
- 通道数 ≤ 阈值 N：可以使用 FLAG=1
- 通道数 > 阈值 N：自动使用类似 FLAG=1 的组合模式

STREAM 受通信通道带宽限制，上位机需根据带宽和采样变量自动计算最大采样频率。

### 8.7 BUFFER - DMA 缓冲采样

BUFFER 由 DMA 完成采样，采样频率比 STREAM 更高（不受通信带宽实时限制），但受限于 RAM 大小。

**与 STREAM 的核心区别：**
- STREAM：持续采样，边采边传，数据可能因带宽不足丢弃
- BUFFER：一次性全部采样后集中上报，适合触发后抓取一段波形

**流程同 NOTIFY，命令为 CMD_BUFFER (0x8C00/0x0C00)。**

### 8.8 TRIGGER - 触发条件设置

TRIGGER 对 STREAM/BUFFER 模式有效，用于设置触发条件。

**TRIGGER Payload 格式：**

```
+--------+--------+--------+--------+--------+--------+--------+--------+--------+--------------+--------+
| COUNT  | RSVD1  |  FLAG  | RSVD2  | RSVD3  |  TYPE  |  MODE  |  EXPR  | RSVD4  | ADDR_OR_CH   |  DATA  |
| 16bit  |  8bit  |  8bit  | 32bit  | 32bit  |  8bit  |  8bit  |  8bit  |  8bit  |    32bit     | SIZE   |
+--------+--------+--------+--------+--------+--------+--------+--------+--------+--------------+--------+
```

| 字段 | 说明 |
|:---|:---|
| COUNT | TRIG 参数数量 |
| TYPE | 参数数据类型 |
| MODE | 触发类型（边沿/电平） |
| EXPR | 条件组合（AND/OR） |
| ADDR_OR_CH | 触发源地址或 Channel 序号，Channel 时高 16 位为 0xFFFF |
| DATA | 触发目标值 |

> **注意**：当前固件中 TRIGGER 的完整功能链（配置→检测→触发→抓取）大部分处于预留/未实现状态。

---

## 9. MCU 帧解析流程

### 9.1 解析状态机

MCU 接收到数据流后，按以下步骤解析：

```
                          开始
                           │
                           ▼
                  ┌─────────────────┐
                  │ 搜索帧头         │
                  │ START + MAGIC    │
                  └────────┬────────┘
                           │ 找到?
                    ┌──────┴──────┐
                    │ 否          │ 是
                    ▼             ▼
            丢弃所有数据    ┌─────────────────┐
            等待更多数据    │ 检查帧长度        │
                           │ len ≥ MIN_SIZE?  │
                           └────────┬────────┘
                                    │
                             ┌──────┴──────┐
                             │ 否          │ 是
                             ▼             ▼
                      等待更多数据    ┌─────────────────┐
                                    │ 检查 LENGTH 范围  │
                                    │ ≤ MAX_PAYLOAD?   │
                                    └────────┬────────┘
                                             │
                                      ┌──────┴──────┐
                                      │ 否          │ 是
                                      ▼             ▼
                                返回 OVERFLOW   ┌─────────────────┐
                                丢弃该帧        │ 检查帧尾 END      │
                                                └────────┬────────┘
                                                         │
                                                  ┌──────┴──────┐
                                                  │ 否          │ 是
                                                  ▼             ▼
                                            返回 HEAD_ERR   ┌─────────────────┐
                                            丢弃该帧        │ 检查版本 VER      │
                                                            └────────┬────────┘
                                                                     │
                                                              ┌──────┴──────┐
                                                              │ 否          │ 是
                                                              ▼             ▼
                                                        返回 VER_ERR    ┌─────────────────┐
                                                        丢弃该帧        │ 检查 CRC32        │
                                                                        └────────┬────────┘
                                                                                 │
                                                                          ┌──────┴──────┐
                                                                          │ 否          │ 是
                                                                          ▼             ▼
                                                                    返回 CRC_ERR    ┌─────────────────┐
                                                                    丢弃该帧        │ 检查 CMD 方向     │
                                                                                    │ MSB必须为1(上位机) │
                                                                                    └────────┬────────┘
                                                                                             │
                                                                                      ┌──────┴──────┐
                                                                                      │ 否          │ 是
                                                                                      ▼             ▼
                                                                                返回 CMD_ERR    ┌──────────┐
                                                                                丢弃该帧        │ 处理命令  │
                                                                                               └──────────┘
```

### 9.2 解析结果处理

- `RESULT_HEAD_ERR`：丢弃部分数据，通过 `drop_offset` 和 `expect_length` 告知调用方
- 其他错误：丢弃整帧，等待下一帧
- `RESULT_SUCCESS`：进入命令处理流程

---

## 10. 特殊常量与变量注册

### 10.1 PID/VID 常量

```c
const uint32_t d7d75a2a... = (MONITOR_PID << 16) | MONITOR_VID;
// 默认: MONITOR_PID = 0xFFFF, MONITOR_VID = 0x34B7 (HPMicro)
```

### 10.2 版本时间戳常量

```c
const uint64_t be8443a5... = /* __DATE__ 和 __TIME__ 编译时间戳 */;
// 格式: YYYYMMDDHHMMSS，用于检测 ELF 是否变化
```

### 10.3 Channel 编码常量

```
c1f8a3d2b7e1de45a8f1c4b32e3f0b7d_<name>
  = 0xCCCCCCCCDDDDBBAA
    CCCCCCCC: frequency (Hz)
    DDDD:     count (采样点数，0=自动)
    BB:       type_index
    AA:       channel (0~15)
```

### 10.4 对齐占位变量

```
d73a1f4e8c02b59e61f807ac45d316ba_1byte   // uint8_t  占位
d73a1f4e8c02b59e61f807ac45d316ba_2byte   // uint16_t 占位
d73a1f4e8c02b59e61f807ac45d316ba_4byte   // uint32_t 占位
d73a1f4e8c02b59e61f807ac45d316ba_8byte   // uint64_t 占位
```

### 10.5 过滤前缀

```
b5e21f8a3d709c4f6a82e1b90c367d2a_<name>
```
以此前缀命名的变量/常量会被中间件的 ELF 解析器滤除，不会出现在上位机的变量列表中。

---

## 11. 性能与资源限制

| 参数 | 默认值 | 说明 |
|:---|:---:|:---|
| MONITOR_PROFILE_MAXSIZE | 4096 | 单帧最大字节数 |
| MONITOR_MEM_SIZE | 40960 (40KB) | 内存池大小 |
| MONITOR_REPORT_MAXCOUNT | 16 | 同时采样的最大通道数 |
| MONITOR_CHANNEL_MAXCOUNT | 16 | Channel 注册表大小 |
| MONITOR_TRIGGER_MAXCOUNT | 16 | 同时触发的最大条件数 |
| MONITOR_DATA_LIST_MAXCOUNT | 20 | 数据链表最大节点数 |
| MONITOR_RINGBUFFSER_SIZE | 8192 | 接收环形缓冲区大小 |

NOTIFY 上报间隔限制：不超过 **100ms**，确保界面刷新率。

---

## 12. 通信通道配置

### UART 通道
- 默认波特率：2,000,000 bps
- 支持 DMA 收发
- 帧数据直接通过 UART 传输，无额外封装

### USB 通道
- 使用 USB Device 模式
- 支持 polling 模式

### ENET 通道
- TCP Server 模式
- 默认端口：5001
- 默认 IP：192.168.100.10
- 支持 LwIP 协议栈（单连接或多连接模式）

---

## 附录 A：结构体内存布局（C 代码参考）

```c
// 帧头结构 (monitor_profile_t)
typedef struct {
    uint16_t start;           // offset 0:  0x4850
    uint16_t magic;           // offset 2:  0x4D44
    uint16_t version;         // offset 4:  0x0002
    uint32_t extend1;         // offset 6:  reserved
    uint32_t crc32;           // offset 10: CRC32
    uint16_t index;           // offset 14: sequence
    uint16_t cmd;             // offset 16: command
    uint16_t result;          // offset 18: status
    uint32_t timing;          // offset 20: timestamp (us)
    uint32_t extend2;         // offset 24: reserved
    uint32_t length;          // offset 28: payload length
    monitor_payload_t *payload; // offset 32: payload ptr
    uint16_t end;             // end marker 0xA55A
} monitor_profile_t;

// Payload 头部 (monitor_payload_t)
typedef struct {
    uint16_t pkt_count;
    uint8_t  rsvd;
    uint8_t  flag;
    uint32_t dat_count;
    uint32_t freq;
    union {
        data_payload_t *data_payload;
        data_trigger_t *data_trigger;
    };
} monitor_payload_t;

// 数据描述体 (data_payload_t)
typedef struct {
    uint8_t  type;
    uint8_t  rsvd1;
    uint16_t rsvd2;
    uint32_t addr_or_ch;
    uint8_t  *data;   // 指向实际数据
} data_payload_t;
```

## 附录 B：API 接口（上层 App 使用）

```c
// Channel 数据推送接口
int monitor_channel_add_data(uint8_t ch, void *data);
int monitor_channel_report_array(uint8_t ch, void *array, uint32_t count);

// Channel 查找接口
const monitor_var_info_t *monitor_ch_info_find_by_name(const char *name);
const monitor_var_info_t *monitor_ch_info_find_by_channel(uint8_t channel);
```
