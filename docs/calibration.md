# WindowsMonitor 数据校准报告

日期：2026-12-19。适用范围：本报告“环境”一节列出的这一台机器。

本轮校准补上了三块一直缺的东西：

1. 一个可重复的校准工具 `wm_calibrate`（`tools/calibration/calibrate.cpp`）和配套的离线分析 /
   流量生成 / NVML 采样脚本（`tools/calibration/`）。工具驱动的是**生产代码里的同一个
   `wm::Sampler`**，不是另写一套采集逻辑。
2. 对 CPU（总占用、每核）、物理内存、网速（上传 + 下载）和 GPU（占用、显存）的受控
   对照实验。原始数据在 [`data/calibration/`](../data/calibration/)。
3. 校准中发现并修掉的问题（见“发现与改动”）：最实质的是**任务栏“合计网速”在 VPN /
   虚拟网卡存在时会重复计数**。

> 这里的“校准”更准确地说是**验证（validation）**：数值来自 OS 计数器，没有可调增益。
> 只有发现系统性偏差时才改算法。本轮的结论是 CPU / 内存 / 网速的换算公式与预期一致，
> 没有需要修正的增益；需要修的是“合计”的取数口径和构建脚本。

## 结论摘要

| 指标 | 判据 | 结果 |
|---|---|---|
| CPU 总占用 | 预期增量 ≥ 3pp 时 \|误差\| ≤ 1pp | 3 轮有效实验：平均绝对误差 0.52–0.63pp，最大 0.77–0.99pp |
| CPU 每核映射 | 绑定的核是 argmax | 两轮扫描 65/65、64/64 样本正确，钉住核均值 100% |
| 物理内存 | \|“已用”阶跃 − 分配量\| ≤ max(32 MiB, 0.5%) | 512→512.3、1024→1024.1、2048→2045.8 MiB；commit 同步；释放后回落 |
| 网速 下载 | 监控/生成器 payload 比值 1.00–1.08 | 20/80/200 Mbps → 1.034 / 1.064 / 1.045（含协议头） |
| 网速 上传 | 同上 | 5/15 Mbps → 1.020 / 1.009 |
| GPU 占用（满载） | 与 NVML 交叉对照 | PDH 92.0% vs NVML 92.2%（差 0.2pp） |
| GPU 显存 256 MiB | 增量与分配量一致 | Dedicated +256.0 MiB，NVML memory.used 也 +256.0 MiB |

结论：**CPU / 内存 / 网速的换算正确，误差量级由系统背景负载决定（约 ±1pp）**；网速的
约 +3–6% 是链路层/传输层头部的口径差，不是误差；GPU 占用只做 NVML 交叉对照（两者的
“利用率”定义不同），显存增量对得上。

## 环境

- OS：Windows 11，build 26100（注册表 ProductName 为 `Windows 10 Pro for Workstations`）。
- CPU：13th Gen Intel Core i9-13900HX，32 个逻辑处理器，1 个 processor group。
- 内存：63.75 GiB。
- GPU：Intel UHD Graphics + NVIDIA GeForce RTX 4060 Laptop GPU（7957 MiB dedicated）；
  通过 NVML（`nvml.dll`）独立对照。
- 网卡：Realtek PCIe GbE（已连接，局域网 IPv4 已脱敏，1 GbE）；WLAN 断开；另有 `tun0` 隧道
  和两个 Hyper-V `vEthernet` 虚拟适配器。
- 工具链：w64devkit GCC 16.2 + CMake + MinGW Makefiles。构建命令见 README。
- 测量期间 `wm_calibrate` 默认不调用 `timeBeginPeriod`（见“发现与改动”第 4 条）。

## 方法

### 时间对齐

`wm::Snapshot` 新增两个只给诊断用的字段（界面不读）：

- `sequence`：每次采样的单调序号，校准工具用它识别新样本；
- `qpc`：采样时 `QueryPerformanceCounter` 的原始值（本机 10 MHz）。

`wm_calibrate` 的每个样本是一个 JSON 对象（`type: sample`），另写 `phase` 事件
（`startQpc` / `endQpc`）和 `meta`。一个样本的 CPU / 内存 / 网速数值描述的是**上一个
样本到它自身之间的区间**，所以分析时只把**整个区间都落在某个 phase 内**的样本算给该
phase（`analyze.py: phase_intervals()`）。跨 phase 边界的样本一律丢弃。

