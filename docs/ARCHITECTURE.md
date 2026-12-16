# 系统架构（v2.0.1）

本文描述 `main` 分支 v2.0.1 的当前架构（已包含全量源码终审补强）。历史 V1/V2 演进与阶段报告已归档到 [archive](archive/README.md)，不作为当前能力入口；v2.0.0 原始验收证据保留在 `docs/validation/2026-12-16-f4/`。v2.0.1 变更与审查账本见 [v2.0.1 终审报告](validation/v2.0.1-final-audit/FINAL_SOURCE_AUDIT.md)。

## 1. 总览

```mermaid
flowchart LR
    CMD[Command] --> RISK["PreTradeRisk（可选包装）"]
    RISK --> TE[TradingEngine]
    TE --> MM[MarketManager]
    MM --> OB["OrderBook[symbol]"]
    OB --> MATCH[价格时间优先撮合/撤单]
    MATCH --> EVT[EngineEvent / SystemEvent]
    EVT --> DISP[EventDispatcher]
    DISP --> AUD[Audit]
    DISP --> MON[Monitor]
    DISP --> LOG[AsyncLogger]
    DISP --> STR[Strategy]
    EVT --> CJ[CommandJournal 整命令接受]
    CJ --> SINK[CommittedCommandSink]
    SINK --> PUB[PublicFeedPublisher / FeedEncoder]
    PUB --> Q[有界整批队列]
    Q --> DEC[FeedGateway / FeedDecoder]
    DEC --> TRK[SequenceTracker]
    TRK --> MDB[Independent MarketDataBook]
    CJ --> REP[Replay / Snapshot]
    ITCH[ITCH 离线合成解析/重建] --> MDB
```

## 2. 核心撮合链路

- **Command / Event 模型**：输入为 `NewOrderCommand`、`CancelOrderCommand`（含 `TimeInForce`：GTC / IOC / Post Only）；输出为 `TradeEvent`、`OrderRestedEvent`、`OrderCancelledEvent`、`OrderRejectedEvent`。命令带 `CommandSequence`，事件带 `EventIndex`，同价队列顺序由 `PrioritySequence` 独立保证。
- **`OrderBook`**：
  - `ObjectPool<Order>` 固定容量预分配订单槽位，地址稳定；
  - `FixedOrderIndex` 开放寻址 ID→`Order*` 索引，支持 `prepare_insert`/`commit_insert` 与删除修复；
  - `LimitLevelPool` 与 `PriceLevelStore`（`std::map<Price, LimitLevel*>` 权威价格层索引，支持区间外价格）；
  - `PriceLadder` 对配置价格区间做密集 `LimitLevel*` 查找，区间外由 map 路径处理；
  - 每档 `LimitLevel` 保存总数量和侵入式 FIFO 链表（`Order::prev/next`、`Order::parent_level`）；
  - 支持订单池耗尽/索引满/非法参数/重复 ID 等确定性拒绝。
- **两阶段移动与异常安全**：`OrderBook` 移动构造先检查源对象（处理中拒绝），以 O(1) staging 分配（空池/空映射/0 槽索引/1 槽 PriceLadder/空事件缓冲），再通过 noexcept swap 提交所有权；staging 失败源对象不变，成功移动后源对象为合法 `FAILED` 空簿。订单地址、档位地址、FIFO、索引、事件游标与不变量随所有权转移保持合法。
- **`PriceLadder`**：配置构造 `PriceLadder(config)` 与 `PriceLadder({min,max,tick})` 均合法；私有 staging 构造使用显式双参数标签 `(EmptyForMove, PriceLadderConfig)`，不改变对象布局或热路径访问。

## 3. V2 协调与外围链路

