// Diagnostic only: unchanged test functions in the current no-argument order.
#define main p01_original_allocation_main
#include "../../../tests/allocation_failure_tests.cpp"
#undef main
#include "../stack_diagnostic.hpp"

int main() {
    std::fprintf(stderr, "iterator_debug=%d\n", _ITERATOR_DEBUG_LEVEL);
    std::set_terminate([] {
        std::fprintf(stderr, "ALLOCATION_TERMINATE hit=%d attempts=%zu remaining=%zu\n",
            allocation_fault::triggered, allocation_fault::attempts, allocation_fault::remaining);
        p01_stack();
        std::_Exit(86);
    });
#define RUN(function) do { p01_stage = #function; std::fprintf(stderr, "RUN %s\n", p01_stage); function; } while(false)
    RUN(test_price_ladder_validation_and_recoverable_oom());
    RUN(test_store_returns_acquired_level_when_map_allocation_fails());
    RUN(test_new_level_failure_cleans_unlinked_order_and_fails_closed());
    RUN(test_partial_match_failure_keeps_trades_but_not_orphaned_aggressive_order());
    RUN(test_cached_level_insert_and_cancel_do_not_allocate());
    RUN(test_partial_failure_preserves_unrelated_resting_orders());
    RUN(test_maximum_ioc_batch_and_backpressure_use_reserved_storage());
    RUN(test_order_pool_operations_and_move_do_not_allocate());
    RUN(test_order_pool_construction_oom_releases_resources());
    RUN(test_order_pool_repeated_move_lifetime_does_not_allocate());
    RUN(test_logger_enqueue_allocation_failure_is_reported_without_throwing());
    RUN(test_feed_encoder_success_uses_only_fixed_storage());
    RUN(test_consumer_add_allocation_failures_roll_back());
    RUN(test_consumer_gateway_allocation_exceptions_fail_closed());
    RUN(test_consumer_checkpoint_allocation_failures_are_transactional());
    RUN(test_engine_aborts_uncommitted_journal_after_internal_allocation_failure());
    RUN(test_manager_new_symbol_failures_are_transactional(false));
    RUN(test_manager_new_symbol_failures_are_transactional(true));
    RUN(test_manager_replacement_does_not_allocate());
#undef RUN
    return 0;
}