内存是“水平值”不是区间平均，所以内存用**phase 起点之后的第一个样本**（其区间可能跨
边界，但分配已经完成）——两种量分开处理。

### 受控负载与预期值

预期值都来自对受控负载本身的独立测量，而不是标称值：

- **CPU**：`N` 个线程用 `SetThreadGroupAffinity` 钉在指定的逻辑核上，按占空比
  （100 / 50 / 25%，周期 100 ms）忙等。预期总占用增量 =
  Σ(工作线程 `GetThreadTimes` 的 CPU 时间) / wall × 100 / 逻辑核数。
  线程实际用了多少 CPU 就按多少算，所以 Sleep 精度、占空比误差不会污染预期。
- **内存**：`VirtualAlloc(MEM_COMMIT)` 后对**每 4 KiB 页写一个字节**，预期
  `used` 的阶跃 = 分配字节数。
- **网速**：`tools/calibration/net_traffic.py` 用令牌桶限速，按 QPC 记录累计 payload
  字节的桶（约 50 ms 一个）。分析时在样本区间端点线性插值出 payload 速率。下载走
  `repo.huaweicloud.com/ubuntu/ls-lR.gz`（HTTP Range，文件结束自动重连），上传走
  `https://speed.cloudflare.com/__up`。**生成器报的是应用层 payload，适配器计数器
  还包含 TCP/IP + 链路层帧头**，这部分按“口径差”单独解释（见网速一节）。
- **GPU**：D3D11 compute shader（512 组 × 256 线程，循环 4096 次）连续 dispatch；
  `nvml_sampler.py` 每 0.25 s 采一次 NVML `utilization.gpu` / `memory.used` /
  temperature 作独立对照。显存用 256 MiB structured buffer 分配并 `ClearUnorderedAccessViewUint`。

### 判据

跑数据前定的容差：

- CPU 总占用：预期增量 ≥ 3pp 的档位，误差 ≤ 1.0pp；
- 每核：绑定核为 argmax 的样本比例 ≥ 90%（实际 100%）；
- 内存：阶跃误差 ≤ max(32 MiB, 分配量 × 0.5%)；
- 网速：监控 / 生成器 payload 的平均比值落在 1.00–1.08（预期协议头开销 3–6%）；
- GPU：满载时 PDH 聚合 util 与 NVML 差 ≤ 10pp（实际 0.2pp）。

## CPU

### 总占用（run 1 明细）

`wm_calibrate cpu --baseline 8 --seconds 10 --sweep 3`；基线 = 两段空闲 phase 的均值
2.819%（前 3.086%、后 2.513%；空闲样本标准差 1.16pp）。

| phase | n | 监控均值 % | 预期增量 pp | 实测增量 pp | 误差 pp | 相对 |
|---|---:|---:|---:|---:|---:|---:|
| cpu-8x100 | 9 | 28.680 | 24.939 | 25.862 | +0.923 | +3.7% |
| cpu-8x50 | 9 | 14.900 | 12.539 | 12.081 | −0.458 | −3.6% |
| cpu-8x25 | 9 | 8.768 | 6.174 | 5.949 | −0.225 | −3.6% |
| cpu-1x100 | 9 | 5.216 | 2.842 | 2.397 | −0.445 | −15.6% |
| cpu-1x50 | 9 | 4.104 | 1.484 | 1.285 | −0.199 | −13.4% |
| cpu-1x25 | 9 | 2.730 | 0.717 | −0.089 | −0.806 | −112% |
| cpu-1core-50（核 0，50%） | 5 | 3.322 | 1.455 | 0.504 | −0.951 | −65% |

预期增量 ≥ 3pp 的档位：平均绝对误差 0.535pp，最大 0.923pp。

### 重复性

另外两轮独立实验（run 2：基线 12s 档位 20s；run 3：同 run 1 的档位但**不调用**
`timeBeginPeriod`，基线 4.785%）。误差（pp）：

| 档位 | run 1 | run 2 | run 3 |
|---|---:|---:|---:|
| 8x100 | +0.92 | +0.86 | +0.04 |
| 8x50 | −0.46 | +0.39 | −0.77 |
| 8x25 | −0.23 | −0.63 | −0.75 |
| 1x100 | −0.45 | −0.55 | −0.35 |
| 1x50 | −0.20 | −0.66 | +0.24 |
| 1x25 | −0.81 | −0.82 | −0.14 |
| 1core-50 | −0.95 | −1.04 | +0.03 |

