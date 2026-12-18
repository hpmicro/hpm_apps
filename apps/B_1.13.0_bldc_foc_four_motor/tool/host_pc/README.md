# 四轴 EtherCAT CiA402 · 上位机 + MCU 主站交付说明

**结论先行：本交付完全不依赖 TwinCAT。** 上位机（Python）不再发 ADS，而是通过自定义二进制帧连接一块跑 CherryECAT 的 MCU 主站板；1 ms DC PDO 由 MCU 主站的实时任务下发。本项目四轴从站固件**一行都不用改**。

`ads` / `amstcp` 后端仍然保留，但已降级为 legacy：仅用于对照旧的 TwinCAT NC 环境，交付链路不走它们。

```
PC 上位机（Python 3.10，零第三方依赖）
    │  自定义帧：UART 921600-8-N-1，或 UDP
    ▼
MCU EtherCAT 主站（C / CherryECAT v2.0.1 / FreeRTOS / HPM6800EVK）
    │  EtherCAT 原始帧 · DC-Synchron Sync0 = 1 ms
    ▼
本项目四轴 CiA402 从站（HPM6E80 片内 ESC，Vendor 0x0048504D / Product 0x00000009）
    │  SHARE_RAM IPC（1 ms）→ Core1 16 kHz FOC
    ▼
四轴 BLDC 电机
```

不再需要：TwinCAT XAR 实时核、ADS / AMS Router、NC 轴与 `.tsproj`、实时网卡驱动、授权激活。

---

## 1. 职责边界（先看这个）

| 层 | 运行位置 | 语言 | 实时性 | 职责 |
|---|---|---|---|---|
| 上位机 | Windows 用户态 | Python 3.10 | 无实时要求 | HMI、命令编排、状态日志、轨迹规划与目标表导出 |
| **EtherCAT 主站** | **MCU（HPM6800EVK）** | **C / CherryECAT** | **硬实时，1 ms DC PDO** | 扫描组态、CoE、DC Sync0、CiA402 状态机、WKC 检查、故障收尾 |
| CiA402 从站 + 四轴 FOC | HPM6E80 双核 | C 裸机 | 硬实时 | Core0 = ECAT/CiA402/保护，Core1 = 16 kHz FOC/PWM/ADC/QEI |

ADS 原本就是「按需、异步、读写时刻不确定」的 HMI 通道，周期数据从来不走 ADS。把上位机换成 C 也不会变实时——**决定实时性的是运行层，不是语言**。所以去 TwinCAT 的正确做法是换掉主站，而不是把上位机改写成 C。

## 2. 交付内容

| 目录 | 内容 |
|---|---|
| `tool/host_pc/` | PC 上位机：CLI + Tkinter GUI + `master_backend.py` + 离线自测 |
| `tool/ecat_master/` | MCU 主站固件：`CMakeLists.txt`、`src/`、`inc/`、`protocol.md`、编译说明 |
| 从站 `software/` | **不改动**。ESI、PDO 映射、Sync0、对象字典全部沿用现有固件 |

上位机与 MCU 之间的协议权威定义在 `../ecat_master/protocol.md`；C 侧 `inc/host_protocol.h`、Python 侧 `master_backend.py`、Markdown 三处必须一致，改协议要三处同改并补回归用例。

## 3. 依赖与运行

- Python 3.10（本机 3.10.9 已验证），**不需要 pip 安装任何包**；GUI 用自带 tkinter。
- `master` 后端用 Win32 API 直接操作串口，不加载 `TcAdsDll.dll`；`master-sim` 完全离线。
- 只有 legacy 的 `ads` 后端才需要 TwinCAT 自带的 `C:\TwinCAT\AdsApi\TcAdsDll\x64\TcAdsDll.dll`。

```powershell
cd C:\work\sdk_env_v1.13.0\hpm_apps\apps\bldc_foc_four_motor\tool\host_pc

python selftest.py                                   # 离线自测 78 项，不连设备
python host_app.py status --backend master-sim       # 模拟 MCU 主站，纯只读
python host_app.py status --backend master --serial-port COM3   # 真机主站，纯只读
python host_app.py                                   # tkinter GUI（默认不自动连接）
python host_app.py --cli status --json
```

## 4. 后端

| `--backend` | 链路 | 适用 | 需要 TwinCAT |
|---|---|---|---|
| **`soem`** | PC 直接发 EtherCAT（pysoem + 网卡） | **交付首选路径**：无 MCU、无 TwinCAT | 否 |
| **`master`** / `master-serial` | 串口 → HPM6800EVK MCU 主站 | 备选交付路径（带 MCU 整机） | 否 |
| **`master-udp`** | UDP → MCU 主站 | 备选链路 | 否 |
| **`master-sim`** | 内存模拟主站 | 离线演示、CI、命令序列验证 | 否 |
| `ads` | `ctypes` 调 `TcAdsDll.dll` | legacy：本机旧 TwinCAT NC 对照 | 是 |
| `amstcp` | 纯 Python ADS/AMS over TCP:48898 | legacy：连远端 TwinCAT | 主站侧需要 |
| `sim` | 内存模拟 NC 轴 | legacy：旧逻辑回归 | 否 |

