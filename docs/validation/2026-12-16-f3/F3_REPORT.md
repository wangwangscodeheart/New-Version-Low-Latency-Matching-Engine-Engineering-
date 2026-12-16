# PROJECT 01｜F3 Final Independent Validation & Performance Baseline

日期：2026-12-16（Asia/Tokyo）
性质：F3 独立验收报告与最终版本性能基线
仓库：`git@github.com:wangwangscodeheart/New-Version-Low-Latency-Matching-Engine-Engineering-.git`
分支：`main`
基线 HEAD（F2 前）：`c930e842da957deaa60c0eb400931019fdb38430`
最终源码提交：`b8cc63804c71f04f86863eb6a9804e60c45093c5`

结论摘要：F2 D1–D4 全部关闭；Windows 正确性矩阵、全量 ASan（44/44）、NRVO-off、1000 万命令差分压力和 Batch B 验收通过；性能基线已为最终源码重建。发现一个 **F2 之前已存在的基准测试断言缺陷**（`benchmarks/perf.cpp` 的 `partial_fill` 场景，引入提交 `3c30270`，非业务逻辑、非 F2 回归），导致未修改的 `matching_engine_benchmarks.exe` 退出码 1；该缺陷已如实记录，未在 F3 擅自修改业务/基准源码。最终结论为 **CONDITIONAL PASS**，条件是在 F4 修复该基准断言后再正式封板。

---

## A. 仓库状态与源码版本

- 起始状态：`main` 位于 `c930e842da957deaa60c0eb400931019fdb38430`，与 `origin/main` 一致；工作区仅有 9 个受控修改文件，`git diff --check` 通过，累计 `+737/-21`，无未忽略的未跟踪文件。
- 9 个文件 SHA-256（与 F2 报告清单逐字节一致）：

| SHA-256 | 文件 |
| --- | --- |
| `9f596b9541118c6927701fd3d28f7d1e2bdde47126ea884300fa1aa5f475cc10` | `src/order.hpp` |
| `9e03beb8c7a01f7f030d9c6fa0195fc7eb976508cc421e7d576fc0a0fa74b340` | `src/limit_level_pool.hpp` |
| `049b4352d2667cbead92a0f0362b8f8ce3124ce248302756480ad70fb8a35778` | `src/price_level_store.hpp` |
| `9138fa4cdc5849b9cb8be19efb5cd5c8565e4e9e2d2c1deca6c443afde48827b` | `src/fixed_order_index.hpp` |
| `ade79d04df2790385740d987c7355fe10fd056465e1dfde072b8d5ccfea31bfa` | `src/price_ladder.hpp` |
| `79baf07f29fb720fddcbeb354eb7b738edfa7a469353d8154f7c2037cf7c3104` | `src/orderbook.hpp` |
| `b4ea8b2ecf3d19b731b4fa880d7dbc27f7bce7e7905e2b14f47c700f85e82c34` | `tests/allocation_failure_tests.cpp` |
| `6b847cf5500f3191e476ba7fa7e6218d701d55b8c342b565059eb2edd2b70398` | `tests/order_pool_tests.cpp` |
| `b1ee7cc202dc7e3cc29de5213df9f30fc5c23376cdcf6011ff891ab0ad3769d7` | `tests/event_system_tests.cpp` |

- 工作区 `src/` 全部文件指纹：`812f4fbdab68db5f3f1083319c567defa4c863dea9ed3c770d7029fdc0c2cefe`。
- 独立审查结论：源文件内容与 F2 原始证据一致；对象布局记录 `sizeof(OrderBook)=384, align=8` 与旧版一致；F2 证据目录原始日志均核对，未发现混用旧结果或篡改。F2 报告中不明确的 `35?` 已由原始日志确认：Release/ASan/NRVO-off 资源平衡均为 `35/35`，Debug 为 `116/116`（`resource_balance=... moved-from coherent`）。

## B. F2 独立审查结果

### B1. 两阶段移动与强异常保证（D1）

