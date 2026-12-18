# HPM Monitor 调试协议 V3

## 实现与迁移说明

当前实现以 `core/monitor_profile.h`、`core/monitor_profile.c` 为准，应用接入步骤见 [中文 README](README_zh.md) 和 [English README](README_en.md)。V3 固件只解析 V3 线格式，修改 `MONITOR_PROFILE_VERSION` 的数值不能代替完整迁移。

- 字段用小端序；帧总长包含 END，CRC 包含 END。CRC 初值为 `0xFFFFFFFF`，多项式为 `0xBEAF5AA5`，右移逐位累计，无最终异或。
- `mode` 决定寻址，`flag` 决定数据布局；逐项布局和采样块布局均保留，不能对所有命令采用同一种拼接方式。
- GETINFO 的 `monitor_version` 来自 `__DATE__` 和 `__TIME__`，编码为 `YYYYMMDDHHMMSS`，不是协议版本号。结构体末尾的 `rsvd` 当前报告 STREAM/BUFFER 并发通道上限。
- CHANNEL_LIST 一次返回全部注册项，名称最多发送 63 字节；超出单帧载荷容量返回 `RESULT_PROFILE_OVERFLOW`，当前没有分页。注册表容量、通道编号范围、并发采样通道上限是三个不同概念。
- 应用通道编号须唯一，并避开启用组件使用的编号；自动 GET/SET 不会启动应用采样循环，也不负责业务范围校验或多任务同步。
- 当前上位机和固件均只使用 V3，不做 V2/V3 自动适配、切换或回退。版本不符需升级，超时需检查连接和工程配置。

---

## 1. 版本概述

### 1.1 V3 协议目标

V3 协议在 V2 基础上进行了一次**不兼容的架构升级**，核心目标有两个：

| 目标 | 说明 |
|:---|:---|
| **A. 性能与鲁棒性优化** | 精简帧头、帧长度前置、固定偏移解析、去除冗余字段，使协议解析更快更可靠 |
| **B. Channel 模式增强** | 在保留 ELF 内存地址访问的基础上，新增 Channel 通道模式。Channel 的 SET/GET 由中间件按注册表自动读写绑定变量（上位机可读写），带副作用的特殊通道可由组件注册 handler 覆盖，无需依赖 ELF。**两种模式可同时使用**。 |

### 1.2 版本策略

当前上位机和固件只支持 V3，不提供 V2/V3 自动检测、协议切换或回退。`MONITOR_PROFILE_VERSION` 是编译期版本声明，不是运行时协议选择开关。

解析器找到 START+MAGIC 并收到版本字段后，若 `VER != 0x0003`，返回 `RESULT_VER_ERR`。任务层生成 V3 CONNECT 错误 ACK，具体字段见第 12 节；不能要求 V2 上位机解析该 V3 响应。

本文 V2 对照仅作历史迁移参考，不表示当前代码存在 V2 协议栈。

---

## 2. V2 协议存在的问题

在设计 V3 之前，首先分析 V2 协议中存在的结构性缺陷：

### 2.1 帧结构问题

| 问题 | 描述 |
|:---|:---|
| **帧长度信息靠后** | LENGTH 字段在偏移 28 处（倒数第4个字段），解析器必须读完大半个帧头才知道 payload 有多长。V3 将帧总长前置到偏移 6。 |
| **冗余扩展字段** | EXTEND1（32bit）和 EXTEND2（32bit）始终为 0，浪费 8 字节带宽。V3 将其移除或复用。 |
| **帧头过大** | 按 V2 字段表 PAYLOAD 偏移 32 计算，V2 固定头为 32 字节；V3 为 22 字节，减少 10 字节（31.25%）。 |
| **payload 指针存在于结构体中** | `monitor_payload_t *` 是一个 4 字节指针，在结构体层面增加了不必要的间接引用。V3 使用固定偏移量直接访问 payload。 |

### 2.2 Payload 协议问题

| 问题 | 描述 |
|:---|:---|
| **FLAG 三态语义复杂** | FLAG=0/1/2 三种模式混合使用，且 FLAG=2 在代码中实际未实现。V3 保留两种明确布局：FLAG=0 时数据紧随各项描述体，FLAG=1 时全部描述体在前、数据块在后。 |
| **ADDRESS/CHANNEL 混用** | 同一个字段既要表示内存地址又要表示 Channel（通过高 16 位 0xFFFF 区分），语义不清晰。V3 通过 `mode` 字段显式区分，清晰明确。 |
| **GET/SET 只能内存地址** | V2 仅支持直接内存读写，上位机必须先解析 ELF。V3 增加了 Channel 模式——`mode=1` 时中间件按注册表自动读写绑定变量内存，特殊通道（寄存器、外设或自定义逻辑）可由组件注册 per-channel handler 覆盖。 |
| **data_payload_t 中包含指针成员** | `uint8_t *data` 是 4 字节指针而非实际数据，协议描述与实际内存布局之间存在混淆。V3 协议帧中使用实际数据偏移，不再有指针概念。 |

### 2.3 架构问题

| 问题 | 描述 |
|:---|:---|
| **ELF 强依赖** | 上位机必须解析 ELF 才能获取变量地址，工作流复杂。V3 保留 ELF 地址模式的同时，Channel 由 App 自行注册，上位机通过协议查询 Channel 列表（CMD_CHANNEL_LIST），上位机可自主选择使用哪种模式。 |
| **中间件职责过重** | 中间件通过数据类型分支直接访问内存。V3 在保留内存访问的同时，新增 Channel 机制——中间件只做路由：mode=0 → 直接读内存；mode=1 → 三级分发（per-channel handler → 注册表自动读写 → 全局回调）。 |
| **通道容量与编号需区分** | 旧例程常见注册容量为 16；V3 编号字段为 16 位，注册容量由 MONITOR_CHANNEL_MAXCOUNT 配置，不能将容量误认为编号字段位宽。 |
| **无 Channel 发现机制** | 上位机无法主动查询有哪些 Channel 可用。V3 增加 CMD_CHANNEL_LIST 查询指令。 |

---

## 3. V3 帧结构

### 3.1 帧格式总览

