#ifndef REPLAY_V2_HPP
#define REPLAY_V2_HPP

#include "journal.hpp"
#include "trading_engine.hpp"
#include <algorithm>
#include <limits>
#include <memory>
#include <string>
#include <vector>

struct SymbolReplayVerification {
    Symbol symbol;
    bool state_equal;
    bool state_hash_equal;
    uint64_t expected_state_hash;
    uint64_t actual_state_hash;
};

struct JournalReplayResult {
    static constexpr uint64_t NO_MISMATCH = std::numeric_limits<uint64_t>::max();

    size_t replayed_commands = 0;
    size_t expected_trades = 0;
    size_t actual_trades = 0;
    size_t expected_outcomes = 0;
    size_t actual_outcomes = 0;
    size_t rejected_commands = 0;
    size_t unknown_symbols = 0;
    size_t blocked_commands = 0;
    bool trades_equal = false;
    bool outcomes_equal = false;
    bool outcome_comparison_performed = false;
    bool states_equal = false;
    bool state_comparison_performed = false;
    bool replay_complete = false;
    uint64_t first_mismatched_journal_sequence = NO_MISMATCH;
    std::vector<SymbolReplayVerification> symbols;

    bool success() const noexcept {
        return replay_complete && trades_equal && outcome_comparison_performed &&
               outcomes_equal && state_comparison_performed && states_equal;
    }
};