- `OrderBook` 移动构造函数按成员声明顺序初始化，首个成员 `order_pool_(stage_order_pool(other))` 在任何 staging 分配之前执行 `checked_move_source(other)`；`processing_` 为真时立即 `std::terminate`（原探针 `exit=86` 证据保留）。
- staging 均与源规模无关：`ObjectPool` 仅转移空所有权标签（无分配）；`LimitLevelPool(size_t{0})` 为 0 容量；`bids_`/`asks_` 为默认空 map；`FixedOrderIndex(EmptyForMove)` 为 0 槽；`PriceLadder(EmptyForMove)` 固定 1 槽 `nullptr`；`event_log_` 使用空范围构造（Debug 代理分配可传播，容量 0）。
- 提交阶段仅做 `swap_with` / `swap_levels` 与标量赋值，均声明并经 `static_assert` 检查为 `noexcept`。未仅依赖 `static_assert`：核对了本机 MSVC STL 14.44.35207 的 `vector::swap`（`include/vector:420-423, 1825-1827`，交换指针/容量/大小）、`std::map` 的 `_Tree::swap`（`include/xtree:989-999`，交换 head/size/proxy，`std::allocator` 恒等、无分配）及 `unique_ptr::swap`（`include/xmemory:1268-1276`，交换指针）；结合故障注入与资源平衡证据确认提交阶段无分配、无异常。
- 故障注入结果（F3 独立复跑与 F2 原始证据一致）：
  - Debug：book_move ready/pending/failed 各 11 个 staging 失败点；store_move less/greater 各 2；replay_commands 47 个失败点（47/47 回滚）；资源平衡 116/116。
  - Release：book_move 各 3；store_move 各 1；replay_commands 17；资源平衡 35/35。
  - ASan：book_move 各 3；store_move 各 1；replay_commands 17；资源平衡 35/35。
- 所有失败点均发生在提交前；失败后旧簿状态、事件、序列、指标、配置及不变量不变，可重试并成功；已构造 staging 成员均正确析构，资源净额平衡。

### B2. 所有权与指针稳定性（D2）

- `ObjectPool` 私有 `Storage` 唯一指针转移，订单槽位地址、侵入式 FIFO、`Order::parent_level`、`FixedOrderIndex` 订单指针、`PriceLadder` 价格层指针、`cached_bid_level_`/`cached_ask_level_` 地址均保持；`bids_`/`asks_` 绑定到目标 `level_pool_`（通过 staging 绑定后交换，源保持指向自身空池）；`free_slots_` 预留容量、事件缓冲容量与序列/输出游标/峰值指标完整转移。
- 独立测试覆盖：源先析构后目标继续撮合/撤单/补满/Snapshot/FIFO 保持；源销毁后价格层节点与索引指针仍有效；撤单回收空档位 `release_owned_empty` 零分配（free_slots 容量保留）；活跃事件重试、失败状态事件保留与游标转移均通过。

### B3. moved-from 契约（D3）

- 移动后的源 `OrderBook`：`event_output_state=FAILED`、`ready_for_commands()==false`、订单/档位/索引/价格层计数为 0、BBO 与缓存指针为空、`free_slots`/订单池容量 0、事件日志容量 0、pending=0、`check_invariants()==true`、诊断接口可调用；`process/retry/snapshot` 安全拒绝；重复移动仍安全；零容量簿移动亦保持合法。
- 零容量 `FixedOrderIndex` 全部公共路径安全：`find`（mask=0 且 slots 为空，无越界）、`prepare_insert` 返回 FULL、`commit_insert` 拒绝伪造 reservation、`insert/erase` 返回 false、`size/capacity` 为 0。
- 单槽 `PriceLadder` moved-from 配置为 `{0,0,1}`（`valid_config` 成立）、`size()==1`、`active_count()==0`；`find` 对 `INT64_MIN/负数/0/INT64_MAX` 安全，越界 `set/clear` 为 no-op；独立探针进一步验证 `set(0, &level)` / `clear(0)` 行为合法。另发现一个非阻塞 P3 API 细节：`PriceLadder({min,max,tick})` 直接花括号构造会与私有 `EmptyForMove` 聚合转换产生重载歧义；现有生产与测试调用均为显式 `PriceLadderConfig` 变量，不受影响，已列入 F4 观察项。

### B4. Replay 验证与 NRVO-off（D4）

- Release/NRVO-off 使用 `/Zc:nrvo-` 重建真实路径：普通 Release `replay_commands` 17 个失败点；NRVO-off 20 个失败点（回滚 20/20），额外 3 个分配正是 `OrderBook` 移动构造 staging 分配（map 默认构造 2 + `PriceLadder` 1 槽 1）。正常返回状态/事件/不变量与基线一致；返回路径移动故障可传播，资源平衡，源对象不变；没有把 NRVO 当作移动永不发生的依据。

