# MCU EtherCAT 主站固件（去 TwinCAT 交付件）

**作用**：在一块带通用 ENET MAC 的 MCU 板上跑 CherryECAT 主站，用 1 ms DC-Synchron PDO 直接驱动本项目四轴 CiA402 从站，彻底替代 TwinCAT XAR / NC 轴 / ADS。

```
PC 上位机 --(UART 921600 自定义帧)--> 本固件 --(EtherCAT DC Sync0 1 ms)--> 四轴从站
```

- 从站固件**不需要改动**：片内 ESC 继续做从站，PDO 映射、DC 配置、对象字典全部沿用现有 ESI。
- 主站必须用**通用 ENET MAC + 软件主站栈**；HPM6E80 的片内 ESC 只能做从站，不能反过来当主站。
- 1 ms 周期 PDO 由 CherryECAT 实时任务驱动；上位机桥接跑在低优先级 FreeRTOS 任务（`bridge_task` 优先级 3），不阻塞周期任务。

---

## 1. 硬件要求

| 项 | 要求 |
|---|---|
| 主站板 | 带通用 ENET MAC 的 HPM 板，构建目标为 `hpm6800evk`（HPM6880，RGMII + RTL8211） |
| 网络 | 主站板 ENET 口 → 从站 ESC **IN** 口，直连网线；线型拓扑下游接更多从站时从 OUT 口级联 |
| 上位机链路 | 一路空闲 UART（默认自动选 `BOARD_APP_UART_BASE` / `BOARD_UART1_BASE` / `BOARD_CONSOLE_UART_BASE`），921600-8-N-1 |
| 从站 | HPM6E80 四轴板，48 V 供电，ESI `ECAT_FOE_CIA402_MOTOR_FOUR.xml` |

`hpm6800evk` 板级 CMakeLists 只支持 RGMII + RTL8211；换成 RMII 板时须同时换 `-DBOARD=xxx` 并传 `-DEC_ENET_INF=RMII`。

## 2. 编译（本机已验证）

工具链用 SDK 自带，不需要系统装 cmake / ninja / gcc：

| 工具 | 路径 |
|---|---|
| cmake | `C:\work\sdk_env_v1.13.0\tools\cmake\bin\cmake.exe` |
| ninja | `C:\work\sdk_env_v1.13.0\tools\ninja\ninja.exe` |
| gcc | `C:\work\sdk_env_v1.13.0\toolchains\rv32imac_zicsr_zifencei_multilib_b_ext-win\bin\riscv32-unknown-elf-gcc.exe` |

```powershell
$env:HPM_SDK_BASE            = "C:\work\sdk_env_v1.13.0\hpm_sdk"
$env:GNURISCV_TOOLCHAIN_PATH = "C:\work\sdk_env_v1.13.0\toolchains\rv32imac_zicsr_zifencei_multilib_b_ext-win"
$env:PATH = "C:\work\sdk_env_v1.13.0\tools\cmake\bin;C:\work\sdk_env_v1.13.0\tools\ninja;$env:PATH"

$SRC   = "C:\work\sdk_env_v1.13.0\hpm_apps\apps\bldc_foc_four_motor\tool\ecat_master"
$BUILD = "C:\work\_ecm_build"

cmake -G Ninja -S $SRC -B $BUILD -DBOARD=hpm6800evk -DCMAKE_BUILD_TYPE=release
ninja -C $BUILD
```

`-DCMAKE_BUILD_TYPE` 只允许 `debug` / `release`（SDK 要求）。`HPM_BUILD_TYPE` 默认 `flash_sdram_xip`，链接脚本是 `hpm_sdk/soc/HPM6800/HPM6880/toolchains/gcc/flash_sdram_xip.ld`。

### 编译期三个必须注意的点

1. **`CONFIG_EC_PER_SM_MAX_PDOS=4`**：官方 `ethercat_master` 的 `ec_config.h` 默认是 3，而本项目**一个从站 = 四根轴**，SM2 挂 4 个 RxPDO、SM3 挂 4 个 TxPDO，不改会截断第 4 轴。命令行定义与 `inc/ec_config.h` 双保险（SES / 手工 gcc 构建也不会漏）。
2. **`RGMII` 宏**：`middleware/cherryecat/port/netdev_hpmicro.c:13` 用 `#if !defined(RMII) && !defined(RGMII)` 强制指定接口，否则 `#error`。但 SDK 1.13.0 的 `hpm6800evk` 板级 CMakeLists 只定义 `HPM_ENET_RGMII=1`，名字不配套；若不补，代码会落到 RMII 分支引用该板根本不存在的 `BOARD_ENET_RMII`。因此 `CMakeLists.txt` 显式 `-D${EC_ENET_INF}=1`，`inc/ec_config.h` 里也按 `HPM_ENET_RGMII` 做了兜底映射。
3. **`inc/ec_config.h` 必须在头文件搜索路径里**：`ec_master.h:14` 强制 `#include "ec_config.h"`，靠 `sdk_inc(inc)` 提供。同样从官方例程复制过来的 `FreeRTOSConfig.h` / `csh_config.h` / `shell.h` / `cia402_def.h` 也在该目录。

