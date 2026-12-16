# 历史文档与验收证据归档

本目录保存 PROJECT 01 在 F4 封板前的历史阶段报告、旧版工程说明与原始验收证据，按原文件名归档，仅用于审计、复现与历史追溯。**当前能力、测试与性能口径以 [DELIVERY_REPORT](../DELIVERY_REPORT.md)、[BENCHMARK](../BENCHMARK.md)、[TESTING](../TESTING.md)、[CURRENT_LIMITATIONS](../CURRENT_LIMITATIONS.md) 和根 [README](../../README.md) 为准。**

## 归档内容

- `M1_BATCH_01.md` … `M1_BATCH_10.md`：M1 批次的工程改造与验证记录。
- `M2_PUBLIC_FEED.md`：模拟公开行情/独立本地簿阶段报告。
- `M3_*.md`、`PUBLIC_FEED_ALLOCATIONS.md`：ITCH 合成模块与独立分配探针历史记录。
- `VALIDATION.md`：M1/M2/M3 历史验证日志（长文档，保留原始记录）。
- `01-`～`04-`中文编号文档：V1 改造与历史说明。
- `README_V2.md`：旧版 V2 说明（内容已被根 README 与正式文档取代）。
- `audit/`：早期架构/风险/基线审计材料。
- `validation/`：2026-11-11 至 2026-12-16（F3 前）的历史验证目录，含旧 `checksums.sha256` 清单。

F3 最终独立验收证据保留在 [docs/validation/2026-12-16-f3](../../docs/validation/2026-12-16-f3/F3_REPORT.md)，F4 最终证据保留在 [docs/validation/2026-12-16-f4](../validation/2026-12-16-f4/FINAL_ACCEPTANCE_SUMMARY.json)。历史与现行基准原始数据保存在 `benchmarks/results/`。

## 完整性、链接与 Git 引用

- 归档采用 `git mv` 保留文件内容与历史；旧路径在 F4 归档前提交 `f3757792ca8573445225b2c22c05c602acf9c9fe` 中完整可查（例如 `git show f375779:docs/M1_BATCH_01.md` 或 `git log --follow -- <file>`）。
- 因目录层级移动，仅对历史 Markdown 的相对链接做了路径适配（含 `README_V2.md` 的旧 `docs/...` 前缀映射，以及 `validation/2026-11-24-public-feed-allocations/README.md` 指向 `benchmarks/results/` 的层级修正）；历史证据文件内容、SHA-256 清单与旧校验文件未改写/未删除。
- `docs/archive/validation/2026-12-08-m3-batch-b-s2a`、`2026-12-16-s2c1-s2b2` 等目录内原有 `checksums.sha256` 保持原样；`.gitattributes` 保留证据文件原始字节（`-text`）。
- 历史报告中出现的历史 CI 状态、测试数量、性能数字与限制描述均代表当时版本口径，不覆盖最终 F4 结论。
