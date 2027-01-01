# 版本与发布

## 版本号

仓库根目录的 [`VERSION`](../VERSION) 是产品版本的唯一可写来源，当前为 `0.6.1`，遵循 SemVer 2.0.0：

- 功能新增提升 `MINOR`，兼容性修复提升 `PATCH`，不兼容变更提升 `MAJOR`。已发布的版本号不重写，修复后发新版本。
- 预发布版本写成 `0.6.1-rc.1`；Git tag 在版本前加 `v`，例如 `v0.6.1`。正式发布要求 tag 正好指向 `HEAD`。
- CMake 读取 `VERSION` 生成构建目录下的 `generated/wm_version.h`、`windowsmonitor_version.rc` 和 `WindowsMonitor.manifest`，不要手动修改生成文件。
- Windows 版本资源包含两个视图：`FileVersion` 固定四段数值（`0.6.1` 对应 `0.6.1.0`），`ProductVersion` 字符串保留完整 SemVer（含预发布后缀）。数值视图无法表达 `-rc.1`，也不参与预发布排序。
- `VERSION` 变更后 CMake 会自动重新配置；详情弹窗、托盘菜单“关于”、`--version`、PE 版本资源使用同一份版本号。界面同时显示构建时的提交短哈希。

## 发布产物

正式产物只有一个可执行文件：

```text
release\0.6.1\WindowsMonitor-0.6.1-win-x64.exe
```

它会导入的 DLL 只来自 Windows 系统目录（`KERNEL32`、`USER32`、`GDI32`、`gdiplus`、`pdh`、`dxgi`、`bcrypt` 等），不依赖 VC++ 运行库，也不要求主程序旁边放任何文件。主程序 manifest 为 `requireAdministrator`：每次启动都会弹出 UAC，确认后以管理员权限运行。诊断探针、温度探针、校准和测试工具仍是 `asInvoker`。可选温度功能的 13 个文件（辅助进程 exe + LibreHardwareMonitorLib 0.9.6 及其 11 个依赖 DLL）作为 RCDATA 内嵌在同一个 exe 中：

