# WindowsMonitor 设计说明

## 目标

做一个常驻 Windows 10/11 托盘的性能监控工具，资源占用尽量小，默认不需要管理员权限或内核驱动。基础指标和可选温度功能分开，传感器不可用时明确显示“不可用”，不伪造数据。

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
| 温度（计划） | 独立可选的 `SensorHost.exe`，使用 LibreHardwareMonitor / NVML |
| 打包 | 单 exe，后续加签名安装包 |

严格来说 C++ 和 Rust 对这个程序的运行时效率没有可测差异。选择 C++ 是因为 Win32、PDH、COM 和托盘 API 可以直接使用，二进制没有额外运行时依赖。

## 进程与线程

```text
WindowsMonitor.exe（普通用户权限，单进程）
├─ UI 线程
│  ├─ 隐藏的顶层窗口：接收 TaskbarCreated、电源、会话通知
│  ├─ 托盘图标与右键菜单
│  ├─ 按需创建的详情弹窗
│  └─ 按需创建的迷你条（始终置顶、不激活）
└─ Sampler 线程
   ├─ CPU 总占用
   ├─ 物理内存
   ├─ 自身 CPU / 私有字节 / GDI / USER 对象
   └─ 详情弹窗或迷你条可见时：每核 CPU、GPU（PDH）

可选（后续）：
SensorHost.exe（温度功能启用时才启动）
└─ LibreHardwareMonitor / NVML → 命名管道 → 主程序
```

主程序使用隐藏的顶层窗口而不是 `HWND_MESSAGE`，因为只有顶层窗口能接收 `TaskbarCreated` 等广播消息。该窗口永不显示。

## 采样策略

- 默认每 1 秒采样一次，使用 waitable timer 和 50 ms tolerance，避免高频唤醒。
- 不使用 `timeBeginPeriod(1)`，不使用忙轮询。
- CPU 和自身 CPU 使用两次累计值求差；时间间隔使用实际经过时间，不假设正好 1 秒。
- 睡眠、锁屏或用户暂停时停止采样；恢复后重新建立基准，丢弃第一次可能产生尖峰的样本。
- 采样线程只把最新 `Snapshot` 写入一个小型互斥保护的最新值缓冲区；UI 读取快照，不直接调用采样 API。
- 主程序只在托盘图标、tooltip、详情弹窗或迷你条实际需要时更新对应数据。GPU 和每核 CPU 的 PDH 查询在详情弹窗或迷你条可见时打开；两者都不可见后关闭查询。温度 provider 也必须遵守这个按需启动原则。
- 稳态不写磁盘；开机启动只改 HKCU 下的 Run 键。

## 托盘与详情弹窗

- `Shell_NotifyIconW`，使用 `NOTIFYICON_VERSION_4` 事件。
- 图标是一个动态 CPU 环形进度；每秒钟最多更新一次，四舍五入后的百分比不变时跳过图标重建。
- 左键打开详情弹窗；右键打开菜单；悬停提示包含 CPU、内存和自身资源。
- 详情弹窗第一次打开时才创建，隐藏时不绘制。当前显示 CPU 总占用、每核 CPU 柱状图、内存、GPU 适配器占用/显存、自身 CPU、私有字节和 GDI/USER 对象数量。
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
- 不使用 `SetParent` 注入 Explorer 任务栏，也不使用全局鼠标钩子。
- 迷你条可见时显示 GPU，因此也会启用详情采样（每核 PDH 同时运行）；两者都关闭后停止详情采样。

## GPU 采集

- 使用 DXGI `EnumAdapters1` 枚举非软件适配器，读取描述名、LUID 和 `DedicatedVideoMemory`。
- PDH 路径：
  - `\GPU Engine(*)\Utilization Percentage`
  - `\GPU Adapter Memory(*)\Dedicated Usage`
  - `\GPU Adapter Memory(*)\Shared Usage`
- 用实例名里的 LUID 匹配 DXGI 适配器；没有匹配到的虚拟/空闲适配器不显示。
- GPU Engine 实例先去掉进程前缀，按 `luid + phys + engine + engtype` 分组，对同组进程求和并限制到 0–100，再取最忙引擎作为适配器整体利用率。
- 专用/共享显存按 LUID 累加到对应适配器；专用显存总量来自 DXGI。
- 缺失计数器时显示“不可用”，不伪造 0%。
- GPU 采集在详情弹窗或迷你条可见时才打开 PDH 查询和 DXGI 枚举；两者都关闭后释放。
- 已知限制：目前不读取 GPU 温度；温度属于 M4 的可选模块。

## 每核 CPU

- 使用 PDH `\Processor Information(*)\% Processor Time`。
- 实例名形如 `0,5`，按处理器组和逻辑索引排序，跳过 `_Total`。
- 某些空闲/停靠核心可能返回 `PDH_CSTATUS_INVALID_DATA`；此时该核心本次显示 0%，保持核心数量和位置稳定。
- 只在详情弹窗或迷你条可见时采样。

## 温度模块（后续）

温度是唯一可能需要高权限的部分，必须与主程序隔离：

1. 默认不启用，首次启用时向用户说明需要安装传感器驱动并可能提权。
2. `SensorHost.exe` 独立进程，主程序保持 `asInvoker`。
3. 主程序通过仅当前用户可访问的命名管道读取温度；限制消息长度并校验数据。
4. 温度读不到时显示 `—`，不使用 WMI 的 ACPI 热区数据冒充 CPU 核心温度。
5. HWiNFO Shared Memory 可以作为可选兼容模式，但不作为默认依赖；免费版有 12 小时共享内存会话限制。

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

### M4：温度辅助进程

- 可选的 SensorHost
- LibreHardwareMonitor / NVML
- 普通权限 UI + 受限制的 IPC

### M5：产品化

- 安装包、签名
- 24 小时 soak test
- 高对比度、键盘操作
- 自动更新策略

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
