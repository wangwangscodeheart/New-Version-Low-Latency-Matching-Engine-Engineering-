# 测试体系与最终验证（v2.0.1）

本文描述 v2.0.1 的测试结构、最终回归矩阵与验证边界；F4（v2.0.0）历史结果原样保留在后文。详细历史批次记录归档于 [docs/archive](archive/README.md)，F3 独立验收证据见 [F3 报告](validation/2026-12-16-f3/F3_REPORT.md)，F4 原始证据（CTest XML、日志、基准）见 [F4 证据](validation/2026-12-16-f4/evidence/)，v2.0.1 最终证据见 [v2.0.1 evidence](validation/v2.0.1-final-audit/evidence/)。

## 1. CTest 测试组成（默认 44 项）

- **核心撮合与规则**：`matching_engine_unit`（含 FIFO、部分/跨档成交、撤单、价格时间优先、不变量、Replay、盘口规则、价格层回退/极值/非法配置、**PriceLadder 花括号构造回归**、高频撤单复用、容量指标等）、`matching_engine_properties`、`matching_engine_order_types`（IOC/Post Only）。
- **Reference Differential**：`matching_engine_differential`，默认 25 个固定种子 × 4,000 命令，`enum_boundary_v2` 注入非法枚举边界；逐命令比较业务状态、事件、FIFO、不变量，每 25 步及最终状态比对完整盘口；支持 `--seeds/--commands/--seed-base`。
- **对象池/索引/移动/异常安全**：`matching_engine_order_pool`（ObjectPool 槽位、重复/外来归还、移动存活槽位转移、OrderBook 移动后成交/撤单/补满、FixedOrderIndex/PriceLadder moved-from 契约）、`matching_engine_allocation_failure`（新价格节点/事件批次/Journal 等定点 `bad_alloc`、清理与 FAILED 状态、`--book-move-only` 两阶段移动故障扫描）、`matching_engine_price_ladder_oom`（`--price-ladder-validation-only` 极值/非法配置）、`matching_engine_native_allocation`、`matching_engine_capacity_metrics`。
- **事件与输出契约**：`matching_engine_event_system`、`matching_engine_event_delivery`、`matching_engine_risk_engine`、`matching_engine_strategy`、`matching_engine_monitor`。
- **Journal / Replay / Snapshot**：`matching_engine_journal_replay`、`matching_engine_command_journal`、`matching_engine_async_journal`、`matching_engine_async_logger`、`matching_engine_snapshot`、`matching_engine_market_snapshot`、`matching_engine_market_manager`。
- **模拟公开行情 / 独立本地簿**：`matching_engine_public_feed`、`matching_engine_committed_handoff`、`matching_engine_feed_encoder`、`matching_engine_feed_gateway`、`matching_engine_public_feed_benchmark`（合成公开消息数/字节/队列高水位/逐批状态与生命周期）。
- **行情数据与合成数据**：`matching_engine_market_data`、`matching_engine_market_data_generator`。
- **ITCH 离线合成模块**：`matching_engine_itch_binary_reader`、`matching_engine_itch50_decoder`、`matching_engine_market_data_book_native`、`matching_engine_itch_book_rebuilder`、`matching_engine_itch50_metadata_decoder`、`matching_engine_itch_metadata_session`、`matching_engine_itch_trade_ledger`、`matching_engine_itch_session_validation`、`matching_engine_itch_report_session`、`matching_engine_itch_inspect` / `_help`、`matching_engine_sha256`、`matching_engine_streaming_gzip`（ON 验证正向解压/CRC/ISIZE，OFF 仅验证禁用拒绝，不冒充正向覆盖）、`matching_engine_itch_verified_input`。
- **集成**：`matching_engine_demo_integration`、`matching_engine_v2_demo_integration`。

`ENABLE_ALLOCATION_PROBE=ON` 为独立非 sanitizer Release 配置，额外构建/注册 `matching_engine_allocation_meter` 与 `matching_engine_public_feed_allocations` 两项（默认构建不链接探针、不混入延迟基准）。

## 1.1 v2.0.1 终审新增/强化回归覆盖

