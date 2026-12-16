#pragma once

// Test executables only. Do not change the allocator, STL or iterator checks.
#include "market_data_book.hpp"
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(_MSVC_STL_VERSION) && _ITERATOR_DEBUG_LEVEL != 0
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace fault_boundary {
enum class Domain { all, hash_construction, slot_publication };
struct Counts { std::size_t raw = 0, metadata = 0; };
struct Observation {
    bool threw, hit;
    std::size_t allocations; // Eligible allocation attempts, including the failure.
    Counts counts;
};

#if defined(_MSVC_STL_VERSION) && _ITERATOR_DEBUG_LEVEL != 0
// In this STL, _Hash_vec(allocator) and string(string&&) call _Alloc_proxy
// under noexcept. Identify the actual return sites in THIS process, not an
// allocation size, a failpoint number, a fixed stack depth or a PDB name.
inline constexpr bool debug_proxies = true;
using Sequences = std::unordered_map<std::uint32_t, std::uint64_t>;
using Orders = std::unordered_map<std::uint64_t, MarketDataOrder>;
// Fail closed if an STL update makes an excluded constructor throwable.
static_assert(std::is_nothrow_constructible_v<std::_Hash_vec<Sequences::_Aliter>, const Sequences::allocator_type&>);
static_assert(std::is_nothrow_constructible_v<std::_Hash_vec<Orders::_Aliter>, const Orders::allocator_type&>);
static_assert(std::is_nothrow_constructible_v<std::_Hash_vec<Orders::_Aliter>, Orders::_Aliter&&>);
static_assert(std::is_nothrow_move_constructible_v<std::string>);
struct Trace {
    void* pc[16]{};
    unsigned count = 0;
};
struct Sample {
    Trace traces[4];
    unsigned count = 0;
};
inline thread_local Sample* recording = nullptr;

template<class Action>
Sample sample(Action action) {
    Sample result{};
    recording = &result;
    struct Reset { ~Reset() { recording = nullptr; } } reset;
    action();
    return result;
}

struct Sites {
    unsigned depth = 0;
    void* proxy = nullptr;
    void* string_move = nullptr;
    void* sequence = nullptr;
    void* orders = nullptr;
    void* orders_move = nullptr;

    void* caller(const Trace& trace) const noexcept {
        return trace.count > depth && trace.pc[depth - 1] == proxy ? trace.pc[depth] : nullptr;
    }
    void* identify(const Sample& s, unsigned expected) const {
        if (s.count != expected) throw std::runtime_error("unexpected MSVC allocation profile");
        void* site = nullptr;
        for (unsigned i = 0; i < s.count; ++i) {
            if (auto pc = caller(s.traces[i])) {
                if (site) throw std::runtime_error("ambiguous MSVC proxy site");
                site = pc;
            }
        }
        if (!site) throw std::runtime_error("missing MSVC proxy site");
        return site;
    }
    Sites() {
        // These two distinct noexcept constructors share _Alloc_proxy and
        // diverge immediately above it. Throwing copies take a different path.
        std::string source("AAPL");
        const auto a = sample([] { std::vector<int> v; });
        const auto b = sample([&] { std::string moved(std::move(source)); });
        const auto& x = a.traces[0];
        const auto& y = b.traces[0];
        while (depth < x.count && depth < y.count && x.pc[depth] == y.pc[depth]) ++depth;
        if (!depth || depth == x.count || depth == y.count)
            throw std::runtime_error("cannot identify MSVC proxy caller");
        proxy = x.pc[depth - 1];
        string_move = identify(b, 1);
        sequence = identify(sample([] { Sequences m; }), 4);
        orders = identify(sample([] { Orders m; }), 4);
        Orders empty;
        orders_move = identify(sample([&] { Orders moved(std::move(empty)); }), 4);
        const auto copy = sample([&] { std::string name(source); });
        const auto counted = sample([] { std::vector<int> v(std::size_t{0}); });
        if (a.count != 1 || copy.count != 1 || counted.count != 1 ||
            caller(copy.traces[0]) || caller(counted.traces[0]))
            throw std::runtime_error("throwing allocation misclassified as noexcept");
    }
};

struct Scan {
    inline static thread_local Scan* active = nullptr;
    const Domain domain;
    const Sites* sites = nullptr;
    Counts counts;

    explicit Scan(Domain value) : domain(value) {
        if (active) throw std::logic_error("nested allocation injection");
        if (domain != Domain::all) {
            static const Sites calibrated;
            sites = &calibrated;
        }
        active = this;
    }
    ~Scan() { active = nullptr; }
    Scan(const Scan&) = delete;
    Scan& operator=(const Scan&) = delete;
};

inline bool observe(bool armed) noexcept {
    auto* scan = Scan::active;
    if (!recording) {
        if (!armed || !scan) return false;
        ++scan->counts.raw;
        if (!scan->sites) return false;
    }
    Trace trace;
    trace.count = CaptureStackBackTrace(0, 16, trace.pc, nullptr);
    if (recording) {
        if (recording->count < 4) recording->traces[recording->count] = trace;
        ++recording->count;
        return false;
    }
    const auto& sites = *scan->sites;
    const auto pc = sites.caller(trace);
    const bool intrinsic = scan->domain == Domain::slot_publication ? pc == sites.string_move :
        pc == sites.sequence || pc == sites.orders || pc == sites.orders_move;
    if (intrinsic) ++scan->counts.metadata;
    return intrinsic;
}
#else
inline constexpr bool debug_proxies = false;
struct Scan {
    explicit Scan(Domain) noexcept {}
    Counts counts;
};
inline bool observe(bool) noexcept { return false; }
#endif

inline Counts verify(Counts counts, std::size_t attempted) {
#if defined(_MSVC_STL_VERSION) && _ITERATOR_DEBUG_LEVEL != 0
    if (counts.raw != attempted + counts.metadata)
        throw std::runtime_error("unaccounted allocation in injection window");
#else
    counts.raw = attempted;
#endif
    return counts;
}
} // namespace fault_boundary
