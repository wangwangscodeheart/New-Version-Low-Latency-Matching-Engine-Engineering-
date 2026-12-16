# PROJECT 01｜v2.0.1 全量源码终审报告

**结论：FINAL AUDIT PASS — v2.0.1 SEALED**（限定于本报告所列实际审查覆盖、已批准需求与验证环境；不宣称数学意义上证明整个 C++ 系统不存在任何缺陷）。

## 1. 任务与基线

- 唯一授权仓库：`git@github.com:wangwangscodeheart/New-Version-Low-Latency-Matching-Engine-Engineering-.git`（本地 `D:\Low-Latency-Matching-Engine-Engineering`，分支 `main`）。
- 审查起始基线：`8cf6532d8c8b2db37ca3179fc3e6e550aeee8a4b`（v2.0.0 最终交付提交）；v2.0.0 业务源码提交 `c6bd742e004b8b871bd3c332039ee18acb05bb8c`；Tag `v2.0.0` 保留不动。
- 本轮最终交付：v2.0.1（annotated tag `v2.0.1` 指向最终交付提交；最终提交 SHA/CI 记录见 `FINAL_ACCEPTANCE_SUMMARY.json` 与 `DELIVERY_REPORT.md`）。
- 范围：全量源码逐文件审查、历史批准需求追溯、跨模块契约检查、独立反例与故障复现、已确认缺陷修复、测试覆盖真实性审查、最终跨平台验证、性能对照与正式交付。未新增业务功能，未重写撮合核心，未修改 v2.0.0 历史证据。

## 2. 全量源码审查覆盖

- **源码库存与覆盖**：通过 `git ls-files src` 建立库存；`src/` 共 **65 个文件**（C++ 头文件与源文件），**65/65 实际读取并逐文件审查（100%）**；未审查源码文件：**无**。源码树指纹见 `evidence/logs/src-tree-fingerprint.txt`。
- **机器可读审查账本**：`SOURCE_AUDIT_LEDGER.json`（每个源码文件记录：路径、SHA-256、行数、模块、实现职责、审查状态、核查契约、发现问题、对应测试、跨模块验证、未完成事项；全部 `unresolved_audit_items=[]`）。
- **测试/基准/脚本/构建覆盖**：`tests/` 43 个文件（含 `temporary_test_directory.hpp`、`hash_exception_boundary.hpp` 与所有测试执行源码）全部阅读审查；`benchmarks/` 6 个执行源码全部审查测量边界/状态断言/分配探针；`scripts/` 3 个脚本全部审查；`CMakeLists.txt`、`.github/workflows/ci.yml`、`test.sh` 全部审查。非源码历史日志/CSV/JSON 按需核验。
- **模块分组**：核心状态/撮合（types/commands/events/order/orderbook/配置/索引/价格层/池/状态指标/reference/snapshot/recovery）、V2 系统（MarketManager/TradingEngine/Journal/Audit/Replay/Dispatcher/Monitor/Strategy/Risk/Async/队列）、行情与公开链路（CSV parser/validator/loader/generator/replay/encoder/decoder/gateway/sequence/local book/public publisher）、ITCH 合成（binary reader/decoder/rebuilder/session/ledger/verified input/inspect/SHA256/gzip）、CLI/Demo。

### 2.1 核心撮合与结构审查要点（Phase C）

- **业务语义**：买卖方向、价格优先、同价 FIFO、被动单成交价、部分/完全/跨档成交、GTC/IOC/PostOnly、撤单、重复 ID、已成交 ID 复用、订单池/价格层池/索引满、tick/lot/价格区间/数量边界、CommandSequence/PrioritySequence/EventIndex、业务拒绝与序列拒绝、READY/PENDING/FAILED 状态均与已批准 M1 契约一致；不同规则同时触发时拒绝优先级与 Reference Engine 一致。交叉单残余挂单只能落在新同侧价格层（未交叉簿不变量），因此不会触发已有价格层数量累加溢出。
- **数据结构与所有权**：`ObjectPool` 槽位地址稳定、重复/外来/已释放槽位拒绝、移动唯一所有权；`LimitLevelPool` 借出/归还校验；`FixedOrderIndex` 开放寻址、环绕、sentinel key、prepare/commit 契约、满表删除安全；`PriceLadder` 与 map 一致、BBO 缓存更新/失效、极值配置校验；容量计算/`size_t` 转换/moved-from 对象安全。审查发现 `FixedOrderIndex` 公开构造存在 `capacity*2+1` 溢出回绕与 `next_power_of_two(SIZE_MAX)` 死循环可达路径（OrderBook 自身有 `uint32_t` 上限前置校验，但公开头文件构造可直接触发），已作为 N1 修复。
- **异常安全**：正常/构造失败、资源预留、新价格层创建、事件空间预留、撮合提交、回滚、容器插入失败、两阶段整簿移动、重复移动、Snapshot 恢复、Replay 返回、析构路径与 noexcept 声明全部核查；强/基本异常保证、FAILED 阻断与已接受 STL 内部 OOM 边界区分清楚。未发现新核心业务缺陷。
- **Reference 独立性**：`ReferenceEngine` 独立维护 vector/deque/map 状态与独立事件生成逻辑（仅共享只读配置/类型/事件定义，不共享撮合判断代码）；差分额外复现了拒绝优先级、IOC/PostOnly、极值与快照；最终源码 10M 差分通过。

