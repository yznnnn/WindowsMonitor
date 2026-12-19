# WindowsMonitor

一个面向 Windows 10/11 的低占用托盘性能监控工具。当前仓库已完成 **M0 骨架**：原生 C++20 / Win32，单进程，1 Hz 采集 CPU 和物理内存，托盘图标、悬停提示、详情弹窗、暂停、开机启动和自身资源监控均可用。

## 当前功能

- CPU 总占用率：`GetSystemTimes`，两次采样求差
- 物理内存：`GlobalMemoryStatusEx`
- 托盘动态图标：环形进度显示 CPU 使用率
- 悬停提示：CPU、内存和工具自身占用
- 左键托盘图标：打开详情弹窗
- 右键菜单：打开详情、暂停/继续刷新、开机启动、退出
- 单实例运行：第二次启动会唤起已有实例的详情弹窗
- Explorer 重启后自动恢复托盘图标
- 锁屏、睡眠时暂停采样；恢复后重置采样基准
- 自身资源监控：CPU、私有内存、GDI/USER 对象

尚未实现：每核 CPU、GPU 占用/显存、迷你条/顶部菜单条、可选温度辅助进程。界面不会用 0 或假数据代替不可用指标。

## 构建

需要 Windows 10 1809+、CMake 3.24+。推荐 MSVC 2022（Desktop development with C++）：

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

生成物为 `build\Release\WindowsMonitor.exe`。

也可以用 w64devkit 的 GCC / Ninja 构建（当前开发环境用 GCC 16.2 验证）：

```powershell
$env:Path = "D:\Tools\WindowsMonitor-toolchain\w64devkit\bin;$env:Path"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

## 运行

```powershell
.\build\WindowsMonitor.exe
```

程序没有主窗口。Windows 11 可能把新托盘图标折叠到溢出区，请在任务栏设置里固定它。右键图标可以暂停或退出。

## 资源实测

当前构建机上的 20 秒实测（1 Hz 采样，未显示详情弹窗）：

| 项目 | 结果 |
|---|---:|
| 平均 CPU | 约 0.078% 单逻辑核 |
| 工作集 | 约 11.6 MB |
| 私有字节 | 约 1.96 MB |
| 句柄数 | 163，采样期间不变 |
| GDI / USER 对象 | 12 / 8，采样期间不变 |

打开详情弹窗后，工作集约 18 MB、私有字节约 3.2 MB、句柄约 180。数值会随 Windows 版本、显卡驱动和系统主题变化；这是趋势参考，不是跨机器保证。

## 代码结构

```text
src/core/      采样、快照、CPU/内存计算
src/app/       托盘、详情弹窗、单实例、开机启动、Win32 工具
tests/         核心计算和快照缓冲区测试
docs/design.md 架构、约束和后续阶段
```

## 设计说明

- 默认普通用户权限，不安装驱动，不使用 WMI 轮询。
- 托盘常驻路径只做 1 Hz 的轻量采样，不在每次采样时格式化字符串或分配大量内存。
- GPU、温度和更多 UI 只在对应功能启用时初始化，避免为未使用的功能付出开销。
- 温度计划使用独立的可选 `SensorHost.exe`，不让主程序提权。

详见 [docs/design.md](docs/design.md)。
