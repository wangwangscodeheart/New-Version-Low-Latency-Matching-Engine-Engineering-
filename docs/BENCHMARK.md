# Benchmark 与最终性能证据（v2.0.0）

本文记录最终版本（源码提交 `c6bd742e004b8b871bd3c332039ee18acb05bb8c`）的性能口径、正式基准结果与边界。原始输出、环境与 CTest 证据见 [F4 证据](validation/2026-12-16-f4/evidence/)，F3 历史基线与诊断记录完整保留于 [F3 证据](validation/2026-12-16-f3/F3_REPORT.md)。历史版本结果保存在 [benchmarks/results](../benchmarks/results/) 与 [历史归档](archive/README.md)。

## 1. 测量边界与口径

- **Release** 构建、单写者、确定性固定工作负载；核心微基准与 V2 均输出环境/commit/编译参数/规模/checksum。
- **核心 hot-path matrix**（`benchmarks/perf.cpp`）：事件记录关闭，输出每场景 **批量平均 ns/order**（每进程 7 次重复的中位数；5 个独立进程取跨进程中位数，并记录全部 5 个进程中位数与最小/最大）。**不是单笔 P99 延迟**，也不是端到端 SLA。
- **V2 系统链路**（`benchmarks/v2_perf.cpp`）：默认事件开启，同时报告 **批量平均 ns/op**、**吞吐量** 与独立的逐笔采样 **Median/P99/P99.9/Max**。批量与采样是不同计时边界，不能混用；现有工具不输出 P95（明确标记未测）。
- **V2 公开行情场景**：进程内合成负载，Journal 计时只到进程内整命令接受（`async_acceptance_not_durable`，非 fsync/非 WAL）；逐笔样本仅针对有公开增量的命令，从提交前计到覆盖该命令的 `drain()` 返回；无增量命令不伪造样本。
- **分配计数**与延迟独立：使用独立非 sanitizer Release 构建 `ENABLE_ALLOCATION_PROBE=ON` 的 `matching_engine_public_feed_allocations`，仅统计**调用线程**成功 C++ `new` 请求，不含 worker/CRT/总堆/峰值；不在延迟运行中混入。
- **CI smoke 不是性能验收**：`BENCHMARK_SMOKE=ON` 只验证程序可运行与基本输出。

## 2. 正式核心撮合性能（F4 最终验收）

最终源码提交 `c6bd742` 的独立干净 Release 构建，官方未修改 `matching_engine_benchmarks` 完整运行 5/5 进程退出码 0，全部 11 个场景输出，矩阵 checksum 5/5 一致（`17196510808551846197`）。

环境：Intel Core i7-14650HX（16 物理核 / 24 逻辑线程）、16 GB 内存、Windows 11 10.0.26300、MSVC 19.44.35228.0（toolset 14.44.35207）、CMake 4.4.2、Release 实际参数 `/DWIN32 /D_WINDOWS /W3 /GR /EHsc /O2 /DNDEBUG /MD -std:c++17 /W4 /utf-8`、Balanced 电源计划、未设置 CPU affinity、桌面后台应用存在、未冻结频率。二进制 SHA-256：`31b9ac078f43937137a5051f2e0dbdfec0de567a835038e3a829aa77c4a94475`。

