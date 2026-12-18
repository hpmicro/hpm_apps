# CSV 速度单位与 TwinCAT 参数说明

## 单位约定

本固件 QEI/RS485 统一约定：位置 0x6064/0x607A 每转 10000 单位；速度 0x60FF/0x606C 每 r/s 为 80 个原始单位。源码仅有 `MOTOR_CIA402_VELOCITY_UNITS_PER_RPS` 一个速度单位宏，不随电机类型切换。机械设计示例为 1 转 = 1 mm。因此：5 mm/s = 5 r/s；位置移动 100 mm = 100 转。RS485 已有实测结果，QEI 待硬件到位后实机回归，旧 QEI 主站配置必须重新核对。

CSV 的目标速度来自主站，可能包含位置误差补偿，不能假定始终等于用户设定的轨迹速度。CSP 以目标位置为主要命令；以下公式说明 DS402 速度输出路径，不是 CSP 位置换算公式。

## 计算公式

本机 TwinCAT 3.1.4610.0、驱动类型 16、编码器类型 19 的速度路径，忽略方向符号、限幅和瞬态滤波：

```text
Q = 139.8101333333 × 60 × Kv / [S × (M + 1)]
RawVelocity ≈ trunc(Vout × Q)

S = 位置比例分子 / 位置比例分母
M = Encoder Sub Mask（单圈子掩码）
Kv = Output Scaling Factor (Velocity)
Vout = 进入驱动换算路径的速度，单位 mm/s
Q = 原始速度单位 / (mm/s)

本模板：
Q = 139.8101333333 × 60 × 1 / [0.0001 × (1048575 + 1)]
  ≈ 80

固件机械速度 = RawVelocity / 80，单位 r/s
```

速度正负方向还受主站和固件的方向设置影响。最终 DINT 存在整数截断/限幅，所以接近 5 mm/s 的命令不一定恰好为 400。

## 参数说明表

界面通常在轴的 Parameter 页中选择 Encoder/Drive 参数，或从树节点 Enc/Drive 打开。不同 TwinCAT 版本的页签、参数名称和高级参数显示可能不同；以下同时提供工程 XML 字段及只读核对地址。

| 参数 | 本模板值 | 含义和来源 | 界面/工程字段 | 是否可修改及注意事项 |
|---|---:|---|---|---|
| 139.8101333333 | 固定 | 本机 DS402 驱动速度输出路径的内置常数 | 无普通轴参数入口 | 不能通过普通轴参数修改；不是 CiA402 统一规定值 |
| 60 | 固定 | 驱动内部的每秒/每分钟换算因子 | 无普通轴参数入口 | 不应作为调参项 |
| 位置比例分子 | 0.0001 | 将原始位置计数换成 mm | Enc：Scaling Factor Numerator；`EncPara.ScaleFactorNumerator` | 可以；修改会影响位置和速度单位，不要用它单独调速度 |
| 位置比例分母 | 1 | 与分子组成 S | Enc：Scaling Factor Denominator；`EncPara.ScaleFactorDenominator` | 可以；必须与固件位置单位及机械比例匹配 |
| S | 0.0001 mm/count | 分子/分母的计算结果 | Encoder Scaling Factor | 由上述两项决定 |
| 单圈子掩码 M | 1048575，0xFFFFF | DS402 速度换算用的单圈范围参数 | 高级 Encoder Sub Mask；`EncPara/Inc.RefSoftSyncMask` | 可以配置；本模板显式固定，不能当成真实 RS485 编码器分辨率 |
| M+1 | 1048576 | 由子掩码得出的计数范围 | 不是另一个独立参数 | 修改 M 会影响速度换算，也可能影响软件参考标记/回零，不能孤立调整 |
| 速度输出比例 Kv | 1 | 对驱动速度命令缩放 | Drive：Output Scaling Factor (Velocity)；`DrvPara/Analog.VeloScale` | 可以；匹配速度协议单位的主要入口 |
| 位置输出比例 | 1 | 当前位置输出通常采用编码器比例 | Drive：Output Scaling Factor (Position)；`PosScale` | 保持 1；不要依赖此参数改变 CSP 位置单位 |
| 总位置掩码 | 0xFFFFFFFF | 整体原始位置值的范围 | Encoder Mask；`EncPara.MaxCount` | 与 M 不同，不代入上述公式 |
| 编码器类型 | 19 | CANopen DS402/MDP513 | EncType | 变更类型后需重新确认换算路径 |
| 驱动类型 | 16 | CANopen DS402/MDP742 | DrvType | 变更类型后公式不保证适用 |
| Reference Velocity | 原基线 2200 | 主要用于部分模拟驱动缩放 | Drive：Reference Velocity | 不参与本模板 DS402 速度单位换算；不能靠修改它解决 80 的匹配 |
| NC 周期 | 10 ms | SAF/SVB 调度周期 | NC Task Cycle Time | 影响控制动态，但不参与上述固定速度比例公式 |
| 编码器读取频率 | 16 kHz | MCU 固件参数 | 固件源码宏，不在 NC 参数中 | 支持的其他频率由固件选择，不改变约定的 EtherCAT 速度单位 |
| 机械比例 L | 1 mm/rev | 客户机械设计 | 配合位置比例与驱动缩放配置 | 修改后位置与速度两侧都需要重新匹配 |

## 更换机械比例时

令 L 为 mm/rev，P 为固件位置单位/rev（本固件 P=10000），U 为固件速度原始单位/(r/s)（本配置 U=80）：

```text
S = L / P
期望 Q = U / L
Kv = (U / L) × S × (M + 1) / (139.8101333333 × 60)
```

因此机械比例改变时，只要同时正确配置 S、保持 P/U/M 的协议约定，就可以按公式算出速度输出比例，而不应靠运行后的补偿量猜测。以上只适用于本次确认的 DS402 换算路径。

## 首次连接核对

1. 禁用全部轴，检查 EncType=19、DrvType=16、S=0.0001、M=0xFFFFF、Kv=1。
2. 核对 Axis 1/2 CSV 与 Axis 3/4 CSP 的模块及 PDO 映射。
3. 单轴低速短测，观测原始命令、机械转速、位置变化。Vout 约 1 mm/s 时原始速度应约 80；约 5 mm/s 时应约 400。
4. 原始命令随位置补偿波动是可能的；不能仅以最终稳态转速判断单位匹配。
5. 测试结束 Stop、Disable；不靠停 CPU 停电机。

## 可选 ADS 只读核对

NC 端口 501，索引组 `0x4000 + AxisID`，AxisID 为 NC 内部 ID（本模板 1～4）：

| 偏移 | 数据类型 | 参数 |
|---|---|---|
| 0x10023 | LREAL | 位置比例分子 |
| 0x10024 | LREAL | 位置比例分母 |
| 0x10006 | LREAL | S |
| 0x10108 | UDINT | M，单圈子掩码 |
| 0x10015 | UDINT | 总位置掩码 |
| 0x30105 | LREAL | Kv |
| 0x10003 | UDINT | 编码器类型 |
| 0x30003 | UDINT | 驱动类型 |

客户不要直接在线写 ADS 参数；在禁用轴的配置阶段修改工程并按 TwinCAT 流程激活，随后读回确认。

参考：[Beckhoff Position and Velocity Scaling](https://infosys.beckhoff.com/content/1033/tf50x0_tc3_nc_ptp/3443848843.html)、[NC ADS 参数](https://infosys.beckhoff.com/content/1033/tc3_ads_intro/713092619.html)。详细定位证据另见工程 doc 中《CSV速度单位80来源与客户配置说明_2026-10-12》。