class JournalReplayEngine {
    static void note_mismatch(JournalReplayResult& result, uint64_t sequence) {
        if (sequence < result.first_mismatched_journal_sequence) {
            result.first_mismatched_journal_sequence = sequence;
        }
    }

public:
    static JournalReplayResult replay(const std::vector<JournalRecord>& records,
                                      TradingEngine& engine,
                                      EventDispatcher& dispatcher,
                                      const MarketManager* expected_manager = nullptr) {
        if (std::any_of(records.begin(), records.end(), [](const JournalRecord& record) {
                return record.format_version != 1;
            })) {
            Journal::validate_committed_records(records);
        }
        for (const JournalRecord& record : records) {
            if ((record.type != JournalRecordType::ORDER_INSERT &&
                 record.type != JournalRecordType::CANCEL &&
                 record.type != JournalRecordType::TRADE &&
                 record.type != JournalRecordType::COMMAND_RESULT) ||
                (record.side != Side::BUY && record.side != Side::SELL) ||
                (record.time_in_force != TimeInForce::GTC &&
                 record.time_in_force != TimeInForce::IOC &&
                 record.time_in_force != TimeInForce::POST_ONLY) ||
                static_cast<unsigned>(record.outcome) >
                    static_cast<unsigned>(CommandOutcome::SYSTEM_UNAVAILABLE)) {
                throw std::runtime_error("Invalid journal enum value");
            }
        }
        auto actual_trades = std::make_shared<std::vector<JournalRecord>>();
        auto actual_outcomes = std::make_shared<std::vector<JournalRecord>>();
        auto trade_subscription = dispatcher.subscribe(SystemEventType::TRADE,
            [actual_trades](const SystemEvent& event) {
                const auto& trade = std::get<TradeEvent>(
                    std::get<EngineEvent>(event.payload));
                actual_trades->push_back(JournalRecord{
                    0, event.timestamp, JournalRecordType::TRADE, event.symbol,
                    trade.command_sequence, OrderId(0), Side::BUY, trade.price,
                    trade.quantity, trade.passive_order_id,
                    trade.aggressive_order_id});
            });
        auto outcome_subscription = dispatcher.subscribe(
            SystemEventType::PROCESSING_LATENCY,
            [actual_outcomes](const SystemEvent& event) {
                const auto& latency = std::get<ProcessingLatencyEvent>(event.payload);
                actual_outcomes->push_back(JournalRecord{
                    0, event.timestamp, JournalRecordType::COMMAND_RESULT,
                    event.symbol, latency.command_sequence, latency.order_id, Side::BUY,
                    Price(0), Quantity(0), OrderId(0), OrderId(0), latency.outcome});
            });
        (void)trade_subscription;
        (void)outcome_subscription;

        JournalReplayResult result;
        std::vector<const JournalRecord*> expected_trades;
        std::vector<const JournalRecord*> expected_outcomes;
        std::vector<const JournalRecord*> accepted_inputs;
        for (const JournalRecord& record : records) {
            const MarketProcessResult submitted = record.type == JournalRecordType::ORDER_INSERT
                ? engine.submit(record.timestamp, record.symbol,
                    NewOrderCommand(record.command_sequence, record.order_id,
                                    record.side, record.price, record.quantity,
                                    record.time_in_force))
                : record.type == JournalRecordType::CANCEL
                    ? engine.submit(record.timestamp, record.symbol,
                        CancelOrderCommand(record.command_sequence, record.order_id))
                    : MarketProcessResult{RoutingStatus::UNKNOWN_SYMBOL,
                        ProcessResult{ProcessStatus::APPLIED, 0, 0}};
            if (record.type == JournalRecordType::ORDER_INSERT ||
                record.type == JournalRecordType::CANCEL) {
                accepted_inputs.push_back(&record);
                ++result.replayed_commands;
                if (submitted.routing_status == RoutingStatus::SYSTEM_UNAVAILABLE ||
                    submitted.process_result.status == ProcessStatus::OUTPUT_BLOCKED ||
                    !submitted.process_result.event_output_complete) {
                    ++result.blocked_commands;
                }
            } else if (record.type == JournalRecordType::TRADE) {
                expected_trades.push_back(&record);
            } else {
                expected_outcomes.push_back(&record);
            }
        }
        auto input_sequence_for = [&accepted_inputs](const JournalRecord& event) noexcept {
            for (const JournalRecord* input : accepted_inputs) {
                if (input->symbol == event.symbol &&
                    input->command_sequence == event.command_sequence) {
                    return input->sequence;
                }
            }
            return JournalReplayResult::NO_MISMATCH;
        };
        auto note_extra_event = [&result, &input_sequence_for](const JournalRecord& event) {
            const uint64_t sequence = input_sequence_for(event);
            if (sequence != JournalReplayResult::NO_MISMATCH) {
                note_mismatch(result, sequence);
            }
        };

        result.expected_trades = expected_trades.size();
        result.actual_trades = actual_trades->size();
        result.trades_equal = result.expected_trades == result.actual_trades;
        const size_t trade_common = std::min(expected_trades.size(), actual_trades->size());
        for (size_t i = 0; i < trade_common; ++i) {
            const JournalRecord& expected = *expected_trades[i];
            const JournalRecord& actual = (*actual_trades)[i];
            const bool equal = expected.timestamp == actual.timestamp &&
                expected.symbol == actual.symbol &&
                expected.command_sequence == actual.command_sequence &&
                expected.price == actual.price && expected.quantity == actual.quantity &&
                expected.passive_order_id == actual.passive_order_id &&
                expected.aggressive_order_id == actual.aggressive_order_id;
            if (!equal) {
                result.trades_equal = false;
                note_mismatch(result, expected.sequence);
                break;
            }
        }
        if (expected_trades.size() > actual_trades->size()) {
            note_mismatch(result, expected_trades[actual_trades->size()]->sequence);
        } else if (actual_trades->size() > expected_trades.size()) {
            note_extra_event((*actual_trades)[expected_trades.size()]);
        }

        for (const JournalRecord& actual : *actual_outcomes) {
            if (actual.outcome != CommandOutcome::APPLIED) ++result.rejected_commands;
            if (actual.outcome == CommandOutcome::UNKNOWN_SYMBOL) ++result.unknown_symbols;
        }
        result.expected_outcomes = expected_outcomes.size();
        result.actual_outcomes = actual_outcomes->size();
        // Legacy 11-column journals have no outcome records. Replay remains
        // compatible, but success() only claims complete verification when an
        // outcome record exists for every replayed command.
        result.outcome_comparison_performed =
            expected_outcomes.size() == result.replayed_commands;
        result.outcomes_equal = result.outcome_comparison_performed &&
            expected_outcomes.size() == actual_outcomes->size();
        const size_t outcome_common =
            std::min(expected_outcomes.size(), actual_outcomes->size());
        for (size_t i = 0; i < outcome_common; ++i) {
            const JournalRecord& expected = *expected_outcomes[i];
            const JournalRecord& actual = (*actual_outcomes)[i];
            const bool equal = expected.timestamp == actual.timestamp &&
                expected.symbol == actual.symbol &&
                expected.command_sequence == actual.command_sequence &&
                expected.order_id == actual.order_id &&
                expected.outcome == actual.outcome;
            if (!equal) {
                result.outcomes_equal = false;
                note_mismatch(result, expected.sequence);
                break;
            }
        }
        if (result.outcome_comparison_performed) {
            if (expected_outcomes.size() > actual_outcomes->size()) {
                note_mismatch(result, expected_outcomes[actual_outcomes->size()]->sequence);
            } else if (actual_outcomes->size() > expected_outcomes.size()) {
                note_extra_event((*actual_outcomes)[expected_outcomes.size()]);
            }
        }
        result.replay_complete = result.blocked_commands == 0 &&
            actual_outcomes->size() == result.replayed_commands;

        if (expected_manager) {
            result.state_comparison_performed = true;
            result.states_equal = true;
            const MarketManager& actual_manager = engine.market_manager();
            std::vector<Symbol> all_symbols = expected_manager->symbols();
            for (const Symbol& symbol : actual_manager.symbols()) {
                if (!expected_manager->contains(symbol)) all_symbols.push_back(symbol);
            }
            std::sort(all_symbols.begin(), all_symbols.end(),
                [](const Symbol& left, const Symbol& right) {
                    return left.value() < right.value();
                });
            for (const Symbol& symbol : all_symbols) {
                const OrderBook* expected_book = expected_manager->find_book(symbol);
                const OrderBook* actual_book = actual_manager.find_book(symbol);
                SymbolReplayVerification verification{symbol, false, false,
                    expected_book ? expected_book->state_hash() : 0,
                    actual_book ? actual_book->state_hash() : 0};
                if (expected_book && actual_book) {
                    verification.state_equal =
                        expected_book->capture_state() == actual_book->capture_state();
                    verification.state_hash_equal =
                        verification.expected_state_hash == verification.actual_state_hash;
                }
                result.states_equal = result.states_equal &&
                    verification.state_equal && verification.state_hash_equal;
                result.symbols.push_back(std::move(verification));
            }
        }
        return result;
    }
};

#endif
