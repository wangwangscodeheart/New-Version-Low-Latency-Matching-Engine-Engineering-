#ifndef MARKET_DATA_GATEWAY_HPP
#define MARKET_DATA_GATEWAY_HPP

#include "market_data_book.hpp"
#include "sequence_tracker.hpp"
#include <cstddef>
#include <vector>

struct FeedGatewayMetrics {
    uint64_t applied = 0;
    uint64_t gaps = 0;
    uint64_t duplicates = 0;
    uint64_t out_of_order = 0;
    uint64_t invalid_instruments = 0;
    uint64_t invalid_messages = 0;
    uint64_t stale_messages = 0;
};

enum class FeedState : uint8_t { HEALTHY, GAP_DETECTED, RECOVERING, STALE };

struct MarketDataCheckpoint {
    std::vector<MarketDataBookState> books;
    std::vector<uint64_t> sequences;
    std::vector<FeedState> states;
    FeedGatewayMetrics metrics;
    // Per instrument: 1 when SequenceTracker holds an explicit anchor/state,
    // 0 when no sequence has ever been observed. A false entry must pair with
    // sequence value zero.
    std::vector<uint8_t> sequence_initialized;
};

class MarketDataGateway {
    std::vector<MarketDataBook> books_;
    SequenceTracker sequences_;
    std::vector<FeedState> states_;
    FeedGatewayMetrics metrics_;
public:
    explicit MarketDataGateway(size_t instrument_count)
        : books_(instrument_count), states_(instrument_count, FeedState::HEALTHY) {}

    bool on_message(const FeedMessage& message) {
        const InstrumentId id = message.header.instrument_id;
        if (!id.valid() || id.get() >= books_.size()) {
            ++metrics_.invalid_instruments;
            return false;
        }
        if (states_[id.get()] != FeedState::HEALTHY) {
            ++metrics_.stale_messages;
            return false;
        }
        try {
            const FeedSequenceStatus status = sequences_.observe(id, message.header.sequence);
            if (status == FeedSequenceStatus::DUPLICATE) {
                ++metrics_.duplicates;
                return false;
            }
            if (status == FeedSequenceStatus::OUT_OF_ORDER) {
                ++metrics_.out_of_order;
                return false;
            }
            if (status == FeedSequenceStatus::GAP) {
                ++metrics_.gaps;
                states_[id.get()] = FeedState::STALE;
                return false;
            }
            if (!books_[id.get()].apply(message.payload)) {
                ++metrics_.invalid_messages;
                states_[id.get()] = FeedState::STALE;
                return false;
            }
        } catch (...) {
            // A failed observe/apply may have consumed sequence state. Never
            // continue publishing this instrument as a contiguous healthy book.
            invalidate(id);
            throw;
        }
        ++metrics_.applied;
        return true;
    }

    MarketDataCheckpoint checkpoint() const {
        MarketDataCheckpoint result;
        result.books.reserve(books_.size());
        result.sequences.reserve(books_.size());
        result.sequence_initialized.reserve(books_.size());
        result.states = states_;
        for (size_t i = 0; i < books_.size(); ++i) {
            const InstrumentId id(static_cast<uint32_t>(i));
            result.books.push_back(books_[i].capture_state());
            const bool initialized = sequences_.has_last(id);
            result.sequences.push_back(initialized ? sequences_.last(id) : 0);
            result.sequence_initialized.push_back(initialized ? uint8_t{1} : uint8_t{0});
        }
        result.metrics = metrics_;
        return result;
    }
    void restore_checkpoint(const MarketDataCheckpoint& checkpoint) {
        if (checkpoint.books.size() != books_.size() ||
            checkpoint.sequences.size() != books_.size() ||
            checkpoint.states.size() != books_.size() ||
            checkpoint.sequence_initialized.size() != books_.size()) {
            throw std::runtime_error("market data checkpoint instrument mismatch");
        }
        for (const FeedState state : checkpoint.states) {
            switch (state) {
                case FeedState::HEALTHY:
                case FeedState::GAP_DETECTED:
                case FeedState::RECOVERING:
                case FeedState::STALE:
                    break;
                default:
                    throw std::runtime_error("invalid market data checkpoint feed state");
            }
        }
        for (size_t i = 0; i < books_.size(); ++i) {
            const uint8_t initialized = checkpoint.sequence_initialized[i];
            if (initialized > 1 ||
                (initialized == 0 && checkpoint.sequences[i] != 0)) {
                throw std::runtime_error("invalid market data checkpoint sequence state");
            }
        }
        // Stage all allocating work before replacing any live state.
        std::vector<FeedState> restored_states = checkpoint.states;
        // The count constructor can propagate a Debug iterator proxy allocation failure.
        std::vector<MarketDataBook> restored_books(size_t{0});
        restored_books.reserve(books_.size());
        SequenceTracker restored_sequences;
        for (size_t i = 0; i < books_.size(); ++i) {
            const InstrumentId id(static_cast<uint32_t>(i));
            restored_books.push_back(MarketDataBook::restore(checkpoint.books[i]));
            if (checkpoint.sequence_initialized[i] != 0) {
                restored_sequences.restore(id, checkpoint.sequences[i]);
            }
        }
        books_.swap(restored_books);
        sequences_.swap_with(restored_sequences);
        states_.swap(restored_states);
        metrics_ = checkpoint.metrics;
    }
    void invalidate(InstrumentId id) noexcept {
        if (id.valid() && id.get() < states_.size()) states_[id.get()] = FeedState::STALE;
    }
    void invalidate_all() noexcept {
        for (FeedState& state : states_) state = FeedState::STALE;
    }
    size_t instrument_count() const noexcept { return books_.size(); }
    const MarketDataBook* book(InstrumentId id) const noexcept {
        return id.valid() && id.get() < books_.size() ? &books_[id.get()] : nullptr;
    }
    uint64_t last_sequence(InstrumentId id) const noexcept { return sequences_.last(id); }
    bool sequence_initialized(InstrumentId id) const noexcept {
        return sequences_.has_last(id);
    }
    FeedState state(InstrumentId id) const noexcept {
        return id.valid() && id.get() < states_.size()
            ? states_[id.get()] : FeedState::STALE;
    }
    const FeedGatewayMetrics& metrics() const noexcept { return metrics_; }
};

#endif
