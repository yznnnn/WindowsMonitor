# WindowsMonitor 设计说明

## 目标

做一个常驻 Windows 10/11 托盘的性能监控工具，资源占用尽量小。主程序通过 UAC 确认后以管理员权限运行，不安装系统服务或内核驱动。基础指标和可选温度功能分开，传感器不可用时明确显示“不可用”，不伪造数据。

## 已确定的实现选择

| 项目 | 选择 |
|---|---|
| 主程序 | C++20，MSVC / Win32；本地验证使用 w64devkit GCC |
| UI | Win32 窗口 + GDI/GDI+ 双缓冲；不使用 WebView / Electron / WinUI |
| 定时器 | waitable timer，默认 1 Hz，显示设置可改 2 Hz（0.5 Hz），带 50 ms tolerance |
| CPU 总占用 | `GetSystemTimes` 差值 |
| 物理内存 | `GlobalMemoryStatusEx` |
| 提交内存 | `GetPerformanceInfo`（留作详情扩展） |
| GPU | DXGI 枚举适配器 + PDH `GPU Engine` / `GPU Adapter Memory`，已实现 |
| GPU 驱动版本 | SetupAPI 显示设备属性，按 LUID 关联 DXGI 适配器；NVIDIA 短版本号和 CUDA 版本来自 NVML，已实现 |
| 每网卡网速与 IP | IP Helper `GetAdaptersAddresses`（首选单播地址）+ `GetIfTable2`，64 位收发字节计数差值 / QPC 实际间隔，已实现 |
| 温度 | 独立可选的 `SensorHost.exe`，.NET Framework C# + LibreHardwareMonitorLib 0.9.6（CPU 温度需要 PawnIO 2.2.0），命名管道 IPC，已实现 |
| VNT 组网 | 内嵌 vnt v2.0.13 的 `vnt2_web.exe`（RCDATA 401），主程序解包启动为独立子进程（Job `KILL_ON_JOB_CLOSE`），`127.0.0.1` 临时端口 + 每启动随机 Bearer 令牌，经 `/api/*` 管理多个组网配置；已实现 |
| 任务栏监控条 | 每个 `Shell_TrayWnd` / `Shell_SecondaryTrayWnd` 一个无激活透明子窗口，每屏独立 DPI，默认开启，已实现 |
| 打包 | 单个 `WindowsMonitor.exe`；版本号来自根目录 `VERSION`；可选温度辅助进程与第三方 DLL 作为 RCDATA 内嵌，启用时解包到 `%LOCALAPPDATA%\WindowsMonitor\runtime\<sha256>\`；后续加签名安装包 |

严格来说 C++ 和 Rust 对这个程序的运行时效率没有可测差异。选择 C++ 是因为 Win32、PDH、COM 和托盘 API 可以直接使用，二进制没有额外运行时依赖。

## 代码分层与依赖

源码按职责分层，并由独立的 CMake 目标约束依赖方向：

- `wm_model`：不依赖 Win32 采集器的模型层：指标计算、时间戳历史、值格式化、温度/主网卡/任务栏 GPU 选择、设置校验、采样计划和托盘 tooltip 文本。
- `wm_collectors`：采样器、PDH/DXGI GPU 详情、WMI 硬件清单、IP Helper 网速/IP、温度管道与载荷。依赖 `wm_model`，对外封装系统库依赖。
- `wm_vnt`：VNT 组网适配层：vnt2_web 载荷解包、子进程与 Job/日志捕获、WinHTTP+JSON API 客户端、后台控制线程与快照发布、本机配置档案读写。依赖 `wm_model`，不依赖 `platform`/`ui`，只由 `src/app` 与 `wm_tests` 链接。
- `wm_platform`：HKCU 设置读写、任务计划开机启动、DPI/路径/全屏和 QPC 频率等 Win32 辅助。只依赖模型的设置类型与校验入口。
- `wm_ui`：主面板、托盘、任务栏监控条、绘制、字体和主题。只链接 `wm_model` 与 `wm_platform`，不依赖系统采集器或进程生命周期代码。Flyout 的窗口/输入状态在 `flyout.cpp`，页面绘制在 `flyout_pages.cpp`，公共渲染上下文与主页面在 `flyout_render.cpp`。
- `WindowsMonitor`：只有 `src/app/` 中的入口和 `App` 生命周期编排，组合上述库并附带版本/UI 资源。
- `wm_model_tests` 只链接 `wm_model`；`wm_tests` 链接 `wm_collectors` 与 `wm_model`，覆盖完整链路；`tools/` 中的探针和校准工具通过 `wm_collectors` 使用采集器（校准工具另需 D3D 库）。

依赖方向固定为 `app → ui → model/platform`、`app → collectors → model`，不允许反向 include，也不允许 UI 直接链接系统采集器。纯配置结构（`UiSettings`，主题和任务栏模式使用有类型的枚举）在 `core/app_settings.h`，注册表实现留在 `platform/settings.*`。Registry 值和 UI 动作都经 `core/settings_update.*` 的唯一校验入口，UI 动作到设置字段的映射在 `ui/ui_actions.h`；App 只处理校验通过后的保存、刷新和采样副作用。设置由 App 单一持有并一次保存整个 `UiSettings`；视图只接收只读设置，不直接读写注册表。界面复用的字节/速率/数值格式化和值/单位拆分在 `core/format.*`，内存占用率、温度状态、主网卡、任务栏合计网速及任务栏 GPU 选择在 `core/view_model.*`，避免不同视图各写一套判断。后台硬件清单 `HardwareInventory` 由 App 创建并持有，App 通过非阻塞的 `TryGet()` 将已发布结果作为只读输入传给视图，绘制路径不访问清单服务；结果晚于首帧时，App 用短暂的 `WM_TIMER` 轮询后主动刷新一次，暂停刷新时也能补上 CPU 型号、设备型号和温度上限。头文件只暴露实际依赖的类型；CMake 目录模块见 `cmake/`。

## 进程与线程

```text
WindowsMonitor.exe（管理员权限，单进程，UAC 确认）
├─ UI 线程
│  ├─ 隐藏的顶层窗口：接收 TaskbarCreated、电源、会话通知
│  ├─ 托盘图标与右键菜单
│  ├─ 按需创建的详情弹窗
│  └─ 每个任务栏一个的任务栏监控条（透明、不激活子窗口）
└─ Sampler 线程
   ├─ CPU 总占用
   ├─ 物理内存
   ├─ 自身 CPU / 私有字节 / GDI / USER 对象
   ├─ 详情弹窗可见或任务栏需要 GPU 详情时：每核 CPU、GPU（PDH、驱动版本、NVIDIA 短版本号、CUDA 版本）
   └─ 详情弹窗可见或任务栏监控开启时：每网卡接收/发送速率与 IP 地址（IP Helper）

