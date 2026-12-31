// Speed test.  Run a Release build on a quiet machine:
//
//   ./build/benchmarks/orderbook_benchmark
//
// Every input is generated before the clock starts, from a fixed seed, so each
// run does identical work.  Each figure is the median of several rounds, and
// is an average over all operations in a round.  It says nothing about the
// slowest single operation.

#include "orderbook/order_book.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <random>
#include <vector>

using namespace orderbook;

namespace {

constexpr int kRounds = 9;
std::uint64_t g_sink = 0; // printed at the end, so no work can be optimized away

struct Action {
    bool    cancel;
    Order   order; // only the id is used for a cancel
};

// Runs setup() untimed, then times work(state).  Returns median ns per operation.
template <typename Setup, typename Work>
double measure(std::size_t operations, Setup setup, Work work) {
    std::vector<double> results;
    for (int round = 0; round < kRounds + 1; ++round) {
        auto state = setup();
        const auto start = std::chrono::steady_clock::now();
        work(*state);
        const std::chrono::duration<double, std::nano> elapsed = std::chrono::steady_clock::now() - start;
        if (round > 0) results.push_back(elapsed.count() / static_cast<double>(operations)); // round 0 warms up
    }
    std::sort(results.begin(), results.end());
    return results[results.size() / 2];
}

void report(const char* name, double ns) {
    std::printf("  %-44s %8.1f ns   %6.2f million/s\n", name, ns, 1000.0 / ns);
}

// `count` buy orders that never match, spread at random over `levels` prices.
std::vector<Order> resting_bids(std::size_t count, int levels, unsigned seed) {
    std::mt19937 rng{seed};
    std::uniform_int_distribution<int> price{1, levels};
    std::vector<Order> orders;
    orders.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        orders.push_back({i + 1, Side::BUY, OrderType::LIMIT, price(rng), 10});
    }
    return orders;
}

std::unique_ptr<OrderBook> book_with(const std::vector<Order>& orders) {
    auto book = std::make_unique<OrderBook>();
    for (const Order& o : orders) book->add_order(o);
    return book;
}

void bench_add() {
    constexpr std::size_t n = 200'000;
    for (int levels : {10, 1'000}) {
        const auto orders = resting_bids(n, levels, 1);
        const double ns = measure(n, [] { return std::make_unique<OrderBook>(); },
                                  [&](OrderBook& book) {
                                      for (const Order& o : orders) g_sink += book.add_order(o).resting_qty;
                                  });
        char name[64];
        std::snprintf(name, sizeof name, "add, no match, %d price levels", levels);
        report(name, ns);
    }
}

// Cancel the same number of orders, in random order, from books of growing size.
void bench_cancel() {
    constexpr std::size_t cancels = 1'000;
    for (std::size_t size : {1'000u, 10'000u, 100'000u, 1'000'000u}) {
        const auto orders = resting_bids(size, 100, 2);
        std::vector<OrderId> ids;
        for (const Order& o : orders) ids.push_back(o.id);
        std::shuffle(ids.begin(), ids.end(), std::mt19937{3});
        ids.resize(cancels);

        const double ns = measure(cancels, [&] { return book_with(orders); },
                                  [&](OrderBook& book) {
                                      for (OrderId id : ids) g_sink += book.cancel_order(id) == Status::OK;
                                  });
        char name[64];
        std::snprintf(name, sizeof name, "cancel, %zu orders in the book", size);
        report(name, ns);
    }
}

// Each incoming sell fully fills exactly one waiting buy.
void bench_match() {
    constexpr std::size_t n = 200'000;
    const auto orders = resting_bids(n, 100, 4);
    const double ns = measure(n, [&] { return book_with(orders); },
                              [&](OrderBook& book) {
                                  for (std::size_t i = 0; i < n; ++i) {
                                      g_sink += book.add_order({n + i + 1, Side::SELL, OrderType::MARKET, 0, 10})
                                                    .trades.size();
                                  }
                              });
    report("match, one full fill per incoming order", ns);
}

// 55% limit orders around a middle price, 5% market orders, 40% cancels of a
// recent order.  Invented proportions, not real exchange data.
void bench_mixed() {
    constexpr std::size_t n = 1'000'000;
    std::mt19937 rng{5};
    std::uniform_int_distribution<int> percent{1, 100}, offset{-10, 50}, quantity{1, 100}, back{0, 999};
    std::vector<Action> actions;
    actions.reserve(n);
    OrderId next_id = 1;
    for (std::size_t i = 0; i < n; ++i) {
        const int p = percent(rng);
        if (p <= 40 && next_id > 1'000) {
            actions.push_back({true, {next_id - 1 - static_cast<OrderId>(back(rng)), Side::BUY, OrderType::LIMIT, 0, 0}});
            continue;
        }
        const Side side = rng() % 2 ? Side::BUY : Side::SELL;
        const bool is_market = p > 95;
        // Mostly on the passive side of 10000, sometimes far enough to trade.
        const Price price = side == Side::BUY ? 10'000 - offset(rng) : 10'000 + offset(rng);
        actions.push_back({false, {next_id++, side, is_market ? OrderType::MARKET : OrderType::LIMIT,
                                   is_market ? 0 : price, static_cast<Quantity>(quantity(rng))}});
    }

    std::size_t trades = 0, left = 0;
    const double ns = measure(n, [] { return std::make_unique<OrderBook>(); },
                              [&](OrderBook& book) {
                                  trades = 0;
                                  for (const Action& a : actions) {
                                      if (a.cancel) g_sink += book.cancel_order(a.order.id) == Status::OK;
                                      else trades += book.add_order(a.order).trades.size();
                                  }
                                  left = book.order_count();
                              });
    report("mixed: add, match and cancel", ns);
    std::printf("    (%zu operations made %zu trades and left %zu orders waiting)\n", n, trades, left);
}

} // namespace

int main() {
#ifndef NDEBUG
    std::puts("WARNING: this is not a Release build, so these numbers are too slow.\n");
#endif
    std::printf("Average time per operation, median of %d rounds, one thread\n\n", kRounds);
    bench_add();
    bench_cancel();
    bench_match();
    bench_mixed();
    std::printf("\n(checksum %llu)\n", static_cast<unsigned long long>(g_sink));
    return 0;
}