- run 2 的预期增量 >= 3pp 档位：平均绝对误差 0.627pp，最大 0.859pp；
- run 3：平均绝对误差 0.517pp，最大 0.768pp；基线本身漂到了 4.785%。

三轮都只有“背景漂移”量级的误差（秒级样本标准差 1.2–1.5pp；同一台机器不同时间
的空闲读数在 2.4–4.9% 之间变化）。**没有发现与负载大小成比例的系统性偏差**：
run 3 的 8x100 误差只有 +0.04pp，run 1 却是 +0.92pp，方向并不固定。

**一次被背景污染、已排除的实验（run 4）**：`1x100` 读数 8.0%（基线 2.7%），
比预期高 +2.37pp。查 per-core 数据发现当时多个非绑核在 20–30%（正常背景只有 1–5%）。
这不是测量错误，而是机器上真的出现了外部负载；这组数据不计入准确度统计（扫核结果
64/64 仍正确，单独列出）。

### 每核

对 32 个逻辑核逐一“单线程钉住 + 100% 忙等”~3s：

- run 1：**65/65 个样本的 argmax 正好是所钉的核**；钉住核均值 100.0%，其它核均值 4.3%；
  线程自身 CPU 时间折算的每核份额平均 96.2%（差值是 PDH 读的是**该核总利用率**，
  包含背景；P/E 核频率/背景不同）。
- run 4（扫描部分）：**64/64 个样本正确**，钉住核 100.0%，其它 4.1%。
- 50% 占空比钉在核 0：核 0 读数 57.3%（线程自身 46.6%），同样是因为核 0 当时还有
  约 10% 的其它负载——这是 per-core 利用率的口径，不是误差。

即：PDH 实例名 `group,index` 按 (group,index) 排序得到的顺序与 Windows 逻辑处理器
编号（0..31）一致，大小核混排也没有错位。

**观察**：把 32 个 per-core 读数相加再 /32，比 `GetSystemTimes` 的总占用高
0.7–2.5pp（随 phase 不同）。也就是 Windows 的 per-core PDH 计数本身与总占用不是
严格按位相加的关系。界面只用各核显示、不用它求和得到总占用，所以这是 OS 计数器
的口径特征，不需要改代码。

## 内存

`wm_calibrate memory --sizes 512,1024,2048 --hold 8 --baseline 6`。

| phase | n | 分配 MiB | “已用”首样本阶跃 MiB | 误差 MiB | hold 均值阶跃 MiB | commit 阶跃 MiB |
|---|---:|---:|---:|---:|---:|---:|
| mem-512MiB | 7 | 512 | 512.3 | +0.3 | 477.6 | 512.1 |
| mem-1024MiB | 7 | 1024 | 1024.1 | +0.1 | 1024.7 | 1025.6 |
| mem-2048MiB | 7 | 2048 | 2045.8 | −2.2 | 2047.1 | 2046.5 |

- 释放后 “已用” 回到基线附近（freed 首样本相对 hold 均值回落 629 / 1031 / 2056 MiB，
  其中含同量的背景漂移）。
- **整轮系统“已用”背景漂移 −160.5 MiB**（idle 均值 16334.3 → 16173.8），所以看
  “首样本阶跃”最准；hold 均值会被漂移拉偏（512 那一行的 477.6 就是例子）。
- 同时 `used == total − available` 在所有样本上严格成立；`percent = used/total*100`
  也一致；`commitTotal` 同步上涨（说明 `GlobalMemoryStatusEx` 读数和
  `GetPerformanceInfo` 的提交内存都按分配量变化）。

**结论**：512–2048 MiB 范围内，“已用”对分配量的响应误差 ≤ 2.2 MiB（≤0.11%），
远小于 32 MiB 的判据。内存读数不含“缓存可回收”那部分误差，口径与
`total − available` 一致。

## 网速

`wm_calibrate record --seconds 140 --details 0 --network 1` 连续记录，期间依次施加
限速流量（每次之间 4 s 空闲）。生成器与监控用同一个 QPC 对齐。下载比较以太网的
`rx`，上传比较 `tx`（硬件网卡之和）。