### B5. 测试真实性（A5）与 A6 门禁

- F2 diff 中未删除既有行为断言；仅将一条旧断言扩展为更强的 moved-from 断言，并更新 `OrderBook/PriceLevelStore/FixedOrderIndex/PriceLadder` 的异常规格 `static_assert` 以匹配真实两阶段设计；未扩大 S2-B2 分配排除范围，未把真实失败记为通过，未混用旧版结果。
- 独立探针（`phasea-probe-run.log`）通过；未发现已确认且可达的 P0/P1。A6 门禁通过，允许继续。

## C. D1–D4 最终验收

| 项目 | 内容 | 结论 |
| --- | --- | --- |
| D1 | 两阶段移动 / 强异常保证 / staging 常数分配 / 提交无分配无异常 | CLOSED |
| D2 | 所有权与指针稳定性（订单池、档位池、FIFO、索引、ladder、store 绑定、BBO、事件/游标/容量） | CLOSED |
| D3 | moved-from 契约与零容量索引/单槽 ladder 边界 | CLOSED（附 P3 构造重载歧义观察项） |
| D4 | Replay 正常返回及禁用 NRVO 的真实移动路径、失败清理与状态比较 | CLOSED |

## D. 全量测试矩阵（独立干净构建）

构建环境：MSVC 19.44.35228.0（toolset 14.44.35207），CMake 4.4.2，Ninja，Windows 11 10.0.26300。gzip ON 使用仓库既有本地 zlib 静态库（Debug `libzsd.lib`，Release `libzs.lib`），无下载。

| 配置 | 构建目录 | CTest 结果 | 备注 |
| --- | --- | --- | --- |
| MSVC Debug gzip OFF | `build/f3-20261216-debug-off` | 44/44 passed，0 failed/disabled/skipped | 全量 |
| MSVC Debug gzip ON | `build/f3-20261216-debug-on` | 44/44 passed，0 failed/disabled/skipped | 全量；首次链接 PDB `LNK1201` 环境瞬态错误，重试成功，不涉及源码/测试改动 |
| MSVC Release gzip OFF | `build/f3-20261216-release-off` | 44/44 passed，0 failed/disabled/skipped | 全量 |
| MSVC Release gzip ON | `build/f3-20261216-release-on` | 44/44 passed，0 failed/disabled/skipped | 全量 |
| MSVC ASan gzip OFF | `build/f3-20261216-asan`（RelWithDebInfo + ASan） | **44/44 passed**，0 failed/disabled/skipped，109.53s | 优先尝试完整 ASan，成功；已覆盖并超过 F2 的 12 项专项（ObjectPool、OrderBook Move、Allocation Failure、Native Book Allocation、MarketManager、Snapshot、Journal/Replay、Event System、ITCH、PublicFeed 等全部包含）；首次未加载 ASan runtime PATH 的基础设施失败尝试未计为测试结果，vswhere/vcvars 环境下复跑全量通过 |
| MSVC Release NRVO-off | `build/f3-20261216-nrvo-off`（Release `/Zc:nrvo-`） | **44/44 passed** | 含 `allocation_failure --book-move-only`：replay 20 failpoints vs 普通 Release 17，额外 3 次移动 staging 分配 |
| Allocation Instrumentation | `build/f3-20261216-alloc-probe`（Release `ENABLE_ALLOCATION_PROBE=ON`） | 2/2 passed | 独立于延迟测量 |

专项原始结果（各配置 `--book-move-only`）：
- Debug OFF：`ready/pending/failed=11`，`resource_balance=116/116`，`store less/greater=2`，`replay=47 rollback=47`。
- Release OFF：`ready/pending/failed=3`，`resource_balance=35/35`，`store=1`，`replay=17 rollback=17`。
- ASan：与 Release OFF 一致（3 / 35-35 / 1 / 17）。
- NRVO-off：`ready/pending/failed=3`，`resource_balance=35/35`，`store=1`，`replay=20 rollback=20 returned_state_preserved`。

B3 模拟行情与恢复专项（Release OFF，12/12 通过，且全部包含在 44/44 全量内）：Journal 接受后的公开投影（`journal_public_feed_sync`）、独立本地簿一致性、缺口/STALE 边界、Snapshot 恢复（`market_snapshot`、`journal_replay`）、Replay 确定性、ITCH 合成输入解析与完整性（`itch_book_rebuilder`、`itch_metadata_session`、`itch_session_validation`、`itch_verified_input`，均明确 synthetic only）、Native 分配失败（`native_allocation`）、PublicFeed/CommittedHandoff。未下载真实 Nasdaq 数据；上述仅为合成验证，不冒充真实市场数据验收。

