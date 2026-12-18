# 上位机 ↔ MCU 主站桥接协议 v1

本文件是权威定义。`inc/host_protocol.h`（C）与 `tool/host_pc/master_backend.py`（Python）必须与之逐字节一致。修改协议时三处同改，并在两侧自测里加一条回归用例。

## 1. 为什么有这个协议

去 TwinCAT 之后，上位机不能再发 ADS。它只负责界面、轨迹规划和命令编排；**1 ms 周期 PDO 由 MCU 上的 CherryECAT 主站下发**。本协议就是上位机把"想让电机做什么"告诉主站的通道，物理层默认是一路空闲 UART（921600-8-N-1），也可换成 UDP / USB CDC —— `host_bridge.c` 只依赖读写回调。

## 2. 帧格式

全部小端，无转义、无分包。单位字节：

| 偏移 | 字段 | 类型 | 说明 |
|---|---|---|---|
| 0 | `magic` | u16 | 固定 `0x4D48`，线上字节序 `48 4D` |
| 2 | `ver` | u8 | 固定 `1` |
| 3 | `cmd` | u8 | 命令码，见第 3 节 |
| 4 | `seq` | u16 | 请求序号，响应原样回显 |
| 6 | `len` | u16 | `payload` 长度，最大 256 |
| 8 | `payload` | u8[len] | 命令相关数据 |
| 8+len | `crc16` | u16 | CRC-16/CCITT-FALSE |

CRC 参数：初值 `0xFFFF`，多项式 `0x1021`，无反射、无最终异或；计算范围为偏移 0 到 `8+len-1`（含头部、不含 CRC 自身）。帧总长 `10 + len`。

接收端按 `magic` 重同步：任何时刻出现 `48 4D` 都重新开始收帧；`ver` 错或 `len > 256` 立即丢弃整帧。

## 3. 命令码

### PC → MCU

| cmd | 名称 | payload | 说明 |
|---|---|---|---|
| `0x01` | `PING` | 空 | 连通性探测 |
| `0x02` | `GET_STATUS` | 空 | 拉取主站 + 四轴状态 |
| `0x03` | `ACK_ERROR` | `mask:u8` | 轴故障复位（`0x0080` 脉冲 20 ms） |
| `0x04` | `ENABLE` | `mask:u8, mode:u8` | CiA402 使能序列，mode = 8(CSP)/9(CSV) |
| `0x05` | `DISABLE` | `mask:u8` | 去使能并清速度给定 |
| `0x06` | `STOP_ALL` | 空 | **急停**：四轴速度给定清零 + 去使能 |
| `0x07` | `SET_TARGET` | 见下 | 下发四轴目标 |
| `0x08` | `SET_MODE` | `mask:u8, mode:u8` | 改运行模式 |

`mask` 的 bit0..bit3 对应轴 0..3，`0x0F` 表示四轴全选。

`SET_TARGET` payload 固定 34 字节：

| 偏移 | 字段 | 类型 |
|---|---|---|
| 0 | `mask` | u8 |
| 1 | `mode` | u8 |
| 2..17 | `pos[4]` | i32 × 4，`0x607A` 原始单位 |
| 18..33 | `vel[4]` | i32 × 4，`0x60FF` 原始单位 |

**单位是原始值，不是 mm / mm·s⁻¹**。换算在上位机侧完成：位置 10000 单位/转，速度 80 单位/(r/s)，NC 里 1 mm = 1 转。主站侧另有硬限幅 `|vel| ≤ 8000`、`|pos| ≤ 2e8`。

### MCU → PC

| cmd | 名称 | payload |
|---|---|---|
| `0x81` | `ACK` | `origin_cmd:u8` + 可选数据 |
| `0x82` | `STATUS`（主动推送，20 Hz） | `master_status`（116 字节） |
| `0xFF` | `NACK` | `errcode:u16, origin_cmd:u8` |

`GET_STATUS` 的 ACK 为 `origin_cmd` + 116 字节 `master_status`。
`PING` 的 ACK 为 `origin_cmd` + 8 字节 `[ver, 'H','P','M','4','A','X','S']`。

NACK 错误码：`0x0001` CRC 错、`0x0002` 帧格式错、`0x0003` 未知命令、`0x0004` payload 长度错、`0x0005` 主站不在 OP、`0x0006` 忙。

