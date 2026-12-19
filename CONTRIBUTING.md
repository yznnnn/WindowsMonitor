# 参与开发

## 提交信息规范

提交信息使用 [Conventional Commits](https://www.conventionalcommits.org/) 格式：

```text
<type>(<scope>): <summary>
```

- `type`：`feat`、`fix`、`perf`、`build`、`docs`、`test`、`refactor`、`chore`
- `scope`（可选）：`core`、`metrics`、`ui`、`temp`、`build`、`docs`
- `summary`：英文、小写开头、祈使句、不加结尾句号，尽量不超过 72 个字符
- 需要说明背景、原因或影响时，在标题后空一行写正文；破坏性变更使用 `!` 并在正文说明

示例：

```text
feat(metrics): add per-core CPU and GPU PDH monitoring
feat(ui): add optional topmost mini bar
feat(temp): add optional LibreHardwareMonitor sensor host
build: collect runnable artifacts in build/bin
docs: document Conventional Commit conventions
```