- **`TradingEngine`**：封装多品种路由与事件输出/Journal/Committed Sink 协调；单命令暂存事件有界，Journal 按整命令组接受；Committed Sink 拒收时返回 `OUTPUT_BLOCKED`/`event_output_complete=false`，中止当前 Journal 组并进入 `FAILED`，阻断后续命令与快照。`TradingEngine` 本身不提供事件后缀重试接口。`OrderBook` 的模板 `process(command, sink)` 在 sink 拒收时保留待发后缀并阻断新命令，`OrderBook::retry_pending_events(sink)` 仅续送未接受事件、不重新撮合；该接口属于 OrderBook 层而非 TradingEngine 层。sink 抛异常进入 `FAILED`，禁止自动重试/快照。
- **`MarketManager`**：按 `InstrumentId`（注册顺序分配）路由到独立 `OrderBook`，维护品种配置、策略/事件订阅；多品种当前仍在同一调用线程串行执行。多品种 Snapshot manifest 按 `InstrumentId` 注册顺序写行并在恢复时同序注册，从而保持恢复前后的 Symbol↔InstrumentId 映射。
- **`PreTradeRisk` / `RiskCheckedTradingEngine`**：可选盘前风控包装，基于 `InstrumentId` 的整数价格偏离与仓位/挂单暴露估算；构造校验金额/敞口限额（NaN、负值为非法配置并抛 `invalid_argument`，0 合法，`+inf` 表示无限制，负 `max_absolute_position` 按既有 ADR 保守全拒）；非法 Side/TIF 订单返回 `INVALID_ORDER`。直接调用 `TradingEngine` 可绕过，不属于交易所撮合核心。订阅对象（`RiskCheckedTradingEngine`、`StrategyHost`、`Journal`、`AuditLog`、`Monitor`）禁止复制/移动。
- **`EventDispatcher`**：同步观察 `SystemEvent`，分发到 `Monitor`、`AsyncLogger`、`Audit`、策略等；`subscribe`/`publish` 在公共边界校验枚举范围与 `SystemEventType`↔payload 类型一致性，非法输入在派发前抛 `invalid_argument`（`subscriber_count` 对非法枚举返回 0）；mutable 模式快照回调并在调用前重新确认订阅仍有效，避免已注销/已销毁订阅者被调用；`freeze()` 后直接遍历稳定存储，不复制回调数组也不分配。订阅持有对象禁止移动，防止回调捕获的 `this` 悬空。
- **`CommandJournal` / `Journal`**：整命令边界接受（batch 预留）与日志落盘；CSV/整命令 Journal 不是 durable WAL，计时/接受边界不等于持久化。v2 记录要求严格十进制整数与完整命令组；旧 11/12/13 列格式保持读取兼容，但缺少 outcome 的旧日志不会被 Replay 标记为完整验证成功。
- **`Audit` / `Replay` / `Snapshot`**：Audit 保存订单生命周期；`JournalReplayEngine` 完整比较 Expected/Actual 品种集合（含缺失/额外品种）与每个对应订单簿逐字段状态+hash，并分别记录 `state_comparison_performed`/`outcome_comparison_performed`/`replay_complete`；无 expected manager 或旧日志无 outcome 时 `success()` 为 false。单品种二进制 Snapshot 与多品种 generation 快照支持校验、临时文件与提交顺序；`MarketSnapshotStore::load` 的 `noexcept` 错误路径避免二次分配终止，详见 [RECOVERY](RECOVERY.md)。
- **`AsyncLogger` / `Monitor`**：有界队列异步日志 I/O 与轻量事件指标；健康状态与排空约束见 [CURRENT_LIMITATIONS](CURRENT_LIMITATIONS.md)。

## 4. 行情与公开链路