```
  0        2        4        6        8        12       14       16       18       20       22                 22+n
+--------+--------+--------+--------+--------+--------+--------+--------+--------+--------+--------+-----//----+--------+
| START  | MAGIC  |  VER   |FRM_LEN |  CRC32 | INDEX  |  CMD   | RESULT | TIMING | PAYLOAD                         |  END   |
| 16bit  | 16bit  | 16bit  | 16bit  | 32bit  | 16bit  | 16bit  | 16bit  | 32bit  |  n bit                          | 16bit  |
+--------+--------+--------+--------+--------+--------+--------+--------+--------+--------+--------+-----//----+--------+
|<-帧头->|        |        |<-帧总长|<-CRC校 |<-序号  |<-命令  |<-结果  |<-时间戳|<-  数据载荷（可变长）           |<-帧尾  |
|        |        |        |        |  验范围  |        |        |        |        |                                 |        |
```

**固定帧头大小：22 字节**（按 V2 PAYLOAD 偏移 32 对比，固定头减少 10 字节）

**最小帧长：** 24 字节（22 字节帧头 + 2 字节 END，PAYLOAD 为 0 时）

**线格式帧长字段上限：** 65535 字节。当前接收解析器拒绝超过 `MONITOR_PROFILE_MAXSIZE` 的帧，常用工程配置为 4096；这不等于所有发送路径都自动校验了该上限。应用推送通道按配置点数分配并生成帧，当前通道缓冲配置未统一拒绝超出这一大小的帧，应用需核对点数、元素大小及协议开销。

### 3.2 字段详解

| 字段 | 偏移 | 大小 | 说明 |
|:---|:---:|:---:|:---|
| **START** | 0 | 16bit | 起始标识，固定值 `0x4850` |
| **MAGIC** | 2 | 16bit | 标识符，固定值 `0x4D44` |
| **VER** | 4 | 16bit | 协议版本，当前为整数 `0x0003`，不按 Major/Minor 拆分 |
| **FRM_LEN** | 6 | 16bit | **帧总长度**（字节），从 START 到 END（含）。解析器在偏移 6 处即可获知完整帧大小 |
| **CRC32** | 8 | 32bit | CRC32 校验值，校验范围从 INDEX 到 END（含），即偏移 12 到 FRM_LEN-1 |
| **INDEX** | 12 | 16bit | 帧序号，范围 0~65535；正常 ACK 对应请求序号，上报使用递增序号；当前未实现基于序号的自动重发 |
| **CMD** | 14 | 16bit | 命令字。最高位：1 = 上位机→MCU，0 = MCU→上位机 |
| **RESULT** | 16 | 16bit | 结果/状态码。最高位：1 = ACK 响应，0 = 主动上报 |
| **TIMING** | 18 | 32bit | 时间戳（μs）；任务层也为 ACK 填入设备时间，采集帧按对应采样或组包路径填入时间基准 |
| **PAYLOAD** | 22 | n 字节 | 数据载荷，长度 = FRM_LEN - 24。（至少 0 字节） |
| **END** | 22+n | 16bit | 结束标识，固定值 `0xA55A` |

### 3.3 V2 → V3 帧结构变化对照

```
V2 帧 (32 字节固定头，不含 END):
+-------+-------+-------+--------+------+-------+------+--------+--------+--------+--------+--------+-----+------+
| START | MAGIC |  VER  | EXTEND1| CRC32| INDEX | CMD  | RESULT | TIMING | EXTEND2| LENGTH | PAYLOAD | END |
|   2   |   2   |   2   |   4    |   4  |   2   |   2  |   2    |   4    |   4    |   4    |   n     |  2  |
+-------+-------+-------+--------+------+-------+------+--------+--------+--------+--------+--------+-----+------+
         ▲                        ▲                                         ▲                 ▲
         |                        |                                         |                 |
    EXTEND1=0(浪费4B)         CRC从INDEX开始                         EXTEND2=0(浪费4B)  LENGTH单独存

V3 帧 (22 字节固定头):
+-------+-------+-------+--------+------+-------+------+--------+--------+--------+-----+------+
| START | MAGIC |  VER  |FRM_LEN | CRC32| INDEX | CMD  | RESULT | TIMING | PAYLOAD | END |
|   2   |   2   |   2   |   2    |   4  |   2   |   2  |   2    |   4    |   n     |  2  |
+-------+-------+-------+--------+------+-------+------+--------+--------+--------+-----+------+
         ▲                 ▲               ▲
         |                 |               |
    FRM_LEN替换EXTEND1  CRC从INDEX开始  去除EXTEND2，PAYLOAD紧接TIMING
    解析器立即可知帧大小                 LENGTH = FRM_LEN - 24
```

---

## 4. CMD 命令枚举

### 4.1 上位机 → MCU 命令 (Host CMD, bit15=1)

| 枚举名 | 命令值 | 说明 | 变化 |
|:---|:---:|:---|:---|
| CMD_INVALID | `0x8000` | 无效指令 | 同 V2 |
| CMD_CONNECT | `0x8001` | 连接握手指令 | 同 V2 |
| CMD_GETINFO | `0x8002` | 获取设备/协议信息 | 同 V2 |
| **CMD_CHANNEL_LIST** | **`0x8003`** | **查询 Channel 列表（新增）** | **V3 新增** |
| CMD_AUTH_CHALLENGE | `0x8004` | 设备认证请求；按当前认证库约定编码载荷 | 当前实现支持 |
| CMD_GETVALUE | `0x80A0` | 读数据 | **语义变化：通过 DESC.mode 显式选择地址模式或 Channel 模式** |
| CMD_SETVALUE | `0x80A1` | 写数据 | **语义变化：通过 DESC.mode 显式选择地址模式或 Channel 模式** |
| CMD_NOTIFY | `0x8A00` | 主动上报数据设置（CPU 采样） | 同 V2 |
| CMD_STREAM | `0x8B00` | Stream 类型 DMA 采样设置 | 同 V2 |
| CMD_BUFFER | `0x8C00` | Buffer 类型 DMA 采样设置 | 同 V2 |
| CMD_TRIGGER | `0x8D00` | 保留命令，基础协议触发配置尚未完整实现 | 不作为完整可用功能 |

### 4.2 MCU → 上位机命令 (Device CMD, bit15=0)

| 枚举名 | 命令值 | 说明 |
|:---|:---:|:---|
| CMD_INVALID | `0x0000` | 无效指令 / 版本不兼容 |
| CMD_CONNECT | `0x0001` | 连接握手响应 |
| CMD_GETINFO | `0x0002` | 设备信息响应 |
| **CMD_CHANNEL_LIST** | **`0x0003`** | **Channel 列表响应（新增）** |
| CMD_AUTH_RESPONSE | `0x0005` | 设备认证响应；入口见 `core/monitor_auth.c` |
| CMD_GETVALUE | `0x00A0` | 读数据响应 |
| CMD_SETVALUE | `0x00A1` | 写数据结果 |
| CMD_NOTIFY | `0x0A00` | 主动上报数据 |
| CMD_STREAM | `0x0B00` | Stream 采样数据上报 |
| CMD_BUFFER | `0x0C00` | Buffer 采样数据上报 |
| CMD_TRIGGER | `0x0D00` | 保留的触发响应命令 |

