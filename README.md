# ZW1619 单相电流超限监测上位机

基于 **Qt 6（Widgets）+ CMake** 的 Windows 桌面软件，通过 **RS232 串口**以
**Modbus RTU** 协议轮询青岛青智 **ZW1619 单相盘装电流表**，实现电流超限监测、
事件记录与计数。

寄存器依据：`docs/单相盘装电流表－寄存器地址.md`

## 功能

- 周期读取单相电流：03H 读寄存器 `0x1002`（十进制 4098）起 2 个寄存器
  （4 字节大端 IEEE-754 浮点）。
- 超限判定（阈值仅保存在上位机软件内，不写入仪表）：
  - 电流 **> 超限上限**：记录事件时间和电流值，**超限计数 +1**，进入超限状态；
  - 超限状态下电流 **≤ 回落下限**：记录回落时间和电流值，**计数不变**，回到正常状态；
  - 处于超限状态期间电流在上限附近波动不会重复计数，必须回落一次后再次超过上限才会计数 +1。
- 界面实时显示当前电流、运行状态（未连接 / 等待数据 / 正常 / 超限）、超限次数。
- 事件记录表格：序号、类型（超限/回落）、时间（精确到毫秒）、电流、是否计数。
- 电流配置：可把**电流倍率**写入仪表寄存器 `0x1F02`（十进制 7938，10H 命令写 2 个
  寄存器浮点），也可从仪表读回显示（03H 命令）。写入后由仪表自行换算电流，
  本软件只负责写入与读回。
- 记录可导出为 CSV（UTF-8 带 BOM，Excel 直接打开不乱码），可一键清空。
- 串口参数（串口、波特率、校验位、仪表地址、轮询间隔）与阈值、历史记录、计数
  自动保存，重启后保留。
- 通讯容错：响应超时 / CRC 错误 / 仪表异常码在状态栏提示且不中断轮询；
  串口被拔出会提示并安全停止。

## 界面说明

| 区域 | 内容 |
| --- | --- |
| 串口设置 | 串口（带“刷新”）、波特率（默认 9600）、校验位（默认无）、仪表地址（默认 1）、轮询间隔（默认 1000 ms）。数据位 8、停止位 1 固定（Modbus RTU 标准）。 |
| 超限判定阈值 | 超限上限（默认 10.000 A）、回落下限（默认 9.000 A）。软件保证 下限 < 上限，修改一方时自动修正另一方。运行中可随时调整，立即生效。 |
| 电流配置 | 电流倍率输入框 + “从仪表读回” / “写入仪表”按钮（打开串口后可用）。读回成功后数值自动填入输入框。 |
| 当前状态 | 当前电流、运行状态指示、超限次数、最后更新时间。 |
| 事件记录 | 事件表格 + “导出 CSV” + “清空记录”。 |

## 编译

需要 Qt 6（含 Qt Serial Port 模块）与 CMake ≥ 3.16。

**Qt Creator**：直接用 Qt Creator 打开根目录的 `CMakeLists.txt`，选择 Qt 6 Kit 后构建运行。

**命令行（Windows，Qt 6 安装目录假设为 `C:\Qt\6.5.3\msvc2019_64`）**：

```bat
set PATH=C:\Qt\6.5.3\msvc2019_64\bin;C:\Qt\Tools\Ninja;%PATH%
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release ^
      -DCMAKE_PREFIX_PATH=C:\Qt\6.5.3\msvc2019_64
cmake --build build
build\ZW1619T.exe
```

MinGW / qmake 环境同样可用 Qt Creator 直接打开工程。若需查看 `qDebug` 输出或控制台，
把 `CMakeLists.txt` 中 `WIN32_EXECUTABLE` 改为 `FALSE`。

## 打包（Windows 免安装运行包）

双击根目录的 `deploy.bat`（或在命令行运行）。脚本会：