### 2.2 V2 系统与跨模块审查要点（Phase D/E）

- 命令恰好一次路径、Dispatcher 回调重入/异常、Journal begin/append/commit/abort、Journal 拒收、Journal 接受后外围发布失败、业务状态已修改但输出失败、事件部分后缀、FAILED 阻断与 OrderBook/TradingEngine 恢复职责边界均核查。文档将 OrderBook 层 `retry_pending_events()` 误述为 TradingEngine 能力，已修正（N7）；TradingEngine 实际在 Committed Sink 拒收时返回 `OUTPUT_BLOCKED`/`event_output_incomplete` 并进入 FAILED、中止 Journal 组，不提供引擎级重试接口。
- 多品种注册/重复注册/失败回滚/已有簿替换/旧指针失效与 Snapshot 恢复隔离核查；排除 Thread 并发外无未定义注册路径。
- 异步 I/O：启动失败、worker 生命周期、stop/析构、队列关闭、容量、写/flush/close 失败、资源释放、统计计数、生产者静止契约与已声明不支持并发 stop 边界；未发现新增可达数据竞争/死锁。TSan 仅覆盖 CI 声明异步子集，未冒充全引擎并发验证。
- Journal/Replay/Snapshot 全量审查发现并修复 R1/R3/N2/N4；Replay 对空日志、正常日志、错误日志、重复命令、多品种、命令拒绝、事件缺失/额外、额外/缺失品种、状态比较、事件比较、完整性结论均有对应测试；不允许实际未完整执行却宣称成功。Snapshot 文件头/版本/checksum/长度/截断/非法计数/overflow/容量/订单字段关联/FIFO/优先级/Manifest generation/占位/原子替换/失败后旧簿有效/错误返回 `noexcept` 二次分配均已核查或修复。

### 2.3 行情与 ITCH 审查要点（Phase F）

- CSV 行情：正常/缺字段/多字段/空字段/非法数字/整数溢出/精确四位定点价格/读错误与 EOF 区分/时间倒退/bid>ask/价格跳变/长 stale/数据质量事件/发布失败全部核查；修复 N3/N5。
- 模拟公开行情：Journal 接受边界、公共订单引用、ADD/TRADE/CANCEL/IOC 残量、消息序号、多品种隔离、编码长度/大端序/非法类型/方向/队列整批/字节预算/背压/部分消费/STALE/Checkpoint/重复乱序缺口/独立本地簿对照全部核查；R2 修复并验证恢复前后行为等价性（含初始化标记与 `UINT64_MAX`）。
- ITCH 离线解析：在既有已批准合成 profile 与 22 类元数据/消息范围内核查长度、字节序、截断、未知/错误类型、文件边界、字符字段、Stock Locate、Order Reference、时间戳、Add/Execute/Cancel/Delete/Replace/Trade/Broken Trade、元数据/Session、交易账本与可见簿重建；错误消息不污染旧簿、不留孤儿订单、不破坏价格层聚合或引用映射、不错误推进 Session、不将无效输入标记 COMPLETE（失败置 STALE）。未发现需修改源码的新缺陷。
- SHA256/gzip：标准向量、空输入、分块、长度保护、读取失败、截断/非法 gzip、多成员契约、CRC/ISIZE、摘要不匹配、资源释放、zlib OFF/ON 真实不同编译路径、完整性失败不提交 COMPLETE 全部核查；合成输入验证范围保持，不声称真实 Nasdaq 数据验收。

### 2.4 测试体系与基准/构建真实性（Phase G/H）