---

## 5. RESULT 状态码

以下为当前状态码，响应时可附加 ACK 位 0x8000；状态码沿用不代表 V2/V3 线格式兼容：

| 枚举名 | 值 | 说明 |
|:---|:---:|:---|
| RESULT_BAD | `0x0001` | 错误指令 |
| RESULT_HEAD_ERR | `0x0002` | 头部信息错误（START/MAGIC/END 不匹配或长度不足） |
| RESULT_VER_ERR | `0x0003` | **协议版本号不兼容**（收到非 V3 帧时返回） |
| RESULT_CRC_ERR | `0x0004` | CRC32 校验错误 |
| RESULT_PAYLOAD_ERR | `0x0005` | PAYLOAD 格式错误 |
| RESULT_GET_ERR | `0x0006` | GET 读取错误 |
| RESULT_SET_ERR | `0x0007` | SET 写入错误 |
| RESULT_DATA_LEN_ERR | `0x0008` | PAYLOAD 数据长度错误 |
| RESULT_DATA_TYPE_ERR | `0x0009` | PAYLOAD 数据类型错误 |
| RESULT_PROFILE_OVERFLOW | `0x000A` | 协议栈缓冲区超限 |
| RESULT_CMD_ERR | `0x000B` | CMD 命令错误 |
| RESULT_CONFIG_ERR | `0x000C` | 配置出错（含内存池不足、STREAM/BUFFER 通道数超过设备上限、采集类型不匹配等） |
| RESULT_RUNNING_ERR | `0x000D` | 运行出错 |
| RESULT_AUTH_ERR | `0x000E` | 设备认证错误 |
| | | |
| RESULT_SUCCESS | `0x00FF` | 操作成功 |
| RESULT_ON | `0x02FF` | 功能已使能 |
| RESULT_OFF | `0x01FF` | 功能已关闭 |
| RESULT_LOSS | `0x0FFF` | 数据丢失告警 |

---

## 6. PAYLOAD 协议

### 6.1 设计原则

V3 Payload 协议的核心设计原则：

1. **显式双模式寻址**：每个描述体通过 MODE 字段独立选择 32bit 内存地址或 16bit Channel ID
2. **描述与数据分离**：采样类帧先排列所有描述体，数据块紧随其后，布局清晰，解析简单
3. **统一描述体**：GET/SET/NOTIFY/STREAM/BUFFER 使用相同的 8 字节描述体；数据布局由 FLAG 明确区分，不再有 V2 的三态 FLAG 切换
4. **无指针字段**：协议帧中所有字段都是值类型，没有指针间接引用

### 6.2 通用 Payload 布局

```
+------------+--------+------------+--------+--------+-------------------+------------+
| PKT_COUNT  | FLAG   | DAT_COUNT  |  FREQ  |  RSVD  |  DESC[PKT_COUNT]  | DATA_AREA  |
|   8bit     | 8bit   |   16bit    | 32bit  | 16bit  | (可变)             | (可变)      |
+------------+--------+------------+--------+--------+-------------------+------------+
```

| 字段 | 大小 | 说明 |
|:---|:---:|:---|
| PKT_COUNT | 8bit | 描述体个数（1~255） |
| FLAG | 8bit | 0 = GET/SET 响应或 SET 请求使用 per-item 布局（DATA紧跟在每个DESC后）；1 = 采样模式（DESC全部在前，DATA统一在尾部） |
| DAT_COUNT | 16bit | 数据点数。GET/SET 固定为 1；采样模式为每帧采样点数 |
| FREQ | 32bit | 采样频率 (Hz)。GET/SET 必须为 0 |
| RSVD | 16bit | 保留 |
| DESC[] | 可变 | 数据描述体数组，每个 8 字节 |
| DATA_AREA | 可变 | 数据区域 |

### 6.3 数据描述体 (data_desc_v3_t) — 支持地址模式和 Channel 模式

```
+--------+--------+------------+--------------+
|  TYPE  |  MODE  |  DATA_LEN  |  ADDR_OR_CH  |
|  8bit  |  8bit  |   16bit    |    32bit     |
+--------+--------+------------+--------------+
```

| 字段 | 大小 | 说明 |
|:---|:---:|:---|
| TYPE | 8bit | 数据类型枚举 |
| **MODE** | **8bit** | **访问模式：`0x00` = 内存地址（中间件直接读写内存），`0x01` = Channel（中间件按注册表自动读写绑定变量，可被 handler 覆盖）** |
| DATA_LEN | 16bit | 单个元素字节数 |
| ADDR_OR_CH | 32bit | **MODE=0（地址模式）：32位内存地址（来自ELF）；MODE=1（Channel模式）：低16位为Channel ID（0~65535），高16位保留** |

> **关键设计**：同一帧中可以混合使用两种模式。例如，上位机可以通过 ELF 获取变量地址使用地址模式，同时也可以通过 Channel ID 访问 App 注册的通道变量。中间件根据 MODE 字段自动路由到正确的处理路径。

### 6.4 FLAG 说明

V3 将 V2 的三态 FLAG (0/1/2) 简化为两态：

| FLAG 值 | 名称 | 使用场景 |
|:---:|:---|:---|
| `0x00` | PAYLOAD_FLAG_PER_ITEM | **GET/SET**：GET 下发只包含 DESC；GET 响应和 SET 请求/响应中每个 DESC 后紧跟一个 DATA 元素 |
| `0x01` | PAYLOAD_FLAG_BLOCK | 采样描述体在前、数据在后；地址 Notify 可交织，通道推送及 Stream/Buffer 地址采样按单变量帧返回 |

### 6.5 各命令 Payload 详解

#### 6.5.1 GETVALUE — 读取数据（地址模式/Channel模式）

**下发（上位机→MCU）：**

```
PKT_COUNT=N  FLAG=0  DAT_COUNT=1  FREQ=0
+--------+--------+----------+--------------+-----+--------+--------+----------+--------------+
| TYPE_0 | MODE_0 | LEN_0    | ADDR/CH_0    | ... | TYPE_N | MODE_N | LEN_N    | ADDR/CH_N    |
+--------+--------+----------+--------------+-----+--------+--------+----------+--------------+
```
DATA_AREA 为空（GET 下发时无 DATA，DESC 连续排列）。

**上报（MCU→上位机）：**