| 流量 | n | 生成器 payload | 监控 | 比值 | 逐样本比值 min..max | 旧的“全部网卡求和” |
|---|---:|---:|---:|---:|---|---:|
| 下载 20 Mbps × 15 s | 14 | 20.00 Mbps | 20.69 Mbps | **1.034** | 0.867..1.317 | 20.75 Mbps |
| 下载 80 Mbps × 12 s | 11 | 80.00 Mbps | 85.12 Mbps | **1.064** | 0.882..1.273 | 85.30 Mbps |
| 下载 200 Mbps × 10 s | 9 | 200.00 Mbps | 209.08 Mbps | **1.045** | 0.835..1.134 | 209.37 Mbps |
| 上传 5 Mbps × 12 s | 12 | 4.96 Mbps | 5.06 Mbps | **1.020** | 0.313..1.717 | 5.09 Mbps |
| 上传 15 Mbps × 12 s | 11 | 15.26 Mbps | 15.39 Mbps | **1.009** | 0.967..1.094 | 15.43 Mbps |

（上传那两行的“生成器 payload”是实际发完的速率：Cloudflare 端比目标慢，实际 4.46 /
14.73 Mbps——分析用的是实际字节而不是标称值。逐样本比值在流量首尾的边界样本上会
失真，上表的平均值是时间加权的。）

### 约 +3–6% 是协议头，不是误差

监控显示的是**适配器计数器**（`GetIfTable2` 的 InOctets/OutOctets），其中包含
TCP/IP 头和链路层帧；生成器报的是应用层 payload。以 1500 MTU 粗算，40 字节
TCP/IP + 14 字节以太网头 + TCP 选项 ≈ 3.7–4.5%。实测下载三次 1.034 / 1.064 / 1.045，
上传 1.009–1.020（上传的 ACK 在 rx 方向、上传包也更小，所以比值不同）。这是**口径
定义**，不是测量误差：如果要的是“文件下载速度”，应当预期它比网卡速率低这几个百分点。

### 重要发现：这块 Realtek 网卡的计数器是“批量刷新”的

单看每秒样本，下载 20 Mbps 时以太网 rx 在 **2.17 ↔ 3.27 MB/s 之间交替**（±30%），
但生成器的 50 ms 桶非常平稳（2.50 MB/s）。为确认原因，做了 10 Hz 的 `GetIfTable2`
高频读取（`hf-ifstats.jsonl` + 同时 20 Mbps 下载）：

- 173 个 50 ms 间隔里 **88 个增量为 0**；
- 累计计数大约每 0.4 s 一次性跳 **~1.09 MB**（约 2.5 MB/s × 0.4 s）；
- 1 Hz 采样时窗口里有时拿到 2 个块（2.17 MB/s）、有时 3 个块（3.27 MB/s）。

所以这是**网卡/驱动的统计更新粒度**，不是采样的时间或算术错误。几秒以上的窗口
平均后就收敛到真实值（上表）。对用户的含义：任务栏的瞬时网速在这台机器上会有
±30% 的跳动，**不要拿单个 1 秒样本做精度判断**；需要更稳可以看 2–3 秒的平均。
本轮没有改显示逻辑（原始 1 秒速率本身没错），只在报告里记下这个限制。

### 合计口径：VPN/虚拟网卡与物理网卡重复计数（已修）

原实现把**所有** `connected && ratesValid` 的网卡相加。空闲时段的数据：
以太网 rx 均值 52.5 KB/s，`tun0` 均值 43.7 KB/s（约为以太网的 83%）；140 个样本里
134 个的“全部网卡求和 − 硬件网卡求和” > 1 KB/s，均值 51 KB/s。`tun0` 的隧道内层
流量和把它封装后送出去的以太网流量同时被两个适配器计数 → 旧的“合计”约 96 KB/s，
是实际线路速率的 **1.83 倍**。

修复（`AggregateNetworkRates`）：合计优先只加 `connected && ratesValid && hardware`
的适配器（`MIB_IF_ROW2.InterfaceAndOperStatusFlags.HardwareInterface`）；
没有可用硬件网卡时（例如虚拟机只挂虚拟网卡）退回原来的“所有已连接网卡求和”。
`NetworkInterfaceSample` 新增 `hardware` 字段；详情弹窗仍是每张网卡分别显示，不变。
单元测试补了“物理网卡 + 隧道镜像”与“纯虚拟网卡回退”两个场景。

## GPU

