# 系统架构（v2.0.0）

本文描述 `main` 分支 v2.0.0 的当前架构。历史 V1/V2 演进与阶段报告已归档到 [archive](archive/README.md)，不作为当前能力入口。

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

- **`TradingEngine`**：封装单品种引擎与事件 Sink，单命令事件批次在构造时按容量预留并有上限；完整批次输出后清空临时日志；sink 拒收保留后缀并返回 `OUTPUT_BLOCKED`，`retry_pending_events()` 续送未接受事件；sink 抛异常进入 `FAILED` 并停止后续命令/快照。
- **`MarketManager`**：按 `InstrumentId` 路由到独立 `OrderBook`，维护品种配置、策略/事件订阅；多品种当前仍在同一调用线程串行执行。
- **`PreTradeRisk` / `RiskCheckedTradingEngine`**：可选盘前风控包装，基于 `InstrumentId` 的整数价格偏离与仓位/挂单暴露估算；直接调用 `TradingEngine` 可绕过，不属于交易所撮合核心。
- **`EventDispatcher`**：同步观察 `SystemEvent`，分发到 `Monitor`、`AsyncLogger`、`Audit`、策略等；订阅异常与门控语义由调用方协调。
- **`CommandJournal` / `Journal`**：整命令边界接受（batch 预留）与日志落盘；CSV/整命令 Journal 不是 durable WAL，计时/接受边界不等于持久化。
- **`Audit` / `Replay` / `Snapshot`**：Audit 保存订单生命周期；Replay 仅重放输入并核对输出/最终状态；单品种二进制 Snapshot 与多品种 generation 快照支持校验、临时文件与提交顺序，详见 [RECOVERY](RECOVERY.md)。
- **`AsyncLogger` / `Monitor`**：有界队列异步日志 I/O 与轻量事件指标；健康状态与排空约束见 [CURRENT_LIMITATIONS](CURRENT_LIMITATIONS.md)。

## 4. 行情与公开链路

- **模拟公开行情**：Journal 接受整命令批次后，`CommittedCommandSink` → `PublicFeedPublisher` 基于公共订单引用生成公开增量 → `FeedEncoder` 固定格式二进制帧 → 有界整批队列 → `FeedGateway`/`FeedDecoder` → `SequenceTracker` → 独立 `MarketDataBook`。公开链路不污染撮合 `OrderBook`；缺口/重复/乱序/业务应用失败置 `STALE`，仅显式恢复检查点后继续。
- **原始 ITCH 离线模块**：`ItchBinaryReader`、`Itch50Decoder`、`ItchBuffer`/会话、`ItchBookRebuilder`、`MarketDataBook`、`ItchInspect` 及 SHA-256/可选流式 gzip 完整性检查。仅支持项目合成字节与合成验证，完整真实 Nasdaq 业务/交易日验收未完成。

## 5. 目录结构

- `src/`：核心头文件与 Demo/CLI 源文件（无额外第三方依赖；可选 zlib 仅用于 gzip 完整性路径）。
- `tests/`：CTest 测试程序与故障/差分/属性/快照/ITCH 测试。
- `benchmarks/`：V1 核心 `perf.cpp`、V2 `v2_perf.cpp`、公开行情基准、分配探针；`benchmarks/results/` 保存历史/现行原始结果。
- `scripts/`：Windows 基准/分配采集脚本与 Linux perf 脚本。
- `docs/`：当前正式工程文档与最终验收；`docs/archive/` 为历史文档与旧证据归档；`docs/validation/2026-12-16-f3`、`docs/validation/2026-12-16-f4` 为最终验收证据。

## 6. 边界

架构图只表示仓库真实实现的组合关系；没有网络交易所协议、UDP 组播、多线程撮合、NUMA、高可用复制、生产级 WAL 或完整断电一致性。详见 [CURRENT_LIMITATIONS](CURRENT_LIMITATIONS.md)。
