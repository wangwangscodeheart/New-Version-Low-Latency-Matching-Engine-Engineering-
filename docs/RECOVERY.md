# 恢复模型与边界（v2.0.1）

本文描述当前版本的 Journal / Replay / Snapshot / 行情恢复模型；历史实现细节与故障证据归档于 [docs/archive/README.md](archive/README.md)，v2.0.1 终审修复见 [终审报告](validation/v2.0.1-final-audit/FINAL_SOURCE_AUDIT.md)。

## 1. 恢复组件

- **CommandJournal（整命令接受）**：以命令组为单位预留/接受，输出可重放输入命令与结果；标准接线在整命令组完整接收后才对外发布后续事件。接受边界是进程内逻辑接受，不是 durable WAL/fsync 水位；CSV 与 v2 整命令格式仍无 CRC/复制/掉电恢复协议。
- **Replay**：重新提交保存的输入命令并对照输出事件、最终订单簿状态与不变量；`ReplayEngine::replay_commands` / `verify_commands` 用于确定性重建与核对。`JournalReplayEngine` 在 Replay 前验证新格式整数/枚举/完整命令组；比较 Expected/Actual 完整品种集合（缺失、额外、改名均失败，空簿或活跃额外簿同样失败）与每个共同品种订单簿逐字段状态及 state_hash；分别记录 `trades_equal`、`outcomes_equal`、`outcome_comparison_performed`、`states_equal`、`state_comparison_performed`、`replay_complete` 与 `blocked_commands`。没有 expected manager 时不进行完整状态对照，`states_equal=false` 且 `success()=false`；旧日志缺少 outcome 记录时 `outcome_comparison_performed=false` 且 `success()=false`（仍兼容执行）；任何 submit 被 `SYSTEM_UNAVAILABLE`/`OUTPUT_BLOCKED` 或输出不完整时 `replay_complete=false`。`first_mismatched_journal_sequence` 覆盖 trades/outcomes 内容差异与数量差异（额外实际事件映射到对应输入记录序号）。对象移动路径（含禁用 NRVO 的真实返回路径）保证强异常安全：移动失败源对象不变、状态保留、资源平衡。
- **单品种 Snapshot**：版本化二进制格式，含 checksum、临时文件校验与原子替换/刷盘流程（Windows `FlushFileBuffers`/`MOVEFILE_WRITE_THROUGH`；Linux rename 后目录 fsync）；不是跨设备/强杀/断电完整一致性证明。加载时校验计数与剩余 payload 边界，异常巨大 capacity（超过 `EventIndex` 可表示范围 `uint32_t::max`）在恢复前返回 `CAPACITY_EXCEEDED`；`MarketSnapshotStore::load` 的 `noexcept` 错误路径避免错误消息二次分配导致终止。
- **多品种 Snapshot**：先写各品种 book 文件，最后提交 `manifest`；`manifest` 行顺序即 `InstrumentId` 注册顺序（v2.0.1 起按注册顺序写入并在恢复时同序注册，保持 Symbol↔InstrumentId 映射与风控/公开行情/Replay 绑定）；恢复先在旁路对象完整校验再替换在线状态。同一 `manifest` 下 generation 通过 `.reserved` 占位禁止复用；失败后不可假设全局回滚，需重新检查正式 `manifest` 与引用文件；不自动 GC。v2.0.0 旧 manifest 未保存原始注册顺序，恢复只能按旧文件行顺序注册，调用方需按恢复后的 Symbol 重新解析 ID；见 [CURRENT_LIMITATIONS](CURRENT_LIMITATIONS.md)。
- **Journal 后缀 Replay**：从 Snapshot 恢复后仅重放 `journal_sequence > snapshot_sequence` 的后缀；没有持久化截点绑定时由控制面保证截点一致。
- **公开行情本地簿恢复**：`SequenceTracker` 对每品种检测 gap/重复/乱序（`UINT64_MAX` 后不溢出回绕），`MarketDataGateway` 检查点捕获各品种 `MarketDataBook`、最后序列、Feed 状态与序号初始化标记（`sequence_initialized`）；未初始化品种恢复后保持未初始化，首条消息仍按 FIRST 接受，显式零锚点（`GatewayFeedSink` 建立）要求首条为 1；检查点校验尺寸、状态枚举、初始化标记与零值一致性并在对外可见的 swap 前完成全部分配/校验，失败保持在线状态不变。缺口或连续序号下业务应用失败会将品种置为 `STALE`，仅经显式完整校验的 checkpoint 恢复后继续；不支持自动重试部分消费批次或自动重传。
- **待发事件 / FAILED 边界**：`TradingEngine` 的待发事件批次不跨崩溃保留；Committed Sink 拒收时返回 `OUTPUT_BLOCKED`/`event_output_complete=false`、中止 Journal 组并进入 FAILED，阻断后续命令；`TradingEngine` 没有 `retry_pending_events()` 接口。`OrderBook::process(command, sink)` 在 sink 拒收时保留待发后缀并阻断该簿命令，`OrderBook::retry_pending_events(sink)` 仅向同一逻辑输出流续送后缀、不重新撮合（属于 OrderBook 层能力）。sink 抛异常或核心 FAILED 后禁止自动重试与快照，控制面需同时检查 Engine/Journal 状态。

## 2. 恢复边界摘要

- 不支持生产级 WAL、durable prefix、CRC/fsync 原子日志、复制/共识/双机热备/高可用切换。
- 不支持完整断电/强杀一致性验收，不保证保存失败后旧 Snapshot 总不被污染（提交后刷盘异常可能已生效）。
- 不支持真实交易所网络重传、外部快照服务或公开序号崩溃续接。
- `PAYLOAD`/策略/风控/审计文件为教学/研究接口，不是交易所级账本或监管合规存储。

## 3. 相关证据

- 测试覆盖：`matching_engine_journal_replay`、`matching_engine_snapshot`、`matching_engine_market_snapshot`、`matching_engine_committed_handoff`、`matching_engine_public_feed` 等，见 [TESTING](TESTING.md)。
- 历史阶段设计与限制说明：`docs/archive/M1_BATCH_03.md`、`M1_BATCH_05.md`、`M1_BATCH_08.md`、`M2_PUBLIC_FEED.md`。
