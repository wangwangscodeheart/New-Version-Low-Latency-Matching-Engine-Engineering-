#include "audit_log.hpp"
#include "journal.hpp"
#include "replay_v2.hpp"
#include "temporary_test_directory.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <sstream>
#include <streambuf>
#include <string>
#include <limits>
#include <algorithm>
#include <chrono>
#include <iterator>
#include <type_traits>

#define TEST_ASSERT(condition)                                                \
    do {                                                                      \
        if (!(condition)) {                                                   \
            throw std::runtime_error("Assertion failed: " #condition);       \
        }                                                                     \
    } while (false)

class AuditFailingBuffer : public std::streambuf {
    std::string bytes_;
    std::streamsize write(const char* data, std::streamsize size) {
        const size_t requested = static_cast<size_t>(size);
        const size_t take = std::min(requested, budget);
        bytes_.append(data, take);
        budget -= take;
        if (take != requested && throw_write) throw std::runtime_error("Injected audit write failure");
        return static_cast<std::streamsize>(take);
    }
public:
    size_t budget = 0;
    bool throw_write = false, fail_flush = false, throw_flush = false;
    unsigned sync_calls = 0;
    const std::string& str() const noexcept { return bytes_; }
protected:
    std::streamsize xsputn(const char* data, std::streamsize size) override { return write(data, size); }
    int_type overflow(int_type value = traits_type::eof()) override {
        if (traits_type::eq_int_type(value, traits_type::eof())) return traits_type::not_eof(value);
        const char byte = traits_type::to_char_type(value);
        return write(&byte, 1) == 1 ? value : traits_type::eof();
    }
    int sync() override {
        ++sync_calls;
        if (throw_flush) throw std::runtime_error("Injected audit flush failure");
        return fail_flush ? -1 : 0;
    }
};

class TemporaryAuditDirectory {
    std::filesystem::path base_, path_;
public:
    TemporaryAuditDirectory() : base_(std::filesystem::weakly_canonical(std::filesystem::temp_directory_path())) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        for (unsigned attempt = 0; attempt < 100; ++attempt) {
            const auto candidate = base_ / ("dme_audit_export_" + std::to_string(stamp) + "_" + std::to_string(attempt));
            if (candidate.parent_path() != base_) throw std::runtime_error("Unsafe audit test path");
            if (std::filesystem::create_directory(candidate)) { path_ = candidate; return; }
        }
        throw std::runtime_error("Cannot reserve audit test directory");
    }
    ~TemporaryAuditDirectory() {
        try {
            if (!path_.empty() && path_.parent_path() == base_ &&
                path_.filename().string().rfind("dme_audit_export_", 0) == 0) {
                std::error_code ignored;
                std::filesystem::remove_all(path_, ignored);
            }
        } catch (...) {}
    }
    TemporaryAuditDirectory(const TemporaryAuditDirectory&) = delete;
    TemporaryAuditDirectory& operator=(const TemporaryAuditDirectory&) = delete;
    const std::filesystem::path& path() const noexcept { return path_; }
};

const std::string audit_header = "timestamp,action,symbol,order_id,price,quantity,remaining,status\n";
const std::string audit_golden = audit_header +
    "100,CREATE,AAPL,1,1000000,10,10,CREATED\n"
    "100,SUBMIT,AAPL,1,1000000,10,10,SUBMITTED\n"
    "101,CREATE,TSLA,1,2000000,20,20,CREATED\n"
    "101,SUBMIT,TSLA,1,2000000,20,20,SUBMITTED\n"
    "102,CREATE,AAPL,2,1000000,4,4,CREATED\n"
    "102,SUBMIT,AAPL,2,1000000,4,4,SUBMITTED\n"
    "102,TRADE,AAPL,1,1000000,4,6,PARTIALLY_FILLED\n"
    "102,TRADE,AAPL,2,1000000,4,0,FILLED\n"
    "103,CANCEL,AAPL,1,1000000,6,0,CANCELLED\n";

std::string audit_text(const AuditLog& audit) {
    std::ostringstream output;
    audit.save(output);
    return output.str();
}

