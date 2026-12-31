#pragma once

#include "orderbook/types.h"

#include <cstdint>

namespace orderbook {

// ---------------------------------------------------------------------------
// Tracing: an optional running commentary of what the engine is doing.
//
// add_order() and cancel_order() accept any callable that takes an Event.
// The engine calls it after each step of the algorithm, when the book is in a
// consistent state, so a caller may inspect the book from inside the callback.
// It must not modify the book.
//
// The web page and the command line's "trace on" both use this, so what they
// show is the real matching code running, not a second copy of the algorithm.
//
// The callable is a template parameter, not a std::function.  With NoTrace,
// the compiler sees an empty inline function and can remove the calls.
// ---------------------------------------------------------------------------
enum class EventKind : std::uint8_t {
    SIDE_EMPTY,       // the opposite side has no orders left to match
    LEVEL_CROSSES,    // best opposite price is acceptable to the incoming order
    LEVEL_TOO_FAR,    // best opposite price is not acceptable: matching stops
    QUEUE_FRONT,      // picked the oldest order waiting at that price
    FILLED,           // a trade happened
    ORDER_REMOVED,    // the resting order was fully filled and left the book
    LEVEL_REMOVED,    // no orders left at that price, so the level was deleted
    LEVEL_CREATED,    // first order at this price, so a level was created
    RESTED,           // what was left of a limit order joined the queue
    REST_CANCELLED,   // what was left of a market order was thrown away
    CANCEL_FOUND,     // the id lookup gave the order's exact position
    CANCEL_UNLINKED   // the order was taken out of its queue
};

struct Event {
    EventKind kind;
    Side      book_side;          // side of the book being looked at or changed
    Price     price         = 0;  // price level involved
    OrderId   resting_id    = 0;  // order in the book, when one is involved
    Quantity  quantity      = 0;  // amount traded, rested, or cancelled
    Quantity  incoming_left = 0;  // still to fill on the incoming order
    Quantity  resting_left  = 0;  // still to fill on the resting order
};

struct NoTrace {
    void operator()(const Event&) const {}
};

} // namespace orderbook
