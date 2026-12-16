# PROJECT 01｜Full Source Audit & Final Correctness Hardening 交付报告（v2.0.1）

## 1. 本轮范围与结论摘要

v2.0.1 是对 v2.0.0 的全量源码终审与最终正确性补强，不是定向 Bug Fix：逐文件审查了仓库全部 65 个 `src/` 源文件、全部 43 个测试相关文件（含测试头）、全部 benchmarks、scripts、CMake 与 CI 配置；对照 M1/M2/M3、Batch A/B、S2 与 F1–F4 历史批准需求建立追溯矩阵；复现并修复 R1–R6 与 10 项新确认缺陷；完成 Windows 全量矩阵、最终源码 10,000,000 命令差分、正式核心与 V2 基准复验、独立分配探针与红/绿反例证据。

完整审查范围、逐文件账本、需求追溯与原始证据见：
- [FINAL_SOURCE_AUDIT.md](validation/v2.0.1-final-audit/FINAL_SOURCE_AUDIT.md)
- [SOURCE_AUDIT_LEDGER.json](validation/v2.0.1-final-audit/SOURCE_AUDIT_LEDGER.json)
- [REQUIREMENTS_TRACEABILITY.json](validation/v2.0.1-final-audit/REQUIREMENTS_TRACEABILITY.json)
- [FINAL_ACCEPTANCE_SUMMARY.json](validation/v2.0.1-final-audit/FINAL_ACCEPTANCE_SUMMARY.json)
- `validation/v2.0.1-final-audit/evidence/`（CTest JUnit XML/日志、性能原始输出、红/绿反例、10M 差分、分配探针、Benchmark Smoke）

未新增 FOK/Replace/STP/真实网络/UDP/多线程撮合/NUMA/生产级 WAL/高可用等范围外能力；未重写撮合核心；未改写 v2.0.0 Tag 或历史 F3/F4 证据。

## 2. 当前正式版本与历史保留

- 当前正式版本：**v2.0.1**（annotated tag `v2.0.1` 指向最终交付文档提交；最终业务源码/证据提交 `d737686f2fae3eee84b907004f8e41e09bf20155`，CI run `49811032993`）。
- 前序正式版本：**v2.0.0**，Tag `v2.0.0` 保留不动，指向历史提交 `8cf6532d8c8b2db37ca3179fc3e6e550aeee8a4b`；v2.0.0 业务源码提交 `c6bd742e004b8b871bd3c332039ee18acb05bb8c`。
- 分支：`main`；唯一授权仓库：`git@github.com:wangwangscodeheart/New-Version-Low-Latency-Matching-Engine-Engineering-.git`。
- 历史 v2.0.0 F4 交付结论与测量结果保留于 [F4 证据](validation/2026-12-16-f4/)；历史 F3 报告保留于 [F3 报告](validation/2026-12-16-f3/F3_REPORT.md)；归档于 [docs/archive](archive/README.md)。

## 3. 实际源码终审与需求追溯

- **源码覆盖**：`src/` 65/65 文件实际逐文件读取审查（100%），账本记录最终 SHA-256、模块职责、核查契约、问题/修复、测试与跨模块验证；无未审查源码文件。
- **测试覆盖**：`tests/` 43 个文件（含头）全部审查断言真实性、CTest 注册、退出码、NDEBUG 安全性、故障注入窗口、Sanitizer 配置与 gzip OFF/ON 真实路径；未发现依赖 `assert`/NDEBUG 的测试断言；发现并修复 `test.sh` 失败计数子 shell/`set -e` 行为缺陷（该脚本非 CI 主路径）。
- **Benchmarks/scripts/CMake/CI**：全部执行源码、脚本、CMake 选项与 GitHub Actions 矩阵已审查；修复 CMake 默认 Build Types 配置块顺序（缺失显式 build type 时元数据/flags 记录不准确）；核验 NRVO-off 需保留 `/EHsc` 基础 flags（错误的裸 `/Zc:nrvo-` 替代 flags 会失异常展开，本轮未沿用）。
- **需求追溯**：69 项可追溯需求/契约条目覆盖 M1（撮合语义、数据结构/移动/异常安全、Journal/Replay、Risk、事件/订阅、Snapshot）、M2（模拟公开行情）、M3（ITCH 合成解析/完整性/gzip/SHA256/CI 隔离）、Batch A/B、S2-A/S2-B2/S2-C1/S2-C2、F1–F4 验收；全部当前范围内条目为 IMPLEMENTED 并有对应源码/测试；旧格式/平台限制单列并保留。
- **审查账本**：`SOURCE_AUDIT_LEDGER.json`；**需求追溯矩阵**：`REQUIREMENTS_TRACEABILITY.json`。

