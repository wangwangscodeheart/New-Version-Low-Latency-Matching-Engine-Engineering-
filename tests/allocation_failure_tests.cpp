// Executable-local allocation replacements: never linked into demos/benchmarks.
#include "command_journal.hpp"
#include "async_logger.hpp"
#include "feed_encoder.hpp"
#include "market_data_gateway.hpp"
#include "event_sink.hpp"
#include "price_level_store.hpp"
#include "replay.hpp"
#include "snapshot_recovery.hpp"
#include "trading_engine.hpp"
#include "hash_exception_boundary.hpp"
#include <cstdlib>
#include <array>
#include <cstdio>
#include <exception>
#include <iostream>
#include <limits>
#include <map>
#include <new>
#include <optional>
#include <sstream>
#include <type_traits>
#ifdef _WIN32
#include <malloc.h>
#endif

namespace allocation_fault {
thread_local size_t remaining = 0;
thread_local bool armed = false;
thread_local bool triggered = false;
thread_local size_t attempts = 0;
struct ResourceCounts { size_t allocated = 0, released = 0; };
thread_local ResourceCounts* resources = nullptr;
struct ResourceScope {
    ResourceCounts counts;
    ResourceCounts* previous = resources;
    ResourceScope() noexcept { resources = &counts; }
    ~ResourceScope() noexcept { resources = previous; }
    ResourceScope(const ResourceScope&) = delete;
    ResourceScope& operator=(const ResourceScope&) = delete;
};

void record_allocation() noexcept { if (resources) ++resources->allocated; }
void release(void* value) noexcept {
    if (value && resources) ++resources->released;
    std::free(value);
}

void checkpoint() {
    if (fault_boundary::observe(armed) || !armed) return;
    ++attempts;
    if (remaining == 0) {
        armed = false; // Exception handling/diagnostics must be able to allocate.
        triggered = true;
        throw std::bad_alloc();
    }
    --remaining;
}
void* allocate(size_t size) {
    checkpoint();
    if (void* result = std::malloc(size == 0 ? 1 : size)) { record_allocation(); return result; }
    throw std::bad_alloc();
}
void* allocate_aligned(size_t size, size_t alignment) {
    checkpoint();
    size = size == 0 ? 1 : size;
#ifdef _WIN32
    if (void* result = _aligned_malloc(size, alignment)) { record_allocation(); return result; }
#else
    if (size > std::numeric_limits<size_t>::max() - (alignment - 1)) throw std::bad_alloc();
    const size_t rounded = (size + alignment - 1) / alignment * alignment;
    if (void* result = std::aligned_alloc(alignment, rounded)) { record_allocation(); return result; }
#endif
    throw std::bad_alloc();
}
void free_aligned(void* value) noexcept {
    if (value && resources) ++resources->released;
#ifdef _WIN32
    _aligned_free(value);
#else
    std::free(value);
#endif
}
using fault_boundary::Observation;
template<typename Function>
Observation inject(size_t successful_allocations, Function&& function,
                   fault_boundary::Domain domain = fault_boundary::Domain::all) {
    const fault_boundary::Scan scan(domain);
    remaining = successful_allocations;
    triggered = false;
    attempts = 0;
    armed = true;
    bool threw = false;
    try { function(); }
    catch (const std::bad_alloc&) { threw = true; }
    catch (...) { armed = false; throw; }
    armed = false; // Disable before assertions, streams, snapshots, or copies.
    return {threw, triggered, attempts, fault_boundary::verify(scan.counts, attempts)};
}
} // namespace allocation_fault

