# WindowsMonitor 设计说明

## 目标

做一个常驻 Windows 10/11 托盘的性能监控工具，资源占用尽量小。主程序通过 UAC 确认后以管理员权限运行，不安装系统服务或内核驱动。基础指标和可选温度功能分开，传感器不可用时明确显示“不可用”，不伪造数据。

## 已确定的实现选择

| 项目 | 选择 |
|---|---|
| 主程序 | C++20，MSVC / Win32；本地验证使用 w64devkit GCC |
| UI | Win32 窗口 + GDI/GDI+ 双缓冲；不使用 WebView / Electron / WinUI |
| 定时器 | waitable timer，1 Hz，带 50 ms tolerance |
| CPU 总占用 | `GetSystemTimes` 差值 |
| 物理内存 | `GlobalMemoryStatusEx` |
| 提交内存 | `GetPerformanceInfo`（留作详情扩展） |
| GPU | DXGI 枚举适配器 + PDH `GPU Engine` / `GPU Adapter Memory`，已实现 |
| GPU 驱动版本 | SetupAPI 显示设备属性，按 LUID 关联 DXGI 适配器；NVIDIA 短版本号和 CUDA 版本来自 NVML，已实现 |
| 每网卡网速与 IP | IP Helper `GetAdaptersAddresses`（首选单播地址）+ `GetIfTable2`，64 位收发字节计数差值 / QPC 实际间隔，已实现 |
| 温度 | 独立可选的 `SensorHost.exe`，.NET Framework C# + LibreHardwareMonitorLib 0.9.6（CPU 温度需要 PawnIO 2.2.0），命名管道 IPC，已实现 |
| 任务栏监控条 | 每个 `Shell_TrayWnd` / `Shell_SecondaryTrayWnd` 一个无激活透明子窗口，每屏独立 DPI，默认开启，已实现 |
| 打包 | 单个 `WindowsMonitor.exe`；版本号来自根目录 `VERSION`；可选温度辅助进程与第三方 DLL 作为 RCDATA 内嵌，启用时解包到 `%LOCALAPPDATA%\WindowsMonitor\runtime\<sha256>\`；后续加签名安装包 |

严格来说 C++ 和 Rust 对这个程序的运行时效率没有可测差异。选择 C++ 是因为 Win32、PDH、COM 和托盘 API 可以直接使用，二进制没有额外运行时依赖。

## 进程与线程

```text
WindowsMonitor.exe（管理员权限，单进程，UAC 确认）
├─ UI 线程
│  ├─ 隐藏的顶层窗口：接收 TaskbarCreated、电源、会话通知
│  ├─ 托盘图标与右键菜单
│  ├─ 按需创建的详情弹窗
│  ├─ 按需创建的迷你条（始终置顶、不激活）
│  └─ 每个任务栏一个的任务栏监控条（透明、不激活子窗口）
└─ Sampler 线程
   ├─ CPU 总占用
   ├─ 物理内存
   ├─ 自身 CPU / 私有字节 / GDI / USER 对象
   ├─ 详情弹窗或迷你条可见时：每核 CPU、GPU（PDH、驱动版本、NVIDIA 短版本号、CUDA 版本）
   └─ 详情弹窗可见或任务栏监控开启时：每网卡接收/发送速率与 IP 地址（IP Helper）