- 断言全部为自定义宏/显式异常，不依赖 `NDEBUG`/`assert`；测试程序 catch 后返回非零退出码；CTest 44 项默认注册与目标覆盖完整；无被意外跳过测试；Windows/Linux 配置一致；gzip ON 实际编译 zlib 分支并运行正向测试，OFF 验证禁用拒绝；NRVO-off 使用完整 `/EHsc` 基础 flags 并验证真实移动路径；TSan 仅异步子集。
- 基准审查发现/确认 F4 已修复的 `partial_fill` 断言并按真实工作负载核对；全部基准计时区间/预热/状态清理/检查/统计/校验和/分配探针边界核查；本轮复验核心与 V2 基准全部 0 退出、checksum 一致。
- 发现并修复 `test.sh` 失败计数问题（N8）与 CMake Build Types 配置块顺序/版本（N9）；未扩大任何已接受平台排除范围。

## 3. 原始需求追溯矩阵摘要

完整机器可读矩阵见 `REQUIREMENTS_TRACEABILITY.json`（46 条：45 `IMPLEMENTED` + 1 `OUT_OF_SCOPE` 明确非目标集合）。主要来源：`README.md`/`docs/*.md`、`docs/archive/M1_BATCH_01..10.md`、`M2_PUBLIC_FEED.md`、`M3_NASDAQ_ITCH.md`、`M3_NATIVE_REBUILD.md`、`M3_ITCH_METADATA.md`、`M3_ITCH_REPORT_VALIDATION.md`、`M3_ITCH_INPUT_INTEGRITY.md`、`M3_CI_AND_TEST_ISOLATION.md`、`README_V2.md`、`PUBLIC_FEED_ALLOCATIONS.md`、F3/F4 验收与摘要。

- M1：ADR-007 档位准入/拒单优先级/监控；ADR-008 事件待发批次与失败屏障；ADR-009 整命令 Journal/Replay；ADR-010 枚举校验；ADR-011 新价格层分配失败清理；ADR-012 风控整数极值与状态失效；ADR-013 池归还/移动所有权；ADR-014 多品种 Snapshot generation 禁复用；ADR-015 异步日志失败可见性；ADR-016 Audit 导出错误报告 — 全部实现并有测试，当前范围内无 MISSING/PARTIAL/DEFECTIVE。
- M2：公开行情投影/公共引用/编码/有界整批/解码/独立本地簿/SequenceTracker/STALE/Checkpoint 与独立分配探针 — 全部实现；R2/R3/R5/R6 补强后验证通过。
- M3：ITCH BinaryFILE/typed 解码/原生重建/元数据/报告会话/交易账本/SHA256/gzip/CI 隔离 — 全部在合成验证 profile 范围内实现并测试。
- S2-A/S2-B2/S2-C1/S2-C2/F1–F4：两阶段移动所有权/异常安全、原生分配边界、公开行情契约、提交后交付、CSV 行情质量、公开链路恢复、ITCH 完整性、v2.0.0 发布基线 — 全部保持并通过最终回归；F3 10M 与 F4 结果历史保留，v2.0.1 重新执行 10M。
- 非目标（FOK/Replace 撮合指令/STP/真实交易所与 Nasdaq 网络接入/UDP/多线程撮合/NUMA/生产级 WAL/高可用/完整账户资金/生产风控平台/回溯系统/任意 OOM 全域恢复/新的大型第三方依赖/撮合核心重写）标记 `OUT_OF_SCOPE`；ITCH 现有 Replace 消息处理已审查并测试。

## 4. R1–R6 处置结果

详见 `DELIVERY_REPORT.md` §4 与修复源码/测试/红绿证据。摘要：

