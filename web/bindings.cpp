// The bridge between the web page and the engine.
//
// Each call runs the real engine with a trace that copies the book after every
// step, and returns the whole run as JSON.  The page only draws what it gets
// back; it has no matching logic of its own.

#include "orderbook/order_book.h"

#include <string>

using namespace orderbook;

namespace {

OrderBook   g_book;
OrderId     g_next_id = 1;
std::string g_reply; // keeps the returned text alive until the next call

const char* name(EventKind kind) {
    switch (kind) {
        case EventKind::SIDE_EMPTY:      return "SIDE_EMPTY";
        case EventKind::LEVEL_CROSSES:   return "LEVEL_CROSSES";
        case EventKind::LEVEL_TOO_FAR:   return "LEVEL_TOO_FAR";
        case EventKind::QUEUE_FRONT:     return "QUEUE_FRONT";
        case EventKind::FILLED:          return "FILLED";
        case EventKind::ORDER_REMOVED:   return "ORDER_REMOVED";
        case EventKind::LEVEL_REMOVED:   return "LEVEL_REMOVED";
        case EventKind::LEVEL_CREATED:   return "LEVEL_CREATED";
        case EventKind::RESTED:          return "RESTED";
        case EventKind::REST_CANCELLED:  return "REST_CANCELLED";
        case EventKind::CANCEL_FOUND:    return "CANCEL_FOUND";
        case EventKind::CANCEL_UNLINKED: return "CANCEL_UNLINKED";
    }
    return "";
}

template <typename Number>
std::string field(const char* key, Number value) {
    return std::string{"\""} + key + "\":" + std::to_string(value);
}

std::string side_json(Side side) {
    std::string out = "[";
    g_book.for_each_level(side, [&](const PriceLevel& level) {
        if (out.size() > 1) out += ",";
        out += "{" + field("price", level.price()) + "," + field("total", level.total_quantity()) + ",\"orders\":[";
        bool first = true;
        for (const Order& o : level) {
            if (!first) out += ",";
            first = false;
            out += "{" + field("id", o.id) + "," + field("quantity", o.remaining_qty) + "}";
        }
        out += "]}";
    });
    return out + "]";
}

std::string book_json() {
    return "{\"bids\":" + side_json(Side::BUY) + ",\"asks\":" + side_json(Side::SELL) + "}";
}

// A trace that turns each event into one JSON step.
struct StepRecorder {
    std::string json;

    void operator()(const Event& e) {
        if (!json.empty()) json += ",";
        json += std::string{"{\"kind\":\""} + name(e.kind) + "\",\"side\":\"" + to_string(e.book_side) + "\"," +
                field("price", e.price) + "," + field("restingId", e.resting_id) + "," +
                field("quantity", e.quantity) + "," + field("incomingLeft", e.incoming_left) + "," +
                field("restingLeft", e.resting_left) + ",\"book\":" + book_json() + "}";
    }
};

const char* reply(std::string text) {
    g_reply = std::move(text);
    return g_reply.c_str();
}

} // namespace

// Numbers arrive as doubles because that is what JavaScript has.  The page
// only allows whole numbers small enough to be exact.
extern "C" {

const char* engine_add(int is_buy, int is_market, double price, double quantity) {
    const Order order{g_next_id++, is_buy ? Side::BUY : Side::SELL,
                      is_market ? OrderType::MARKET : OrderType::LIMIT,
                      is_market ? 0 : static_cast<Price>(price), static_cast<Quantity>(quantity)};
    StepRecorder steps;
    const AddResult r = g_book.add_order(order, steps);

    std::string trades;
    for (const Trade& t : r.trades) {
        if (!trades.empty()) trades += ",";
        trades += "{" + field("buyId", t.buy_order_id) + "," + field("sellId", t.sell_order_id) + "," +
                  field("price", t.price) + "," + field("quantity", t.quantity) + "}";
    }
    return reply("{\"status\":\"" + to_string(r.status) + "\"," + field("id", order.id) + "," +
                 field("filled", r.filled_qty) + "," + field("resting", r.resting_qty) + "," +
                 field("cancelled", r.cancelled_qty) + ",\"trades\":[" + trades + "],\"steps\":[" +
                 steps.json + "],\"book\":" + book_json() + "}");
}

const char* engine_cancel(double id) {
    StepRecorder steps;
    const Status s = g_book.cancel_order(static_cast<OrderId>(id), steps);
    return reply("{\"status\":\"" + to_string(s) + "\",\"steps\":[" + steps.json + "],\"book\":" + book_json() + "}");
}

const char* engine_book() { return reply(book_json()); }

void engine_reset() {
    g_book = OrderBook{};
    g_next_id = 1;
}

} // extern "C"