| phase | n | 监控 util % | NVML util % | Dedicated MiB | NVML used MiB | temp °C |
|---|---:|---:|---:|---:|---:|---:|
| baseline-before | 6 | 3.0 | 5.6 | 412.0 | 638.1 | 32.3 |
| gpu-load-100 | 11 | **92.0** | **92.2** | 412.6 | 638.7 | 46.2 |
| gpu-idle-1 | 3 | 1.2 | 9.3 | 412.6 | 638.7 | 36.8 |
| gpu-load-50 | 11 | **46.1** | **41.9** | 412.6 | 638.7 | 41.3 |
| gpu-idle-2 | 3 | 3.7 | 7.9 | 412.6 | 638.7 | 35.1 |
| gpu-vram-256MiB | 5 | 10.9 | 15.6 | **668.6** | **894.7** | 33.4 |
| gpu-vram-released | 3 | 3.6 | 7.9 | 668.6 | 894.7 | 33.0 |
| baseline-after | 5 | 4.1 | 7.0 | 668.6 | 894.7 | 33.0 |

- 满载 92.0% vs NVML 92.2%，差 0.2pp；50% 占空比的 46.1 vs 41.9 差 4.2pp。两者定义
  不同（NVML 是“GPU 上任一 kernel 在执行的采样时间比例”；我们的显示是 PDH
  `GPU Engine` 按引擎聚合后最忙引擎的百分比），所以只当**交叉对照**，不要求逐位相等。
  空闲时也有 1–9% 的差异。
- **显存**：分配 256 MiB 后 Dedicated +256.0 MiB（412.6→668.6），NVML `memory.used`
  也 +256.0 MiB（638.7→894.7）；绝对值相差约 226 MiB 是 NVML 把驱动/其它开销也算进去
  的口径差，**看增量**吻合。
- **观察**：释放大 buffer 之后 `Dedicated Usage`（和 NVML `memory.used`）在随后 ~8 s
  **没有立刻回落**（仍 668.6 / 894.7）。这是驱动对 D3D11 大分配的缓存行为，不是监控
  算错——两个独立来源同时保持不动；进程退出后恢复。本报告不把这算失败，但值得知道：
  “显存释放后要等一下才反映”在本机是会出现的情况。

## 发现与改动

1. **修复：任务栏“合计网速”重复计数** —— `src/core/metrics.cpp` 的
   `AggregateNetworkRates` 改为优先只求和 hardware 适配器，没有 hardware 时回退
   全部适配器；`metrics.h` 加 `hardware` 字段，`network.cpp` 从
   `MIB_IF_ROW2.InterfaceAndOperStatusFlags.HardwareInterface` 填；测试新增
   `TestAggregateNetworkRatesPrefersHardware`。README / design 同步更新。
2. **新增 `Snapshot.sequence` / `Snapshot.qpc`**（`metrics.h`、`sampler.cpp`）——
   只给校准/诊断用，UI 不读。`wm_calibrate` 靠它检测新样本、对齐 QPC 时间。
3. **新增校准工具**：`tools/calibration/calibrate.cpp`（`record` / `cpu` / `memory` / `gpu` 四个
   子命令，输出 JSONL）；`tools/calibration/analyze.py`、`net_traffic.py`、
   `nvml_sampler.py`；CMake 增加 `wm_calibrate` 目标和 `WM_BUILD_CALIBRATION` 选项。
4. **校准工具的计时器设置**：最初为了 duty-cycle 的 Sleep 精度默认调用
   `timeBeginPeriod(1)`。它会调高系统定时器频率（对忙碌 CPU 的中断开销会被算进总
   占用），因此把默认改成**不调用**，需要时用 `--timer-period` 显式开启。注意：
   run1/2 是带它跑的，run3/4 不带；两者的误差都在噪声量级，不能证明它消除了偏差，
   但“工具尽量少扰动系统”是更合适的默认。
5. **构建修复**：MinGW Makefiles 生成器会把命令里的路径改成正斜杠，而 .NET Framework
   的 `csc.exe` 解析正斜杠源文件路径会失败（原 Ninja 构建没有这个问题）。改为把
    native 路径写进 `SensorHost.rsp` 响应文件再传给 csc（`cmake/SensorHost.cmake`）。
6. **记录在案、不改代码的观察**：Realtek 计数器批量刷新；per-core PDH 之和/32 比总
   占用高 0.7–2.5pp；GPU 显存释放后延迟回落；NVML 与 PDH util 定义不同。详见各节。

## 限制

- **单机**：只有这一台 i9-13900HX + RTX 4060 + Realtek 1GbE 的结果，不能当作跨机器
  的保证。其它网卡驱动的计数器粒度可能不同。
