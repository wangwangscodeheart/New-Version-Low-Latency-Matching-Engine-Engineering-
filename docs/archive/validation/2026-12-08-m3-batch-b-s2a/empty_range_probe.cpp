#include "order.hpp"
#include <iterator>
#include <type_traits>

struct MoveOnly {
    inline static int constructions = 0;
    MoveOnly() = delete;
    MoveOnly(OrderId, PrioritySequence, Side, Price, Quantity) { ++constructions; }
    MoveOnly(const MoveOnly&) = delete;
    MoveOnly(MoveOnly&&) noexcept = default;
};

template<class T>
bool verify_empty_range() {
    using Iterator = typename std::vector<T>::iterator;
    std::vector<T> values(std::make_move_iterator(Iterator{}),
                          std::make_move_iterator(Iterator{}));
    values.reserve(2);
    values.emplace_back(OrderId(0), PrioritySequence(0), Side::BUY, Price(0), Quantity(0));
    return values.size() == 1;
}

int main() {
    static_assert(!std::is_default_constructible_v<Order>);
    static_assert(!std::is_copy_constructible_v<MoveOnly>);
    return verify_empty_range<Order>() && verify_empty_range<MoveOnly>() && MoveOnly::constructions == 1 ? 0 : 1;
}