```
PKT_COUNT=N  FLAG=0  DAT_COUNT=1  FREQ=0
+--------+--------+----------+--------------+--------+-----+--------+--------+----------+--------------+--------+
| TYPE_0 | MODE_0 | LEN_0    | ADDR/CH_0    | DATA_0 | ... | TYPE_N | MODE_N | LEN_N    | ADDR/CH_N    | DATA_N |
+--------+--------+----------+--------------+--------+-----+--------+--------+----------+--------------+--------+
```

每个 DESCRIPTOR 后紧跟该变量的当前值（LEN_i 字节）。

**处理流程：**
```
上位机下发 → MCU 解析 DESC.mode：
  mode=0 (地址模式) → 中间件通过 *(type*)addr 直接读取内存（ELF方式，与V2相同）
  mode=1 (Channel模式) → 中间件按 channel 三级分发：
                          1) 已注册 per-channel handler → 调用 handler
                          2) 注册表命中 → 校验类型后直接读绑定变量内存
                          3) 否则 → 全局 get 回调（兼容保留），未注册则返回 RESULT_GET_ERR
  返回数据填入响应帧
```

#### 6.5.2 SETVALUE — 写入数据（地址模式/Channel模式）

**下发（上位机→MCU）：**

```
PKT_COUNT=N  FLAG=0  DAT_COUNT=1  FREQ=0
+--------+--------+--------+--------+--------+--------+--------+-----+--------+--------+--------+--------+
| TYPE_0 | MODE_0 | LEN_0  | ADDR/CH_0 | DATA_0 | TYPE_1 | MODE_1 | LEN_1 | ADDR/CH_1 | DATA_1 | ... |
+--------+--------+--------+--------+--------+--------+--------+-----+--------+--------+--------+--------+
```

**上报（MCU→上位机）：** 同 GETVALUE 上报格式（回读写入后的值以确认）。

**处理流程（V3 vs V2）：**

```
V2: 上位机下发 → MCU 中间件通过内存地址直接 *(uint32_t*)addr = value 写入
V3: 上位机下发 → MCU 解析 DESC.mode：
      mode=0 (地址模式) → 中间件直接 *(type*)addr = value 写入内存，然后回读确认
      mode=1 (Channel模式) → 中间件按 channel 三级分发：
                              1) 已注册 per-channel handler → 调用 handler（副作用写入）
                              2) 注册表命中 → 校验类型后直接写绑定变量内存
                              3) 否则 → 全局 set 回调（兼容保留），未注册则返回 RESULT_SET_ERR
                              → 回读确认值填入响应帧返回
```

#### 6.5.3 NOTIFY / STREAM / BUFFER — 配置与数据

配置载荷使用 `FLAG=1`，10 字节公共头后接连续的 8 字节描述体，不附带样本。启用时 `RESULT=RESULT_ON (0x02FF)`，关闭时为 `RESULT_OFF (0x01FF)`。

- 地址 Notify 按公共头 FREQ 由 CPU 前台轮询采样；DAT_COUNT 建议填 0，实际组包点数由配置计算，不能自行指定固定返回点数。
- 通道变量需要应用主动推送。已注册通道的频率、点数取注册表，未注册 ID 使用请求频率并自动计算点数；不会因为注册就自动读变量采样。
- Stream/Buffer 地址变量使用 FREQ、DAT_COUNT 配置 GPTMR+DMA。

| 数据路径 | 当前返回布局 |
| --- | --- |
| 地址 Notify | 可多变量一帧，数据按采样点、描述体顺序交织 |
| 应用推送通道 | 每通道独立缓存、独立成帧，PKT_COUNT=1，缓冲满或完整数组提交后入队 |
| Stream/Buffer 地址 DMA | 每个地址变量独立成帧，PKT_COUNT=1，多个变量帧依次发送 |

上位机应按每个返回帧的描述体和点数解析，不能假定所有采样帧都是同一个多变量交织布局。

当前 Stream/Buffer 配置函数将 MODE=1 描述体加入应用推送集合，不把通道号作为 DMA 地址，也不自动读取注册变量。通道需应用推送数据，地址变量才由 GPTMR+DMA 采样。因此原文“通道 DMA 读到零填充”不符合当前分流实现。`monitor_report_read_value()` 虽有零填充分支，不能用它代表整个通道路径。

地址 Notify 与推送通道共享 `MONITOR_REPORT_MAXCOUNT` 容量，默认 16；当前 Notify 设置函数忽略添加函数的超限返回值，详见 10.1。Stream/Buffer 地址采样还受 `MONITOR_STREAM_BUFFER_MAXCOUNT` 限制，超出其容量时返回 `RESULT_CONFIG_ERR`。

---

## 7. CMD_CHANNEL_LIST — Channel 发现机制（V3 新增）

### 7.1 概述

V3 新增 `CMD_CHANNEL_LIST` 命令，允许上位机查询 MCU 固件中注册了哪些 Channel。

在 V2 中，上位机必须解析 ELF 文件的符号表才能知道有哪些变量、它们的类型和地址。V3 通过 Channel 列表降低 ELF 依赖；使用 Channel 模式时无需 ELF，使用地址模式时仍可结合 ELF 获取地址。

### 7.2 交互流程

```
上位机                                  MCU
  |                                      |
  |--- CMD_CHANNEL_LIST (0x8003) ------->|
  |    LENGTH=0                          |
  |                                      |
  |<--- CMD_CHANNEL_LIST (0x0003) -------|
  |    PAYLOAD:                          |
  |    COUNT=N                           |
  |    CH_INFO[0..N-1]                   |
```

### 7.3 响应 Payload 格式

```
+--------+-------------------------------------------------+
| COUNT  | CH_INFO[0] | CH_INFO[1] | ... | CH_INFO[COUNT-1] |
| 16bit  |  可变       |            |     |                  |
+--------+-------------------------------------------------+
```

每个 `CH_INFO` 条目：

```
+----------------+--------+--------+--------+--------+--------+
| NAME_LEN       | NAME   |CHANNEL | TYPE   | COUNT  | FREQ   |
| 8bit           | 可变    | 16bit  | 8bit   | 16bit  | 32bit  |
+----------------+--------+--------+--------+--------+--------+
```

| 字段 | 大小 | 说明 |
|:---|:---:|:---|
| NAME_LEN | 8bit | Channel 名称长度（字节），不含 '\0' |
| NAME | NAME_LEN | 注册名称的原始字节，无终止符；最多 63 字节，截断不检查 UTF-8 边界 |
| CHANNEL | 16bit | Channel ID |
| TYPE | 8bit | 数据类型（TYPE 枚举值） |
| COUNT | 16bit | 注册上报点数；0 为自动计算、非零为显式点数；GET/SET 仍访问单个元素 |
| FREQ | 32bit | 默认采样频率 (Hz) |

