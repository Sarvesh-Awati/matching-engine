// Matching tests: price-time priority, partial fills, market orders, cancel
// after partial fill, and tracing.

#include <catch2/catch_test_macros.hpp>
#include "orderbook/order_book.h"

#include <vector>

using namespace orderbook;

namespace {

Order limit(OrderId id, Side side, Price price, Quantity qty) {
    return {id, side, OrderType::LIMIT, price, qty};
}
Order market(OrderId id, Side side, Quantity qty) {
    return {id, side, OrderType::MARKET, 0, qty};
}
void require_trade(const Trade& t, OrderId buy, OrderId sell, Price price, Quantity qty) {
    REQUIRE(t.buy_order_id == buy);
    REQUIRE(t.sell_order_id == sell);
    REQUIRE(t.price == price);
    REQUIRE(t.quantity == qty);
}

} // namespace

// ── Basic matching ──────────────────────────────────────────────────────────

TEST_CASE("Equal price and quantity fills both orders", "[matching]") {
    OrderBook book;
    book.add_order(limit(1, Side::SELL, 100, 10));
    auto r = book.add_order(limit(2, Side::BUY, 100, 10));

    REQUIRE(r.status == Status::OK);
    REQUIRE(r.trades.size() == 1);
    require_trade(r.trades[0], 2, 1, 100, 10);
    REQUIRE(r.filled_qty == 10);
    REQUIRE(r.resting_qty == 0);
    REQUIRE(book.empty());
    REQUIRE(book.top_asks().empty());
    REQUIRE(book.top_bids().empty());
}

TEST_CASE("Orders whose prices do not cross both rest", "[matching]") {
    OrderBook book;
    book.add_order(limit(1, Side::SELL, 101, 10));
    auto r = book.add_order(limit(2, Side::BUY, 100, 10));

    REQUIRE(r.trades.empty());
    REQUIRE(r.resting_qty == 10);
    REQUIRE(book.order_count() == 2);
}

TEST_CASE("A trade happens at the resting order's price", "[matching]") {
    OrderBook sells;
    sells.add_order(limit(1, Side::SELL, 100, 5));
    auto buy = sells.add_order(limit(2, Side::BUY, 105, 5));
    REQUIRE(buy.trades.size() == 1);
    require_trade(buy.trades[0], 2, 1, 100, 5);

    OrderBook bids;
    bids.add_order(limit(1, Side::BUY, 105, 5));
    auto sell = bids.add_order(limit(2, Side::SELL, 100, 5));
    REQUIRE(sell.trades.size() == 1);
    require_trade(sell.trades[0], 1, 2, 105, 5);
}

// ── Priority ────────────────────────────────────────────────────────────────

TEST_CASE("Price priority: a buy takes the lowest ask first", "[priority]") {
    OrderBook book;
    book.add_order(limit(1, Side::SELL, 102, 5));
    book.add_order(limit(2, Side::SELL, 100, 5));
    book.add_order(limit(3, Side::SELL, 101, 5));

    auto r = book.add_order(limit(4, Side::BUY, 102, 12));
    REQUIRE(r.trades.size() == 3);
    require_trade(r.trades[0], 4, 2, 100, 5);
    require_trade(r.trades[1], 4, 3, 101, 5);
    require_trade(r.trades[2], 4, 1, 102, 2);
}

TEST_CASE("Price priority: a sell takes the highest bid first", "[priority]") {
    OrderBook book;
    book.add_order(limit(1, Side::BUY, 98, 5));
    book.add_order(limit(2, Side::BUY, 100, 5));

    auto r = book.add_order(limit(3, Side::SELL, 98, 7));
    REQUIRE(r.trades.size() == 2);
    require_trade(r.trades[0], 2, 3, 100, 5);
    require_trade(r.trades[1], 1, 3, 98, 2);
}

TEST_CASE("Time priority: the oldest order at a price fills first", "[priority]") {
    OrderBook book;
    book.add_order(limit(7, Side::SELL, 100, 5));
    book.add_order(limit(3, Side::SELL, 100, 5)); // lower id, but arrived later

    auto r = book.add_order(limit(9, Side::BUY, 100, 6));
    REQUIRE(r.trades.size() == 2);
    require_trade(r.trades[0], 9, 7, 100, 5);
    require_trade(r.trades[1], 9, 3, 100, 1);
}

TEST_CASE("A partly filled resting order keeps its place in the queue", "[priority]") {
    OrderBook book;
    book.add_order(limit(1, Side::SELL, 100, 10));
    book.add_order(limit(2, Side::SELL, 100, 10));
    book.add_order(limit(3, Side::BUY, 100, 4)); // leaves 6 on order 1

    auto r = book.add_order(limit(4, Side::BUY, 100, 7));
    REQUIRE(r.trades.size() == 2);
    require_trade(r.trades[0], 4, 1, 100, 6);
    require_trade(r.trades[1], 4, 2, 100, 1);
}

// ── Partial fills ───────────────────────────────────────────────────────────

TEST_CASE("The unfilled part of a limit order rests at its own price", "[partial]") {
    OrderBook book;
    book.add_order(limit(1, Side::SELL, 100, 4));
    auto r = book.add_order(limit(2, Side::BUY, 101, 10));

    REQUIRE(r.filled_qty == 4);
    REQUIRE(r.resting_qty == 6);
    REQUIRE(book.top_asks().empty());
    auto bids = book.top_bids();
    REQUIRE(bids.size() == 1);
    REQUIRE(bids[0].price == 101);
    REQUIRE(bids[0].total_qty == 6);
}