## 4. R1–R6 处置结果

| ID | 等级 | 结论 | 修复摘要 | 回归/反例证据 |
|---|---|---|---|---|
| R1 | P1 | CLOSED | `replay_v2.hpp` 比较完整品种集合并集（缺失/额外/改名/额外空或活跃簿均失败），逐字段+hash 比较；无 `expected_manager` 设 `state_comparison_performed=false/states_equal=false`；`outcome_comparison_performed` 要求每命令有 outcome；检测 submit 阻断/输出不完整（`blocked_commands`、`replay_complete`）；补齐数量差异/额外事件时 `first_mismatched_journal_sequence`；非法枚举在 Replay 前拒绝 | `journal_replay_tests` 新增 5 组测试；红/绿 probe r1（old extra=1/no_expected=1 → new 0/0） |
| R2 | P2 | CLOSED | `SequenceTracker::has_last` + `MarketDataCheckpoint::sequence_initialized`；恢复未初始化品种保持 FIRST，显式零锚点与 `UINT64_MAX` 边界安全；恢复前校验尺寸/状态/标记/零值一致性并分阶段 swap；`GatewayFeedSink` 显式设置零锚点；分配失败事务性保持 | `feed_gateway_tests`、`public_feed` 更新/新增；`allocation_failure` 更新；probe r2（old seq10=GAP/stale=1 → new accepted/healthy） |
| R3 | P1/P2 | CLOSED | 多品种 Snapshot manifest 按 `InstrumentId` 注册顺序写行、恢复同序注册，保持 `Symbol↔InstrumentId` 映射；无格式版本变更，旧 v2.0.0 manifest 仍可读但其原注册顺序不可恢复（明确记录限制）；恢复后按 Symbol/InstrumentId 提交、风控绑定、Journal Replay 验证通过 | `market_snapshot_tests` 非字母序 `ZZZ/AAA/MMM` 恢复/Replay/Risk 测试；probe r3（old ZZZ=1/AAA=0 → new ZZZ=0/AAA=1） |
| R4 | P2 | CLOSED | `PreTradeRisk` 构造拒绝 NaN/负金额限额（允许 0 与 `+inf` 无限制语义），保留 ADR-012 负 `max_absolute_position` 保守全拒与既有参考价非正禁用偏离契约；非法 Side/TIF/空命令返回新增 `INVALID_ORDER` | `risk_engine_tests` 新增配置域/极值/非法输入/参考价/状态失效测试；probe r4（old NaN accepted=1/invalid side=1 → new throw=1/accepted=0） |
| R5 | P1 | CLOSED | 所有捕获 `this` 的订阅持有类（RiskCheckedTradingEngine、StrategyHost、Journal、AuditLog、Monitor、AsyncLogger、AsyncJournalWriter）禁止复制/移动并加 static_assert；`EventDispatcher` mutable 快照按订阅 ID 重新确认活跃性，销毁/注销后续订阅者不再调用失效对象；token 仍支持移动/RAII，Dispatcher 先析构安全 | `event_system_tests` 新增 mutable/frozen 销毁订阅者测试；ASan 探针 r5（v2.0.0 heap-use-after-free 退出 1 → v2.0.1 退出 0）；各测试 static_assert |
| R6 | P2 | CLOSED | `SystemEventType` 合法域/`SystemEvent` payload 类型与 EngineEvent 内部类型一致性前置校验；`subscribe`/`publish` 非法输入在派发前抛 `invalid_argument`，无部分派发/无状态变更；`subscriber_count` 非法枚举返回 0；frozen/mutable 行为一致；有效热路径仅增加轻量检查无分配 | `event_system_tests` 新增首尾枚举/255/错配 payload/内部类型不一致 mutable+frozen 测试；probe r6（v2.0.0 访问冲突崩溃 → v2.0.1 返回 0） |

