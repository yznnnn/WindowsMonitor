# 变更记录

格式参考 [Keep a Changelog](https://keepachangelog.com/zh-CN/1.1.0/)，版本号遵循 [Semantic Versioning 2.0.0](https://semver.org/lang/zh-CN/)。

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