TEST_CASE("Matching stops at the limit price", "[partial]") {
    OrderBook book;
    book.add_order(limit(1, Side::SELL, 100, 5));
    book.add_order(limit(2, Side::SELL, 103, 5));
    auto r = book.add_order(limit(3, Side::BUY, 102, 10));

    REQUIRE(r.trades.size() == 1);
    REQUIRE(r.resting_qty == 5);
    REQUIRE(book.has_order(2));
    REQUIRE(book.has_order(3));
}

// ── Market orders ───────────────────────────────────────────────────────────

TEST_CASE("A market order takes any price, best first", "[market]") {
    OrderBook book;
    book.add_order(limit(1, Side::SELL, 100, 5));
    book.add_order(limit(2, Side::SELL, 500, 5));

    auto r = book.add_order(market(3, Side::BUY, 8));
    REQUIRE(r.status == Status::OK);
    REQUIRE(r.trades.size() == 2);
    require_trade(r.trades[0], 3, 1, 100, 5);
    require_trade(r.trades[1], 3, 2, 500, 3);
}

TEST_CASE("The unfilled part of a market order never rests", "[market]") {
    OrderBook book;
    book.add_order(limit(1, Side::BUY, 100, 5));
    auto r = book.add_order(market(2, Side::SELL, 8));

    REQUIRE(r.status == Status::OK);
    REQUIRE(r.filled_qty == 5);
    REQUIRE(r.cancelled_qty == 3);
    REQUIRE(r.resting_qty == 0);
    REQUIRE(book.empty());
}

TEST_CASE("A market order with nothing to match is rejected", "[market]") {
    OrderBook book;
    book.add_order(limit(1, Side::BUY, 100, 5)); // same side, so no help
    auto r = book.add_order(market(2, Side::BUY, 5));

    REQUIRE(r.status == Status::REJECTED_MARKET_NO_LIQUIDITY);
    REQUIRE(r.trades.empty());
    REQUIRE(book.order_count() == 1);
}

// ── Cancel and ids after matching ───────────────────────────────────────────

TEST_CASE("Cancelling from the middle of a queue keeps the others in order", "[cancel]") {
    OrderBook book;
    book.add_order(limit(1, Side::SELL, 100, 5));
    book.add_order(limit(2, Side::SELL, 100, 5));
    book.add_order(limit(3, Side::SELL, 100, 5));
    REQUIRE(book.cancel_order(2) == Status::OK);

    auto r = book.add_order(limit(4, Side::BUY, 100, 10));
    REQUIRE(r.trades.size() == 2);
    REQUIRE(r.trades[0].sell_order_id == 1);
    REQUIRE(r.trades[1].sell_order_id == 3);
}

TEST_CASE("A partly filled order can be cancelled, a filled one cannot", "[cancel]") {
    OrderBook book;
    book.add_order(limit(1, Side::SELL, 100, 10));
    book.add_order(limit(2, Side::BUY, 100, 4));

    REQUIRE(book.cancel_order(2) == Status::REJECTED_UNKNOWN_ID); // filled
    REQUIRE(book.top_asks()[0].total_qty == 6);
    REQUIRE(book.cancel_order(1) == Status::OK);
    REQUIRE(book.cancel_order(1) == Status::REJECTED_UNKNOWN_ID);
    REQUIRE(book.empty());
}

TEST_CASE("A rejected duplicate id does not trade", "[cancel]") {
    OrderBook book;
    book.add_order(limit(1, Side::SELL, 100, 10));
    auto r = book.add_order(limit(1, Side::BUY, 100, 10));

    REQUIRE(r.status == Status::REJECTED_DUPLICATE_ID);
    REQUIRE(r.trades.empty());
    REQUIRE(book.top_asks()[0].total_qty == 10);
}

// ── Tracing ─────────────────────────────────────────────────────────────────

TEST_CASE("Trace reports each step of a match in order", "[trace]") {
    OrderBook book;
    book.add_order(limit(1, Side::SELL, 100, 5));
    book.add_order(limit(2, Side::SELL, 102, 5));

    std::vector<EventKind> seen;
    book.add_order(limit(3, Side::BUY, 101, 8),
                   [&](const Event& e) { seen.push_back(e.kind); });

    const std::vector<EventKind> expected{
        EventKind::LEVEL_CROSSES, EventKind::QUEUE_FRONT,   EventKind::FILLED,
        EventKind::ORDER_REMOVED, EventKind::LEVEL_REMOVED, EventKind::LEVEL_TOO_FAR,
        EventKind::LEVEL_CREATED, EventKind::RESTED};
    REQUIRE(seen == expected);
}

TEST_CASE("Trace reports each step of a cancel in order", "[trace]") {
    OrderBook book;
    book.add_order(limit(1, Side::BUY, 100, 5));

    std::vector<EventKind> seen;
    book.cancel_order(1, [&](const Event& e) { seen.push_back(e.kind); });

    const std::vector<EventKind> expected{
        EventKind::CANCEL_FOUND, EventKind::CANCEL_UNLINKED, EventKind::LEVEL_REMOVED};
    REQUIRE(seen == expected);
}