## 5. 本轮新发现并修复的缺陷

| ID | 等级 | 文件 | 缺陷与修复 | 回归 |
|---|---|---|---|---|
| N1 | P2 | `fixed_order_index.hpp` | 公开构造 `capacity*2+1` 溢出回绕、`next_power_of_two(SIZE_MAX)` 死循环；增加溢出校验并抛 `length_error` | `order_pool_tests` 极值容量 |
| N2 | P2 | `snapshot_file.hpp`、`market_snapshot.hpp`、`snapshot_recovery.hpp` | Snapshot 计数校验 `checksum_offset - offset` 下溢可能错误放行/大分配；恢复容量超出 `EventIndex` 范围误报分配失败而非 `CAPACITY_EXCEEDED`；`MarketSnapshotStore::load` `noexcept` 错误路径字符串二次分配可 terminate；manifest 整数解析不严格/未检查读错误；已修复并保持无格式版本变更 | `snapshot_tests` 超 `uint32_t` 容量、`market_snapshot_tests` 全量回归 |
| N3 | P2 | `market_data_loader.hpp`、`market_data_replay.hpp` | 文件/流读错误（badbit）与正常 EOF 不区分，可能返回部分成功；改为显式读错误异常 | `market_data_tests` bad stream/null feed |
| N4 | P3 | `journal.hpp`、`replay.hpp` | 有符号整数解析接受前置空格/`+`；save/load 未检查关闭/读取失败；收紧为严格十进制并补齐错误检查（旧格式兼容不受影响） | `command_journal_tests` strict signed parse；既有 load/roundtrip |
| N5 | P2 | `market_data_generator.hpp` | 长随机游走可产生非正价格并写出不可解析 CSV；初始配置校验移至打开输出前，价格变动钳制保持正买/卖价 | `market_data_generator_tests` 20,000 tick 长游走解析正值 |
| N6 | P3 | `feed_decoder.hpp` | `consume(nullptr,0)` 潜在指针运算 UB、非零 null 未拒绝；增加边界检查 | `market_data_tests` null feed |
| N7 | P2 | 文档/源码一致性 | README/ARCHITECTURE/RECOVERY 将 `OrderBook::retry_pending_events()` 误写为 `TradingEngine` 能力；已更正为 OrderBook 层接口与 TradingEngine `OUTPUT_BLOCKED`/FAILED 阻断语义 | 人工复核文档与源码 |
| N8 | P3 | `test.sh` | `set -e` + `((FAILED++))` 在首个失败时可能提前退出且计数异常；修正为显式算术赋值并引用路径变量 | 脚本审查 |
| N9 | P3 | `CMakeLists.txt` | default build type/flags 在元数据计算之后设置；移动前置并升级项目版本 2.0.1 | 全矩阵干净构建 |
| N10 | P2 | `event_dispatcher.hpp`（R5 附带） | mutable 快照复制回调时，若前序回调销毁后续订阅者对象仍调用其失效捕获（ASan heap-use-after-free）；按活跃订阅 ID 重检修复，既有“回调中注销后当前事件不再调用”语义明确记录并同步测试 | `event_system_tests` + ASan 红/绿 |

注：R3 旧 manifest 无法恢复文件未保存的注册顺序属于数据缺失兼容性边界，不是可通过代码恢复的信息；已明确写入限制而不虚假承诺。

## 6. 修复前后证据与测试真实性

