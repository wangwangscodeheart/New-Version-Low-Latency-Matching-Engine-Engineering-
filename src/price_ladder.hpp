#ifndef PRICE_LADDER_HPP
#define PRICE_LADDER_HPP

#include "order.hpp"
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <utility>
#include <vector>
#include <stdexcept>

class OrderBook;

// Hybrid price index: dense O(1) lookup inside a configured range, with the
// caller falling back to std::map for prices outside that range.
struct PriceLadderConfig {
    int64_t min_price = 900000;
    int64_t max_price = 2100000;
    int64_t tick = 100; // PRICE_SCALE=10000 -> 0.01

    bool operator==(const PriceLadderConfig& other) const noexcept {
        return min_price == other.min_price && max_price == other.max_price &&
               tick == other.tick;
    }
};

class PriceLadder {
private:
    int64_t min_price_;
    int64_t max_price_;
    int64_t tick_;
    std::vector<LimitLevel*> levels_;

    struct EmptyForMove {};

    // A valid ladder always has at least one slot. The single staging slot is
    // constant-size, independent of the source range, and gives the moved-from
    // ladder a valid one-slot empty configuration. The separate tag parameter
    // keeps configuration brace-initialization unambiguous.
    PriceLadder(EmptyForMove, const PriceLadderConfig& config)
        : min_price_(config.min_price), max_price_(config.max_price),
          tick_(config.tick), levels_(size_t{1}, nullptr) {}

    void swap_with(PriceLadder& other) noexcept {
        levels_.swap(other.levels_);
        other.min_price_ = 0;
        other.max_price_ = 0;
        other.tick_ = 1;
    }
    friend class OrderBook;

    static size_t level_count(const PriceLadderConfig& config) {
        if (!valid_config(config)) {
            throw std::invalid_argument("Invalid price ladder configuration");
        }
        return static_cast<size_t>((config.max_price - config.min_price) / config.tick) + size_t{1};
    }

public:
    // Shared with snapshot validation. A representable signed span also makes
    // the existing bounds-checked lookup offsets safe without hot-path changes.
    static bool valid_config(const PriceLadderConfig& config) noexcept {
        if (config.tick <= 0 || config.max_price < config.min_price) return false;
        if (config.min_price < 0 &&
            config.max_price > std::numeric_limits<int64_t>::max() + config.min_price) return false;
        const int64_t span = config.max_price - config.min_price;
        if (span % config.tick != 0) return false;
        const uint64_t steps = static_cast<uint64_t>(span / config.tick);
        // A temporary vector can allocate an iterator proxy inside its noexcept
        // default constructor on MSVC Debug. Query only the allocator instead.
        using Levels = std::vector<LimitLevel*>;
        using Allocator = Levels::allocator_type;
        const Allocator allocator;
        const size_t allocation_limit = std::allocator_traits<Allocator>::max_size(allocator);
        constexpr size_t difference_limit =
            static_cast<size_t>(std::numeric_limits<Levels::difference_type>::max())
#if defined(__GLIBCXX__)
            / sizeof(LimitLevel*) // libstdc++ bounds the byte distance, not element count.
#endif
            ;
        const size_t limit = allocation_limit < difference_limit ? allocation_limit : difference_limit;
        return steps < limit;
    }

    explicit PriceLadder(const PriceLadderConfig& config = {})
        : min_price_(config.min_price), max_price_(config.max_price), tick_(config.tick),
          levels_(level_count(config), nullptr) {}

    // Staging construction can allocate (Debug proxy and one pointer slot);
    // the source is unchanged if it throws. Commit is a no-throw swap and
    // leaves the source with a consistent valid one-slot empty ladder.
    PriceLadder(PriceLadder&& other)
        : PriceLadder(EmptyForMove{}, other.config()) {
        swap_with(other);
    }
    PriceLadder& operator=(PriceLadder&&) = delete;

    LimitLevel* find(int64_t price) const {
        if (price < min_price_ || price > max_price_) return nullptr;
        const int64_t offset = price - min_price_;
        if (offset % tick_ != 0) return nullptr;
        return levels_[static_cast<size_t>(offset / tick_)];
    }

    void set(int64_t price, LimitLevel* level) {
        if (price < min_price_ || price > max_price_) return;
        const int64_t offset = price - min_price_;
        if (offset % tick_ == 0) levels_[static_cast<size_t>(offset / tick_)] = level;
    }

    void clear(int64_t price) { set(price, nullptr); }
    size_t size() const { return levels_.size(); }
    bool contains_price(int64_t price) const noexcept {
        if (price < min_price_ || price > max_price_) return false;
        return (price - min_price_) % tick_ == 0;
    }
    size_t active_count() const noexcept {
        size_t count = 0;
        for (const LimitLevel* level : levels_) {
            if (level) ++count;
        }
        return count;
    }
    PriceLadderConfig config() const noexcept {
        return PriceLadderConfig{min_price_, max_price_, tick_};
    }
};

#endif