| 场景（事件关闭） | 操作规模 | 5 进程内中位数（ns/order） | 跨进程中位数 | 跨进程最小–最大 |
|---|---:|---|---:|---:|
| `same_price_existing_level` | 100,000 | 42.926, 43.414, 47.768, 47.991, 52.885 | **47.768** | 42.926–52.885 |
| `multiple_existing_levels` | 100,000 | 40.184, 41.411, 45.585, 49.935, 54.934 | **45.585** | 40.184–54.934 |
| `new_price_level` | 10,000 | 84.980, 85.150, 86.470, 87.140, 90.050 | **86.470** | 84.980–90.050 |
| `immediate_match` | 100,000 | 37.547, 42.633, 45.341, 45.670, 46.655 | **45.341** | 37.547–46.655 |
| `four_level_sweep` | 10,000 | 168.950, 169.660, 182.960, 183.070, 195.670 | **182.960** | 168.950–195.670 |
| `partial_fill` | 100,000 | 38.902, 39.958, 40.611, 40.876, 42.795 | **40.611** | 38.902–42.795 |
| `cancel_middle` | 30,000 | 28.100, 29.027, 30.150, 30.800, 31.067 | **30.150** | 28.100–31.067 |
| `cancel_last_level` | 10,000 | 55.500, 56.160, 56.530, 56.580, 56.800 | **56.530** | 55.500–56.800 |
| `duplicate_reject` | 100,000 | 9.750, 10.325, 10.648, 10.711, 10.809 | **10.648** | 9.750–10.809 |
| `invalid_reject` | 100,000 | 10.042, 10.236, 10.679, 10.778, 11.066 | **10.679** | 10.042–11.066 |
| `pool_exhausted` | 100,000 | 14.032, 14.125, 14.482, 14.488, 14.807 | **14.482** | 14.032–14.807 |

辅助输出（5 进程）：`Benchmark 1`（事件开启的吞吐测试）约 9.5–11.3 M orders/s；`Benchmark 7` cancel 平均约 0.015–0.020 μs/cancel；`Benchmark 8` 价格层 churn 约 70–86 ns/round-trip；1M 压测约 5.7–6.4 M orders/s。Windows `steady_clock` 量化约 100 ns，逐笔采样分布受时钟粒度限制，不作为生产延迟 SLA。

### F3 历史基准缺陷与处理记录

F3 曾发现未修改的 `benchmarks/perf.cpp` 在 `partial_fill` 场景使用错误断言（期望 100,000 活跃订单，实际 FIFO 后为 50,000），导致基准退出 1；该缺陷早于 F2（引入提交 `3c30270c`）。F3 的失败原始输出与临时诊断副本数据完整保存在 [F3 证据](validation/2026-12-16-f3/)，未删除、未改写。F4 已按实际工作负载公式 `ceil(N/2) = (N+1)/2` 修正计时结束后的状态断言（保留不变量、BBO、剩余订单/数量/首单剩余量检查，全部位于计时区间外；工作负载/次数/计时/统计/撮合逻辑均未改），并新增奇数规模编译期检查；官方基准现已完整通过。

## 3. V2 系统链路基线（F3 正式基线保留）

F4 仅修改 `PriceLadder` 构造重载消歧与 `benchmarks/perf.cpp` 断言；V2 业务逻辑、热路径、对象布局与测量设施未改变，F4 执行了 `BENCHMARK_SMOKE=ON` 的 `matching_engine_v2_benchmarks` smoke（退出 0），无目的重跑完整矩阵。以下为 F3 正式 V2 基线，源码内容对应提交 `b8cc638`（F3 测量二进制由与该提交逐字节一致的工作区源码构建；CMake 构建元数据内嵌的 pre-commit git commit 为 `c930e84`），完整原始数据见 [F3 证据](validation/2026-12-16-f3/)。

口径：默认事件开启，5 个独立进程，每场景 60,000 操作，每进程 5 个 batch fixture + 独立采样；表中为跨进程中位数（括号为 5 进程最小–最大）；P50/P99 为逐笔采样中位数（100 ns 时钟量化），**P95 未测**；checksum 5/5 一致。

| 场景 | 批量平均 ns/op（范围） | 吞吐 ops/s（范围） | 采样 P50 / P99 ns |
|---|---:|---:|---:|
| `core_pre_resolved_instrument` | 52.68 (49.83–66.87) | 18,981,335 (14,953,644–20,068,232) | 100 / 200 |
| `core_plus_routing` | 53.29 (52.27–56.27) | 18,764,660 (17,771,459–19,129,603) | 100 / 200 |
| `dispatcher` | 135.58 (133.19–165.43) | 7,375,628 (6,045,036–7,507,883) | 100 / 300 |
| `dispatcher_monitor` | 185.16 (182.91–208.50) | 5,400,832 (4,796,201–5,617,319) | 200 / 300 |
| `dispatcher_async_logger` | 559.97 (543.11–598.02) | 1,785,799 (1,672,190–1,841,253) | 300 / 1,600 |
| `dispatcher_async_journal` | 386.49 (380.74–390.69) | 2,587,423 (2,561,333–2,626,487) | 300 / 1,100 |
| `full_v2` | 829.38 (811.66–860.69) | 1,205,718 (1,161,856–1,232,035) | 600 / 1,900 |
| `journal_public_feed_sync` | 646.76 (644.67–658.20) | 1,546,165 (1,519,307–1,551,185) | 600 / 1,400 |
| `full_v2_public_feed_sync` | 1,150.11 (1,127.35–1,193.83) | 869,486 (837,643–887,039) | 900 / 2,600 |
| `full_v2_public_feed_burst16` | 1,117.28 (1,106.63–1,141.37) | 895,035 (876,141–907,972) | 9,200 / 68,400 |