## E. 差分压力验证

- Release 可执行文件：`build/f3-20261216-release-off/matching_engine_differential_tests.exe`
- 命令：`--seeds 100 --commands 100000 --seed-base 0xD1FF0000`
- 固定随机种子：`seed_base = 0xD1FF0000`（十进制 `3523149824`），generator `enum_boundary_v2`
- 结果：`Differential tests passed: 100 seeds x 100000 commands, seed_base=3523149824, generator=enum_boundary_v2`，退出码 0，共 **10,000,000** 命令。
- 校验：逐命令业务状态/事件/不变量与 Reference Engine 对照，每 25 条捕获状态及最终状态对照（FIFO、order book、resting/aggressive 语义）；无异常退出、超时或失败用例；未降低原有断言。
- GitHub CI 中 `differential-stress` 为 `workflow_dispatch` 手动触发，push 事件显示 skipped；本轮本地已执行同规模 1000 万命令压力。

## F. 核心撮合最终性能表（事件记录关闭，批量平均 ns/order）

### F1. 测量口径与环境

- CPU：13th Gen Intel Core i7-14650HX，16 物理核 / 24 逻辑线程；内存 16 GB；OS：Windows 11 Home 10.0.26300。
- 编译器/参数：MSVC 19.44.35228.0，实际 `build.ninja` 编译参数 `/DWIN32 /D_WINDOWS /W3 /GR /EHsc /O2 /DNDEBUG /MD -std:c++17 /W4 /utf-8`；CMake 4.4.2。
- 电源计划：Balanced（`381b4222-...`）；未设置 CPU affinity、未冻结频率/未改全局配置；测量期间存在桌面应用（CLion、Rider back-end、VPN、ChatGPT 等）后台负载，存在 P-Core/E-Core 调度与频率波动，单轮波动较大。
- 二进制 SHA-256：核心基准 `b20284b18331a6e15b913aef2e51dd0e31bad6ec2fcc5efff5afe67f5df93004`；V2 基准 `85a72c18e8bc97f6b06d43633d63cc25507ba43c16869e094db4c6d0bd3becd3`；工作区源码指纹见 A 节。二进制由与提交 `b8cc638` 逐字节相同的工作区源码构建。
- 口径：`benchmarks/perf.cpp` Benchmark 5 hot-path matrix；每个独立进程 7 次重复取中位数；共 5 个独立进程，记录全部 5 个进程中位数，不筛选最佳结果。随机种子：确定性固定工作负载，无随机种子（n/a）。这些矩阵数字是批量平均 ns/order，**不是单笔 P99 延迟**。

### F2. 重要缺陷披露：未修改的官方基准在 `partial_fill` 失败

- 未修改的 `matching_engine_benchmarks.exe`（`benchmarks/perf.cpp` 原样）在 5/5 进程均于 `partial_fill` 场景抛出 `Benchmark failed with exception: partial-fill benchmark state failure`，退出码 1；前 5 个历史同口径场景在异常前已完整输出。前 F2 版本 `c930e84` 同样失败（保留 `core-before-unmodified-exit1-run01.txt`）；历史提交 `e4d59e2` 不含 `partial_fill` 场景，退出码 0。
- 归因：`partial_fill` 工作负载为 100,000 笔卖单 qty=2 同价挂单，再用 100,000 笔买单 qty=1 吃单，按 FIFO 每两笔买单成交一笔卖单，最终应剩 50,000 笔活跃卖单；但基准断言要求 `active_order_count() == 100000`。独立探针复算：`active=50000 invariants=1`。该缺陷由提交 `3c30270c`（2026-08-07）引入，早于 F2，且不在本轮 9 个受控文件内；不是撮合业务缺陷，也不是 F2 回归。
- 处理：F3 未修改仓库内任何业务/基准源码；为完成 F2 修复前后和完整场景测量，在临时目录构建诊断副本，仅将计时结束后的该断言期望值改为 `matching_operations / 2`（不改动任何计时代码、工作负载或产品源码），5/5 进程退出码 0。未修改官方失败结果仍完整保留，未计为通过。