可选（温度功能启用时才启动）：
WindowsMonitor.SensorHost.exe（.NET Framework C#）
└─ LibreHardwareMonitorLib → 命名管道 → 主程序
```

主程序使用隐藏的顶层窗口而不是 `HWND_MESSAGE`，因为只有顶层窗口能接收 `TaskbarCreated` 等广播消息。该窗口永不显示。

## 采样策略

- 默认每 1 秒采样一次，可在显示设置改为 2 秒；使用 waitable timer 和 50 ms tolerance，切换间隔后立即重启计时器。历史以 QPC 时间戳记录，1 秒 / 2 秒采样共用同一时间窗逻辑。
- 不使用 `timeBeginPeriod(1)`，不使用忙轮询。
- CPU 和自身 CPU 使用两次累计值求差；时间间隔使用实际经过时间，不假设正好 1 秒。
- 睡眠、锁屏或用户暂停时停止采样；恢复后重新建立基准，丢弃第一次可能产生尖峰的样本。
- 采样线程只把最新 `Snapshot` 写入一个小型互斥保护的最新值缓冲区；UI 读取快照，不直接调用采样 API。
- 主程序只在托盘图标、tooltip、详情弹窗或任务栏监控条实际需要时更新对应数据。GPU 和每核 CPU 的 PDH 查询在详情弹窗可见、或任务栏处于需要 GPU 的模式（全部指标 / 仅硬件）时打开；仅网速模式不启用 GPU 采样。每网卡网速和 IP 在详情弹窗可见或任务栏需要网速时读取；任务栏“仅硬件”模式不启用网速采样；不再需要时清空基准。温度辅助进程只在菜单启用温度监控后运行，关闭温度监控或退出主程序时停止。
- 上述界面可见性与采样开关的组合由 `core/sampling_policy.*` 的纯函数 `BuildSamplingPlan` 统一计算并有单元测试覆盖；App 只读取 `detailsActive` / `networkActive` 结果，不再内联一组分散的条件判断。
- 稳态不写磁盘；开机启动使用任务计划程序中的 `WindowsMonitor` 任务（登录时运行、最高权限），不再写 HKCU 的 Run 键。

## 托盘与主面板（D2 脉冲）

- `Shell_NotifyIconW`，使用 `NOTIFYICON_VERSION_4` 事件。托盘图标资源改用设计交付的 D2 图标（101 主图标 / 102 深色任务栏 / 103 浅色任务栏）并内嵌在 exe 中，按 `SystemUsesLightTheme` 选择深浅变体；不再每秒重绘 CPU 环。左键打开主面板，右键打开菜单。
- 主面板第一次打开时才创建，隐藏时不绘制。基准 512×608 DIP：标题栏 60，CPU / 内存卡各 235×172（x=16 / 261，y=60），GPU 组卡 480×92×N（从 y=242 起，单 GPU 时减少 92），网络卡 480×134，页脚 38；窗口圆角 17、卡片圆角 12、左右留白 16、卡间距 10。
- 标题栏包含 D2 徽标（主页面）、页面标题与返回箭头（详情/设置）、实时或暂停状态点、`1 Hz` / `0.5 Hz`、暂停/继续按钮和显示设置按钮。状态点实时使用 `live` 色，暂停使用 `hot` 色。空格切换暂停，Esc 返回上层；主页再按 Esc 收起面板。
- CPU / 内存卡：图标、标题、箭头、大号百分比；CPU 卡右侧是温度图标与温度（有读数才显示），下方是 CPU 型号或 `已用 x / y GB`，卡片底部是带 25/50/75% 网格的渐变趋势线。CPU / 内存卡点击后分别进入占用率详情、逐核网格、物理内存与设备信息页。
- GPU 组卡：每张 GPU 一行（92 DIP）：`GPU N`、核显/独显徽标、适配器名、右箭头、占用率（28 DIP）、温度、趋势线、显存用量。点击某行进入该卡详情页：专用/共享显存、核心温度与余量状态、驱动版本、Windows 驱动号、CUDA 版本；核显没有温度读数时显示“暂无读数”，不用 CPU 温度代替。
- 网络卡：显示主网卡的名称（如 WLAN/以太网）、下载/上传速率与各自趋势线、IPv4/IPv6。速率、状态、地址和趋势历史都来自同一主网卡（`SelectPrimaryNetwork`）；断开后显示“已断开”，清除旧地址与速率。网络详情页顶部把下载和上传趋势卡并排放在同一行（各 235×138 DIP，间距 10，y=60），下方紧接所有适配器（列表从 y=243 开始）；每个适配器是一张独立的卡片（高 116 DIP = 52 标题区 + 28 地址行 + 30 跃点行 + 6 底部留白，卡片间距 6）：序号、名称、型号描述、物理/虚拟网卡类型、连接状态；IPv4 与 IPv6 合并在同一地址行，IPv4 组贴左端、IPv6 组贴右端，两族都存在时 IPv4 组最多占地址行宽度的约 40%，溢出的地址各自用省略号截断、互不碰撞；只有一族地址时仍固定在对应端，无地址或断开时显示“无 IP 地址”/“未连接”占位。地址行下方的“接口跃点”行显示 `IPv4 自动/手动 N · IPv6 自动/手动 N`，缺失协议族显示不可用；右侧“编辑”打开面板内浮层，输入 1–9999 并同时写入可用的 IPv4/IPv6，或选择“恢复自动”。编辑器只保留保存、恢复自动和取消三个命中区，接管数字、退格、Enter、Esc 键并阻止透传到滚动与暂停快捷键。内容区在固定标题栏下滚动（滚轮、PageUp/PageDown、方向键、Home/End），右侧滚动条按实际卡片总高度计算位置；`paint::SetGdiTextClip` 把同一裁剪矩形应用到后绘制的 ClearType 文字，GDI+ 图形使用 `Graphics::SetClip`，避免滚动内容盖住标题栏。
- 页脚左侧是 `自身开销 CPU x% · 内存 y`（点击进入自身详情），右侧是 `近 60 秒`（点击在 30/60 秒间切换）。主页趋势默认 60 秒；这个设置不影响固定显示近 30 秒的任务栏。
- 显示设置页：主题（深色 Dracula / 浅色蓝白）、任务栏显示（全部指标 / 仅网速 / 仅硬件）、任务栏 GPU（按当前适配器列出）、刷新间隔（1 秒 / 2 秒）、曲线时间范围（30 秒 / 60 秒），底部有自身开销与版本入口。改动通过 `ui::kFlyoutActionMessage` 回传 App、立即重绘并持久化到 `HKCU\Software\WindowsMonitor`（ThemePreference / TaskbarMode / TaskbarGpu / SampleIntervalMs / PanelHistorySec）。默认 ThemePreference=2，深色 Dracula（`DraculaPalette.hpp`）；1 = 蓝白（`BlueWhitePalette.hpp`），0 是旧版“跟随 Windows 应用主题”设置，读取时继续兼容；任务栏主题始终跟随系统任务栏，独立于面板主题。
- 详情页宽 512 DIP、高度随内容自适应（上限 608 DIP，内容底部留白 24 DIP）：CPU 详情有占用率趋势、处理器/封装温度信息行和最前 64 个逻辑核的逐核网格（≤32 核用 16 列，>32 核用 32 列），逐核卡片高度随网格行数收缩（单行 111 DIP、双行 202 DIP）；内存详情有趋势、物理内存条与已用/可用、设备型号与总容量，设备信息行数随型号是否可用变化；GPU 详情有趋势、专用/共享显存、核心温度状态、驱动/CUDA，信息行按实际行数排版并在超限时压缩行高；网络详情有同一行并排的下载/上传趋势卡和适配器列表，适配器较少时窗口收缩到列表底部，超出上限时内容区滚动且滚动范围与当前面板高度一致；自身详情有版本、进程资源和刷新间隔/状态；显示设置页高度贴合底部入口卡片；接口跃点编辑浮层按当前面板高度垂直居中。
- 点击/按键统一走按逻辑 DIP 记录的命中区，DPI 缩放后换算；悬停时可在卡片、按钮或分段选项上看到 accent 半透明高亮。绘制只使用快照、历史、设置和 App 传入的已发布硬件信息，不查询硬件、不追加历史样本。主面板高度随 GPU 行数变化；读取 GPU 详情或暂停恢复的第一帧保留上一次的行数，避免布局闪缩。
- 弹窗位置由锚点矩形与显示器工作区计算并 clamp，支持 Per-Monitor DPI Awareness V2；`WM_DPICHANGED` 后重新布局。关闭/失焦时通过 `ui::kFlyoutActionMessage` 通知 App 重新计算采样活跃状态。

### 历史、温度与硬件数据

- `src/core/history.*` 保存带 QPC 时间戳的 `Snapshot` 历史（CPU、内存、每 GPU 按 LUID 区分、主网卡下载/上传）；`SampleHistory::Series` 按时间窗取点，1 秒与 2 秒采样都基于真实时间而非样本数，无效数据表示为 `nullopt`。`TaskbarWave` 固定 15 点：前 14 个各覆盖 2 秒并取峰值，最后一点取最新值；空桶保持缺失，绘制时断线，不画成 0。暂停/断流/恢复的长时间空档会自然断开曲线。
- `src/core/thermal.*`：以该传感器的参考上限减读数得到余量；>30°C 绿、>15–30°C 黄、>5–15°C 橙、≤5°C 红，边界归入更热一档。无读数时首页不显示温度、任务栏显示 `—`；有读数但没有可信上限时使用中性文字。CPU 参考上限只对已知型号给出（`i9-13900HX` 为 100°C），未知型号返回空；GPU 上限来自 NVML 的核心 slow-down 温度阈值（`GpuAdapterSample::temperatureLimitC`），不使用关机/热点/显存温度，也不再把 87°C 当通用默认值。
- `src/core/hardware_info.*`：`HardwareInventory` 由 App 创建并在后台一次性采集；worker 与对象共享状态，退出时不 join 可能卡在 WMI 的线程。完成后发布不可变结果，App 通过非阻塞的 `TryGet()` 读取并传入视图，WMI 未就绪时显示不可用或等待下一次刷新，绝不在绘制中阻塞等待。CPU 字段来自 `Win32_Processor`；内存模组来自 `Win32_PhysicalMemory`；GPU 驱动日期与 PCI ID 来自 `Win32_VideoController`；设备型号来自 `Win32_ComputerSystem`。`Win32_Processor.MaxClockSpeed` 只当基础频率读取。读不到的字段整行省略，不用 0 代替。
- `src/core/view_model.*` 负责匹配 CPU Package / GPU Core 读数与上限（CPU 上限所需的硬件清单作为显式参数传入）、统一内存占用率的有效性判断，以及主网卡单卡速率 `PrimaryNetworkRate` 与任务栏整机合计 `TaskbarNetworkRate` 两套明确策略。`src/ui/ui_paint.*` 提供 GDI+ 圆角矩形、线性图标、按基线排版的文字、按时间戳映射的趋势图和 D2 徽标；`src/ui/theme.h` 把设计交付的两份调色板转成运行时 Palette。
- 图标：`ui_paint.cpp` 按设计交付的 24×24 SVG 图标路径（1.85 描边、圆角端点/连接）重放 M/L/H/V/Q/A/Z 及相对指令；CPU、内存、GPU、温度计、网络、暂停、设置、返回、箭头等使用定稿图标。对应 SVG 原文归档在 `resources/icons/svg/`，是设计交付包（暂存于本仓库 Git 对象库）中的原始路径，未从第三方图标库取用。
- 字体：内嵌 Inter v4.1（Text optical-size 实例，Regular 400 / Bold 700，主要用于标题、百分比、温度与网速）和 Noto Sans SC v2.004（Regular 400 / Bold 700，主要用于中文与正文）。字形子集包含界面用字、按 Jun Da `Modern Chinese Character Frequency List` 频率顺序补充的 1000 个新常用汉字（取到原始字频表第 1143 位）以及 ASCII/常用标点，约 0.99 MB；清单见 `resources/fonts/glyphs.txt` 与 `extra-frequency-1000.txt`。当前 `src/ui`、`src/app`、`src/core` 中的汉字均已覆盖；接口跃点界面新增“跃”，并补齐了原界面遗漏的“拟、删、距”。字体以 RCDATA 资源 201–204 内嵌，首次使用时解包到 `%LOCALAPPDATA%\WindowsMonitor\fonts` 并由 GDI+ `PrivateFontCollection` 加载；资源缺失时回退 `Segoe UI` / `Microsoft YaHei UI`。文字上升高度取自创建字体时缓存的 `FontFamily` 度量，避免通过 `Font::GetFamily` 的临时包装破坏 GDI+ 字体引用。
- 文字渲染：GDI+ `DrawString` 在 125% / 150% 等非整数缩放下只有灰度抗锯齿，小字号粗体会发虚。主面板改用原生 GDI ClearType（`ExtTextOutW`、`CLEARTYPE_QUALITY`，像素字号按 DPI 取整，使用同一批已加载的内嵌字体）；`BeginGdiTextPass` 收集文字操作，形状/图标仍画在 GDI+ 位图上，`FlushGdiTextPass` 将 ClearType 文字叠加到同一张离屏缓冲，最后用一次 `BitBlt` 提交给窗口，避免先在窗口落下无字图形、再补文字的两次表面更新（0.3.1 的可见频闪）。任务栏是逐像素透明分层窗口，改为在临时黑白 DIB 上用 ClearType 栅格化字形、取 max(R,G,B) 作为灰度覆盖，再按预乘 alpha 合成到分层 DIB，获得 hinting 但不带彩色描边。字体资源缺失时 `BrandGdiFontsAvailable()` 返回 false，自动退回原 GDI+ 文字路径。
- GPU 采集仍在详情激活时打开 PDH、DXGI、SetupAPI 与 NVML 路径；`DetailsCollector` 额外读取 NVML 温度 slow-down 阈值、核心/显存频率与功耗。显存容量沿用 DXGI，不用会被截断的 `Win32_VideoController.AdapterRAM`。

## 任务栏监控条（D2 脉冲，每显示器）

- 默认开启；托盘右键菜单“在任务栏显示监控”可以开关，状态保存在 `HKCU\Software\WindowsMonitor\TaskbarBarEnabled`。显示设置里的“任务栏显示”可选全部指标 / 仅网速 / 仅硬件（`TaskbarMode`），宽度分别为 306 / 92 / 204 DIP，高度 44；任务栏 GPU 行由 `TaskbarGpu` 选择对应适配器的独立历史。默认 TaskbarGpu=-1（没有保存值）时自动使用枚举到的第一块独显，没有独显时退回第一块适配器；用户在显示设置里点选后会保存明确的适配器索引。主面板显存用量数字后始终带单位，例如 `481.6 MB / 7.8 GB`。
- 使用 `EnumWindows` 枚举所有 `Shell_TrayWnd` 和 `Shell_SecondaryTrayWnd`，每个任务栏对应一个 `TaskbarBar` 条目。自动隐藏或全屏时宿主可能暂时不可见，因此枚举时不要求可见；宿主消失或不在枚举中时销毁对应窗口，新出现的任务栏会补建。
- 每个监控条是带 `WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE` 的子窗口：先创建隐藏顶层 `WS_POPUP` 分层窗口，再 `SetParent` 到任务栏并设为 `WS_CHILD`。窗口由本进程拥有，不注入代码、不安装全局钩子。横向放在 `TrayNotifyWnd` 左侧（副任务栏留 88 DIP 给时钟）；窗口宽按模式为 306 / 92 / 204 DIP，高为任务栏高减上下各 2 DIP；每次采样重读宿主与通知区矩形，DPI / 任务栏宽度变化会重新定位。
- 透明底板：使用 GDI+ 画到 32 位预乘 alpha DIB，再以 `UpdateLayeredWindow`（`ULW_ALPHA`）合成，清屏为近乎全透明以保持整条可点击；不绘制可见底板、边框或选中短线。调色板来自设计交付的 `DraculaPalette.hpp` / `BlueWhitePalette.hpp`，按 `SystemUsesLightTheme` 选择，深浅主题分别测试。若分层更新失败，回退为色键透明旧路径。
- 全部指标布局（DIP）：CPU / GPU 两行（基线 17 / 36），标签在 x=1，占用率右对齐 x=106，温度右对齐 x=151；每行趋势线固定 15 点 x=32+2.5i、高 12.8、线宽 1.35、圆角、同色 13% 填充，使用共享历史的 `TaskbarWave`（前 14 段取 2 秒区间峰值，第 15 点为最新值）。内存表盘圆心 (183,22)、半径 17.6、线宽 2.8、自 143° 顺时针 254° 底轨（22% 透明），彩色弧长为占用率比例，中央显示整数百分比（100% 时数字字体缩至 10.6 DIP）。下载在上、上传在下，数值右端 x=268、单位起点 x=272（由 `FormatByteRate` 给出同一数值与单位）；速率使用 `TaskbarNetworkRate` 的物理网卡合计策略，缺失速率显示 `—`。
- 仅硬件模式（204 DIP）显示 CPU、GPU 与内存表盘并隐藏网速；仅网速模式（92 DIP）把网速组左移到原点，数值右端 52、单位起点 56。长数值按现有换算选择合适单位；GPU 切换时读取该卡自己的历史，不继承旧卡曲线。内核显/独显的标签沿用当前适配器身份，不把 CPU 温度当核显温度。
- 点击不激活：`WS_EX_NOACTIVATE`、`WM_MOUSEACTIVATE` 返回 `MA_NOACTIVATE`。左键向隐藏窗口发送被点击的监控条 HWND：面板可见时收起、隐藏时以该 bar 为锚点展开；右键向隐藏窗口发送菜单请求，打开与托盘图标相同的右键菜单（`ShowContextMenu`，包含打开详情、暂停/继续刷新、任务栏显示监控、温度监控、开机启动、关于和退出），不再直接跳到显示设置页；设置页仍可通过主面板右上角齿轮进入。`WM_SETCURSOR` 为手形。`TaskbarCreated`（Explorer 重启）、`WM_DISPLAYCHANGE`、每次采样都会同步任务栏列表并重建失效窗口；锁屏/睡眠只暂停采样和面板，不销毁监控条。
- 任务栏曲线固定显示近 30 秒，不受显示设置里的 30/60 秒面板时间范围影响；暂停或采样失败时没有新快照，数值和曲线一起冻结，恢复后按 QPC 时间戳留下空白断线。纵向任务栏保留简单的纵向文本布局分支（当前环境未实测）。
- 该方案依赖 Explorer 的任务栏窗口类及 `TrayNotifyWnd` 布局，不是公开扩展接口。Windows 11 副任务栏的 88 逻辑像素是经验回退值；若系统任务栏布局大幅变化，可能需要调整 `TaskbarBar` 中的定位。

## VNT 组网

### 冒烟结论（vnt2_web v2.0.13）

在接入前用真实 `vnt2_web.exe`（`vnt2-x86_64-pc-windows-msvc-v2.0.13.zip`，SHA-256 与上游 release 一致）做了完整冒烟，以下行为写进了适配层与测试：

- 启动 `--addr 127.0.0.1:0 --token <32+ 字符>` 可绑定临时端口，stdout 打印 `INFO HTTP API Listening on http://127.0.0.1:<port>`；就绪约 110–150 ms。缺省 token 会自动生成并打印，短 token 也被接受，因此令牌必须由主程序用 `BCryptGenRandom` 自行生成。端口占用时进程退出码 1、stderr 为 Win32 10048；非法 `--addr` 退出码 2。
- 所有 `/api/*` 需要 `Authorization: Bearer <token>`，失败返回 HTTP 401；业务错误统一为 **HTTP 200 + `{"code":-1,"msg":...}`**（仅请求 JSON 格式错误为 422），客户端必须解析包体 `code`。
- 配置接口 `POST /api/config {file_name?, config}`：不传 `file_name` 会生成毫秒时间戳名且不返回，所以主程序总是传入 `vnt-<16hex>.toml`；无扩展名自动补 `.toml`，其它扩展名、`..` 与路径分隔符被拒绝；保存时按 `StartConfig` 严格校验（缺 `network_code`、无 `server` 且无 `ip` 等直接报错）。TOML 的 `config_name` 即显示名。
- `POST /api/start` 是**异步**的，成功只表示已受理；之后 `/api/start/status` 变为 `running` 或 `stopped`。失败时 `stopped` 实例残留在 `/api/instances`，需 `DELETE /api/instance?file_name=` 清理。失败原因分两处：TUN 创建等 vnt-core 错误写入 `/api/instance/logs`（最后一条 `error`，如“创建 TUN 失败：权限不足…”）；同组网冲突仅在进程 stdout（`ERROR 启动 VNT 实例 <file> 失败: 启动冲突：…未指定 device_id…`），实例日志只有 `[warn] 启动中断`。主程序因此同时读取 API 日志与捕获的 stdout。
- 运行中修改配置保存成功但实例保持旧配置，`/api/info` 的 `config_changed` 为 true，`POST /api/restart`（约 10 ms，约 120 ms 回到 running）后生效；运行中的配置禁止删除（“此配置已被使用，不能删除”）。重复 start 返回 `code:-1` 且不影响原实例；stop 幂等并立即移除实例。
- `/api/info` 提供 `ip/prefix_len/online_client_num/offline_client_num/direct_client_num/server_info[{connected,server_rtt}]/nat_type/encrypt/config_changed/current_config_name` 等字段。`no` 模式无需管理员即可连公共服务器（实测约 120–130 ms 到 running；`tun` 在非提权下 200 ms 内失败并给出管理员提示；2 秒内变为 Online）。
- 资源：空闲 `vnt2_web` 工作集约 19.5 MB、私有约 6.2 MB、19 线程、0 子进程；2 个 `no` 模式实例时约 21 MB / 7.5 MB。强制结束进程后端口立即释放。`vnt2_web.exe` 启动时会把内嵌的 `wintun.dll` 释放到自身目录。