公开行情统计（5/5 一致）：每场景 commands=60,000、public_messages=67,500、wire_bytes=3,210,000、visible_commands=52,500、no_visible_commands=7,500、latency_samples=52,500；`journal_public_feed_sync` / `full_v2_public_feed_sync`（drain_every=1）峰值 pending=1 batch / 2 messages / 112 bytes；`full_v2_public_feed_burst16`（drain_every=16）峰值 pending=14 batches / 18 messages / 856 bytes。每个测量 fixture 末尾 `stop()/verify_complete()` 校验完成状态、Journal/Logger 健康、无 gap/duplicate/out-of-order/invalid/stale、最终本地簿为空且序列连续；逐 drain 全可见簿对比仅在 warmup 执行。

独立分配探针（3 个独立进程，Release `ENABLE_ALLOCATION_PROBE=ON`，调用线程成功 C++ `new`，run 阶段）：`journal_public_feed_sync` 调用 273,742 / 273,488 / 273,365 次、请求字节 28,678,233 / 28,670,105 / 28,666,169；`full_v2_public_feed_sync` 438,301 / 430,644 / 427,522 次、56,769,215 / 55,746,687 / 55,324,335 字节；`full_v2_public_feed_burst16` 433,369 / 436,779 / 429,571 次、56,047,583 / 56,577,935 / 55,512,767 字节。

## 4. 历史对比边界

- **F2 前后对照（F3 已做）**：同一工作负载/编译器/参数/5×7 口径下，F2 修复前后 V1 与 V2 各场景均在运行波动范围内，未发现可归因于 F2 的实质回归；详见 [F3 报告](validation/2026-12-16-f3/F3_REPORT.md)。
- **历史 `e4d59e2` 参考**：历史记录（同价 26.663、多档 27.104、新价层 73.090、立即成交 24.988、扫四档 186.440 ns/order）仅作为历史证据保留；本轮同机重建该历史提交得到不同数字，说明历史环境/调度/频率不可复现，且源码路径已跨 34 个提交演进，`benchmarks/perf.cpp` 亦有变化；因此不计算虚假精确提升/退化百分比。历史原始数据继续保存在 `benchmarks/results/`。
- **不追求历史 30 ns 指标**：当前数字代表最终版本在指定机器/口径下的真实基线，不是生产 SLA。

## 5. 复现方式

```bash
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release --target matching_engine_benchmarks matching_engine_v2_benchmarks
./build/release/matching_engine_benchmarks
./build/release/matching_engine_v2_benchmarks
```

Windows 可用 `scripts/run_benchmark_windows.ps1` 采集多进程 V2 原始输出到新目录（不覆盖旧证据）；Linux 可用 `bash scripts/run_perf_linux.sh`（需 `perf`/`lscpu`）。正式采集时应保证无本地编译/ASan/大型压测并行，记录 CPU/OS/编译器/电源/亲和性/后台负载/二进制 SHA-256/源码指纹/随机种子（核心与 V2 为确定性固定负载，无随机种子）。

## 6. 解释边界

- 不把批量平均当作单笔 P99；不把 CI smoke 当作正式性能。
- 不把调用线程分配计数当作系统总分配或零分配；不把 wire 预算当作总堆上限。
- Journal 接受不是磁盘持久化；模拟公开行情不是真实交易所行情；不宣称生产级端到端延迟 SLA。