可选（温度功能启用时才启动）：
WindowsMonitor.SensorHost.exe（.NET Framework C#）
└─ LibreHardwareMonitorLib → 命名管道 → 主程序
```

主程序使用隐藏的顶层窗口而不是 `HWND_MESSAGE`，因为只有顶层窗口能接收 `TaskbarCreated` 等广播消息。该窗口永不显示。

## 采样策略

- 默认每 1 秒采样一次，使用 waitable timer 和 50 ms tolerance，避免高频唤醒。
- 不使用 `timeBeginPeriod(1)`，不使用忙轮询。
- CPU 和自身 CPU 使用两次累计值求差；时间间隔使用实际经过时间，不假设正好 1 秒。
- 睡眠、锁屏或用户暂停时停止采样；恢复后重新建立基准，丢弃第一次可能产生尖峰的样本。
- 采样线程只把最新 `Snapshot` 写入一个小型互斥保护的最新值缓冲区；UI 读取快照，不直接调用采样 API。
- 主程序只在托盘图标、tooltip、详情弹窗、迷你条或任务栏监控条实际需要时更新对应数据。GPU 和每核 CPU 的 PDH 查询在详情弹窗或迷你条可见时打开；两者都不可见后关闭查询。每网卡网速和 IP 在详情弹窗可见或任务栏监控开启时读取；任务栏监控条只用合计速率，只显示迷你条时不启用；详情关闭且任务栏监控关闭后清空网速基准。温度辅助进程只在菜单启用温度监控后运行，关闭温度监控或退出主程序时停止。
- 稳态不写磁盘；开机启动使用任务计划程序中的 `WindowsMonitor` 任务（登录时运行、最高权限），不再写 HKCU 的 Run 键。

## 托盘与详情弹窗

- `Shell_NotifyIconW`，使用 `NOTIFYICON_VERSION_4` 事件。
- 图标是一个动态 CPU 环形进度；每秒钟最多更新一次，四舍五入后的百分比不变时跳过图标重建。
- 左键打开详情弹窗；右键打开菜单；悬停提示包含 CPU、内存和自身资源，温度启用时追加 CPU/GPU 温度。
- 详情弹窗第一次打开时才创建，隐藏时不绘制。当前显示 CPU 总占用、每核 CPU 柱状图、内存、GPU 适配器占用/显存/驱动版本（NVIDIA 另显示短版本号和 CUDA 版本）、每网卡 IP 地址和实时接收/发送速率、可选温度、自身 CPU、私有字节和 GDI/USER 对象数量。
- 弹窗高度随内容动态变化；每核最多绘制前 64 个逻辑核；每核数据按处理器组和索引排序。
- 弹窗位置根据托盘图标矩形计算，失败时退回鼠标位置，并限制在当前显示器工作区内。
- 支持 Per-Monitor DPI Awareness V2；弹窗处理 `WM_DPICHANGED` 并重建圆角区域。

## 迷你条

- 默认关闭，在托盘右键菜单中勾选“显示迷你条”后创建。
- 无边框、始终置顶、`WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE`；不出现在任务栏/Alt-Tab，不抢当前焦点。
- 固定 300×32 逻辑像素，显示 CPU、内存和 GPU 最高适配器占用率；暂停时显示暂停状态。
- 左键点击打开详情弹窗，并按迷你条窗口矩形定位弹窗；右键打开与托盘相同的菜单。
- 按住拖动移动位置；靠近工作区边缘时吸附；位置保存在 `HKCU\Software\WindowsMonitor`。
- 启用状态也保存在同一注册表键，程序重启后恢复；默认关闭。
- 支持 Per-Monitor DPI；处理 `WM_DPICHANGED` 后重新计算尺寸并吸附到工作区。
- 使用 `SHQueryUserNotificationState` 检测全屏/演示模式，检测到时隐藏迷你条；退出全屏后下一个采样周期恢复显示。
- 迷你条不使用 `SetParent` 注入 Explorer 任务栏，也不使用全局鼠标钩子；任务栏监控条是独立实现，见下一节。
- 迷你条可见时显示 GPU，因此也会启用详情采样（每核 PDH 同时运行）；两者都关闭后停止详情采样。迷你条本身不会开启网速采样；任务栏监控条见下一节。

## 任务栏监控条（每显示器，已实现）

- 默认开启；托盘右键菜单“在任务栏显示监控”可以开关，状态保存在 `HKCU\Software\WindowsMonitor\TaskbarBarEnabled`。程序启动时读取该值，没有值时默认开启。
- 使用 `EnumWindows` 枚举所有 `Shell_TrayWnd` 和 `Shell_SecondaryTrayWnd`，每个任务栏对应一个 `TaskbarBar` 条目。自动隐藏或全屏时任务栏宿主可能暂时不可见，因此枚举时不要求可见；宿主句柄消失或不再出现在枚举中时销毁对应窗口，新出现的任务栏会补建。
- 每个监控条是带 `WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE` 的子窗口。由于直接把带 `WS_EX_LAYERED` 的 `WS_CHILD` 窗口创建到 Explorer 任务栏下会失败，先创建隐藏的顶层 `WS_POPUP` 分层窗口，再 `SetParent` 到任务栏并设置 `WS_CHILD` 样式。窗口由本进程拥有，不注入代码、不安装全局钩子。
- 横向任务栏：宽 176 逻辑像素，高度为任务栏高度减去上下各 2 逻辑像素，垂直居中。优先使用任务栏子窗口 `TrayNotifyWnd` 的左边缘作为通知区起点；Windows 11 副任务栏没有 `TrayNotifyWnd`，从右边缘留出 88 逻辑像素给时钟。每次采样重新读取任务栏和通知区矩形，任务栏图标宽度变化或 DPI 改变时自动重新定位。
- 每个子窗口的 DPI 来自其任务栏宿主 `GetDpiForWindow`，同一程序在 100% / 125% / 150% 的屏幕上分别按各自 DPI 绘制。纵向任务栏有单列四行布局分支（当前环境未实测），放在通知区上方。
- 横向布局为两行两列：左列 `↑` 上传、`↓` 下载，右列 `CPU: xx%`、`内存: xx%`。网络速率由 `AggregateNetworkRates` 求和：优先只统计 `connected && ratesValid && hardware` 的物理网卡，避免 VPN 隧道/虚拟交换机的流量与承载它的物理网卡重复计数；没有可用物理网卡时退回为所有 `connected && ratesValid` 的网卡。没有有效速率时显示 `—`，不伪造 0。CPU / 内存无效时同样显示 `—`；暂停时显示“已暂停”。
- 使用 GDI+ 绘制到 32 位预乘 alpha DIB，再通过 `UpdateLayeredWindow` 合成；文本颜色按 `HKCU\...\Themes\Personalize\SystemUsesLightTheme` 选择深色或浅色。若分层更新失败，回退为色键透明（`LWA_COLORKEY`）和单色位图文字。
- 点击不激活：`WS_EX_NOACTIVATE`，`WM_MOUSEACTIVATE` 返回 `MA_NOACTIVATE`。左键向隐藏窗口发送被点击的监控条 HWND，用于以该条为锚点打开详情弹窗；右键打开与托盘相同的菜单。
- `TaskbarCreated`（Explorer 重启）、`WM_DISPLAYCHANGE`、每次采样都会同步任务栏列表并重建失效窗口。任务栏自动隐藏或被全屏应用遮挡时由 Windows 自己隐藏子窗口，程序不再额外做全局全屏隐藏判断；锁屏/睡眠只暂停采样，不销毁监控条。
- 该方案依赖 Explorer 的任务栏窗口类及 `TrayNotifyWnd` 布局，不是公开扩展接口。Windows 11 副任务栏的 88 逻辑像素是经验回退值；若系统任务栏布局大幅变化，可能需要调整 `TaskbarBar` 中的定位。
- 任务栏监控条只显示 CPU、内存和网速，不显示每核 / GPU，因此只启用 `SetNetworkActive`，不启用详情采样（每核 / GPU PDH）。

## GPU 采集

- 使用 DXGI `EnumAdapters1` 枚举非软件适配器，读取描述名、LUID 和 `DedicatedVideoMemory`。
- 打开 GPU 采样时用 SetupAPI 枚举当前显示类设备，通过设备属性中的 LUID 与 DXGI 适配器的 LUID 一一匹配，再读取 `DEVPKEY_Device_DriverVersion`；不依赖 WMI，匹配不到或读取失败时驱动版本为空，详情弹窗显示“驱动版本不可用”，不伪造版本号。
- NVIDIA 适配器（PCI VendorId `0x10DE`）从 System32 动态加载 `nvml.dll`，调用 `nvmlSystemGetDriverVersion` 读取短版本号（如 `560.94`）、调用 `nvmlSystemGetCudaDriverVersion_v2` 读取驱动支持的最高 CUDA 版本（如 `12.6`）。NVML 不可用时，短版本号按 NVIDIA 的 Windows 驱动编号规则从 `32.0.15.6094` 换算为 `560.94`，CUDA 版本显示“CUDA 版本不可用”。CUDA 版本表示驱动的兼容上限，不是已安装的 CUDA Toolkit 版本。
- PDH 路径：
  - `\GPU Engine(*)\Utilization Percentage`
  - `\GPU Adapter Memory(*)\Dedicated Usage`
  - `\GPU Adapter Memory(*)\Shared Usage`
- 用实例名里的 LUID 匹配 DXGI 适配器；没有匹配到的虚拟/空闲适配器不显示。
- GPU Engine 实例先去掉进程前缀，按 `luid + phys + engine + engtype` 分组，对同组进程求和并限制到 0–100，再取最忙引擎作为适配器整体利用率。
- 专用/共享显存按 LUID 累加到对应适配器；专用显存总量来自 DXGI。
- 缺失计数器时显示“不可用”，不伪造 0%。
- GPU 采集在详情弹窗或迷你条可见时才打开 PDH 查询，并重新执行 DXGI、SetupAPI 与 NVIDIA NVML 信息枚举；两者都关闭后释放。
- 温度不通过 PDH 获取，而是由可选的 `WindowsMonitor.SensorHost.exe` 单独读取；未启用温度监控时显示“不可用”。

## 每核 CPU

- 使用 PDH `\Processor Information(*)\% Processor Time`。
- 实例名形如 `0,5`，按处理器组和逻辑索引排序，跳过 `_Total`。
- 某些空闲/停靠核心可能返回 `PDH_CSTATUS_INVALID_DATA`；此时该核心本次显示 0%，保持核心数量和位置稳定。
- 只在详情弹窗或迷你条可见时采样。

## 每网卡实时网速与 IP 地址

- `GetAdaptersAddresses(AF_UNSPEC)` 返回 Windows 网络连接中可见的适配器列表；跳过 `IF_TYPE_SOFTWARE_LOOPBACK`。默认列表不包含 WFP/QoS 等过滤层，代码仍显式跳过 `FilterInterface`，避免把同一物理网卡的多个过滤层重复计为网卡。
- 用适配器 LUID 匹配 `GetIfTable2` 的 `MIB_IF_ROW2`，读取 64 位 `InOctets` / `OutOctets`，不读取 32 位旧接口，避免高频流量下计数回绕。
- 从同一个 `GetAdaptersAddresses` 结果读取 `FirstUnicastAddress`，只收集 `DadState == IpDadStatePreferred` 且 `ValidLifetime != 0` 的地址；IPv4 与 IPv6 分开保存，避免显示 Tentative、Duplicate、Deprecated 或已失效地址。IPv6 scope id 非零时以 `%scope` 形式附加。
- 速率 = 本次与上次的累计字节差 / 两次采样间的 QPC 实际时间差；不假设间隔正好为 1 秒，也不显示累计总量。
- `OperStatus == IfOperStatusUp` 且 `MediaConnectState == MediaConnectStateConnected` 才视为已连接。断开适配器仍列出并显示“已断开”；已连接但还没有基准时显示“采样中…”，IP Helper 失败时显示“不可用”，不用假 0 代替不可用指标。
- 新网卡、重连网卡、计数器回退、非正或过短（小于 0.2 秒）的时间间隔都会使该帧速率无效并重建基准；暂停、锁屏、睡眠或详情关闭且任务栏监控关闭时清空基准，恢复后第一帧不显示尖峰。
- 列表先按连接状态、再按 LUID 排序，保持同一会话内的相对稳定；若两个适配器的友好名称相同，界面附加适配器描述用于区分。
- 已连接网卡第二行显示 `IPv4 ... · IPv6 ...`，IPv4 在前；同族多个地址以 ` / ` 连接，过长时末尾省略。已连接但没有首选地址时显示“无 IP 地址”；已断开网卡只显示名称和“已断开”，不占用 IP/速率行。
- 只在详情弹窗可见或任务栏监控开启时采样；只显示迷你条时不启用，保持托盘常驻路径轻量。

## 温度模块（可选，已实现）

温度读取放在独立的辅助进程中，与主程序隔离：

1. 默认关闭。托盘右键菜单“温度监控”启动 `WindowsMonitor.SensorHost.exe`；主程序已通过 UAC 提升，辅助进程继承管理员令牌。仅当主进程未提升时（例如测试时用 `RunAsInvoker` 兼容层启动）才显示“以管理员身份重启温度监控”，并通过 `ShellExecuteEx` 的 `runas` 重启辅助进程。
2. 主程序 manifest 为 `requireAdministrator`，由 UAC 确认后以管理员权限运行；不加载 LibreHardwareMonitorLib，也不安装传感器驱动。
3. 辅助进程是 .NET Framework 4.8 C# 程序，由 Windows 自带的 `csc.exe` 编译；当前没有使用 NativeAOT（本机缺少 .NET SDK / MSVC 链接器）。它引用已放入 `third_party/librehardwaremonitor/` 的 LibreHardwareMonitorLib 0.9.6（MPL-2.0）、HidSharp 2.6.4（Apache-2.0）、DiskInfoToolkit 1.1.2、RAMSPDToolkit-NDD 1.4.2、BlackSharp.Core 1.0.7 及所需的 Microsoft 运行时程序集。
4. 主程序创建每个进程唯一的命名管道 `\\.\pipe\WindowsMonitor.SensorHost.<pid>.<seq>`，使用 overlapped I/O 读取；辅助进程连接后以 UTF-8 文本每秒发送 `begin` / `info elevated` / `temp` / `end` 行。主程序只解析固定字段和数字，不向辅助进程发送命令。
5. 辅助进程选择 CPU 的 `CPU Package`（回退 `Core Average` / `Core Max`）和 GPU 的 `GPU Core`（回退 `GPU Hot Spot`），不发送几十个核心传感器。
6. 主程序以管理员权限运行后，辅助进程继承提升的令牌，通常可同时读取 CPU 和 GPU 温度；仍拿不到 CPU 温度时详情弹窗显示“CPU 温度需要管理员权限”，不伪造 CPU 温度。
7. 管道关闭后辅助进程退出；主程序退出、关闭温度监控或重新启动辅助进程时都会停止旧实例。辅助进程的资源占用单独记录在 README。
8. 温度读不到时显示状态文本，不使用 WMI ACPI 热区冒充 CPU 核心温度；HWiNFO Shared Memory 和 NVML 直连尚未实现。
9. 温度辅助进程与 12 个依赖 DLL 作为 RCDATA 内嵌在 `WindowsMonitor.exe` 中；启用温度时按载荷 SHA-256 解包到 `%LOCALAPPDATA%\WindowsMonitor\runtime\<sha256>\`，已存在文件重新校验，损坏时替换，旧载荷目录尽力清理。发布产物不再散放这些文件。
10. LibreHardwareMonitorLib 0.9.4 的 `Ring0.Open()` 会释放并尝试加载 WinRing0（`WindowsMonitor.SensorHost.sys`），被 Defender 判为 `VulnerableDriver:WinNT/Winring0`。0.9.6 已移除 WinRing0；CPU 温度改用单独安装的 PawnIO 2.2.0 签名驱动。未安装 PawnIO 时 GPU 温度仍可用，CPU 温度显示不可用。

## 版本与发布（已实现）

- 根目录 `VERSION` 是 SemVer 2.0.0 版本号的唯一可写来源；CMake 生成 `wm_version.h`、Windows `VERSIONINFO` 和 `requireAdministrator` manifest（仅主程序；诊断、测试工具保持 `asInvoker`）。`FileVersion` 为四段数值，`ProductVersion` 保留完整 SemVer 字符串。每次启动主程序都有 UAC 确认。
- Git tag 为 `v<VERSION>`；`tools/release.ps1` 默认校验工作树干净且 `HEAD` 正好带有该 tag，`-AllowDirty` 仅用于本地验证。
- 产物为 `dist\WindowsMonitor-<version>-win-x64.exe`，附带 `SHA256SUMS` 和 `.release.json` 来源信息。脚本检查导入表只包含 Windows 系统 DLL，并在只含单个 exe 的空目录中做版本输出和温度载荷解包冒烟测试。
- 仅本机 w64devkit 发布；代码签名、安装包、自动更新和 CI 待后续实现。

## 后续阶段

### M1：完善基础信息（已实现）

- 每核 CPU（PDH `Processor Information`）
- 提交内存数据已采集，界面详情待接入
- 迷你条开关和位置已保存到 HKCU；通用设置窗口（待实现）

### M2：GPU（已实现）

- DXGI / DXCore 枚举适配器和 LUID
- PDH `GPU Engine(*)\Utilization Percentage`：按引擎、进程聚合，整体取最忙引擎
- PDH `GPU Adapter Memory`：Dedicated / Shared Usage
- 缺失计数器时显示“不可用”
- 可选 NVML 交叉验证（后续；不能与 PDH 重复相加）

### M3：迷你条（已实现）

- 置顶、无边框、不抢焦点的文字条
- 吸附任务栏上方或屏幕顶部
- 单组位置记忆、DPI、全屏隐藏；每显示器独立位置记忆待实现
- 不使用 `SetParent` 注入 Explorer 任务栏
- 托盘菜单开关；左键详情、右键菜单；拖动移动
- 注册表设置：`MiniBarEnabled`、`MiniBarX`、`MiniBarY`

### M4：温度辅助进程（已实现，非 NativeAOT）

- 可选的 SensorHost
- LibreHardwareMonitorLib 0.9.6（NVML 直连未实现）
- 管理员权限 UI（`requireAdministrator`）+ 受限制的 IPC
- 管理员权限下可读取 CPU 温度；辅助进程继承提升的令牌
- 托盘菜单开关、管理员重启；温度显示在详情弹窗和 tooltip

### M5：产品化

- 安装包、签名
- 24 小时 soak test
- 高对比度、键盘操作
- 自动更新策略

### M6：每网卡实时网速（已实现）

- `GetAdaptersAddresses` 适配器列表 + `GetIfTable2` 64 位收发字节计数
- 按 LUID 匹配并排除回环与 WFP/QoS 过滤层
- 按 QPC 实际间隔计算每张网卡的接收/发送速率
- 读取首选 IPv4/IPv6 单播地址并在详情弹窗按网卡显示
- 详情弹窗按网卡显示，断开/无 IP/采样中/不可用状态明确区分
- 网速基准在暂停、锁屏、睡眠和关闭详情后重建

### M7：每显示器任务栏监控（已实现）

- 每个 Windows 任务栏一个透明、无激活的子窗口；跟随 Explorer 重启、显示器变化和不同 DPI
- 显示上传/下载合计网速、CPU 和内存；左键详情、右键菜单；默认开启并可从托盘菜单关闭
- 待完善：对第三方任务栏/非默认任务栏布局的兼容性、开启任务栏监控后的长期资源实测

## 验收目标

| 项目 | 目标 |
|---|---|
| 托盘模式平均 CPU | 小于 0.2% 单逻辑核，目标小于 0.1% |
| 私有字节 | 原生版本尽量低于 20 MB |
| 隐藏 UI 时 | 无绘制、无动画 |
| 稳态磁盘写入 | 0 B/s |
| 24 小时 | 句柄、GDI、USER 对象不持续增长 |
| 启动 | 到托盘小于 500 ms |

当前实测见仓库根目录 README。
