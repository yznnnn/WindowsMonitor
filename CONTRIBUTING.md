# 参与开发

## 提交信息规范

提交信息使用 [Conventional Commits](https://www.conventionalcommits.org/) 格式：

```text
<type>(<scope>): <summary>
```

- `type`：`feat`、`fix`、`perf`、`build`、`docs`、`test`、`refactor`、`chore`
- `scope`（可选）：`core`、`metrics`、`ui`、`temp`、`build`、`docs`
- `summary`：中文（可使用英文技术名词），祈使句，不加结尾句号，尽量不超过 72 个字符
- 需要说明背景、原因或影响时，在标题后空一行写正文；破坏性变更使用 `!` 并在正文说明

示例：

```text
feat(metrics): 新增每核 CPU 与 GPU PDH 监控
feat(ui): 网络详情页并排显示下载与上传趋势
feat(temp): 新增可选 LibreHardwareMonitor 温度辅助进程
build: 将可运行产物统一输出到 out/build/<preset>/bin
docs: 补充提交信息规范
```
