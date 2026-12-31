// Randomized test: run the engine next to a deliberately simple model that
// scans every order each time.  The model is slow but easy to check by eye.
// After every operation both must agree on trades, statuses, and the book.

#include <catch2/catch_test_macros.hpp>
#include "orderbook/order_book.h"

#include <algorithm>
#include <random>
#include <vector>

using namespace orderbook;

namespace {

class SimpleModel {
public:
    AddResult add(Order in) {
        if (in.remaining_qty == 0) return {Status::REJECTED_ZERO_QUANTITY};
        if (find(in.id) != orders_.end()) return {Status::REJECTED_DUPLICATE_ID};

        AddResult r{Status::OK};
        while (in.remaining_qty > 0) {
            // orders_ is in arrival order, so a strict comparison keeps the
            // earliest order among those with the same price.
            auto best = orders_.end();
            for (auto it = orders_.begin(); it != orders_.end(); ++it) {
                if (it->side == in.side) continue;
                if (in.type == OrderType::LIMIT) {
                    if (in.side == Side::BUY && it->price > in.price) continue;
                    if (in.side == Side::SELL && it->price < in.price) continue;
                }
                if (best == orders_.end() ||
                    (in.side == Side::BUY ? it->price < best->price : it->price > best->price)) {
                    best = it;
                }
            }
            if (best == orders_.end()) break;

            const Quantity q = std::min(in.remaining_qty, best->remaining_qty);
            const bool buying = in.side == Side::BUY;
            r.trades.push_back({buying ? in.id : best->id, buying ? best->id : in.id, best->price, q});
            r.filled_qty += q;
            in.remaining_qty -= q;
            best->remaining_qty -= q;
            if (best->remaining_qty == 0) orders_.erase(best);
        }
        if (in.remaining_qty > 0) {
            if (in.type == OrderType::LIMIT) {
                r.resting_qty = in.remaining_qty;
                orders_.push_back(in);
            } else {
                r.cancelled_qty = in.remaining_qty;
                if (r.trades.empty()) r.status = Status::REJECTED_MARKET_NO_LIQUIDITY;
            }
        }
        return r;
    }

    Status cancel(OrderId id) {
        auto it = find(id);
        if (it == orders_.end()) return Status::REJECTED_UNKNOWN_ID;
        orders_.erase(it);
        return Status::OK;
    }

    // One side of the book in matching order: best price, then arrival.
    std::vector<Order> side(Side s) const {
        std::vector<Order> out;
        for (const Order& o : orders_) if (o.side == s) out.push_back(o);
        std::stable_sort(out.begin(), out.end(), [s](const Order& a, const Order& b) {
            return s == Side::BUY ? a.price > b.price : a.price < b.price;
        });
        return out;
    }

private:
    std::vector<Order>::iterator find(OrderId id) {
        return std::find_if(orders_.begin(), orders_.end(),
                            [id](const Order& o) { return o.id == id; });
    }
    std::vector<Order> orders_;
};

bool same_trades(const std::vector<Trade>& a, const std::vector<Trade>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const Trade& x, const Trade& y) {
        return x.buy_order_id == y.buy_order_id && x.sell_order_id == y.sell_order_id &&
               x.price == y.price && x.quantity == y.quantity;
    });
}

// Also checks the engine's own bookkeeping: no empty levels, and cached level
// totals equal to the sum of the orders in them.
bool same_side(const OrderBook& book, const SimpleModel& model, Side s) {
    std::vector<Order> actual;
    bool consistent = true;
    book.for_each_level(s, [&](const PriceLevel& level) {
        Quantity total = 0;
        for (const Order& o : level) {
            consistent = consistent && o.price == level.price() && book.has_order(o.id);
            total += o.remaining_qty;
            actual.push_back(o);
        }
        consistent = consistent && !level.empty() && total == level.total_quantity();
    });
    const auto expected = model.side(s);
    return consistent &&
           std::equal(actual.begin(), actual.end(), expected.begin(), expected.end(),
                      [](const Order& x, const Order& y) {
                          return x.id == y.id && x.price == y.price &&
                                 x.remaining_qty == y.remaining_qty;
                      });
}

} // namespace

TEST_CASE("The engine agrees with a simple model on random orders", "[random]") {
    for (unsigned seed = 1; seed <= 20; ++seed) {
        std::mt19937 rng{seed};
        auto pick = [&rng](int low, int high) {
            return std::uniform_int_distribution<int>{low, high}(rng);
        };

        OrderBook book;
        SimpleModel model;
        OrderId next_id = 1;

        for (int step = 0; step < 5000; ++step) {
            INFO("seed " << seed << ", step " << step);
            const int action = pick(1, 100);

            if (action <= 30 && next_id > 1) {
                // Often an id that is already gone, which must be rejected.
                const auto newest = static_cast<int>(next_id);
                const auto id = static_cast<OrderId>(pick(std::max(1, newest - 60), newest));
                REQUIRE(book.cancel_order(id) == model.cancel(id));
            } else {
                Order o{};
                o.id = action > 98 && next_id > 1 ? next_id - 1 : next_id++; // some duplicates
                o.side = pick(0, 1) ? Side::BUY : Side::SELL;
                o.type = pick(1, 10) == 1 ? OrderType::MARKET : OrderType::LIMIT;
                o.price = o.type == OrderType::LIMIT ? pick(95, 105) : 0;
                o.remaining_qty = static_cast<Quantity>(pick(0, 20));

                const AddResult actual = book.add_order(o);
                const AddResult expected = model.add(o);
                REQUIRE(actual.status == expected.status);
                REQUIRE(same_trades(actual.trades, expected.trades));
                REQUIRE(actual.filled_qty == expected.filled_qty);
                REQUIRE(actual.resting_qty == expected.resting_qty);
                REQUIRE(actual.cancelled_qty == expected.cancelled_qty);
            }

            REQUIRE(same_side(book, model, Side::BUY));
            REQUIRE(same_side(book, model, Side::SELL));

            const auto bids = book.top_bids(1);
            const auto asks = book.top_asks(1);
            if (!bids.empty() && !asks.empty()) REQUIRE(bids[0].price < asks[0].price);
        }
    }
}