`soem` 通过 `soem_backend.SoemTransport` 实现同样的 `Transport` 接口，底层用 pysoem 直接驱动网卡发 EtherCAT，把每个 NC 命令翻译成四轴 PDO + CiA402 状态机（移植自 `../ecat_master`），**同样零改动切换**。它不需要 HPM6800EVK、也不需要 TwinCAT，PC 上位机本身就是主站。

`master*` 通过 `MasterTransport` 实现与 `ads_backend.py` 相同的 `Transport` 接口（`read` / `write` / `close` / `is_sim`），把 NC 命令语义翻译成桥接协议命令，所以 `controller.py`、`cia402.py`、`motion.py`、GUI、CLI **零改动**即可切换。

新增 CLI 参数：`--serial-port`、`--baud`（默认 921600）、`--udp-host`、`--ifname`（soem 后端网卡，默认自动选 Realtek GbE）。GUI 后端下拉框已含 `soem` / `master` / `master-udp` / `master-sim`。

### 4.1 `soem` 后端注意事项（PC 直连主站）

- **管理员权限**：pysoem 走 Npcap raw socket，必须以管理员身份运行（否则 `open()` 失败）。
- **关闭 TwinCAT**：运行前必须停掉 TwinCAT 系统服务（释放以太网网卡与从站），否则网卡被独占、从站被 TwinCAT 占用，`open()` 会报「网卡被占用」。
- **自动选网卡**：默认自动挑 `Realtek PCIe GbE`；多网卡或指定时用 `--ifname`（Npcap 格式，形如 `\\Device\\NPF_{GUID}`）。
- **DC 1 ms**：`AssignActivate=0x300`、Sync0 = 1 ms，与本项目 IPC / FOC tick 硬对齐；从站侧无需改动。
- **实时性**：Windows 非实时，1 ms 周期有毫秒级抖动，属**演示/调试级**，不适合硬实时闭环。
- 安全原则（移植自 MCU 主站）：WKC 不足 / 从站掉线 / 轴故障 → 清目标速度、置 error、请求 Disable。

## 5. 桥接协议要点（详见 `../ecat_master/protocol.md`）

```
magic(2)=0x4D48  ver(1)=1  cmd(1)  seq(2)  len(2)  payload(len≤256)  crc16(2)
```

全部小端，CRC-16/CCITT-FALSE（初值 `0xFFFF`，多项式 `0x1021`），计算范围含头部不含 CRC 自身。按 magic 重同步。

- 命令：`PING 0x01` / `GET_STATUS 0x02` / `ACK_ERROR 0x03` / `ENABLE 0x04` / `DISABLE 0x05` / **`STOP_ALL 0x06`** / `SET_TARGET 0x07` / `SET_MODE 0x08`。
- 响应：`ACK 0x81` / `STATUS 0x82`（20 Hz 主动推送）/ `NACK 0xFF`。
- `master_status` 固定 **116 B** = 20 B 头 + 4 × 24 B 轴状态；`SET_TARGET` 固定 **34 B** = `mask:u8, mode:u8, pos[4]:i32, vel[4]:i32`。
- `SET_TARGET` 传的是**原始单位**：位置 10000 单位/转、速度 80 单位/(r/s)，NC 里 1 mm = 1 转。换算在上位机侧完成，主站侧另有硬限幅 `|vel|≤8000`、`|pos|≤2e8`。
- **watchdog 500 ms**：上位机断线或卡死，MCU 主站自动清速度给定并去使能，置 `error_flags 0x10`。上位机侧轮询线程按 `poll_interval_s=0.1` 保活。
- **急停永远可用**：`STOP_ALL` / `DISABLE` / `PING` / `GET_STATUS` 任何主站状态下都接受；`ENABLE` / `SET_TARGET` / `SET_MODE` 仅在 `state==OP` 且无严重故障时接受，否则回 `NACK 0x0005`。

## 6. 安全须知（务必读完）