- **R1 CLOSED**：`replay_v2.hpp` 全集品种比较+逐字段/hash 状态；无 expected manager 或旧日志无 outcome 不宣称完整成功；检测 submit 阻断/输出不完整；诊断序列补齐；非法 legacy 枚举前置拒绝。`journal_replay_tests` 新增回归；红/绿 probe r1。
- **R2 CLOSED**：`SequenceTracker::has_last` + checkpoint 初始化标记；未初始化恢复保持 FIRST；显式零锚点保留；`UINT64_MAX` 边界；失败原子性；分配失败事务性。`feed_gateway`/`public_feed`/`allocation_failure` 回归；probe r2。
- **R3 CLOSED**：多品种 Snapshot manifest 按注册顺序写行/同序恢复，无格式版本变化；旧 manifest 兼容但无法恢复未存映射（限制明确）；恢复后 Symbol/InstrumentId 提交、风控重绑定、Replay 全品种状态验证。`market_snapshot_tests` 新测试；probe r3。
- **R4 CLOSED**：RiskLimits 构造拒绝 NaN/负金额限额，允许 0/+inf；保留 ADR-012 负仓位限额保守全拒与非正参考价禁用偏离；非法 Side/TIF/valueless 命令返回 `INVALID_ORDER`。`risk_engine_tests` 扩展；probe r4。
- **R5 CLOSED**：订阅持有对象全部不可复制/移动（static_assert）；EventDispatcher mutable 派发按订阅 ID 重检活跃性，销毁/注销后续订阅者不调用悬空捕获；ASan 红/绿证据。`event_system_tests` 新生命周期测试。
- **R6 CLOSED**：非法枚举/type-payload 不一致在 subscribe/publish 前置拒绝，mutable/frozen 无部分派发、无状态变更；`subscriber_count` 安全返回 0；有效热路径仅轻量检查无分配。`event_system_tests` 新边界测试；probe r6（旧代码访问冲突，新代码安全）。

## 5. 本轮新发现缺陷

见 `DELIVERY_REPORT.md` §5（N1–N10）与审查账本：FixedOrderIndex 容量溢出；Snapshot 计数下溢/容量上限/`noexcept` 错误路径/manifest 严格解析与读错误；Loader/Replay 读错误；Journal 有符号整数与文件错误检查；Synthetic generator 非正价格；FeedDecoder null/empty；TradingEngine 重试 API 文档错误；test.sh；CMake build type 顺序/版本；EventDispatcher mutable 销毁 UAF。全部已修复/明确处理并有回归测试，无剩余未处理 P0/P1/P2。

## 6. 跨模块组合验证

- **Snapshot → InstrumentId 映射 → 按 Symbol/InstrumentId 提交 → 风控重绑定 → Journal 后缀 Replay**：非字母注册顺序 `ZZZ/AAA/MMM` 全链路通过，最终全品种状态与源一致，manifest 行顺序保持注册顺序。
- **Journal 接受 → PublicFeed 投影 → 编码/解码 → Gateway/SequenceTracker → 独立本地簿 → Checkpoint 恢复等价性**：全矩阵、public_feed/public_feed_benchmark 与 allocation_failure 故障注入通过；未初始化/部分初始化/显式零锚点/STALE/`UINT64_MAX` 行为一致。
- **EventDispatcher → Journal/Audit/Monitor/AsyncLogger/Strategy/RiskChecked**：订阅生命周期、重新附加、Dispatcher 先析构、回调中注销/销毁后续订阅者、非法事件边界在 mutable/frozen 下通过；ASan 全量通过。
- **Snapshot/Replay/风险组合**：R1/R3/R4 组合测试通过；旧 manifest/旧无 outcome Journal 的兼容边界明确且不虚假成功。

## 7. 最终验证矩阵（实际执行）

Windows / MSVC 19.44.35228.0 / CMake 4.4.2 / Ninja，独立干净构建目录：

- Debug gzip OFF：44/44；Debug gzip ON：44/44；Release gzip OFF：44/44；Release gzip ON：44/44；ASan（RelWithDebInfo）：44/44；Release NRVO-off（完整 `/EHsc` + `/Zc:nrvo-`）：44/44；Allocation Instrumentation：46/46；Benchmark Smoke：退出 0；正式核心 benchmark：10/10 进程退出 0，checksum `17196510808551846197`；V2 benchmark：5/5 进程退出 0，checksum 一致；最终源码 10M 差分（100×100,000，`seed_base=0xD1FF0000`，`enum_boundary_v2`）：通过，退出 0；独立分配探针：退出 0。
- 原始证据：`evidence/ctest/*.xml`、`evidence/logs/`、`evidence/perf/`、`evidence/red-green/`。
- Linux CI（GitHub Actions）：最终业务源码提交 `d737686f2fae3eee84b907004f8e41e09bf20155` run `49811032993` 全部成功（Release gzip OFF/ON、ASan+UBSan gzip OFF/ON、TSan 异步子集、Allocation Instrumentation、Benchmark Smoke；`differential-stress` push skipped/手动触发）；见 `FINAL_ACCEPTANCE_SUMMARY.json` 与 `DELIVERY_REPORT.md` §10。本地无 Linux 环境，未在本地伪称执行；Windows 未运行 UBSan/TSan 属已接受工具链限制。

## 8. 性能复验与 v2.0.0 对照