### 已验证结果（2026-11-13）

```
=== configure rc=0 ===   hpm_sdk: 1.13.0  Board: hpm6800evk  ENet PHY: RTL8211
=== ninja build rc=0 === 106/106  Linking C executable output\demo.elf
           FLASH: 114048 B / 16 MB    0.68%
             ILM:  16488 B / 256 KB  6.29%
             DLM:  49648 B / 256 KB 18.94%
```

产物：`output/demo.elf`（277,568 B）、`output/demo.bin`（118,192 B）、`output/demo.map`、`output/demo.asm`。
另有 `iar_embedded_workbench/`、`segger_embedded_studio/` 工程文件生成；configure 提示本机找不到 openocd，SES 调试配置需手工补。

**编译通过 ≠ 实机可用**：尚未接从站验证扫描、AL 状态机、WKC、DC 相位与实际运动。

## 3. 目录结构

| 文件 | 职责 |
|---|---|
| `CMakeLists.txt` | 工程配置、编译宏、源文件清单 |
| `protocol.md` | **协议权威定义**（改协议时三处同改） |
| `inc/host_protocol.h` | C 侧帧格式、命令码、`master_status` / `axis_status` / `set_target` 结构体 |
| `inc/master_config.h` | 从站 Vendor/Product、对象与 PDO 步进、1 ms 周期、DC `0x300` |
| `inc/cia402_four_axis.h` | 四轴状态机与 12 B RxPDO / TxPDO 结构 |
| `inc/host_bridge.h` | 桥接 I/O 回调接口（读写 + 毫秒时钟） |
| `inc/ec_config.h` | CherryECAT 配置（照抄官方，改 PDO 数量与 RGMII 兜底） |
| `src/four_axis_pdo.c` | 四轴 `ec_sync_info_t` 映射表：SM2/SM3 各 4 个 PDO，48 B 过程映像 |
| `src/cia402_four_axis.c` | CiA402 状态机、1 ms 给定下发、限幅、watchdog、安全收尾 |
| `src/host_bridge.c` | 帧解析、命令分发、ACK/NACK、watchdog 清除、20 Hz 状态推送 |
| `src/bridge_io_uart.c` | HPM SDK UART 传输层（换 UDP / USB CDC 只替换这一层） |
| `src/main.c` | 入口：板级初始化、组态从站、DC 配置、`ec_master_start()`、两个 FreeRTOS 任务 |

`host_bridge_io_t` 只依赖 `read` / `write` / `time_ms` 三个回调，物理层可替换，协议层不动。

## 4. 从站侧不变量（改动前必查）

| 项 | 值 | 依据 |
|---|---|---|
| Vendor / Product | `0x0048504D` / `0x00000009` | ESI `ECAT_FOE_CIA402_MOTOR_FOUR.xml` |
| 对象索引步进 | `0x800` / 轴 | `software/core0/ecat/SSC/Src/cia402appl.c` |
| PDO 索引步进 | `0x10` / 轴 | 同上，`0x1600 + 0x10*n` / `0x1A00 + 0x10*n` |
| RxPDO `0x1600` | `u16 + i32 + i32 + i16` = 12 B | `cia402appl.h` 的 `TCiA402PDO1600` |
| TxPDO `0x1A00` | `u16 + i32 + i32 + i16` = 12 B | `cia402appl.h` 的 `TCiA402PDO1A00` |
| 四轴过程映像 | 输出 48 B / 输入 48 B | 4 × 12 |
| DC | `AssignActivate 0x300`（DC-Synchron），Sync0 = **1 ms** | ESI `<Dc>`、`cia402appl.c:2121` |
| CoE | `PdoConfig=false`（映射固定）、`CompleteAccess=true` | ESI `<Mailbox>` |

两点容易踩坑：

- `0x6060` / `0x6061` 在从站结构体里是 **INT16**，PDO 映射 bitlen 必须是 16，不是 8。
- 官方 `apps/ecat_master_motor_control` 是**单轴**例程，`0x1600` 只填 3 个 entry，不能直接套到本项目。
- 从站 `cia402appl.c:2121` 会读 ESC 的 Sync0 周期自适应，但本项目 Core0 的 IPC 双相位与 1 ms FOC tick 硬对齐，**实际必须配 1 ms + DC Sync0**，改周期会破坏跟随误差预算。

## 5. 桥接协议摘要

完整定义见 `protocol.md`；`inc/host_protocol.h`（C）、`tool/host_pc/master_backend.py`（Python）、`protocol.md` 三处必须逐字节一致。

