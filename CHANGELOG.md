# 变更记录

格式参考 [Keep a Changelog](https://keepachangelog.com/zh-CN/1.1.0/)，版本号遵循 [Semantic Versioning 2.0.0](https://semver.org/lang/zh-CN/)。

## [0.6.1] - 2027-01-01

### 新增

- 新增高负载浸泡测试工具 `tools/soak/SoakHarness.cs` 与 HTML 报告脚本 `tools/soak/report.ps1`：支持持续 CPU/内存/GPU/网络/磁盘负载、稀疏真实交互（面板查看、设置切换、暂停、温度开关、VNT 连接/重启/空闲回收、Explorer 重启、SensorHost 恢复、单实例唤起）、每 2 秒资源与 UI 延迟采样、崩溃/孤儿进程检测及自动生成含趋势图和泄漏判据的报告。
- 完成 0.6.0 发布包 12 小时高负载浸泡测试（非提权 `RunAsInvoker`）：PASS，0 失败/0 警告/0 崩溃，238 个动作全部成功；私有字节均值 14.0 MB、最大 16.3 MB（前后段中位数 +0.88 MB），工作集均值 58.2 MB，句柄 649→652，GDI/USER 无增长，UI 响应最大 8 ms，主程序平均 CPU 0.49% 单核；VNT 空闲回收、SensorHost 强杀恢复约 6.3 秒、Explorer 重启恢复约 1.0 秒均通过。未覆盖管理员专属路径与真实睡眠/锁屏、网卡禁用，24 小时 soak 仍待执行。
- 本版本未修改产品运行时代码，仅新增测试工具与文档并同步版本号。

## [0.6.0] - 2026-12-31

### 新增

- 集成 VNT 组网（vnt v2.0.13）：内嵌 `vnt2_web.exe`（RCDATA 401，SHA-256 校验解包到 `%LOCALAPPDATA%\WindowsMonitor\runtime\vnt-<sha>`，仅管理员可写 ACL）作为本地服务子进程，绑定 `127.0.0.1` 临时端口与每次启动随机 Bearer 令牌，随主程序退出（Job `KILL_ON_JOB_CLOSE`），无活动连接且组网页关闭满 5 分钟后空闲回收。
- 主面板网络卡下新增“组网”卡片（每档案一行，最多 3 行 + 查看全部）与“组网”详情页：多个配置档案的新建/编辑/删除、连接/停止/重启、每档案“启动时自动连接”，展示在线/离线/连接中/错误/已停止、虚拟 IP、在线节点、服务端 RTT、端到端加密与“配置已修改，重启后生效”；编辑浮层含显示名称、服务端、组网编号、组网口令（掩码）、设备名称、固定虚拟 IP、MTU、设备模式（虚拟网卡/无网卡）与自动连接开关。
- 新增 `wm_vnt` 静态库（vnt2_web 载荷/进程与 stdout 捕获、WinHTTP+JSON API 客户端、后台控制线程与快照）与模型层 `core/json.*`、`core/vnt_types.h`、`core/vnt_profile.*`、`core/vnt_state.*`；`profiles.json` 存于 `%LOCALAPPDATA%\WindowsMonitor\vnt\`（仅管理员可写）。`--prepare-vnt` 供发布脚本校验内嵌载荷，发布脚本/许可归档与内嵌许可声明加入 vnt Apache-2.0 许可。新增模型层 JSON/档案/状态单测、`wm_tests` 的 vnt2_web 响应 fixture 解析测试，以及 `vnt` 分层依赖检查。
- 冒烟验证（真实 vnt2_web v2.0.13，`no` 模式连接公共服务器）：启动就绪约 150 ms、启动/停止/重启/配置修改 `config_changed`/重复启动/同组网冲突 stdout 原因/TUN 非提权失败日志/空闲资源（工作集约 19.5 MB、私有约 6.2 MB）与强制结束端口释放均已验证并写入 [docs/design.md](docs/design.md)。

## [0.5.3] - 2026-12-31

### 修复

- 任务栏监控条恢复显示文字：`MaskPassGuard` 的作用域改为覆盖 `FlushGdiMaskTextPass`，仅在异常提前退出时取消文字 Pass，修复监控条只绘制波形/圆弧/箭头而 CPU、GPU、内存与网速文字全部缺失的问题。
- 消除 CPU/内存等历史曲线断点：采样线程新增有界有序待取队列 `TakePending()`，UI 线程每次收到采样通知时取走全部待处理快照并逐条写入历史，短暂卡顿不再因重复读取最新快照而漏采样；曲线断点阈值放宽为 `max(2.5, 2.5 × 采样间隔)`，单次延迟或漏拍连续连线，暂停/锁屏/休眠等真实长间隔仍断开。
- 温度无读数时给出可操作原因：`SensorHost` 在未枚举到任何温度传感器时，按 PawnIO 2.2.0 驱动缺失或未提权上报具体提示，`TemperatureClient` 空读数时保留该原因，不再只显示笼统的“未读取到温度传感器”；CPU 温度仍需单独安装 PawnIO 2.2.0。
- 修复增量构建时内嵌温度载荷不更新：编译 `SensorHost.exe` 后同步 `touch` 生成的 `temperature_payload.rc`，避免 `OBJECT_DEPENDS` 对生成文件不生效导致旧辅助进程继续被嵌入 exe。

## [0.5.2] - 2026-12-31

### 修复

- 修复管理员权限启动时 CPU/GPU 温度始终显示“无法设置安全目录权限”的问题：`AdminOnlyDirectorySddl()` 生成的 SDDL 缺少属主部分，而提权进程加固目录时会把 `OWNER_SECURITY_INFORMATION` 与 `NULL` 属主一并交给 `SetSecurityInfo`，Windows 直接返回 `ERROR_INVALID_PARAMETER`，导致 `%LOCALAPPDATA%\WindowsMonitor\runtime` 目录加固必然失败、温度辅助进程无法解包启动；SDDL 改为 `O:BAD:P(...)`，显式把属主设为 Administrators，与 `VerifySecureDirectory()` 对提权进程的属主校验保持一致。

## [0.5.1] - 2026-12-31

### 修复

- 详情面板改为内容自适应高度，修复逻辑核心较少时 CPU 逐核卡片底部大片留白：逐核卡片高度随网格行数（单行 / 双行）收缩，面板高度按内容计算并保持 608 DIP 上限；内存设备信息、GPU 信息行、网络适配器列表、自身详情、显示设置页及接口跃点编辑浮层同步按实际内容/面板高度布局，不再沿用固定 608 DIP 画布；网络滚动范围与滚动条改为基于当前面板高度计算。

## [0.5.0] - 2026-12-31

### 安全

- 温度载荷目录（`%LOCALAPPDATA%\WindowsMonitor\runtime`）与私有字体缓存目录创建/复用时设置并校验保护 DACL（仅 SYSTEM/Administrators 可写，当前用户只读执行；提升运行时属主转为 Administrators），文件同样应用受保护只读 ACL，封堵普通权限进程在 CLR 加载 DLL 或 GDI 加载字库前替换文件的 TOCTOU 提权窗口；移除共享 `%TEMP%` 字体目录回退。
- 字体缓存与载荷文件复用均改为全字节流式比对并原子替换写入，大小相同但内容不符也会重写；重新解析目录或写入时拒绝跟随符号链接/联接点（reparse point）。
- 开机启动计划任务 SDDL 用户权限由完全控制收敛为 `0x1200A9`（只读/执行），`Principal.UserId` 与登录触发器 `UserId` 改用当前用户 SID 字符串；启用前校验同名任务归属（属于其他用户时不静默覆盖），启用状态与取消均核对 `Principal.UserId`。
- 温度命名管道加 `PIPE_REJECT_REMOTE_CLIENTS` 与受限 DACL，随机化管道名并在连接后核对客户端进程 PID；温度数值校验 `strtod` 完整消费、`std::isfinite` 及 `-50~150°C` 合理范围；未换行缓冲上限 16 KB，异常时断开并提示。
- 隐藏窗口白名单 `kShowMessage`，支持跨完整性级别的单实例唤起。

### 修复与稳定性

- `Sampler::Run`、`HardwareInventory` 工作线程、`TemperatureClient` 读取线程增加顶层异常兜底，`std::thread` 创建捕获 `std::system_error`；采样异常后重建差值基准避免恢复尖峰。
- 温度管道句柄仅在 `Stop()` 的 `join()` 后统一关闭，配合 `stopEvent_` 与 `CancelIoEx` 取消阻塞 I/O；子进程绑定 `KILL_ON_JOB_CLOSE` Job Object，主程序退出或崩溃时不残留孤儿管理员 `SensorHost.exe`。
- 文字绘制 Pass 统一清理入口并补充 RAII 作用域保护（修复 `BeginGdiMaskTextPass` 误调 `FlushGdiTextPass` 导致漏删 DC / 误 RestoreDC）；`Flyout::Paint` 在 GDI+ Graphics 离开作用域后再将位图合成到背景 DC。
- `App::Run` 区分 `GetMessageW` 返回 `-1` 的错误路径并返回非零退出码；`taskbar_bar.cpp` 修改 `GWL_STYLE` 后补 `SWP_FRAMECHANGED` 刷新并更新过时注释引用。
- 注册 `SetUnhandledExceptionFilter`，未处理异常时向 `%LOCALAPPDATA%\WindowsMonitor\crash\` 写入 minidump（仅保留最新 3 个，不弹阻塞弹窗）。
- 温度辅助进程 `SensorHost`：以非零退出码与 `error` 行区分连接超时（3）、连接/写入失败（2）与 LHM 初始化/读取异常（1），主程序状态保留具体原因；采样循环用 `Stopwatch` 扣除本轮 `hardware.Update()` 耗时使周期收敛在 1 Hz；父端连接等待上限 20 秒。
- 温度辅助进程意外退出或启动失败时，主程序 UI 看门狗按 5 秒节流自动重连，连续失败 3 次停止并保留提示（稳定运行 30 秒后重置计数），不阻塞 UI 线程。
- 开机启动查询与修改移至后台线程：菜单直接读缓存勾选，切换乐观更新、后台串行执行并在失败时回滚提示；`HardwareInventory` 改用 `shared_ptr<const HardwareInfo>` 发布只读快照。
- `release.ps1` 改为从 PE 资源精确提取 `RT_MANIFEST`（类型 24、ID 1）解析 XML 校验 `requireAdministrator`，并检查 `DllCharacteristics` 含 `DYNAMIC_BASE` 与 `NX_COMPAT`。

### 性能

- NVML 仅在适配器枚举时初始化一次读取驱动版本、CUDA 版本、PCI 与慢降温度阈值后立即卸载；删除无 UI 消费的每秒显卡频率/功耗轮询及死字段，稳态运行不再每秒加载/卸载 `nvml.dll`。
- 采样计划拆出 `perCoreActive`：仅详情弹窗打开时挂载 PDH 每核计数器；任务栏 AllMetrics 模式只采集 GPU 占用/显存，不再枚举每核实例。
- 网速采样区分全量/轻量模式：任务栏轻量路径跳过 `GetIpInterfaceEntry` 与单播地址枚举并复用元数据缓存，修改接口跃点后立即失效缓存。
- 手动暂停与锁屏/睡眠时采样线程改为 `WaitForMultipleObjects(..., INFINITE)` 深度休眠（状态变化即时唤醒，暂停期间采样循环执行 0 次），恢复首帧重建基准。
- 任务栏监控条位置/DPI 未变时不重复 `SetWindowPos`，记录上一帧 `RenderState` 未变化跳过重绘，全屏 D3D/演示模式遮挡时跳过重绘；`EnumWindows` 仅在窗口失效或 10 秒兜底时执行。
- `HFONT` 改为进程级缓存，遮罩文字离屏 `HDC`/DIB 按尺寸复用，`PatBlt` 清屏范围缩小到当前文字包围盒；任务栏波形分桶改为单次遍历；PDH 数组读取复用字节缓冲与字符串容量，GPU 引擎聚合改用 `uint64_t` 整数键。
- 托盘提示文本未变时不发送 `NIM_MODIFY`；移除每次快照到达时的主题注册表轮询，主题仅由 `WM_SETTINGCHANGE` 与初始化/设置切换驱动。

### 构建、CI 与合规

- CI push 触发分支由 `master` 修正为 `main`；新增 w64devkit GCC + Ninja 发布工具链构建、`ctest` 与 `release.ps1 -AllowDirty` 冒烟矩阵（固定 w64devkit 2.12.1 SHA-256），`actions/checkout` 与 `actions/cache` 固定完整提交 SHA。
- Release 加固参数：MSVC 开启 `/guard:cf`、`/CETCOMPAT`、`/DYNAMICBASE`、`/NXCOMPAT`，GCC 开启 `-fstack-protector-strong` 与 `-Wl,--dynamicbase,--nxcompat`。
- 第三方许可证与字体 OFL 全文作为 RCDATA（ID 205）内嵌进单文件 exe，托盘“关于”弹窗提供可滚动查看窗口；`third_party/librehardwaremonitor/README.md` 记录 12 个 vendored DLL 的 SHA-256；`licenses.zip` 仍作为 GitHub Release 推荐附件。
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
