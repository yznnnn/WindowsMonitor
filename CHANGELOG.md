# 变更记录

格式参考 [Keep a Changelog](https://keepachangelog.com/zh-CN/1.1.0/)，版本号遵循 [Semantic Versioning 2.0.0](https://semver.org/lang/zh-CN/)。

## [未发布]

### 变更

- 发布产物目录由 `dist/` 调整为 `release/<version>/`，`release/` 与 `out/` 保持被 `.gitignore` 忽略。

## [0.4.2] - 2026-12-23

### 修复

- 修复显卡驱动更新或设备重启后独显占用率显示 `—`、显存显示“显存不可用”的问题：详情采集在 PDH 计数器出现当前适配器列表之外的 LUID 时重新枚举 DXGI / SetupAPI / NVML 适配器信息，不再沿用进程启动时缓存的旧 LUID 与驱动版本。

## [0.4.1] - 2026-12-22

### 变更

- 任务栏监控条的网络速率两行调整为“上传在上、下载在下”，数值与图标保持原有两行排布。

### 修复

- 修复远程桌面会话（RDP）下 GPU 列表重复显示核显的问题：通过 SetupAPI 实例 ID 识别 Microsoft Remote Display Adapter 在 DXGI 中映射出的重复适配器并跳过，不再把它误认成第二块 Intel 核显。

## [0.4.0] - 2026-12-22

### 新增

- 网络详情页的每张适配器卡片新增“接口跃点”行，分别显示 IPv4、IPv6 当前生效的跃点及自动/手动状态；点击“编辑”可在面板内输入 1–9999 的手动跃点并同时更新可用的两个协议族，或一键恢复 Windows 自动跃点。保存失败、部分协议族写入失败时回滚并显示系统错误，不伪造修改成功。

## [0.3.7] - 2026-12-21

### 变更

- 移除迷你条：删除始终置顶的迷你条窗口、托盘菜单的“显示迷你条”开关及 `MiniBarEnabled` / `MiniBarX` / `MiniBarY` 读写；采样计划不再包含迷你条状态，GPU / 每核详情只由详情弹窗或任务栏需要 GPU 的模式开启。
- 任务栏监控条右键改为打开与托盘图标相同的菜单（打开详情、暂停/继续刷新、在任务栏显示监控、温度监控、开机启动、关于、退出），不再直接进入显示设置页；显示设置仍可从主面板右上角齿轮进入。
- 网络详情页的下载和上传趋势卡改为同一行并排，适配器列表紧接在趋势行下方；适配器卡片收紧为 86 DIP 高（52 DIP 标题区 + 28 DIP 地址行 + 6 DIP 留白，卡间距 6 DIP），IPv4 和 IPv6 合并到同一地址行并分别贴左端、右端对齐，过长地址自动省略，首屏可显示更多网卡。

## [0.3.6] - 2026-12-21

### 变更

- 重构工程结构：源码按 `core / platform / ui / app` 分层，并拆成 `wm_model`、`wm_collectors`、`wm_platform`、`wm_ui` 等单向依赖的 CMake 目标；`src/sensorhost/`、`data/calibration/`、`tools/diagnostics/`、`tools/calibration/` 各自归位。
- 构建树统一到 `out/`：新增 `CMakePresets.json`（`vs2022`、`ninja-release`），发布脚本使用 `out/release`；移除旧的 `build*` 生成目录。
- 复用改进：字节/速率/数值格式化和值/单位拆分集中到 `core/format.*`，内存占用率、温度状态、主网卡与任务栏 GPU 选择集中到 `core/view_model.*`；纯设置数据类型与注册表持久化分离，mini bar 复用现有圆角矩形绘制。
- 架构收口：设置改由 App 单一持有，主题/任务栏模式改用有类型枚举并统一保存；迷你条位置通过窗口消息回传，视图不再读写注册表。后台硬件清单改为 App 持有的 `HardwareInventory`，绘制只读取已发布的只读结果，不在 UI 线程查询 WMI；worker 与对象共享状态，退出时不等待可能卡住的 WMI；托盘温度文案也复用了统一的温度与 GPU 选择规则。新增 `wm_layering` 测试，自动检查反向 include、platform 对 core 的依赖范围及 UI 对注册表实现的引用。
- 继续收口采样策略：把弹窗/迷你条/任务栏模式到 GPU 详情和网速采集开关的组合从 App 提取为 `core/sampling_policy.*` 纯函数，并增加组合矩阵单测，降低后续界面调整误开或漏开昂贵采集器的风险。
- 模型与系统采集分层：`wm_core` 拆为不链接 PDH/DXGI/WMI/IP Helper 的 `wm_model` 和 `wm_collectors`；硬件值类型移到 `core/hardware_types.h`，UI 只链接 `wm_model`，新增 `wm_model_tests` 单独验证模型层。格式化、历史 QPC 和温度类别匹配去除直接的 Win32 调用。
- 设置和提示文本收口：注册表值、UI 设置命令统一经 `core/settings_update.*` 校验，UI 动作映射移出 App；App 只执行保存、刷新、采样副作用。托盘 tooltip 构造移入 `core/tray_tooltip.*` 并补充格式/温度/暂停测试。
- Flyout 模块化：窗口/输入/滚动逻辑留在 `flyout.cpp`；字体、渲染上下文、公共卡片和主页面移到 `flyout_render.cpp`；CPU、内存、GPU、网络、自身与设置页面绘制移到 `flyout_pages.cpp`。

### 修复

- 任务栏网速恢复使用 `TaskbarNetworkRate` 的物理网卡合计口径，避免误用主网卡的单一速率而漏计其它已连接物理网卡；面板网卡卡和共享历史继续使用主网卡。
- 仅网速或仅硬件任务栏模式下不采样 GPU 详情时，托盘 tooltip 仍保留 GPU 温度；后台硬件清单晚于首帧发布时，即使采样已暂停也会刷新一次依赖硬件信息的界面。

### 发布准备

- 项目以 MIT License 开源，并补充第三方组件与内嵌字体的许可声明、发布包许可归档及安全报告流程。
- 校准报告与原始数据中的局域网 IPv4、IPv6 链路本地地址已脱敏；示例工具链路径改为通用占位符，不包含具体机器路径。
- 新增 Windows MSVC 2022 GitHub Actions 构建测试、Issue 表单和 README 界面截图；发布脚本的 SHA256SUMS 只覆盖本次生成的当前版本 exe。

## [0.3.5] - 2026-12-20

### 修复

- 网络详情页支持滚动：内容（含下载/上传趋势卡）可在固定标题栏下用鼠标滚轮、PageUp/PageDown、方向键及 Home/End 滚动；右侧显示滚动条，GDI+ 图形与 ClearType 文字使用同一裁剪区域，滚动时不会盖住标题栏。
- 网络适配器列表改为每张网卡一张独立卡片：编号、名称、型号描述、物理/虚拟类型和连接状态一目了然，各自的 IPv4 / IPv6 地址归属清晰；断开或没有地址的网卡也有明确占位。列表标题显示已连接/总数。

## [0.3.4] - 2026-12-20

### 变更

- 显示设置默认主题改为深色 Dracula（`ThemePreference=2`）；旧的 0（跟随 Windows 应用主题）和 1（浅色蓝白）记录仍兼容。
- 任务栏 GPU 默认改为自动选择独显（`TaskbarGpu=-1`，优先第一块非集成显卡，没有独显时退回第一块适配器）；用户手动选择的适配器索引继续生效。

### 修复

- 主面板 GPU 的显存用量数字补上单位：现在显示 `0 B / 128.0 MB`、`481.6 MB / 7.8 GB`，不再出现只有数字的 `0 / 128.0 MB` 或 `481.6 / 7.8 GB`。

## [0.3.3] - 2026-12-20

### 修复

- 修复内嵌图标走样：`ui_paint.cpp` 不再用近似的几何图形拼图标，改为直接重放设计交付的 24×24 SVG 原始路径（1.85 描边、圆角端点/连接）。CPU 芯片、内存条、GPU 卡、温度计、Wi‑Fi、齿轮、暂停、返回等图标恢复为定稿形状；原始 SVG 归档在 `resources/icons/svg/`。

## [0.3.2] - 2026-12-20

### 修复

- 修复 0.3.1 打开主面板后的可见频闪：ClearType 文字原先在 GDI+ 图像提交到窗口之后直接画到窗口 DC，形成两次可见的表面更新。现在先将面板内容（GDI+ 图形 + ClearType 文字）合成到同一张离屏位图，再用一次 `BitBlt` 提交到窗口，消除中间帧。

## [0.3.1] - 2026-12-20

### 修复

- 修复 0.3.0 界面文字发虚：主面板改用原生 GDI ClearType 将内嵌 Inter / Noto Sans SC 字体直接绘制到不透明的窗口 DC；透明任务栏先用 ClearType 生成灰度覆盖掩码，再按预乘 alpha 合成，避免彩色描边。图标和图表继续由 GDI+ 绘制，字体资源缺失时自动回退到原 GDI+ 路径。
- 修复主面板最外一行像素可能残留未初始化位图内容。

## [0.3.0] - 2026-12-20

### 变更

- 按 `docs/ui` 的 D2 脉冲设计重做界面：512×608 DIP 主面板（CPU / 内存并排、GPU 虚线组卡、网络卡、自身开销页脚）；点击卡片进入 CPU 逐核、内存、GPU、网络、自身开销详情，左上返回 / Esc 返回上层，`显示设置`页可切换主题、任务栏显示、任务栏 GPU、刷新间隔和曲线时间范围。
- 重新实现 Dracula 暗色与蓝白浅色两套主题，直接使用设计交付的 `DraculaPalette.hpp` / `BlueWhitePalette.hpp`；系统应用主题默认跟随 Windows，设置中可手动固定。新增 `ui_paint` 的 GDI+ 圆角卡片、线性图标、按字体基线排版、渐变趋势线和 D2 徽标；内嵌设计交付的 D2 主图标与深浅任务栏托盘图标。
- 任务栏监控条改为 D2 脉冲：全部指标 306×44 / 仅网速 92×44 / 仅硬件 204×44 DIP，透明无底板；CPU / GPU 双行含 15 点趋势和右对齐占用率、温度，内存 254° 圆弧表盘，下载/上传速率；支持面板主题独立的系统任务栏深浅色。左键切换主面板，右键直接进入显示设置。
- 新增 `core/history` 时间戳历史：1 秒 / 2 秒采样共用按真实 QPC 时间计算的时间窗，GPU 按 LUID 分开存历史，无效数据断线；任务栏固定近 30 秒（前 14 个 2 秒桶取峰值、最后一点为最新值），面板可选 30 / 60 秒。
- 新增 `core/thermal` 温度余量分档：以各传感器的有效参考上限计算 >30 / 15–30 / 5–15 / ≤5°C 四档颜色；CPU 仅对已知型号给参考上限（如 i9-13900HX 100°C），NVIDIA GPU 从 NVML 读取核心 slow-down 温度阈值；缺读数首页隐藏温度、任务栏显示 `—`，缺上限保留中性读数。加入 `GpuAdapterSample::temperatureLimitC`。
- 新增 `core/hardware_info` 并补充设备型号：一次性读取 CPU 拓扑与缓存、内存模组（SMBIOS Type 17）、显卡驱动日期/PCI ID 和 `Win32_ComputerSystem` 设备型号，后台线程缓存；任务栏通过 `TryGetHardwareInfo` 非阻塞读取 CPU 参考上限。内存详情显示设备型号与总容量。
- 显示设置和主题偏好持久化到 `HKCU\Software\WindowsMonitor`（ThemePreference、TaskbarMode、TaskbarGpu、SampleIntervalMs、PanelHistorySec）；采样线程支持运行时修改 1 / 2 秒间隔。
- 内嵌 Inter v4.1（Regular 400 / Bold 700）与 Noto Sans SC v2.004（Regular 400 / Bold 700）字形子集：包含界面用到的 162 个汉字，另按 Jun Da 常用字频率补充 1000 个新汉字及 ASCII/标点，字体资源约 0.99 MB。首次使用解包到 `%LOCALAPPDATA%\WindowsMonitor\fonts`，缺失时回退 Segoe UI / Microsoft YaHei UI。

## [0.2.2] - 2026-12-20

### 修复

- 温度模块从 LibreHardwareMonitorLib 0.9.4 升级到 0.9.6，彻底移除 WinRing0；不再触发 Defender 的 `VulnerableDriver:WinNT/Winring0` 告警。
- 温度辅助进程的载荷扩展为 1 个 exe 和 12 个 DLL（LHM 0.9.6 及其最小依赖闭包），仍全部内嵌在发布 exe 中、按需解包。
- LHM 0.9.6 的 CPU 温度需要单独安装 PawnIO（2.2.0，官方签名安装包）；未安装 PawnIO 时 GPU 温度仍可用，CPU 温度显示不可用，不会伪造。

### 变更

- 温度资源改用 0.9.6 的 net472/win-x64 版本：DiskInfoToolkit 1.1.2、RAMSPDToolkit-NDD 1.4.2、HidSharp 2.6.4、BlackSharp.Core 1.0.7 以及所需的 Microsoft 运行时程序集；更新第三方许可证说明。
- 当前 `VERSION` 为 `0.2.2`，发布产物为 `WindowsMonitor-0.2.2-win-x64.exe`。

## [0.2.1] - 2026-12-20

### 变更

- 主程序 manifest 从 `asInvoker` 改为 `requireAdministrator`：启动 `WindowsMonitor.exe` 时由 Windows UAC 询问，确认后主程序以管理员权限运行。诊断探针、温度探针、校准和测试程序仍然使用普通权限。
- 开机启动从 `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` 改为任务计划程序中的 `WindowsMonitor` 任务：用户登录后延迟 3 秒以最高权限启动主程序；任务只允许 SYSTEM、Administrators 和当前用户修改，并在切换时清理旧的 Run 值。
- 温度辅助进程由已提升的主程序启动，继承管理员令牌，不再需要“以管理员身份重启温度监控”才能读取 CPU 温度。
- 发布脚本增加 `requireAdministrator` manifest 检查；CLI 冒烟通过 `RunAsInvoker` 兼容层绕过 UAC，以免本地发布脚本卡在确认框。

### 注意

- 每次启动主程序都会出现 UAC 提示；取消确认不会启动。
- 开机自启由任务计划程序的最高权限任务完成，不显示 UAC 提示。

## [0.2.0] - 2026-12-19

### 新增

- 版本号单一来源：根目录 `VERSION` 生成 `wm_version.h`、Windows `VERSIONINFO`（FileVersion / ProductVersion）和 `asInvoker` manifest；托盘菜单增加“关于 WindowsMonitor”，详情弹窗显示版本号，`WindowsMonitor.exe --version` 可查询版本。
- 单文件发布：`WindowsMonitor.SensorHost.exe` 与 `LibreHardwareMonitorLib.dll`、`HidSharp.dll` 作为 RCDATA 资源内嵌在主程序；启用温度监控时按载荷 SHA-256 解包到 `%LOCALAPPDATA%\WindowsMonitor\runtime\<sha256>\` 并校验，旧版本目录在下次启动时尽力清理。
- 本机发布脚本 `tools/release.ps1`：校验版本/tag/干净工作树、构建、运行测试、检查 PE 版本资源与导入表（只允许 Windows 系统 DLL）、在只含单个 exe 的空目录中做冒烟测试，并生成 `dist\WindowsMonitor-<version>-win-x64.exe`、`SHA256SUMS` 和发布元数据。
- `--prepare-temperature` 命令行选项，预热并校验内嵌温度辅助进程载荷，供发布脚本冒烟测试使用。

### 变更

- 构建输出 `build\bin` 不再散放 `WindowsMonitor.SensorHost.exe` 和两个 DLL；它们只作为主程序内嵌载荷存在，构建中间文件保留在 `build\sensorhost`。
- `wm_temp_probe.exe` 和单元测试也内嵌同一份温度载荷；新增内嵌载荷解包、复用和损坏修复测试。

### 已知限制

- 尚未配置代码签名和安装包；SmartScreen 可能对新的未签名下载提示警告。
- 温度功能仍依赖系统自带的 .NET Framework 4.8；Windows 10 1809 等旧系统需另行安装。
- 发布仅在本机通过 w64devkit 工具链验证，尚未接入 CI。