- 核心 benchmark：同机同 flags 与 v2.0.0 基线 10 进程 ×7 次对照，中位数差异 −3.3%～+4.5%，样本范围重叠，checksum 一致；撮合热路径源码未改，未发现可归因于 v2.0.1 的明显可重复退化。
- V2 系统链路：5 进程对照；`dispatcher` +1.3%（新增边界校验、无分配、范围重叠），其余 ±3% 内，legacy/public checksum 一致；公开行情统计一致。
- 分配探针：run 阶段公开场景约 27.2–44.0 万次调用/28.6–57.1 MB，与 v2.0.0 同量级，仍不宣称全系统零分配。详情见 `docs/BENCHMARK.md` §1.1 与 `evidence/perf/`。

## 9. 已接受限制与未完成事项

- 已接受产品/平台限制见 `docs/CURRENT_LIMITATIONS.md`：非生产交易所、无真实网络/UDP/真实 Nasdaq 数据/多线程撮合/NUMA/生产级 WAL/完整断电一致性/高可用、ITCH 仅合成验证、不宣称全系统零分配/任意 OOM 全域恢复/生产延迟 SLA、TSan 仅异步子集、MSVC 不支持 UBSan/TSan、替换 new/delete 故障程序对 ASan 分配族覆盖有限。
- 兼容性限制：v2.0.0 旧多品种 manifest 未保存原始注册顺序，恢复只能按旧文件行顺序分配 ID；旧 11/12/13 列 Journal 无 outcome 时可兼容重放但不宣称完整验证成功；非正参考价禁用偏离检查、负仓位限额保守全拒。
- 未完成事项：无未闭源码审查项（账本 65/65，`unresolved_audit_items=[]`）；Linux CI 待最终提交推送后核验（结果记录于最终验收摘要/交付报告）；真实 Nasdaq/交易所网络等为非目标而非本轮未完成项。

## 10. 最终输出摘要（A–Q）

- **A 仓库与基线**：仓库/分支/起始基线如上；v2.0.0 Tag 保留不动。
- **B 审查数量与覆盖**：src 65/65（100%）；tests 43/43；benchmarks 6/6 执行源码；scripts 3/3；CMake/CI 全覆盖。
- **C 未审查文件**：无源码未审查；非目标真实 Nasdaq 数据/真实交易所环境未执行（非目标）。
- **D 需求追溯摘要**：46 条（45 IMPLEMENTED，1 OUT_OF_SCOPE 非目标汇总），见 `REQUIREMENTS_TRACEABILITY.json`。
- **E R1–R6**：全部 CLOSED 并修复/测试/红绿验证，见 §4。
- **F 新发现缺陷**：N1–N10 已处理，见 §5 与 DELIVERY_REPORT。
- **G 修改统计**：见最终 Git 提交 `git show --stat`：业务源码 23 文件、测试 16 文件、CMake/test.sh + 正式文档与 v2.0.1 审计证据（共 41 个原有跟踪文件修改；测试文件新增回归，不新增拆分测试目标，默认 CTest 仍为 44 项，分配探针配置 46 项）。
- **H 红绿证据**：`evidence/red-green/probe_old_vs_new.txt`、`r5_old_asan.txt`（heap-use-after-free）、`r5_new_asan.txt`、r6 旧代码访问冲突退出码。
- **I 跨模块验证**：见 §6。
- **J 最终测试矩阵**：见 §7。
- **K 10M 差分**：最终源码 100×100,000 通过，日志 `evidence/logs/differential-10m.log`。
- **L 性能与 v2.0.0 对照**：见 §8 与 `docs/BENCHMARK.md`。
- **M 剩余 P0/P1/P2/P3**：P0/P1/P2 当前范围内无未关闭；P3 已在本轮收口；非目标/已接受平台限制单列。
- **N 已接受限制**：见 §9 与 `docs/CURRENT_LIMITATIONS.md`。
- **O 最终 Git/CI/Tag**：最终提交 SHA、CI run URL 与 annotated tag `v2.0.1` 见 `FINAL_ACCEPTANCE_SUMMARY.json` 与最终 Git 状态；Tag 仅在最终提交 CI 成功后创建并推送。
- **P 审查账本/追溯路径**：`docs/validation/v2.0.1-final-audit/SOURCE_AUDIT_LEDGER.json`、`REQUIREMENTS_TRACEABILITY.json`。
- **Q 最终结论**：**FINAL AUDIT PASS — v2.0.1 SEALED**（限定覆盖与环境下）。
