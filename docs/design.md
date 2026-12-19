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
| GPU（计划） | PDH `GPU Engine` / `GPU Adapter Memory` |
| 温度（计划） | 独立可选的 `SensorHost.exe`，使用 LibreHardwareMonitor / NVML |
| 打包 | 单 exe，后续加签名安装包 |

严格来说 C++ 和 Rust 对这个程序的运行时效率没有可测差异。选择 C++ 是因为 Win32、PDH、COM 和托盘 API 可以直接使用，二进制没有额外运行时依赖。

## 进程与线程

```text
WindowsMonitor.exe（普通用户权限，单进程）
├─ UI 线程
│  ├─ 隐藏的顶层窗口：接收 TaskbarCreated、电源、会话通知
│  ├─ 托盘图标与右键菜单
│  └─ 按需创建的详情弹窗
└─ Sampler 线程
   ├─ CPU 总占用
   ├─ 物理内存
   └─ 自身 CPU / 私有字节 / GDI / USER 对象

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
- 主程序只在托盘图标、tooltip 或弹窗实际需要时更新对应数据。后续 GPU 和温度 provider 也必须遵守这个按需启动原则。
- 稳态不写磁盘；开机启动只改 HKCU 下的 Run 键。

## 托盘与详情弹窗

- `Shell_NotifyIconW`，使用 `NOTIFYICON_VERSION_4` 事件。
- 图标是一个动态 CPU 环形进度；每秒钟最多更新一次，四舍五入后的百分比不变时跳过图标重建。
- 左键打开详情弹窗；右键打开菜单；悬停提示包含 CPU、内存和自身资源。
- 详情弹窗第一次打开时才创建，隐藏时不绘制。当前显示 CPU、内存、自身 CPU、私有字节和 GDI/USER 对象数量。
- 弹窗位置根据托盘图标矩形计算，失败时退回鼠标位置，并限制在当前显示器工作区内。
- 支持 Per-Monitor DPI Awareness V2；弹窗处理 `WM_DPICHANGED` 并重建圆角区域。

## 温度模块（后续）

温度是唯一可能需要高权限的部分，必须与主程序隔离：

1. 默认不启用，首次启用时向用户说明需要安装传感器驱动并可能提权。
2. `SensorHost.exe` 独立进程，主程序保持 `asInvoker`。
3. 主程序通过仅当前用户可访问的命名管道读取温度；限制消息长度并校验数据。
4. 温度读不到时显示 `—`，不使用 WMI 的 ACPI 热区数据冒充 CPU 核心温度。
5. HWiNFO Shared Memory 可以作为可选兼容模式，但不作为默认依赖；免费版有 12 小时共享内存会话限制。

## 后续阶段

### M1：完善基础信息

- 每核 CPU（PDH `Processor Information`）
- 提交内存详情
- 设置保存

### M2：GPU

- DXGI / DXCore 枚举适配器和 LUID
- PDH `GPU Engine(*)\Utilization Percentage`：按引擎、进程聚合，整体取最忙引擎
- PDH `GPU Adapter Memory`：Dedicated / Shared Usage
- 缺失计数器时显示“不可用”
- 可选 NVML 交叉验证（不能与 PDH 重复相加）

### M3：迷你条

- 置顶、无边框、不抢焦点的文字条
- 吸附任务栏上方或屏幕顶部
- 每显示器位置记忆、DPI、全屏隐藏
- 不使用 `SetParent` 注入 Explorer 任务栏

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

当前 M0 实测见仓库根目录 README。
