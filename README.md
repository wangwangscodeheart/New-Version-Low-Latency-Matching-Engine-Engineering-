# 老大｜确定性低延迟撮合引擎与行情研究基础设施（v2.0.1）

## 1. 项目简介

本项目是一个基于成熟开源项目二次开发的 **C++17 确定性低延迟撮合引擎与行情研究基础设施**。项目起点为 [voyager-jhk/DeterministicMatchingEngine](https://github.com/voyager-jhk/DeterministicMatchingEngine)，保留原项目 MIT License 与来源说明；本仓库面向 C++ 量化开发、低延迟交易基础设施和高性能系统工程岗位，重点展示在已有系统上完成正确性补强、异常安全设计、可验证恢复链路、系统链路基准与工程验收的能力，不包装为从零原创。

当前正式交付版本为 **v2.0.1**（在 v2.0.0 基础上完成全量源码终审、需求追溯、跨模块契约验证与正确性补强；v2.0.0 的正式封板提交、Tag 与历史证据完整保留）。本轮终审结论与证据见 [v2.0.1 终审报告](docs/validation/v2.0.1-final-audit/FINAL_SOURCE_AUDIT.md)。系统给出一条可运行、可测试、可回放的工程链路：

- 单品种确定性 `OrderBook` 撮合核心（价格优先、同价 FIFO、撤单、IOC/Post Only、盘前风控可选包装）；
- 多品种 `TradingEngine` / `MarketManager` 路由与统一事件信封；
- 整命令 `CommandJournal`、`Audit`、`Replay`、单品种/多品种 `Snapshot`、`AsyncLogger`、`Monitor`；
- Journal 接受后的模拟公开行情投影、二进制编码、有界队列、`FeedDecoder` 与独立 `MarketDataBook` 本地簿；
- 离线 Nasdaq ITCH 5.0 合成解析/完整性校验/可见簿重建实验模块（仅合成验证）；
- CTest 自动化验证、故障注入、差分测试、ASan/UBSan/TSan、分配探针与可复现正式基准。

工程边界：这不是生产交易所，不接入真实交易所网络，不提供生产级 WAL、完整断电一致性、高可用复制、多线程撮合或生产级端到端延迟 SLA。

## 2. 核心性能与可靠性成果

所有性能数字均来自 `Release` 构建并注明口径。**批量平均 ns/order 不是 P99 延迟**；采样延迟与吞吐、分配计数分开报告。

### 2.1 核心撮合（事件记录关闭，v2.0.1 最终基准，10 独立进程 × 每进程 7 次）

最终 v2.0.1 源码的官方 `matching_engine_benchmarks` 完整执行并退出 0（10/10 独立进程，其中前 5 个为规定矩阵、后 5 个用于稳定性复核），跨进程取进程中位数，记录全部轮次（原始输出见 [v2.0.1 终审证据](docs/validation/v2.0.1-final-audit/evidence/perf/)）。环境：Intel i7-14650HX（16 核 / 24 线程）、16 GB、Windows 11 10.0.26300、MSVC 19.44 Release `/O2 /DNDEBUG /MD`、Balanced 电源计划、未固定亲和性。同机同 flags 构建的 v2.0.0 基线对照与完整 5 进程历史表见 [BENCHMARK](docs/BENCHMARK.md)；撮合热路径源码未改动，各场景差异均在进程波动范围内。

| 场景 | 批量平均 ns/order（v2.0.1 跨进程中位数） | 10 进程最小–最大 |
|---|---:|---:|
| 已有价格层挂单 `same_price_existing_level` | **45.15** | 39.81–50.08 |
| 已有多个价格层挂单 `multiple_existing_levels` | **45.52** | 40.29–49.02 |
| 新建价格层挂单 `new_price_level` | **87.02** | 86.34–96.68 |
| 立即成交 `immediate_match` | **40.45** | 38.33–48.69 |
| 一笔扫四档 `four_level_sweep` | **171.20** | 161.02–223.25 |
| 部分成交 `partial_fill` | **38.96** | 37.29–44.54 |
| 中间订单撤单 `cancel_middle` | **29.96** | 25.54–44.95 |
| 最后价格层撤单 `cancel_last_level` | **57.12** | 56.32–59.30 |
| 重复单拒绝 `duplicate_reject` | **10.53** | 10.09–10.85 |
| 非法单拒绝 `invalid_reject` | **10.32** | 9.76–10.91 |
| 池耗尽拒绝 `pool_exhausted` | **14.32** | 14.04–16.07 |

口径：`benchmarks/perf.cpp` hot-path matrix，每进程 7 次重复取中位数，10 个全新独立进程，矩阵 checksum 全部一致（`17196510808551846197`）。v2.0.0 原始 F4 5 进程表（跨进程中位数 47.77 / 45.59 / 86.47 / 45.34 / 182.96 / 40.61 / 30.15 / 56.53 / 10.65 / 10.68 / 14.48 ns/order）保留在 [BENCHMARK](docs/BENCHMARK.md) 与 [F4 证据](docs/validation/2026-12-16-f4/)。历史 `e4d59e2` 数据仅作为历史证据保留，不做虚假精确百分比对比。

### 2.2 V2 系统链路（事件开启，v2.0.1 最终复验）

v2.0.1 最终源码执行 5 独立进程 V2 系统链路基准（每场景 60,000 操作、单线程单写者），并与同机同 flags 的 v2.0.0 基线对照；两版本 legacy/public checksum 一致（`16435168435000393696` / `7785771781741965248`）。P50/P99 来自逐笔采样（Windows 时钟约 100 ns 粒度），P95 未由现有工具输出。完整表、v2.0.0 对照与队列/分配边界见 [BENCHMARK](docs/BENCHMARK.md)。

| 典型场景 | 批量平均 ns/op（中位数） | 吞吐 ops/s | 采样 P50 / P99 ns |
|---|---:|---:|---:|
| `core_pre_resolved_instrument` | 51.93 | 19.26 M | 100 / 200 |
| `dispatcher` | 137.69 | 7.26 M | 100 / 200 |
| `dispatcher_monitor` | 183.82 | 5.44 M | 200 / 300 |
| `dispatcher_async_logger` | 556.49 | 1.80 M | 400 / 1,500 |
| `dispatcher_async_journal` | 392.64 | 2.55 M | 300 / 1,100 |
| `full_v2` | 858.70 | 1.16 M | 600 / 1,900 |
| `journal_public_feed_sync` | 655.87 | 1.52 M | 600 / 1,400 |
| `full_v2_public_feed_sync` | 1,165.85 | 0.86 M | 900 / 2,600 |
| `full_v2_public_feed_burst16` | 1,121.89 | 0.89 M | 9,000 / 68,800 |

公开行情链路为进程内合成模拟闭环（60,000 命令 / 67,500 消息 / 3,210,000 wire bytes）；Journal 计时仅到进程内整命令接受（非持久化 WAL/非 fsync）。v2.0.1 独立分配探针（仅调用线程成功 C++ `new`，不计时、不含 worker/总堆）run 阶段公开场景仍约 27 万–44 万次调用，因此**不宣称全系统零分配**；事件分发发布的输入校验未引入分配。

### 2.3 可靠性与测试成果

- **确定性**：整数价格、显式 `CommandSequence`/`EventIndex`/`PrioritySequence`，相同输入重建相同订单簿状态与事件流。
- **差分验证**：v2.0.1 最终源码重新执行 100 种子 × 100,000 命令 = **10,000,000 条确定性命令** 通过（`seed_base=0xD1FF0000`，`enum_boundary_v2`，逐命令与 Reference Engine 对照，退出 0）；F3/F4 历史差分结果与证据保留。
- **Windows 最终矩阵（v2.0.1，MSVC）**：Debug gzip OFF/ON 各 **44/44**；Release gzip OFF/ON 各 **44/44**；ASan gzip OFF 全量 **44/44**；Release NRVO-off 全量 **44/44**；Allocation Instrumentation 全量 **46/46**（含 2 个探针测试）；Benchmark smoke 退出 0；正式核心基准 10/10 进程退出 0。
- **Linux CI 实际覆盖（GitHub Actions，最终源码提交 `d737686` run `49811032993`）**：Release gzip OFF/ON 全量、ASan + UBSan gzip OFF/ON 全量、TSan 异步组件专项子集（async logger / async journal / command journal / monitor）、Benchmark Smoke、Allocation Instrumentation 全部 success；手动 `differential-stress` 在 push 事件 skipped，本轮 10M 由本地最终源码重新执行通过。ASan/UBSan/TSan 覆盖范围不同，TSan 子集不代表多线程撮合已实现或验证；记录见 [DELIVERY_REPORT](docs/DELIVERY_REPORT.md) §10。
- **异常安全与移动契约**：`OrderBook`/`PriceLadder`/`FixedOrderIndex`/`PriceLevelStore`/`ObjectPool` 两阶段移动、staging 失败不修改源对象、提交阶段 no-throw swap、移动后源对象合法 `FAILED`/单槽配置，所有故障注入点资源平衡；`FixedOrderIndex` 公开构造对溢出容量明确抛 `length_error`（不再回绕或死循环）。
- **v2.0.1 终审补强**：Replay 完整品种集合与逐字段状态验证、行情 Checkpoint 保留序号初始化语义、Snapshot 保持 `InstrumentId` 注册顺序映射、`PreTradeRisk` 非法配置/非法 Side/TIF 校验、订阅对象禁止移动与临时派发安全重检、`EventDispatcher` 非法枚举/载荷类型边界校验；详见 [终审报告](docs/validation/v2.0.1-final-audit/FINAL_SOURCE_AUDIT.md)。

## 3. 系统架构图

```mermaid
flowchart LR
    CMD["Command<br/>NewOrder / Cancel"] --> RISK["可选 PreTradeRisk"]
    RISK --> TE["TradingEngine<br/>事件批次/输出契约"]
    TE --> MM["MarketManager<br/>多品种路由"]
    MM --> OB["OrderBook per symbol<br/>PriceLadder + PriceLevelStore<br/>LimitLevelPool + FixedOrderIndex + ObjectPool"]
    OB --> MATCH["价格时间优先撮合 / 撤单<br/>订单与成交事件"]
    MATCH --> EVT["EngineEvent / SystemEvent"]
    EVT --> ED["EventDispatcher"]
    ED --> AUD["Audit"]
    ED --> MON["Monitor"]
    ED --> LOG["AsyncLogger"]
    ED --> STR["Strategy（示例）"]
    EVT --> CJ["CommandJournal<br/>整命令接受（非 durable）"]
    CJ --> SINK["CommittedCommandSink"]
    SINK --> PFP["PublicFeedPublisher / FeedEncoder"]
    PFP --> Q["有界整批队列"]
    Q --> GW["FeedGateway / FeedDecoder"]
    GW --> ST["SequenceTracker"]
    ST --> MDB["Independent MarketDataBook<br/>独立本地行情簿"]
    CJ --> REP["Replay / Snapshot"]
    ITCH["ITCH 离线合成解析 / 完整性检查 / Rebuild"] --> MDB
```

说明：撮合核心保持单写者、单调用线程；`AsyncLogger`/`AsyncJournal` 仅 I/O 异步；公开行情是选择启用的进程内模拟链路，不是网络协议或交易所接入；ITCH 为离线合成数据解析/重建，不送入撮合 `OrderBook`。更多细节见 [ARCHITECTURE](docs/ARCHITECTURE.md)。

## 4. 核心技术设计

- **价格时间优先**：买价高优先、卖价低优先、同价按到达 FIFO；价格使用整数强类型避免浮点键误差；被动单价格成交。
- **固定容量 `ObjectPool`**：预分配订单槽位，运行时 O(1) 分配/回收，槽位地址稳定；支持移动转移存活槽位与源对象销毁后目标继续存活。
- **开放寻址订单索引 `FixedOrderIndex`**：基于幂次容量和探测的 ID→`Order*` 映射，支持 `prepare_insert`/`commit_insert` 两阶段、重复/满/删除与零容量 moved-from 安全路径。
- **`LimitLevelPool`**：共享价格层对象池，支持借出/回收与外部空层归还校验；承载每档总数量和侵入式订单链表。
- **`PriceLadder`**：配置区间内密集 `LimitLevel*` 索引，区间外由 `std::map` 价格层存储兜底；支持极值配置校验、单槽合法 moved-from 配置与两阶段移动。花括号初始化 `PriceLadder({min,max,tick})` 与显式 `PriceLadderConfig` 构造均为合法形式。
- **侵入式 FIFO**：`Order` 内嵌前后指针，同价队列 O(1) 入队/摘除；`Order::parent_level` 直接定位所属价格层。
- **确定性 Command / Event**：`NewOrderCommand`/`CancelOrderCommand` 输入，`TradeEvent`/`OrderRestedEvent`/`OrderCancelledEvent`/`OrderRejectedEvent` 输出；支持 GTC、IOC、Post Only 与明确拒因。
- **事件输出契约**：`OrderBook::process(command, sink)` 单命令事件批次预留有界容量；sink 拒收时保留待发后缀并阻断该簿新命令，`OrderBook::retry_pending_events(sink)` 仅向同一逻辑输出流续送后缀、不重新撮合。`TradingEngine` 的 Committed Sink 拒收时返回 `OUTPUT_BLOCKED`/`event_output_complete=false`、中止当前 Journal 组并进入 FAILED，阻断后续命令与快照；`TradingEngine` 本身不提供 `retry_pending_events()` 接口，OrderBook 层重试能力不能表述为引擎级重试。sink 回调抛异常进入 FAILED，禁止自动重试与快照。
- **Snapshot / Replay**：单品种与多品种一致性快照（版本、checksum、临时文件与原子替换/占位）、Journal 后缀 Replay 与状态核对；CSV/整命令 Journal 不是生产级 WAL。
- **多品种管理**：`MarketManager` 维护独立 `OrderBook`、品种配置、策略/风控事件路由；事件统一带序列、索引和品种标识。
- **两阶段资源所有权转移**：`OrderBook` 移动前置检查、O(1) staging 分配、no-throw swap 提交，失败保持源对象不变，成功移动保留池地址/FIFO/索引/价格层/事件游标与不变量，移动后源对象为合法 `FAILED` 空簿。
- **模拟公开行情与独立本地簿**：Journal 整命令接受后投影公开消息 → 编码 → 有界整批队列 → 解码 → `SequenceTracker` 检测 gap/重复/乱序 → 独立 `MarketDataBook`；缺口/业务应用失败置 STALE，支持内存检查点恢复；不污染撮合 `OrderBook`。
- **ITCH 离线解析与重建**：BinaryFILE 流读取、22 类合成 typed 消息、元数据会话、可见簿重建、可选单遍 SHA-256/gzip 完整性校验与合成检查入口；未下载真实市场数据。

## 5. 工程正确性与测试

- **Reference Differential Testing**：`matching_engine_differential_tests` 以确定性 seed 生成命令，逐命令比较 Reference Engine 的业务状态、事件、FIFO 顺序与不变量，每 25 步及最终比较完整盘口；CTest 默认 25×4,000，命令行支持 `--seeds`、`--commands`、`--seed-base` 重放最短失败前缀。
- **故障注入与异常安全**：`allocation_failure_tests` 在未修改 STL 分配点注入 `bad_alloc`，验证强异常保证、staging 清理、资源平衡、moved-from 契约与 `--book-move-only` / `--price-ladder-validation-only` 专项；`order_pool_tests` 验证槽位生命周期、重复/外来归还拒绝与移动后簿操作；`native_allocation_tests` 验证外部簿/重建路径故障。
- **资源生命周期与事件契约**：ObjectPool/LimitLevelPool/FixedOrderIndex/PriceLadder/OrderBook 移动与析构测试；OrderBook 事件批次预留/sink 拒收续送、TradingEngine 输出阻断与 FAILED、Journal 整组接收、Snapshot/Replay 一致性测试；订阅对象不可移动与临时派发销毁订阅者生命周期回归（ASan）。
- **自动化验证**：CTest 44 项默认测试覆盖撮合、事件、Journal/Audit/Replay、异步日志、Monitor、行情数据、策略、风控、Feed/PublicFeed、ITCH、Snapshot、容量与 Demo 集成；`.github/workflows/ci.yml` 在 Linux runner 执行 Release OFF/ON、ASan+UBSan OFF/ON、TSan 异步子集、Benchmark Smoke、Allocation Instrumentation，并保留手动 1000 万差分压力入口。
- **口径诚实**：故障注入测试中两个替换 `new/delete` 的独立程序对 ASan 分配族诊断覆盖有限，已在限制中说明；CI smoke 只证明可运行，不作为性能验收；合成行情不等于真实市场数据验收。

## 6. 构建与运行

以下命令均与仓库 CMake 目标/CI 配置一致。Windows 请从 Visual Studio x64 Native Tools（`vcvars64.bat`）环境运行，并确保已安装 CMake、Ninja（或使用 Visual Studio 生成器）；Linux/macOS 使用系统 C++17 编译器与 Ninja。

### 6.1 构建与测试（默认 gzip OFF）

```bash
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
ctest --test-dir build/release --output-on-failure
```

Windows PowerShell 等价示例（在 `vcvars64.bat` 环境）：

```powershell
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
ctest --test-dir build/release --output-on-failure
```

如需使用 MSVC 地址 sanitizer 全量验证：

```bash
cmake -S . -B build/asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DENABLE_ASAN=ON
cmake --build build/asan
ctest --test-dir build/asan --output-on-failure
```

GCC/Clang 可追加 `-DENABLE_UBSAN=ON`，异步组件专项可配置 `-DENABLE_TSAN=ON`；MSVC 不支持 TSan。可选 gzip 输入默认关闭，开启时需要系统已安装 zlib（`find_package(ZLIB REQUIRED)`，可用 `-DZLIB_INCLUDE_DIR=... -DZLIB_LIBRARY=...` 指向本机 zlib）：

```bash
cmake -S . -B build/release-zlib -G Ninja -DCMAKE_BUILD_TYPE=Release -DENABLE_ZLIB_INPUT=ON
cmake --build build/release-zlib
```

### 6.2 运行 Demo、测试与 Benchmark

```bash
./build/release/matching_engine_demo
./build/release/matching_engine_v2_demo
./build/release/matching_engine_benchmarks
./build/release/matching_engine_v2_benchmarks
```

Windows 下将路径改为 `.\build\release\matching_engine_demo.exe` 等。Benchmark smoke（CI 使用的小负载）：

```bash
cmake -S . -B build/benchmark-smoke -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DBENCHMARK_SMOKE=ON
cmake --build build/benchmark-smoke --target matching_engine_v2_benchmarks
./build/benchmark-smoke/matching_engine_v2_benchmarks
```

独立分配探针（非 sanitizer Release，不与延迟测量混合）：

```bash
cmake -S . -B build/alloc -G Ninja -DCMAKE_BUILD_TYPE=Release -DENABLE_ALLOCATION_PROBE=ON
cmake --build build/alloc --target matching_engine_allocation_meter_tests matching_engine_public_feed_allocations
ctest --test-dir build/alloc --output-on-failure -R "^matching_engine_(allocation_meter|public_feed_allocations)$"
```

确定性差分回归与压力：

```bash
./build/release/matching_engine_differential_tests
./build/release/matching_engine_differential_tests --seeds 100 --commands 100000 --seed-base 0xD1FF0000
```

Linux 硬件性能采集可使用仓库脚本（需 `perf`/`lscpu`）：`bash scripts/run_perf_linux.sh`；Windows 多进程基准采集可使用 `scripts/run_benchmark_windows.ps1`。脚本会生成新的隔离结果目录，不覆盖历史证据。

合成行情生成器示例：

```bash
./build/release/matching_engine_market_data_generator synthetic_market_data.csv 100 20260731
```

## 7. 当前限制

- **不是生产交易所**：仅用于学习、研究、工程验证与面试展示，不管理真实资金，不提供交易所级合规/风控/清算能力。
- **不支持真实交易所网络接入**：无真实交易所协议、UDP 组播、网络重传/外部快照服务或交易所行情接入。
- **未完成真实 Nasdaq ITCH 市场数据验收**：ITCH 相关实现全部使用项目自造合成字节/消息，未下载或提交真实 Nasdaq 数据；合成解析/重建不等于真实交易日或完整业务验收。
- **不支持生产级 WAL**：Journal 保存可重放命令/事件并提供整命令接受边界，但无 CRC、fsync/durable 水位、复制或断电恢复协议；Journal 接受不等于磁盘持久化。
- **不支持完整断电一致性**：Snapshot/恢复覆盖逻辑文件、校验、临时文件与提交顺序，但未完成强杀/断电/文件系统损坏的完整一致性验收。
- **不支持生产级高可用**：无主备复制、共识、跨设备原子替换、故障切换或自动 GC/运维控制面。
- **当前为单写者撮合**：`OrderBook` / `TradingEngine` / `MarketManager` 在同一调用线程路由撮合；`AsyncLogger`/`AsyncJournal` 仅异步 I/O，不是并行撮合。
- **不宣称全系统零分配**：订单与价格层对象池预分配，但 `std::map` 价格节点、事件/队列/编码器/解码器/监控/日志路径仍可能分配；独立探针仅统计调用线程成功 C++ `new`，不含 worker/CRT/总堆/峰值。
- **不宣称任意 OOM 可恢复**：已对指定分配点与移动路径做故障注入和清理验证，但不等于全系统任意分配点 OOM 均可恢复；MSVC Debug `_ITERATOR_DEBUG_LEVEL=2` 下 STL 容器内部代理分配可能直接终止进程（已接受平台限制）。
- **不提供生产级端到端延迟 SLA**：性能数字为指定机器/Release/固定口径的工程基线；Windows Balanced 未绑核存在明显波动；V2 采样时钟约 100 ns 粒度，P95 未输出；`TSan` 仅异步子集，MSVC 仅 ASan 且替换 `new/delete` 的故障程序覆盖有限。
- **风控/监控为教学骨架**：`PreTradeRisk` 为可选上游包装器可被直接调用绕过；Monitor 每事件 mutex，仅保存运行统计，不是生产监控系统。v2.0.1 起 `PreTradeRisk` 构造拒绝 NaN/负金额限额，允许 0 限额与 `+inf`（无限制语义），负 `max_absolute_position` 按既有 ADR 保守全拒；非法 Side/TIF 订单返回 `INVALID_ORDER`。
- **v2.0.1 兼容性边界**：多品种 Snapshot manifest 按 `InstrumentId` 注册顺序写行以保持 ID 映射；v2.0.0 旧 manifest 按排序品种写行且未保存原始映射，加载时只能按文件中行顺序注册（无法恢复旧文件未保存的注册顺序）。旧 11 列 Journal 仍可重放，但缺少 outcome 记录时 `JournalReplayEngine::success()` 不会宣称完整验证成功。

## 8. 文档索引

正式工程文档（当前版本）：

- [ARCHITECTURE](docs/ARCHITECTURE.md)：系统架构、模块职责与数据流边界
- [BENCHMARK](docs/BENCHMARK.md)：最终核心基准、V2 基线、测量口径与历史对比边界
- [TESTING](docs/TESTING.md)：测试体系、F4 矩阵、故障注入与 CI 真实覆盖
- [RECOVERY](docs/RECOVERY.md)：Journal / Snapshot / Replay 恢复模型与边界
- [CURRENT_LIMITATIONS](docs/CURRENT_LIMITATIONS.md)：已接受限制与非目标
- [DELIVERY_REPORT](docs/DELIVERY_REPORT.md)：最终交付范围、版本、封板结论与验收索引

验收证据：

- [v2.0.1 最终源码终审报告](docs/validation/v2.0.1-final-audit/FINAL_SOURCE_AUDIT.md) / [审查账本](docs/validation/v2.0.1-final-audit/SOURCE_AUDIT_LEDGER.json) / [需求追溯](docs/validation/v2.0.1-final-audit/REQUIREMENTS_TRACEABILITY.json) / [最终验收摘要](docs/validation/v2.0.1-final-audit/FINAL_ACCEPTANCE_SUMMARY.json)
- [F3 最终独立验收与性能基线](docs/validation/2026-12-16-f3/F3_REPORT.md) / [F3 机器可读摘要](docs/validation/2026-12-16-f3/F3_SUMMARY.json)
- [F4 最终验收证据](docs/validation/2026-12-16-f4/evidence/) / [F4 最终验收摘要](docs/validation/2026-12-16-f4/FINAL_ACCEPTANCE_SUMMARY.json)
- [历史报告与原始证据归档](docs/archive/README.md)（M1/M2/M3、Batch/S2/F1–F3 历史文档与旧 validation 证据，原始路径可通过 Git 历史追溯）
- [历史与现行 Benchmark 原始数据](benchmarks/results/)（保留各版本真实记录）

## 9. License 与致谢

本项目沿用 [MIT License](LICENSE)（Copyright (c) 2025 Peiqi Li）。

初始代码与设计起点来自开源项目 [voyager-jhk/DeterministicMatchingEngine](https://github.com/voyager-jhk/DeterministicMatchingEngine)。感谢原作者提供可继续学习、审计和工程化验证的开源基础。本仓库在保留原许可证与来源说明的前提下完成后续修复、测试、文档与工程收口。
