# 第三方组件与许可声明

WindowsMonitor 自身源码采用 [MIT License](LICENSE)。
发布的可执行文件内嵌或包含了以下第三方组件；这些组件保留各自原始许可证，不属于 MIT 许可的适用范围。

## LibreHardwareMonitorLib 及其依赖

以下 DLL 来自官方 LibreHardwareMonitor v0.9.6 发布包，供可选温度辅助进程
`WindowsMonitor.SensorHost.exe` 使用；它们作为资源内嵌在 `WindowsMonitor.exe` 中，
在首次启用温度监控时解压到 `%LOCALAPPDATA%\WindowsMonitor\runtime`。
本项目未修改这些 DLL。组件版本、上游来源和文件清单见
[`third_party/librehardwaremonitor/README.md`](third_party/librehardwaremonitor/README.md)，
对应许可证原文位于 [`third_party/librehardwaremonitor/`](third_party/librehardwaremonitor/)。

| 组件 | 版本 | 许可证 |
|---|---:|---|
| LibreHardwareMonitorLib | 0.9.6 | MPL-2.0 |
| DiskInfoToolkit | 1.1.2 | MPL-2.0 |
| RAMSPDToolkit-NDD | 1.4.2 | MPL-2.0 |
| BlackSharp.Core | 1.0.7 | MPL-2.0 |
| HidSharp | 2.6.4 | Apache-2.0 |
| System.Buffers | 4.6.1 | MIT |
| System.Memory | 4.6.3 | MIT |
| System.Numerics.Vectors | 4.6.1 | MIT |
| System.Runtime.CompilerServices.Unsafe | 6.1.2 | MIT |
| System.Security.AccessControl | 6.0.0 | MIT |
| System.Security.Principal.Windows | 5.0.0 | MIT |
| System.Threading.AccessControl | 10.0.3 | MIT |

许可证全文：

- [`LICENSE-LibreHardwareMonitor.txt`](third_party/librehardwaremonitor/LICENSE-LibreHardwareMonitor.txt) — MPL-2.0
- [`LICENSE-HidSharp.txt`](third_party/librehardwaremonitor/LICENSE-HidSharp.txt) — Apache-2.0
- [`LICENSE-Microsoft-MIT.txt`](third_party/librehardwaremonitor/LICENSE-Microsoft-MIT.txt) — MIT

MPL-2.0 组件的对应源码可从上游获取：

- LibreHardwareMonitor v0.9.6：<https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/releases/tag/v0.9.6>
- DiskInfoToolkit：<https://github.com/Blacktempel/DiskInfoToolkit>
- RAMSPDToolkit：<https://github.com/Blacktempel/RAMSPDToolkit>
- BlackSharp：<https://github.com/Blacktempel/BlackSharp>
- HidSharp：<https://software.seekye.com/hidsharp>
- Microsoft .NET 运行时程序集由 .NET Foundation 发布在 NuGet。

**PawnIO 不随本项目分发。** CPU 温度需要用户自行安装官方 PawnIO 2.2.0 签名安装包，
相关链接见 [`third_party/librehardwaremonitor/README.md`](third_party/librehardwaremonitor/README.md)。

## VNT 组网服务（vnt2_web）

`third_party/vnt/vnt2_web.exe` 来自 VNT v2.0.13 官方 Windows x64 发布包，作为可选
“组网”功能的本地控制服务内嵌在 `WindowsMonitor.exe` 中（RCDATA 资源 ID 401），
首次使用组网时解压到 `%LOCALAPPDATA%\WindowsMonitor\runtime\vnt-<sha256>\`。
vnt2_web 运行时会将其内嵌的 `wintun.dll` 释放到自身目录。本项目未修改该二进制。
组件版本、SHA-256 与来源见 [`third_party/vnt/README.md`](third_party/vnt/README.md)。

| 组件 | 版本 | 许可证 | 许可证原文 |
|---|---:|---|---|
| vnt / vnt2_web | 2.0.13 | Apache-2.0 | [`third_party/vnt/LICENSE`](third_party/vnt/LICENSE) |

上游源码：<https://github.com/vnt-dev/vnt/releases/tag/v2.0.13>

## 内嵌字体

主程序内嵌了下列字体的静态子集，按其 SIL Open Font License 1.1 分发。
来源、字重和裁剪方法见 [`resources/fonts/README.md`](resources/fonts/README.md)。

| 字体 | 版本 | 许可证 | 许可证原文 |
|---|---|---|---|
| Inter Regular / Bold | 4.1 | SIL OFL 1.1 | [`OFL-Inter.txt`](resources/fonts/OFL-Inter.txt) |
| Noto Sans SC Regular / Bold | 2.004 | SIL OFL 1.1 | [`OFL-NotoSansSC.txt`](resources/fonts/OFL-NotoSansSC.txt) |

## 发布包中的许可文件

本声明及上述第三方许可证、字体 OFL 全文也会内嵌进 `WindowsMonitor.exe`（资源 ID 205），
可直接在主程序托盘右键菜单“关于 WindowsMonitor”弹窗中选择查看，单独转发裸 exe 时许可声明不会丢失。

`tools/release.ps1` 仍会把本声明、项目 `LICENSE` 和上述第三方许可证原文（含 vnt 的 Apache-2.0）收集到
`release/<version>/WindowsMonitor-<version>-win-x64-licenses.zip`，并在 `release/<version>/` 目录保留 `LICENSE` 与 `THIRD_PARTY_NOTICES.md`。
GitHub Release 发布时仍建议同时上传 `licenses.zip` 作为推荐归档方式。
