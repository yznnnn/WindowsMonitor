# 校准原始数据

本目录是 `docs/calibration.md` 所用原始数据的 gzip 压缩副本，均为 JSON Lines。
每行一个 JSON 对象：`meta` / `sample` / `phase`（以及网络流量文件的 `bucket` / `end`）。
解压后可用 `tools/calibration/analyze.py` 重新分析。

| 文件 | 内容 |
|---|---|
| `cpu.jsonl.gz` | CPU 校准 run 1（timeBeginPeriod(1) 生效，含 32 核扫描） |
| `cpu2.jsonl.gz` | CPU 校准 run 2（更长档位，重复性） |
| `cpu3.jsonl.gz` | CPU 校准 run 3（不调用 timeBeginPeriod） |
| `cpu4.jsonl.gz` | CPU 校准 run 4（不调用 timeBeginPeriod，**期间有外部背景负载，准确度统计时排除**；扫核结果仍为 64/64） |
| `memory.jsonl.gz` | 512 / 1024 / 2048 MiB 分配、保持、释放 |
| `gpu.jsonl.gz` | D3D11 compute 满载、50% 占空比、256 MiB 显存分配；与 `nvml-gpu.jsonl.gz` 对齐 |
| `nvml-gpu.jsonl.gz` | NVML 独立采样（每 0.25 s） |
| `net.jsonl.gz` | 网速校准的监控端连续记录（details 关，network 开） |
| `net-dl20.jsonl.gz` / `net-dl80.jsonl.gz` / `net-dl200.jsonl.gz` | 20 / 80 / 200 Mbps 限速下载（华为云镜像） |
| `net-ul5.jsonl.gz` / `net-ul15.jsonl.gz` | 5 / 15 Mbps 限速上传（Cloudflare `__up`） |
| `hf-ifstats.jsonl.gz` / `hf-dl20.jsonl.gz` | 10 Hz `GetIfTable2` InOctets 高频读取 + 同时 20 Mbps 下载，用于观察网卡计数器的批量更新粒度 |

复现命令见 `docs/calibration.md`。重新生成后请用分析脚本核对，不要把数值当作跨机器保证。

## 隐私与脱敏

为便于公开审阅，报告与原始数据已脱敏：`net.jsonl.gz` 中网卡的 IPv4 地址替换为 RFC 5737 文档示例地址 `198.51.100.0/24`，IPv6 链路本地地址替换为 RFC 3849 文档前缀 `2001:db8::/32`；`docs/calibration.md` 不再列出实际局域网地址。替换只影响这些地址字符串，指标数值、样本数量和其他字段保持不变；报告硬件环境用于说明测量条件，不包含用户名或主机名。
