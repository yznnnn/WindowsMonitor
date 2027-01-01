# WindowsMonitor

一个面向 Windows 10/11 的低占用托盘性能监控工具。原生 C++20 / Win32，默认 1 Hz（可设 2 Hz）采集 CPU、物理内存、GPU 和每网卡实时网速；D2 脉冲主面板、逐项详情与显示设置、Dracula / 蓝白双主题、透明任务栏监控条、D2 托盘图标、暂停、开机启动和自身资源监控均可用，另提供可选的温度辅助进程。

![WindowsMonitor 0.3.6 主面板：CPU、内存、GPU、网络与自身开销](docs/assets/windowsmonitor-main.png)

> 截图来自 0.3.6 深色主题主面板；为保护隐私，图中的 IPv4/IPv6 地址已替换为文档示例地址。

当前版本 `0.6.1` 以根目录 [VERSION](VERSION) 为唯一来源。发布形态是单个可执行文件 `WindowsMonitor-0.6.1-win-x64.exe`：可选温度辅助进程、LibreHardwareMonitorLib 0.9.6 及其依赖 DLL 共 13 个文件，以及可选“组网”功能使用的 vnt2_web（vnt v2.0.13）内嵌在 exe 中，首次启用温度监控或组网时才分别解包到 `%LOCALAPPDATA%\WindowsMonitor\runtime`。主程序 manifest 为 `requireAdministrator`，每次启动都会弹出 UAC 确认；确认后以管理员权限运行。开机启动由任务计划程序的最高权限任务完成，不会弹 UAC。

## 当前功能