### F3. 核心场景结果（诊断修正断言后的完整 5 进程 × 7 次测量；事件关闭，ns/order，进程内 7 次的中位数）

| 场景 | 5 个进程内中位数（ns/order） | 跨进程中位数 | 跨进程最小–最大 |
| --- | --- | ---: | ---: |
| same_price_existing_level | 41.644, 42.734, 44.129, 45.506, 46.919 | **44.129** | 41.644–46.919 |
| multiple_existing_levels | 41.562, 44.147, 44.902, 46.051, 51.690 | **44.902** | 41.562–51.690 |
| new_price_level | 83.180, 83.220, 84.430, 84.980, 90.790 | **84.430** | 83.180–90.790 |
| immediate_match | 38.185, 38.729, 39.661, 40.211, 44.508 | **39.661** | 38.185–44.508 |
| four_level_sweep | 146.920, 164.400, 166.220, 177.600, 182.730 | **166.220** | 146.920–182.730 |
| cancel_middle | 27.077, 27.737, 27.757, 28.660, 30.377 | **27.757** | 27.077–30.377 |
| cancel_last_level | 56.950, 57.420, 57.500, 57.560, 57.630 | **57.500** | 56.950–57.630 |
| partial_fill | 37.571, 38.033, 39.479, 39.965, 41.292 | **39.479** | 37.571–41.292 |
| duplicate_reject | 10.028, 10.267, 10.282, 10.683, 10.718 | **10.282** | 10.028–10.718 |
| invalid_reject | 10.261, 10.289, 10.661, 10.676, 13.408 | **10.661** | 10.261–13.408 |
| pool_exhausted | 14.227, 14.257, 14.335, 14.450, 14.490 | **14.335** | 14.227–14.490 |

未修改官方基准在失败前输出的前 5 个场景（5/5 进程均 exit 1，单独保留于 `perf/core-current-unmodified-exit1/`，未计为完整通过）跨进程中位数为：same_price 37.579、multiple 37.725、new_price 82.450、immediate_match 38.123、four_level_sweep 164.920 ns/order；与诊断修正副本一致地处于同一波动区间，说明断言修改仅发生在计时结束后、未改变计时区域。

辅助核心基准（诊断修正副本 5 进程）：Benchmark 1（事件开启、无 sink 积累模式）吞吐 9.55–11.28 M orders/s；Benchmark 4（事件关闭批量平均）中位数 42.445/45.316/47.410/48.068/44.378 ns/order；Benchmark 7 cancel 平均 0.015–0.020 μs/cancel（样本 1000，仅作辅助，不替代矩阵）；Benchmark 8 价格层 churn 70.275–86.010 ns/round-trip；1M 压力吞吐 5.95–6.37 M orders/s。带时钟探针的采样延迟显示 Windows `steady_clock` 粒度约 100 ns，单笔采样的 P50/P99 会被量化，不能把批量平均当作 P99。

### F4. 开启事件记录的实际核心路径（V2 TradingEngine）

`matching_engine_v2_benchmarks` 默认 `events_enabled=true`，`core_pre_resolved_instrument` 走 `MarketManager` 命令路由 + 事件采集 + sink 交付的实际核心路径；`batch_avg_ns` 为批量平均，`sample_*` 为单笔采样延迟（100 ns 时钟粒度）。5 个独立进程、每进程热身 60,000 + 批量 5 fixtures + 10 条命令采样，结果在 G 节一并列出。核心路径结果：`core_pre_resolved_instrument` 批量平均中位数 52.68 ns/op（吞吐 18.98 M ops/s，单笔采样 P50 100 ns / P99 200 ns），`core_plus_routing` 53.29 ns/op（18.76 M ops/s，P50 100 ns / P99 200 ns）。**P95 未由现有工具输出，明确标记为未测**；单笔采样延迟不是生产级端到端 P99 SLA。

## G. V2 系统性能表（5 独立进程，Release，事件开启）

每进程 5 个 batch fixture（每场景 60,000 操作）加采样子运行；括号项为跨进程最小–最大；P50/P99 为单笔采样中位数（100 ns 时钟量化），P95 现有 V2 工具未输出，标记未测；checksum 5/5 一致。队列高水位与消费完成状态见下表。