void* operator new(size_t size) { return allocation_fault::allocate(size); }
void* operator new[](size_t size) { return allocation_fault::allocate(size); }
void operator delete(void* value) noexcept { allocation_fault::release(value); }
void operator delete[](void* value) noexcept { allocation_fault::release(value); }
void operator delete(void* value, size_t) noexcept { allocation_fault::release(value); }
void operator delete[](void* value, size_t) noexcept { allocation_fault::release(value); }
void* operator new(size_t size, const std::nothrow_t&) noexcept {
    try { return allocation_fault::allocate(size); } catch (...) { return nullptr; }
}
void* operator new[](size_t size, const std::nothrow_t&) noexcept {
    try { return allocation_fault::allocate(size); } catch (...) { return nullptr; }
}
void operator delete(void* value, const std::nothrow_t&) noexcept { allocation_fault::release(value); }
void operator delete[](void* value, const std::nothrow_t&) noexcept { allocation_fault::release(value); }
void* operator new(size_t size, std::align_val_t alignment) {
    return allocation_fault::allocate_aligned(size, static_cast<size_t>(alignment));
}
void* operator new[](size_t size, std::align_val_t alignment) {
    return allocation_fault::allocate_aligned(size, static_cast<size_t>(alignment));
}
void operator delete(void* value, std::align_val_t) noexcept { allocation_fault::free_aligned(value); }
void operator delete[](void* value, std::align_val_t) noexcept { allocation_fault::free_aligned(value); }
void operator delete(void* value, size_t, std::align_val_t) noexcept { allocation_fault::free_aligned(value); }
void operator delete[](void* value, size_t, std::align_val_t) noexcept { allocation_fault::free_aligned(value); }
void* operator new(size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept {
    try { return allocation_fault::allocate_aligned(size, static_cast<size_t>(alignment)); }
    catch (...) { return nullptr; }
}
void* operator new[](size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept {
    try { return allocation_fault::allocate_aligned(size, static_cast<size_t>(alignment)); }
    catch (...) { return nullptr; }
}
void operator delete(void* value, std::align_val_t, const std::nothrow_t&) noexcept {
    allocation_fault::free_aligned(value);
}
void operator delete[](void* value, std::align_val_t, const std::nothrow_t&) noexcept {
    allocation_fault::free_aligned(value);
}

#define TEST_ASSERT(x) do { if (!(x)) throw std::runtime_error("assertion failed: " #x); } while(false)

namespace {
Command order(uint64_t sequence, Side side, int64_t price, uint64_t volume,
              TimeInForce tif = TimeInForce::GTC) {
    return NewOrderCommand(CommandSequence(sequence), OrderId(sequence), side, Price(price), Quantity(volume), tif);
}
void assert_failed_and_blocked(OrderBook& book, uint64_t next_sequence) {
    TEST_ASSERT(book.event_output_state() == EventOutputState::FAILED && !book.ready_for_commands());
    FixedEventBuffer<4> sink;
    const auto before = book.capture_state();
    const Command next = order(next_sequence, Side::BUY, 1'000'000, 1);
    TEST_ASSERT(book.process(next).status == ProcessStatus::OUTPUT_BLOCKED);
    TEST_ASSERT(book.process(next, sink).status == ProcessStatus::OUTPUT_BLOCKED);
    TEST_ASSERT(!book.retry_pending_events(sink) && sink.size() == 0);
    TEST_ASSERT(book.capture_state() == before);
    bool blocked_snapshot = false;
    try { (void)book.create_snapshot(); } catch (const std::logic_error&) { blocked_snapshot = true; }
    TEST_ASSERT(blocked_snapshot);
}

void test_store_returns_acquired_level_when_map_allocation_fails() {
    LimitLevelPool pool(2);
    PriceLevelStore<std::greater<int64_t>> store(pool);
    const auto failed = allocation_fault::inject(0, [&] { store.get_or_create(1'000'000); });
    TEST_ASSERT(failed.threw && failed.hit && failed.allocations == 1);
    TEST_ASSERT(store.empty() && pool.available() == 2 && !store.find(1'000'000));
    auto first = store.get_or_create(1'000'000).first;
    const auto existing = allocation_fault::inject(0, [&] { (void)store.get_or_create(1'000'000); });
    TEST_ASSERT(!existing.threw && !existing.hit && existing.allocations == 0);
    const auto second = allocation_fault::inject(0, [&] { store.get_or_create(1'010'000); });
    TEST_ASSERT(second.threw && second.hit && store.size() == 1);
    TEST_ASSERT(store.find(1'000'000) == first && pool.available() == 1);
    TEST_ASSERT(store.erase(1'000'000) == 1 && pool.available() == 2);
}

template<typename Compare>
void test_ordinary_store_construction(const char* label) {
    using Store = PriceLevelStore<Compare>;
    using Map = std::map<int64_t, LimitLevel*, Compare>;
    static_assert(std::is_nothrow_constructible_v<Store, LimitLevelPool&> ==
                  std::is_nothrow_default_constructible_v<Map>);
    static_assert(std::is_move_constructible_v<Store>);
    static_assert(!std::is_move_assignable_v<Store>);
    static_assert(std::is_nothrow_move_constructible_v<Store> ==
                  (std::is_nothrow_default_constructible_v<Map> &&
                   std::is_nothrow_swappable_v<Map>));
    static_assert(std::is_move_constructible_v<OrderBook>);
    static_assert(!std::is_nothrow_move_constructible_v<OrderBook>);
    static_assert(!std::is_copy_constructible_v<OrderBook>);
    static_assert(!std::is_move_assignable_v<OrderBook>);
    static_assert(!std::is_copy_constructible_v<LimitLevelPool>);
    static_assert(!std::is_copy_assignable_v<LimitLevelPool>);
    static_assert(!std::is_move_constructible_v<LimitLevelPool>);
    static_assert(!std::is_move_assignable_v<LimitLevelPool>);
    static_assert(std::is_move_constructible_v<FixedOrderIndex>);
    static_assert(!std::is_nothrow_move_constructible_v<FixedOrderIndex>);
    static_assert(!std::is_move_assignable_v<FixedOrderIndex>);
    static_assert(std::is_move_constructible_v<PriceLadder>);
    static_assert(!std::is_nothrow_move_constructible_v<PriceLadder>);
    static_assert(!std::is_move_assignable_v<PriceLadder>);
    for (size_t capacity : {size_t{0}, size_t{2}, size_t{8}}) {
        LimitLevelPool pool(capacity);
        PriceLevelStore<Compare> existing(pool);
        LimitLevel* retained = capacity ? existing.get_or_create(100).first : nullptr;
        const size_t available = pool.available();
        bool completed = false;
        for (size_t budget = 0; budget < 32; ++budget) {
            allocation_fault::Observation observed{};
            allocation_fault::ResourceCounts totals;
            bool valid = false;
            {
                allocation_fault::ResourceScope resources;
                observed = allocation_fault::inject(budget, [&] {
                    PriceLevelStore<Compare> candidate(pool);
                    valid = candidate.empty() && candidate.size() == 0
                        && candidate.begin() == candidate.end() && !candidate.find(100);
                });
                totals = resources.counts;
            }
            TEST_ASSERT(totals.allocated == totals.released);
            TEST_ASSERT(pool.capacity() == capacity && pool.available() == available);
            TEST_ASSERT(existing.find(100) == retained && existing.size() == (capacity ? 1u : 0u));
            if (observed.hit) {
                TEST_ASSERT(observed.threw && observed.allocations == budget + 1);
                TEST_ASSERT(totals.allocated == budget);
                PriceLevelStore<Compare> retry(pool);
                TEST_ASSERT(retry.empty() && pool.available() == available);
            } else {
                TEST_ASSERT(!observed.threw && valid && observed.allocations == budget);
                std::cout << "ordinary_store " << label << " capacity=" << capacity
                          << " failpoints=" << budget << " resources=" << totals.allocated
                          << '/' << totals.released << '\n';
                completed = true;
                break;
            }
        }
        TEST_ASSERT(completed);
        if (retained) TEST_ASSERT(existing.erase(100) == 1 && pool.available() == capacity);
    }
    LimitLevelPool pool(2);
    PriceLevelStore<Compare> store(pool);
    const auto minimum = std::numeric_limits<int64_t>::min();
    const auto maximum = std::numeric_limits<int64_t>::max();
    auto* low = store.get_or_create(minimum).first;
    auto* high = store.get_or_create(maximum).first;
    TEST_ASSERT(low && high && low != high && pool.available() == 0);
    TEST_ASSERT(store.find(minimum) == low && store.find(maximum) == high);
    TEST_ASSERT(store.begin()->first == (Compare{}(minimum, maximum) ? minimum : maximum));
    TEST_ASSERT(!store.get_or_create(0).first && store.size() == 2);
    TEST_ASSERT(store.erase(minimum) == 1 && store.erase(maximum) == 1 && pool.available() == 2);
}

template<typename Function>
void scan_ordinary_candidate(const char* label, Function&& construct) {
    for (size_t budget = 0; budget < 128; ++budget) {
        allocation_fault::Observation observed{};
        allocation_fault::ResourceCounts totals;
        {
            allocation_fault::ResourceScope resources;
            observed = allocation_fault::inject(budget, construct);
            totals = resources.counts;
        }
        TEST_ASSERT(totals.allocated == totals.released);
        if (observed.hit) {
            TEST_ASSERT(observed.threw && observed.allocations == budget + 1 && totals.allocated == budget);
            construct(); // A normal retry must remain usable after each failed candidate.
        } else {
            TEST_ASSERT(!observed.threw && observed.allocations == budget);
            std::cout << label << " failpoints=" << budget << " resources="
                      << totals.allocated << '/' << totals.released << '\n';
            return;
        }
    }
    TEST_ASSERT(false); // A missing successful endpoint is a coverage failure.
}

void test_ordinary_level_pool_construction() {
    LimitLevelPool existing(1);
    auto* retained = existing.acquire(Price(123));
    for (size_t capacity : {size_t{0}, size_t{1}, size_t{4}}) {
        scan_ordinary_candidate("ordinary_level_pool", [&] {
            LimitLevelPool candidate(capacity);
            TEST_ASSERT(candidate.capacity() == capacity && candidate.available() == capacity);
            std::array<LimitLevel*, 4> levels{};
            for (size_t i = 0; i < capacity; ++i) {
                levels[i] = candidate.acquire(Price(static_cast<int64_t>(i)));
                TEST_ASSERT(levels[i] && levels[i]->empty());
            }
            TEST_ASSERT(!candidate.acquire(Price(100)));
            for (size_t i = 0; i < capacity; ++i) candidate.release_owned_empty(levels[i]);
            TEST_ASSERT(candidate.available() == capacity);
        });
        TEST_ASSERT(existing.available() == 0 && retained->price == Price(123));
    }
    existing.release_owned_empty(retained);
    TEST_ASSERT(existing.available() == 1);
}

void test_ordinary_book_construction() {
    OrderBook existing(4);
    TEST_ASSERT(existing.process(order(1, Side::BUY, 1'000'000, 2)).applied());
    const auto before = existing.capture_state();
    for (size_t capacity : {size_t{0}, size_t{4}}) {
        for (bool record_events : {false, true}) {
            scan_ordinary_candidate("ordinary_book", [&] {
                OrderBook candidate(capacity, record_events);
                TEST_ASSERT(candidate.capacity() == capacity && candidate.active_order_count() == 0);
                TEST_ASSERT(candidate.ready_for_commands() && candidate.check_invariants());
            });
            TEST_ASSERT(existing.capture_state() == before && existing.check_invariants());
        }
    }
    for (bool invalid_ladder : {false, true}) {
        allocation_fault::ResourceCounts totals;
        bool rejected = false;
        {
            allocation_fault::ResourceScope resources;
            try {
                PriceLadderConfig ladder;
                InstrumentConfig rules;
                if (invalid_ladder) ladder.tick = 0; else rules.lot_size = 0;
                OrderBook candidate(4, true, ladder, 2, rules);
            } catch (const std::invalid_argument&) { rejected = true; }
            totals = resources.counts;
        }
        TEST_ASSERT(rejected && totals.allocated == totals.released);
        TEST_ASSERT(existing.capture_state() == before && existing.check_invariants());
    }
}

void test_ordinary_constructor_callers() {
    MarketManager manager(EmptyMarketManagerTag{});
    InstrumentRuntimeConfig config;
    config.order_capacity = 4;
    const Symbol original("AAPL"), target("NVDA");
    TEST_ASSERT(manager.register_symbol(original, config));
    auto* old = manager.find_book(original);
    TEST_ASSERT(old->process(order(1, Side::SELL, 1'000'000, 2)).applied());
    const auto before = old->capture_state();
    const auto snapshot = old->create_snapshot();
    const auto id = manager.resolve(original);
    const auto* old_symbol = manager.symbol(id);
    const auto prefix = allocation_fault::inject(std::numeric_limits<size_t>::max(), [&] {
        auto candidate = std::make_unique<OrderBook>(config.order_capacity);
    });
    TEST_ASSERT(!prefix.hit && !prefix.threw && prefix.allocations > 0);
    for (size_t budget = 0; budget < prefix.allocations; ++budget) {
        allocation_fault::Observation observed{};
        allocation_fault::ResourceCounts totals;
        {
            allocation_fault::ResourceScope resources;
            observed = allocation_fault::inject(budget, [&] { manager.register_symbol(target, config); });
            totals = resources.counts;
        }
        TEST_ASSERT(observed.hit && observed.threw && observed.allocations == budget + 1);
        TEST_ASSERT(totals.allocated == totals.released && manager.symbol_count() == 1);
        TEST_ASSERT(!manager.resolve(target).valid() && !manager.find_book(target));
        TEST_ASSERT(manager.resolve(original) == id && manager.symbol(id) == old_symbol);
        TEST_ASSERT(manager.find_book(original) == old && old->capture_state() == before && old->check_invariants());
    }
    // Validate/copy succeeds first; inject only the subsequent ordinary Book construction.
    // Earlier intrinsic hash-proxy OOM is a separate, deliberately unmodified boundary.
    const auto validation = allocation_fault::inject(std::numeric_limits<size_t>::max(), [&] {
        TEST_ASSERT(SnapshotRecovery::validate(snapshot, config.order_capacity) == SnapshotRestoreError::NONE);
    });
    const auto copying = allocation_fault::inject(std::numeric_limits<size_t>::max(), [&] {
        auto copied = snapshot.active_orders;
    });
    TEST_ASSERT(!validation.hit && !validation.threw && !copying.hit && !copying.threw);
    const size_t skipped = validation.allocations + copying.allocations;
    for (size_t budget = 0; budget < prefix.allocations; ++budget) {
        SnapshotRestoreResult result;
        allocation_fault::Observation observed{};
        allocation_fault::ResourceCounts totals;
        {
            allocation_fault::ResourceScope resources;
            observed = allocation_fault::inject(skipped + budget, [&] {
                result = SnapshotRecovery::restore(snapshot, config.order_capacity);
            });
            totals = resources.counts;
        }
        TEST_ASSERT(observed.hit && !observed.threw && observed.allocations == skipped + budget + 1);
        TEST_ASSERT(result.error == SnapshotRestoreError::ALLOCATION_FAILURE && !result.book);
        TEST_ASSERT(totals.allocated == totals.released && old->capture_state() == before && old->check_invariants());
    }
    auto retry = SnapshotRecovery::restore(snapshot, config.order_capacity);
    TEST_ASSERT(retry.success() && retry.book->check_invariants() && retry.book->capture_state() == before);
    TEST_ASSERT(manager.register_symbol(target, config) && manager.resolve(target) == InstrumentId(1));
    TEST_ASSERT(manager.find_book(original) == old && old->capture_state() == before);
    std::cout << "ordinary_callers constructor_points=" << prefix.allocations
              << " snapshot_preconstructor_prefix=" << skipped << ", no publication; retry valid\n";
}

void test_price_ladder_validation_and_recoverable_oom() {
    MarketManager manager(EmptyMarketManagerTag{});
    InstrumentRuntimeConfig config;
    config.order_capacity = 4;
    const Symbol target("AAPL"), other("TSLA");
    TEST_ASSERT(manager.register_symbol(target, config) && manager.register_symbol(other, config));
    OrderBook* original = manager.find_book(target);
    OrderBook* untouched = manager.find_book(other);
    TEST_ASSERT(original->process(order(1, Side::SELL, 1'000'000, 2)).applied());
    TEST_ASSERT(original->process(order(2, Side::SELL, 1'000'000, 3)).applied());
    const auto before = original->capture_state();
    const auto events = original->engine_events();
    const auto other_before = untouched->capture_state();
    const auto snapshot = original->create_snapshot();
    const auto target_id = manager.resolve(target), other_id = manager.resolve(other);
    const auto minimum = std::numeric_limits<int64_t>::min();
    const auto maximum = std::numeric_limits<int64_t>::max();
    // Query the STL oracle before arming; do not allocate a giant ladder.
    const size_t limit = std::vector<LimitLevel*>{}.max_size();
    TEST_ASSERT(limit > 0 && limit <= static_cast<uint64_t>(maximum));
    const std::array<PriceLadderConfig, 10> cases{{
        {}, {minimum, minimum, 1}, {maximum, maximum, 1}, {minimum, -1, maximum},
        {0, static_cast<int64_t>(limit - 1), 1},
        {0, static_cast<int64_t>(limit), 1},
        {minimum, maximum - 1, 2}, {0, 2, 0}, {0, 2, minimum}, {0, 3, 2}
    }};
    unsigned accepted_mask = 0;
    const auto validation = allocation_fault::inject(0, [&] {
        for (size_t i = 0; i < cases.size(); ++i) {
            if (PriceLadder::valid_config(cases[i])) accepted_mask |= 1u << i;
        }
    });
    TEST_ASSERT(!validation.hit && !validation.threw && validation.allocations == 0);
    TEST_ASSERT(accepted_mask == 31);
    const auto construction = allocation_fault::inject(0, [&] { PriceLadder candidate(config.price_ladder); });
    TEST_ASSERT(construction.hit && construction.threw && construction.allocations == 1);
    SnapshotRestoreResult restored;
    const auto recovery = allocation_fault::inject(0, [&] {
        restored = SnapshotRecovery::restore(snapshot, config.order_capacity);
        if (restored.success()) manager.install_restored_book(target, std::move(restored.book));
    });
    TEST_ASSERT(recovery.hit && !recovery.threw && recovery.allocations == 1);
    TEST_ASSERT(restored.error == SnapshotRestoreError::ALLOCATION_FAILURE && !restored.book);
    TEST_ASSERT(manager.symbol_count() == 2 && manager.resolve(target) == target_id && manager.resolve(other) == other_id);
    TEST_ASSERT(manager.find_book(target) == original && manager.find_book(other) == untouched);
    TEST_ASSERT(original->capture_state() == before && original->engine_events() == events);
    TEST_ASSERT(untouched->capture_state() == other_before);
    TEST_ASSERT(original->ready_for_commands() && original->check_invariants() && untouched->check_invariants());
    // Continue the original book: same-price FIFO and exact trade payloads survive.
    TEST_ASSERT(original->process(order(3, Side::BUY, 1'000'000, 3)).applied());
    TEST_ASSERT(original->engine_events().size() == events.size() + 2);
    const auto& first = std::get<TradeEvent>(original->engine_events()[events.size()]);
    const auto& second = std::get<TradeEvent>(original->engine_events()[events.size() + 1]);
    TEST_ASSERT(first.passive_order_id == OrderId(1) && first.aggressive_order_id == OrderId(3));
    TEST_ASSERT(first.price == Price(1'000'000) && first.quantity == Quantity(2) && first.event_index == EventIndex(0));
    TEST_ASSERT(second.passive_order_id == OrderId(2) && second.aggressive_order_id == OrderId(3));
    TEST_ASSERT(second.price == Price(1'000'000) && second.quantity == Quantity(1) && second.event_index == EventIndex(1));
    TEST_ASSERT(original->active_order_count() == 1 && original->check_invariants());
    std::cout << "ladder validation allocations=0; construction OOM caught; restore OOM unpublished; FIFO/trades valid\n";
}

void test_new_level_failure_cleans_unlinked_order_and_fails_closed() {
    for (Side side : {Side::BUY, Side::SELL}) {
        for (bool record : {true, false}) {
            OrderBook book(4, record);
            FixedEventBuffer<4> sink;
            const Command command = order(1, side, 1'000'000, 1);
            const auto failure = allocation_fault::inject(0, [&] { book.process(command, sink); });
            TEST_ASSERT(failure.threw && failure.hit && failure.allocations == 1);
            TEST_ASSERT(sink.size() == 0 && book.engine_events().empty());
            std::cout << "new_level side=" << to_string(side) << " record=" << record
                      << " indexed=" << book.active_order_count()
                      << " free_levels=" << book.available_level_slots() << '\n';
            TEST_ASSERT(book.active_order_count() == 0 && book.available_level_slots() == 4);
            TEST_ASSERT(book.check_invariants());
            TEST_ASSERT(book.last_applied_command_sequence() == CommandSequence(0));
            assert_failed_and_blocked(book, 1);
        }
    }
}

void test_partial_match_failure_keeps_trades_but_not_orphaned_aggressive_order() {
    for (Side aggressive : {Side::BUY, Side::SELL}) {
        OrderBook book(4);
        NullEventSink seed;
        const Side passive = aggressive == Side::BUY ? Side::SELL : Side::BUY;
        const int64_t first_price = aggressive == Side::BUY ? 1'000'000 : 1'020'000;
        const int64_t limit = aggressive == Side::BUY ? 1'020'000 : 1'000'000;
        book.process(order(1, passive, first_price, 1), seed);
        book.process(order(2, passive, 1'010'000, 1), seed);
        FixedEventBuffer<4> sink;
        const Command sweep = order(3, aggressive, limit, 3);
        const auto failure = allocation_fault::inject(0, [&] { book.process(sweep, sink); });
        TEST_ASSERT(failure.threw && failure.hit && failure.allocations == 1);
        TEST_ASSERT(sink.size() == 0 && book.engine_events().size() == 2);
        const auto& first = std::get<TradeEvent>(book.engine_events()[0]);
        const auto& second = std::get<TradeEvent>(book.engine_events()[1]);
        TEST_ASSERT(first.command_sequence == CommandSequence(3) && first.event_index == EventIndex(0));
        TEST_ASSERT(first.passive_order_id == OrderId(1) && first.aggressive_order_id == OrderId(3));
        TEST_ASSERT(first.price == Price(first_price) && first.quantity == Quantity(1));
        TEST_ASSERT(second.event_index == EventIndex(1) && second.passive_order_id == OrderId(2));
        TEST_ASSERT(second.price == Price(1'010'000) && second.quantity == Quantity(1));
        std::cout << "partial_match side=" << to_string(aggressive)
                  << " indexed=" << book.active_order_count()
                  << " retained_trades=" << book.engine_events().size()
                  << " delivered=" << sink.size() << '\n';
        // Trades happened; this is structural cleanup, NOT a matching rollback.
        TEST_ASSERT(book.active_order_count() == 0 && book.available_level_slots() == 4);
        TEST_ASSERT(!book.best_bid() && !book.best_ask() && book.check_invariants());
        TEST_ASSERT(book.last_applied_command_sequence() == CommandSequence(2));
        assert_failed_and_blocked(book, 3);
    }
}

void test_cached_level_insert_and_cancel_do_not_allocate() {
    OrderBook book(4);
    NullEventSink seed;
    book.process(order(1, Side::BUY, 1'000'000, 1), seed);
    FixedEventBuffer<4> sink;
    const Command add = order(2, Side::BUY, 1'000'000, 1);
    ProcessResult result{ProcessStatus::REJECTED, 0, 0};
    const auto addition = allocation_fault::inject(0, [&] { result = book.process(add, sink); });
    TEST_ASSERT(!addition.hit && !addition.threw && addition.allocations == 0 && result.applied());
    const Command cancel = CancelOrderCommand(CommandSequence(3), OrderId(1));
    const auto removal = allocation_fault::inject(0, [&] { result = book.process(cancel, sink); });
    TEST_ASSERT(!removal.hit && !removal.threw && removal.allocations == 0 && result.applied());
    TEST_ASSERT(book.ready_for_commands() && book.check_invariants());
}

void test_partial_failure_preserves_unrelated_resting_orders() {
    for (Side aggressive : {Side::BUY, Side::SELL}) {
        OrderBook book(4);
        NullEventSink seed;
        const Side passive = aggressive == Side::BUY ? Side::SELL : Side::BUY;
        const int64_t own_price = aggressive == Side::BUY ? 990'000 : 1'010'000;
        const int64_t limit = aggressive == Side::BUY ? 1'010'000 : 990'000;
        book.process(order(1, aggressive, own_price, 2), seed);
        book.process(order(2, passive, 1'000'000, 1), seed);
        auto expected = book.capture_state();
        if (aggressive == Side::BUY) { expected.ask_levels.clear(); expected.best_ask.reset(); }
        else { expected.bid_levels.clear(); expected.best_bid.reset(); }
        expected.active_order_count = 1;
        FixedEventBuffer<4> sink;
        const Command command = order(3, aggressive, limit, 2);
        const auto failure = allocation_fault::inject(0, [&] { book.process(command, sink); });
        TEST_ASSERT(failure.hit && failure.threw && sink.size() == 0);
        TEST_ASSERT(book.capture_state() == expected && book.check_invariants());
        TEST_ASSERT(book.engine_events().size() == 1);
        const auto& trade = std::get<TradeEvent>(book.engine_events().front());
        TEST_ASSERT(trade.passive_order_id == OrderId(2) && trade.aggressive_order_id == OrderId(3));
        TEST_ASSERT(trade.price == Price(1'000'000) && trade.quantity == Quantity(1));
        assert_failed_and_blocked(book, 3);
    }
}

void test_maximum_ioc_batch_and_backpressure_use_reserved_storage() {
    OrderBook book(4, true, {}, 1);
    NullEventSink seed;
    for (uint64_t i = 1; i <= 3; ++i) book.process(order(i, Side::SELL, 1'000'000, 1), seed);
    const size_t capacity = book.event_log_capacity();
    FixedEventBuffer<1> sink;
    const Command sweep = order(4, Side::BUY, 1'000'000, 4, TimeInForce::IOC);
    ProcessResult result{ProcessStatus::REJECTED, 0, 0};
    const auto execution = allocation_fault::inject(0, [&] { result = book.process(sweep, sink); });
    TEST_ASSERT(!execution.hit && !execution.threw && execution.allocations == 0);
    TEST_ASSERT(result.applied() && result.event_count == 4 && !result.event_output_complete);
    TEST_ASSERT(book.pending_event_count() == 3 && book.event_log_capacity() == capacity);
    for (size_t remaining = 3; remaining != 0; --remaining) {
        sink.clear();
        bool complete = false;
        const auto retry = allocation_fault::inject(0, [&] { complete = book.retry_pending_events(sink); });
        TEST_ASSERT(!retry.hit && !retry.threw && retry.allocations == 0);
        TEST_ASSERT(complete == (remaining == 1));
    }
    TEST_ASSERT(book.active_order_count() == 0 && book.ready_for_commands() && book.check_invariants());
}

class CountingJournal final : public CommandJournal {
public:
    size_t begins = 0, commits = 0, aborts = 0;
    bool active = false;
    bool available() const noexcept override { return true; }
    bool begin_command(Timestamp, const Symbol&, const Command&, size_t) override {
        ++begins; active = true; return true;
    }
    bool append_trade(const TradeEvent&) override { return true; }
    bool commit_command(CommandOutcome) override { ++commits; active = false; return true; }
    void abort_command() noexcept override { if (active) { ++aborts; active = false; } }
};

void test_order_pool_operations_and_move_do_not_allocate() {
    ObjectPool<Order> pool(2), other(1);
    Order* first = pool.allocate();
    Order* second = pool.allocate();
    Order* foreign = other.allocate();
    Order stack(OrderId(1), PrioritySequence(1), Side::BUY, Price(100), Quantity(1));
    bool reused_same = false, exhausted = false;
    size_t final_available = 0, source_capacity = 1;
    const auto execution = allocation_fault::inject(0, [&] {
        pool.deallocate(first);
        pool.deallocate(first);
        pool.deallocate(nullptr);
        pool.deallocate(foreign);
        pool.deallocate(&stack);
        pool.deallocate(reinterpret_cast<Order*>(reinterpret_cast<unsigned char*>(first) + 1));
        Order* reused = pool.allocate();
        reused_same = reused == first; // Compare while the slot storage is alive.
        exhausted = pool.allocate() == nullptr;
        ObjectPool<Order> moved(std::move(pool));
        pool.deallocate(second);
        moved.deallocate(reused);
        moved.deallocate(second);
        final_available = moved.available();
        source_capacity = pool.capacity();
    });
    TEST_ASSERT(!execution.hit && !execution.threw && execution.allocations == 0);
    TEST_ASSERT(reused_same && exhausted && final_available == 2 && source_capacity == 0);
}

void test_order_pool_construction_oom_releases_resources() {
    ObjectPool<Order> old(2);
    Order* retained = old.allocate();
    retained->activate(OrderId(123), PrioritySequence(7), Side::SELL, Price(100), Quantity(3));
    size_t failures = 0;
    for (size_t capacity : {size_t{0}, size_t{1}, size_t{2}, size_t{8}}) {
        bool completed = false;
        for (size_t budget = 0; budget < 64; ++budget) {
            allocation_fault::Observation observed{};
            allocation_fault::ResourceCounts totals;
            bool valid = false;
            {
                allocation_fault::ResourceScope resources;
                observed = allocation_fault::inject(budget, [&] {
                    ObjectPool<Order> candidate(capacity);
                    std::array<Order*, 8> addresses{};
                    valid = candidate.capacity() == capacity && candidate.available() == capacity;
                    for (size_t i = 0; i < capacity; ++i) addresses[i] = candidate.allocate();
                    valid = valid && !candidate.allocate();
                    for (size_t i = 0; i < capacity; ++i) {
                        valid = valid && addresses[i] != nullptr;
                        candidate.deallocate(addresses[i]);
                    }
                    valid = valid && candidate.available() == capacity;
                });
                totals = resources.counts;
            }
            TEST_ASSERT(totals.allocated == totals.released);
            TEST_ASSERT(old.capacity() == 2 && old.available() == 1);
            TEST_ASSERT(retained->id == OrderId(123) && retained->remaining_qty == Quantity(3));
            old.deallocate(retained);
            TEST_ASSERT(old.allocate() == retained);
            if (observed.hit) {
                TEST_ASSERT(observed.threw && observed.allocations == budget + 1);
                TEST_ASSERT(totals.allocated == budget);
                ++failures;
            } else {
                TEST_ASSERT(!observed.threw && valid && observed.allocations == budget);
                std::cout << "Pool construction capacity=" << capacity << " failpoints=" << budget
                          << " allocations=" << totals.allocated << " releases=" << totals.released << '\n';
                completed = true;
                break;
            }
        }
        TEST_ASSERT(completed);
    }
    std::cout << "Pool construction failures checked=" << failures << ", old pool unchanged\n";
}

void test_order_pool_repeated_move_lifetime_does_not_allocate() {
    allocation_fault::Observation first{}, second{};
    allocation_fault::ResourceCounts totals;
    bool valid = true;
    {
        allocation_fault::ResourceScope resources;
        {
            std::optional<ObjectPool<Order>> survivor;
            std::array<Order*, 4> addresses{};
            {
                ObjectPool<Order> source(4);
                for (auto& address : addresses) address = source.allocate();
                addresses[0]->activate(OrderId(456), PrioritySequence(9), Side::BUY, Price(101), Quantity(2));
                source.deallocate(addresses[1]);
                source.deallocate(addresses[3]);
                first = allocation_fault::inject(0, [&] {
                    survivor.emplace(std::move(source));
                    ObjectPool<Order> empty(std::move(source));
                    ObjectPool<Order> empty_again(std::move(empty));
                    source.deallocate(addresses[0]);
                    valid = source.capacity() == 0 && source.available() == 0 && !source.allocate()
                        && empty.capacity() == 0 && !empty_again.allocate();
                });
            }
            valid = valid && survivor->capacity() == 4 && survivor->available() == 2
                && addresses[0]->id == OrderId(456) && addresses[0]->remaining_qty == Quantity(2);
            second = allocation_fault::inject(0, [&] {
                ObjectPool<Order> target(std::move(*survivor));
                valid = valid && survivor->capacity() == 0 && survivor->available() == 0
                    && target.allocate() == addresses[3] && target.allocate() == addresses[1]
                    && !target.allocate();
                for (auto* address : addresses) target.deallocate(address);
                valid = valid && target.available() == 4;
            }); // Final owner's destruction is also within the zero-allocation region.
        }
        totals = resources.counts;
    }
    TEST_ASSERT(valid && !first.hit && !first.threw && first.allocations == 0);
    TEST_ASSERT(!second.hit && !second.threw && second.allocations == 0);
    TEST_ASSERT(totals.allocated != 0 && totals.allocated == totals.released);
    std::cout << "Repeated pool move: attempts=0/0, source-first destruction, resources="
              << totals.allocated << '/' << totals.released << '\n';
}

void test_logger_enqueue_allocation_failure_is_reported_without_throwing() {
    std::ostringstream output;
    AsyncLogger logger(output, 4);
    const auto event = SystemEvent::market_data(Timestamp(1), Symbol(std::string(512, 'S')),
        MarketDataEvent{Price(100), Quantity(1), Price(99), Price(101)});
    bool accepted = true;
    const auto execution = allocation_fault::inject(0, [&] { accepted = logger.enqueue(event); });
    TEST_ASSERT(execution.hit && !execution.threw && execution.allocations == 1 && !accepted);
    logger.stop();
    TEST_ASSERT(!logger.healthy() && logger.health() == LoggerHealth::ALLOCATION_FAILURE);
    TEST_ASSERT(logger.accepted_count() == 0 && logger.dropped_count() == 1 && logger.written_count() == 0);
    TEST_ASSERT(logger.failed_count() == 0);
}

void test_feed_encoder_success_uses_only_fixed_storage() {
    const FeedMessage add{{FeedMessageType::ADD_ORDER, 25, InstrumentId(0), 1, Timestamp(0)},
        FeedAddOrder{7, Price(100), Quantity(5), Side::BUY}};
    const FeedMessage cancel{{FeedMessageType::CANCEL_ORDER, 8, InstrumentId(0), 2, Timestamp(1)}, FeedCancelOrder{7}};
    const FeedMessage trade{{FeedMessageType::TRADE, 32, InstrumentId(0), 3, Timestamp(2)},
        FeedTrade{9, 7, Price(100), Quantity(2)}};
    size_t total = 0;
    uint64_t checksum = 0;
    const auto execution = allocation_fault::inject(0, [&] {
        for (const auto* message : {&add, &cancel, &trade}) {
            const auto frame = FeedEncoder::encode(*message);
            total += frame.size();
            for (size_t i = 0; i < frame.size(); ++i) checksum += frame.data()[i];
        }
    });
    TEST_ASSERT(!execution.hit && !execution.threw && execution.allocations == 0 && total == 49 + 32 + 56);
    TEST_ASSERT(checksum == 317);
}

FeedMessage consumer_add(uint32_t instrument, uint64_t sequence, uint64_t order_id,
                         int64_t price, uint64_t quantity, Side side) {
    return FeedMessage{{FeedMessageType::ADD_ORDER, 25, InstrumentId(instrument),
        sequence, Timestamp(0)}, FeedAddOrder{order_id, Price(price), Quantity(quantity), side}};
}

bool same_consumer_checkpoint(const MarketDataCheckpoint& left,
                              const MarketDataCheckpoint& right) {
    return left.books == right.books && left.sequences == right.sequences &&
        left.states == right.states &&
        left.sequence_initialized == right.sequence_initialized &&
        left.metrics.applied == right.metrics.applied &&
        left.metrics.gaps == right.metrics.gaps &&
        left.metrics.duplicates == right.metrics.duplicates &&
        left.metrics.out_of_order == right.metrics.out_of_order &&
        left.metrics.invalid_instruments == right.metrics.invalid_instruments &&
        left.metrics.invalid_messages == right.metrics.invalid_messages &&
        left.metrics.stale_messages == right.metrics.stale_messages;
}

void test_consumer_add_allocation_failures_roll_back() {
    const uint64_t maximum = std::numeric_limits<uint64_t>::max();
    for (Side side : {Side::BUY, Side::SELL}) {
        for (bool existing_level : {false, true}) {
            size_t hits = 0;
            bool completed = false;
            for (size_t fail_after = 0; fail_after < 64; ++fail_after) {
                MarketDataBook book;
                if (existing_level) {
                    TEST_ASSERT(book.apply(FeedAddOrder{1, Price(100), Quantity(maximum - 1), side}));
                }
                const auto before = book.capture_state();
                const FeedAddOrder addition{2, Price(100),
                    Quantity(existing_level ? 1 : maximum), side};
                bool accepted = false;
                const auto observation = allocation_fault::inject(fail_after, [&] {
                    accepted = book.apply(addition);
                });
                if (observation.hit) {
                    ++hits;
                    TEST_ASSERT(observation.threw && !accepted);
                    TEST_ASSERT(observation.allocations == fail_after + 1);
                    TEST_ASSERT(book.capture_state() == before);
                    TEST_ASSERT(book.order_count() == (existing_level ? 1 : 0));
                    TEST_ASSERT(book.bid_quantity(Price(100)) ==
                        (existing_level && side == Side::BUY ? maximum - 1 : 0));
                    TEST_ASSERT(book.ask_quantity(Price(100)) ==
                        (existing_level && side == Side::SELL ? maximum - 1 : 0));
                    // A normal retry must still be possible after structural rollback.
                    TEST_ASSERT(book.apply(addition));
                } else {
                    TEST_ASSERT(!observation.threw && accepted);
                    TEST_ASSERT(observation.allocations == fail_after);
                    completed = true;
                }
                TEST_ASSERT(book.order_count() == (existing_level ? 2 : 1));
                TEST_ASSERT(book.bid_quantity(Price(100)) == (side == Side::BUY ? maximum : 0));
                TEST_ASSERT(book.ask_quantity(Price(100)) == (side == Side::SELL ? maximum : 0));
                const auto full = book.capture_state();
                bool overflow_accepted = true;
                const auto overflow = allocation_fault::inject(0, [&] {
                    overflow_accepted = book.apply(FeedAddOrder{3, Price(100), Quantity(1), side});
                });
                TEST_ASSERT(!overflow.hit && !overflow.threw && overflow.allocations == 0);
                TEST_ASSERT(!overflow_accepted && book.capture_state() == full);
                TEST_ASSERT(book.apply(FeedCancelOrder{2}));
                TEST_ASSERT(book.capture_state() == before);
                if (completed) break;
            }
            TEST_ASSERT(completed && hits != 0);
            std::cout << "consumer_add side=" << to_string(side)
                      << " existing_level=" << existing_level << " failure_hits=" << hits << '\n';
        }
    }
}

void test_consumer_gateway_allocation_exceptions_fail_closed() {
    for (bool observed_before : {false, true}) {
        size_t hits = 0;
        bool completed = false, saw_advanced_sequence = false, saw_observe_failure = false;
        for (size_t fail_after = 0; fail_after < 64; ++fail_after) {
            MarketDataGateway gateway(2);
            TEST_ASSERT(gateway.on_message(consumer_add(1, 50, 50, 200, 7, Side::SELL)));
            if (observed_before) {
                TEST_ASSERT(gateway.on_message(consumer_add(0, 10, 1, 100, 5, Side::BUY)));
            }
            const auto before = gateway.checkpoint();
            const uint64_t next_sequence = observed_before ? 11 : 10;
            const auto message = consumer_add(0, next_sequence, 2, 101, 9, Side::BUY);
            bool accepted = false;
            const auto observation = allocation_fault::inject(fail_after, [&] {
                accepted = gateway.on_message(message);
            });
            if (observation.hit) {
                ++hits;
                TEST_ASSERT(observation.threw && !accepted);
                TEST_ASSERT(observation.allocations == fail_after + 1);
                TEST_ASSERT(gateway.state(InstrumentId(0)) == FeedState::STALE);
                TEST_ASSERT(gateway.state(InstrumentId(1)) == FeedState::HEALTHY);
                const auto after = gateway.checkpoint();
                TEST_ASSERT(after.books == before.books);
                TEST_ASSERT(after.sequences[1] == before.sequences[1]);
                TEST_ASSERT(after.sequences[0] == before.sequences[0] ||
                            after.sequences[0] == next_sequence);
                saw_advanced_sequence |= after.sequences[0] == next_sequence;
                saw_observe_failure |= after.sequences[0] == before.sequences[0];
                auto expected = before;
                expected.states[0] = FeedState::STALE;
                expected.sequences[0] = after.sequences[0];
                expected.sequence_initialized[0] = after.sequence_initialized[0];
                TEST_ASSERT(same_consumer_checkpoint(after, expected));
                bool later_accepted = true;
                const auto blocked = allocation_fault::inject(0, [&] {
                    later_accepted = gateway.on_message(message);
                });
                TEST_ASSERT(!blocked.hit && !blocked.threw && blocked.allocations == 0 && !later_accepted);
                TEST_ASSERT(gateway.metrics().stale_messages == 1);
                TEST_ASSERT(gateway.last_sequence(InstrumentId(0)) == after.sequences[0]);
            } else {
                TEST_ASSERT(!observation.threw && accepted);
                TEST_ASSERT(observation.allocations == fail_after);
                TEST_ASSERT(gateway.state(InstrumentId(0)) == FeedState::HEALTHY);
                TEST_ASSERT(gateway.state(InstrumentId(1)) == FeedState::HEALTHY);
                TEST_ASSERT(gateway.last_sequence(InstrumentId(0)) == next_sequence);
                TEST_ASSERT(gateway.book(InstrumentId(0))->bid_quantity(Price(101)) == 9);
                TEST_ASSERT(gateway.metrics().applied == before.metrics.applied + 1);
                completed = true;
                break;
            }
        }
        TEST_ASSERT(completed && hits != 0 && saw_advanced_sequence);
        TEST_ASSERT(observed_before || saw_observe_failure);
        std::cout << "consumer_gateway observed_before=" << observed_before
                  << " failure_hits=" << hits << '\n';
    }
}

void test_hash_failure_boundaries() {
    using fault_boundary::Domain;
    // Same-size allocations outside the known call sites are still injectable.
    for (auto domain : {Domain::hash_construction, Domain::slot_publication}) {
        const auto result = allocation_fault::inject(0, [] {
            ::operator delete(::operator new(2 * sizeof(void*)));
        }, domain);
        TEST_ASSERT(result.hit && result.threw && result.counts.raw == 1 && !result.counts.metadata);
    }
    const std::string long_key(512, 'X');
    const auto copy = allocation_fault::inject(0, [&] {
        const std::string key(long_key);
        TEST_ASSERT(key == long_key);
    }, Domain::slot_publication);
    TEST_ASSERT(copy.hit && copy.threw && !copy.counts.metadata);

    // Discover an actual growth boundary, without assuming a bucket policy.
    SequenceTracker probe;
    size_t ordinary = std::numeric_limits<size_t>::max();
    for (uint32_t count = 0; count < 1024; ++count) {
        const InstrumentId next(count);
        const auto cost = allocation_fault::inject(std::numeric_limits<size_t>::max(), [&] {
            TEST_ASSERT(probe.observe(next, 100) == FeedSequenceStatus::FIRST);
        });
        TEST_ASSERT(!cost.hit && !cost.threw);
        if (cost.allocations <= ordinary) {
            ordinary = cost.allocations;
            continue;
        }
        for (size_t budget = 0; budget < cost.allocations; ++budget) {
            SequenceTracker tracker;
            for (uint32_t i = 0; i < count; ++i) tracker.restore(InstrumentId(i), 100);
            {
                allocation_fault::ResourceScope resources;
                const auto failure = allocation_fault::inject(budget, [&] { tracker.observe(next, 100); });
                TEST_ASSERT(failure.hit && failure.threw && failure.allocations == budget + 1);
                TEST_ASSERT(resources.counts.allocated == resources.counts.released);
            }
            for (uint32_t i = 0; i < count; ++i) TEST_ASSERT(tracker.last(InstrumentId(i)) == 100);
            TEST_ASSERT(tracker.last(next) == 0 && tracker.observe(next, 100) == FeedSequenceStatus::FIRST);
            TEST_ASSERT(tracker.observe(next, 100) == FeedSequenceStatus::DUPLICATE);
            TEST_ASSERT(tracker.observe(next, 102) == FeedSequenceStatus::GAP && tracker.last(next) == 100);
            TEST_ASSERT(tracker.observe(next, 101) == FeedSequenceStatus::IN_ORDER);
        }
        std::cout << "sequence growth at " << count << " ordinary=" << ordinary
                  << " injected=" << cost.allocations << " retry valid\n";
        return;
    }
    TEST_ASSERT(false);
}

void test_checkpoint_book_vector_failure() {
    MarketDataGateway gateway(1), source(1);
    TEST_ASSERT(gateway.on_message(consumer_add(0, 10, 1, 100, 5, Side::BUY)));
    TEST_ASSERT(!gateway.on_message(consumer_add(0, 12, 2, 101, 6, Side::BUY)));
    TEST_ASSERT(source.on_message(consumer_add(0, 30, 3, 110, 8, Side::SELL)));
    const auto before = gateway.checkpoint();
    const auto replacement = source.checkpoint();
    const auto* original = gateway.book(InstrumentId(0));
    TEST_ASSERT(before.metrics.gaps == 1 && before.states[0] == FeedState::STALE);

    // First allocation after copying states: Debug vector proxy or reserved storage.
    const auto prefix = allocation_fault::inject(std::numeric_limits<size_t>::max(), [&] {
        auto states = replacement.states;
    });
    TEST_ASSERT(!prefix.hit && !prefix.threw);
    {
        allocation_fault::ResourceScope resources;
        const auto failure = allocation_fault::inject(prefix.allocations, [&] {
            gateway.restore_checkpoint(replacement);
        });
        TEST_ASSERT(failure.hit && failure.threw && failure.allocations == prefix.allocations + 1);
        TEST_ASSERT(resources.counts.allocated == resources.counts.released);
    }
    TEST_ASSERT(gateway.book(InstrumentId(0)) == original && original->check_invariants());
    TEST_ASSERT(same_consumer_checkpoint(gateway.checkpoint(), before));
    gateway.restore_checkpoint(replacement);
    TEST_ASSERT(same_consumer_checkpoint(gateway.checkpoint(), replacement));
    std::cout << "checkpoint book vector: caught at budget=" << prefix.allocations
              << " old gap and book unchanged, retry valid\n";
}

struct BookMoveSnapshot {
    OrderBookState state;
    uint64_t hash = 0;
    std::vector<EngineEvent> events;
    std::optional<Price> bid;
    std::optional<Price> ask;
    CapacityMetrics metrics{};
    EventOutputState output_state = EventOutputState::READY;
    bool ready = false;
    size_t active_orders = 0;
    size_t capacity = 0;
    size_t pending = 0;
    size_t event_capacity = 0;
    size_t bid_levels = 0;
    size_t ask_levels = 0;
    size_t level_capacity = 0;
    size_t available_levels = 0;
    CommandSequence sequence{0};
    PriceLadderConfig ladder{};
    InstrumentConfig instrument{};
};

BookMoveSnapshot snapshot_book(const OrderBook& book) {
    BookMoveSnapshot result;
    result.state = book.capture_state();
    result.hash = book.state_hash();
    result.events = book.engine_events();
    result.bid = book.best_bid();
    result.ask = book.best_ask();
    result.metrics = book.capacity_metrics();
    result.output_state = book.event_output_state();
    result.ready = book.ready_for_commands();
    result.active_orders = book.active_order_count();
    result.capacity = book.capacity();
    result.pending = book.pending_event_count();
    result.event_capacity = book.event_log_capacity();
    result.bid_levels = book.bid_level_count();
    result.ask_levels = book.ask_level_count();
    result.level_capacity = book.level_pool_capacity();
    result.available_levels = book.available_level_slots();
    result.sequence = book.last_applied_command_sequence();
    result.ladder = book.price_ladder_config();
    result.instrument = book.instrument_config();
    return result;
}

void assert_same_metrics(const CapacityMetrics& a, const CapacityMetrics& b) {
    TEST_ASSERT(a.active_orders == b.active_orders &&
                a.peak_active_orders == b.peak_active_orders &&
                a.active_levels == b.active_levels &&
                a.peak_active_levels == b.peak_active_levels &&
                a.index_load == b.index_load &&
                a.index_capacity == b.index_capacity &&
                a.order_capacity == b.order_capacity &&
                a.level_capacity == b.level_capacity &&
                a.event_size == b.event_size &&
                a.event_capacity == b.event_capacity);
}

void assert_book_matches(const OrderBook& book, const BookMoveSnapshot& before) {
    TEST_ASSERT(book.capture_state() == before.state);
    TEST_ASSERT(book.state_hash() == before.hash);
    TEST_ASSERT(book.engine_events() == before.events);
    TEST_ASSERT(book.best_bid() == before.bid && book.best_ask() == before.ask);
    assert_same_metrics(book.capacity_metrics(), before.metrics);
    TEST_ASSERT(book.event_output_state() == before.output_state);
    TEST_ASSERT(book.ready_for_commands() == before.ready);
    TEST_ASSERT(book.active_order_count() == before.active_orders);
    TEST_ASSERT(book.capacity() == before.capacity);
    TEST_ASSERT(book.pending_event_count() == before.pending);
    TEST_ASSERT(book.event_log_capacity() == before.event_capacity);
    TEST_ASSERT(book.bid_level_count() == before.bid_levels &&
                book.ask_level_count() == before.ask_levels);
    TEST_ASSERT(book.level_pool_capacity() == before.level_capacity &&
                book.available_level_slots() == before.available_levels);
    TEST_ASSERT(book.last_applied_command_sequence() == before.sequence);
    TEST_ASSERT(book.price_ladder_config() == before.ladder);
    TEST_ASSERT(book.instrument_config() == before.instrument);
    TEST_ASSERT(book.check_invariants());
}

void assert_moved_from_contract(OrderBook& source) {
    TEST_ASSERT(source.event_output_state() == EventOutputState::FAILED);
    TEST_ASSERT(!source.ready_for_commands());
    TEST_ASSERT(source.active_order_count() == 0);
    TEST_ASSERT(source.capacity() == 0);
    TEST_ASSERT(source.pending_event_count() == 0);
    TEST_ASSERT(!source.best_bid() && !source.best_ask());
    TEST_ASSERT(source.bid_level_count() == 0 && source.ask_level_count() == 0);
    TEST_ASSERT(source.level_pool_capacity() == 0 && source.available_level_slots() == 0);
    TEST_ASSERT(source.event_log_capacity() == 0);
    TEST_ASSERT(source.engine_events().empty());
    TEST_ASSERT(source.last_applied_command_sequence() == CommandSequence(0));
    TEST_ASSERT(source.check_invariants());
    TEST_ASSERT(PriceLadder::valid_config(source.price_ladder_config()));
    const auto state = source.capture_state();
    TEST_ASSERT(state.active_order_count == 0 && state.bid_levels.empty() &&
                state.ask_levels.empty() && !state.best_bid && !state.best_ask);
    const auto metrics = source.capacity_metrics();
    TEST_ASSERT(metrics.active_orders == 0 && metrics.peak_active_orders == 0 &&
                metrics.active_levels == 0 && metrics.peak_active_levels == 0 &&
                metrics.index_load == 0 && metrics.index_capacity == 0 &&
                metrics.order_capacity == 0 && metrics.level_capacity == 0 &&
                metrics.event_size == 0 && metrics.event_capacity == 0);
    assert_failed_and_blocked(source, 1);
}

void build_ready_move_source(OrderBook& book) {
    TEST_ASSERT(book.process(order(1, Side::SELL, 1'000'000, 2)).applied());
    TEST_ASSERT(book.process(order(2, Side::BUY, 1'000'000, 1)).applied());
    TEST_ASSERT(book.process(order(3, Side::BUY, 995'000, 3)).applied());
    TEST_ASSERT(book.process(order(4, Side::BUY, 990'000, 2)).applied());
    TEST_ASSERT(book.process(order(5, Side::SELL, 1'005'000, 4)).applied());
    TEST_ASSERT(book.process(order(6, Side::BUY, 995'000, 1)).applied());
    TEST_ASSERT(book.ready_for_commands() && book.check_invariants());
    TEST_ASSERT(book.active_order_count() == 5);
    TEST_ASSERT(book.bid_level_count() == 2 && book.ask_level_count() == 2);
    TEST_ASSERT(book.engine_events().size() == 6);
}

void build_pending_move_source(OrderBook& book) {
    TEST_ASSERT(book.process(order(1, Side::SELL, 1'000'000, 1)).applied());
    TEST_ASSERT(book.process(order(2, Side::SELL, 1'010'000, 1)).applied());
    TEST_ASSERT(book.process(order(3, Side::SELL, 1'020'000, 1)).applied());
    FixedEventBuffer<1> prefix;
    const auto result = book.process(NewOrderCommand(CommandSequence(4), OrderId(4),
        Side::BUY, Price(1'030'000), Quantity(4), TimeInForce::GTC), prefix);
    TEST_ASSERT(result.applied() && !result.event_output_complete);
    TEST_ASSERT(book.event_output_state() == EventOutputState::PENDING);
    TEST_ASSERT(book.pending_event_count() == 3);
    TEST_ASSERT(book.active_order_count() == 1 && book.check_invariants());
}

struct MoveThrowingSink {
    size_t calls = 0;
    bool push(const EngineEvent&) {
        ++calls;
        throw std::runtime_error("injected sink failure");
    }
};

void build_failed_move_source(OrderBook& book) {
    MoveThrowingSink sink;
    bool propagated = false;
    try {
        (void)book.process(order(1, Side::BUY, 1'000'000, 2), sink);
    } catch (const std::runtime_error&) {
        propagated = true;
    }
    TEST_ASSERT(propagated && sink.calls == 1);
    TEST_ASSERT(book.event_output_state() == EventOutputState::FAILED);
    TEST_ASSERT(!book.ready_for_commands());
    TEST_ASSERT(book.pending_event_count() == 1);
    TEST_ASSERT(book.active_order_count() == 1 && book.check_invariants());
}

void assert_moved_target_behavior(OrderBook& target, const BookMoveSnapshot& before) {
    assert_book_matches(target, before);
    if (before.output_state == EventOutputState::READY) {
        TEST_ASSERT(target.ready_for_commands());
        const auto snapshot = target.create_snapshot();
        TEST_ASSERT(snapshot.active_orders.size() == before.active_orders);
        // Existing order index still resolves the resting ID; releasing the
        // now-empty level must reuse transferred free_slots_ capacity without
        // allocating, and the reserved event buffer must be inherited intact.
        const auto cancel = allocation_fault::inject(0, [&] {
            const auto result = target.process(CancelOrderCommand(
                CommandSequence(before.sequence.get() + 1), OrderId(4)));
            TEST_ASSERT(result.applied());
        });
        TEST_ASSERT(!cancel.threw && !cancel.hit && cancel.allocations == 0);
        TEST_ASSERT(target.active_order_count() == before.active_orders - 1);
        TEST_ASSERT(target.check_invariants());
    } else if (before.output_state == EventOutputState::PENDING) {
        TEST_ASSERT(!target.ready_for_commands());
        bool snapshot_blocked = false;
        try { (void)target.create_snapshot(); }
        catch (const std::logic_error&) { snapshot_blocked = true; }
        TEST_ASSERT(snapshot_blocked);
        FixedEventBuffer<8> suffix;
        TEST_ASSERT(target.retry_pending_events(suffix));
        TEST_ASSERT(suffix.size() == before.pending);
        TEST_ASSERT(target.ready_for_commands() && target.pending_event_count() == 0);
        TEST_ASSERT(target.engine_events().empty() && target.check_invariants());
    } else {
        TEST_ASSERT(before.output_state == EventOutputState::FAILED);
        assert_failed_and_blocked(target, before.sequence.get() + 1);
        TEST_ASSERT(target.engine_events() == before.events);
        TEST_ASSERT(target.pending_event_count() == before.pending);
    }
}

template <typename Configure>
void test_book_move_exception_safety_scenario(
    const char* label, EventOutputState expected_state, Configure&& configure) {
    bool completed = false;
    for (size_t budget = 0; budget < 64; ++budget) {
        OrderBook source(8, true, {}, 2);
        configure(source);
        const BookMoveSnapshot before = snapshot_book(source);
        TEST_ASSERT(before.output_state == expected_state);
        std::optional<OrderBook> target;
        allocation_fault::Observation observed{};
        allocation_fault::ResourceCounts resource_counts{};
        {
            allocation_fault::ResourceScope resources;
            observed = allocation_fault::inject(budget, [&] {
                target.emplace(std::move(source));
            });
            if (observed.hit) resource_counts = resources.counts;
        }
        if (observed.hit) {
            TEST_ASSERT(observed.threw && observed.allocations == budget + 1);
            TEST_ASSERT(!target.has_value());
            TEST_ASSERT(resource_counts.allocated == resource_counts.released);
            assert_book_matches(source, before);
            // A failed staged move leaves the original fully usable and retryable.
            std::optional<OrderBook> retry;
            retry.emplace(std::move(source));
            assert_moved_target_behavior(*retry, before);
            assert_moved_from_contract(source);
            continue;
        }
        TEST_ASSERT(!observed.threw && observed.allocations == budget);
        TEST_ASSERT(target.has_value());
        assert_moved_target_behavior(*target, before);
        assert_moved_from_contract(source);
        target.reset();
        std::cout << "book_move " << label << " staging_failpoints=" << budget
                  << " raw=" << observed.counts.raw
                  << " proxy=" << observed.counts.metadata << '\n';
        completed = true;
        break;
    }
    TEST_ASSERT(completed);
}

void test_book_move_exception_safety() {
    test_book_move_exception_safety_scenario("ready", EventOutputState::READY, [] (OrderBook& book) {
        build_ready_move_source(book);
    });
    test_book_move_exception_safety_scenario("pending", EventOutputState::PENDING, [] (OrderBook& book) {
        build_pending_move_source(book);
    });
    test_book_move_exception_safety_scenario("failed", EventOutputState::FAILED, [] (OrderBook& book) {
        build_failed_move_source(book);
    });

    // Full successful move resource balance with source and target in one scope.
    allocation_fault::ResourceCounts totals;
    {
        allocation_fault::ResourceScope resources;
        {
            OrderBook source(8, true, {}, 2);
            build_ready_move_source(source);
            const BookMoveSnapshot before = snapshot_book(source);
            OrderBook moved(std::move(source));
            assert_book_matches(moved, before);
            assert_moved_from_contract(source);
            // Re-moving a moved-from book is defined and keeps both sides coherent.
            OrderBook empty_moved(std::move(source));
            TEST_ASSERT(empty_moved.event_output_state() == EventOutputState::FAILED);
            TEST_ASSERT(empty_moved.capacity() == 0 && empty_moved.active_order_count() == 0);
            TEST_ASSERT(empty_moved.pending_event_count() == 0);
            TEST_ASSERT(empty_moved.check_invariants());
            assert_moved_from_contract(source);
        }
        totals = resources.counts;
    }
    TEST_ASSERT(totals.allocated == totals.released);
    std::cout << "book_move resource_balance=" << totals.allocated << '/'
              << totals.released << " moved-from coherent\n";
}

template <typename Compare>
void test_store_move_construction(const char* label) {
    using Store = PriceLevelStore<Compare>;
    bool completed = false;
    for (size_t budget = 0; budget < 32; ++budget) {
        LimitLevelPool pool(4);
        Store source(pool);
        LimitLevel* low = source.get_or_create(100).first;
        LimitLevel* high = source.get_or_create(200).first;
        TEST_ASSERT(low && high && pool.available() == 2);
        std::optional<Store> target;
        allocation_fault::Observation observed{};
        allocation_fault::ResourceCounts resource_counts{};
        {
            allocation_fault::ResourceScope resources;
            observed = allocation_fault::inject(budget, [&] {
                target.emplace(std::move(source));
            });
            if (observed.hit) resource_counts = resources.counts;
        }
        if (observed.hit) {
            TEST_ASSERT(observed.threw && observed.allocations == budget + 1);
            TEST_ASSERT(!target.has_value());
            TEST_ASSERT(resource_counts.allocated == resource_counts.released);
            TEST_ASSERT(source.size() == 2 && source.find(100) == low &&
                        source.find(200) == high && pool.available() == 2);
            Store retry(std::move(source));
            TEST_ASSERT(source.empty());
            TEST_ASSERT(retry.size() == 2 && retry.find(100) == low &&
                        retry.find(200) == high && pool.available() == 2);
            TEST_ASSERT(retry.erase(100) == 1 && retry.erase(200) == 1);
            TEST_ASSERT(pool.available() == 4 && retry.empty());
            continue;
        }
        TEST_ASSERT(!observed.threw && observed.allocations == budget);
        TEST_ASSERT(target.has_value());
        TEST_ASSERT(source.empty());
        TEST_ASSERT(target->size() == 2 && target->find(100) == low &&
                    target->find(200) == high && pool.available() == 2);
        TEST_ASSERT(target->erase(100) == 1 && target->erase(200) == 1);
        TEST_ASSERT(pool.available() == 4 && target->empty());
        std::cout << "store_move " << label << " staging_failpoints=" << budget
                  << " raw=" << observed.counts.raw
                  << " proxy=" << observed.counts.metadata << '\n';
        completed = true;
        break;
    }
    TEST_ASSERT(completed);
}

void test_replay_commands_exception_propagation_and_return_move() {
    const std::vector<Command> commands{
        order(1, Side::SELL, 1'000'000, 2),
        order(2, Side::BUY, 1'000'000, 1),
        order(3, Side::BUY, 990'000, 3),
        CancelOrderCommand(CommandSequence(4), OrderId(3))
    };
    const OrderBook baseline = ReplayEngine::replay_commands(commands);
    const auto baseline_state = baseline.capture_state();
    const auto baseline_events = baseline.engine_events();
    bool completed = false;
    size_t hits = 0;
    for (size_t budget = 0; budget < 128; ++budget) {
        std::optional<OrderBook> produced;
        allocation_fault::Observation observed{};
        allocation_fault::ResourceCounts resource_counts{};
        {
            allocation_fault::ResourceScope resources;
            observed = allocation_fault::inject(budget, [&] {
                produced.emplace(ReplayEngine::replay_commands(commands));
            });
            if (observed.hit) resource_counts = resources.counts;
        }
        if (observed.hit) {
            ++hits;
            TEST_ASSERT(observed.threw && observed.allocations == budget + 1);
            TEST_ASSERT(!produced.has_value());
            TEST_ASSERT(resource_counts.allocated == resource_counts.released);
            continue;
        }
        TEST_ASSERT(!observed.threw && observed.allocations == budget);
        TEST_ASSERT(produced.has_value());
        TEST_ASSERT(produced->capture_state() == baseline_state);
        TEST_ASSERT(produced->engine_events() == baseline_events);
        TEST_ASSERT(produced->check_invariants() && produced->ready_for_commands());
        std::cout << "replay_commands staging_failpoints=" << budget
                  << " rollback=" << hits << " returned_state_preserved\n";
        completed = true;
        break;
    }
    TEST_ASSERT(completed && hits != 0);
}

void test_consumer_checkpoint_allocation_failures_are_transactional() {
    MarketDataGateway source(3);
    TEST_ASSERT(source.on_message(consumer_add(0, 30, 11, 110, 8, Side::SELL)));
    TEST_ASSERT(source.on_message(consumer_add(0, 31, 12, 111, 9, Side::BUY)));
    TEST_ASSERT(source.on_message(consumer_add(1, 40, 13, 210, 10, Side::BUY)));
    TEST_ASSERT(source.on_message(consumer_add(2, 50, 14, 310, 11, Side::SELL)));
    TEST_ASSERT(!source.on_message(consumer_add(0, 31, 15, 112, 1, Side::BUY)));
    source.invalidate(InstrumentId(1));
    const auto replacement = source.checkpoint();
    MarketDataGateway control(3);
    const auto raw = allocation_fault::inject(std::numeric_limits<size_t>::max(), [&] {
        control.restore_checkpoint(replacement);
    });
    TEST_ASSERT(!raw.hit && !raw.threw && !raw.counts.metadata);
    size_t hits = 0;
    bool completed = false;
    for (size_t fail_after = 0; fail_after < 128; ++fail_after) {
        MarketDataGateway gateway(3);
        TEST_ASSERT(gateway.on_message(consumer_add(0, 10, 1, 100, 5, Side::BUY)));
        TEST_ASSERT(gateway.on_message(consumer_add(1, 20, 2, 200, 7, Side::SELL)));
        TEST_ASSERT(gateway.on_message(consumer_add(2, 25, 3, 300, 6, Side::BUY)));
        gateway.invalidate(InstrumentId(2));
        const auto before = gateway.checkpoint();
        const auto* old = gateway.book(InstrumentId(0));
        allocation_fault::Observation observation{};
        {
            allocation_fault::ResourceScope resources;
            observation = allocation_fault::inject(fail_after, [&] {
                gateway.restore_checkpoint(replacement);
            }, fault_boundary::Domain::hash_construction);
            if (observation.hit) TEST_ASSERT(resources.counts.allocated == resources.counts.released);
        }
        if (observation.hit) {
            ++hits;
            TEST_ASSERT(observation.threw && observation.allocations == fail_after + 1);
            TEST_ASSERT(gateway.book(InstrumentId(0)) == old && old->check_invariants());
            TEST_ASSERT(same_consumer_checkpoint(gateway.checkpoint(), before));
            gateway.restore_checkpoint(replacement);
            TEST_ASSERT(same_consumer_checkpoint(gateway.checkpoint(), replacement));
        } else {
            TEST_ASSERT(!observation.threw && observation.allocations == fail_after);
            TEST_ASSERT(same_consumer_checkpoint(gateway.checkpoint(), replacement));
            TEST_ASSERT(raw.allocations == hits + observation.counts.metadata);
            // One tracker, one hash per book, push_back move and optional non-elided return.
            const auto proxies = observation.counts.metadata;
            TEST_ASSERT(fault_boundary::debug_proxies ?
                (proxies >= 1 + 2 * replacement.books.size() && proxies <= 1 + 3 * replacement.books.size()) :
                proxies == 0);
            std::cout << "checkpoint raw=" << raw.allocations << " proxy=" << observation.counts.metadata
                      << " rollback/retry=" << hits << '\n';
            completed = true;
            break;
        }
    }
    TEST_ASSERT(completed && hits != 0);
    std::cout << "consumer_checkpoint failure_hits=" << hits << '\n';
}

void test_manager_new_symbol_failures_are_transactional(bool restoring) {
    InstrumentRuntimeConfig config;
    config.order_capacity = 4;
    config.price_ladder = {999'900, 1'000'200, 100};
    const Symbol existing("EXISTING"), target(std::string(512, 'T'));
    size_t construction_allocations = 0;
    if (!restoring) {
        // Scope this scan to registry publication. Ordinary candidate construction
        // is verified separately by the S2-C1 construction failure tests.
        std::unique_ptr<OrderBook> probe;
        const auto measured = allocation_fault::inject(std::numeric_limits<size_t>::max(), [&] {
            probe = std::make_unique<OrderBook>(config.order_capacity, config.record_events,
                config.price_ladder, config.event_reserve_multiplier, config.trading_rules);
        });
        TEST_ASSERT(!measured.hit && !measured.threw && probe && probe->ready_for_commands());
        construction_allocations = measured.allocations;
        std::cout << "manager_register constructor_prefix=" << construction_allocations
                  << " (successful construction; not constructor OOM coverage)\n";
    }
    const auto replacement = [&] {
        auto book = std::make_unique<OrderBook>(4, true, config.price_ladder);
        TEST_ASSERT(book->process(order(7, Side::SELL, 1'000'100, 2)).applied());
        return book;
    };
    for (bool seeded : {true, false}) {
        size_t hits = 0;
        bool completed = false;
        for (size_t registry_allocation = 0; registry_allocation < 128; ++registry_allocation) {
            const size_t fail_after = construction_allocations + registry_allocation;
            MarketManager manager(EmptyMarketManagerTag{});
            if (seeded) {
                TEST_ASSERT(manager.register_symbol(existing, config));
                TEST_ASSERT(manager.process(existing, order(1, Side::BUY, 1'000'000, 3)).process_result.applied());
            }
            const auto before_symbols = manager.symbols();
            const auto existing_id = manager.resolve(existing);
            const Symbol* old_symbol = manager.symbol(existing_id);
            OrderBook* old_book = manager.find_book(existing_id);
            const auto old_state = old_book ? old_book->capture_state() : OrderBookState{};
            const auto old_events = old_book ? old_book->engine_events() : std::vector<EngineEvent>{};
            const InstrumentId next_id(static_cast<uint32_t>(manager.symbol_count()));
            auto candidate = restoring ? replacement() : nullptr;
            OrderBook* expected_book = candidate.get();
            const auto candidate_state = candidate ? candidate->capture_state() : OrderBookState{};
            bool accepted = false;
            const auto observation = allocation_fault::inject(fail_after, [&] {
                if (restoring) { manager.install_restored_book(target, std::move(candidate)); accepted = true; }
                else accepted = manager.register_symbol(target, config);
            }, fault_boundary::Domain::slot_publication);
            if (restoring) TEST_ASSERT(!candidate); // By-value API consumes ownership even on failure.
            if (observation.hit) {
                ++hits;
                TEST_ASSERT(observation.threw && !accepted && observation.allocations == fail_after + 1);
                if (manager.symbol_count() != before_symbols.size()) {
                    std::cout << "manager_" << (restoring ? "install" : "register")
                              << " orphan slot at fail_after=" << fail_after
                              << " before=" << before_symbols.size() << " after=" << manager.symbol_count() << '\n';
                }
                TEST_ASSERT(manager.symbol_count() == before_symbols.size());
                TEST_ASSERT(manager.symbols() == before_symbols);
                TEST_ASSERT(manager.resolve(existing) == existing_id && manager.find_book(existing_id) == old_book);
                TEST_ASSERT(manager.symbol(existing_id) == old_symbol);
                if (seeded) {
                    TEST_ASSERT(*manager.symbol(existing_id) == existing);
                    TEST_ASSERT(old_book->capture_state() == old_state && old_book->engine_events() == old_events);
                    TEST_ASSERT(old_book->ready_for_commands() && old_book->check_invariants());
                }
                TEST_ASSERT(!manager.resolve(target).valid() && !manager.contains(target) && !manager.find_book(target));
                TEST_ASSERT(!manager.symbol(next_id) && !manager.find_book(next_id));
                TEST_ASSERT(manager.process(target, order(8, Side::BUY, 999'900, 1)).routing_status == RoutingStatus::UNKNOWN_SYMBOL);
                if (restoring) {
                    candidate = replacement(); // Failed install destroyed the previous candidate.
                    expected_book = candidate.get();
                    manager.install_restored_book(target, std::move(candidate));
                } else TEST_ASSERT(manager.register_symbol(target, config));
            } else {
                TEST_ASSERT(!observation.threw && accepted && observation.allocations == fail_after);
                TEST_ASSERT(observation.counts.metadata ==
                            (fault_boundary::debug_proxies ? (seeded ? 2u : 1u) : 0u));
                std::cout << "slot publication raw=" << observation.counts.raw - construction_allocations
                          << " proxy=" << observation.counts.metadata << " rollback=" << hits << '\n';
                completed = true;
            }
            TEST_ASSERT(manager.symbol_count() == before_symbols.size() + 1 && manager.resolve(target) == next_id);
            TEST_ASSERT(manager.symbol(next_id) && *manager.symbol(next_id) == target);
            OrderBook* installed = manager.find_book(next_id);
            TEST_ASSERT(installed && manager.contains(target) && manager.find_book(target) == installed);
            TEST_ASSERT(installed->ready_for_commands() && installed->check_invariants());
            if (restoring) {
                TEST_ASSERT(!candidate && manager.find_book(next_id) == expected_book);
                TEST_ASSERT(manager.find_book(next_id)->capture_state() == candidate_state);
            } else TEST_ASSERT(manager.find_book(next_id)->active_order_count() == 0);
            if (seeded) {
                // Successful growth can relocate Symbols, but not the owned OrderBook.
                TEST_ASSERT(manager.resolve(existing) == existing_id && *manager.symbol(existing_id) == existing);
                TEST_ASSERT(manager.find_book(existing_id) == old_book && old_book->capture_state() == old_state);
            }
            bool duplicate = true;
            const auto retry_duplicate = allocation_fault::inject(0, [&] { duplicate = manager.register_symbol(target, config); });
            TEST_ASSERT(!duplicate && !retry_duplicate.hit && !retry_duplicate.threw && retry_duplicate.allocations == 0);
            NullEventSink sink;
            const auto routed = manager.process(next_id, order(8, Side::BUY, 999'900, 1), sink);
            TEST_ASSERT(routed.routed() && routed.process_result.applied());
            if (completed) break;
        }
        TEST_ASSERT(completed && hits != 0);
        std::cout << "manager_" << (restoring ? "install" : "register")
                  << " seeded=" << seeded << " failure_hits=" << hits << '\n';
    }
}

void test_manager_replacement_does_not_allocate() {
    MarketManager manager(EmptyMarketManagerTag{});
    InstrumentRuntimeConfig config;
    config.order_capacity = 4;
    const Symbol target(std::string(512, 'T')), other("OTHER");
    TEST_ASSERT(manager.register_symbol(target, config) && manager.register_symbol(other, config));
    TEST_ASSERT(manager.process(other, order(1, Side::BUY, 1'000'000, 2)).process_result.applied());
    const auto target_id = manager.resolve(target);
    const auto other_id = manager.resolve(other);
    const Symbol* old_symbol = manager.symbol(target_id);
    const auto before_symbols = manager.symbols();
    OrderBook* other_book = manager.find_book(other_id);
    const auto other_state = other_book->capture_state();
    auto candidate = std::make_unique<OrderBook>(4);
    TEST_ASSERT(candidate->process(order(7, Side::SELL, 1'000'100, 2)).applied());
    OrderBook* expected_book = candidate.get();
    const auto expected_state = candidate->capture_state();
    const auto observation = allocation_fault::inject(0, [&] { manager.install_restored_book(target, std::move(candidate)); });
    TEST_ASSERT(!observation.hit && !observation.threw && observation.allocations == 0 && !candidate);
    TEST_ASSERT(manager.symbol_count() == 2 && manager.symbols() == before_symbols);
    TEST_ASSERT(manager.resolve(target) == target_id && manager.symbol(target_id) == old_symbol);
    TEST_ASSERT(manager.find_book(target_id) == expected_book && expected_book->capture_state() == expected_state);
    TEST_ASSERT(expected_book->ready_for_commands() && expected_book->check_invariants());
    TEST_ASSERT(manager.resolve(other) == other_id && manager.find_book(other_id) == other_book);
    TEST_ASSERT(other_book->capture_state() == other_state && other_book->check_invariants());
    std::cout << "manager_replace allocations=" << observation.allocations << '\n';
}

void test_engine_aborts_uncommitted_journal_after_internal_allocation_failure() {
    MarketManager markets(4);
    EventDispatcher dispatcher;
    CountingJournal journal;
    TradingEngine engine(markets, dispatcher, journal);
    size_t orders = 0, other_events = 0;
    auto subscription = dispatcher.subscribe_all([&](const SystemEvent& event) {
        if (event.event_type == SystemEventType::ORDER) {
            ++orders;
            // Arm after SystemEvent/Symbol copies, at the exact core boundary.
            allocation_fault::remaining = 0;
            allocation_fault::attempts = 0;
            allocation_fault::triggered = false;
            allocation_fault::armed = true;
        } else ++other_events;
    });
    dispatcher.freeze();
    bool threw = false;
    try { engine.submit(Timestamp(1), Symbol("AAPL"), order(1, Side::BUY, 1'000'000, 1)); }
    catch (const std::bad_alloc&) { threw = true; }
    allocation_fault::armed = false;
    TEST_ASSERT(threw && allocation_fault::triggered && allocation_fault::attempts == 1);
    TEST_ASSERT(engine.failed() && journal.begins == 1 && journal.aborts == 1 && journal.commits == 0);
    TEST_ASSERT(orders == 1 && other_events == 0);
    auto* book = markets.find_book(Symbol("AAPL"));
    TEST_ASSERT(book->active_order_count() == 0 && book->check_invariants());
    assert_failed_and_blocked(*book, 1);
    TEST_ASSERT(engine.submit(Timestamp(2), Symbol("TSLA"), order(1, Side::BUY, 1'000'000, 1)).routing_status ==
        RoutingStatus::SYSTEM_UNAVAILABLE);
    TEST_ASSERT(orders == 1);
}
} // namespace

int main(int argc, char** argv) {
    std::set_terminate([] {
        std::fputs("TERMINATE: allocation failure crossed a noexcept boundary\n", stderr);
        std::_Exit(86); // Child-process evidence, never a passing recovery result.
    });
    try {
        if (argc == 2 && std::string(argv[1]) == "--ordinary-store-construction-only") {
            test_ordinary_store_construction<std::less<int64_t>>("less");
            test_ordinary_store_construction<std::greater<int64_t>>("greater");
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--ordinary-level-pool-only") {
            test_ordinary_level_pool_construction(); return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--ordinary-book-only") {
            test_ordinary_book_construction(); return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--ordinary-callers-only") {
            test_ordinary_constructor_callers(); return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--object-pool-move-only") {
            test_order_pool_operations_and_move_do_not_allocate();
            test_order_pool_repeated_move_lifetime_does_not_allocate();
            std::cout << "Object pool move: zero allocation passed\n";
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--object-pool-construction-only") {
            test_order_pool_construction_oom_releases_resources(); return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--price-ladder-validation-only") {
            test_price_ladder_validation_and_recoverable_oom(); return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--store-constructor-fault") {
            LimitLevelPool pool(2);
            const auto failure = allocation_fault::inject(0, [&] {
                PriceLevelStore<std::less<int64_t>> candidate(pool);
            });
            return failure.hit && failure.threw ? 87 : 88;
        }
        if (argc == 2 && std::string(argv[1]) == "--manager-register-only") {
            test_manager_new_symbol_failures_are_transactional(false); return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--manager-install-only") {
            test_manager_new_symbol_failures_are_transactional(true); return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--manager-replace-only") {
            test_manager_replacement_does_not_allocate(); return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--new-level-only") {
            test_new_level_failure_cleans_unlinked_order_and_fails_closed();
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--partial-only") {
            test_partial_match_failure_keeps_trades_but_not_orphaned_aggressive_order();
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--checkpoint-vector-only") {
            test_checkpoint_book_vector_failure(); return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--book-move-only") {
            test_book_move_exception_safety();
            test_store_move_construction<std::less<int64_t>>("less");
            test_store_move_construction<std::greater<int64_t>>("greater");
            test_replay_commands_exception_propagation_and_return_move();
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--feed-consumer-only") {
            test_feed_encoder_success_uses_only_fixed_storage();
            test_consumer_add_allocation_failures_roll_back();
            test_consumer_gateway_allocation_exceptions_fail_closed();
            test_consumer_checkpoint_allocation_failures_are_transactional();
            return 0;
        }
        if (argc != 1) throw std::runtime_error("Unknown allocation failure test option");
        test_price_ladder_validation_and_recoverable_oom();
        test_store_returns_acquired_level_when_map_allocation_fails();
        test_ordinary_store_construction<std::less<int64_t>>("less");
        test_ordinary_store_construction<std::greater<int64_t>>("greater");
        test_ordinary_level_pool_construction();
        test_ordinary_book_construction();
        test_ordinary_constructor_callers();
        test_new_level_failure_cleans_unlinked_order_and_fails_closed();
        test_partial_match_failure_keeps_trades_but_not_orphaned_aggressive_order();
        test_cached_level_insert_and_cancel_do_not_allocate();
        test_partial_failure_preserves_unrelated_resting_orders();
        test_maximum_ioc_batch_and_backpressure_use_reserved_storage();
        test_order_pool_operations_and_move_do_not_allocate();
        test_order_pool_construction_oom_releases_resources();
        test_order_pool_repeated_move_lifetime_does_not_allocate();
        test_logger_enqueue_allocation_failure_is_reported_without_throwing();
        test_feed_encoder_success_uses_only_fixed_storage();
        test_consumer_add_allocation_failures_roll_back();
        test_consumer_gateway_allocation_exceptions_fail_closed();
        test_hash_failure_boundaries();
        test_checkpoint_book_vector_failure();
        test_book_move_exception_safety();
        test_store_move_construction<std::less<int64_t>>("less");
        test_store_move_construction<std::greater<int64_t>>("greater");
        test_replay_commands_exception_propagation_and_return_move();
        test_consumer_checkpoint_allocation_failures_are_transactional();
        test_engine_aborts_uncommitted_journal_after_internal_allocation_failure();
        test_manager_new_symbol_failures_are_transactional(false);
        test_manager_new_symbol_failures_are_transactional(true);
        test_manager_replacement_does_not_allocate();
        std::cout << "Allocation failure tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        allocation_fault::armed = false;
        std::cerr << "Allocation failure tests failed: " << error.what() << '\n';
        return 1;
    }
}