- CPU 总占用率：`GetSystemTimes`，两次采样求差
- 每核 CPU：PDH `Processor Information(*)\% Processor Time`，仅在详情弹窗打开（展示逐核信息）时挂载计数器采样；任务栏处于需要 GPU 的模式（全部指标 / 仅硬件）只采 GPU 占用/显存，不枚举每核实例
- 物理内存：`GlobalMemoryStatusEx`
- GPU：DXGI 枚举适配器，PDH `GPU Engine` 聚合占用率，`GPU Adapter Memory` 读取专用/共享显存；SetupAPI 按 LUID 匹配显示适配器并读取 Windows 驱动版本。NVIDIA 适配器仅在适配器枚举时通过 NVML 读取短版本号（如 `560.94`）、最高 CUDA 版本（如 `12.6`）和慢降温度阈值后立即卸载 NVML，不在每秒采样中加载 NVML；读不到时显示对应版本不可用
- 每网卡实时网速与 IP：IP Helper `GetAdaptersAddresses` 获取 Windows 可见的网卡列表和首选 IPv4/IPv6 单播地址，`GetIfTable2` 按 LUID 读取 64 位收发字节计数，按实际采样间隔计算每张网卡的接收/发送速率；过滤层不重复统计。每张网卡还按 IPv4/IPv6 分别读取接口跃点，区分自动与手动状态
- 可选温度：独立 `WindowsMonitor.SensorHost.exe`，通过 LibreHardwareMonitorLib 0.9.6 读取 CPU/GPU 温度，经命名管道发送给主程序；CPU 温度需要单独安装 PawnIO 2.2.0 签名驱动，GPU 温度不需要
- VNT 组网（可选）：内嵌 vnt v2.0.13 的 `vnt2_web` 本地服务（vnt2_web.exe 作为 RCDATA 资源随 exe 分发），主面板网络卡下方新增“组网”卡片（每档案一行，最多 3 行 + 查看全部），详情页支持多个组网配置的新建/编辑/删除、连接/停止/重启、每配置“启动时自动连接”，展示在线/离线/连接中/错误/已停止、虚拟 IP、在线节点数、服务端 RTT、端到端加密与“配置已修改，重启后生效”。配置保存到 `%LOCALAPPDATA%\WindowsMonitor\vnt\profiles.json`（仅 SYSTEM/Administrators 可写），TOML 由 vnt2_web 管理在 `vnt\vnt_config\`。vnt2_web 仅监听 `127.0.0.1` 随机端口并每次启动使用随机 Bearer 令牌；随主程序退出（Job Object `KILL_ON_JOB_CLOSE`），所有连接停止且组网页关闭满 5 分钟后空闲回收，下次操作自动重启。首版编辑表单仅支持 `tun`（虚拟网卡）与 `no`（无网卡）模式；`tap` 模式未开放
- D2 托盘图标：内嵌主图标与深浅任务栏托盘图标，跟随系统任务栏主题
- 左键托盘图标：打开详情弹窗
- 右键菜单：打开详情、暂停/继续刷新、在任务栏显示监控、温度监控、开机启动、关于、退出；托盘图标和任务栏监控条共用同一份菜单
- D2 脉冲主面板：512×608 DIP，CPU / 内存卡并排、GPU 行组、网络卡、自身开销页脚；点击卡片进入 CPU 逐核网格、内存设备信息、GPU 显存/温度/驱动/CUDA、网络适配器列表与自身开销详情。网络详情页的下载和上传趋势卡并排在同一行，适配器列表紧接其下并按网卡分卡（紧凑卡片：序号、名称、描述、物理/虚拟类型、连接状态、接口跃点；IPv4 在左端、IPv6 在右端共用一行地址，过长时省略）。每张网卡的“接口跃点”行显示 IPv4/IPv6 的自动或手动值，点击“编辑”可输入 1–9999 的新手动值并同时应用于可用的协议族，也可“恢复自动”；数值越小，该接口在选路时越优先。修改通过系统 IP Helper 接口立即生效，失败时会回滚并显示系统错误。滚轮、PageUp/PageDown 或方向键可滚动长列表。显示设置页可切换深色 Dracula（默认）/ 浅色蓝白、任务栏显示（全部指标 / 仅网速 / 仅硬件）、任务栏 GPU（默认第一块独显）、1 / 2 秒刷新间隔与 30 / 60 秒曲线时间范围；设计交付的调色板与 D2 图标已随源码收录
- 任务栏监控条（D2 脉冲）：默认开启，306×44 DIP 透明组件显示 CPU / 选中 GPU 的占用率、温度和 15 点趋势，254° 内存圆弧表盘及物理网卡合计上传/下载速率（上传在上、下载在下）；可切为仅网速 92×44 或仅硬件 204×44，跟随任务栏的显示、位置、DPI 和明暗主题，左键展开/收起主面板、右键打开与托盘相同的菜单，不抢焦点
- 共享时间戳历史：任务栏固定近 30 秒（每 2 秒取峰值 + 最新值），面板可选 30 / 60 秒；1 秒 / 2 秒采样按真实时间计算窗口，GPU 按适配器区分历史，暂停/断流/恢复时曲线断开；温度按设备参考上限的余量分四档颜色，读不到上限时保持中性，缺读数显示 `—`
- 内嵌字体：Inter v4.1（Regular / Bold）用于标题和数字，Noto Sans SC v2.004（Regular / Bold）用于中文和正文；子集包含界面用字、1000 个按常用频率补充的汉字及常用标点，资源约 0.99 MB，清单和 OFL 授权见 `resources/fonts/`
- 单实例运行：第二次启动会唤起已有实例的详情弹窗
- 管理员权限：主程序 manifest 为 `requireAdministrator`；诊断探针、温度探针、校准和测试工具仍为 `asInvoker`
- Explorer 重启后自动恢复托盘图标
- 锁屏、睡眠或手动暂停时采样线程进入无限等待休眠（0 次采样循环，状态变化即时唤醒）；恢复后重置采样基准
- 自身资源监控：CPU、私有内存、GDI/USER 对象

尚未实现：安装包/签名、24 小时 soak test（已完成 12 小时高负载浸泡测试，见下文）、高对比度/键盘操作完善。界面不会用 0 或假数据代替不可用指标。

## 构建

需要 Windows 10 1809+、CMake 3.24+。仓库根的 `CMakePresets.json` 提供 MSVC 与 Ninja 两套预设，构建树统一放在被 `.gitignore` 忽略的 `out/build/` 下。推荐 MSVC 2022（Desktop development with C++）：

```powershell
cmake --preset vs2022
cmake --build --preset vs2022-release
ctest --preset vs2022-release
```

温度辅助进程使用 .NET Framework 4.8 自带的 `csc.exe` 编译；Windows 10/11 默认包含 .NET Framework 4.8（1809 等旧版本需另行安装）。若找不到 `csc.exe`，普通开发构建仍可生成主程序，但不会内嵌温度载荷，温度功能显示不可用；发布脚本会传 `-DWM_REQUIRE_SENSORHOST=ON`，此时找不到 `csc.exe` 会直接配置失败。LibreHardwareMonitorLib 0.9.6 及其最小依赖闭包已放在 `third_party/librehardwaremonitor/`，许可证见该目录说明。0.9.6 不再内置 WinRing0；CPU 温度使用之前需要安装官方 PawnIO 2.2.0 签名驱动，GPU 温度无需安装 PawnIO。

也可以用 w64devkit 的 GCC / Ninja 构建（当前开发环境用 GCC 16.2 验证）。把 w64devkit 的 `bin` 目录放到 PATH 后：

```powershell
$env:Path = "C:\path\to\w64devkit\bin;$env:Path"
cmake --preset ninja-release
cmake --build --preset ninja-release --parallel
ctest --preset ninja-release
```

`ninja-release` 预设强制内嵌温度载荷（等价于 `-DWM_REQUIRE_SENSORHOST=ON`）；`vs2022` 预设保留普通开发构建中温度载荷可选的默认行为。生成物为 `out\build\ninja-release\bin\WindowsMonitor.exe`，VS 2022 预设对应 `out\build\vs2022\bin\WindowsMonitor.exe`。

## 构建输出

可执行文件统一放在 `out\build\<preset>\bin`。下表以 `ninja-release` 为例：

| 路径 | 用途 |
|---|---|
| `out\build\ninja-release\bin\WindowsMonitor.exe` | 主程序（内嵌温度辅助进程、vnt2_web 载荷与 UI 字体子集，约 16 MB） |
| `out\build\ninja-release\bin\wm_probe.exe`、`out\build\ninja-release\bin\wm_temp_probe.exe` | 诊断工具 |
| `out\build\ninja-release\bin\wm_model_tests.exe`、`wm_tests.exe` | 模型层单元测试；含采集器/温度载荷的完整单元测试 |
| `out\build\ninja-release\bin\wm_calibrate.exe` | 数据校准工具（受控负载 + JSONL 记录） |
| `out\build\ninja-release\lib\libwm_model.a`、`libwm_collectors.a`、`libwm_vnt.a`、`libwm_platform.a`、`libwm_ui.a` | 静态库（中间产物） |

构建输出不再包含散放的 `WindowsMonitor.SensorHost.exe` 和依赖 DLL：辅助进程加 12 个 DLL 作为 RCDATA 资源内嵌在 `WindowsMonitor.exe`（以及 `wm_temp_probe.exe`）中；编译后的辅助进程和 DLL 中间文件在 `out\build\ninja-release\sensorhost`。构建中间文件仍在各构建树内。MSVC 多配置生成器同样把可执行文件放到 `out\build\vs2022\bin`。

主程序带 Windows 版本资源和 `requireAdministrator` manifest，可以直接在资源管理器“属性→详细信息”看到 `FileVersion` `0.6.1.0` 和 `ProductVersion` `0.6.1`。`WindowsMonitor.exe --version` 会先请求 UAC，确认后在已连接的终端输出 `WindowsMonitor 0.6.1`；托盘右键菜单“关于 WindowsMonitor”和详情弹窗标题也显示版本号。`--prepare-temperature` 与 `--prepare-vnt` 仅供发布脚本解包并校验温度载荷与 VNT 服务。

## 发布

本机发布使用 `tools\release.ps1`，默认要求工作树干净、`HEAD` 已打 `v<VERSION>` tag：

```powershell
$env:Path = "C:\path\to\w64devkit\bin;$env:Path"
git tag -a v0.6.1 -m "WindowsMonitor 0.6.1"
pwsh -File .\tools\release.ps1
```

脚本使用独立的 `out\release` 目录，强制内嵌温度载荷，构建并运行测试，检查 exe 的版本资源、`requireAdministrator` manifest 和 DLL 导入表（所有导入必须来自 `%SystemRoot%\System32`），再把单个 exe 放进空目录，以 `RunAsInvoker` 兼容层执行 `--version`、`--prepare-temperature`、`--prepare-vnt` 冒烟测试（避开 UAC 阻断），最后写入：

- `release\0.6.1\WindowsMonitor-0.6.1-win-x64.exe`：主程序可执行文件（内嵌第三方许可声明，可在“关于”弹窗查看）；
- `release\0.6.1\SHA256SUMS`：该 exe 的 SHA-256；
- `release\0.6.1\WindowsMonitor-0.6.1-win-x64.release.json`：版本、commit、工具链、导入表等来源信息；
- `release\0.6.1\WindowsMonitor-0.6.1-win-x64-licenses.zip`、`release\0.6.1\LICENSE`、`release\0.6.1\THIRD_PARTY_NOTICES.md`：项目与第三方组件许可证附件（GitHub Release 推荐随附上传）。

开发期间可加 `-AllowDirty` 跳过干净工作树和 tag 校验，仅作本地验证；脚本会打印警告并在元数据中标记 `dirty`。当前未配置代码签名，Windows 可能对新的未签名下载显示 SmartScreen 提示。完整流程、约束和待办见 [docs/release.md](docs/release.md)。

本项目采用 [MIT License](LICENSE)。LibreHardwareMonitorLib 0.9.6 及其依赖、VNT（vnt2_web，Apache-2.0）与内嵌字体的许可见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

## 运行

以下命令使用 `ninja-release` 构建树；如果使用 Visual Studio 预设，把路径中的 `ninja-release` 换成 `vs2022`。

```powershell
.\out\build\ninja-release\bin\WindowsMonitor.exe
```

程序没有主窗口，启动时会弹出 UAC 确认，确认后才进入托盘。Windows 11 可能把新托盘图标折叠到溢出区，请在任务栏设置里固定它。右键图标打开菜单，可以暂停/继续刷新、开关“在任务栏显示监控”和“温度监控”、设置开机启动、查看关于或退出。

任务栏监控默认开启，会为每个存在的 Windows 任务栏创建一个只读监控条；Windows 设置里需要开启“在所有显示器上显示我的任务栏”，没有任务栏的屏幕不会出现监控条。监控条会自动隐藏在全屏应用或被 Windows 隐藏的任务栏后面，也会随 Explorer 重启和显示器变化重建。开关状态保存在 `HKCU\Software\WindowsMonitor\TaskbarBarEnabled`。左键点击监控条打开详情，右键打开菜单。

温度监控默认关闭。右键托盘菜单勾选“温度监控”后，主程序会把内嵌的辅助进程和 12 个依赖 DLL 解包到 `%LOCALAPPDATA%\WindowsMonitor\runtime\<载荷 SHA-256>\`（目录与文件均仅允许 SYSTEM/Administrators 写入）并启动独立的 `WindowsMonitor.SensorHost.exe`；已有有效载荷经全字节比对后直接复用，损坏或权限被篡改会重新写入并收紧 ACL。主程序已是管理员，辅助进程继承提升的令牌并绑定 `KILL_ON_JOB_CLOSE` Job Object，主程序退出或崩溃时辅助进程随之终止；辅助进程意外退出时主程序按 5 秒节流有限重连（连续失败 3 次停止并提示，可手动重开）。**CPU 温度还需要系统安装 PawnIO 2.2.0**（官方签名驱动；只安装一次）；没有 PawnIO 时 GPU 温度仍可用，CPU 温度显示不可用。温度会显示在主面板卡片的温度区、任务栏监控条及对应的 CPU / GPU 详情页中。

VNT 组网从主面板底部“组网”卡片进入：卡片每档案一行显示状态、虚拟 IP / 节点 / RTT 与连接/停止按钮，点击“管理”或任一行进入组网详情页；详情页可新建、编辑、删除配置，重启需配置生效时卡片会提示“已修改，重启后生效”。vnt2_web 是随 exe 内嵌的独立子进程，仅监听 `127.0.0.1` 的临时端口并带每次启动随机生成的 Bearer 令牌，数据目录 `%LOCALAPPDATA%\WindowsMonitor\vnt\` 仅 SYSTEM/Administrators 可写；同机组网编号单实例锁与 VNT Desktop 等其它客户端冲突时，错误原因会显示在对应配置卡片上。组网密码按 vnt 的要求以明文保存在该受保护目录的 TOML / profiles.json 中。`--prepare-vnt` 仅供发布脚本解包并校验内嵌的 vnt2_web.exe。

网卡收发字节差在任务栏非“仅硬件”模式或详情弹窗可见时采样；IP 地址与接口跃点（`GetIpInterfaceEntry`）只在详情弹窗打开的全量模式下刷新，任务栏轻量模式沿用最近缓存的元数据。任务栏监控条显示已连接且速率有效的**物理网卡**的合计上传/下载速率，不把断开或尚未建立基准的网卡计入。VPN 隧道、虚拟交换机等虚拟适配器看到的流量会被承载它的物理网卡重复计数，所以合计优先只统计 `HardwareInterface` 网卡；没有可用物理网卡时（例如虚拟机）才退回为所有已连接网卡求和。详情弹窗仍逐张网卡显示。新出现的网卡、重新连接的网卡或计数器归零后会先重建基准，第一帧显示“采样中…”，下一帧才显示速率，避免把累计计数或重置误算成瞬时尖峰。IP 只显示 DAD 状态为 Preferred 且仍在有效期内的地址；IPv6 链路本地地址附带 scope id（如 `%5`）。

## 资源实测

当前构建机（i9-13900HX，32 逻辑核；Intel UHD + RTX 4060 Laptop）上的实测：

| 模式 | 平均 CPU（单逻辑核归一化） | 工作集 | 私有字节 | 句柄 |
|---|---:|---:|---:|---:|
| 托盘常驻（关闭任务栏监控），20 秒 | < 0.1% | 约 11.6 MB | 约 2.0 MB | 171 |
| 打开详情（含 32 核 + 2 GPU），10 秒 | 约 0.5%–1.2% | 约 26.9 MB | 约 9.8 MB | 239 |
| 关闭详情后，10 秒 | < 0.1% | 约 26.6 MB | 约 8.7 MB | 235 |

按 32 逻辑核折算，打开详情约 0.02%–0.04% 整机 CPU。详情弹窗可见或任务栏处于需要 GPU 的模式时 GPU 和每核采样启用；都关闭后采样停止，CPU 回落，但 Windows 堆/DLL 缓存会让工作集不会立刻降回托盘初始值。数值会随 Windows 版本、显卡驱动和系统主题变化；这是趋势参考，不是跨机器保证。

上表是关闭任务栏监控时的托盘测量基线（i9-13900HX 机器）；打开详情时新增的网卡枚举和速率计算开销尚未在该机器单独测量。

### 默认开启任务栏监控的对照实测（0.5.0 优化前后）

测量机：`11th Gen Intel Core i5-1135G7`（8 逻辑核）+ Intel Iris Xe 核显。场景为**默认开启任务栏监控、详情弹窗关闭、温度监控关闭**（测试副本使用独立互斥体与临时环境变量固定模式，不改注册表配置，并以 `RunAsInvoker` 运行）。每轮预热 6–7 秒后连续测量 20–30 秒平均 CPU；同一桌面多轮重复（含 ABBA 交叉顺序）结果如下：

| 场景 | 版本 | 平均 CPU（单逻辑核归一化，范围 / 均值） | 私有字节 | GDI / USER 对象（20–30s 内变化） | `WM_CLOSE` 退出 |
|---|---|---|---:|---:|---|
| 任务栏全部指标（AllMetrics） | 优化前 `fa8c027` | 0.39%–0.78%（均值约 0.58%） | 约 9.2–11.1 MB | 19 / 18（Δ0） | 全部正常退出（码 0） |
| 任务栏全部指标（AllMetrics） | 优化后 `0.5.0` | 0.31%–0.63%（均值约 0.49%） | 约 9.3–11.3 MB | 19 / 18（Δ0） | 全部正常退出（码 0） |
| 任务栏“仅网速”（NetworkOnly） | 优化前 `fa8c027` | 0.10%–0.42%（均值约 0.29%） | 约 3.6–4.8 MB | 19 / 18（Δ0） | 全部正常退出（码 0） |
| 任务栏“仅网速”（NetworkOnly） | 优化后 `0.5.0` | 0.16%–0.55%（均值约 0.39%） | 约 3.9–5.6 MB | 19 / 18（Δ0） | 全部正常退出（码 0） |

按 8 逻辑核折算，默认 AllMetrics 场景平均整机 CPU 约 0.06%–0.07%。说明与边界：

- 该测试机同时有桌面其他应用运行，20–30 秒窗口的 CPU 采样受后台调度影响存在约 ±0.15 个百分点的波动，前后范围重叠：默认任务栏 CPU 均值仅呈小幅下降，“仅网速”模式未观察到超出噪声带的降幅。优化确定消除的是每秒 `nvml.dll` 加载/卸载与驱动 RM 会话抖动（核显测试机本身无 NVML）、任务栏模式下的每核 PDH 实例枚举与 `GetIpInterfaceEntry` 调用、位置未变时的 `SetWindowPos`/`InvalidateRect`、未变化文本的托盘 `NIM_MODIFY` 与每秒主题注册表读取。
- 私有字节在两种模式下均稳定在 `20 MB` 目标以内；GDI/USER 句柄全程零增长。
- 优化后句柄基线比优化前多约 12–14 个且在多次运行中保持恒定平台期（334 vs 321、306 vs 292），来源于按 S3 在启动时后台执行一次 Task Scheduler COM 查询初始化的 COM/RPC 连接与 `taskschd` 加载，并非随运行时间增长的泄漏；同理启动初期工作集约高 2–3 MB 为提前映射的 COM/MSXML 共享 DLL 页面，私有字节基本持平。
- 手动暂停 / 会话挂起的零采样与即时唤醒由单元测试验证：暂停期间 `Sampler` 采样序列号在 700ms 窗口内 0 增长，会话挂起期间 600ms 窗口内 0 增长，恢复后立即继续采样且数值在合法区间（非目标但可选的“锁屏 60s 唤醒计数”与 24 小时 soak test 尚未执行）。

24 小时 soak test（含开/关温度与任务栏、主题切换、睡眠/锁屏、Explorer 重启与网卡禁用扰动）仍需在发布机上按规程执行，本次未跑满 24 小时。

### 高负载浸泡测试（12 小时）

`tools/soak/SoakHarness.cs` 与 `tools/soak/report.ps1` 提供可重复的高负载浸泡测试与报告生成：持续 60%–80% CPU、4 GB 内存提交与每 5 分钟换页、每 15 分钟 GPU 计算负载、每 10 分钟网络下载突发、每 15 分钟磁盘读写，并穿插稀疏真实交互（每 30 分钟查看面板、少量设置切换、暂停、温度开关、VNT 连接/重启/空闲回收、Explorer 重启、SensorHost 恢复、单实例唤起）。每 2 秒采集 WindowsMonitor / SensorHost / vnt2_web 的 CPU、工作集、私有字节、句柄、GDI/USER、UI 响应延迟与窗口/任务栏状态，记录崩溃 dump、WER 与孤儿进程，并输出 CSV/JSONL 与 HTML 报告。

0.6.0 发布包在本机（i5-1135G7 / 8 逻辑核 / Iris Xe，非提权 `RunAsInvoker`）完成 12 小时 2 秒采样测试：PASS，0 失败/0 警告/0 崩溃，238 个动作全部成功；私有字节均值 14.0 MB、最大 16.3 MB（前后段中位数 +0.88 MB），工作集均值 58.2 MB、最大 60.9 MB，句柄 649→652，GDI/USER 24→24 / 22→22，UI 响应最大 8 ms，主程序平均 CPU 0.49% 单核；VNT 空闲回收、SensorHost 强杀恢复约 6.3 秒、Explorer 重启恢复约 1.0 秒均通过。该轮未覆盖管理员专属路径（PawnIO CPU 温度、VNT TUN、接口跃点修改、开机启动）与真实睡眠/锁屏、网卡禁用，24 小时 soak 仍待执行。

本地运行示例（编译脚本依赖 .NET Framework 4.8 `csc.exe`）：

```powershell
& 'C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe' /nologo /optimize+ /platform:x64 /target:exe /out:out\soak\wm_soak.exe /r:System.dll /r:System.Core.dll /r:System.Drawing.dll tools\soak\SoakHarness.cs
.\out\soak\wm_soak.exe --exe release\0.6.1\WindowsMonitor-0.6.1-win-x64.exe --probe out\build\ninja-release\bin\wm_probe.exe --calibrate out\build\ninja-release\bin\wm_calibrate.exe --out out\soak\run --duration 43200 --sample-ms 2000 --mem-gb 4 --cpu-base 60 --cpu-burst 80 --warmup-seconds 300 --tail-seconds 180 --report-script tools\soak\report.ps1
# 也可单独重生成报告：
pwsh -File tools\soak\report.ps1 -RunDir out\soak\run
```

可选温度模块的资源开销（0.2.0 的普通权限、仅 GPU 温度基线；0.2.2 管理员权限并使用 PawnIO 后尚未重新测量）：

| 进程 | 平均 CPU（单逻辑核归一化） | 工作集 | 私有字节 | 句柄 |
|---|---:|---:|---:|---:|
| WindowsMonitor | 约 0.16% | 约 22.4 MB | 约 3.3 MB | 330 |
| WindowsMonitor.SensorHost | 约 1.25% | 约 50.7 MB | 约 32.7 MB | 244 |

温度辅助进程是可选功能，未启用时没有上述额外开销；它的资源占用明显高于主程序。

诊断工具（不是常驻程序）：

```powershell
.\out\build\ninja-release\bin\wm_probe.exe
```

它会等待约 1 秒后打印逻辑核数量、每核占用率、每个 GPU 适配器的占用/显存/驱动版本/短版本号/CUDA 版本，以及每张网卡的连接状态、IPv4/IPv6 地址和接收/发送速率，用于验证 PDH/DXGI/SetupAPI/NVML/IP Helper 是否在当前机器上可用。

```powershell
.\out\build\ninja-release\bin\wm_temp_probe.exe
```

它会启动普通权限的 SensorHost，等待约 3.5 秒后打印温度读数；普通权限下通常只有 GPU 温度。

## 代码结构

```text
CMakeLists.txt        顶层构建入口；每个源码层在自己的 CMakeLists.txt 里定义目标
CMakePresets.json     Visual Studio 2022 / Ninja 配置、构建和测试预设
cmake/                版本解析、编译选项、资源生成、温度辅助进程嵌入模块与 .in 模板
src/core/             采样、快照、CPU/内存/网速计算、GPU/网卡详情、温度 IPC、格式化与展示派生逻辑
src/platform/         HKCU 设置、开机启动任务、DPI/路径等 Win32 辅助
src/ui/               主面板、托盘、任务栏监控条、绘制、字体与主题
src/app/              进程入口、单实例、消息循环与整体生命周期
src/sensorhost/       C# 温度辅助进程源码
third_party/          LibreHardwareMonitorLib 0.9.6 等依赖及许可证
tests/                核心计算、历史/快照、格式化、视图模型、温度载荷与源码分层检查
tools/release.ps1     版本校验与单文件发布脚本
tools/diagnostics/    诊断探针（wm_probe、wm_temp_probe）
tools/calibration/    校准工具（wm_calibrate）及离线分析、流量生成、NVML 采样脚本
data/calibration/     校准报告使用的原始 gzip JSONL 数据
resources/            字体、图标与 manifest 资源
docs/                 架构设计、数据校准报告、版本与发布流程
```

模块依赖是单向的：`app` 组合 `wm_ui`、`wm_platform`、`wm_collectors` 与 `wm_model`；`wm_ui` 只链接 `wm_model` 和 `wm_platform`，不依赖系统采集器；`wm_collectors` 封装 PDH、DXGI、WMI、IP Helper、温度 IPC 与载荷并依赖 `wm_model`。`wm_model` 不引用或链接 Win32 采集实现，承载指标、历史、格式化、温度/网络/GPU 选择、设置校验、采样计划和托盘文案；纯数据类型放在 `core/app_settings.h`，注册表读写在 `platform/settings.h`。`wm_model_tests` 只链接模型层，`wm_tests` 再覆盖采集器与温度载荷。App 持有设置和后台硬件清单，视图只接收只读状态并通过窗口消息回传用户意图，不在绘制路径读写注册表或查询 WMI。详见 [docs/design.md](docs/design.md)。

## 设计说明

- 主程序 manifest 为 `requireAdministrator`，每次启动需经 UAC 确认；不安装驱动，不使用 WMI 轮询。诊断探针、温度探针、校准和测试工具保持 `asInvoker`。
- 托盘常驻路径只做 1 Hz 的轻量采样，不在每次采样时格式化字符串或分配大量内存。
- GPU 和每核 PDH 查询只在详情弹窗可见或任务栏处于需要 GPU 的模式（全部指标 / 仅硬件）时启用；不再需要时关闭查询，避免为未使用的功能付出开销。
- 每网卡网速在详情弹窗可见或任务栏监控开启时通过 IP Helper 读取，使用 LUID 匹配适配器，避免把 WFP/QoS 过滤层当成多张网卡；任务栏合计优先只统计物理网卡（`HardwareInterface`），避免 VPN 隧道/虚拟交换机与物理网卡重复计数，没有物理网卡时回退到所有已连接网卡。
- 任务栏监控条为每个 `Shell_TrayWnd` / `Shell_SecondaryTrayWnd` 维护一个无激活的透明子窗口，不占用任务栏按钮；主任务栏按 `TrayNotifyWnd` 定位，Windows 11 的副任务栏没有该窗口时按 88 逻辑像素的时钟区域回退定位。
- 温度使用独立的可选 `SensorHost.exe`，由 .NET Framework C# 编译，使用 LibreHardwareMonitorLib 0.9.6；CPU 温度通过单独安装的 PawnIO 2.2.0 签名驱动读取，未安装 PawnIO 时只显示 GPU 温度。当前未使用 NativeAOT（本机没有 .NET SDK/MSVC 链接器）。主程序把辅助进程和 12 个依赖 DLL 作为 RCDATA 内嵌，按载荷哈希解包到 `%LOCALAPPDATA%`；温度辅助进程由已提升的主程序启动并继承管理员令牌；温度功能仍依赖系统 .NET Framework 4.8。

详见 [docs/design.md](docs/design.md)。工程审查整改与后台低占用、稳定性优化方向见 [docs/optimization.md](docs/optimization.md)。

## 数据校准

`wm_calibrate` 驱动生产代码同一个 `wm::Sampler`，用已知 CPU 负载、固定内存分配、限速流量和 D3D11 compute 负载做受控对照；`tools/calibration/` 提供离线分析、流量生成和 NVML 采样脚本。方法、结果与限制见 [docs/calibration.md](docs/calibration.md)，原始数据在 [data/calibration/](data/calibration/)。

```powershell
.\out\build\ninja-release\bin\wm_calibrate.exe cpu --out cpu.jsonl --baseline 8 --seconds 10 --sweep 3
python tools\calibration\analyze.py cpu cpu.jsonl
```

注意：本机 Realtek 网卡的 `InOctets` 计数器约 0.4 秒批量刷新一次，单秒网速会随之有 ±30% 的跳动；几秒窗口平均后才收敛，详见校准报告。

提交信息规范见 [CONTRIBUTING.md](CONTRIBUTING.md)。
