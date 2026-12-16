#include "orderbook.hpp"
#include <iostream>
#include <stdexcept>
#include <string>
#include <array>
#include <limits>
#include <optional>
#include <type_traits>
#include <utility>

#define TEST_ASSERT(x) do { if (!(x)) throw std::runtime_error("assertion failed: " #x); } while(false)

namespace {
static_assert(!std::is_copy_constructible_v<ObjectPool<Order>>);
static_assert(!std::is_copy_assignable_v<ObjectPool<Order>>);
static_assert(std::is_nothrow_move_constructible_v<ObjectPool<Order>>);
static_assert(!std::is_move_assignable_v<ObjectPool<Order>>);
static_assert(noexcept(std::declval<ObjectPool<Order>&>().allocate()));
static_assert(noexcept(std::declval<ObjectPool<Order>&>().deallocate(nullptr)));
static_assert(std::is_nothrow_destructible_v<ObjectPool<Order>>);
static_assert(!std::is_copy_constructible_v<LimitLevelPool>);
static_assert(!std::is_copy_assignable_v<LimitLevelPool>);
static_assert(!std::is_move_constructible_v<LimitLevelPool>);
static_assert(!std::is_move_assignable_v<LimitLevelPool>);
static_assert(!std::is_copy_constructible_v<OrderBook>);
static_assert(std::is_move_constructible_v<OrderBook>);
static_assert(!std::is_nothrow_move_constructible_v<OrderBook>);
static_assert(!std::is_move_assignable_v<OrderBook>);
static_assert(std::is_move_constructible_v<FixedOrderIndex>);
static_assert(!std::is_nothrow_move_constructible_v<FixedOrderIndex>);
static_assert(!std::is_move_assignable_v<FixedOrderIndex>);
static_assert(std::is_move_constructible_v<PriceLadder>);
static_assert(!std::is_nothrow_move_constructible_v<PriceLadder>);
static_assert(!std::is_move_assignable_v<PriceLadder>);

struct ElementConstructionFailure {};
struct TrackedOrder {
    inline static int live = 0, constructed = 0, destroyed = 0, moves = 0;
    inline static int remaining = -1;
    TrackedOrder() = delete;
    TrackedOrder(OrderId, PrioritySequence, Side, Price, Quantity) {
        if (remaining == 0) throw ElementConstructionFailure{};
        if (remaining > 0) --remaining;
        ++live; ++constructed;
    }
    TrackedOrder(const TrackedOrder&) = delete;
    TrackedOrder& operator=(const TrackedOrder&) = delete;
    TrackedOrder(TrackedOrder&&) noexcept { ++live; ++constructed; ++moves; }
    ~TrackedOrder() noexcept { --live; ++destroyed; }
};
static_assert(!std::is_default_constructible_v<TrackedOrder>);
static_assert(!std::is_copy_constructible_v<TrackedOrder>);
static_assert(std::is_nothrow_move_constructible_v<ObjectPool<TrackedOrder>>);
static_assert(!std::is_move_assignable_v<ObjectPool<TrackedOrder>>);

void test_partial_element_construction_releases_only_completed_elements() {
    TEST_ASSERT(TrackedOrder::live == 0);
    {
        ObjectPool<TrackedOrder> old(2);
        auto* retained = old.allocate();
        for (int failure = 0; failure < 8; ++failure) {
            const int before_constructed = TrackedOrder::constructed;
            const int before_destroyed = TrackedOrder::destroyed;
            TrackedOrder::remaining = failure;
            bool threw = false;
            try { ObjectPool<TrackedOrder> candidate(8); }
            catch (const ElementConstructionFailure&) { threw = true; }
            TrackedOrder::remaining = -1;
            TEST_ASSERT(threw && TrackedOrder::live == 2);
            TEST_ASSERT(TrackedOrder::constructed - before_constructed == failure);
            TEST_ASSERT(TrackedOrder::destroyed - before_destroyed == failure);
            TEST_ASSERT(old.capacity() == 2 && old.available() == 1);
            old.deallocate(retained);
            TEST_ASSERT(old.allocate() == retained);
        }
    }
    TEST_ASSERT(TrackedOrder::live == 0 && TrackedOrder::constructed == TrackedOrder::destroyed);
    std::cout << "Partial construction: 8 element failures, no live objects lost\n";
}

void test_unique_lifetime_when_source_dies_before_target() {
    TEST_ASSERT(TrackedOrder::live == 0);
    for (size_t capacity : {size_t{0}, size_t{1}, size_t{2}, size_t{8}}) {
        const int before_constructed = TrackedOrder::constructed;
        const int before_moves = TrackedOrder::moves;
        {
            std::optional<ObjectPool<TrackedOrder>> survivor;
            std::array<TrackedOrder*, 8> addresses{};
            {
                ObjectPool<TrackedOrder> source(capacity);
                TEST_ASSERT(TrackedOrder::constructed - before_constructed == static_cast<int>(capacity));
                for (size_t i = 0; i < capacity; ++i) addresses[i] = source.allocate();
                survivor.emplace(std::move(source));
                ObjectPool<TrackedOrder> empty(std::move(source));
                ObjectPool<TrackedOrder> empty_again(std::move(empty));
                TEST_ASSERT(source.capacity() == 0 && source.available() == 0 && !source.allocate());
                TEST_ASSERT(empty.capacity() == 0 && !empty_again.allocate());
                source.deallocate(capacity ? addresses[0] : nullptr);
            }
            TEST_ASSERT(TrackedOrder::live == static_cast<int>(capacity));
            TEST_ASSERT(survivor->capacity() == capacity && survivor->available() == 0);
            for (size_t i = 0; i < capacity; ++i) survivor->deallocate(addresses[i]);
            ObjectPool<TrackedOrder> twice(std::move(*survivor));
            TEST_ASSERT(survivor->capacity() == 0 && survivor->available() == 0);
            for (size_t i = capacity; i != 0; --i) TEST_ASSERT(twice.allocate() == addresses[i - 1]);
            TEST_ASSERT(!twice.allocate() && TrackedOrder::moves == before_moves);
        }
        TEST_ASSERT(TrackedOrder::live == 0 && TrackedOrder::constructed == TrackedOrder::destroyed);
    }
    std::cout << "Unique lifetime: source-first destruction, empty/live repeated moves, zero T moves\n";
}

void test_duplicate_return_does_not_duplicate_a_slot() {
    ObjectPool<Order> pool(2);
    Order* first = pool.allocate();
    Order* second = pool.allocate();
    TEST_ASSERT(first && second && first != second && pool.available() == 0);
    pool.deallocate(first);
    pool.deallocate(first);
    std::cout << "duplicate return: free=" << pool.available() << " capacity=" << pool.capacity() << '\n';
    TEST_ASSERT(pool.available() == 1);
    TEST_ASSERT(pool.allocate() == first && pool.allocate() == nullptr);
    pool.deallocate(first);
    pool.deallocate(second);
    TEST_ASSERT(pool.available() == 2);
}

void test_foreign_return_is_not_admitted() {
    ObjectPool<Order> pool(1), other(1);
    Order* owned = pool.allocate();
    Order* foreign = other.allocate();
    pool.deallocate(foreign);
    std::cout << "foreign return: free=" << pool.available() << " capacity=" << pool.capacity() << '\n';
    TEST_ASSERT(pool.available() == 0 && pool.allocate() == nullptr);
    pool.deallocate(owned);
    other.deallocate(foreign);
}

void test_empty_pool_and_lifo_order() {
    ObjectPool<Order> empty(0);
    TEST_ASSERT(empty.capacity() == 0 && empty.available() == 0 && !empty.allocate());
    empty.deallocate(nullptr);
    for (size_t capacity = 1; capacity <= 8; ++capacity) {
        ObjectPool<Order> pool(capacity);
        std::array<Order*, 8> pointers{};
        for (size_t index = 0; index < capacity; ++index) {
            pointers[index] = pool.allocate();
            TEST_ASSERT(pointers[index]);
            if (index) TEST_ASSERT(pointers[index] + 1 == pointers[index - 1]);
            TEST_ASSERT(pool.available() == capacity - index - 1);
        }
        TEST_ASSERT(!pool.allocate());
        for (size_t index = 0; index < capacity; ++index) pool.deallocate(pointers[index]);
        TEST_ASSERT(pool.available() == capacity);
        for (size_t index = capacity; index != 0; --index) {
            TEST_ASSERT(pool.allocate() == pointers[index - 1]);
        }
        TEST_ASSERT(!pool.allocate());
    }
    std::cout << "Empty/capacity/LIFO passed: capacities 0..8\n";
}

void test_null_stack_interior_and_one_past_returns() {
    ObjectPool<Order> pool(1);
    Order* owned = pool.allocate();
    Order stack(OrderId(9), PrioritySequence(9), Side::BUY, Price(100), Quantity(1));
    auto* interior = reinterpret_cast<Order*>(reinterpret_cast<unsigned char*>(owned) + 1);
    pool.deallocate(nullptr);
    pool.deallocate(&stack);
    pool.deallocate(interior);
    pool.deallocate(owned + 1);
    TEST_ASSERT(pool.available() == 0 && !pool.allocate());
    pool.deallocate(owned);
    TEST_ASSERT(pool.available() == 1 && pool.allocate() == owned);
    std::cout << "Invalid returns ignored: null/stack/interior/one-past\n";
}

void test_pool_move_transfers_live_slots_and_empties_source() {
    ObjectPool<Order> original(2);
    Order* live = original.allocate();
    Order* free = original.allocate();
    live->activate(OrderId(11), PrioritySequence(5), Side::BUY, Price(100), Quantity(3));
    original.deallocate(free);
    ObjectPool<Order> moved(std::move(original));
    TEST_ASSERT(original.capacity() == 0 && original.available() == 0 && !original.allocate());
    original.deallocate(live);
    TEST_ASSERT(original.available() == 0);
    TEST_ASSERT(moved.capacity() == 2 && moved.available() == 1);
    TEST_ASSERT(live->id == OrderId(11) && live->remaining_qty == Quantity(3));
    TEST_ASSERT(moved.allocate() == free && !moved.allocate());
    moved.deallocate(live);
    moved.deallocate(free);
    ObjectPool<Order> twice(std::move(moved));
    TEST_ASSERT(moved.capacity() == 0 && twice.available() == 2);
    TEST_ASSERT(twice.allocate() == free && twice.allocate() == live && !twice.allocate());
    std::cout << "Pool move passed: live pointers preserved, sources empty\n";
}

void test_repeated_slot_reuse_and_activation() {
    ObjectPool<Order> pool(7);
    std::array<Order*, 7> pointers{};
    LimitLevel marker(Price(100));
    for (uint64_t round = 0; round < 500; ++round) {
        for (size_t index = 0; index < pointers.size(); ++index) {
            Order* value = pointers[index] = pool.allocate();
            TEST_ASSERT(value);
            for (size_t previous = 0; previous < index; ++previous) {
                TEST_ASSERT(pointers[previous] != value);
            }
            value->next = value;
            value->prev = value;
            value->parent_level = &marker;
            value->activate(OrderId(round * 7 + index + 1), PrioritySequence(round + 1),
                            Side::SELL, Price(100), Quantity(2));
            TEST_ASSERT(!value->next && !value->prev && !value->parent_level);
            TEST_ASSERT(value->id == OrderId(round * 7 + index + 1) &&
                        value->priority_sequence == PrioritySequence(round + 1) &&
                        value->side == Side::SELL && value->price == Price(100) &&
                        value->original_qty == Quantity(2) && value->remaining_qty == Quantity(2));
        }
        TEST_ASSERT(pool.available() == 0 && !pool.allocate());
        // activate cleared the test-only links. Production callers must unlink
        // a real order from its FIFO/index before returning its slot.
        for (size_t index = 0; index < pointers.size(); ++index) {
            Order* value = pointers[(index * 3) % pointers.size()];
            pool.deallocate(value);
            pool.deallocate(value);
            TEST_ASSERT(pool.available() == index + 1);
        }
    }
    std::cout << "Slot reuse passed: 500 rounds, 3500 activations\n";
}

void test_book_move_then_match_cancel_and_refill() {
    OrderBook original(4);
    NullEventSink sink;
    original.process(NewOrderCommand(CommandSequence(1), OrderId(1), Side::BUY,
                                     Price(1'000'000), Quantity(2)), sink);
    original.process(NewOrderCommand(CommandSequence(2), OrderId(2), Side::BUY,
                                     Price(990'000), Quantity(1)), sink);
    const auto before = original.capture_state();
    OrderBook moved(std::move(original));
    TEST_ASSERT(moved.capture_state() == before && moved.check_invariants());
    TEST_ASSERT(original.event_output_state() == EventOutputState::FAILED &&
                !original.ready_for_commands() && original.capacity() == 0);
    TEST_ASSERT(original.active_order_count() == 0 && original.pending_event_count() == 0);
    TEST_ASSERT(!original.best_bid() && !original.best_ask());
    TEST_ASSERT(original.bid_level_count() == 0 && original.ask_level_count() == 0);
    TEST_ASSERT(original.level_pool_capacity() == 0 && original.available_level_slots() == 0);
    TEST_ASSERT(original.event_log_capacity() == 0 && original.engine_events().empty());
    TEST_ASSERT(original.last_applied_command_sequence() == CommandSequence(0));
    TEST_ASSERT(original.check_invariants());
    TEST_ASSERT(PriceLadder::valid_config(original.price_ladder_config()));
    const auto source_state = original.capture_state();
    TEST_ASSERT(source_state.active_order_count == 0 && source_state.bid_levels.empty() &&
                source_state.ask_levels.empty() && !source_state.best_bid && !source_state.best_ask);
    bool source_snapshot_blocked = false;
    try { (void)original.create_snapshot(); }
    catch (const std::logic_error&) { source_snapshot_blocked = true; }
    TEST_ASSERT(source_snapshot_blocked);
    TEST_ASSERT(original.process(CancelOrderCommand(CommandSequence(10), OrderId(999))).status ==
                ProcessStatus::OUTPUT_BLOCKED);
    FixedEventBuffer<1> no_sink;
    TEST_ASSERT(!original.retry_pending_events(no_sink));
    OrderBook moved_again(std::move(original));
    TEST_ASSERT(moved_again.event_output_state() == EventOutputState::FAILED &&
                moved_again.capacity() == 0 && moved_again.active_order_count() == 0 &&
                moved_again.check_invariants());
    TEST_ASSERT(original.event_output_state() == EventOutputState::FAILED &&
                original.capacity() == 0 && original.active_order_count() == 0 &&
                original.check_invariants());
    TEST_ASSERT(moved.process(NewOrderCommand(CommandSequence(3), OrderId(3), Side::SELL,
        Price(1'000'000), Quantity(1)), sink).applied());
    TEST_ASSERT(moved.check_invariants());
    TEST_ASSERT(moved.process(CancelOrderCommand(CommandSequence(4), OrderId(1)), sink).applied());
    TEST_ASSERT(moved.process(CancelOrderCommand(CommandSequence(5), OrderId(2)), sink).applied());
    TEST_ASSERT(moved.active_order_count() == 0 && moved.check_invariants());
    for (uint64_t sequence = 6; sequence <= 9; ++sequence) {
        TEST_ASSERT(moved.process(NewOrderCommand(CommandSequence(sequence), OrderId(sequence),
            Side::BUY, Price(1'000'000), Quantity(1)), sink).applied());
    }
    TEST_ASSERT(moved.active_order_count() == 4 && moved.check_invariants());
    TEST_ASSERT(moved.create_snapshot().active_orders.size() == 4);
    std::cout << "Book move passed: match/cancel/refill/snapshot\n";
}

void test_book_move_preserves_priority_and_outlives_source() {
    std::optional<OrderBook> survivor;
    OrderBookState before;
    {
        OrderBook source(8);
        TEST_ASSERT(source.process(NewOrderCommand(CommandSequence(1), OrderId(1), Side::BUY,
            Price(1'000'000), Quantity(2))).applied());
        TEST_ASSERT(source.process(NewOrderCommand(CommandSequence(2), OrderId(2), Side::BUY,
            Price(1'000'000), Quantity(3))).applied());
        TEST_ASSERT(source.process(NewOrderCommand(CommandSequence(3), OrderId(3), Side::BUY,
            Price(990'000), Quantity(1))).applied());
        TEST_ASSERT(source.process(NewOrderCommand(CommandSequence(4), OrderId(4), Side::SELL,
            Price(1'010'000), Quantity(2))).applied());
        before = source.capture_state();
        survivor.emplace(std::move(source));
        TEST_ASSERT(survivor->capture_state() == before && survivor->check_invariants());
    }
    // Source is destroyed here; target owns all pool/level/FIFO/index storage.
    TEST_ASSERT(survivor->capture_state() == before && survivor->check_invariants());
    const size_t history_before = survivor->engine_events().size();
    TEST_ASSERT(history_before == 4);
    TEST_ASSERT(survivor->process(NewOrderCommand(CommandSequence(5), OrderId(5), Side::SELL,
        Price(1'000'000), Quantity(3))).applied());
    const auto& events = survivor->engine_events();
    TEST_ASSERT(events.size() == history_before + 2);
    const auto& first = std::get<TradeEvent>(events[history_before]);
    const auto& second = std::get<TradeEvent>(events[history_before + 1]);
    TEST_ASSERT(first.passive_order_id == OrderId(1) && first.aggressive_order_id == OrderId(5) &&
                first.price == Price(1'000'000) && first.quantity == Quantity(2));
    TEST_ASSERT(second.passive_order_id == OrderId(2) && second.aggressive_order_id == OrderId(5) &&
                second.price == Price(1'000'000) && second.quantity == Quantity(1));
    TEST_ASSERT(survivor->active_order_count() == 3 && survivor->check_invariants());
    TEST_ASSERT(survivor->process(CancelOrderCommand(CommandSequence(6), OrderId(2))).applied());
    TEST_ASSERT(survivor->active_order_count() == 2 && survivor->check_invariants());
    size_t sequence = 7;
    for (uint64_t id = 7; id <= 12; ++id, ++sequence) {
        TEST_ASSERT(survivor->process(NewOrderCommand(CommandSequence(sequence), OrderId(id),
            Side::BUY, Price(980'000 - static_cast<int64_t>(id) * 1'000), Quantity(1))).applied());
    }
    TEST_ASSERT(survivor->active_order_count() == 8 && survivor->capacity() == 8 &&
                survivor->check_invariants());
    TEST_ASSERT(survivor->create_snapshot().active_orders.size() == 8);
    std::cout << "Book move FIFO/lifetime passed: source destroyed, priority and refill preserved\n";
}

void test_fixed_index_and_ladder_move_contract() {
    Order first(OrderId(1), PrioritySequence(1), Side::BUY, Price(1'000'000), Quantity(1));
    Order second(OrderId(2), PrioritySequence(2), Side::BUY, Price(1'000'000), Quantity(1));
    FixedOrderIndex index(4);
    TEST_ASSERT(index.insert(1, &first) && index.insert(2, &second));
    const size_t index_capacity = index.capacity();
    FixedOrderIndex moved_index(std::move(index));
    TEST_ASSERT(moved_index.size() == 2 && moved_index.capacity() == index_capacity &&
                moved_index.find(1) == &first && moved_index.find(2) == &second);
    TEST_ASSERT(index.size() == 0 && index.capacity() == 0);
    TEST_ASSERT(index.find(1) == nullptr);
    TEST_ASSERT(index.prepare_insert(3).status == FixedOrderIndex::InsertStatus::FULL);
    TEST_ASSERT(!index.insert(3, &first) && index.erase(1) == false);

    PriceLadderConfig config{1'000'000, 1'100'000, 100};
    PriceLadder ladder(config);
    LimitLevel level(Price(1'050'000));
    ladder.set(1'050'000, &level);
    const size_t ladder_size = ladder.size();
    const auto original_config = ladder.config();
    PriceLadder moved_ladder(std::move(ladder));
    TEST_ASSERT(moved_ladder.config() == original_config &&
                moved_ladder.size() == ladder_size &&
                moved_ladder.find(1'050'000) == &level &&
                moved_ladder.active_count() == 1);
    const auto moved_config = ladder.config();
    TEST_ASSERT(PriceLadder::valid_config(moved_config));
    TEST_ASSERT(moved_config.min_price == 0 && moved_config.max_price == 0 &&
                moved_config.tick == 1);
    TEST_ASSERT(ladder.size() == 1 && ladder.active_count() == 0);
    TEST_ASSERT(ladder.find(1'050'000) == nullptr && ladder.find(0) == nullptr &&
                ladder.find(std::numeric_limits<int64_t>::min()) == nullptr &&
                ladder.find(std::numeric_limits<int64_t>::max()) == nullptr);
    ladder.set(1'050'000, &level);
    TEST_ASSERT(ladder.find(1'050'000) == nullptr);
    std::cout << "Index/ladder move passed: moved-from metadata and range safe\n";
}

void test_fixed_index_capacity_overflow_is_rejected() {
    const size_t maximum = std::numeric_limits<size_t>::max();
    for (const size_t capacity : std::vector<size_t>{
             maximum, maximum / 2 + 1, maximum / 2}) {
        bool threw = false;
        try {
            FixedOrderIndex index(capacity);
            (void)index;
        } catch (const std::length_error&) {
            threw = true;
        }
        TEST_ASSERT(threw);
    }
    FixedOrderIndex empty(0);
    TEST_ASSERT(empty.size() == 0 && empty.capacity() == 1);
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--duplicate-only") {
            test_duplicate_return_does_not_duplicate_a_slot();
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--foreign-only") {
            test_foreign_return_is_not_admitted();
            return 0;
        }
        if (argc != 1) throw std::runtime_error("Unknown order pool test option");
        test_duplicate_return_does_not_duplicate_a_slot();
        test_foreign_return_is_not_admitted();
        test_empty_pool_and_lifo_order();
        test_null_stack_interior_and_one_past_returns();
        test_pool_move_transfers_live_slots_and_empties_source();
        test_partial_element_construction_releases_only_completed_elements();
        test_unique_lifetime_when_source_dies_before_target();
        test_repeated_slot_reuse_and_activation();
        test_book_move_then_match_cancel_and_refill();
        test_book_move_preserves_priority_and_outlives_source();
        test_fixed_index_and_ladder_move_contract();
        test_fixed_index_capacity_overflow_is_rejected();
        std::cout << "Order pool tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Order pool tests failed: " << error.what() << '\n';
        return 1;
    }
}