```
magic(2)=0x4D48  ver(1)=1  cmd(1)  seq(2)  len(2)  payload(len≤256)  crc16(2)
```

小端；CRC-16/CCITT-FALSE（初值 `0xFFFF`，多项式 `0x1021`），范围为头部 + payload，不含 CRC 自身；按 magic 重同步。

- PC→MCU：`PING / GET_STATUS / ACK_ERROR / ENABLE / DISABLE / STOP_ALL / SET_TARGET / SET_MODE`。
- MCU→PC：`ACK 0x81` / `STATUS 0x82`（20 Hz 主动推送）/ `NACK 0xFF`。
- `master_status` 116 B = 20 B 头 + 4 × 24 B `axis_status`；`SET_TARGET` 34 B = `mask:u8, mode:u8, pos[4]:i32, vel[4]:i32`，**原始单位**（位置 10000/转、速度 80/(r/s)）。
- **500 ms watchdog**：无有效命令即 `STOP_ALL`（控制字清零 + 速度给定清零 + 去使能）并置 `0x10`。上位机须至少每 200 ms 发一次 `GET_STATUS` / `PING`。
- **急停永远可用**：`STOP_ALL` / `DISABLE` / `PING` / `GET_STATUS` 在任何主站状态下都接受；运动命令仅在 `state==OP` 且无严重故障时接受。
- 只 Stop 不清 `0x60FF` 会让从站继续转——这是实机踩过的坑，所有收尾路径都强制把速度给定写 0。

## 6. 烧录与接线

1. `cmake` configure 用的是 `flash_sdram_xip`，烧录 `output/demo.bin` 到 flash XIP 区；**烧录地址以 `flash_sdram_xip.ld` / 板级 bootheader 为准**，用 SES、J-Flash 或 SDK 的烧录工具，不要用 RAM 工程的方式直接 load elf。
2. 主站板 ENET 口接从站 **IN** 口；从站先上 48 V 并确认 ESC 链路灯正常。
3. 主站板 UART 接 PC，记下 COM 号，与 `tool/host_pc/config.json` 的 `master.serial_port` 一致（默认 `COM3`）。
4. 串口同时是调试控制台，启动应看到：
   ```
   [MASTER] four-axis EtherCAT master, no TwinCAT required
   [MASTER] waiting for slaves... count=...
   [MASTER] OP, 1 slave(s), 1 ms DC-Sync active
   ```

## 7. 上板联调步骤（低速起步，务必按序）

1. **离线演练**：先在 PC 上跑 `python host_app.py status --backend master-sim`，确认命令序列与安全联锁。
2. **不接电机只读上电**：确认串口打印进入 OP，`slave_count=1`。若 `[MASTER] no slave found`，先查网线、从站供电、ESC 口方向。
3. **只读探测**：`python host_app.py status --backend master --serial-port COM3` 与 `probe`，核对 `state=4 (OP)`、`wkc_actual == wkc_expected`、`error_flags=0`、`al_status` 正常。
4. **清故障**：四轴一起 `ack --arm`（历史上蓝屏后残留 `17510 / 0x4466`，先 AckError，不要急着复位 MCU）。
5. **单轴低速**：`enable --axis 1 --arm` → `jog --axis 1 --vel 0.5 --sec 2 --arm`，验证方向与转速，再逐轴。
6. **收尾**：确认 `setVel == 0`、Disable、PWM 关闭。急停走 GUI 按钮或 `STOP_ALL`；断线时 watchdog 会自动收尾。

**主站固件不是安全设备**：硬件急停、母线欠压/过压、过温、PWM FAULT 保护仍在从站固件里；桥接协议只是命令通道。

## 8. 未完成 / 待验证

1. **未实机联调**：扫描、AL 状态机、WKC、DC Sync0 相位、实际运动均未在硬件上验证；`master_task` 在 `ec_master_start()` 后即删除自身任务，需上板确认 CherryECAT 内部周期任务的优先级与相位满足从站 1 ms IPC 对齐。
2. **UDP 传输层未实现**：PC 侧 `UdpLink` 已就绪，MCU 侧只有 `bridge_io_uart.c`；需补 `bridge_io_udp.c` 并替换 `bridge_uart_io()`，协议层不改。
3. **1 ms 轨迹表未接入**：`tool/host_pc/motion.py` 目前只导出 CSV，主站周期任务消费的是 `SET_TARGET` 当前目标；要连续轨迹需把目标表预置到主站或加流式下发命令，并接 scatti / Klipper 式前瞻。
4. 多从站级联时中间节点掉电会导致下游失联、WKC 不足；当前 `four_axis_on_cycle()` 在映像长度不符 / WKC 不足 / 轴故障 / 上位机失联时统一清零输出映像并写 0 速度给定，属于整机保护策略，是否需要「单轴停 / 全停可切换」需另行拍板。
