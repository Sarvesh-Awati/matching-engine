// Command line for the matching engine.  Reads one command per line from
// standard input, so it works by hand or with a file:
//
//   ./matching-engine < examples/demo.txt

#include "orderbook/order_book.h"

#include <charconv>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include <unistd.h>

using namespace orderbook;

namespace {

constexpr const char* kHelp =
    "  buy  <quantity> <price>    buy at this price or lower\n"
    "  sell <quantity> <price>    sell at this price or higher\n"
    "  buy  <quantity> market     buy now at the best prices available\n"
    "  sell <quantity> market     sell now at the best prices available\n"
    "  cancel <order id>          remove a waiting order\n"
    "  book                       show the waiting orders\n"
    "  trace on|off               explain every step of the matching\n"
    "  help, quit\n"
    "Prices and quantities are whole numbers. Lines starting with # are ignored.\n";

// Accepts the whole string or nothing: "12x", "-5" and "" are all refused.
std::optional<std::uint64_t> parse_positive(const std::string& text) {
    constexpr std::uint64_t kMax = 1'000'000'000'000; // keeps level totals far from overflow
    std::uint64_t value = 0;
    const char* end = text.data() + text.size();
    const auto [ptr, error] = std::from_chars(text.data(), end, value);
    if (error != std::errc{} || ptr != end || value == 0 || value > kMax) return std::nullopt;
    return value;
}

std::string describe(const Event& e) {
    std::ostringstream out;
    const char* side = e.book_side == Side::BUY ? "buy" : "sell";
    switch (e.kind) {
        case EventKind::SIDE_EMPTY:
            out << "no " << side << " orders are waiting, so matching stops"; break;
        case EventKind::LEVEL_CROSSES:
            out << "best " << side << " price is " << e.price << ": acceptable"; break;
        case EventKind::LEVEL_TOO_FAR:
            out << "best " << side << " price is " << e.price << ": not acceptable, so matching stops"; break;
        case EventKind::QUEUE_FRONT:
            out << "first in the queue at " << e.price << " is order " << e.resting_id
                << " with " << e.resting_left; break;
        case EventKind::FILLED:
            out << "trade " << e.quantity << " at " << e.price << " (incoming has "
                << e.incoming_left << " left, order " << e.resting_id << " has "
                << e.resting_left << " left)"; break;
        case EventKind::ORDER_REMOVED:
            out << "order " << e.resting_id << " is filled and leaves the book"; break;
        case EventKind::LEVEL_REMOVED:
            out << "nothing is left at " << e.price << ", so that price level is deleted"; break;
        case EventKind::LEVEL_CREATED:
            out << "no " << side << " orders at " << e.price << " yet, so a price level is created"; break;
        case EventKind::RESTED:
            out << "remaining " << e.quantity << " joins the back of the queue at " << e.price; break;
        case EventKind::REST_CANCELLED:
            out << "remaining " << e.quantity << " is cancelled: market orders never wait"; break;
        case EventKind::CANCEL_FOUND:
            out << "id lookup finds order " << e.resting_id << " on the " << side << " side at "
                << e.price; break;
        case EventKind::CANCEL_UNLINKED:
            out << "order " << e.resting_id << " is taken out of its queue"; break;
    }
    return out.str();
}

void print_level(const PriceLevel& level) {
    std::cout << std::setw(10) << level.price() << std::setw(10) << level.total_quantity() << "   ";
    for (const Order& o : level) std::cout << " #" << o.id << "(" << o.remaining_qty << ")";
    std::cout << "\n";
}

void print_book(const OrderBook& book) {
    // Highest price at the top, so the best prices meet in the middle.
    std::vector<const PriceLevel*> asks;
    book.for_each_level(Side::SELL, [&](const PriceLevel& level) { asks.push_back(&level); });

    std::cout << "     price  quantity    orders, oldest first\n";
    for (auto it = asks.rbegin(); it != asks.rend(); ++it) print_level(**it);
    std::cout << "  ---- sells above, buys below ----\n";
    book.for_each_level(Side::BUY, print_level);
}

void print_result(OrderId id, const AddResult& r) {
    if (r.status != Status::OK) {
        std::cout << "order " << id << " " << to_string(r.status) << "\n";
        return;
    }
    for (const Trade& t : r.trades) {
        std::cout << "TRADE " << t.quantity << " at " << t.price << " (buy #" << t.buy_order_id
                  << ", sell #" << t.sell_order_id << ")\n";
    }
    std::cout << "order " << id << ": filled " << r.filled_qty;
    if (r.resting_qty) std::cout << ", waiting " << r.resting_qty;
    if (r.cancelled_qty) std::cout << ", cancelled " << r.cancelled_qty;
    std::cout << "\n";
}

class CommandLine {
public:
    // Returns false when it is time to quit.
    bool run(const std::string& line) {
        std::istringstream in{line};
        std::vector<std::string> words;
        for (std::string w; in >> w;) words.push_back(w);

        if (words.empty() || words[0][0] == '#') return true;
        const std::string& command = words[0];

        if (command == "quit" || command == "exit") return false;
        if (command == "help") {
            std::cout << kHelp;
        } else if (command == "book") {
            print_book(book_);
        } else if ((command == "buy" || command == "sell") && words.size() == 3) {
            add(command == "buy" ? Side::BUY : Side::SELL, words[1], words[2]);
        } else if (command == "cancel" && words.size() == 2) {
            cancel(words[1]);
        } else if (command == "trace" && words.size() == 2 && (words[1] == "on" || words[1] == "off")) {
            trace_ = words[1] == "on";
            std::cout << "trace is " << words[1] << "\n";
        } else {
            std::cout << "not understood: " << line << " (type help)\n";
        }
        return true;
    }

private:
    void add(Side side, const std::string& quantity, const std::string& price) {
        const bool is_market = price == "market";
        const auto qty = parse_positive(quantity);
        const auto limit = is_market ? std::optional<std::uint64_t>{0} : parse_positive(price);
        if (!qty || !limit) {
            std::cout << "quantity and price must be whole numbers from 1 to 1000000000000\n";
            return;
        }
        const Order order{next_id_++, side, is_market ? OrderType::MARKET : OrderType::LIMIT,
                          static_cast<Price>(*limit), *qty};
        print_result(order.id, trace_ ? book_.add_order(order, print_step) : book_.add_order(order));
    }

    void cancel(const std::string& text) {
        const auto id = parse_positive(text);
        if (!id) {
            std::cout << "order id must be a whole number\n";
            return;
        }
        const Status s = trace_ ? book_.cancel_order(*id, print_step) : book_.cancel_order(*id);
        if (s == Status::OK) std::cout << "order " << *id << " cancelled\n";
        else std::cout << to_string(s) << "\n";
    }

    static void print_step(const Event& e) { std::cout << "  . " << describe(e) << "\n"; }

    OrderBook book_;
    OrderId   next_id_ = 1;
    bool      trace_   = false;
};

} // namespace

int main() {
    const bool interactive = isatty(STDIN_FILENO) != 0;
    if (interactive) std::cout << "Order matching engine. Type help for the commands.\n";

    CommandLine cli;
    std::string line;
    while (true) {
        if (interactive) std::cout << "> " << std::flush;
        if (!std::getline(std::cin, line)) break;
        if (!interactive && !line.empty()) std::cout << "> " << line << "\n";
        if (!cli.run(line)) break;
    }
    return 0;
}