### 架构与实现

- 载荷：`third_party/vnt/vnt2_web.exe` 作为 RCDATA 资源 401 内嵌，`EnsureVntPayload` 按 SHA-256 解包到 `%LOCALAPPDATA%\WindowsMonitor\runtime\vnt-<sha256>\vnt2_web.exe`（使用 `vnt-` 前缀，避开温度载荷清理逻辑只识别 64 位 hex 目录的规则）；提权时目录/文件套用仅 SYSTEM/Administrators 可写 ACL，非提权回退到 `runtime-unprivileged` 供开发探针使用。`--prepare-vnt` 供发布脚本解包校验。
- 数据目录：`%LOCALAPPDATA%\WindowsMonitor\vnt\` 为 vnt2_web 的工作目录，保存 `vnt_config\*.toml`、`logs\`、`profiles.json` 与捕获 stdout/stderr 的 `vnt2-web.console.log`。提权时用 `EnsureSecureDirectory` 加固；`profiles.json` 保存档案全部字段（含 `autoConnect` 与密码）并原子写入 + 仅管理员可写 ACL。
- `wm_vnt`：`VntService` 用 `CreateProcessW` + `PROC_THREAD_ATTRIBUTE_HANDLE_LIST` 只向子进程继承 NUL 与日志句柄，`CREATE_NO_WINDOW`，绑定 `KILL_ON_JOB_CLOSE` Job，轮询捕获输出解析监听端口；就绪超时 8 秒，失败附带输出尾部。`VntApi` 用 WinHTTP 直连 `127.0.0.1`（绕代理），2/2/2/4 秒超时与 4 MB 响应上限；`ParseVntEnvelope/ParseVntInfo/...` 为纯函数并有 `wm_tests` fixture 覆盖。`VntClient` 是独立工作线程：UI 线程只投递命令（SyncProfiles/SetWatch/Start/Restart/Stop/Delete）并读取互斥保护的 `VntClientSnapshot`，变化时 `PostMessage(kVntStateMessage)` 通知 App。
- 状态机：`Stopped / Starting / Online / Offline / Error`。Start/Restart 先保存 TOML 再调用 API 并置 Starting；轮询 `/api/instances`、`/api/start/status`、`/api/info`，`stopped` 时从 stdout 的逐实例失败行或实例日志最后一条 error 取原因，然后 dismiss 残留实例；错误状态保留在快照中直到下次操作。运行中保存档案通过比较“启动时 TOML”与当前档案置 `configChanged`。服务进程意外退出时，活动状态转为 Error（“VNT 服务已退出”）。服务启动时清理不在档案列表中的 `vnt_config` 文件并重推所有档案。
- 生命周期：主程序启动时加载档案；存在 `autoConnect` 档案才立即拉起服务并请求启动。打开组网页（`Action::VntWatch`）时若已有档案且服务未运行则懒启动并轮询；有连接在运行或组网页可见时每秒轮询，其余时间不轮询；服务运行中但无活动连接且组网页关闭满 5 分钟回收 `vnt2_web`（`kIdleServiceTimeoutMs`）。主程序退出时 `VntClient::Stop()` 终止子进程并发布最终快照；Job 兜底防孤儿进程。不实现 `VntService` 级自动重连，失败后由用户再次操作重试。
- 关键目录/分层：模型层 `core/json.*`（UTF-8 JSON 解析/序列化）、`core/vnt_types.h`（档案与状态结构）、`core/vnt_profile.*`（校验、TOML 输出、`profiles.json` 往返、server 文本拆分）、`core/vnt_state.*`（`BuildVntSnapshot` 合并）；适配层 `src/vnt/*`；App 持有 `vntProfiles_` 与 `vntSnapshot_`，处理同步消息 `ui::kVntProfileMessage`（`VntProfileRequest` 校验、落盘、生成 id）、异步动作 `Action::VntConnect/VntDisconnect/VntRestart/VntDelete/VntWatch`（删除前 `MessageBoxW` 确认）和 `kVntStateMessage`。
- 界面：主面板网络卡下方“组网”卡（头部 44 DIP + 每档案行 48 DIP，最多 3 行，超出显示“查看全部 N 个”；无档案显示“暂无组网配置”引导），每行含状态点、名称、状态摘要、连接/停止胶囊按钮；点击行或头部进入“组网”详情页。详情页内容区可滚动（与网络详情共用 `contentScroll_` 与滚动条绘制）：档案卡片 116 DIP（状态徽标、信息行、连接/停止、重启、编辑、删除）与底部“+ 新建组网配置”。编辑浮层为 432×432 DIP 居中面板，7 个文本字段（显示名称、服务端、组网编号、组网口令（星号掩码）、设备名称、固定虚拟 IP、MTU）分两列排布，加设备模式（虚拟网卡/无网卡）与启动时自动连接（开/关）分段控件；Tab/上下键切换字段、Enter 保存、Esc 取消、点击字段聚焦；保存通过同步消息交 App 校验，错误直接显示在浮层中。新界面汉字均在现有字体子集内（“码/填/添/迟/闭”等缺失字已用“口令/请输入”等措辞规避）。
- 已知边界：首版只开放 `tun`/`no`，`tap` 需预装 tap-windows 未接入；与 VNT Desktop 等同机组网编号客户端冲突时表现为启动失败的 Error 文案；vnt2_web 的 `/api/*` 是上游内部接口，已锁定 v2.0.13 并在 `wm_vnt` 做薄适配，升级需回归 `wm_tests` fixture 与探针；非提权冒烟覆盖了 `no` 模式在线/重启/冲突/TUN 失败路径，TUN 成功路径依赖主程序 `requireAdministrator` 需在提权环境验证。

## GPU 采集

- 使用 DXGI `EnumAdapters1` 枚举非软件、非远程适配器，读取描述名、LUID 和 `DedicatedVideoMemory`。RDP 会话中 DXGI 还会返回一块描述成真实核显、但 LUID 与驱动版本属于 Microsoft Remote Display Adapter 的重复适配器；SetupAPI 的设备实例 ID 以 `SWD\REMOTEDISPLAYENUM\` 开头，识别后跳过，避免同一块核显出现两次。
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
- GPU 采集在详情弹窗可见或任务栏处于需要 GPU 详情的模式（全部指标 / 仅硬件）时才打开 PDH 查询，并重新执行 DXGI、SetupAPI 与 NVIDIA NVML 信息枚举；不再需要后释放。
- 若 PDH 中出现不属于当前适配器列表、也不是被忽略的软件/远程适配器的 LUID（例如显卡驱动更新或设备重启改了 LUID），会立即重新枚举适配器并重新匹配，避免旧进程长期显示占用率 `—` 和“显存不可用”。
- 温度不通过 PDH 获取，而是由可选的 `WindowsMonitor.SensorHost.exe` 单独读取；未启用温度监控时显示“不可用”。

## 每核 CPU

- 使用 PDH `\Processor Information(*)\% Processor Time`。
- 实例名形如 `0,5`，按处理器组和逻辑索引排序，跳过 `_Total`。
- 某些空闲/停靠核心可能返回 `PDH_CSTATUS_INVALID_DATA`；此时该核心本次显示 0%，保持核心数量和位置稳定。
- 只在详情弹窗可见或任务栏处于需要 GPU 详情的模式（全部指标 / 仅硬件）时采样。

## 每网卡实时网速与 IP 地址

- `GetAdaptersAddresses(AF_UNSPEC)` 返回 Windows 网络连接中可见的适配器列表；跳过 `IF_TYPE_SOFTWARE_LOOPBACK`。默认列表不包含 WFP/QoS 等过滤层，代码仍显式跳过 `FilterInterface`，避免把同一物理网卡的多个过滤层重复计为网卡。
- 用适配器 LUID 匹配 `GetIfTable2` 的 `MIB_IF_ROW2`，读取 64 位 `InOctets` / `OutOctets`，不读取 32 位旧接口，避免高频流量下计数回绕。
- 从同一个 `GetAdaptersAddresses` 结果读取 `FirstUnicastAddress`，只收集 `DadState == IpDadStatePreferred` 且 `ValidLifetime != 0` 的地址；IPv4 与 IPv6 分开保存，避免显示 Tentative、Duplicate、Deprecated 或已失效地址。IPv6 scope id 非零时以 `%scope` 形式附加。
- 速率 = 本次与上次的累计字节差 / 两次采样间的 QPC 实际时间差；不假设间隔正好为 1 秒，也不显示累计总量。
- `OperStatus == IfOperStatusUp` 且 `MediaConnectState == MediaConnectStateConnected` 才视为已连接。断开适配器仍列出并显示“已断开”；已连接但还没有基准时显示“采样中…”，IP Helper 失败时显示“不可用”，不用假 0 代替不可用指标。
- 新网卡、重连网卡、计数器回退、非正或过短（小于 0.2 秒）的时间间隔都会使该帧速率无效并重建基准；暂停、锁屏、睡眠或详情关闭且任务栏监控关闭时清空基准，恢复后第一帧不显示尖峰。
- 列表先按连接状态、再按 LUID 排序，保持同一会话内的相对稳定；若两个适配器的友好名称相同，界面附加适配器描述用于区分。
- 已连接网卡第二行显示 `IPv4 ... · IPv6 ...`，IPv4 在前；同族多个地址以 ` / ` 连接，过长时末尾省略。已连接但没有首选地址时显示“无 IP 地址”；已断开网卡只显示名称和“已断开”，不占用 IP/速率行。
- 只在详情弹窗可见或任务栏监控处于非“仅硬件”模式时采样，保持托盘常驻路径轻量。

### 接口跃点的读取与编辑

- 每次启用网络采样时，除网速与地址外，还通过 `GetIpInterfaceEntry` 按适配器 LUID 和协议族（`AF_INET` / `AF_INET6`）读取 `Metric` 与 `UseAutomaticMetric`。这些字段属于本次采样快照；某协议族不可用时 `InterfaceMetric::valid` 为 false，界面显示“不可用”，不显示假数字。
- 用户点击“编辑”后可输入 1–9999 的十进制整数。解析、范围校验和显示文本在无 Win32 依赖的 `core/interface_metric.*` 中，界面只负责键盘输入和错误提示。保存时调用 `SetIpInterfaceEntry` 写入 `Metric` 并关闭 `UseAutomaticMetric`；“恢复自动”重新启用 `UseAutomaticMetric`。操作覆盖该适配器所有可用的协议族，若其中一个写入失败会恢复先前值，返回原始 Win32 错误并在编辑器中显示。
- 该操作需要管理员权限，主程序已具备；无权限时 `SetIpInterfaceEntry` 返回 `ERROR_ACCESS_DENIED`，界面保留输入并显示系统错误。显示与网络采样使用同一快照，修改成功后 App 立即用重新读取的值更新当前快照，下一次采样继续以系统真实状态为准。只修改接口跃点，不修改路由表、不启用/禁用网卡，也不尝试迁移已建立的连接。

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
- 产物为 `release\<version>\WindowsMonitor-<version>-win-x64.exe`，附带 `SHA256SUMS` 和 `.release.json` 来源信息。脚本检查导入表只包含 Windows 系统 DLL，并在只含单个 exe 的空目录中做版本输出和温度载荷解包冒烟测试。
- 发布构建使用 w64devkit GCC/Ninja；CI 已覆盖 MSVC 与 GCC/Ninja 构建测试及 `release.ps1` 冒烟（见 `.github/workflows/ci.yml`）；代码签名、安装包和自动更新待后续实现。

## 后续阶段

### M1：完善基础信息（已实现）

- 每核 CPU（PDH `Processor Information`）
- 提交内存数据已采集，界面详情待接入
- 通用设置窗口（待实现）

### M2：GPU（已实现）

- DXGI / DXCore 枚举适配器和 LUID
- PDH `GPU Engine(*)\Utilization Percentage`：按引擎、进程聚合，整体取最忙引擎
- PDH `GPU Adapter Memory`：Dedicated / Shared Usage
- 缺失计数器时显示“不可用”
- 可选 NVML 交叉验证（后续；不能与 PDH 重复相加）

### M4：温度辅助进程（已实现，非 NativeAOT）

- 可选的 SensorHost
- LibreHardwareMonitorLib 0.9.6（NVML 直连未实现）
- 管理员权限 UI（`requireAdministrator`）+ 受限制的 IPC
- 管理员权限下可读取 CPU 温度；辅助进程继承提升的令牌
- 托盘菜单开关、管理员重启；温度显示在详情弹窗和 tooltip

### M5：产品化

- 安装包、签名
- 24 小时 soak test（12 小时高负载浸泡测试工具与实测已完成，见 README）
- 高对比度、键盘操作
- 自动更新策略
- 工程审查整改与低占用、长跑稳定性优化：按 [docs/optimization.md](optimization.md) 的 P0–P3 批次推进，先修安全与稳定性底线，再补“默认开启任务栏监控”基准下的资源实测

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

当前实测见仓库根目录 README（注意 README 的托盘基线为关闭任务栏监控时测得；默认开启任务栏 AllMetrics 模式的口径与工程审查整改计划见 [docs/optimization.md](optimization.md)）。
