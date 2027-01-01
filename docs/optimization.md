# 工程审查与低占用、稳定性优化方案

本文固化两轮审查的全部结论：

1. **第一轮：工程全面审查**（安全与提权边界、CI/构建/发布、许可证合规、Win32/UI/IPC 工程质量、文档一致性）。
2. **第二轮：后台资源占用与长跑稳定性专项评估**（默认配置真实采样开销、唤醒与绘制浪费、不崩溃/不卡死加固）。

目标是在**不改变功能语义、不伪造指标**的前提下，消除高权限运行的安全隐患与崩溃点，并让默认配置下的后台开销接近甚至低于现有托盘基线。以下条目均经代码静态核实；性能数字区分“已有实测”和“待优化后补测目标”，不预设未经验证的收益数值。

## 1. 整改目标与优先级

优先级从高到低：

1. **本地权限边界与提权安全**：主程序以 `requireAdministrator` 运行，不允许出现让同用户低权限进程借道写入/替换文件或修改计划任务而获得高权限执行的路径。
2. **稳定不崩溃、不卡死**：任何单点异常（驱动卡死、内存分配失败、管道异常、WMI 阻塞）不应导致整个进程退出或无响应。
3. **最小化待机与唤醒开销**：未打开详情面板时只运行当前可见界面真正需要的数据源；暂停、锁屏、全屏遮挡时不做无谓采样与绘制。
4. **最小化系统级打扰**：避免无意义地唤醒 Explorer、nvml 驱动 RM 会话或让独显无法进入低功耗状态。
5. **保持低内存基线与工程可维护性**：维持纯原生 C++ 的内存优势（私有字节目标 `< 20 MB`），CI 覆盖真实发布工具链，许可随单文件产物合规分发。

非目标（不在本轮整改范围内）：

- **整体权限架构演进**：不把主程序从 `requireAdministrator` 改回 `asInvoker` + 独立提权 broker（需把温度采集与 `SetIpInterfaceEntry` 剥离成独立提权通道，单独评估设计；但即便不改架构，也要完成下文 SEC 系列收敛用户可写路径上的执行风险）。
- 不重写 UI 技术栈、不引入安装包或常驻 Windows 服务。
- 不削减采样间隔的用户可选范围（仍为 1 秒 / 2 秒）。

## 2. 当前工程已做得好的地方（整改时保持）

- 分层依赖清晰并由 `wm_layering` 测试机械检查，`wm_model` 纯模型层有独立链接测试；`VERSION` 单一来源生成版本头、manifest 与资源。
- `release.ps1` 具备 tag/脏树门禁、PE 版本核对、System32 导入表检查、隔离目录 `RunAsInvoker` 冒烟测试及 `SHA256SUMS`/provenance 产出。
- 接口跃点双栈写入失败回滚、NVML 通过 `LOAD_LIBRARY_SEARCH_SYSTEM32` 加载、托盘 Explorer 重启恢复、任务 SDDL 主动声明的意图正确（仅权限给得过宽，见 SEC-2）。
- CI 已配置 `permissions: contents: read`、`timeout-minutes`、并发取消，并在 `vs2022` 下开启 `WM_REQUIRE_SENSORHOST=ON` 编译 C# 辅助进程；`SensorHost.cs` 实测以 `csc.exe /warn:4` 编译零告警。

## 3. 第一轮审查：安全与权限边界问题（SEC）

