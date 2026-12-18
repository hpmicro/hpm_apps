# HPM Apps 工程命名规则

本目录下每个子目录都是一个独立工程。目录名同时承载 **分类** 和 **适配的 SDK 版本**，方便在资源管理器、文档和评审时直接区分，不必再查表。

## 一、命名格式

```
A_<工程名>                     纯硬件，不写 SDK 版本
B_<SDK版本>_<工程名>           方案类
C_<SDK版本>_<工程名>           方案类 · 持续更新
```

各段之间用下划线 `_` 连接，工程名沿用原目录名，不做改动。

## 二、分类（A / B / C）

| 前缀 | 类别 | 判定标准 |
| --- | --- | --- |
| `A` | 硬件 | 纯硬件：只有硬件设计资料，没有可编译的软件工程 |
| `B` | 方案 | 交付物是软件功能或方案；即使目录里带了 `hardware/`（如评估套件）也归这一类 |
| `C` | 方案 · 持续更新 | 属于 `B` 类方案，并持续进行功能迭代、问题修复或新版本 SDK 适配；仅修改文档不作为持续更新的判定依据 |

判定看 **交付物**，但有一条硬标准：**只要工程里提供了可编译的软件工程，就归 B/C**。

- `A_ddr`、`A_daugherboard` 只有硬件资料，没有软件工程，归 `A`；
- `B_1.10.0_adc` 虽然有 ADC EVK 的板卡设计，但同时提供测试代码，归 `B`；
- `B_1.11.0_hpm6750combo_demos`、`B_1.10.0_rdc`、`B_1.10.0_rdc53_2.0` 同理，都带软件工程，归 `B`；
- `C_1.13.0_hpm_monitor` 这类持续跟进 SDK 版本的，归 `C`；
- 其余功能例程、协议栈、方案 demo 归 `B`。

## 三、SDK 版本

- 格式为 `主.次.补丁`，例如 `1.10.0`、`1.12.1`、`1.13.0`；
- 取值 = 该工程最近一次验证通过的 HPM SDK 版本，与工程 `README_zh.md` 里「验证环境 → SDK版本」保持一致；
- `A` 类不写版本；
- 一个工程只写一个版本。若兼容多个版本（如 `hpm_monitor` 兼容 1.10–1.13），目录名写主验证版本，兼容范围在 README 里说明。

## 四、示例

```
A_daugherboard
A_ddr

B_1.10.0_adc
B_1.10.0_gateway_device
B_1.10.0_ota
B_1.10.0_rdc
B_1.10.0_rdc53_2.0
B_1.11.0_enet_connect_tsn
B_1.11.0_hpm6750combo_demos
B_1.11.0_robot_server3.0
B_1.6.0_ethernet_loopnet

C_1.13.0_ecat_master_motor_control
C_1.13.0_hpm_monitor
C_1.13.0_monitor_adc
C_1.13.0_otav2
C_1.13.0_web_server
```

## 五、新增工程

1. 按上面的格式创建目录，例如 `B_1.13.0_my_demo`；
2. 在 `README_zh.md` / `README_en.md` 里补 `## 验证环境`（SDK版本、IDE）；
3. 把新工程加到本目录 `hardware_zh.md` / `software_zh.md` / `solution_zh.md`（及对应的 `_en` 文件）的 toctree 里；
4. 确认目录内没有写死自身目录名的脚本或配置。

### 5.1 文件夹结构

以 `apps/B_1.13.0_my_demo/` 为例，建议按下表组织文件。路径均相对于该工程根目录，按实际需要保留可选目录。

| 路径 | 内容与要求 |
| --- | --- |
| `README_zh.md` | 中文说明：工程名称、功能、验证环境、接线及运行步骤 |
| `README_en.md` | 英文说明，与中文说明对应 |
| `software/` | 软件工程，可放置 `CMakeLists.txt`、`src/`、`inc/`，或按多个子例程组织；纯硬件工程可省略 |
| `hardware/` | 硬件设计文件、原理图等，无相关内容时可省略 |
| `doc/doxygen/Doxyfile_zh` | 中文 Doxygen 配置 |
| `doc/doxygen/Doxyfile_en` | 英文 Doxygen 配置 |
| `doc/api/assets/` | README 和 API 文档引用的图片，无图片时可省略 |
| `doc/` | 用户指南、供文档页面下载的 PDF 等附加资料 |

README 引用图片时使用 `doc/api/assets/图片名.png`，引用文档时使用 `doc/文件名.pdf` 等相对路径。文件名不要包含空格。