- **上位机和主站都不是安全设备**，硬件急停与电源必须另配；母线欠压/过压、过温、PWM FAULT 等保护仍在从站固件里。
- 启动默认**不连接、只读**；任何写操作都要显式解锁（GUI「解锁运动」/ CLI `--arm`）。
- 运动前检查：错误码为 0、速度 ≤ `max_velocity_mm_s`（默认 5 mm/s ≈ 5 r/s）、时长 ≤ 30 s。
- 运动中轮询状态，一旦报错立即自动收尾。
- 收尾顺序按实机踩坑固化：**Stop → 等停稳 → 零速定位 → Disable**。只 Stop 或只 Disable **不会**清 `0x60FF`，从站会按残留速度继续转；唯一可靠的「已停」判据是 `setVel == 0`（可在 CoE-Online 复核 `0x60FF`）。协议层已让 `STOP_ALL` / `DISABLE` / watchdog 强制写 0。
- CSP 轴（3/4）跳过零速定位：对它发绝对定位无实际运动，反而会留下未完成命令阻塞后续 Start。
- 纯只读会话退出时**不发任何写命令**（避免干扰正在运行的其他程序）；只有发过写命令的会话才在退出时自动收尾。`master` 后端 `close()` 也不发 `STOP_ALL`，让 MCU watchdog 在保活停止后自行收尾。
- 首次测试建议：单轴 0.5～1 r/s 短时运行，验证方向与转速后再逐轴；结束确认 PWM 关闭。

## 7. 命令参考（`master-sim` 可全程离线演练）

```powershell
python host_app.py status --backend master-sim
python host_app.py probe  --backend master-sim                    # 主站状态 / WKC / AL Status / error_flags
python host_app.py ack    --backend master-sim --arm              # 四轴 AckError
python host_app.py enable --backend master-sim --axis 1 --arm     # 三使能（不运动）
python host_app.py jog    --backend master-sim --axis 1 --vel 1 --sec 3 --arm
python host_app.py jog    --backend master-sim --axis 3 --vel 1 --sec 3 --dist 2 --arm
python host_app.py move   --backend master-sim --axis 3 --target 10 --vel 1 --arm
python host_app.py outback --backend master-sim --axis 1 --vel 1 --out 3 --pause 1 --arm
python host_app.py plan   --demo --export demo.csv                # 导出 1 ms 目标表
```

真机把 `--backend master-sim` 换成以下任一即可（**均不依赖 TwinCAT**）：

```powershell
python host_app.py status --backend soem                 # PC 直连主站，纯只读（需管理员 + 关 TwinCAT）
python host_app.py probe  --backend soem                 # 扫描 / AL Status / WKC / 每轴状态
python host_app.py enable --backend soem --axis 1 --arm  # 三使能（不运动）
python host_app.py jog    --backend soem --axis 1 --vel 1 --sec 3 --arm
python host_app.py ack    --backend soem --arm           # 四轴 AckError
# 或带 HPM6800EVK 主站的备选路径：
python host_app.py status --backend master --serial-port COM3
```

`status` 输出每轴 `err / pos(mm) / vel(mm/s) / setVel(mm/s)`。

`plan --demo` 导出的 CSV 列：
`t_ms, a1_pos_mm, a1_vel_mm_s, a1_raw_607A, a1_raw_60FF, a2_..., ...`
其中 `raw_607A` / `raw_60FF` 已按本项目协议换算好，可直接给 CherryECAT 主站按 1 ms 周期消费。

## 8. 配置（`config.json`）

| 段 | 关键项 | 值 / 依据 |
|---|---|---|
| `master` | `serial_port=COM3`、`serial_baud=921600`、`udp_host/udp_port=8817`、`poll_interval_s=0.1`、`timeout_s=0.5`、`watchdog_ms=500` | 桥接链路与保活 |
| `units` | 10000 位置单位/转、80 速度单位/(r/s)、1 mm/转、`S=0.0001` | 《CSV速度单位与TwinCAT参数说明》 |
| `safety` | vmax 5、a 37.5、jerk 56.25、零速定位 0.5 mm/s / 1 mm | 模板首次调试参数 |
| `motion` | NC 周期 10 ms、目标表周期 1 ms | 模板 SAF/SVB 10 ms，PDO/DC 1 ms |
| `soem` | `ifname`（空=自动选 Realtek GbE）、`cycle_us=1000`、`vendor_id=4739149`、`product_code=9` | PC 直连主站参数 |
| `net_id` / `port` / `ads_dll` / `axes` | legacy | 仅 `ads` / `amstcp` / `sim` 后端读取 |

`axes` 的 1/2 = CSV (`0x6060=9`)、3/4 = CSP (`0x6060=8`) 仍被 `master` 后端沿用，用于决定 `mode` 与收尾策略。

## 9. 文件结构

