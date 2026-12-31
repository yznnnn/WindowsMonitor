# VNT（vnt2_web）

本目录收录 vnt 官方 Windows x64 发布包中的 `vnt2_web.exe`，作为可选“组网”
功能的本地服务内嵌进 `WindowsMonitor.exe`（RCDATA 资源 ID 401），首次使用组网时
解包到 `%LOCALAPPDATA%\WindowsMonitor\runtime\vnt-<payload-sha256>\vnt2_web.exe`。

- 上游项目：<https://github.com/vnt-dev/vnt>
- 发布版本：v2.0.13（`vnt2-x86_64-pc-windows-msvc-v2.0.13.zip`）
- 发布日期：2026-11-28
- 许可证：Apache License 2.0（原文见同目录 `LICENSE`）
- 文件清单：

| 文件 | 大小 | SHA-256 |
|---|---:|---|
| `vnt2_web.exe` | 9,827,840 B | `d9b7179b6da6d9fe93fb0ab1dfc286a9c7c5ff72f6520427a0d12b22235193c7` |

说明：

- 该二进制未做任何修改；只使用其中的 vnt2_web（本地 HTTP 控制服务），不随包分发
  `vnt2_cli.exe` / `vnt2_ctrl.exe` / VNT 桌面客户端。
- `vnt2_web.exe` 启动时会把其内嵌的 `wintun.dll` 释放到自身所在目录；该目录由
  WindowsMonitor 创建并只允许 SYSTEM/Administrators 写入。
- `WindowsMonitor.exe` 以本次启动随机生成的 Bearer 令牌绑定 `127.0.0.1` 的临时端口，
  通过 vnt2_web 的 `/api/*` 管理多个组网配置；vnt2_web 的配置与日志保存在
  `%LOCALAPPDATA%\WindowsMonitor\vnt\`。