---

## 8. 数据类型与枚举

### 8.1 TYPE 数据类型枚举（与 V2 兼容）

| 枚举名 | 值 | 大小 (bytes) |
|:---|:---:|:---:|
| TYPE_BOOL | `0x00` | 1 |
| TYPE_UINT8 | `0x01` | 1 |
| TYPE_INT8 | `0x02` | 1 |
| TYPE_UINT16 | `0x03` | 2 |
| TYPE_INT16 | `0x04` | 2 |
| TYPE_UINT32 | `0x05` | 4 |
| TYPE_INT32 | `0x06` | 4 |
| TYPE_UINT64 | `0x07` | 8 |
| TYPE_INT64 | `0x08` | 8 |
| TYPE_FLOAT | `0x09` | 4 |
| TYPE_DOUBLE | `0x0A` | 8 |
| TYPE_UNKNOWN | `0xA0` | 不可用的数据类型 |

> **注意**：V3 仅支持基础类型 (0x00~0x0A)，不再保留 V2 中的数组/结构体预留类型 (0x0B~0x16)。数组通过 COUNT > 1 和 Channel 机制处理。`TYPE_UNKNOWN (0xA0)` 为类型校验失败时的错误标记，不是可用的数据类型。

### 8.2 TRIGGER MODE（保留枚举）

| 枚举名 | 值 | 说明 |
|:---|:---:|:---|
| TRIGGER_MODE_EDGE_BOTH | `0x00` | 双边沿 |
| TRIGGER_MODE_EDGE_RISING | `0x01` | 上升沿 |
| TRIGGER_MODE_EDGE_FALLING | `0x02` | 下降沿 |
| TRIGGER_MODE_LEVEL_LOW | `0x03` | 低电平 |
| TRIGGER_MODE_LEVEL_HIGH | `0x04` | 高电平 |

### 8.3 TRIGGER EXPR（保留枚举）

| 枚举名 | 值 | 说明 |
|:---|:---:|:---|
| TRIGGER_EXPR_AND | `0x00` | AND (&&) |
| TRIGGER_EXPR_OR | `0x01` | OR (\|\|) |

---

## 9. 解析流程（V3 优化）

### 9.1 帧解析状态机

V3 的解析器因为 VER/FRM_LEN 均位于帧头前 8 字节而大大简化。解析器在找到 START+MAGIC 后先检查 VER；如果不是 V3，直接返回 `RESULT_VER_ERR`，不再按 V3 的 FRM_LEN/END/CRC 继续解释：

```
1. 搜索 START(0x4850) + MAGIC(0x4D44)
2. 至少收到 6 字节后检查 VER(offset 4)
   - VER != 0x0003: 返回 RESULT_VER_ERR
3. 至少收到 8 字节后读取 FRM_LEN(offset 6)
   - FRM_LEN 越界: 返回 RESULT_HEAD_ERR / RESULT_PROFILE_OVERFLOW
   - 当前数据不足 FRM_LEN: 等待更多数据
4. 检查 END(FRM_LEN - 2) == 0xA55A
5. 检查 CRC32
6. 检查 CMD 方向 bit15 == 1
7. 处理命令
```

> **V3 优化点**：解析器在确认 VER 后即可读取偏移 6 的 FRM_LEN，无需像 V2 那样等到偏移 28 的 LENGTH 才知道 payload 大小。

### 9.2 Payload 长度计算

```
payload_length = FRM_LEN - 24  (24 = 22字节固定头 + 2字节END)
```

无载荷不代表一定是 ACK：CONNECT、GETINFO、CHANNEL_LIST 请求也可为空。ACK 需检查 RESULT 的最高位。

### 9.3 当前协议常量

| 常量 | 当前值 | 含义 |
| --- | --- | --- |
| MONITOR_PROFILE_VERSION | 3 | 当前协议版本 |
| MONITOR_V3_HEADER_SIZE | 22 | 固定帧头字节数 |
| MONITOR_PROFILE_MIN_SIZE | 22 | 当前兼容别名，表示固定头，不是完整最小帧 |
| MONITOR_V3_MIN_FRAME_SIZE | 24 | 最小完整帧大小 |
| MONITOR_V3_CRC_OFFSET | 12 | CRC 起始偏移 |
| MONITOR_V3_PAYLOAD_OFFSET | 22 | PAYLOAD 起始偏移 |
| MONITOR_PAYLOAD_HDR_V3_SIZE | 10 | 通用载荷头字节数 |
| DATA_DESC_V3_SIZE | 8 | 描述体字节数 |

END 位于 FRM_LEN-2；当前不使用旧文档中的 MONITOR_PROFILE_PAYLOAD_OFFSET / MONITOR_PROFILE_END_OFFSET 作为 V3 常量名。

---

## 10. Channel 架构设计（V3 核心变更）

### 10.1 访问、注册和采集容量

| 用途 | 当前要求 |
| --- | --- |
| 通道发现 | 注册变量才出现在 CHANNEL_LIST 中 |
| 通道 GET/SET | 注册变量自动读写；未注册 ID 必须有 handler 或全局回调，否则失败 |
| 应用推送通道 | 采集请求包含该 ID，且应用调用推送接口；注册表可提供频率和点数 |
| 地址 Notify | CPU 轮询有效地址，不需要通道注册 |
| 地址 Stream/Buffer | GPTMR+DMA 搬运有效地址，不需要通道注册 |

- 协议 PKT_COUNT 为 8 位，表示 1～255 个描述体，不等于固件可同时采样的变量数。
- `MONITOR_CHANNEL_MAXCOUNT` 是发现注册表容量，默认 256，与活动采集容量无关。
- `MONITOR_REPORT_MAXCOUNT` 是单次活动采集配置的内部容量，默认 16，地址 Notify 与推送通道共享。它不是控件、变量树或 GET/SET 变量总数限制，实际值以工程配置为准。
- `MONITOR_STREAM_BUFFER_MAXCOUNT` 是地址 DMA 采样资源上限，由工程配置决定。

**当前实现缺口**：`monitor_channel_add()`、`monitor_notify_add()` 超限时返回错误，但 `monitor_notify_set()` 未检查返回值，可能跳过超出容量的条目而仍继续启动。上位机允许添加或 ACK 成功不代表全部变量已被有效采样。GETINFO 没有单独报告 Notify 的这一容量。

