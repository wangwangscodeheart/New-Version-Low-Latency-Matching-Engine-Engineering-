#include "replay_v2.hpp"
#include "market_data_gateway.hpp"
#include "market_snapshot.hpp"
#include "risk_engine.hpp"
#include "event_dispatcher.hpp"
#include <filesystem>
#include <iostream>
#include <limits>
#include <memory>
#include <string>

namespace {
FeedMessage add_message(uint64_t sequence) {
    return FeedMessage{{FeedMessageType::ADD_ORDER, 25, InstrumentId(0), sequence,
                        Timestamp(0)},
                       FeedAddOrder{1, Price(1000000), Quantity(1), Side::BUY}};
}
void register_symbol(MarketManager& markets, const char* name) {
    InstrumentRuntimeConfig config;
    config.order_capacity = 8;
    markets.register_symbol(Symbol(name), config);
}
}

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "all";
    if (mode == "r1" || mode == "all") {
        MarketManager expected(EmptyMarketManagerTag{});
        register_symbol(expected, "AAPL");
        MarketManager actual(EmptyMarketManagerTag{});
        register_symbol(actual, "AAPL");
        register_symbol(actual, "MSFT");
        EventDispatcher dispatcher;
        TradingEngine engine(actual, dispatcher);
        const std::vector<JournalRecord> empty;
        const JournalReplayResult extra = JournalReplayEngine::replay(
            empty, engine, dispatcher, &expected);
        const JournalReplayResult no_expected = JournalReplayEngine::replay(
            empty, engine, dispatcher, nullptr);
        std::cout << "R1_OLD extra_symbol_success=" << extra.success()
                  << " extra_states_equal=" << extra.states_equal
                  << " no_expected_success=" << no_expected.success()
                  << " no_expected_states_equal=" << no_expected.states_equal << '\n';
    }
    if (mode == "r2" || mode == "all") {
        MarketDataGateway gateway(1);
        const auto checkpoint = gateway.checkpoint();
        gateway.restore_checkpoint(checkpoint);
        const bool accepted = gateway.on_message(add_message(10));
        std::cout << "R2_OLD restored_uninitialized_accepts_seq10=" << accepted
                  << " state_stale=" << (gateway.state(InstrumentId(0)) == FeedState::STALE)
                  << '\n';
    }
    if (mode == "r3" || mode == "all") {
        const auto manifest = std::filesystem::temp_directory_path() /
                              "v200_r3_probe.snapshot";
        std::error_code ignored;
        std::filesystem::remove(manifest, ignored);
        MarketManager source(EmptyMarketManagerTag{});
        register_symbol(source, "ZZZ");
        register_symbol(source, "AAA");
        MarketSnapshotStore::save_atomic(manifest, 1, source);
        const auto restored = MarketSnapshotStore::load(manifest);
        if (restored.success()) {
            std::cout << "R3_OLD restored_ZZZ_id="
                      << restored.markets->resolve(Symbol("ZZZ")).get()
                      << " restored_AAA_id="
                      << restored.markets->resolve(Symbol("AAA")).get() << '\n';
        } else {
            std::cout << "R3_OLD load_failed=" << restored.error << '\n';
        }
        std::filesystem::remove(manifest, ignored);
        for (unsigned index = 0; index < 8; ++index) {
            std::filesystem::remove(
                manifest.string() + ".g1." + std::to_string(index) + ".book", ignored);
        }
        std::filesystem::remove(manifest.string() + ".g1.reserved", ignored);
    }
    if (mode == "r4" || mode == "all") {
        MarketManager markets(4);
        RiskLimits limits;
        limits.max_symbol_notional = std::numeric_limits<long double>::quiet_NaN();
        bool constructor_threw = false;
        bool accepted = false;
        try {
            PreTradeRisk risk(limits);
            risk.bind(markets);
            const auto decision = risk.check(Symbol("AAPL"),
                NewOrderCommand(CommandSequence(1), OrderId(1), Side::BUY,
                                Price(1000000), Quantity(1)), markets);
            accepted = decision.accepted;
        } catch (const std::invalid_argument&) {
            constructor_threw = true;
        }
        RiskLimits normal;
        PreTradeRisk normal_risk(normal);
        normal_risk.bind(markets);
        const auto invalid_side = normal_risk.check(Symbol("AAPL"),
            NewOrderCommand(CommandSequence(1), OrderId(1),
                            static_cast<Side>(7), Price(1000000), Quantity(1)),
            markets);
        std::cout << "R4_OLD nan_constructor_threw=" << constructor_threw
                  << " nan_order_accepted=" << accepted
                  << " invalid_side_accepted=" << invalid_side.accepted << '\n';
    }
    if (mode == "r5" || mode == "all") {
        EventDispatcher dispatcher;
        struct Victim { bool called = false; EventDispatcher::Subscription sub; };
        auto victim = std::make_unique<Victim>();
        auto killer = dispatcher.subscribe(SystemEventType::MARKET_DATA,
            [&](const SystemEvent&) { victim.reset(); });
        victim->sub = dispatcher.subscribe(SystemEventType::MARKET_DATA,
            [raw = victim.get()](const SystemEvent&) { raw->called = true; });
        const SystemEvent event = SystemEvent::market_data(Timestamp(1), Symbol("AAPL"),
            MarketDataEvent{Price(1), Quantity(1), Price(1), Price(1)});
        dispatcher.publish(event);
        std::cout << "R5_OLD post_publish_alive=" << (killer.active())
                  << " victim_destroyed=" << (!victim) << '\n';
    }
    if (mode == "r6" || mode == "all") {
        EventDispatcher dispatcher;
        const size_t count = dispatcher.subscriber_count(
            static_cast<SystemEventType>(255));
        std::cout << "R6_OLD invalid_subscriber_count=" << count << '\n';
    }
    return 0;
}