| 场景 | 批量平均 ns/op 中位数（范围） | 吞吐 ops/s 中位数（范围） | 采样 P50 / P99 ns（中位数） | 校验和一致 |
| --- | --- | --- | --- | --- |
| core_pre_resolved_instrument | 52.68 (49.83–66.87) | 18,981,335 (14,953,644–20,068,232) | 100 / 200 | 是 |
| core_plus_routing | 53.29 (52.27–56.27) | 18,764,660 (17,771,459–19,129,603) | 100 / 200 | 是 |
| dispatcher | 135.58 (133.19–165.43) | 7,375,628 (6,045,036–7,507,883) | 100 / 300 | 是 |
| dispatcher_monitor | 185.16 (182.91–208.50) | 5,400,832 (4,796,201–5,617,319) | 200 / 300 | 是 |
| dispatcher_async_logger | 559.97 (543.11–598.02) | 1,785,799 (1,672,190–1,841,253) | 300 / 1,600 | 是 |
| dispatcher_async_journal | 386.49 (380.74–390.69) | 2,587,423 (2,561,333–2,626,487) | 300 / 1,100 | 是 |
| full_v2 | 829.38 (811.66–860.69) | 1,205,718 (1,161,856–1,232,035) | 600 / 1,900 | 是 |
| journal_public_feed_sync | 646.76 (644.67–658.20) | 1,546,165 (1,519,307–1,551,185) | 600 / 1,400 | 是 |
| full_v2_public_feed_sync | 1,150.11 (1,127.35–1,193.83) | 869,486 (837,643–887,039) | 900 / 2,600 | 是 |
| full_v2_public_feed_burst16 | 1,117.28 (1,106.63–1,141.37) | 895,035 (876,141–907,972) | 9,200 / 68,400 | 是 |

公开行情投影统计（5/5 一致）：每场景 commands=60,000、public_messages=67,500、wire_bytes=3,210,000、visible_commands=52,500、no_visible_commands=7,500、latency_samples=52,500；`journal_public_feed_sync` 与 `full_v2_public_feed_sync`（drain_every=1）：peak_pending_batches=1、peak_pending_messages=2、peak_pending_bytes=112；`full_v2_public_feed_burst16`（drain_every=16）：peak_pending_batches=14、peak_pending_messages=18、peak_pending_bytes=856。Journal 边界标记为 `async_acceptance_not_durable`（非持久化 WAL），延迟边界为 `submit_to_drain_return_visible_commands`。

- 消费完成状态：每个测量 fixture 结束时 `stop()`/`verify_complete()` 校验完成标志、计数器、journal/logger 健康且 dropped/failed=0、无 gap/duplicate/out-of-order/invalid/stale、最终本地簿为空且序列连续，5/5 进程退出码 0，未观察到失败；工具未单独打印 failure counter 字段。逐 drain 的完整可见簿对比仅在 warmup fixture（validate=true）执行；测量 fixture 仅做运行健康/最终完成校验，未做逐 drain 全簿对比。
- 数据分配次数：`v2_perf.cpp` 明确打印 `allocation_measurement=not_measured`，**不计入延迟运行**；由独立的 `matching_engine_public_feed_allocations` 进程测量（ENABLE_ALLOCATION_PROBE=ON，Release，3 次独立进程，仅 calling thread 成功 C++ `new`，不含 worker/malloc/总堆/峰值）：`journal_public_feed_sync` run 阶段 273,742 / 273,488 / 273,365 次调用，请求字节 28,678,233 / 28,670,105 / 28,666,169；`full_v2_public_feed_sync` 438,301 / 430,644 / 427,522 次，56,769,215 / 55,746,687 / 55,324,335 字节；`full_v2_public_feed_burst16` 433,369 / 436,779 / 429,571 次，56,047,583 / 56,577,935 / 55,512,767 字节。该实验与延迟实验分开，不代表全系统零分配。
- Monitor/Logger 场景已包含：`dispatcher_monitor`、`dispatcher_async_logger`、`full_v2` 等均在表中；Logger/Journal 写盘异步 worker 含在内，但准确资源归属遵循既有工具边界说明。

## H. 与历史性能基线及 F2 前后的对比

### H1. F2 前后同口径（worktree `c930e84` vs 最终 `b8cc638`）

同编译器（MSVC 19.44.35228.0）、同 Release 参数、同 `benchmarks/perf.cpp` 工作负载、同 5 进程 × 7 次口径；两侧均使用仅修正 `partial_fill` 后置断言的诊断副本：