本节如实记录限制与错误传播遗漏，没有宣称固件支持无限变量或已实现完整超限拒绝。源码修复属于独立变更。

### 10.2 Channel 注册表

注册表（`monitor_registry[]`）提供三个用途：
1. **上位机发现**：通过 `CMD_CHANNEL_LIST` 查询，上位机展示可用的 Channel 列表
2. **NOTIFY/STREAM/BUFFER 默认参数**：提供数据类型的 freq（频率）和 count（点数）默认值
3. **自动 SET/GET**：记录绑定变量的地址（addr），中间件据此直接读写内存（上位机可读写）

注册表容量：**256 个**（`MONITOR_CHANNEL_MAXCOUNT = 256`）。

**注册的 Channel 无需 App 回调**——中间件直接按注册表完成 SET/GET。未注册的 Channel ID（0~65535）仍可用于 SET/GET，但需注册 per-channel handler 或全局回调处理。

### 10.3 Notify 采样与推送上报

地址 Notify 在 `monitor_handle()` → `monitor_task_handle()` → `monitor_report_notify_handle()` → `monitor_notify_handle()` 调用链中，按微秒时间差决定是否由 CPU 读取变量，没有使用 GPTMR+DMA 采样变量，轮询负载会影响间隔。

应用推送通道在业务循环或中断中调用 `monitor_channel_add_data()` 追加样本，或用 `monitor_channel_report_array()` 提交整数组；缓冲满后入队，由前台通信任务发送。

- 注册点数非零：按该点数缓存，数组提交点数必须与配置一致。
- 自动点数：当前按 0.1 秒步长尝试凑足 1000 点，最多计算到 0.5 秒。不能统一描述为每 100 ms 上报，具体取决于频率和缓存配置。
- 推送通道当前没有 100 ms 到期发送未满缓冲的逻辑，必须持续推送或提交完整数组。
- 地址 Notify 另有缓冲满、采样抖动和约 100 ms 超时组包机制，不能与推送通道混用解释。
- 通信繁忙或缓冲仍在待发送队列时，推送接口可能返回错误并记录丢失标记，调用方应检查返回值。

传输和采样分开：Notify 由 CPU 获取样本后，UART 可用 DMA 发送协议字节，USB 走 CDC 端点传输，不代表变量采样也使用 DMA。

### 10.4 通道读写接口

普通变量通道**无需实现任何回调**：`MONITOR_DEFINE_GLOBAL_VAR` 注册时绑定变量地址，中间件自动完成 SET/GET（上位机可读写）。只有带副作用的特殊通道才需要注册 handler：

```c
/**
 * @brief 为单个 Channel 注册自定义 get/set handler（分发优先级最高）
 * @param channel   Channel ID (0~65535)
 * @param get_cb    GET 处理函数，可为 NULL（回退到注册表内存读取）
 * @param set_cb    SET 处理函数，可为 NULL（回退到注册表内存写入）
 * @note   monitor_bode / monitor_pulse 组件在启动时自注册，App 无需调用
 */
void monitor_channel_register_handler(uint16_t channel,
                                      monitor_channel_get_cb_t get_cb,
                                      monitor_channel_set_cb_t set_cb);

/**
 * @brief 全局 GET/SET 回调（兼容保留）：未注册通道的最后回退路径
 */
void monitor_channel_register_get_cb(monitor_channel_get_cb_t callback);
void monitor_channel_register_set_cb(monitor_channel_set_cb_t callback);
```

Channel 模式分发顺序：**per-channel handler → 注册表自动内存读写 → 全局回调**。

### 10.5 App 集成示例

```c
// ===== 上层 App 代码 =====

// 变量声明 + 通道注册（变量名即上位机显示名，上位机可读写）
float motor_speed   = 0.0f;  MONITOR_DEFINE_GLOBAL_VAR(motor_speed,   1, float, 10000, 0);
float motor_current = 0.0f;  MONITOR_DEFINE_GLOBAL_VAR(motor_current, 2, float, 10000, 0);
float pid_kp        = 0.0f;  MONITOR_DEFINE_GLOBAL_VAR(pid_kp,       16, float, 0,     0);
float pid_ki        = 0.0f;  MONITOR_DEFINE_GLOBAL_VAR(pid_ki,       17, float, 0,     0);
float ic            = 0.0f;  // 应用计算的第三路样本

// 初始化：只需初始化中间件，无需注册 GET/SET 回调
void app_init(void)
{
    monitor_init();  // 初始化 Monitor 中间件
}

// 上位机 GET/SET 由中间件直接读写注册变量内存。需要副作用读写的通道
// （如 monitor_bode/monitor_pulse）由组件通过
// monitor_channel_register_handler() 自注册 handler。

// 电流环中推送主动上报数据 (在 ISR 中调用, 如 10kHz):
void current_loop_isr(void) {
    // ... 电流环计算 ...
    monitor_channel_add_data(1, &motor_speed);   // CH1: 电机速度 (已注册)
    monitor_channel_add_data(2, &motor_current); // CH2: 电机电流 (已注册)
    monitor_channel_add_data(3, &ic);            // CH3: 未注册通道也可直接上报
}
```

---

## 11. GETINFO 响应

### 11.1 monitor_info_v3_t

```
+--------+--------+-------------------+----------+----------+-----------+-----------+-----------+--------+
|  VID   |  PID   |  MONITOR_VERSION  | MAXSIZE  | MEMSIZE  | MAXCOUNT  | THRESHOLD | CH_COUNT  | MAXCH  |
| 16bit  | 16bit  |      64bit        |  32bit   |  32bit   |   16bit   |   16bit   |   16bit   | 16bit  |
+--------+--------+-------------------+----------+----------+-----------+-----------+-----------+--------+
```