- **背景负载**：秒级背景噪声约 ±1pp，跨分钟漂移可达 1–2pp；CPU 的“准确度”到 ±1pp
  这个量级就是本轮能分辨的极限。run 4 的污染说明看结果时要先看 per-core 有没有
  异常的“其它核”活动。
- **GPU util 没有共同的金标准**：NVML 与 PDH 的定义不同；只做了交叉对照，没做
  占空比线性度之类的定量验证。只有 NVIDIA 一张卡被测。
- **温度没做定量校准**：没有可追溯的参考温度；CPU 温度还需要管理员权限。本轮没有
  改动温度模块。
- **每核扫描的 phase 只有 3s**（每核 2–3 个样本），足以验证映射，不足以给出每核
  精度。
- 上传只测到 ~15 Mbps（Cloudflare 端点能力），没测更高；上传的 ACK 也会进 rx。
- 网速的“合计”在只有虚拟网卡的环境（未测）会回退到旧口径；多物理网卡同时连接的
  求和符合预期（都计入）。
- 低档位（预期增量 < 3pp）的“相对误差”很大但没有意义（|误差| 在 0.1–0.8pp 的
  噪声里）；判断请用绝对误差。

## 复现

```powershell
# 构建（w64devkit + Ninja 预设；MSVC 用 CMakePresets.json 的 vs2022 预设）
$env:Path = "D:\Tools\WindowsMonitor-toolchain\w64devkit\bin;$env:Path"
cmake --preset ninja-release
cmake --build --preset ninja-release --parallel
ctest --preset ninja-release

# CPU：run1 是报告明细那一组；run2 重复；run3 加 --skip-sweep
.\out\build\ninja-release\bin\wm_calibrate.exe cpu --out cpu.jsonl --baseline 8 --seconds 10 --sweep 3
python tools\calibration\analyze.py cpu cpu.jsonl

# 内存
.\out\build\ninja-release\bin\wm_calibrate.exe memory --out memory.jsonl --sizes 512,1024,2048 --hold 8 --baseline 6
python tools\calibration\analyze.py memory memory.jsonl

# 网速（终端 A：监控端；终端 B：过 ~2 s 后依次跑流量）
.\out\build\ninja-release\bin\wm_calibrate.exe record --out net.jsonl --seconds 140 --details 0 --network 1
python tools\calibration\net_traffic.py download --url https://repo.huaweicloud.com/ubuntu/ls-lR.gz --rate-mbps 20 --seconds 15 --out net-dl20.jsonl
# ... 再 80/200 Mbps 下载、5/15 Mbps 上传（中间各停 4 s），命令同帮助文本
python tools\calibration\analyze.py net net.jsonl --traffic net-dl20.jsonl --traffic net-dl80.jsonl --traffic net-dl200.jsonl --traffic net-ul5.jsonl --traffic net-ul15.jsonl

# GPU（先起 NVML 采样，再跑 gpu）
python tools\calibration\nvml_sampler.py --out nvml-gpu.jsonl --seconds 80
.\out\build\ninja-release\bin\wm_calibrate.exe gpu --out gpu.jsonl --adapter NVIDIA --baseline 6 --seconds 12 --vram-mib 256
python tools\calibration\analyze.py gpu gpu.jsonl --nvml nvml-gpu.jsonl
```

`wm_calibrate` 的所有时间单位是秒；`--out` 是 JSONL 路径。`record` 还支持
`--details 0|1`、`--network 0|1`、`--phase NAME`。脚本依赖 Python 标准库；
`nvml_sampler.py` 需要 NVIDIA 驱动自带的 `nvml.dll`。上传/下载目标若是别的主机，
把 `--url` 换成可达的大文件/可 POST 的端点即可。

## 数据文件

原始数据在 [`data/calibration/`](../data/calibration/)（gzip JSONL，约 150 KB），
清单与含义见该目录的 README。`analyze.py` 可以直接读解压后的文件；压缩包内
`meta` 里有 `qpcFrequency`、CPU 型号、Windows build 等信息，可自核对。

- `cpu*.jsonl.gz`：4 轮 CPU（run4 为被污染、排除的那轮）。
- `memory.jsonl.gz`、`gpu.jsonl.gz` + `nvml-gpu.jsonl.gz`。
- `net.jsonl.gz` 与 5 个 `net-*.jsonl.gz` 流量记录。
- `hf-ifstats.jsonl.gz` + `hf-dl20.jsonl.gz`：网卡计数器批量刷新证据。