1. 检查 Qt 套件的 Qt Serial Port 模块与 Visual Studio 环境是否就绪；
2. 调用 `vcvars64.bat` 初始化 MSVC 环境，用 CMake + NMake 构建 Release；
3. 用 `windeployqt` 把 Qt DLL / 平台插件收集到 `dist\`，再打成 `ZW1619T_portable_x64.zip`。

产物：

- `dist\`：整个文件夹拷到目标电脑即可运行（Windows 10/11 x64，无需安装 Qt）
- `ZW1619T_portable_x64.zip`：便于分发的压缩包

脚本默认按本机环境寻找 Qt（`D:\Qt\6.11.2\msvc2022_64`）和
VS（`D:\VisualStudio2022\Community\VC\Auxiliary\Build\vcvars64.bat`）。
换机器时可在命令行先用 `set QTDIR=...`、`set VSVCVARS=...` 覆盖。

## 长期运行（熄屏不断线）

- 软件在串口打开期间会调用 Windows 的 `SetThreadExecutionState` 阻止系统进入睡眠
  （显示器仍可正常息屏），关闭串口后自动恢复。因此软件开着时电脑不会自动睡眠。
- 建议同时在系统里设置（接通电源时），彻底避免 USB 转串口被挂起：
  - 电源选项 → 更改计划设置 → “使计算机进入睡眠状态：从不”（“关闭显示器”可保留）；
  - 更改高级电源设置 → USB 设置 → USB 选择性暂停设置 → 已禁用；
  - 命令行等价设置：
    `powercfg /change standby-timeout-ac 0`，
    `powercfg /setacvalueindex SCHEME_CURRENT 2a737441-1930-4402-8d77-b2bebba308a3 48e6b7a6-50f5-4782-a5d4-53bb8f07e226 0`，
    再 `powercfg /setactive SCHEME_CURRENT`。
- 注意：合上笔记本盖、或 BIOS/主板开了深度节能（ErP 等）时 USB 供电仍可能被切断，
  串口会消失，软件会弹“串口连接中断”并停止轮询。

## 配置文件位置

INI 格式，位于 `%APPDATA%\ZW1619T\CurrentMonitor.ini`，包含串口参数、阈值、
超限计数与历史事件记录。删除该文件即可恢复出厂默认。

## 项目结构

```
CMakeLists.txt
docs/单相盘装电流表－寄存器地址.md   仪表寄存器文档
src/
  main.cpp              程序入口（组织/应用名、INI 配置路径）
  modbusrtu.h/.cpp      Modbus RTU：CRC16、请求帧构建、响应切帧与解析（纯 C++）
  alarmmonitor.h/.cpp   超限/回落事件状态机与计数（纯 C++）
  serialpoller.h/.cpp   QSerialPort 周期轮询、超时与错误处理（Qt）
  mainwindow.h/.cpp     主界面、CSV 导出、配置与记录持久化（Qt Widgets）
tests/
  logic_test.cpp        协议 + 状态机单元测试（纯 C++，不依赖 Qt）
  poller_test.cpp       串口轮询集成测试（用 pty 模拟仪表，仅 Linux/macOS 构建）
```

## 自动化测试

```bash
g++ -std=c++17 -I src tests/logic_test.cpp src/modbusrtu.cpp src/alarmmonitor.cpp -o logic_test
./logic_test
```

或在构建目录执行 `ctest`（Linux 下会额外运行 `poller_test`：用伪终端模拟仪表，
端到端验证“发帧→收帧→解析→超限/回落计数→超时自动恢复”）。

## 协议参考（摘自文档）

- 读电流请求：`01 03 10 02 00 02 61 0B`
  （地址 01，功能码 03，起始寄存器 0x1002，寄存器数 2，CRC-L 61，CRC-H 0B）
- 应答：`01 03 04 [4 字节浮点，高字节在前] CRC-L CRC-H`，共 9 字节
- 异常应答：`01 83 [异常码] CRC-L CRC-H`，共 5 字节
- 写电流倍率（10H 写 2 个寄存器，以 2.5 为例）：
  `01 10 1F 02 00 02 04 40 20 00 00 CRC-L CRC-H`，共 13 字节；
  应答回显：`01 10 1F 02 00 02 CRC-L CRC-H`，共 8 字节