## 4. `master_status`（116 字节）

头部 20 字节：

| 偏移 | 字段 | 类型 |
|---|---|---|
| 0 | `state` | u8 |
| 1 | `slave_count` | u8 |
| 2 | `wkc_expected` | u16 |
| 4 | `wkc_actual` | u16 |
| 6 | `reserved` | u16 |
| 8 | `cycle_count` | u32（1 ms 计数） |
| 12 | `al_status` | u32 |
| 16 | `error_flags` | u32 |

`state`：`0` IDLE、`1` SCANNING、`2` PREOP、`3` SAFEOP、`4` OP、`5` FAULT。

`error_flags` 位：`0x01` 无从站、`0x02` WKC 不足、`0x04` AL Status 异常、`0x08` 链路断、`0x10` 上位机命令超时（已自动收尾）、`0x20` 轴故障。

随后 4 个 `axis_status`，每个 24 字节，按轴 0..3 顺序：

| 偏移 | 字段 | 类型 |
|---|---|---|
| 0 | `statusword` | u16（`0x6041`） |
| 2 | `mode_display` | i8（`0x6061`） |
| 3 | `flags` | u8：bit0 已请求使能、bit1 故障、bit2 目标到达 |
| 4 | `actual_pos` | i32（`0x6064`，原始） |
| 8 | `actual_vel` | i32（`0x606C`，原始） |
| 12 | `target_pos` | i32（`0x607A`，原始） |
| 16 | `target_vel` | i32（`0x60FF`，原始） |
| 20 | `error_code` | u16 |
| 22 | `reserved` | u16 |

## 5. 时序与安全约定

1. **半双工请求-响应**：上位机发一帧、等一帧 ACK；同时接受 `0x82` 主动状态帧刷新缓存。串口上不要并发发帧。
2. **watchdog**：主站每 1 ms 累加一次超时计数；超过 **500 ms** 没收到任何有效命令，立即 `STOP_ALL`（控制字清零 + 速度给定清零 + 去使能）并置 `0x10` 标志。上位机必须至少每 200 ms 发一次 `GET_STATUS` 或 `PING` 保活。
3. **急停永远可用**：`STOP_ALL`、`DISABLE`、`PING`、`GET_STATUS` 在任何主站状态下都接受；`ENABLE` / `SET_TARGET` / `SET_MODE` 仅在 `state == OP` 且无严重故障时接受，否则回 `NACK 0x0005`。
4. **保留既有实机经验**：只 Stop 不清 `0x60FF` 会让从站继续转。本协议里 `STOP_ALL` / `DISABLE` / watchdog 都强制把速度给定写 0；上位机侧原有的「Stop → 等停稳 → 零速定位 → Disable」收尾顺序仍然保留。
5. **主站不是安全设备**：硬件急停、母线欠压/过压、PWM FAULT 等保护仍在从站固件里，本协议只是命令通道。

## 6. 从站侧不变量（改动前必查）

| 项 | 值 | 依据 |
|---|---|---|
| Vendor / Product | `0x0048504D` / `0x00000009` | ESI `ECAT_FOE_CIA402_MOTOR_FOUR.xml` |
| 对象索引步进 | `0x800` / 轴 | `cia402appl.c:120`、`:2619` |
| PDO 索引步进 | `0x10` / 轴 | `cia402appl.c:1990` |
| RxPDO `0x1600` 布局 | u16 + i32 + i32 + i16 = 12 B | `cia402appl.h:544` |
| TxPDO `0x1A00` 布局 | u16 + i32 + i32 + i16 = 12 B | `cia402appl.h:513` |
| 四轴过程映像 | 输出 48 B / 输入 48 B | 4 × 12 |
| DC | `AssignActivate 0x300`，Sync0 = 1 ms | ESI `<Dc>`、`cia402appl.c:2121` |
| CoE | `PdoConfig=false`（映射固定）、`CompleteAccess=true` | ESI `<Mailbox>` |

**注意**：`0x6060` / `0x6061` 在从站结构体里是 **INT16**，PDO 映射的 bitlen 必须是 16，不是 8。官方 `ecat_master_motor_control` 例程是单轴、且 `0x1600` 只填了 3 个 entry，不能直接套用到本项目。