| 文件 | 职责 |
|---|---|
| `host_app.py` | 入口：无参数→GUI，有参数→CLI |
| `cli.py` | 命令行，默认只读，写操作需 `--arm` |
| `gui.py` | tkinter 界面：四轴状态、Jog/定位/急停、速度条、日志 |
| `controller.py` | 安全联锁、命令编排、状态轮询、会话 CSV 日志、`create_transport()` |
| `cia402.py` | CiA402 常量、单位换算、轴状态 |
| **`soem_backend.py`** | **交付首选链路**：pysoem PC 直连主站、`FourAxisStateMachine`、CiA402 状态机（无 TwinCAT/无 MCU） |
| **`master_backend.py`** | **备选交付链路**：CRC/帧编解码、Serial/Udp/Sim 链路、`MasterTransport` |
| `ads_backend.py` | `Transport` 抽象 + `AdsTransport` + `SimTransport`（legacy） |
| `ams_tcp.py` | 纯 Python ADS/AMS over TCP（legacy） |
| `motion.py` | 梯形 / 7 段 S 曲线、四轴时间同步段队列、CSV 导出 |
| `selftest.py` | 离线自测 **95 项**（含 soem 逻辑层 + 主站后端协议与安全联锁） |
| `config.json` | 配置 |
| `logs/` `profiles/` `__pycache__/` | 运行产物（不进 git） |

## 10. 验收状态（可核验）

| 项 | 结果 |
|---|---|
| `python selftest.py` | **通过 78 项，失败 0 项**；含 CRC、帧往返、坏 CRC 拒绝、116 B 状态帧、模拟主站 OP / WKC、速度/位置换算、Stop 清 `0x60FF`、故障态拒绝、AckError、非 OP Disable、CLI/GUI 安全联锁 |
| CLI 冒烟（`master-sim`） | `status` / `probe` / 未加 `--arm` 的 `ack` 被拒（rc=3）/ `plan --demo` 全部符合预期 |
| GUI 冒烟（`master-sim`） | 窗口构造、连接、状态绘制、解锁、断开关闭全通过 |
| C 侧 `-fsyntax-only` | 纯逻辑（状态机 + 协议桥）rc=0；四轴 PDO 映射表（含 CherryECAT 头）rc=0 |
| **MCU 固件完整构建** | `cmake -G Ninja -DBOARD=hpm6800evk -DCMAKE_BUILD_TYPE=release` + `ninja` → **rc=0，106/106** |
| 构建产物 | `demo.elf` 277,568 B、`demo.bin` 118,192 B、`demo.map`、`demo.asm`；FLASH 114,048 B / 16 MB、ILM 16,488 B / 256 KB、DLM 49,648 B / 256 KB |

**尚未实机联调**：MCU 主站固件只做到「编译链接通过」，没有接从站跑过扫描 / OP / WKC / 实际运动。上板验证步骤见 `../ecat_master/README.md`。

## 11. 已知限制

1. **UDP 链路只做了一半**：PC 侧 `UdpLink` 已实现，但 MCU 侧 `host_bridge.c` 当前只挂了 `bridge_io_uart.c`（UART 传输层）。交付默认走串口；要用 UDP 需在 MCU 侧补一个 `bridge_io_udp.c` 并替换 `bridge_uart_io()`，协议层不用改。
2. **1 ms 目标表还没接进 MCU 周期任务**：`motion.export_csv()` 目前只产出 CSV，主站 `four_axis_on_cycle()` 消费的是上位机 `SET_TARGET` 下发的当前目标。要让轨迹表真正按 1 ms 下发，需要把 CSV 预置到主站侧或加流式下发命令。
3. **段队列是保守策略**：「拐角限速 + 每段停稳」，不是连续前瞻。要连续轨迹请接 scatti（Ruckig C99，MIT、jerk 受限、裸机可用）或 Klipper `LookAheadQueue`；前瞻管拐角衔接速度，OTG 管段内速度曲线。
4. **从站侧不变量不能动**：Vendor/Product、对象索引步进 `0x800`、PDO 索引步进 `0x10`、`0x1600/0x1A00` 各 12 B（`0x6060/0x6061` 是 **INT16**，bitlen 16 不是 8）、DC `AssignActivate 0x300` + Sync0 1 ms、`PdoConfig=false`。完整表见 `../ecat_master/protocol.md` 第 6 节。
5. **legacy 后端状态**：`ads` 实机只读验证过；`amstcp` 帧格式已核对但本机 Router 回 `0x12 ERR_PORTDISABLED`，端到端未验证。这两条与交付链路无关。
6. `master_task` 在 `ec_master_start()` 后即退出自身任务，1 ms 周期由 CherryECAT 内部任务驱动；上板需确认该任务的优先级与 DC Sync0 相位是否满足从站 IPC 的 1 ms 对齐要求。

## 12. 与既有脚本 / 文档的关系

- 本上位机把 `C:\work\nc_axis_run.ps1` 与 `C:\work\stress12\monitor.ps1` 里实机验证过的四轴模式差异、零速定位顺序、单位换算固化到 Python 层；旧 PowerShell 脚本保持不动。
- `ads` / `amstcp` 后端保留是为了让旧 TwinCAT 环境的只读探测和回归仍可跑，不参与交付。
- 本项目 `software/` 产品代码、`doc/` 设计文档与使用说明**未因本交付做任何修改**。