`mainpage_zh.md`、`mainpage_en.md` 由文档脚本根据对应的 README 自动生成，无需手工创建或提交；也不要手工维护 `docs/zh/apps/`、`docs/en/apps/` 下的生成副本。

### 5.2 修改 Doxygen 配置

从现有例程复制一对统一格式的配置，例如 [Doxyfile_zh](B_1.10.0_tsn_loopnet/doc/doxygen/Doxyfile_zh) 和 [Doxyfile_en](B_1.10.0_tsn_loopnet/doc/doxygen/Doxyfile_en)，放到新工程的 `doc/doxygen/` 下。保留完整模板，不要只保留下面展示的配置行。

如果只需要展示 README 转换后的主页，复制对应语言的模板后，通常只需修改 `INPUT` 中的工程目录名。

中文 `Doxyfile_zh`：

```ini
INPUT                  = $(HPM_APP_BASE)/docs/zh/apps/B_1.13.0_my_demo/doc/doxygen/mainpage_zh.md
```

英文 `Doxyfile_en`：

```ini
INPUT                  = $(HPM_APP_BASE)/docs/en/apps/B_1.13.0_my_demo/doc/doxygen/mainpage_en.md
```

需要生成源码 API 时，在 `INPUT` 后追加实际源码目录。例如中文配置可写为：

```ini
INPUT                  = $(HPM_APP_BASE)/docs/zh/apps/B_1.13.0_my_demo/doc/doxygen/mainpage_zh.md \
                         $(HPM_APP_BASE)/apps/B_1.13.0_my_demo/software/src \
                         $(HPM_APP_BASE)/apps/B_1.13.0_my_demo/software/inc
```

英文配置同样追加源码目录，只将主页路径中的 `zh` 改为 `en`、`mainpage_zh.md` 改为 `mainpage_en.md`。主页使用文档生成目录 `docs/语言/apps/`，源码使用原始工程目录 `apps/`，不要混淆。多行配置除最后一行外，行尾使用反斜杠 `\` 续行。只添加真实存在的源码路径，避免扫描构建输出或依赖尚未生成的代码。

如需图片、PDF 或附加 Markdown 文档，再按实际情况调整：

| 配置项 | 修改原则 |
| --- | --- |
| `IMAGE_PATH` | 需要通过 Doxygen 查找图片时，填写当前工程对应的图片目录 |
| `HTML_EXTRA_FILES` | 保留模板自带图标资源；文档脚本自动补充 `doc/` 内的 `.png`、`.pdf`，其他格式或 `hardware/` 下的资源需显式添加实际路径 |
| `FILE_PATTERNS` | 默认扫描 `*.c`、`*.h`；需要扫描目录内的附加 Markdown 文档时增加 `*.md`，并在 `INPUT` 中添加对应文档或目录 |

### 5.3 添加文档索引

按内容选择 `hardware`（硬件参考）、`software`（软件参考）或 `solution`（应用解决方案），同时更新中英文索引，每个工程在每种语言中收录一次。文档分类按内容选择，不能仅根据工程目录的 A/B/C 前缀判断。

例如加入 `software_zh.md` 的 toctree：

```rst
   B_1.13.0_my_demo/README_zh
```

并在 `software_en.md` 中加入：

```rst
   B_1.13.0_my_demo/README_en
```

索引条目不带 `.md` 后缀。提交前检查中英文 README、Doxyfile 和索引是否对应，路径是否存在，以及是否遗留复制来源的工程名。

## 六、改名 / 升级 SDK

目录名是路径的一部分，改名会牵动多处，按下面顺序处理：

1. 用 `git mv` 改名，保留历史；
2. 更新文档里 `apps/<旧目录名>/...` 形式的链接；
3. 更新本目录 `hardware_zh.md`、`software_zh.md`、`solution_zh.md`（及 `_en`）的 toctree；
4. 检查工程内的相对路径引用是否受影响。

提交推送后，远端的代码托管平台会按内容相似度把“删除 + 新增”识别为重命名。

## 七、注意事项

- 分类和版本只影响目录名，不影响 CMake 工程名、构建产物和代码内容；
- 目录名里的 `.` 和 `_` 是合法字符（`1.10.0`、`rdc53_2.0`），但不要出现空格、中文、连字符或斜杠；
- 工程内部（CMakeLists、源码、脚本）不要写死自己的目录名，避免改名后失效；
- 纯硬件工程没有 SDK，不要为了统一而补一个假版本号。