| 编号 | 位置 | 问题与攻击路径 | 整改方向 |
|---|---|---|---|
| SEC-1 | [src/core/temperature_payload.cpp](../src/core/temperature_payload.cpp) `EnsureTemperaturePayload` + [src/core/temperature_client.cpp](../src/core/temperature_client.cpp) `Start` | 主程序以管理员权限运行，但把 `SensorHost.exe` 和 12 个 DLL 释放到 `%LOCALAPPDATA%\WindowsMonitor\runtime\<sha256>\`。该目录继承 LocalAppData 默认 ACL，**同用户普通权限（Medium IL）进程拥有写权限**。虽然启动前有全字节 `DirectoryMatches` 校验，但 CLR 是在子进程启动后才探测并加载 `LibreHardwareMonitorLib.dll` 等依赖的，校验与加载之间存在 **TOCTOU 窗口**：低权限进程可在校验后瞬间替换 DLL，使其在继承管理员令牌的 `SensorHost.exe` 内执行，实现无 UAC 弹窗的本地提权 | 1. 创建 `runtime` 目录时显式设置安全描述符：仅 `SYSTEM` 和 `Administrators` 可写/完全控制，普通用户仅读和执行；`fs::create_directories` 不会设置自定义安全属性，建议改用 `CreateDirectoryW` 配合 `SECURITY_ATTRIBUTES`（或事后 `SetSecurityInfo` 并复核 ACL）。2. 复用已有目录前先校验目录属主与 DACL 未被篡改，不合规则重建目录。3. 同理收紧字体缓存目录（见 SEC-3） |
| SEC-2 | [src/platform/autostart.cpp](../src/platform/autostart.cpp) `BuildTaskSecurityDescriptor` / `CreateOrUpdateTask` / `CurrentUserFullName` | 1. 自定义 SDDL `D:(A;;FA;;;SY)(A;;FA;;;BA)(A;;FA;;;<userSid>)` 给用户 SID 授了 `FA`（完全控制），注释想防提权，实际让未提升的用户进程可以修改一个 `TASK_RUNLEVEL_HIGHEST` 任务的 `IExecAction` 路径并触发运行，**绕过 UAC**。2. 固定任务名 `\WindowsMonitor` + `TASK_CREATE_OR_UPDATE`，多用户机器后开启自启的用户会覆盖前一用户的任务，`IsAutostartEnabled` 也未核对 `Principal.UserId`。3. `CurrentUserFullName` 用 `USERDOMAIN` 环境变量拼接域名，在微软账户/Entra ID 下常非任务计划认可的格式 | 1. 用户 SID 的 ACE 改为只读和执行（如通用 `0x1200A9` 权限掩码或 SDDL `GRGX`），写权限只留给 `SY` 和 `BA`；确认调整后 `IsAutostartEnabled` 与勾选/取消自启仍正常。2. `principal->put_UserId` 与 `logonTrigger->put_UserId` 直接使用本文件已有的 `CurrentUserSidString()` 返回的 SID 字符串，不再用 `USERDOMAIN` 拼名。3. 任务名建议按用户 SID 后缀区分（或全局唯一任务但启用时校验当前用户 SID 归属，冲突时提示而不静默覆盖），`TaskActiveForCurrentExecutable` 增加 `Principal.UserId` 归属核对 |
| SEC-3 | [src/ui/ui_fonts.cpp](../src/ui/ui_fonts.cpp) `EnsureFontFile` / `PrepareFontDirectory` | 字体缓存只比较 `existing.nFileSizeLow == size`（大小相等就信任已有文件），备用目录是固定名字的 `%TEMP%\WindowsMonitor-fonts`（默认 ACL 同用户低权限可写）。随后通过 `AddFontFile` 与 `AddFontResourceExW` 把该文件加载进**管理员权限主进程**的 GDI+/GDI 字体引擎 | 1. 复用现有文件时与温度载荷同标准做**完整字节比对**（4 个字体内嵌资源合计约 1 MB，比对开销极小），大小相同但内容不符则覆盖重写。2. 字体目录同步按 SEC-1 收紧 ACL（仅管理员可写）；去掉或限制共享 `%TEMP%` 目录回退。3. 临时文件写入后原子替换，避免与渲染并发读同一文件 |
| SEC-4 | [src/core/temperature_client.cpp](../src/core/temperature_client.cpp) `Start` / `ReaderLoop` / `ProcessLine` | 1. 命名管道 `CreateNamedPipeW` 未加 `PIPE_REJECT_REMOTE_CLIENTS`，默认安全描述符，管道名 `WindowsMonitor.SensorHost.<pid>.<seq>` 可预测（`seq` 从 0 递增），启动后也未校验实际连接的客户端进程 PID，存在本地管道抢占/伪造数据注入风险。2. `ProcessLine` 用 `std::strtod` 只判断 `end != c_str()`，`nan`/`inf`/`"42abc"` 都会通过并进入温度状态。3. `pendingText` 只按 `\n` 拆行，异常对端持续发送无换行字节会导致字符串无限增长 | 1. `CreateNamedPipeW` 模式参数按位或 `PIPE_REJECT_REMOTE_CLIENTS`（拒绝 SMB 远端连接）；`ShellExecuteExW` 时保留返回的 `hProcess`，在 `ConnectNamedPipe` 成功后用 `GetNamedPipeClientProcessId` 与真实子进程 PID 核对（不通过则拒绝读并关闭连接），核对后关闭句柄或移交 Job Object（见 C-4）。2. `strtod` 额外校验 `*end == '\0'`（或允许末尾 `\r` 已剥离）及 `std::isfinite(value)`，并对温度合理范围做防御性钳制或丢弃。3. 为单行/未换行缓冲设上限（如 16 KB，超过即断开或清空并标记错误） |
| SEC-5 | [resources/WindowsMonitor.manifest.in](../resources/WindowsMonitor.manifest.in) + [src/app/app.cpp](../src/app/app.cpp) 单实例唤起 | 整体权限权衡：`requireAdministrator` 让看 CPU/网速也要每次弹 UAC，非管理员标准账户无法独立运行，整个 GDI+/字体解析面都处于高权限。另外“第二次启动唤起已有窗口”路径里：第二实例自身先触发一次 UAC；若实例间完整性级别不同（例如一实例通过 `RunAsInvoker` 普通权限运行），`PostMessageW(kShowMessage)`（`WM_APP + 3`）会被 UIPI 拦截（代码未调用 `ChangeWindowMessageFilterEx` 白名单） | 短期（不改变 manifest）：在隐藏窗口初始化时调用 `ChangeWindowMessageFilterEx(window_, kShowMessage, MSGFLT_ALLOW, nullptr)`，保证跨 IL 单实例唤起可达。中长期（单独架构立项）：评估 `asInvoker` 主 UI + 按需提权的温度/网络配置 broker |

## 4. 第一轮审查：CI、构建、发布与合规问题（CI / LIC）

| 编号 | 位置 | 问题 | 整改方向 |
|---|---|---|---|
| CI-1 | [.github/workflows/ci.yml](../.github/workflows/ci.yml#L5) 与 [docs/release.md](release.md#L72) | push 触发分支写死 `branches: [master]`，但本地与远程默认分支均为 **`main`**（`origin/HEAD -> origin/main`）。直接 push 到 `main` 不触发 CI，只有 PR 和 `v*` tag 会触发；`docs/release.md` 也写“仓库的 `master`” | `ci.yml` 的 `branches` 改为 `[main]`，同步修正 `docs/release.md` 与 `docs/design.md` 中遗留的分支/CI 描述 |
| CI-2 | [.github/workflows/ci.yml](../.github/workflows/ci.yml#L19-L33) vs [tools/release.ps1](../tools/release.ps1#L72) | CI 只测 MSVC `vs2022` 预设，而正式发布脚本用 **w64devkit GCC + Ninja**（`cmake -G Ninja` + `g++` + `objdump`）构建。发布产物所用的编译器和 `tools/release.ps1` 脚本本身从未在 CI 运行 | 1. CI 增加 `ninja-release`（或 `-G Ninja -DCMAKE_BUILD_TYPE=Release -DWM_REQUIRE_SENSORHOST=ON`）矩阵：在 `windows-latest` 上下载固定版本（固定 SHA-256）的 w64devkit 并缓存，或复用官方 mingw 工具链做编译与 `ctest` 门禁。2. 在 CI 中跑一次 `release.ps1 -AllowDirty -SkipTests`（或增加 `-DistDir` 到临时目录）验证发布脚本冒烟逻辑。3. `actions/checkout@v4` 按供应链最佳实践固定到完整 commit SHA（保留注释标注对应版本号） |
| CI-3 | [cmake/CompilerOptions.cmake](../cmake/CompilerOptions.cmake) | 当前 MSVC 仅 `/O2 /GL /LTCG`（未开 Control Flow Guard `/guard:cf`、CET `/CETCOMPAT`），GCC 仅 `-O3`（未显式声明 `-fstack-protector-strong`）。对默认管理员权限运行并处理字库/网络数据的二进制，显式加固参数更稳妥 | MSVC Release 编译加 `/guard:cf`、链接加 `/guard:cf /CETCOMPAT`，显式补 `/DYNAMICBASE /NXCOMPAT`；GCC Release 编译加 `-fstack-protector-strong`，链接显式加 `-Wl,--dynamicbase,--nxcompat`（并在 `release.ps1` 导入表/PE 特征检查中确认 MinGW 加固运行库依赖不破坏“仅导入系统 DLL”约束，若 w64devkit 默认静态链接 SSP 则无需额外 DLL） |
| CI-4 | [tools/release.ps1](../tools/release.ps1#L108-L111) | 把整个 exe 字节数组解码成 UTF-8 字符串后用 `.Contains('requireAdministrator')` 判断 manifest，方法较粗糙（理论上可能匹配到数据段中的同名字符串而非实际 manifest） | 从 PE 资源中精确提取 RT_MANIFEST（资源类型 24，ID 1）再做 XML 解析检查 `requestedExecutionLevel/@level == requireAdministrator`（或用 `mt.exe` / PowerShell 读取 Win32 资源实现） |
| LIC-1 | [README.md](../README.md#L85) vs [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md#L58-L62) | README 宣传“唯一需要分发的可执行文件”是裸 exe，`THIRD_PARTY_NOTICES.md` 也写了“不要只分发单独的 exe”。产物内嵌了 MIT 和 MPL-2.0 许可的 DLL，用户若单独转发裸 exe，第三方版权/许可声明就会丢失 | 1. 把 `THIRD_PARTY_NOTICES` 内容（或第三方组件与许可证清单及全文文本）作为文本资源内嵌进主程序，在“关于”弹窗（或关于子页面）提供查看入口，使**裸 exe 自身即携带必需许可声明**。2. GitHub Release 指引仍保留上传 `licenses.zip` 作为推荐方式。3. 在 `third_party/librehardwaremonitor/README.md` 中记录各 vendored DLL 的上游包 SHA-256，方便后续升级核验 |

## 5. 第一轮审查：UI、IPC、架构与代码质量细节（C）

| 编号 | 位置 | 问题 | 整改建议 |
|---|---|---|---|
| C-1 | [src/ui/flyout.cpp](../src/ui/flyout.cpp#L782-L824) `Flyout::Paint` | `Gdiplus::Graphics graphics(&bitmap)` 声明在函数级作用域，既未 `graphics.Flush()` 也未离开作用域，就在第 823–824 行创建 `target(backDc)` 执行 `target.DrawImage(&bitmap)`。GDI+ 要求绘图 `Graphics` 结束后（或显式 `Flush`）再把位图当源绘制 | 与 `taskbar_bar.cpp` 第 714–725 行保持一致：用内层 `{ ... }` 包住 `bitmap`、`graphics`、`RenderFlyout` 并在末尾 `graphics.Flush()`，出作用域后再把 `bitmap` 画到 `backDc`（若文字走 `g_gdiText` 路径，确保 `FlushGdiTextPass()` 在 `DrawImage` 之后、单次 `BitBlt` 之前的顺序不变） |
| C-2 | [src/ui/taskbar_bar.cpp](../src/ui/taskbar_bar.cpp#L439-L451) `SyncBars` | 跨进程 `SetParent` 到 Explorer 任务栏后，用 `SetWindowLongPtrW` 手改 `GWL_STYLE` 把 `WS_POPUP` 换成 `WS_CHILD`，未调用带 `SWP_FRAMECHANGED` 的 `SetWindowPos` 刷新框架样式。跨进程父子窗口会附加双方线程输入队列（属已知权衡）。第 440 行注释引用了仓库中不存在的 `Win32-Handoff.md` | 保留现有方案时，样式修改后补一次 `SetWindowPos(..., SWP_NOMOVE \| SWP_NOSIZE \| SWP_NOZORDER \| SWP_FRAMECHANGED \| SWP_NOACTIVATE)`；注释改为引用 `docs/design.md` 的任务栏方案说明，删除 `Win32-Handoff.md` 死引用。文档中持续保留非公开窗口布局兼容性的风险提示 |
| C-3 | [src/app/app.cpp](../src/app/app.cpp#L92-L96) `GetMessageW` 循环 | `while (GetMessageW(&message, nullptr, 0, 0) > 0)` 在返回 `-1`（消息错误）时也按正常退出处理并 `Cleanup()` | 改为 `while ((ret = GetMessageW(...)) != 0)`，`ret == -1` 时返回非零错误码，便于诊断异常退出 |
| C-4 | [src/core/temperature_client.cpp](../src/core/temperature_client.cpp#L140-L142) `Start` | 启动子进程后立刻 `CloseHandle(info.hProcess)`：1. 未绑定 Job Object（`JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`），若主程序崩溃或强杀，卡死在驱动调用里的 `SensorHost.exe` 可能成为残留孤儿管理员进程；2. 子进程意外退出后 `ReaderLoop` 只把状态改为“温度辅助进程已退出”，不会自动尝试恢复（只有手动开关才能重启） | 1. 创建 Job Object 并设置 `LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`，用 `AssignProcessToJobObject` 托管子进程（主进程自身若是被任务计划程序启动，注意确认不在拒绝嵌套 Job 的受限 Job 中；Windows 8+ 支持嵌套 Job，失败则忽略降级）。2. 增加有节流的有限次自动重试（例如管道非主动关闭断开后，延迟 5s 重试一次，连续失败 3 次则停止自动重试并保留状态提示，避免驱动故障时无限拉起进程造成资源抖动） |
| C-5 | [src/sensorhost/SensorHost.cs](../src/sensorhost/SensorHost.cs#L75-L174) | 1. 最外层 `catch` 把 `exception.Message` 赋给未使用的 `ignored` 后静默返回，父进程只能看到管道断开显示“温度辅助进程已退出”，无法区分“连接超时”“LHM 初始化失败”或“写入中断”。2. 主循环固定 `Thread.Sleep(1000)`，未扣除本轮 `hardware.Update()` 耗时，实际采样周期随机器变慢而持续漂移 | 1. 对连接失败、初始化失败等设置非零退出码（或尝试向管道写一行 `error\t<原因>` 后退出），父进程 `TemperatureClient` 状态展示可附带简短原因。2. 循环用 `Stopwatch` 记录本轮起点，睡眠时间取 `max(100, 1000 - elapsedMs)`，使周期收敛在 1 Hz 附近。已用本机 .NET 4.8 `csc.exe /warn:4` 验证当前代码零告警，改动后继续保持无编译告警 |
| C-6 | [src/core/hardware_info.cpp](../src/core/hardware_info.cpp#L492-L495) `HardwareInventory::TryGet` | 加锁读 `state_->info` 后解锁返回内部 `std::optional` 元素的裸指针。当前只因“后台线程只 `emplace` 一次、之后永不修改/重置”才安全，封装契约脆弱（未来一旦改为周期刷新 `reset()` 即变悬空指针） | 改为 `std::shared_ptr<const HardwareInfo>` 存储并用 mutex 拷贝 `shared_ptr` 返回给调用方（或快照拷贝值），彻底消除锁外指针生命周期耦合 |

## 6. 文档与注释一致性（D）

| 编号 | 位置 | 漂移内容 | 处理 |
|---|---|---|---|
| D-1 | [src/core/temperature_client.h](../src/core/temperature_client.h#L22-L24) | 注释仍写 `so that the main UI never needs elevated privileges`（自 0.2.1 主程序已改为 `requireAdministrator`，仅 `wm_temp_probe` 等测试工具保持 `asInvoker`） | 更新类注释：说明主程序当前通常已提升，温度功能独立子进程是为隔离 LHM/.NET 崩溃面；非提升场景（如测试探针）才用 `elevate=true` 单独提权子进程 |
| D-2 | [docs/design.md](design.md#L172) 与 `docs/release.md` | `design.md` 版本与发布一节仍写“代码签名、安装包、自动更新和 CI 待后续实现”（CI 实际已存在）；`release.md` 写 `master` 分支；`README.md` 第 5 行截图标注为 0.3.6（已有说明属有意保留，无需改） | 把 `design.md` 该句改为“CI 已覆盖 MSVC 构建与测试（见 `.github/workflows/ci.yml`）；代码签名、安装包和自动更新待后续实现”；同步把 `release.md` 的 `master` 改为 `main` |
| D-3 | Git 仓库当前状态 | 本地默认分支为 `main`、**本地没有任何 tag**；`VERSION` 仍为已发布版本 `0.4.2`，但 HEAD 在 `0.4.2` 提交之后已有 3 个新提交，`CHANGELOG.md` 用 `[未发布]` 记录变更 | 开始实施 P0–P3 改动前，明确下一个版本号并把 `VERSION` 更新为目标版本（或预发布版本如 `0.5.0-rc.1`），避免用 `release.ps1 -AllowDirty` 生成与已发布 `0.4.2` 同版本号但内容不同的二进制；正式发布前先拉取/创建并核对 `v<VERSION>` tag |

## 7. 后台资源占用现状与浪费点（R1–R9）

### 7.1 当前资源占用口径

README 中的实测基线（托盘常驻平均 CPU `< 0.1%` 单逻辑核、工作集约 `11.6 MB`、私有字节约 `2.0 MB`）是在**关闭“在任务栏显示监控”**时测得的。

而当前代码的实际**默认配置**是：

- `TaskbarBarEnabled` 默认开启（[src/platform/settings.cpp](../src/platform/settings.cpp)）；
- `TaskbarMode` 默认为 `AllMetrics`（[src/core/app_settings.h](../src/core/app_settings.h)）。

由 [src/core/sampling_policy.cpp](../src/core/sampling_policy.cpp) 计算可得，默认状态下 `detailsActive = true`、`networkActive = true` **7×24 小时保持开启**，与“详情弹窗关闭后昂贵采集器都休眠”的直觉不符。因此后续资源优化必须以**默认配置（任务栏开启 + AllMetrics + 详情弹窗关闭）**作为主验收场景。

可选温度进程 `WindowsMonitor.SensorHost.exe` 的开销明显高于主程序（README 实测工作集约 `50.7 MB`、CPU 约 `1.25%` 单逻辑核）。温度监控默认关闭且按需开启的现有策略正确，应继续保持。

用户在不改代码情况下立即可用的最省配置：任务栏切到“仅网速”（关闭 GPU/每核 PDH 采样）或关闭“在任务栏显示监控”；不需要时关闭温度监控（可省约 50 MB 内存及独立进程开销）。

### 7.2 资源浪费点清单

| 编号 | 位置 | 现状 | 浪费原因与影响 |
|---|---|---|---|
| R1 | [src/core/details.cpp](../src/core/details.cpp) `ReadNvidiaTelemetry` / `Sample` | 只要 `detailsActive=true`（默认 AllMetrics 任务栏即满足），每秒 `LoadLibraryExW("nvml.dll")` → `GetProcAddress` 十余次 → `nvmlInit` → 查 PCI、频率×2、功耗、温度阈值 → `nvmlShutdown` → `FreeLibrary` | `graphicsClockMhz`、`memoryClockMhz`、`powerMilliwatts` **没有任何 UI 读取**（仅赋值）；`temperatureLimitC`（慢降阈值）是硬件常量，只在 `view_model.cpp` 使用。每秒 NVML 调用带来驱动会话反复创建/销毁，且功耗/频率轮询会干扰笔记本独显进入深度低功耗状态 |
| R2 | [src/core/details.cpp](../src/core/details.cpp) `ReadCoreSamples` / `Sample` | 任务栏 `AllMetrics` 或 `HardwareOnly` 模式下每秒查询 `\Processor Information(*)\% Processor Time`，做全部实例 `wstring` 分配、转小写、`wcstoul`、排序 | `snapshot.cores` 只在 `flyout_pages.cpp` 的 CPU 详情页使用，任务栏监控条只用 `snapshot.cpu`（总占用率）与 `snapshot.gpus`。详情弹窗关闭时逐核采样与解析完全无效 |
| R3 | [src/core/network.cpp](../src/core/network.cpp) `NetworkCollector::Sample` | 每秒对每张非回环非过滤网卡调用 2 次 `ReadInterfaceMetrics`（即 `GetIpInterfaceEntry`），并构造名称、描述、IPv4/IPv6 字符串列表与 `unordered_map` | 任务栏条只消费 `TaskbarNetworkRate`（物理网卡合计收发字节差），跃点与 IP 仅在详情弹窗展示。网卡较多（含 VPN/虚拟交换机）时每秒产生大量多余的系统调用与堆分配 |
| R4 | [src/core/sampler.cpp](../src/core/sampler.cpp) `Run` 非活跃分支 | 用户暂停或锁屏/睡眠时，固定 `WaitForSingleObject(stopEvent_, 250)` 每 250ms 醒来一次；`SetUserPaused` / `SetSessionSuspended` 也不触发 `wakeEvent_` | 暂停或锁屏一整夜线程仍每秒空醒 4 次；状态切换（暂停/恢复/锁屏）还需额外等待最长 250ms 或一个采样周期才被感知 |
| R5 | [src/ui/taskbar_bar.cpp](../src/ui/taskbar_bar.cpp) `LayoutAndPaint` / `PaintBar` | 每次快照（默认 1s）都执行 `EnumWindows` 枚举顶层窗口，逐任务栏调用 `SetWindowPos`（位置未变时带 `HWND_TOP` 置顶）并强制 `InvalidateRect` + `UpdateWindow` | 数值未变化、暂停冻结、被全屏应用或自动隐藏任务栏遮挡时仍全量重绘，并向任务栏发送 z-order/窗口位置消息打扰 Explorer |
| R6 | [src/ui/ui_paint.cpp](../src/ui/ui_paint.cpp) `GdiTextPass` / `FlushGdiMaskTextPass` | 1. `HFONT` 缓存挂在单次 Pass 上，画完即全部 `DeleteObject`；2. 遮罩路径对每一个文字串都执行全幅 `PatBlt(..., BLACKNESS)`；3. 离屏 `HDC`/`HBITMAP` 每次绘制新建销毁 | 任务栏每屏每秒重复 `CreateFontW`/`DeleteObject` 十余次（触发字体引擎缓存开销）；306×44 的位图被擦除约十余次，但随后只读取单串包围盒内的像素 |
| R7 | [src/core/history.cpp](../src/core/history.cpp) `TaskbarWave` | 14 个桶各自从头遍历整个样本队列（约 61s 窗口内全部样本） | 单样本计算本身很小，但可一次遍历分桶完成（`O(N)` 替代 `O(14N)`），属于顺手消除的无谓 CPU 指令 |
| R8 | [src/app/app.cpp](../src/app/app.cpp) `OnSnapshot` / `RefreshThemeFromSystem` + [src/ui/tray_icon.cpp](../src/ui/tray_icon.cpp) `SetTip` | 每次采样快照到达都读 `HKCU` 主题注册表（`RegGetValueW`），并调用 `Shell_NotifyIconW(NIM_MODIFY, NIF_TIP\|NIF_SHOWTIP)` | 主题变化已有 `WM_SETTINGCHANGE` 消息通道，无需每秒轮询注册表；提示文本未变时每秒发一次 `NIM_MODIFY` 会跨进程唤醒 Explorer |
| R9 | [src/core/details.cpp](../src/core/details.cpp) `ReadGpuSamples` / `ReadCounterArray` | 每秒新建 PDH 原始字节缓冲、`RawCounterItem`（含 `wstring`）vector，并用引擎实例字符串 `std::wstring(keyStart)` 作为 `unordered_map` key 做引擎聚合 | 每秒产生数百次短生命周期字符串堆分配。改为解析一次 LUID/引擎索引后拼 `uint64_t` 整数 key、复用字节缓冲，可消除大部分瞬时分配毛刺 |

### 7.3 已排查排除的疑点（避免重复调查）

- **waitable timer 忙等**：`Sampler::Run` 用 `CreateWaitableTimerExW(..., 0, TIMER_ALL_ACCESS)` 创建的是手动重置定时器，曾怀疑未调用 `ResetWaitableTimer` 会导致定时器持续 signaled 从而死循环。已在 Windows 上用 P/Invoke 按相同参数（相对 due time + period=1000ms + tolerance=50ms）实测重新武装后的等待耗时稳定约 `1010 ms`，**确认 `SetWaitableTimerEx` 重新设置会复位信号状态，不存在忙轮询 bug**。
- **模型层内存线性增长**：`SampleHistory` 保留窗口为 `61s` 且有 `8192` 条硬上限，`Prune()` 正常裁剪，无随运行时长线性增长的队列。
- **GDI 常规路径泄漏**：`Flyout::Paint` 的 `HBITMAP`/`HDC` 正常路径配对释放，`FlushGdiTextPass` 会恢复对象、恢复 DC 并删除本 Pass 创建的字体，`TrayIcon::SetIcon` 在替换成功后销毁旧图标。常规运行未见线性句柄泄漏，风险主要在异常/非配对路径（见 S4）。

## 8. 长跑稳定性隐患清单（S1–S5）

| 编号 | 位置 | 风险 | 后果 |
|---|---|---|---|
| S1 | [src/core/sampler.cpp](../src/core/sampler.cpp) `Sampler::Run`；[src/core/hardware_info.cpp](../src/core/hardware_info.cpp) `Start` 的 detached lambda；[src/core/temperature_client.cpp](../src/core/temperature_client.cpp) `ReaderLoop` | **三个后台线程入口均无顶层 `try/catch` 兜底**。`TakeSample`、`CollectHardwareInfo`（WMI 字符串解析）、`ProcessLine`（文本切分与宽字符转换）都可能因分配失败（`std::bad_alloc`）或其他 `std::exception` 抛出。`hardware_info.cpp` 现有的 `try` 只包住 `std::thread` 构造，包不住线程函数体。另外 `Sampler::Start` / `TemperatureClient::Start` 创建 `std::thread` 抛 `std::system_error` 也未捕获 | 按 C++ 语义，异常逃逸出 `std::thread` 函数体会直接调用 `std::terminate`，**整个主进程瞬间退出**，无任何提示 |
| S2 | [src/core/temperature_client.cpp](../src/core/temperature_client.cpp) `ReaderLoop` vs `Stop` | `pipe_` 句柄在工作线程（连接取消、连接失败、读取结束时 3 处）自行 `CloseHandle` 并置空，UI 线程 `Stop()` 在 `join()` 后也对同一裸指针判空 `CloseHandle`，无锁也非原子 | 反复开关温度监控或辅助进程意外退出时存在数据竞争；一旦句柄值被 OS 复用，可能误关无关句柄 |
| S3 | [src/app/app.cpp](../src/app/app.cpp) 退出路径与 `ShowContextMenu` | 1. 退出时 `sampler_->Stop()` / `temperature_->Stop()` 在 UI 线程同步 `join()`，若采样线程卡在 GPU 驱动重置（TDR）或驱动调用里，UI 一起卡死；2. `ShowContextMenu` 每次打开都同步调 `IsAutostartEnabled()` 连 Task Scheduler COM 服务，`SetAutostartEnabled` 也在 UI 线程同步执行 | 表现为右键菜单卡顿数秒、退出时窗口“无响应”，虽非直接崩溃但用户体验等同于挂死 |
| S4 | [src/ui/ui_paint.cpp](../src/ui/ui_paint.cpp) 全局 `g_gdiText` 与手工 Begin/Flush 配对 | `BeginGdiMaskTextPass` 内误调 `FlushGdiTextPass()`（前者不 `SaveDC` 且不 `DeleteDC` pass->dc）。非 RAII 全局裸指针在提前 return 或异常时不会自动清理 | 维护时一旦混用 Begin/Flush 会漏 `HDC` 或误 `DeleteDC` 借来的 DC，长跑累积 GDI 句柄直至触顶（默认每进程 10000 句柄上限会导致绘制异常/崩溃） |
| S5 | [src/app/main.cpp](../src/app/main.cpp) / `App::Run` | 未安装 `SetUnhandledExceptionFilter` 或 WER 本地转储配置 | 长跑数周后若偶发闪退，没有任何 dump 或日志现场可查，无法闭环修复根因 |

## 9. 统一分批实施方案（P0–P3）

编号引用前文的 SEC / CI / LIC / C / D / R / S 表；每批独立成组改动、独立提交。

### 批次 P0：安全、稳定性底线与文档口径修正

目标：先消除提权漏洞、进程闪退隐患与 CI 分支失效，不改变正常界面显示与采样频率。

1. **安全收敛（SEC-1 ~ SEC-4，SEC-5 短期部分）**
   - SEC-1：`runtime` 根目录及哈希子目录创建/复用时应用并校验“仅 SYSTEM/Administrators 可写”的 ACL。
   - SEC-2：任务 SDDL 用户权限收敛为读/执行；`UserId` 改用 `CurrentUserSidString()`；任务命名或匹配逻辑带用户 SID 归属校验，`IsAutostartEnabled` 同时核对 `Principal.UserId`。
   - SEC-3：字体缓存文件复用改为全字节比对；字体目录同步收紧 ACL。
   - SEC-4：管道加 `PIPE_REJECT_REMOTE_CLIENTS`；保留 `hProcess` 并核对 `GetNamedPipeClientProcessId`；`strtod` 增加 `isfinite` 与完整消费检查；单行缓冲加 16 KB 上限。
   - SEC-5 短期：隐藏窗口注册 `ChangeWindowMessageFilterEx(window_, kShowMessage, MSGFLT_ALLOW, ...)`，同时完成 C-3（`GetMessageW` 区分 `-1`）。
2. **稳定性兜底（S1、S2、S4、S5）**
   - **线程异常兜底（S1）**：`Sampler::Run` 循环内对 `TakeSample` 加 `try/catch(...)`（捕获后保持 `needReset = true` 以重建差值基准，防止恢复首帧尖峰）；`HardwareInventory` 的 detached lambda 函数体内部包 `try/catch(...)`；`ReaderLoop` 最外层包 `try/catch(...)` 并在异常退出前清理连接状态；`std::thread` 构造处捕获 `std::system_error` 并清理资源返回失败。
   - **管道句柄单点所有权（S2）**：`pipe_` 只在 `Stop()` 的 `thread_.join()` 之后关闭并置空，`ReaderLoop` 所有退出分支不再触碰 `pipe_` 关闭操作（依靠 `stopEvent_` + `CancelIoEx` 唤醒取消）。
   - **文字 Pass 改 RAII（S4）**：合并或统一 Pass 清理函数（内部按 `isMask` 区分 `RestoreDC` / `DeleteDC`），消除 `BeginGdiMaskTextPass` 错调 `FlushGdiTextPass` 的路径，禁止非配对裸指针泄漏。
   - **轻量崩溃转储（S5）**：`WinMain` 注册 `SetUnhandledExceptionFilter`，异常退出时用 `MiniDumpWriteDump` 向 `%LOCALAPPDATA%\WindowsMonitor\crash\` 写入 `.dmp`（仅保留最新 3 个，不弹阻塞弹窗）。
3. **一行级顺手修复与 CI 入口（CI-1、C-1、D-1、D-2 部分）**
   - `ci.yml` push 分支 `master` → `main`，`release.md` / `design.md` 同步修正 CI 与分支描述。
   - `flyout.cpp` 把 `graphics` 绘图段包进内层作用域并在末尾 `Flush()`（C-1）。
   - 更新 `temperature_client.h` 过时注释与 `taskbar_bar.cpp` 的 `Win32-Handoff.md` 死引用（D-1、C-2 注释部分）。

### 批次 P1：无体验变化的采样精简（最大资源收益）

1. **消除每秒 NVML 抖动（R1）**
   - 把 `nvmlDeviceGetTemperatureThreshold(NVML_TEMPERATURE_THRESHOLD_SLOWDOWN)` 移到 `EnumerateAdapters()` 已有的 `nvidiaInfo` 查询块中（该处已经加载 nvml.dll 并 `nvmlInit` 成功），直接写入 `sample.temperatureLimitC`。
   - 删除每秒 `Sample()` 中对 `ReadNvidiaTelemetry` 的调用（频率/功耗无 UI 消费，直接删除死字段或仅在后续 GPU 详情页需要时再按可见性开启）。
   - **验收**：稳态运行 10 秒，主程序模块列表中不常驻 `nvml.dll`；NVIDIA 独显温度上限与余量颜色与改动前一致。
2. **采样计划拆出 `perCoreActive`（R2）**
   - `SamplingPlan` 增加 `perCoreActive` 字段（仅详情弹窗打开需要展示逐核信息时为 `true`；GPU 占用/显存仍由现有 `detailsActive` 控制）。
   - `DetailsCollector::Sample` 支持只采 GPU 不采每核：当 `!perCoreActive` 时跳过 `ReadCoreSamples()`，不枚举 `\Processor Information(*)`。`snapshot.detailsSampled` 语义保持与 GPU 有效状态一致，避免界面误显示“不可用”。
   - **验收**：任务栏 AllMetrics 且弹窗关闭时，PDH 不枚举每核实例；打开弹窗 CPU 详情后逐核网格正常显示。
3. **任务栏轻量网速路径（R3）**
   - `NetworkCollector::Sample` 区分轻量/全量模式：弹窗隐藏（轻量模式）时跳过 `ReadInterfaceMetrics` 与地址字符串构造，只保留计算物理网卡合计与主网卡速率必需的 LUID、连接状态、`HardwareInterface` 和收发字节差；IP/跃点元数据沿用上次缓存（弹窗打开立即切回全量刷新）。
   - **验收**：修改接口跃点后切回轻量采样，界面不会把缓存旧值当作新写入结果；任务栏物理网卡合计速率与改动前一致。

### 批次 P2：唤醒、重绘与分配精简（进一步压平 CPU 曲线）

1. **暂停/锁屏真正休眠（R4）**
   - `SetUserPaused` 与 `SetSessionSuspended` 在值变化时调用 `SetEvent(wakeEvent_)`。
   - `Sampler::Run` 非活跃分支改为对 `{stopEvent_, wakeEvent_}` 执行 `WaitForMultipleObjects(..., INFINITE)`；唤醒恢复首帧保持 `needReset = true` 重建基准。
   - **验收**：暂停状态下采样循环 0 次执行；点击“继续刷新”后立即恢复采样且无速率尖峰。
2. **任务栏绘制去抖与缓存复用（R5、R6、R7）**
   - 位置/尺寸/DPI 未变化时不调用 `SetWindowPos`（去掉每秒无意义的 `HWND_TOP` 置顶）；为每个 `Bar` 记录上一帧显示标量与字符串，未变化时跳过重绘；任务栏被全屏应用或自动隐藏遮挡时跳过绘制。
   - `HFONT` 改为进程级缓存（退出时统一 `DeleteObject`），不再每帧创建/销毁十余次。
   - 遮罩文字路径把 `PatBlt` 清屏范围缩小到当前文字包围盒（与现有 `left..right, top..bottom` 相同的 `±2~4px` 余量），离屏 `memoryDc`/DIB 按尺寸复用。
   - `TaskbarWave` 改为单次遍历样本并按时间戳直接落入对应 bucket。
3. **托盘与主题去抖、PDH 整数聚合（R8、R9）**
   - `TrayIcon::SetTip` 增加 `if (tip == tip_) return true;`。
   - `App::OnSnapshot` 移除每秒一次的 `RefreshThemeFromSystem(false)`，主题更新只由 `WM_SETTINGCHANGE` 与初始化触发（如需防漏消息可每 60 秒兜底一次）。
   - `ReadGpuSamples` 引擎 key 改为解析后拼 `uint64_t` 整数 key；`ReadCounterArray` 复用成员缓冲与 vector 容量。

### 批次 P3：CI/发布加固、合规内嵌、生命周期与 UI 解阻塞

1. **CI 与发布工具链闭环（CI-2、CI-3、CI-4）**
   - CI 增加 GCC/Ninja 发布同构构建矩阵（w64devkit 版本与下载 SHA-256 固定）与 `release.ps1 -AllowDirty` 冒烟步骤；`actions/checkout` 固定 commit SHA。
   - 落地 Release 编译加固参数（先验证 w64devkit 的栈保护选项不会引入非 System32 运行时 DLL 依赖）。
   - `release.ps1` 改为提取 RT_MANIFEST XML 精确校验 `requireAdministrator`。
2. **许可声明随单文件内嵌（LIC-1）**
   - 将第三方许可清单与全文编译为资源文本并在“关于”中展示；`third_party` README 补充 vendored DLL 的 SHA-256 记录。
3. **辅助进程生命周期与架构细节（C-4、C-5、C-6）**
   - 子进程绑定 Job Object（`KILL_ON_JOB_CLOSE`）+ 节流有限次自动重连（如 5s 后重试 1 次、连续失败 3 次停止）。
   - `SensorHost.cs` 失败原因可观测化 + `Stopwatch` 校正 1s 周期，改后用 `csc.exe /warn:4` 验证零告警。
   - `HardwareInventory` 改用 `shared_ptr<const HardwareInfo>` 快照共享，消除锁外裸指针契约。
4. **UI 线程解阻塞（S3 及 C-2 样式刷新）**
   - 开机启动状态缓存：启动后后台异步查询一次 `IsAutostartEnabled()`，右键菜单直接用缓存勾选，切换时乐观更新并在后台执行 `SetAutostartEnabled`，失败回滚并提示。
   - `taskbar_bar.cpp` 修改 `GWL_STYLE` 后补 `SWP_FRAMECHANGED` 刷新。
   - 退出时 `sampler_->Stop()` 在移除每秒 NVML 调用后耗时已足够短，不引入危险的 `TerminateThread`。
5. **版本号口径（D-3）**
   - 发布前统一 bump `VERSION`（含预发布后缀规则遵循 `docs/release.md`），更新 `CHANGELOG.md` 从 `[未发布]` 迁移到正式版本段。

## 10. 验收指标与测量方法

### 10.1 安全与稳定性回归判据

- **权限校验**：用普通权限（非提升）进程尝试向 `%LOCALAPPDATA%\WindowsMonitor\runtime` 及字体缓存目录写入/覆盖文件应返回拒绝访问；尝试修改任务 `\WindowsMonitor*` 的 Action 应被拒绝；正常“开机启动”勾选/取消仍成功。
- **异常不崩进程**：在调试构建中人为在 `TakeSample` / `CollectHardwareInfo` / `ProcessLine` 注入一次 `throw std::bad_alloc()`，确认进程不退出、状态正确恢复或显示不可用；强杀 `WindowsMonitor.SensorHost.exe` 后，主进程按策略有限重连且不残留孤儿进程。
- **并发压力**：循环执行温度监控开/关 50 次（含快速点击与启动后立刻关闭），无句柄异常、无死锁退出。

### 10.2 补充“默认任务栏开启”资源基准表

现有 README 只测了“托盘常驻（关闭任务栏监控）”。完成 P1–P2 后，需在同一台机器（README 中的 i9-13900HX 环境）补测以下场景并更新 README“资源实测”表：

| 场景 | 记录指标 | 建议目标 |
|---|---|---|
| 默认配置（任务栏 AllMetrics 开启，弹窗关闭，温度关闭） | 20~60s 平均 CPU（单逻辑核归一化）、整机 CPU%、工作集、私有字节、句柄、GDI 对象 | 平均 CPU 显著低于优化前同场景实测值（以同机前后对照实测记录，不预设未测数值）；私有字节 `< 20 MB`；稳态磁盘写入 `0 B/s` |
| 任务栏“仅网速”模式 | 同上 | 接近原“关闭任务栏监控”基线（`< 0.2%` 单逻辑核） |
| 手动暂停刷新 60s（含锁屏 60s） | 唤醒次数、采样循环执行次数 | 采样循环 0 次执行（除恢复首帧外） |

### 10.3 24 小时 soak test 规程

利用主程序已采集的 `self.privateBytes`、`self.gdiObjects`、`self.userObjects`（`GetGuiResources`）以及性能监视器的句柄数，每小时采样记录一次：

- **通过判据**：24 小时运行后，句柄数、GDI 对象、USER 对象回到初始平台期（例如 GDI 对象波动 `< 50` 且不持续爬升），私有字节平台期涨幅 `< 5 MB`。
- **扰动脚本（在 24h 内穿插执行）**：
  1. 温度监控开/关循环 20 次（夹杂立即开关，考验管道 `Stop()` 与 UAC 取消分支）。
  2. 开关任务栏监控、切换三种任务栏模式循环 20 次；打开/关闭详情弹窗并滚动网络详情页。
  3. 切换深色/浅色主题 20 次，修改刷新间隔与曲线窗口 10 次。
  4. 睡眠/唤醒至少 2 次、锁屏/解锁至少 2 次，重启一次 Explorer 验证托盘与任务栏恢复。
  5. 禁用再启用一张物理网卡 5 次（测试网络基准重建与 LUID 变化）。
- **崩溃转储验证**：模拟一次未处理 SEH 异常，确认 `%LOCALAPPDATA%\WindowsMonitor\crash\` 生成可加载的 `.dmp` 且旧 dump 数量受控不堆积。
- **当前进展**：已新增 `tools/soak/SoakHarness.cs` 与 `tools/soak/report.ps1`，并用 0.6.0 发布包完成 12 小时非提权高负载浸泡测试（PASS：0 失败/0 警告/0 崩溃，私有字节前后段中位数 +0.88 MB、句柄 +3、GDI/USER 无增长，详见 README）；24 小时完整规程（管理员路径、真实睡眠/锁屏、网卡禁用与 20 次开关循环）仍待执行。

### 10.4 快速观测手段

用性能监视器（`perfmon.msc`）添加计数器 `Process(WindowsMonitor)` 下的 `% Processor Time`（除以逻辑核数归一化）、`Private Bytes`、`Handle Count`；GDI/User 对象可用 PowerShell P/Invoke `GetGuiResources` 定期读取，或借助程序自身的 `self.gdiObjects` / `self.userObjects` 采样字段。

## 11. 建议落地顺序与回归要求

1. **先合 P0**（SEC 安全收敛 + S1/S2/S4/S5 稳定性 + CI 分支修正与顺手修复），跑通 `ctest`、上述权限拒绝测试与 24h soak 的前半段扰动项。
2. **再合 P1**（NVML 精简 + 每核采样剥离 + 轻量网速），实测更新 README“默认配置”基线，确认温度上限分档、GPU 占用率、每核详情与网速合计无回归。
3. **随后 P2、P3**，重点回归任务栏分层透明绘制（`ULW_ALPHA`）、ClearType 字形覆盖合成（缩小 `PatBlt` 后边缘无残影）、托盘 tooltip 更新及时性及 `release.ps1` 完整发布冒烟。
4. 全部属于行为/安全改动的条目合入后，按 `docs/release.md` 规则更新 `VERSION` 与 `CHANGELOG.md`，不要把修复悄悄混进已发布的 `0.4.2`。
5. 提交遵循 Conventional Commits，示例：
   - `fix(security): 收紧温度载荷与字体缓存目录权限并改用任务只读 ACL`
   - `fix(core): 为采集与管道线程增加异常兜底并统一管道句柄所有权`
   - `fix(ci): 将触发分支修正为 main 并补充 GCC 发布工具链矩阵`
   - `perf(temp): 消除每秒 NVML 加载与无效遥测轮询`