- **红/绿独立反例**（`evidence/red-green/`）：同一 probe 分别以 v2.0.0 worktree 与 v2.0.1 源码编译；r1/r2/r3/r4 行为红绿输出见 `probe_old_vs_new.txt`；r5 ASan UAF 报告 `r5_old_asan.txt`（heap-use-after-free，退出 1）与 `r5_new_asan.txt`（退出 0）；r6 v2.0.0 `subscriber_count(255)` 访问冲突退出 `-1073741819`，v2.0.1 返回 0。
- **既有回归保持**：CTest 默认 44 项在所有配置通过；ObjectPool/OrderBook Move/两阶段异常安全、S2-B2/S2-C1 契约、S2 测试、ITCH/gzip/SHA256 合成验证全部保持通过。
- **测试真实性审查要点**：自定义断言宏不依赖 `assert`/NDEBUG；各测试程序 catch 后返回非 0 退出码；故障注入覆盖真实目标分配点且 ASan/非 ASan 区分为已接受边界；gzip ON 实际编译 zlib 路径并运行正向压缩/CRC 测试，OFF 验证拒绝；NRVO-off 使用完整 flags（含 `/EHsc`）确认真实移动路径；TSan 仅覆盖 CI 声明的异步子集，不夸大为全引擎并发验证。
- **审查修正过程证据**：NRVO-off 首次误用裸露 `/Zc:nrvo-` 覆盖 MSVC 默认 flags（丢失 `/EHsc`）导致测试异常展开异常与文件句柄泄漏；复核后以完整 flags 干净重建 44/44 通过，未将那次失败当作产品缺陷。

## 7. 最终验证矩阵

Windows / MSVC 19.44.35228.0 / CMake 4.4.2 / Ninja，独立干净构建目录：

| 配置 | 结果 | 证据 |
|---|---|---|
| Debug gzip OFF | **44/44** | `evidence/ctest/debug-off-ctest.xml` |
| Debug gzip ON（本地 zlib） | **44/44** | `evidence/ctest/debug-on-ctest.xml` |
| Release gzip OFF | **44/44** | `evidence/ctest/release-off-ctest.xml` |
| Release gzip ON（本地 zlib） | **44/44** | `evidence/ctest/release-on-ctest.xml` |
| ASan（RelWithDebInfo，gzip OFF） | **44/44** | `evidence/ctest/asan-ctest.xml` |
| Release NRVO-off（`/Zc:nrvo-` + 完整基础 flags） | **44/44** | `evidence/ctest/nrvo-off-ctest.xml` |
| Allocation Instrumentation（probe ON） | **46/46** | `evidence/ctest/alloc-probe-ctest.xml` |
| Benchmark Smoke（V2） | **退出 0** | `evidence/logs/bench-smoke-run.log` |
| 最终源码 10,000,000 命令差分（100 seeds × 100,000, `seed_base=0xD1FF0000`，`enum_boundary_v2`） | **通过，退出 0** | `evidence/logs/differential-10m.log` |
| 正式核心 Benchmark（10 独立进程 × 7 次/进程，另含规定 5 进程） | **10/10 退出 0，checksum 一致** | `evidence/perf/core-v201/` |
| V2 系统链路 Benchmark（5 独立进程） | **5/5 退出 0，checksum 一致** | `evidence/perf/v2-v201/` |
| 独立分配探针 `public_feed_allocations` | **退出 0** | `evidence/logs/allocation-probe-run.log` |

Linux GitHub Actions 最终配置与运行结果：见 §10（最终提交推送后核验并更新；CI 覆盖 Release gzip OFF/ON、ASan+UBSan OFF/ON、TSan 异步子集、Allocation Instrumentation、Benchmark Smoke；手动 differential-stress 不冒充 push 自动通过，本轮 10M 由本地最终源码执行）。

## 8. 最终性能与 v2.0.0 对照

- **核心撮合**：同机同 flags 对照，10 进程 × 每进程 7 次；11 场景中位数差异 −3.3% 至 +4.5%，区间高度重叠，矩阵 checksum 两版本一致；撮合核心热路径未改，未发现可归因于 v2.0.1 的明显可重复退化。完整对照表见 [BENCHMARK](BENCHMARK.md) §1.1。
- **V2 系统链路**：5 进程对照；`dispatcher` 中位数 135.93→137.69 ns/op（增加枚举/variant 边界校验，热路径无分配，范围重叠），其余场景 ±3% 内，两版本 legacy/public checksum 一致；公开行情峰值队列与消息统计一致。详见 [BENCHMARK](BENCHMARK.md)。
- **分配探针**：v2.0.1 run 阶段公开场景仍约 27 万–44 万次调用/空间 28–57 MB，与 v2.0.0 基线同量级，不宣称全系统零分配；核心零分配/移动/故障注入回归通过。
- **对象布局**：撮合热路径对象（Order/LimitLevel/索引槽/OrderBook）未变；新增字段仅位于冷路径 checkpoint/replay 结果结构。
- **历史性能证据**：v2.0.0 F4 5 进程核心表与 F3 V2 基线原样保留于 [BENCHMARK](BENCHMARK.md) 与历史证据目录，未改写。