- **R1 Replay**（`matching_engine_journal_replay`）：完整品种集合比较（Expected/Actual 数量差、Actual 额外空簿/活跃簿、Actual 缺失品种、同名数量不同、同集合不同注册顺序、共同品种状态差异）、无 `expected_manager` 不宣称状态验证、旧 11 列无 outcome 日志兼容执行但 `success()=false`、额外实际 trade 的首次不匹配 journal sequence 诊断、submit 被阻断/输出不完整的 `blocked_commands` 与 `replay_complete=false`、非法 legacy 枚举在 Replay 前拒绝且不泄漏订阅；v2 向量校验前无状态变更。
- **R2 Checkpoint/序号**（`matching_engine_feed_gateway`、`matching_engine_public_feed`、`matching_engine_allocation_failure`）：未初始化单品种/多品种部分初始化恢复、显式零锚点、GAP/STALE、重复/乱序、`UINT64_MAX` 边界、恢复前后同输入等价、非法初始化标记/数值不一致/尺寸/状态原子拒绝、分配失败清理与资源平衡；`GatewayFeedSink` 首条序列必须为 1。
- **R3 InstrumentId 映射**（`matching_engine_market_snapshot`）：非字母注册顺序 `ZZZ/AAA/MMM` 保存/恢复保持 ID 映射与 manifest 行顺序，恢复后按 Symbol/InstrumentId 提交、风控重绑定、后缀 Journal Replay 全品种状态一致；旧 manifest 兼容读取边界记录于限制文档。
- **R4 Risk**（`matching_engine_risk_engine`）：NaN/负金额限额构造拒绝；`+inf` 无限制/0 限额/最大有限值/极值仓位与价格/数量；非法 Side/TIF 返回 `INVALID_ORDER`；非正参考价禁用偏离检查；状态失效返回 `STATE_UNAVAILABLE`。
- **R5 订阅生命周期**（`matching_engine_event_system` 及各类 static_assert）：mutable/frozen 模式下回调销毁后续订阅者不再调用失效对象（ASan 回归）；订阅持有对象全部不可复制/移动；既有注销/RAII/Dispatcher 先析构契约保持。
- **R6 事件边界**（`matching_engine_event_system`）：合法首尾枚举、越界枚举/非法 payload/EngineEvent 内部类型不一致在 mutable 与 frozen 模式均抛 `invalid_argument`，不产生部分派发、不修改订阅计数；`subscriber_count` 非法枚举返回 0；有效事件热路径继续通过。
- **其他缺陷回归**：`FixedOrderIndex` 溢出容量抛 `length_error`（`matching_engine_order_pool`）；Snapshot 超出 `uint32_t` 容量 `CAPACITY_EXCEEDED`（`matching_engine_snapshot`）；Journal strict signed integer（`matching_engine_command_journal`）；MarketDataReplay 读错误/null feed 边界（`matching_engine_market_data`）；生成器长随机游走报价正值可解析（`matching_engine_market_data_generator`）。

## 2. v2.0.1 最终验证矩阵

Windows / MSVC 19.44.35228.0 / CMake 4.4.2 / Ninja，各自独立干净构建目录：