1. 用户第一次启用温度监控（或运行 `--prepare-temperature`）时，主程序计算内嵌载荷的 SHA-256，并解包到 `%LOCALAPPDATA%\WindowsMonitor\runtime\<sha256>\`。
2. 每次启动都会重新校验文件大小和内容；已存在的有效载荷直接复用，损坏的载荷会被替换。
3. 新载荷写完后做字节级校验，再原子重命名为最终目录；旧载荷目录在成功校验后尽力清理。解包路径不使用 `%TEMP%`，也不使用 exe 所在目录。
4. 温度辅助进程仍是独立的 .NET Framework 4.8 进程，只在启用温度时运行，由已提升的主程序启动并继承管理员令牌；不再需要单独提权即可读取温度。Windows 10 1903+ 和 Windows 11 自带 .NET Framework 4.8；1809 等旧系统需另行安装。
5. LibreHardwareMonitorLib 0.9.6 已移除 WinRing0。CPU 温度还需要单独安装 **PawnIO 2.2.0**（官方签名安装包：<https://github.com/namazso/PawnIO.Setup/releases/download/2.2.0/PawnIO_setup.exe>，安装程序也带数字签名）。未安装 PawnIO 时 GPU 温度仍可用，CPU 温度显示不可用；不要再安装或放行 WinRing0 驱动。

可选“组网”功能的本地控制服务 `vnt2_web.exe`（VNT v2.0.13，Apache-2.0）同样作为 RCDATA（ID 401）内嵌在同一个 exe 中：

1. 首次启用组网（启动任意配置）或运行 `--prepare-vnt` 时，主程序按内嵌载荷的 SHA-256 解包到 `%LOCALAPPDATA%\WindowsMonitor\runtime\vnt-<sha256>\vnt2_web.exe`；非提权场景（开发探针或 `--prepare-vnt` 冒烟）回退到 `runtime-unprivileged\vnt-<sha256>\`。提权时沿用 `runtime` 根目录的管理员专属 ACL，载荷目录与文件只允许 SYSTEM/Administrators 写入；`vnt-` 前缀也避免与温度载荷清理逻辑（只识别 64 位 hex 目录）互相删除。
2. 主程序以 `--addr 127.0.0.1:0` 和每次启动随机生成的 Bearer 令牌启动 `vnt2_web.exe`（只监听本地回环临时端口），绑定 `KILL_ON_JOB_CLOSE` Job，主程序退出时随之终止；`vnt2_web.exe` 启动时会把内嵌的 `wintun.dll` 释放到自身目录。
3. 组网档案与 vnt2_web 的配置、日志保存在 `%LOCALAPPDATA%\WindowsMonitor\vnt\`（提权时仅 SYSTEM/Administrators 可写）；按 vnt 的要求，组网密码以明文保存在该目录的 `profiles.json` 与 `vnt_config\*.toml` 中。无活动连接且组网页关闭满 5 分钟后主程序回收 `vnt2_web.exe`，下次操作再自动拉起。

`release\<version>\` 中同时生成非运行时文件：

- `SHA256SUMS`：本次生成的 `WindowsMonitor-<version>-win-x64.exe` 的 SHA-256，用于检查下载完整性。
- `WindowsMonitor-<version>-win-x64.release.json`：版本、commit、tag、dirty 标记、构建时间、编译器、CMake 版本、导入的 DLL 列表和 SHA-256。
- `LICENSE`、`THIRD_PARTY_NOTICES.md` 和 `WindowsMonitor-<version>-win-x64-licenses.zip`：项目 MIT 许可证与第三方组件许可文本。发布脚本自动从仓库根目录与 `third_party/`、`resources/fonts/` 收集，随二进制附件一起分发。第三方许可全文同时内嵌在 exe 的 RCDATA（ID 205）中，可在托盘“关于”弹窗查看，因此单独转发裸 exe 也不丢失许可声明。

它们不是运行依赖，可以不随 exe 一起复制。当前不生成 PDB；将来如附带 PDB，应放在单独文件而不是 exe 内。

## 本机发布步骤

发布机需要 w64devkit 工具链（`cmake`、`ninja`、`g++`、`ctest`、`objdump`）和系统自带的 .NET Framework 4.8 `csc.exe` 在 PATH 中：

```powershell
$env:Path = "C:\path\to\w64devkit\bin;$env:Path"
```

1. 修改 `VERSION`、`CHANGELOG.md` 和需要更新的文档；运行测试。
2. 提交全部修改。
3. 创建指向该提交的 tag：`git tag -a v0.6.1 -m "WindowsMonitor 0.6.1"`。
4. 运行发布脚本：

```powershell
pwsh -File .\tools\release.ps1
```

也可以直接 `.\tools\release.ps1`（取决于本机 PowerShell 执行策略；必要时用 `pwsh -ExecutionPolicy Bypass -File ...`）。

脚本默认拒绝脏工作树或 `HEAD` 没有 `v<VERSION>` tag 的构建。开发期间只想验证流程时可以加 `-AllowDirty`，它会把 `dirty` 写入元数据并打印警告；这类产物不能当作正式发布。

脚本执行以下检查：

- `VERSION` 格式和 Windows 四段版本号的对应关系；
- 使用 w64devkit 配置并构建 Release；强制 `WM_REQUIRE_SENSORHOST=ON`，找不到 C# 编译器时配置直接失败，不会悄悄发出没有温度载荷的包；
- 运行 `ctest`（可用 `-SkipTests` 跳过，但正式发布不要跳过）；
- `FileVersionInfo` 与 `VERSION` 一致，并从 PE 资源精确提取 `RT_MANIFEST`（类型 24、ID 1）解析 XML 确认 `requestedExecutionLevel` 为 `requireAdministrator`，同时检查 `DllCharacteristics` 含 `DYNAMIC_BASE` 与 `NX_COMPAT`；
- 用 `objdump -p` 确认每个导入 DLL 都存在于 `%SystemRoot%\System32`；出现 `libstdc++`/`libgcc` 等依赖会失败；
- 把只有 `WindowsMonitor.exe` 的空目录里的 exe 复制到临时目录，用 `RunAsInvoker` 兼容层运行 `--version`、`--prepare-temperature` 和 `--prepare-vnt`，确认版本输出、温度载荷与 VNT 服务解包不依赖旁边文件，且解包出的 `vnt2_web.exe` SHA-256 与 `third_party\vnt\vnt2_web.exe` 一致；兼容层只用于不让 UAC 卡住本地冒烟，正常启动仍走 `requireAdministrator`；
- 写入 `release\<version>\`，生成只覆盖当前版本 exe 的校验和、发布元数据，以及包含项目与第三方许可文本（含 vnt 的 Apache-2.0 许可证）的 `licenses.zip`。

默认使用独立的 `out\release` 构建目录，产物在 `release\<version>\`；`out/` 与 `release/` 都被 `.gitignore` 忽略，开发/预设构建位于 `out/build/<preset>`。

## GitHub 发布

仓库的 `main` 与全部版本标签（`v0.2.0` 至当前版本）均在公开前统一了作者身份；推送时使用普通推送即可。建议在 GitHub 仓库设置中开启 Private vulnerability reporting，并在 About 中填写简介与主题标签。

在 GitHub 创建 Release 时：

1. Tag 选择已经与 `HEAD` 对齐的 `v<VERSION>`，标题使用 `WindowsMonitor <VERSION>`。
2. 正文可复用 `CHANGELOG.md` 中对应版本的条目，并醒目标注当前安装包未签名、需要管理员权限。
3. 上传当前版本的 `WindowsMonitor-<VERSION>-win-x64.exe`、`SHA256SUMS`、`WindowsMonitor-<VERSION>-win-x64.release.json` 和 `WindowsMonitor-<VERSION>-win-x64-licenses.zip`。`release\<version>\` 中可能还留有历史产物或 `out` 构建目录，它们是本地产物且已被 `.gitignore` 忽略，不应上传，也不应提交到仓库。

`release\<version>\SHA256SUMS` 仅包含当前这次发布脚本生成的 exe；不要把它与历史版本混合使用。

## 手工冒烟检查

发布前在干净的 Windows 10/11 环境至少检查：

- 从只含 exe 的目录启动，接受 UAC 后托盘常驻、详情弹窗可用，任务栏监控条右键能打开与托盘相同的菜单；
- 已安装 PawnIO 2.2.0 时，首次勾选“温度监控”能启动继承管理员令牌的辅助进程，GPU 和 CPU 温度出现；卸载 PawnIO 后只剩 GPU 温度；
- 托盘菜单“开机启动”能创建任务计划中的 `WindowsMonitor` 任务（最高权限、登录时运行）；取消勾选能删除该任务，且旧的 HKCU Run 值不存在；
- 打开主面板，确认“组网”卡片与详情页可新建/编辑配置；使用 `no`（无网卡）模式连接公共或自建服务端后显示在线、虚拟 IP 与 RTT；`tun` 模式在提权环境下能创建虚拟网卡并正常收发；
- 检查 `%LOCALAPPDATA%\WindowsMonitor\runtime` 下只保留当前载荷目录（温度载荷为 64 位 hex，VNT 载荷为 `vnt-<sha256>`）；
- 退出后 `WindowsMonitor.exe`、`WindowsMonitor.SensorHost.exe` 与 `vnt2_web.exe` 进程均已结束。

## 待办

- 代码签名（SHA-256 + RFC 3161 时间戳）；当前没有证书，正式发布前至少保留 `SHA256SUMS` 并说明未签名。
- GitHub Actions 工作流 `ci.yml` 已覆盖 MSVC 与 w64devkit GCC/Ninja 构建、测试及 `release.ps1` 发布冒烟；tag 触发的自动发布和签名仍需后续接入。
- 安装包、自动更新尚未实现；12 小时高负载浸泡测试工具与实测已收录（见 README），24 小时完整 soak test 仍待执行。
- 温度功能仍使用系统 .NET Framework 4.8；若将来要求彻底不依赖 .NET，需要单独评估 NativeAOT 或原生实现，不属于当前发布机制。