## 9. 已接受限制与兼容性边界

- 保留 v2.0.0 全部既有产品/平台边界（非生产交易所、无真实网络/UDP/多线程撮合/NUMA/生产级 WAL/完整断电一致性/高可用、ITCH 仅合成、不宣称全系统零分配/任意 OOM 恢复/生产延迟 SLA、TSan 仅异步子集等）。
- v2.0.0 旧多品种 Snapshot manifest 按排序品种写行且未保存原始 ID 映射；v2.0.1 新快照按注册顺序写行保持映射，旧文件兼容读取但恢复后 ID 顺序为文件行顺序，调用方需按 Symbol 重新解析/绑定。不声称旧文件可恢复未保存信息。
- 旧 11/12/13 列 Journal 兼容读取与执行，但缺 outcome 记录时 `success()=false` 且 `outcome_comparison_performed=false`；不静默宣称完整验证。
- `PreTradeRisk` 保持教学包装器定位；负 `max_absolute_position` 保守全拒（ADR-012），非正参考价禁用价格偏离检查；金额限额 NaN/负值在构造时拒绝，`+inf` 表示无限制。
- EventDispatcher 非法输入抛 `invalid_argument`（查询接口安全返回 0）；mutable 派发在中途注销/销毁后续订阅者时不再执行该后续回调（与 frozen 一致）；订阅持有对象不可移动。
- 未完成项：Linux 本地环境不可用，Linux ASan/UBSan/TSan 由 GitHub Actions 验证（见 §10）；真实 Nasdaq 数据、真实交易所网络等仍为明确非目标。

## 10. Git、CI 与 Tag

- 本轮正常提交并推送 `main`：最终业务源码/测试/文档/证据提交 `d737686f2fae3eee84b907004f8e41e09bf20155`（`fix: v2.0.1 full source audit correctness hardening`）；保留 `v2.0.0` Tag 不动；随后仅追加 docs/evidence 日志与验收摘要更新提交，并以 annotated tag `v2.0.1` 指向最终交付提交并推送。
- 最终业务源码提交的 GitHub Actions run `49811032993`（[链接](https://github.com/wangwangscodeheart/New-Version-Low-Latency-Matching-Engine-Engineering-/actions/runs/49811032993)）：整体 **completed / success**。
  - `release (OFF)` / `release (ON)`：success
  - `address-undefined-sanitizers (OFF)` / `(ON)`：success（Linux ASan+UBSan 全量）
  - `thread-sanitizer`：success（异步组件专项子集：async logger / async journal / command journal / monitor，非多线程撮合验证）
  - `allocation-instrumentation`：success
  - `benchmark-smoke`：success
  - `differential-stress`：skipped（push 事件；`workflow_dispatch` 手动触发；本轮最终源码 10M 差分已本地重新执行通过）
- 最终验收门槛：全部 65 个源码文件审查完成；43 个测试文件覆盖审查；benchmarks/scripts/CMake/CI 审查；需求追溯完整；R1–R6 关闭；新发现 P0/P1/P2/P3 全部处理或明确为兼容性/平台边界；Windows 全矩阵通过；Linux CI 成功；10M 最终源码差分通过；正式基准完成且无已确认回归；工作区干净且本地/远端一致。

## 11. 最终封板结论

**FINAL AUDIT PASS — v2.0.1 SEALED**

结论限定于本轮实际审查覆盖的 65 个 `src/` 文件、全部测试/基准/构建脚本与配置、已批准的 M1/M2/M3/Batch/S2/F1–F4 需求及上述验证环境；不宣称从数学意义上证明整个 C++ 系统不存在任何缺陷。