| 配置 | 结果 | 证据 |
|---|---|---|
| Debug gzip OFF 全量 | **44/44 passed** | `evidence/ctest/debug-off-ctest.xml` |
| Debug gzip ON 全量（本地 zlib） | **44/44 passed** | `evidence/ctest/debug-on-ctest.xml` |
| Release gzip OFF 全量 | **44/44 passed** | `evidence/ctest/release-off-ctest.xml` |
| Release gzip ON 全量（本地 zlib） | **44/44 passed** | `evidence/ctest/release-on-ctest.xml` |
| ASan 全量（RelWithDebInfo + ASan，gzip OFF） | **44/44 passed** | `evidence/ctest/asan-ctest.xml` |
| Release NRVO-off 全量（`/Zc:nrvo-`，完整 `/EHsc` 基础 flags） | **44/44 passed** | `evidence/ctest/nrvo-off-ctest.xml` |
| Allocation Instrumentation（`ENABLE_ALLOCATION_PROBE=ON`） | **46/46 passed** | `evidence/ctest/alloc-probe-ctest.xml` |
| Benchmark Smoke（`BENCHMARK_SMOKE=ON`，V2） | **退出 0** | `evidence/logs/bench-smoke-run.log` |
| 正式核心 Benchmark（5+5 独立进程 × 7 次） | **10/10 退出 0** | `evidence/perf/core-v201/` |
| V2 系统链路 Benchmark（5 独立进程） | **5/5 退出 0** | `evidence/perf/v2-v201/` |
| 最终源码 Differential Stress（100×100,000） | **10,000,000 命令通过，退出 0** | `evidence/logs/differential-10m.log` |
| 独立分配探针（`matching_engine_public_feed_allocations`） | **退出 0，计数/字节输出完整** | `evidence/logs/allocation-probe-run.log` |
| R1–R6 红/绿独立反例（v2.0.0 vs v2.0.1，含 ASan UAF） | **红已复现、绿通过** | `evidence/red-green/` |

说明：NRVO-off 必须保留 MSVC `/EHsc` 基础 flags（仅追加 `/Zc:nrvo-`），否则异常展开不析构测试对象；本轮已以完整 flags 干净重建并通过。

Linux CI（GitHub Actions）覆盖与最终提交运行结果见 [DELIVERY_REPORT](DELIVERY_REPORT.md)（Release gzip OFF/ON、ASan+UBSan OFF/ON、TSan 异步子集、Allocation Instrumentation、Benchmark Smoke；手动 differential-stress 仍为 workflow_dispatch）。历史 v2.0.0 F4 结果如下保留。

## 2.1 F4 历史验证矩阵（v2.0.0，源码提交 `c6bd742`）

Windows / MSVC 19.44.35228.0 / CMake 4.4.2 / Ninja，干净构建目录：

| 配置 | 结果 | 证据 |
|---|---|---|
| Debug gzip OFF 全量 | **44/44 passed** | `evidence/ctest/debug-off-ctest.xml` |
| Debug gzip ON 全量（本地 zlib） | **44/44 passed** | `evidence/ctest/debug-on-ctest.xml` |
| Release gzip OFF 全量 | **44/44 passed** | `evidence/ctest/release-off-ctest.xml` |
| Release gzip ON 全量（本地 zlib） | **44/44 passed** | `evidence/ctest/release-on-ctest.xml` |
| ASan gzip OFF 全量（RelWithDebInfo + ASan） | **44/44 passed** | `evidence/ctest/asan-ctest.xml` |
| Release NRVO-off 全量（`/Zc:nrvo-`） | **44/44 passed** | `evidence/ctest/nrvo-off-ctest.xml` |
| Allocation Instrumentation（`ENABLE_ALLOCATION_PROBE=ON`） | **2/2 passed** | `evidence/ctest/alloc-probe-ctest.xml` |
| Benchmark Smoke（`BENCHMARK_SMOKE=ON`，V2） | **退出 0** | `evidence/logs/bench-smoke-run.log` |

针对 Phase A/B 修改的专项结果：

- **OrderBook Move / PriceLadder / ObjectPool / Allocation Failure**：`--book-move-only` 再次确认 Release book_move ready/pending/failed 各 3 个 staging 失败点、resource_balance=35/35、store_move=1、replay_commands=17 回滚；NRVO-off replay 20 回滚（相对普通 Release 多 3 次移动 staging 分配，证明真实移动路径）；Debug（11 点/116-116）；PriceLadder moved-from 单槽配置/极值边界与新增花括号构造测试通过。
- **B3 模拟行情与恢复能力**：仍由全量矩阵覆盖（Journal 接受后公开投影、独立本地簿一致性、缺口/STALE 边界、Snapshot 恢复、Replay 确定性、ITCH 合成输入解析/完整性校验）；全部为合成数据，不冒充真实 Nasdaq 数据验收。
- **F4 差分回归**：最终 Release 执行 `--seeds 100 --commands 10000 --seed-base 0xD1FF0000` = **1,000,000 命令**，退出 0（`evidence/logs/differential-1m.log`）。这是 F4 新运行结果；F3 的 **10,000,000 命令**差分验收（100×100,000，同 seed_base，源码 `b8cc638`）作为历史验收保留在 [F3 报告](validation/2026-12-16-f3/F3_REPORT.md)，不冒充 F4 新运行。
- **不机械重复**：F3 已完成的完整 10M 压力、V2 完整多进程基线、历史历史批次证据不重复刷取或改写；F4 仅验证本轮两项修改的必要回归、官方最终基准与 CI 全矩阵。