| 场景 | F2 前 c930e84 中位数 ns/order | F2 后 b8cc638 中位数 ns/order | 结论 |
| --- | ---: | ---: | --- |
| same_price_existing_level | 43.062 | 44.129 | 同一波动区间 |
| multiple_existing_levels | 44.250 | 44.902 | 同一波动区间 |
| new_price_level | 86.600 | 84.430 | 同一波动区间 |
| immediate_match | 41.540 | 39.661 | 同一波动区间 |
| four_level_sweep | 176.640 | 166.220 | 同一波动区间 |
| cancel_middle | 29.837 | 27.757 | 同一波动区间 |
| cancel_last_level | 57.300 | 57.500 | 同一波动区间 |

V2 系统链路同口径（F2 前 vs 后，5 进程中位数）：`core_pre_resolved_instrument` 51.11 → 52.68 ns/op，`core_plus_routing` 54.33 → 53.29，`dispatcher` 131.85 → 135.58，`dispatcher_monitor` 178.59 → 185.16，`dispatcher_async_logger` 576.45 → 559.97，`dispatcher_async_journal` 388.94 → 386.49，`full_v2` 842.42 → 829.38，`journal_public_feed_sync` 639.56 → 646.76，`full_v2_public_feed_sync` 1137.73 → 1150.11，`full_v2_public_feed_burst16` 1123.71 → 1117.28；均在运行波动范围内，未发现可重复、同口径且归因于 F2 源码变化的实质性能回归（F2 仅改移动构造路径，不改变稳态撮合热路径）。不报告性能改造建议。

### H2. 历史 e4d59e2 参考

- 历史记录（`e4d59e2`，用户提供，保留为历史证据）：同价已有价格层 26.663、多个已有价格层 27.104、新建价格层 73.090、立即成交 24.988、一笔扫四档 186.440 ns/order。
- 本轮在同机独立 worktree 重建 `e4d59e2` 并运行原始未修改基准（5 进程 × 7 次）：同价 21.498、多个价格层 21.172、新建价格层 76.250、立即成交 22.335、扫四档 148.490 ns/order。与历史数字存在明显差异，说明历史测量环境/频率/负载不可复现；且 `e4d59e2` 至当前跨越 34 个提交、`orderbook.hpp`/`order.hpp` 等业务源码路径已显著演进，`benchmarks/perf.cpp` 亦有变更。因此不把历史数据与当前基线计算精确提升/退化百分比，不将差异归因于 F2；历史数字仅作为历史证据保留，同机前后 F2 对照见 H1。当前最终版本基线以 F/G 节为准。

## I. Batch B 最终验收结论

综合确认：

- Batch A：已验收（历史报告 `docs/validation/2026-12-08-m3-batch-b-s2a/reports/BATCH_A_RESULT.txt`，本轮全量测试矩阵回归通过）。
- S2-A：ObjectPool 私有 Storage 唯一所有权转移，原断言、移动零分配、地址稳定性通过。
- S2-C1：普通构造异常传播与控制块代理路径，F3 四配置 + ASan + NRVO-off 通过。
- S2-B2：明确的 MSVC Debug IDL=2 代理 OOM 等平台限制与验收契约保留，不宣称任意 OOM 可恢复。
- S2-C2：整簿移动所有权、moved-from 契约、索引/ladder 边界与 replay/NRVO 路径，由 F2 D1–D4 关闭并在 F3 独立复验。
- F2 D1–D4：全部 CLOSED；F3 全量正确性、ASan 全量、NRVO-off、10M 差分压力通过。

**Batch B 最终结论：ACCEPTED（在既有已接受的 P2/P3 平台限制范围内）**。保留已明确的平台限制与未验证事项，不重新开启任意 OOM 全域改造，不宣称任意 OOM 可恢复、生产级 WAL、真实交易所行情接入、完整 Nasdaq ITCH 业务验收、多线程撮合、全系统零分配或生产级端到端低延迟 SLA。

## J. Git 提交与 CI 状态

- 源码提交：`b8cc63804c71f04f86863eb6a9804e60c45093c5`，提交信息 `fix: close order book move ownership and exception safety contracts`，仅包含 9 个受控源码/测试文件（+737/-21），已正常 `git push origin main`；远端 `origin/main` 指向同一 SHA，未 force push。
- GitHub Actions run `49794906649`（`https://github.com/wangwangscodeheart/New-Version-Low-Latency-Matching-Engine-Engineering-/actions/runs/49794906649`），head SHA `b8cc63804c71f04f86863eb6a9804e60c45093c5`，整体 `completed / success`：

