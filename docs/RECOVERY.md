# 恢复模型与边界（v2.0.0）

本文描述当前版本的 Journal / Replay / Snapshot / 行情恢复模型；历史实现细节与故障证据归档于 [docs/archive/README.md](archive/README.md)。

## 1. 恢复组件

- **CommandJournal（整命令接受）**：以命令组为单位预留/接受，输出可重放输入命令与结果；标准接线在整命令组完整接收后才对外发布后续事件。接受边界是进程内逻辑接受，不是 durable WAL/fsync 水位；CSV 与 v2 整命令格式仍无 CRC/复制/掉电恢复协议。
- **Replay**：重新提交保存的输入命令并对照输出事件、最终订单簿状态与不变量；`ReplayEngine::replay_commands` / `verify_commands` 用于确定性重建与核对。对象移动路径（含禁用 NRVO 的真实返回路径）保证强异常安全：移动失败源对象不变、状态保留、资源平衡。
- **单品种 Snapshot**：版本化二进制格式，含 checksum、临时文件校验与原子替换/刷盘流程（Windows `FlushFileBuffers`/`MOVEFILE_WRITE_THROUGH`；Linux rename 后目录 fsync）；不是跨设备/强杀/断电完整一致性证明。
- **多品种 Snapshot**：先写各品种 book 文件，最后提交 `manifest`；恢复先在旁路对象完整校验再替换在线状态。同一 `manifest` 下 generation 通过 `.reserved` 占位禁止复用；失败后不可假设全局回滚，需重新检查正式 `manifest` 与引用文件；不自动 GC。
- **Journal 后缀 Replay**：从 Snapshot 恢复后仅重放 `journal_sequence > snapshot_sequence` 的后缀；没有持久化截点绑定时由控制面保证截点一致。
- **公开行情本地簿恢复**：`SequenceTracker` 对每品种检测 gap/重复/乱序，`MarketDataGateway` 检查点捕获各品种 `MarketDataBook`、最后序列与 Feed 状态；缺口或连续序号下业务应用失败会将品种置为 `STALE`，仅经显式完整校验的 checkpoint 恢复后继续；不支持自动重试部分消费批次。
- **待发事件 / FAILED 边界**：`TradingEngine` 的待发事件批次不跨崩溃保留；sink 拒收保留后缀并阻断新命令，`retry_pending_events()` 仅向同一逻辑输出流续送后缀，不重新撮合；sink 抛异常或核心 FAILED 后禁止自动重试与快照，控制面需同时检查 Engine/Journal 状态。

## 2. 恢复边界摘要

- 不支持生产级 WAL、durable prefix、CRC/fsync 原子日志、复制/共识/双机热备/高可用切换。
- 不支持完整断电/强杀一致性验收，不保证保存失败后旧 Snapshot 总不被污染（提交后刷盘异常可能已生效）。
- 不支持真实交易所网络重传、外部快照服务或公开序号崩溃续接。
- `PAYLOAD`/策略/风控/审计文件为教学/研究接口，不是交易所级账本或监管合规存储。

## 3. 相关证据

- 测试覆盖：`matching_engine_journal_replay`、`matching_engine_snapshot`、`matching_engine_market_snapshot`、`matching_engine_committed_handoff`、`matching_engine_public_feed` 等，见 [TESTING](TESTING.md)。
- 历史阶段设计与限制说明：`docs/archive/M1_BATCH_03.md`、`M1_BATCH_05.md`、`M1_BATCH_08.md`、`M2_PUBLIC_FEED.md`。