## 3. 平台与 Sanitizer 真实覆盖

- **Windows 本机（F4）**：MSVC Debug/Release × gzip OFF/ON 全量 44/44；MSVC ASan gzip OFF 全量 44/44；MSVC 不支持 UBSan/TSan，因此 Windows 未执行 UBSan/TSan；NRVO-off 44/44 为独立额外专项。
- **GitHub Actions Linux（源码提交 `c6bd742`，run [49797447441](https://github.com/wangwangscodeheart/New-Version-Low-Latency-Matching-Engine-Engineering-/actions/runs/49797447441)）**：
  - Release gzip OFF / ON：全量成功；
  - ASan + UBSan gzip OFF / ON：全量成功（Debug，`detect_leaks=1`，UBSan `halt_on_error`，ON 使用系统 zlib）；
  - TSan：仅异步组件专项 `matching_engine_(async_logger|async_journal|command_journal|monitor)` 成功；**不是完整引擎并发/多线程撮合验证**；
  - Benchmark Smoke：成功（缩小工作负载，不作为正式性能）；
  - Allocation Instrumentation：2/2 成功（非 sanitizer Release，仅独立计数工具）；
  - `differential-stress` 100×100,000 任务仅 `workflow_dispatch` 手动触发，push 事件 skipped；本轮未冒充其 CI 通过，本地 F3 已通过同规模 10M。
- **已知覆盖边界**：`matching_engine_allocation_failure` 与 `matching_engine_native_allocation` 等独立程序替换全局 `new/delete` 做故障注入，该替换对 ASan 分配族诊断有固有限制（其余测试不带替换）；MSVC Debug `_ITERATOR_DEBUG_LEVEL=2` STL 容器内部代理分配 OOM 可能终止进程，属已接受平台限制。

## 4. 运行命令

```bash
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
ctest --test-dir build/release --output-on-failure
```

完整 ASan（MSVC 用 `-DENABLE_ASAN=ON`；Linux GCC/Clang 可同时 `-DENABLE_UBSAN=ON`）：

```bash
cmake -S . -B build/asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DENABLE_ASAN=ON -DENABLE_UBSAN=ON
cmake --build build/asan
ctest --test-dir build/asan --output-on-failure
```

长差分压力（手动）：

```bash
./build/release/matching_engine_differential_tests --seeds 100 --commands 100000 --seed-base 0xD1FF0000
```

## 5. 证据索引

- v2.0.1：`docs/validation/v2.0.1-final-audit/`（`FINAL_SOURCE_AUDIT.md`、`SOURCE_AUDIT_LEDGER.json`、`REQUIREMENTS_TRACEABILITY.json`、`FINAL_ACCEPTANCE_SUMMARY.json`、`evidence/ctest/`、`evidence/logs/`、`evidence/perf/`、`evidence/red-green/`）。
- F4：`docs/validation/2026-12-16-f4/evidence/ctest/`（7 份 JUnit XML）、`evidence/logs/`（环境、源码指纹、专项日志、CI 状态、benchmark smoke、差分）、`evidence/perf/`（正式核心基准 5 进程原始输出与汇总）、`FINAL_ACCEPTANCE_SUMMARY.json`。
- F3：`docs/validation/2026-12-16-f3/`（完整报告、摘要、CTest 证据、性能原始数据、F3 诊断副本历史记录）。
- 历史：`docs/archive/README.md` 与 `docs/archive/validation/`（旧 checksums 清单保持可校验）；`benchmarks/results/`（历史性能原始数据）。
