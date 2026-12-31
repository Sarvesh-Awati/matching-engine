# Order matching engine

An order matching engine in C++17 for a single instrument. It keeps the waiting buy and sell orders, and matches each new order by price first and arrival time second, the way most stock exchanges do.

It comes with a web page that replays every step of the algorithm. The page runs the same C++ code, compiled to WebAssembly. **[Try it here](https://sarvesh-awati.github.io/matching-engine/)**, or open `web/index.html` from a copy of this repository.

## How it works

**The book.** Each side is a sorted map (`std::map`) from price to price level. Buyers are sorted highest price first and sellers lowest price first, so the best price is always the first entry. Each price level holds its orders in a linked list (`std::list`), oldest first.

**Matching.** A new order looks at the best price on the other side.

1. If that price is not acceptable, matching stops. The levels are sorted, so every other price is worse.
2. Otherwise it trades with the oldest order at that price, for the smaller of the two quantities, at the waiting order's price.
3. Filled orders leave the queue, and empty price levels are deleted. Then it looks at the best price again.

Whatever is left of a limit order waits in the book. Whatever is left of a market order is cancelled.

**Cancelling.** A hash map from order id to the order's place in its list means a cancel never searches. `std::list` is used because its iterators stay valid when other orders are added or removed. The cost is that list nodes are scattered in memory, which is slower to read than an array.

| Operation | Cost |
|---|---|
| Add an order that does not trade | O(log m), for m price levels on that side |
| Each trade | O(1) on average |
| Cancel | O(1) on average |

Prices are whole numbers of ticks, not floating point, so comparing them is always exact.

**Tracing.** `add_order` and `cancel_order` accept an optional callable that receives each step. It is a template parameter, so when it is not used the compiler can remove it. The web page and the command line's `trace on` both use it.

## Build and test

Needs CMake 3.16 or newer and a C++17 compiler. The first build downloads Catch2 for the tests.

```bash
cmake -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

There are 29 tests. One runs 100,000 random operations through the engine and through a much simpler model that scans every order, and checks after each one that both have the same trades and the same book.

## Command line

```bash
./build/matching-engine < examples/demo.txt
```

Run it without a file to type orders yourself:

```
> sell 50 101
order 1: filled 0, waiting 50
> trace on
trace is on
> buy 20 102
  . best sell price is 101: acceptable
  . first in the queue at 101 is order 1 with 50
  . trade 20 at 101 (incoming has 0 left, order 1 has 30 left)
TRADE 20 at 101 (buy #2, sell #1)
order 2: filled 20
```

The other commands are `buy 20 market`, `cancel 1`, `book` and `help`.

## Speed

```bash
./build/benchmarks/orderbook_benchmark
```

Average time per operation on an Apple M5 laptop with 16 GB of memory, one thread, Apple clang 21, Release build. Each figure is the median of 9 rounds.

| Operation | Time | Per second |
|---|---|---|
| Add, no match, 1,000 price levels | 48 ns | 20.8 million |
| Cancel, 1,000 orders in the book | 16 ns | 61.1 million |
| Cancel, 100,000 orders in the book | 38 ns | 26.6 million |
| Cancel, 1,000,000 orders in the book | 198 ns | 5.1 million |
| Match, one full fill per order | 69 ns | 14.4 million |
| Mixed: 55% limit, 5% market, 40% cancel | 57 ns | 17.5 million |

A cancel does the same number of steps at every size. It most likely slows down in large books because the data no longer fits in the processor's cache. The orders are made up, and these are averages, so they do not show the slowest single operation or include any network time.

## Rebuilding the web page

`web/engine.js` is generated from the C++ code and kept in the repository so the page works without a build. After changing the engine, rebuild it with [Emscripten](https://emscripten.org/):

```bash
emcmake cmake -B build-web
cmake --build build-web
```

## Limits

One instrument, one thread, and everything is in memory, so the book is lost when the program ends. There are only limit and market orders, and a trader is not stopped from trading with themselves.
