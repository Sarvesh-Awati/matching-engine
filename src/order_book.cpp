#include "orderbook/order_book.h"

namespace orderbook {

// The algorithm lives in the header as templates (see order_book.h).  These are
// the untraced versions, compiled once here.

AddResult OrderBook::add_order(Order order) {
    return add_order(order, NoTrace{});
}

Status OrderBook::cancel_order(OrderId id) {
    return cancel_order(id, NoTrace{});
}

// --- Query helpers ----------------------------------------------------------

std::vector<OrderBook::LevelInfo> OrderBook::top_bids(std::size_t depth) const {
    std::vector<LevelInfo> result;
    for (auto it = bids_.begin(); it != bids_.end() && result.size() < depth; ++it) {
        result.push_back({it->second.price(), it->second.total_quantity(), it->second.order_count()});
    }
    return result;
}

std::vector<OrderBook::LevelInfo> OrderBook::top_asks(std::size_t depth) const {
    std::vector<LevelInfo> result;
    for (auto it = asks_.begin(); it != asks_.end() && result.size() < depth; ++it) {
        result.push_back({it->second.price(), it->second.total_quantity(), it->second.order_count()});
    }
    return result;
}

} // namespace orderbook