| Job | 结果 |
| --- | --- |
| release (OFF) | success |
| release (ON) | success |
| address-undefined-sanitizers (OFF) | success |
| address-undefined-sanitizers (ON) | success |
| thread-sanitizer | success |
| allocation-instrumentation | success |
| benchmark-smoke | success |
| differential-stress | skipped（push 事件；workflow_dispatch 手动触发；本地 10M 差分已通过） |

- 本验收报告与精简证据将作为独立文档归档提交（`[skip ci]`，不改变已通过 CI 的源码提交）。F3 未创建版本 Tag，未进行 F4 封板动作。

## K. 剩余缺陷及已接受限制

1. **基准断言缺陷（非业务代码，F2 前既有，P2）**：`benchmarks/perf.cpp` 的 `partial_fill` 场景断言 `active_order_count() == 100000` 错误，实际 FIFO 部分成交后为 50,000；由提交 `3c30270c`（2026-08-07）引入。导致未修改的 `matching_engine_benchmarks.exe` 退出码 1，并阻断其后的 `cancel`/拒绝/对比/压力场景输出。F3 未修改仓库源码；使用仅在计时结束后修正该断言的临时诊断副本完成完整基线测量，原始失败及退出码完整保留。不是 F2 回归，也不影响撮合正确性；应在 F4 修复后重跑官方基准 smoke/完整套件。
2. **API 细节（P3）**：`PriceLadder` 新增私有 `EmptyForMove` 后，直接调用 `PriceLadder({min, max, tick})` 的列表初始化存在重载歧义；现有调用均显式构造 `PriceLadderConfig`，不受影响；建议 F4 评估构造签名/标签类型清理。
3. **已接受平台限制（D5–D7 / CURRENT_LIMITATIONS）**：MSVC Debug `_ITERATOR_DEBUG_LEVEL=2` 的 `unordered_map` 等容器固有 noexcept 代理分配 OOM 仍可能 fail-stop；不承诺任意 OOM 恢复；不提供生产级 WAL/持久化保证；不接入真实交易所行情或完整 Nasdaq ITCH 验收；单写者单线程撮合；非全系统零分配；非生产级端到端低延迟 SLA；V2 工具不输出 P95，采样时钟约 100ns 量化；分配计数仅统计调用线程成功 C++ new。
4. **性能波动**：Balanced 电源计划、未固定亲和性、桌面后台负载及 P/E 核调度导致单轮波动较大（例如核心场景 35–52 ns 区间变化）；已记录全部轮次，不筛选最佳值，不因单轮波动改造撮合核心。

## L. F4 必要任务清单

1. 修复 `benchmarks/perf.cpp` 的 `partial_fill` 断言（例如期望 `matching_operations / 2` 或调整工作负载），并让官方 `matching_engine_benchmarks` 在本地/CI benchmark smoke 中完整退出 0；随后重跑/归档完整核心基线（保留本次临时诊断副本与失败证据的关系说明）。
2. 决定并处理 `PriceLadder` 列表初始化歧义（不改业务语义/布局；如需改构造接口需补充编译与移动测试）。
3. 完成 F4 仓库治理：最终 README/文档口径、F3/CURRENT_LIMITATIONS/BENCHMARK 交叉引用、版本 Tag 与正式封板记录、历史文档收口；不重开新功能/M4–M6。
4. 保留并更新已接受平台限制声明；继续禁止宣称任意 OOM 恢复、生产级 WAL、真实交易所/完整 ITCH 验收、多线程撮合、全系统零分配或生产级端到端 SLA。
5. 归档 F3 报告、机器可读摘要与精简原始证据；核对最终文档提交与 CI 状态（源码提交 CI 已绿，文档提交按约定 `[skip ci]`）。

## 最终结论

**CONDITIONAL PASS**

理由：F2 独立审查与 D1–D4、Batch B 最终验收、四配置 MSVC 全量测试、全量 ASan 44/44、NRVO-off、1000 万命令差分压力、V2 系统链路与分配探针、最终源码 CI 全部通过；F2 源码提交 `b8cc638` 已推送且 CI 成功。唯一条件项是 F2 之前既有的 `benchmarks/perf.cpp::partial_fill` 断言缺陷需要在 F4 修复后完成官方基准套件绿色归档；该缺陷不影响 F2 业务正确性，也不是性能回归。未提前宣布正式封板，完成 F3 后停止。