| 字段 | 说明 | V3 变化 |
|:---|:---|:---|
| VID | Vendor ID（`0x34B7` = HPMicro） | 同 V2 |
| PID | Product ID | 同 V2 |
| MONITOR_VERSION | 编译时间 `YYYYMMDDHHMMSS`（由 `__DATE__` 和 `__TIME__` 生成，不是协议版本号） | 同 V2 |
| MAXSIZE | 单帧最大字节数 | 同 V2 |
| **MEMSIZE** | **monitor 内部内存池大小（字节），即 `MONITOR_MEM_SIZE`** | V3 新增。上位机据此在启动 STREAM/BUFFER 前做内存前置校验 |
| **MAXCOUNT** | **单帧可表达的最大采样点数（16 位协议字段上限 `0xFFFF`）；实际可用点数受 MEMSIZE 约束** | V3 新增 |
| THRESHOLD | 当前填 0，不用于报告 Notify 容量 | 保留字段 |
| **CH_COUNT** | **注册的 Channel 总数**（注册表容量 256） | V3 新增 |
| **MAXCH**（原 RSVD） | **STREAM/BUFFER 同时采样的最大通道数**（`MONITOR_STREAM_BUFFER_MAXCOUNT`）。每路 STREAM/BUFFER 变量要占用 1 个 GPTMR 采样触发通道 + 1 个 DMA 通道，因此受平台及工程配置限制；实际值以 GETINFO 返回为准。字段名仍为 `rsvd` | V3 使用原 RSVD 字段。上位机据此在启动 STREAM/BUFFER 前做通道数前置校验；超出上限时设备侧直接返回 `RESULT_CONFIG_ERR` |

> **注意**：CH_COUNT 只反映注册表中注册的 Channel 数量。注册表中的通道由中间件自动完成 SET/GET（绑定变量地址，上位机可读写）；未注册的 Channel ID（0~65535）也可用于 SET/GET，但需注册 per-channel handler 或全局回调处理。
> **注意**：布局自 V3 起在 MAXSIZE 后插入 MEMSIZE/MAXCOUNT，占用 28 字节。上位机解析 GETINFO 时须按此布局读取。

---

## 12. 版本不兼容响应

解析器对 VER!=3 返回 RESULT_VER_ERR，`monitor_task_input_process()` 按当前 V3 格式生成错误 ACK：

| 字段 | 当前值 |
| --- | --- |
| VER | 0x0003 |
| FRM_LEN | 24 |
| CMD | CMD_CONNECT = 0x0001，不是 CMD_INVALID |
| RESULT | RESULT_VER_ERR 加 ACK 位，即 0x8003 |
| INDEX | 0，不复用旧格式序号偏移 |
| PAYLOAD | 空 |

这不表示兼容 V2：固件不返回 V2 帧，V2 上位机也未必能解析这一响应。当前上位机只发送 V3，版本错误或超时后检查版本及连接配置，不发送 V2 回退请求。

---

## 13. V2 → V3 完整变化清单

### 13.1 帧结构变化

| 项目 | V2 | V3 | 收益 |
|:---|:---|:---|:---|
| 帧头大小 | 32 字节（按 PAYLOAD 偏移） | 22 字节 | 减少 10 字节（31.25%） |
| 帧长度字段位置 | 偏移 28（EXTEND2之后） | 偏移 6（MAGIC之后） | 解析器提前 22 字节获知帧大小 |
| EXTEND1 | 4 字节，始终为 0 | 移除 | 节省 4 字节 |
| EXTEND2 | 4 字节，始终为 0 | 移除 | 节省 4 字节 |
| LENGTH | 32bit 独立字段 | 由 FRM_LEN-24 推导 | 节省 2 字节 |
| Payload 起始 | 偏移 32（4字节对齐） | 偏移 22（2字节对齐） | 更早到达 payload |

### 13.2 Payload 变化

| 项目 | V2 | V3 |
|:---|:---|:---|
| 寻址方式 | 32bit 地址（高16位=0xFFFF 为 Channel） | 8bit mode 字段显式区分：mode=0 地址 / mode=1 Channel |
| 地址模式 | 支持（中间件直接读写内存） | **保留支持**（同 V2） |
| Channel 模式 | 仅用于数据上报（NOTIFY/STREAM/BUFFER） | 扩展为完整的 GET/SET/NOTIFY/STREAM/BUFFER |
| Channel ID 与容量 | 旧例程常见注册容量 16，不应理解为仅 4 位通道号 | 0~65535（32bit 字段的低16位），注册容量另行配置 |
| 描述体大小 | 8 字节 + 4 字节指针（data_payload_t） | 8 字节，无指针（data_desc_v3_t） |
| FLAG 模式 | 0/1/2 三态 | 0/1 两态（简化） |
| GET/SET 数据来源 | 仅内存地址 | 地址模式 → 直接读写内存；Channel模式 → 注册表自动读写（handler 可覆盖） |
| Channel 发现 | 无（依赖 ELF 解析） | CMD_CHANNEL_LIST 查询 |

### 13.3 架构变化

| 项目 | V2 | V3 |
|:---|:---|:---|
| ELF 依赖 | 必须解析 ELF 获取变量地址 | ELF 地址模式继续支持；Channel 模式无需 ELF |
| 中间件职责 | 协议解析 + 内存访问 | 协议解析 + 路由（内存直访 / 注册表自动读写 / handler） |
| 双模式共存 | 不支持 | 支持，同一帧可混合地址/Channel 两种模式 |

---

## 14. CRC32 算法

```
多项式：0xBEAF5AA5
初始值：0xFFFFFFFF
校验范围：从 INDEX（偏移 12）到 END（偏移 FRM_LEN-1），含两端
校验位置：偏移 8 的 CRC32 字段
位运算方向：右移；每字节先与 CRC 异或，再累计 8 位
最终异或：无
```

---

## 15. 通信端口配置与采样方式

V3 定义帧字节和命令，不规定固定 UART 波特率、设备 IP 或端口。

| 路径 | 当前实现 |
| --- | --- |
| UART 波特率 | 工程 `MONITOR_UART_BAUDRATE`（或控制台配置）传给 uart_init，上位机需匹配；没有 V3 波特率自动协商 |
| UART DMA | MONITOR_UART_DMA_ENABLE 启用时，DMA 搬运发送缓冲到 THR、RBR 到接收缓冲；接收进度仍由前台轮询。关闭宏时走普通 UART 收发 |
| USB | CDC ACM，调用 usbd_ep_start_read/write；CONFIG_USB_POLLING_ENABLE 启用时由 monitor_handle 轮询 USB 事件及后续发送片段 |
| ENET | TCP 服务端，IP 和端口由工程配置；示例的 192.168.100.10:5001 不是 V3 固定值 |
| Notify 采样 | CPU 轮询地址或应用主动推送通道数据，不使用 GPTMR+DMA 变量采样 |
| Stream/Buffer 地址采样 | GPTMR+DMA，与 UART/USB 收发机制独立 |

USB 控制器内部搬运属于 USB 驱动实现，不能笼统称为与 UART 相同的通用 DMA 通道。协议不按芯片规定 2 Mbps 或 921600，也不提供未经验证的波特率稳定性保证。

---

## 附录 A：V3 帧 C 语言结构体参考