void test_audit_export_reports_failed_write() {
    AuditLog audit;
    AuditFailingBuffer buffer;
    std::ostream output(&buffer);
    bool threw = false;
    try { audit.save(output); } catch (const std::exception&) { threw = true; }
    std::cout << "audit export: stream_failed=" << output.fail() << " error_reported=" << threw << '\n';
    TEST_ASSERT(output.fail() && threw);
}

void run_scenario(TradingEngine& engine) {
    engine.submit(Timestamp(100), Symbol("AAPL"),
        NewOrderCommand(CommandSequence(1), OrderId(1), Side::SELL,
                        from_double(100), Quantity(10)));
    engine.submit(Timestamp(101), Symbol("TSLA"),
        NewOrderCommand(CommandSequence(1), OrderId(1), Side::BUY,
                        from_double(200), Quantity(20)));
    engine.submit(Timestamp(102), Symbol("AAPL"),
        NewOrderCommand(CommandSequence(2), OrderId(2), Side::BUY,
                        from_double(100), Quantity(4)));
    engine.submit(Timestamp(103), Symbol("AAPL"),
        CancelOrderCommand(CommandSequence(3), OrderId(1)));
}

struct AuditScenario {
    MarketManager markets{8};
    EventDispatcher dispatcher;
    AuditLog audit;
    TradingEngine engine{markets, dispatcher};
    AuditScenario() { audit.attach(dispatcher); run_scenario(engine); }
};

void assert_audit_can_continue_after_failed_export(AuditScenario& scenario) {
    TEST_ASSERT(audit_text(scenario.audit) == audit_golden && scenario.audit.records().size() == 9);
    TEST_ASSERT(scenario.markets.find_book(Symbol("AAPL"))->active_order_count() == 0);
    TEST_ASSERT(scenario.markets.find_book(Symbol("TSLA"))->active_order_count() == 1);
    TEST_ASSERT(!scenario.engine.failed());
    scenario.engine.submit(Timestamp(104), Symbol("TSLA"), CancelOrderCommand(CommandSequence(2), OrderId(1)));
    const auto& last = scenario.audit.records().back();
    TEST_ASSERT(scenario.audit.records().size() == 10 && last.action == AuditAction::CANCEL);
    TEST_ASSERT(last.symbol == Symbol("TSLA") && last.quantity == Quantity(20) && last.remaining_quantity == Quantity(0));
    TEST_ASSERT(scenario.markets.find_book(Symbol("TSLA"))->check_invariants());
}

