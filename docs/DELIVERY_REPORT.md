# PROJECT 01｜F4 Final Release 交付报告（v2.0.0）

## 1. 项目最终交付范围

本项目为基于开源起点 [voyager-jhk/DeterministicMatchingEngine](https://github.com/voyager-jhk/DeterministicMatchingEngine) 二次开发的 **C++17 确定性低延迟撮合引擎与行情研究基础设施**，保留 MIT License 与来源说明。交付范围严格限定在既定 M1/M2/M3、Batch A/B、S2 与 F1–F4 工程范围内：

- 单品种确定性限价订单簿/撮合核心、对象池、开放寻址索引、价格层池、PriceLadder、侵入式 FIFO、确定性 Command/Event、两阶段资源所有权移动与强异常安全；
- V2 多品种 `TradingEngine`/`MarketManager`、事件输出契约、Journal/Audit/Replay、单品种与多品种 Snapshot、AsyncLogger、Monitor、盘前风控教学包装、IOC/Post Only；
- Journal 接受后的模拟公开行情投影、编码/队列/解码/SequenceTracker/独立 `MarketDataBook` 本地簿及 STALE/检查点边界；
- ITCH 5.0 合成离线解析/完整性校验/可见簿重建实验模块；
- 完整 CTest 验证、差分/故障注入/资源生命周期测试、ASan/UBSan/TSan/Allocation Instrumentation/CI、正式核心基准与 V2 F3 系统基线；
- 最终 README、正式工程文档、历史归档、精简 F3/F4 验收证据与正式封板版本 v2.0.0。

未新增业务功能、订单类型、真实交易所接入、真实 Nasdaq 数据、UDP、多线程撮合、NUMA、生产级 WAL、高可用复制、全域 OOM 改造或撮合核心重写。

## 2. 当前正式版本

- 正式版本：**v2.0.0**（annotated tag，指向本交付提交）
- 最终业务源码提交：`c6bd742e004b8b871bd3c332039ee18acb05bb8c`
  （`fix: correct partial-fill benchmark state and PriceLadder brace construction`）
- F3 正式验收源码提交：`b8cc63804c71f04f86863eb6a9804e60c45093c5`
- F4 基线历史提交：`f3757792ca8573445225b2c22c05c602acf9c9fe`
- 分支：`main`；仓库：`git@github.com:wangwangscodeheart/New-Version-Low-Latency-Matching-Engine-Engineering-.git`

## 3. 完成的核心功能

- 价格优先、同价 FIFO、部分/跨档成交、撤单、tick/lot/价格区间/数量/重复 ID 校验与明确拒因；
- `ObjectPool<Order>`、`FixedOrderIndex`、`LimitLevelPool`、`PriceLevelStore`、`PriceLadder`（区间内密集索引 + map 价格层兜底）；
- 确定性 `Command`/`EngineEvent`、事件序号/索引/优先级序列、事件批次预留与输出契约（拒收续送、异常 FAILED）；
- GTC / IOC / Post Only，可选 `PreTradeRisk` 包装；
- 多品种 `MarketManager`/`TradingEngine`、CommandJournal/Audit/Replay、单品种/多品种 Snapshot、AsyncLogger、Monitor；
- 模拟公开行情闭环：Journal 接受后投影 → 编码 → 有界整批队列 → 解码 → 独立本地簿，gap/STALE 与内存检查点恢复；
- ITCH 合成 BinaryFILE/typed 解码/元数据/可见簿重建/可选 SHA-256 与 gzip 完整性检查；
- 强异常安全两阶段移动：`OrderBook`/`PriceLadder`/`FixedOrderIndex`/`PriceLevelStore`/`ObjectPool`，moved-from 合法契约与资源平衡；
- 可验证恢复与工程化基准/CI。

## 4. 最终架构

最终架构见 [ARCHITECTURE](ARCHITECTURE.md)：Command → 可选 PreTradeRisk → TradingEngine → MarketManager → per-symbol OrderBook（PriceLadder/PriceLevelStore/LimitLevelPool/FixedOrderIndex/ObjectPool）→ 撮合/撤单 → EngineEvent/SystemEvent → EventDispatcher（Audit/Monitor/AsyncLogger/Strategy）及 Journal → CommittedCommandSink/PublicFeedPublisher → 有界队列 → FeedDecoder/Gateway → SequenceTracker → 独立 MarketDataBook；Replay/Snapshot 与离线 ITCH 模块独立并列。

## 5. 核心性能数据（F4 官方最终基准）

独立干净 Release 构建，事件记录关闭，5 独立进程 × 每进程 7 次测量，取跨进程中位数，保留全部轮次；`matching_engine_benchmarks` 全部 5/5 进程退出 0，11 个场景完整输出，矩阵 checksum 5/5 一致（`17196510808551846197`）。环境：Intel i7-14650HX（16 核/24 线程）、16 GB、Windows 11、MSVC 19.44 Release `/O2 /DNDEBUG /MD`、Balanced 电源计划、未固定亲和性。批量平均 ns/order 不是 P99。

| 场景 | 跨进程中位数 ns/order | 5 进程最小–最大 |
|---|---:|---:|
| `same_price_existing_level` | 47.768 | 42.926–52.885 |
| `multiple_existing_levels` | 45.585 | 40.184–54.934 |
| `new_price_level` | 86.470 | 84.980–90.050 |
| `immediate_match` | 45.341 | 37.547–46.655 |
| `four_level_sweep` | 182.960 | 168.950–195.670 |
| `partial_fill` | 40.611 | 38.902–42.795 |
| `cancel_middle` | 30.150 | 28.100–31.067 |
| `cancel_last_level` | 56.530 | 55.500–56.800 |
| `duplicate_reject` | 10.648 | 9.750–10.809 |
| `invalid_reject` | 10.679 | 10.042–11.066 |
| `pool_exhausted` | 14.482 | 14.032–14.807 |

全部原始输出/汇总/环境：`docs/validation/2026-12-16-f4/evidence/perf/`。F3 历史诊断副本与失败红灯证据保留在 `docs/validation/2026-12-16-f3/`，未删除、未改写。

## 6. V2 性能数据及来源版本

V2 正式基线来自 F3（源码内容对应 `b8cc638`，测量二进制内嵌 pre-commit git commit `c930e84`；F4 只改 PriceLadder staging 构造签名与 benchmark 断言，不改变 V2 业务/热路径/测量设施，F4 已运行 `BENCHMARK_SMOKE=ON` 的 V2 benchmark smoke 退出 0）。口径：事件开启，5 独立进程，每场景 60,000 操作；批量平均与逐笔采样分列，采样时钟约 100 ns 粒度，P95 现有工具未测；括号为跨进程范围。

| 场景 | 批量平均 ns/op | 吞吐 ops/s | 采样 P50 / P99 ns |
|---|---:|---:|---:|
| `core_pre_resolved_instrument` | 52.68 (49.83–66.87) | 18,981,335 (14.95M–20.07M) | 100 / 200 |
| `core_plus_routing` | 53.29 (52.27–56.27) | 18,764,660 (17.77M–19.13M) | 100 / 200 |
| `dispatcher` | 135.58 (133.19–165.43) | 7,375,628 (6.05M–7.51M) | 100 / 300 |
| `dispatcher_monitor` | 185.16 (182.91–208.50) | 5,400,832 (4.80M–5.62M) | 200 / 300 |
| `dispatcher_async_logger` | 559.97 (543.11–598.02) | 1,785,799 (1.67M–1.84M) | 300 / 1,600 |
| `dispatcher_async_journal` | 386.49 (380.74–390.69) | 2,587,423 (2.56M–2.63M) | 300 / 1,100 |
| `full_v2` | 829.38 (811.66–860.69) | 1,205,718 (1.16M–1.23M) | 600 / 1,900 |
| `journal_public_feed_sync` | 646.76 (644.67–658.20) | 1,546,165 (1.52M–1.55M) | 600 / 1,400 |
| `full_v2_public_feed_sync` | 1,150.11 (1127.35–1193.83) | 869,486 (837.6k–887.0k) | 900 / 2,600 |
| `full_v2_public_feed_burst16` | 1,117.28 (1106.63–1141.37) | 895,035 (876.1k–908.0k) | 9,200 / 68,400 |

公开行情峰值 pending：sync 1 batch / 2 msgs / 112 bytes；burst16 14 batches / 18 msgs / 856 bytes；Journal 边界为 `async_acceptance_not_durable`；分配未在延迟运行中测量，独立探针 run 阶段成功 C++ new 调用约 27 万–44 万/场景（仅调用线程，非总堆/非零分配）。完整表、边界与分配数据见 [BENCHMARK](BENCHMARK.md) 与 [F3 报告](validation/2026-12-16-f3/F3_REPORT.md)。

## 7. F3 1000 万命令差分验证（历史验收）

- F3 在源码 `b8cc638` 上运行 `matching_engine_differential_tests --seeds 100 --commands 100000 --seed-base 0xD1FF0000`（generator `enum_boundary_v2`）：**100 种子 × 100,000 = 10,000,000 条命令通过**，退出码 0，0 失败/0 超时；逐命令比较业务状态/事件/FIFO/不变量，每 25 条与最终状态核对完整订单簿；证据见 `docs/validation/2026-12-16-f3/evidence/logs/differential-10m.log`（归档于 F3 证据目录）。
- 本轮 F4 新运行回归为 100 种子 × 10,000 = 1,000,000 条命令通过（`docs/validation/2026-12-16-f4/evidence/logs/differential-1m.log`）；不将 F3 的 10M 结果冒充 F4 新运行，也不机械重复 10M。

## 8. F4 当前验证结果

- **修复验证**：官方 `matching_engine_benchmarks` 未修改构建 5/5 进程完整运行退出 0，全部 11 场景输出且 checksum 一致；`PriceLadder({min,max,tick})` 花括号构造回归通过（新增 unit 测试），公共 `PriceLadderConfig`/默认构造、moved-from 单槽、两阶段 staging/swap 与对象布局/热路径保持。
- **Windows 正确性矩阵**：Debug gzip OFF/ON 各 **44/44**；Release gzip OFF/ON 各 **44/44**；ASan gzip OFF 全量 **44/44**；Release NRVO-off 全量 **44/44**（replay 20 failpoints vs 普通 17，额外 3 次移动 staging 分配）；OrderBook Move / PriceLadder / ObjectPool / Allocation Failure 专项通过（Release book_move 3 点、资源平衡 35/35、Debug 11 点、116/116）；Benchmark Smoke 退出 0；Allocation Instrumentation **2/2**。
- **Linux GitHub Actions（源码提交 `c6bd742`）**：Release gzip OFF/ON 成功；ASan+UBSan gzip OFF/ON 成功；TSan 异步组件专项成功；Allocation Instrumentation 成功；Benchmark Smoke 成功；手动 `differential-stress` 在 push 事件 skipped（未触发）。
- 原始 CTest XML/日志/环境/源码指纹/基准结果见 `docs/validation/2026-12-16-f4/evidence/`。

## 9. Batch B 最终验收结论

Batch A、S2-A、S2-C1、S2-B2、S2-C2 以及 F2 D1–D4 均已在 F2/F3 关闭并最终验收；**Batch B：ACCEPTED（在已接受平台限制范围内）**。F4 未重新开启已接受限制，也未扩展新批次。

## 10. 已修复缺陷

- **F2 阶段（F3 已验证关闭）**：整簿移动所有权/指针稳定性与移动异常安全（D1）、价格层/订单池/索引/store 绑定偏移（D2）、moved-from 契约与零容量索引/单槽 ladder 边界（D3）、Replay 正常与 NRVO-off 真实移动路径/失败清理（D4）；对象布局保持 `OrderBook=384 align=8`。
- **F4-A**：`benchmarks/perf.cpp` `partial_fill` 断言由错误的 `active_order_count()==matching_operations` 改为按工作负载推导的 `ceil(N/2) = (N+1)/2`（100,000→50,000；奇数规模静态验证），并在计时区间外补充不变量/BBO/剩余订单数量/剩余总量/首单 ID 与剩余量验证；未改工作负载、次数、计时、统计与撮合逻辑。
- **F4-B**：`PriceLadder` 私有 staging 构造从聚合 `EmptyForMove{config}` 改为显式双参数标签 `(EmptyForMove, const PriceLadderConfig&)`，同步 `OrderBook` 移动初始化调用；恢复 `PriceLadder({min,max,tick})` 合法构造，新增 unit 回归；保留默认/显式配置/移动构造强异常保证与单槽 moved-from 配置，不改变对象布局、热路径分配/间接访问或极值校验。

## 11. 剩余平台限制

- 不是生产交易所；不支持真实交易所网络接入；未完成真实 Nasdaq ITCH 市场数据验收（仅合成验证）；不支持生产级 WAL；不支持完整断电一致性；不支持生产级高可用；当前单写者撮合；不宣称全系统零分配；不宣称任意 OOM 可恢复；MSVC Debug `_ITERATOR_DEBUG_LEVEL=2` STL 内部代理 OOM 可能终止进程；不提供生产级端到端延迟 SLA。
- 其他已接受边界：`PreTradeRisk` 可绕过且无完整账户核算；Monitor 无运行时分位数；AsyncLogger 非持久化/无并发 stop 等待协议；Audit 非原子文件；公开行情为进程内合成闭环；V2 P95 未测；分配探针仅调用线程；替换 `new/delete` 的故障测试对 ASan 分配族覆盖有限；TSan 仅异步子集。详见 [CURRENT_LIMITATIONS](CURRENT_LIMITATIONS.md)。

## 12. 已确认业务源码版本与证据路径

- 最终业务源码版本：`c6bd742e004b8b871bd3c332039ee18acb05bb8c`（相对 F3 `b8cc638` 仅修改 `benchmarks/perf.cpp`、`src/price_ladder.hpp`、`src/orderbook.hpp` staging 调用、`tests/unit_tests.cpp` 回归；无撮合业务语义/热路径/布局改动）。
- 最终验收与机器可读摘要：`docs/validation/2026-12-16-f4/FINAL_ACCEPTANCE_SUMMARY.json`、`docs/validation/2026-12-16-f4/evidence/`。
- F3 历史验收：`docs/validation/2026-12-16-f3/F3_REPORT.md`、`F3_SUMMARY.json`、`evidence/`（原样保留）。
- 历史归档：`docs/archive/README.md`（M1/M2/M3、Batch/S2/F1–F3 历史报告、旧 validation 证据与 checksums 保持可校验；原路径可由 Git 历史追溯）。
- 历史与现行性能原始数据：`benchmarks/results/`。
- 正式工程文档：`README.md`、`docs/ARCHITECTURE.md`、`docs/BENCHMARK.md`、`docs/TESTING.md`、`docs/RECOVERY.md`、`docs/CURRENT_LIMITATIONS.md`、`docs/DELIVERY_REPORT.md`。

## 13. GitHub Actions 状态

- 最终业务源码提交 `c6bd742` 的 GitHub Actions run `49797447441`（[链接](https://github.com/wangwangscodeheart/New-Version-Low-Latency-Matching-Engine-Engineering-/actions/runs/49797447441)）：整体 **completed / success**。
  - `release (OFF)` / `release (ON)`：success
  - `address-undefined-sanitizers (OFF)` / `(ON)`：success
  - `thread-sanitizer`：success（异步组件专项子集，非完整引擎并发验证）
  - `allocation-instrumentation`：success
  - `benchmark-smoke`：success
  - `differential-stress`：skipped（push 事件；手动触发；F3 10M 本地通过）
- 最终交付文档/治理提交仅包含文档与归档（不改变源码），按同源码配置触发 CI 校验后正式打 Tag；完整源码 CI 以 run `49797447441` 及最终交付提交对应运行记录为准。

## 14. 最终封板结论

所有封板门禁满足：

- F2 D1–D4 已关闭；Batch B 已验收；F3 证据完整保留；
- 官方 `matching_engine_benchmarks` 全部场景运行退出 0，正式最终性能证据已建立；
- `PriceLadder` 构造歧义已修复并新增回归测试；
- F4 最终回归（Windows 四配置 + ASan 全量 + NRVO-off + 专项 + Benchmark Smoke + Allocation Instrumentation）通过；
- 最终源码 CI 成功；性能口径真实；已知限制明确；历史证据可追溯且 checksums 保持；仓库入口清晰；正式提交已推送；工作区干净；annotated Tag `v2.0.0` 已创建并推送。

**FINAL RELEASE — PASS**

**PROJECT 01 SEALED**