```c
#define MONITOR_PROFILE_VERSION_V3   (3)
#define MONITOR_START_CMD            (0x4850)
#define MONITOR_MAGIC_CMD            (0x4D44)
#define MONITOR_END_CMD              (0xA55A)

// V3 帧头偏移常量
#define MONITOR_V3_HEADER_SIZE       (22)    // START 到 TIMING（含）
#define MONITOR_V3_CRC_OFFSET        (12)    // CRC 校验起始（INDEX）
#define MONITOR_V3_PAYLOAD_OFFSET    (22)    // Payload 起始偏移
#define MONITOR_V3_MIN_FRAME_SIZE    (24)    // 22 头 + 2 END (无 payload)

// Payload 头部 (10 字节)
typedef struct {
    uint8_t  pkt_count;    // 描述体个数 (1-255)
    uint8_t  flag;         // 0=per-item (GET/SET), 1=block (采样)
    uint16_t dat_count;    // 数据点数
    uint32_t freq;         // 采样频率 (Hz)
    uint16_t rsvd;         // 保留
} __attribute__((packed, aligned(1))) monitor_payload_v3_t;

// 数据描述体 (8 字节) — 支持双模式
typedef struct {
    uint8_t  type;         // 数据类型 (DATA_TYPE)
    uint8_t  mode;         // 0=地址 (DESC_MODE_ADDR), 1=Channel (DESC_MODE_CHANNEL)
    uint16_t data_len;     // 单个元素字节数
    uint32_t addr_or_ch;   // mode=0: 32位内存地址; mode=1: channel ID (低16位)
} __attribute__((packed, aligned(1))) data_desc_v3_t;

// GETINFO 响应（28 字节，packed）
typedef struct {
    uint16_t vid;
    uint16_t pid;
    uint64_t monitor_version;  // 编译时间 YYYYMMDDHHMMSS
    uint32_t maxsize;          // 单帧最大字节数
    uint32_t memsize;          // monitor 内部内存池大小（字节）
    uint16_t maxcount;         // 单帧可表达最大采样点数（16bit 字段上限）
    uint16_t threshold;        // 当前为 0
    uint16_t ch_count;         // 注册的 Channel 总数
    uint16_t rsvd;             // 当前为 STREAM/BUFFER 并发通道上限
} __attribute__((packed, aligned(1))) monitor_info_v3_t;
```

## 附录 B：连接与发现说明

| 交互 | 说明 |
| --- | --- |
| CONNECT | V3 空载荷请求，帧长 24，与 CONNECT ACK |
| GETINFO | 查询 28 字节设备能力，包含末尾 rsvd 能力字段 |
| AUTH_CHALLENGE / AUTH_RESPONSE | 按上位机与认证库约定对接，不在本文规定密钥或推断认证成功条件 |
| CHANNEL_LIST | 通道模式查询列表，地址模式仍可加载匹配 ELF |
| GETVALUE / SETVALUE | 按请求/响应的描述体与数据布局处理 |
| NOTIFY / STREAM / BUFFER | 检查 ACK 及实际返回帧，不假定所有路径固定 100 ms 上报或固定多变量交织 |

以上是可用交互说明，不宣称当前上位机严格按此表顺序发送。设备公开命令处理器也没有把 CONNECT 作为统一的状态门禁。

---

## 附录 C：前端适配指南

### C.1 上位机需要适配的关键变更

1. **帧构建**：使用 V3 帧格式（22 字节头），FRM_LEN 在偏移 6
2. **帧解析**：检查 VER == 0x0003，FRM_LEN 用于判断帧边界
3. **CMD_CHANNEL_LIST**：使用通道模式时查询列表；地址模式仍可加载匹配的 ELF
4. **GET/SET Payload**：使用 DATA_DESC_V3 格式，通过 MODE 选择地址或 Channel 寻址
5. **NOTIFY/STREAM/BUFFER Payload**：使用 FLAG=1 + CH_DESC 格式
6. **优先 Channel 发现**：UI 默认显示 Channel ID；需要 ELF 调试时仍可使用 MODE=0 地址模式
7. **版本检查**：只发送 V3，版本不匹配时提示检查并升级，不尝试 V2

### C.2 前端界面变更

| V2 界面 | V3 界面建议 |
|:---|:---|
| 打开 ELF 文件 → 解析变量列表 | 连接设备 → 自动获取 Channel 列表 |
| 表格显示：名称/地址/类型/值 | 表格显示：名称/Channel/类型/值 |
| "地址" 列 | "Channel" 列 |
| 无 Channel 发现 | 启动时自动请求 CHANNEL_LIST |

### C.3 当前版本处理

当前上位机仅编码、解析 V3。版本错误提示检查上位机和固件；超时检查物理连接、设备选择及 UART/网络参数，不回退 V2。比较基础状态码时去除 RESULT 的 ACK 位。

---

## 附录 D：配置常量（常用工程配置，非协议固定值）

| 常量 | 默认值 | 说明 |
|:---|:---:|:---|
| MONITOR_PROFILE_VERSION | 3 | 协议版本号 |
| MONITOR_PROFILE_MAXSIZE | 4096 | 单帧最大字节数 |
| MONITOR_MEM_SIZE | 40960 | 内存池大小 (40KB) |
| MONITOR_REPORT_MAXCOUNT | 16 | 单次活动采集内部容量，Notify 地址与推送通道共享；当前超限错误传播有遗漏 |
| MONITOR_STREAM_BUFFER_MAXCOUNT | 由工程设置，常见 16 或 8 | STREAM/BUFFER 同时采样最大通道数，受平台 DMA 通道数限制；编译期约束 ≤16 且 ≤ MONITOR_REPORT_MAXCOUNT。超限时配置阶段即返回 RESULT_CONFIG_ERR（不会生成永不更新的通道），并通过 GETINFO 的 MAXCH 字段上报给上位机 |
| MONITOR_CHANNEL_MAXCOUNT | 256 | Channel 注册表最大容量 |
| MONITOR_TRIGGER_MAXCOUNT | 16 | 触发条件最大数量 |
| MONITOR_DATA_LIST_MAXCOUNT | 20 | 数据链表最大节点数 |
| MONITOR_RINGBUFFSER_SIZE | 8192 | 接收环形缓冲区大小 |
| MONITOR_UART_BAUDRATE | 工程设置 | 上位机需匹配，不是协议固定值 |
| MONITOR_TCP_LOCAL_PORT | 5001 | TCP 默认端口 |
| MONITOR_REPORT_INTERVAL_DEFAULT_US | 100000 | 配置时间常量，不能推断所有路径固定 100 ms 上报；推送通道按缓冲点数成帧 |