- **模拟公开行情**：Journal 接受整命令批次后，`CommittedCommandSink` → `PublicFeedPublisher` 基于公共订单引用生成公开增量 → `FeedEncoder` 固定格式二进制帧 → 有界整批队列 → `FeedGateway`/`FeedDecoder` → `SequenceTracker` → 独立 `MarketDataBook`。公开链路不污染撮合 `OrderBook`；缺口/重复/乱序/业务应用失败置 `STALE`，仅显式恢复检查点后继续。`MarketDataCheckpoint` 携带每品种序号初始化标记：从未收到消息的品种恢复后仍保持未初始化（首条任意序号按 FIRST 处理），`GatewayFeedSink` 则显式建立 `sequence=0` 锚点并要求首条为 1；恢复前完整校验（含初始化标记与数值一致性）并分阶段提交，失败保持在线状态不变。
- **原始 ITCH 离线模块**：`ItchBinaryReader`、`Itch50Decoder`、`ItchBuffer`/会话、`ItchBookRebuilder`、`MarketDataBook`、`ItchInspect` 及 SHA-256/可选流式 gzip 完整性检查。仅支持项目合成字节与合成验证，完整真实 Nasdaq 业务/交易日验收未完成。

## 5. 目录结构

- `src/`：核心头文件与 Demo/CLI 源文件（无额外第三方依赖；可选 zlib 仅用于 gzip 完整性路径）。
- `tests/`：CTest 测试程序与故障/差分/属性/快照/ITCH 测试。
- `benchmarks/`：V1 核心 `perf.cpp`、V2 `v2_perf.cpp`、公开行情基准、分配探针；`benchmarks/results/` 保存历史/现行原始结果。
- `scripts/`：Windows 基准/分配采集脚本与 Linux perf 脚本。
- `docs/`：当前正式工程文档与最终验收；`docs/archive/` 为历史文档与旧证据归档；`docs/validation/2026-12-16-f3`、`docs/validation/2026-12-16-f4` 为最终验收证据。

## 6. 边界

架构图只表示仓库真实实现的组合关系；没有网络交易所协议、UDP 组播、多线程撮合、NUMA、高可用复制、生产级 WAL 或完整断电一致性。详见 [CURRENT_LIMITATIONS](CURRENT_LIMITATIONS.md)。

## 7. v2.0.1 终审补强摘要

- **R1 Replay 完整性**：完整品种集合并集比较（缺失/额外/改名/空簿或活跃额外簿均判失败）、逐字段+hash 状态比较、submit 阻断/事件输出不完整检测、无 outcome 旧日志不再宣称完整成功、首次不匹配 journal sequence 在数量差与额外事件场景下的诊断补齐。
- **R2 行情 Checkpoint 序号语义**：`SequenceTracker::has_last` + 检查点初始化标记；恢复未初始化品种保持 FIRST 语义，显式零锚点与 `UINT64_MAX` 边界保留；恢复失败原子性。
- **R3 InstrumentId 稳定性**：多品种 Snapshot manifest 按注册顺序写入，恢复同序注册；旧版 manifest 兼容读取但不假定可恢复未保存映射；风控/公开行情/Replay 调用链按解析后的 Symbol 重绑定。
- **R4 风控配置与输入校验**：NaN/负金额限额构造拒绝；非正参考价沿用既有“禁用偏离检查”契约；非法 Side/TIF/空命令返回 `INVALID_ORDER`；ADR-012 负仓位限额保守全拒。
- **R5 订阅生命周期**：所有捕获 `this` 的订阅持有类禁止复制/移动；mutable 派发快照后按订阅 ID 重新确认活跃性，销毁后续订阅者不再触发 UAF；返回的 `Subscription` 仍支持移动与 RAII 注销。
- **R6 公共 API 边界**：`SystemEventType` 非法枚举与类型/payload 不一致在派发前拒绝，不产生部分派发或订阅状态变更；`subscriber_count` 非法枚举安全返回 0。
- **其他缺陷修复**：`FixedOrderIndex` 容量溢出校验、Snapshot 容量/计数越界与 `noexcept` 错误路径、Journal/Manifest 严格整数、Loader/Replay 读错误区分、生成器极值行情保持正价、`test.sh` 失败计数。
