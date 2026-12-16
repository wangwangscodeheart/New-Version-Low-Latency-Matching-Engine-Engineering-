# 当前限制与非目标（v2.0.1）

本文件列出已经接受的产品/平台限制；它们不是通过本轮未完成的建设项，而是最终交付的明确边界。历史阶段细节与证据见 [archive](archive/README.md) 与 [v2.0.1 终审报告](validation/v2.0.1-final-audit/FINAL_SOURCE_AUDIT.md)。

## 1. 产品与范围

- **不是生产交易所**：项目用于 C++ 量化开发、低延迟交易基础设施学习/研究、回测撮合内核与工程验证，不管理真实资金，不具备交易所级撮合/清算/合规能力。
- **不支持真实交易所网络接入**：无真实交易所协议、UDP 组播、网络行情/交易网关、重传/外部快照服务。
- **未完成真实 Nasdaq ITCH 市场数据验收**：ITCH 读取/解码/元数据/可见簿重建/完整性检查均仅用项目自造合成字节验证；未下载或提交真实 Nasdaq 数据，合成验证不代表真实交易日或完整 ITCH 业务验收。
- **不支持生产级 WAL**：Journal 有整命令接受与可重放输入，但无生产级 WAL 的 CRC、fsync durable 水位、复制与崩溃恢复协议；Journal 接受不是磁盘持久化确认。
- **不支持完整断电一致性**：Snapshot 有版本/checksum/临时文件/提交顺序与部分平台刷盘，但未完成强杀/断电/文件系统损坏的完整一致性验证；失败后的重新检查/恢复由控制面承担。
- **不支持生产级高可用**：无主备复制、共识、跨设备原子替换、自动故障切换、自动 GC 或运维控制面。
- **单写者撮合**：`OrderBook` / `TradingEngine` / `MarketManager` 在同一调用线程运行；`AsyncLogger`/`AsyncJournal` 仅异步 I/O，不是并行撮合；TSan 仅覆盖异步组件专项子集。
- **不宣称全系统零分配**：订单与 `LimitLevel` 对象池预分配，但价格 map 节点、事件输出/队列/编码解码/监控/日志仍可分配；独立分配探针仅统计调用线程成功 C++ `new` 请求，不包含 worker/CRT/总堆/峰值，也不是延迟测量。
- **不宣称任意 OOM 可恢复**：已对特定分配点、两阶段移动 staging 与回滚路径做故障注入并验证资源平衡；不代表所有 STL/容器/系统分配点 OOM 均可恢复。**MSVC Debug `_ITERATOR_DEBUG_LEVEL=2` 下 STL 容器内部代理分配可能直接终止进程**，这是已接受的平台限制。
- **不提供生产级端到端延迟 SLA**：性能结果为指定机器/Release/固定口径的工程基线；Windows Balanced 未绑核存在明显调度/频率波动；V2 采样时钟约 100 ns 粒度，**P95 未测**；批量平均 ns/order 不是 P99；CI smoke 不是性能验收；不追求历史 30 ns 宣传数字。

## 2. 模块边界

- `PreTradeRisk` 是可选上游教学包装器，直接调用 `TradingEngine` 可绕过；金额/敞口使用浮点估算，无完整账户/保证金/PnL 核算。配置域：金额/敞口限额必须非 NaN 且非负（0 为合法零限额；`+inf` 表示无限制；负值/NaN 构造抛 `invalid_argument`）；负 `max_absolute_position` 按既有 ADR-012 保守拒绝所有新订单；非正参考价沿用既有契约禁用价格偏离检查；非法 Side/TIF 或空命令返回 `INVALID_ORDER`。
- 订阅持有并捕获 `this` 的生命周期对象（`RiskCheckedTradingEngine`、`StrategyHost`、`Journal`、`AuditLog`、`Monitor`、`AsyncLogger`、`AsyncJournalWriter`）禁止复制/移动；需要转移控制权时由控制面保持对象地址稳定。`EventDispatcher::publish` 对 `SystemEventType` 非法枚举或 payload 类型不一致抛 `invalid_argument`，`subscriber_count` 对非法枚举返回 0；mutable 派发中由回调注销/销毁后续订阅者时该后续回调不会在当前派发中执行（与 frozen 模式一致）。
- 多品种 Snapshot manifest 以行顺序表示 `InstrumentId` 注册顺序（v2.0.1 起按注册顺序写入）。v2.0.0 旧 manifest 按排序品种写入且格式中未存储原始注册顺序，因此旧文件恢复后只能按文件行顺序分配 `InstrumentId`，无法恢复文件未保存的映射；旧文件仍可读取但调用方需按恢复后的 `Symbol` 重新解析 ID/重绑定。单品种 Snapshot 不受影响。
- 旧 11/12/13 列 Journal 保持读取与重放兼容；缺少 outcome 记录的旧文件仍可执行重放比较 trades/state，但 `outcome_comparison_performed=false`、`success()=false`，不宣称完整验证。新格式整命令 Journal 继续要求每命令完整组与 outcome 记录。
- 行情检查点 `MarketDataCheckpoint` 增加 `sequence_initialized` 标记；未初始化品种恢复后保持未初始化（首条消息按 FIRST），`GatewayFeedSink` 显式建立零锚点要求首条为 1。`UINT64_MAX` 之后无更大序号；重复/乱序/缺口仍以 `DUPLICATE`/`OUT_OF_ORDER`/`GAP` 处理。不支持自动重传或真实网络接入。
- 合成行情生成器对极端长随机游走做正价格边界钳制（价格至少为 2 个最小单位、买价/卖价保持正数），避免生成不可解析的负价 CSV；这不代表真实价格过程。
- Monitor 每事件加 mutex，仅保存运行统计（样本数/总量/最大值），无运行时分位数直方图；不代表端到端延迟。
- AsyncLogger 为有界互斥队列，不是 lock-free 或生产日志系统；健康状态不代表持久化或 dropped=0 的通用证明；不支持任意并发 stop 等待协议。
- Audit 为订单生命周期导出接口，不承担恢复职责；filename 同步文本输出可能留下部分文件，不提供原子替换/断电保证。
- `MarketDataBook` 与公开行情链路仅用于独立本地簿/合成公开投影；不向撮合 `OrderBook` 注入外部行情，不提供真实交易所行情接入或生产级新鲜度保证。
- ITCH 合成解码/重建中的 `COMPLETE` 仅表示配置 profile 处理完成，不是真实性/授权/来源认证或真实市场数据验收。
- 独立故障注入程序替换 `new/delete` 的实现对 ASan 分配族诊断覆盖有限；其余测试不带该替换。MSVC 不支持 UBSan/TSan；Linux CI 的 UBSan/TSan 覆盖范围以 `.github/workflows/ci.yml` 为准。
- 多品种路由/快照与单写者模型不代表多线程分片、NUMA、UDP 或多机高可用已实现。

## 3. 历史与证据

历史限制说明与原始验证记录保存在 [docs/archive](archive/README.md)；最终 F3/F4 验收与性能口径见 [DELIVERY_REPORT](DELIVERY_REPORT.md)、[BENCHMARK](BENCHMARK.md)、[TESTING](TESTING.md)。