void test_audit_csv_golden_owned_and_borrowed_streams() {
    AuditScenario scenario;
    TEST_ASSERT(audit_text(scenario.audit) == audit_golden);
    TEST_ASSERT(audit_text(AuditLog{}) == audit_header);
    TemporaryAuditDirectory directory;
    const auto path = directory.path() / "audit.csv";
    scenario.audit.save(path.string());
    // Preserve existing text mode: CRLF on Windows reads back as LF here.
    std::ifstream file(path);
    TEST_ASSERT(file.good());
    const std::string restored((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    TEST_ASSERT(restored == audit_golden);
    file.close();
    std::ostringstream borrowed;
    scenario.audit.save(borrowed);
    borrowed << "caller owns stream\n";
    TEST_ASSERT(borrowed.good() && borrowed.str() == audit_golden + "caller owns stream\n");
    std::cout << "Audit CSV golden passed: 9 lifecycle records, owned/borrowed, empty header\n";
}

void test_audit_short_and_throwing_writes_preserve_memory_state() {
    const size_t after_first_row = audit_golden.find('\n', audit_header.size()) + 1;
    for (bool exception_mask : {false, true}) {
        for (bool throwing_buffer : {false, true}) {
            for (size_t budget : {size_t{0}, audit_header.size() - 1, after_first_row + 4}) {
                AuditScenario scenario;
                AuditFailingBuffer buffer;
                buffer.budget = budget;
                buffer.throw_write = throwing_buffer;
                std::ostream output(&buffer);
                if (exception_mask) output.exceptions(std::ios::badbit | std::ios::failbit);
                const auto previous_mask = output.exceptions();
                bool threw = false;
                try { scenario.audit.save(output); } catch (const std::exception&) { threw = true; }
                TEST_ASSERT(threw && output.fail() && output.exceptions() == previous_mask);
                TEST_ASSERT(buffer.str() == audit_golden.substr(0, budget));
                assert_audit_can_continue_after_failed_export(scenario);
            }
        }
    }
    std::cout << "Audit write failures passed: 12 cases; failed sink retained; healthy re-export/continued lifecycle\n";
}

void test_audit_flush_failure_and_exception_are_not_silent() {
    for (bool exception_mask : {false, true}) {
        for (bool throwing_buffer : {false, true}) {
            AuditScenario scenario;
            AuditFailingBuffer buffer;
            buffer.budget = std::numeric_limits<size_t>::max();
            buffer.fail_flush = !throwing_buffer;
            buffer.throw_flush = throwing_buffer;
            std::ostream output(&buffer);
            if (exception_mask) output.exceptions(std::ios::badbit | std::ios::failbit);
            bool threw = false;
            try { scenario.audit.save(output); } catch (const std::exception&) { threw = true; }
            TEST_ASSERT(threw && output.fail() && buffer.sync_calls == 1 && buffer.str() == audit_golden);
            assert_audit_can_continue_after_failed_export(scenario);
        }
    }
    std::cout << "Audit flush failures passed: 4 cases; complete bytes do not imply successful export\n";
}

void test_audit_filename_open_failure_is_visible_and_nonmutating() {
    TemporaryAuditDirectory directory;
    AuditScenario scenario;
    for (const auto& path : {directory.path(), directory.path() / "missing" / "audit.csv"}) {
        bool threw = false;
        try { scenario.audit.save(path.string()); } catch (const std::exception&) { threw = true; }
        TEST_ASSERT(threw && audit_text(scenario.audit) == audit_golden);
    }
    TEST_ASSERT(std::filesystem::is_empty(directory.path()));
    scenario.audit.save((directory.path() / "good.csv").string());
    assert_audit_can_continue_after_failed_export(scenario);
    std::cout << "Audit filename failures passed: directory/missing parent, subsequent export succeeds\n";
}

void test_journal_roundtrip_and_replay() {
    MarketManager source_markets(64);
    EventDispatcher source_dispatcher;
    Journal journal;
    journal.attach(source_dispatcher);
    TradingEngine source(source_markets, source_dispatcher);
    run_scenario(source);

    TEST_ASSERT(journal.records().size() == 9);
    TEST_ASSERT(journal.records()[0].type == JournalRecordType::ORDER_INSERT);
    TEST_ASSERT(journal.records()[1].type == JournalRecordType::COMMAND_RESULT);
    TEST_ASSERT(journal.records()[5].type == JournalRecordType::TRADE);
    TEST_ASSERT(journal.records()[7].type == JournalRecordType::CANCEL);

    matching_engine_test::TemporaryTestDirectory directory("journal_replay");
    const auto path = directory.file("matching_v2.journal.csv");
    journal.save(path.string());
    const std::vector<JournalRecord> loaded = Journal::load(path.string());
    std::filesystem::remove(path);
    TEST_ASSERT(loaded.size() == journal.records().size());

    MarketManager replay_markets(64);
    EventDispatcher replay_dispatcher;
    TradingEngine replay_engine(replay_markets, replay_dispatcher);
    const JournalReplayResult result = JournalReplayEngine::replay(
        loaded, replay_engine, replay_dispatcher, &source_markets);
    TEST_ASSERT(result.success());
    TEST_ASSERT(result.replayed_commands == 4);
    TEST_ASSERT(result.expected_outcomes == 4);
    TEST_ASSERT(result.actual_outcomes == 4);
    TEST_ASSERT(result.symbols.size() == 3);
    TEST_ASSERT(source_markets.find_book(Symbol("AAPL"))->capture_state() ==
                replay_markets.find_book(Symbol("AAPL"))->capture_state());
    TEST_ASSERT(source_markets.find_book(Symbol("TSLA"))->capture_state() ==
                replay_markets.find_book(Symbol("TSLA"))->capture_state());
    TEST_ASSERT(source_markets.find_book(Symbol("NVDA"))->capture_state() ==
                replay_markets.find_book(Symbol("NVDA"))->capture_state());
}

void test_replay_reports_first_outcome_mismatch() {
    MarketManager source_markets(32);
    EventDispatcher source_dispatcher;
    Journal journal;
    journal.attach(source_dispatcher);
    TradingEngine source(source_markets, source_dispatcher);
    source.submit(Timestamp(1), Symbol("MSFT"),
        NewOrderCommand(CommandSequence(1), OrderId(1), Side::BUY,
                        from_double(100), Quantity(1)));

    std::vector<JournalRecord> corrupt = journal.records();
    TEST_ASSERT(corrupt.size() == 2);
    TEST_ASSERT(corrupt[1].type == JournalRecordType::COMMAND_RESULT);
    const uint64_t expected_mismatch = corrupt[1].sequence;
    corrupt[1].outcome = CommandOutcome::APPLIED;

    MarketManager replay_markets(32);
    EventDispatcher replay_dispatcher;
    TradingEngine replay_engine(replay_markets, replay_dispatcher);
    const JournalReplayResult result = JournalReplayEngine::replay(
        corrupt, replay_engine, replay_dispatcher, &source_markets);
    TEST_ASSERT(!result.success());
    TEST_ASSERT(!result.outcomes_equal);
    TEST_ASSERT(result.unknown_symbols == 1);
    TEST_ASSERT(result.rejected_commands == 1);
    TEST_ASSERT(result.first_mismatched_journal_sequence == expected_mismatch);
}

void register_custom_symbol(MarketManager& markets, const char* name) {
    InstrumentRuntimeConfig config;
    config.order_capacity = 16;
    TEST_ASSERT(markets.register_symbol(Symbol(name), config));
}

void test_replay_state_verification_covers_full_symbol_set() {
    MarketManager expected(EmptyMarketManagerTag{});
    register_custom_symbol(expected, "AAPL");
    register_custom_symbol(expected, "TSLA");

    MarketManager extra_empty(EmptyMarketManagerTag{});
    register_custom_symbol(extra_empty, "AAPL");
    register_custom_symbol(extra_empty, "TSLA");
    register_custom_symbol(extra_empty, "MSFT");
    EventDispatcher dispatcher;
    TradingEngine extra_empty_engine(extra_empty, dispatcher);
    const std::vector<JournalRecord> empty_records;
    JournalReplayResult result = JournalReplayEngine::replay(
        empty_records, extra_empty_engine, dispatcher, &expected);
    TEST_ASSERT(!result.success());
    TEST_ASSERT(result.state_comparison_performed && !result.states_equal);
    TEST_ASSERT(result.symbols.size() == 3);
    bool saw_extra = false;
    for (const auto& verification : result.symbols) {
        if (verification.symbol == Symbol("MSFT")) {
            saw_extra = true;
            TEST_ASSERT(!verification.state_equal && !verification.state_hash_equal);
        }
    }
    TEST_ASSERT(saw_extra);

    MarketManager extra_active(EmptyMarketManagerTag{});
    register_custom_symbol(extra_active, "AAPL");
    register_custom_symbol(extra_active, "TSLA");
    register_custom_symbol(extra_active, "MSFT");
    TEST_ASSERT(extra_active.process(Symbol("MSFT"),
        NewOrderCommand(CommandSequence(1), OrderId(1), Side::BUY,
                        from_double(100), Quantity(1))).process_result.applied());
    EventDispatcher active_dispatcher;
    TradingEngine extra_active_engine(extra_active, active_dispatcher);
    result = JournalReplayEngine::replay(
        empty_records, extra_active_engine, active_dispatcher, &expected);
    TEST_ASSERT(!result.success() && !result.states_equal);
    TEST_ASSERT(result.symbols.size() == 3);

    MarketManager missing_actual(EmptyMarketManagerTag{});
    register_custom_symbol(missing_actual, "AAPL");
    EventDispatcher missing_dispatcher;
    TradingEngine missing_engine(missing_actual, missing_dispatcher);
    result = JournalReplayEngine::replay(
        empty_records, missing_engine, missing_dispatcher, &expected);
    TEST_ASSERT(!result.success() && !result.states_equal);
    TEST_ASSERT(result.symbols.size() == 2);

    MarketManager renamed_expected(EmptyMarketManagerTag{});
    register_custom_symbol(renamed_expected, "AAPL");
    register_custom_symbol(renamed_expected, "ZZZ");
    MarketManager renamed_actual(EmptyMarketManagerTag{});
    register_custom_symbol(renamed_actual, "AAPL");
    register_custom_symbol(renamed_actual, "MSFT");
    EventDispatcher renamed_dispatcher;
    TradingEngine renamed_engine(renamed_actual, renamed_dispatcher);
    result = JournalReplayEngine::replay(
        empty_records, renamed_engine, renamed_dispatcher, &renamed_expected);
    TEST_ASSERT(!result.success() && !result.states_equal);
    TEST_ASSERT(result.symbols.size() == 3);

    // Same symbol set with a different registration order still compares every
    // symbol by identity, not by InstrumentId position.
    MarketManager ordered_expected(EmptyMarketManagerTag{});
    register_custom_symbol(ordered_expected, "ZZZ");
    register_custom_symbol(ordered_expected, "AAA");
    MarketManager ordered_actual(EmptyMarketManagerTag{});
    register_custom_symbol(ordered_actual, "AAA");
    register_custom_symbol(ordered_actual, "ZZZ");
    EventDispatcher ordered_dispatcher;
    TradingEngine ordered_engine(ordered_actual, ordered_dispatcher);
    result = JournalReplayEngine::replay(
        empty_records, ordered_engine, ordered_dispatcher, &ordered_expected);
    TEST_ASSERT(result.success());
    TEST_ASSERT(result.state_comparison_performed && result.states_equal);
    TEST_ASSERT(result.symbols.size() == 2);
    for (const auto& verification : result.symbols) {
        TEST_ASSERT(verification.state_equal && verification.state_hash_equal);
    }

    // A common symbol's book state difference is detected.
    MarketManager differing_expected(EmptyMarketManagerTag{});
    register_custom_symbol(differing_expected, "ZZZ");
    register_custom_symbol(differing_expected, "AAA");
    MarketManager differing_actual(EmptyMarketManagerTag{});
    register_custom_symbol(differing_actual, "AAA");
    register_custom_symbol(differing_actual, "ZZZ");
    TEST_ASSERT(differing_actual.process(Symbol("AAA"),
        NewOrderCommand(CommandSequence(1), OrderId(1), Side::BUY,
                        from_double(100), Quantity(1))).process_result.applied());
    EventDispatcher differing_dispatcher;
    TradingEngine differing_engine(differing_actual, differing_dispatcher);
    result = JournalReplayEngine::replay(
        empty_records, differing_engine, differing_dispatcher, &differing_expected);
    TEST_ASSERT(!result.success() && !result.states_equal);
    bool saw_differing = false;
    for (const auto& verification : result.symbols) {
        if (verification.symbol == Symbol("AAA")) {
            saw_differing = true;
            TEST_ASSERT(!verification.state_equal && !verification.state_hash_equal);
        } else {
            TEST_ASSERT(verification.state_equal && verification.state_hash_equal);
        }
    }
    TEST_ASSERT(saw_differing);
}

void test_replay_without_expected_manager_is_not_complete_verification() {
    MarketManager source_markets(16);
    EventDispatcher source_dispatcher;
    Journal journal;
    journal.attach(source_dispatcher);
    TradingEngine source(source_markets, source_dispatcher);
    TEST_ASSERT(source.submit(Timestamp(1), Symbol("AAPL"),
        NewOrderCommand(CommandSequence(1), OrderId(1), Side::SELL,
                        from_double(100), Quantity(10))).process_result.applied());

    MarketManager replay_markets(16);
    EventDispatcher replay_dispatcher;
    TradingEngine replay_engine(replay_markets, replay_dispatcher);
    const JournalReplayResult result = JournalReplayEngine::replay(
        journal.records(), replay_engine, replay_dispatcher, nullptr);
    TEST_ASSERT(result.replayed_commands == 1);
    TEST_ASSERT(result.trades_equal && result.outcomes_equal);
    TEST_ASSERT(result.outcome_comparison_performed && result.replay_complete);
    TEST_ASSERT(!result.state_comparison_performed);
    TEST_ASSERT(!result.states_equal);
    TEST_ASSERT(result.symbols.empty());
    TEST_ASSERT(!result.success());
}

void test_replay_legacy_without_outcomes_is_not_complete_verification() {
    matching_engine_test::TemporaryTestDirectory directory("journal_legacy11");
    const auto path = directory.file("legacy11.journal.csv");
    {
        std::ofstream file(path);
        file << "sequence,timestamp,type,symbol,command_sequence,order_id,side,price,quantity,passive_id,aggressive_id\n";
        file << "1,1,ORDER_INSERT,AAPL,1,1,SELL,1000000,10,0,0\n";
        file << "2,2,ORDER_INSERT,AAPL,2,2,BUY,1000000,4,0,0\n";
        file << "3,2,TRADE,AAPL,2,0,BUY,1000000,4,1,2\n";
    }
    const std::vector<JournalRecord> records = Journal::load(path.string());

    MarketManager expected_markets(16);
    TEST_ASSERT(expected_markets.process(Symbol("AAPL"),
        NewOrderCommand(CommandSequence(1), OrderId(1), Side::SELL,
                        from_double(100), Quantity(10))).process_result.applied());
    TEST_ASSERT(expected_markets.process(Symbol("AAPL"),
        NewOrderCommand(CommandSequence(2), OrderId(2), Side::BUY,
                        from_double(100), Quantity(4))).process_result.applied());

    MarketManager replay_markets(16);
    EventDispatcher dispatcher;
    TradingEngine engine(replay_markets, dispatcher);
    const JournalReplayResult result = JournalReplayEngine::replay(
        records, engine, dispatcher, &expected_markets);
    TEST_ASSERT(result.replayed_commands == 2);
    TEST_ASSERT(result.trades_equal && result.actual_trades == 1);
    TEST_ASSERT(result.actual_outcomes == 2);
    TEST_ASSERT(!result.outcome_comparison_performed);
    TEST_ASSERT(!result.outcomes_equal);
    TEST_ASSERT(result.replay_complete && result.blocked_commands == 0);
    TEST_ASSERT(result.state_comparison_performed && result.states_equal);
    TEST_ASSERT(!result.success());
}

void test_replay_extra_actual_trade_reports_input_sequence() {
    MarketManager source_markets(16);
    EventDispatcher source_dispatcher;
    Journal journal;
    journal.attach(source_dispatcher);
    TradingEngine source(source_markets, source_dispatcher);
    TEST_ASSERT(source.submit(Timestamp(1), Symbol("AAPL"),
        NewOrderCommand(CommandSequence(1), OrderId(1), Side::SELL,
                        from_double(100), Quantity(10))).process_result.applied());
    TEST_ASSERT(source.submit(Timestamp(2), Symbol("AAPL"),
        NewOrderCommand(CommandSequence(2), OrderId(2), Side::BUY,
                        from_double(100), Quantity(1))).process_result.applied());
    std::vector<JournalRecord> records = journal.records();
    uint64_t buy_input_sequence = 0;
    bool removed_trade = false;
    std::vector<JournalRecord> without_trade;
    for (const JournalRecord& record : records) {
        if (record.type == JournalRecordType::ORDER_INSERT &&
            record.command_sequence == CommandSequence(2)) {
            buy_input_sequence = record.sequence;
        }
        if (record.type == JournalRecordType::TRADE) {
            removed_trade = true;
            continue;
        }
        without_trade.push_back(record);
    }
    TEST_ASSERT(removed_trade && buy_input_sequence != 0);

    MarketManager replay_markets(16);
    EventDispatcher dispatcher;
    TradingEngine engine(replay_markets, dispatcher);
    const JournalReplayResult result = JournalReplayEngine::replay(
        without_trade, engine, dispatcher, &source_markets);
    TEST_ASSERT(!result.success());
    TEST_ASSERT(!result.trades_equal);
    TEST_ASSERT(result.expected_trades == 0 && result.actual_trades == 1);
    TEST_ASSERT(result.outcomes_equal);
    TEST_ASSERT(result.states_equal);
    TEST_ASSERT(result.first_mismatched_journal_sequence == buy_input_sequence);
}

void test_replay_detects_blocked_submissions() {
    MarketManager source_markets(16);
    EventDispatcher source_dispatcher;
    Journal journal;
    journal.attach(source_dispatcher);
    TradingEngine source(source_markets, source_dispatcher);
    TEST_ASSERT(source.submit(Timestamp(1), Symbol("AAPL"),
        NewOrderCommand(CommandSequence(1), OrderId(1), Side::SELL,
                        from_double(100), Quantity(10))).process_result.applied());

    MarketManager replay_markets(16);
    EventDispatcher dispatcher;
    auto failing = dispatcher.subscribe(SystemEventType::ORDER,
        [](const SystemEvent&) { throw std::runtime_error("injected callback failure"); });
    TradingEngine engine(replay_markets, dispatcher);
    bool threw = false;
    try {
        (void)engine.submit(Timestamp(99), Symbol("TSLA"),
            NewOrderCommand(CommandSequence(1), OrderId(9), Side::BUY,
                            from_double(200), Quantity(1)));
    } catch (const std::runtime_error&) {
        threw = true;
    }
    TEST_ASSERT(threw && engine.failed());
    const JournalReplayResult result = JournalReplayEngine::replay(
        journal.records(), engine, dispatcher, &source_markets);
    TEST_ASSERT(result.replayed_commands == 1);
    TEST_ASSERT(result.blocked_commands == 1);
    TEST_ASSERT(!result.replay_complete);
    TEST_ASSERT(result.actual_outcomes == 0);
    TEST_ASSERT(!result.outcomes_equal);
    TEST_ASSERT(!result.success());
}

void test_replay_invalid_legacy_enums_rejected_before_replay() {
    JournalRecord bad{1, Timestamp(1), JournalRecordType::ORDER_INSERT,
        Symbol("AAPL"), CommandSequence(1), OrderId(1), static_cast<Side>(7),
        Price(1'000'000), Quantity(1), OrderId(0), OrderId(0)};
    std::vector<JournalRecord> records{bad};
    MarketManager markets(16);
    EventDispatcher dispatcher;
    TradingEngine engine(markets, dispatcher);
    bool rejected = false;
    try {
        (void)JournalReplayEngine::replay(records, engine, dispatcher, &markets);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    TEST_ASSERT(rejected);
    TEST_ASSERT(markets.find_book(Symbol("AAPL"))->last_applied_command_sequence().get() == 0);
    TEST_ASSERT(dispatcher.subscriber_count(SystemEventType::TRADE) == 0);
    TEST_ASSERT(dispatcher.subscriber_count(SystemEventType::PROCESSING_LATENCY) == 0);
}

void test_audit_lifecycle() {
    MarketManager markets(64);
    EventDispatcher dispatcher;
    AuditLog audit;
    audit.attach(dispatcher);
    TradingEngine engine(markets, dispatcher);
    run_scenario(engine);

    const auto& records = audit.records();
    TEST_ASSERT(records.size() == 9);
    TEST_ASSERT(records[0].action == AuditAction::CREATE);
    TEST_ASSERT(records[1].action == AuditAction::SUBMIT);

    bool passive_partial = false;
    bool aggressive_filled = false;
    bool cancelled = false;
    for (const AuditRecord& record : records) {
        if (record.action == AuditAction::TRADE && record.order_id == OrderId(1) &&
            record.symbol == Symbol("AAPL")) {
            passive_partial = record.status == AuditStatus::PARTIALLY_FILLED &&
                              record.remaining_quantity == Quantity(6);
        }
        if (record.action == AuditAction::TRADE && record.order_id == OrderId(2)) {
            aggressive_filled = record.status == AuditStatus::FILLED;
        }
        if (record.action == AuditAction::CANCEL) {
            cancelled = record.order_id == OrderId(1) &&
                        record.quantity == Quantity(6);
        }
    }
    TEST_ASSERT(passive_partial);
    TEST_ASSERT(aggressive_filled);
    TEST_ASSERT(cancelled);
}

void test_audit_rejection_lifecycle() {
    MarketManager markets(64);
    EventDispatcher dispatcher;
    AuditLog audit;
    audit.attach(dispatcher);
    TradingEngine engine(markets, dispatcher);

    engine.submit(Timestamp(1), Symbol("AAPL"),
        NewOrderCommand(CommandSequence(1), OrderId(50), Side::BUY,
                        from_double(100), Quantity(10)));
    engine.submit(Timestamp(2), Symbol("AAPL"),
        NewOrderCommand(CommandSequence(2), OrderId(50), Side::BUY,
                        from_double(100), Quantity(5)));
    engine.submit(Timestamp(3), Symbol("MSFT"),
        NewOrderCommand(CommandSequence(1), OrderId(60), Side::BUY,
                        from_double(100), Quantity(5)));
    engine.submit(Timestamp(4), Symbol("NVDA"),
        NewOrderCommand(CommandSequence(1), OrderId(70), Side::BUY,
                        from_double(150), Quantity(5)));
    engine.submit(Timestamp(5), Symbol("NVDA"),
        NewOrderCommand(CommandSequence(1), OrderId(71), Side::BUY,
                        from_double(150), Quantity(5)));
    engine.submit(Timestamp(6), Symbol("AAPL"),
        CancelOrderCommand(CommandSequence(3), OrderId(50)));

    size_t rejected = 0;
    bool original_cancelled = false;
    for (const AuditRecord& record : audit.records()) {
        if (record.action == AuditAction::REJECT &&
            record.status == AuditStatus::REJECTED) {
            ++rejected;
        }
        if (record.action == AuditAction::CANCEL &&
            record.order_id == OrderId(50) && record.quantity == Quantity(10)) {
            original_cancelled = true;
        }
    }
    TEST_ASSERT(rejected == 3);
    TEST_ASSERT(original_cancelled);
}

void test_corrupt_journal_rejected() {
    matching_engine_test::TemporaryTestDirectory directory("journal_corrupt");
    const auto path = directory.file("bad_v2.journal.csv");
    {
        std::ofstream file(path);
        file << "sequence,timestamp,type,symbol,command_sequence,order_id,side,price,quantity,passive_id,aggressive_id\n";
        file << "2,100,ORDER_INSERT,AAPL,1,1,BUY,1000000,10,0,0\n";
        file << "1,101,CANCEL,AAPL,2,1,BUY,0,0,0,0\n";
    }
    bool rejected = false;
    try {
        (void)Journal::load(path.string());
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    std::filesystem::remove(path);
    TEST_ASSERT(rejected);
}

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--audit-export-failure-only") {
            test_audit_export_reports_failed_write();
            return 0;
        }
        if (argc != 1) throw std::runtime_error("Unknown journal/audit test option");
        static_assert(!std::is_copy_constructible_v<Journal> &&
                      !std::is_move_constructible_v<Journal> &&
                      !std::is_copy_constructible_v<AuditLog> &&
                      !std::is_move_constructible_v<AuditLog>,
                      "subscription-capturing log objects must not move or copy");
        test_journal_roundtrip_and_replay();
        test_replay_reports_first_outcome_mismatch();
        test_replay_invalid_legacy_enums_rejected_before_replay();
        test_replay_state_verification_covers_full_symbol_set();
        test_replay_without_expected_manager_is_not_complete_verification();
        test_replay_legacy_without_outcomes_is_not_complete_verification();
        test_replay_extra_actual_trade_reports_input_sequence();
        test_replay_detects_blocked_submissions();
        test_audit_lifecycle();
        test_audit_rejection_lifecycle();
        test_corrupt_journal_rejected();
        test_audit_export_reports_failed_write();
        test_audit_csv_golden_owned_and_borrowed_streams();
        test_audit_short_and_throwing_writes_preserve_memory_state();
        test_audit_flush_failure_and_exception_are_not_silent();
        test_audit_filename_open_failure_is_visible_and_nonmutating();
        std::cout << "Journal, audit and replay tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Journal, audit and replay tests failed: " << error.what() << '\n';
        return 1;
    }
}
