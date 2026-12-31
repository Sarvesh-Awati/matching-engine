// Draws what the C++ engine reports. There is no matching logic here: every
// step and every picture of the book comes from the engine (see bindings.cpp).

const $ = (id) => document.getElementById(id);
const STEP_MS = 1800;

const MATCH_CODE = [
  "while (incoming has quantity left) {",
  "  if (other side is empty) stop",
  "  level = best price on the other side",
  "  if (level.price is not acceptable) stop",
  "  while (incoming has quantity left and level has orders) {",
  "    resting = oldest order in level",
  "    trade the smaller quantity, at level.price",
  "    if (resting is filled) remove it",
  "  }",
  "  if (level has no orders) delete level",
  "}",
  "if (limit order) wait at the back of the queue",
  "if (market order) cancel what is left",
];
const CANCEL_CODE = [
  "place = lookup[order id]",
  "take the order out of its queue",
  "if (level has no orders) delete level",
];

const EXAMPLES = [
  {
    name: "Best price first",
    setup: [["sell", 40, 103], ["sell", 30, 101], ["sell", 50, 102], ["buy", 40, 98]],
    run: ["buy", 60, 102],
  },
  {
    name: "Oldest order first",
    setup: [["sell", 30, 101], ["sell", 30, 101], ["sell", 30, 101], ["buy", 20, 99]],
    run: ["buy", 45, 101],
  },
  {
    name: "Partly filled, then waits",
    setup: [["buy", 25, 100], ["buy", 15, 99], ["sell", 40, 104]],
    run: ["sell", 60, 100],
  },
  {
    name: "Market order",
    setup: [["sell", 20, 101], ["sell", 20, 105], ["buy", 30, 98]],
    run: ["buy", 50, "market"],
  },
  {
    name: "Cancel",
    setup: [["buy", 20, 99], ["buy", 35, 99], ["buy", 10, 99], ["sell", 25, 101]],
    cancel: 2,
  },
];

let engine;
let run = null; // the action on screen: { cancel, order, frames, trades }
let index = 0;
let timer = null;
let trades = []; // trades from finished actions, newest first

// ── Talking to the engine ───────────────────────────────────────────────────

function add(side, quantity, price) {
  const market = price === "market";
  const reply = JSON.parse(engine.add(side === "buy" ? 1 : 0, market ? 1 : 0, market ? 0 : price, quantity));
  return { reply, order: { id: reply.id, side, quantity, price, market } };
}

function placeOrder(side, quantity, price) {
  finish();
  const before = JSON.parse(engine.book());
  const { reply, order } = add(side, quantity, price);
  const other = side === "buy" ? "sell" : "buy";
  const frames = [{
    book: before,
    left: quantity,
    title: `Order #${order.id} arrives`,
    text: `${side === "buy" ? "Buy" : "Sell"} ${quantity} ${order.market ? "at the best prices available" : `at ${price} or ${side === "buy" ? "lower" : "higher"}`}. It is compared with the waiting ${other} orders.`,
    lines: [0],
    tradeCount: 0,
  }];
  let tradeCount = 0;
  let left = quantity;
  for (const step of reply.steps) {
    if (step.kind === "FILLED") tradeCount += 1;
    if (!["LEVEL_CREATED", "RESTED", "REST_CANCELLED"].includes(step.kind)) left = step.incomingLeft;
    frames.push({ ...describeStep(step, order), step, book: step.book, left, tradeCount });
  }
  frames.push({ ...describeResult(reply, order), book: reply.book, left, lines: [], tradeCount });
  show({ order, frames, trades: reply.trades });
}

function cancelOrder(id) {
  finish();
  const before = JSON.parse(engine.book());
  const reply = JSON.parse(engine.cancel(id));
  const waiting = [...before.bids, ...before.asks].reduce((n, level) => n + level.orders.length, 0);
  const frames = [{ book: before, title: `Cancel order #${id}`, text: "The engine is given only the order's id.", lines: [0], tradeCount: 0 }];
  for (const step of reply.steps) {
    frames.push({ ...describeCancel(step, id, waiting), step, book: step.book, tradeCount: 0 });
  }
  frames.push({
    book: reply.book, title: "Done", lines: [], tradeCount: 0,
    text: `Order #${id} is gone. The other orders kept their places in the queue.`,
  });
  show({ cancel: true, frames, trades: [] });
}

// ── Explaining each step ────────────────────────────────────────────────────

function describeStep(step, order) {
  const buying = order.side === "buy";
  const other = buying ? "sell" : "buy";
  switch (step.kind) {
    case "SIDE_EMPTY":
      return { title: `No ${other} orders left`, lines: [1], text: "There is nobody to trade with, so matching stops." };
    case "LEVEL_CROSSES":
      return {
        title: `Check the best price: ${step.price}`, lines: [2, 3],
        text: `${step.price} is the ${buying ? "lowest price any seller wants" : "highest price any buyer offers"}. ` +
          (order.market ? "A market order accepts any price, so it can trade here." : `The order accepts ${order.price} or ${buying ? "lower" : "higher"}, so it can trade here.`),
      };
    case "LEVEL_TOO_FAR":
      return {
        title: `Check the best price: ${step.price}`, lines: [2, 3],
        text: `The order accepts ${order.price} or ${buying ? "lower" : "higher"}, so ${step.price} is not acceptable. Every other price is worse, so there is no need to look further.`,
      };
    case "QUEUE_FRONT":
      return {
        title: `Order #${step.restingId} is first in the queue`, lines: [5],
        text: `It has waited longest at ${step.price}, so it trades first. It has ${step.restingLeft} to trade, and the incoming order needs ${step.incomingLeft}.`,
      };
    case "FILLED":
      return {
        title: `Trade ${step.quantity} at ${step.price}`, lines: [6],
        text: `The trade uses the waiting order's price. The incoming order has ${step.incomingLeft} left, and order #${step.restingId} has ${step.restingLeft} left.` +
          (step.restingLeft > 0 ? " It keeps its place at the front of the queue." : ""),
      };
    case "ORDER_REMOVED":
      return { title: `Order #${step.restingId} is complete`, lines: [7], text: "It leaves the queue, and its id leaves the lookup." };
    case "LEVEL_REMOVED":
      return { title: `Nothing left at ${step.price}`, lines: [9], text: `The price is deleted from the book, so the next best ${other} price becomes the first one.` };
    case "LEVEL_CREATED":
      return { title: `Add price ${step.price} to the book`, lines: [11], text: `No ${order.side} orders were waiting at ${step.price}, so it gets a new queue in its sorted place.` };
    case "RESTED":
      return { title: `The remaining ${step.quantity} waits`, lines: [11], text: `Order #${order.id} joins the back of the queue at ${step.price}, and its place is saved in the lookup.` };
    case "REST_CANCELLED":
      return { title: `The remaining ${step.quantity} is cancelled`, lines: [12], text: "A market order has no price to wait at, so it never stays in the book." };
    default:
      return { title: step.kind, lines: [], text: "" };
  }
}

function describeCancel(step, id, waiting) {
  switch (step.kind) {
    case "CANCEL_FOUND":
      return {
        title: `Found order #${id}`, lines: [0],
        text: `One lookup gives its side, price and exact place in the queue. ${waiting === 1 ? "It is the only order waiting." : `None of the other ${waiting - 1} waiting orders were checked.`}`,
      };
    case "CANCEL_UNLINKED":
      return { title: "Take it out of the queue", lines: [1], text: "The queue is a linked list, so only its neighbours change. Nothing else moves." };
    case "LEVEL_REMOVED":
      return { title: `Nothing left at ${step.price}`, lines: [2], text: "It was the last order there, so the price is deleted from the book." };
    default:
      return { title: step.kind, lines: [], text: "" };
  }
}

function describeResult(reply, order) {
  const parts = [`Order #${order.id} traded ${reply.filled} of ${order.quantity}.`];
  if (reply.resting) parts.push(`${reply.resting} is waiting in the book.`);
  if (reply.cancelled) parts.push(`${reply.cancelled} was cancelled.`);
  return { title: "Done", text: parts.join(" ") };
}

// ── Moving through the steps ────────────────────────────────────────────────

function show(next) {
  run = next;
  index = 0;
  play();
  // On a phone the form is above the book, so bring the book into view.
  if (matchMedia("(max-width: 820px)").matches) document.querySelector(".book").scrollIntoView();
}

function play() {
  stop();
  timer = setInterval(() => {
    index += 1;
    if (index >= run.frames.length - 1) stop();
    render();
  }, STEP_MS);
  render();
}

function stop() {
  clearInterval(timer);
  timer = null;
}

function go(to) {
  stop();
  index = Math.max(0, Math.min(run.frames.length - 1, to));
  render();
}

// Moves the current action's trades into the list before another one starts.
function finish() {
  stop();
  if (run) trades = [...run.trades].reverse().concat(trades);
  run = null;
}

function resetAll() {
  stop();
  run = null;
  trades = [];
  engine.reset();
}

function runExample(example) {
  resetAll();
  for (const order of example.setup) add(...order);
  if (example.cancel) cancelOrder(example.cancel);
  else placeOrder(...example.run);
}

// ── Drawing ─────────────────────────────────────────────────────────────────

function el(tag, className, text) {
  const node = document.createElement(tag);
  if (className) node.className = className;
  if (text !== undefined) node.textContent = text;
  return node;
}

function drawSide(container, levels, side, step) {
  const engineSide = side === "buy" ? "BUY" : "SELL";
  container.replaceChildren(...levels.map((level) => {
    const active = step && step.side === engineSide && step.price === level.price;
    const row = el("div", "level");
    row.setAttribute("role", "listitem");
    if (active) row.classList.add(step.kind === "LEVEL_TOO_FAR" ? "too-far" : "active");
    row.append(el("span", "price", level.price), el("span", "total", level.total));

    const queue = el("span", "queue");
    for (const order of level.orders) {
      const chip = el("button", "order");
      chip.type = "button";
      chip.title = `Cancel order #${order.id}`;
      chip.setAttribute("aria-label", `Order ${order.id}, quantity ${order.quantity}. Cancel it.`);
      chip.append(el("span", "order-id", `#${order.id}`), el("span", "", order.quantity));
      if (active && step.restingId === order.id) {
        chip.classList.add("focus");
        if (step.kind === "FILLED") chip.append(el("span", "taken", `−${step.quantity}`));
      }
      chip.addEventListener("click", () => {
        // Mid-replay the picture is of the past: this order may be gone by now.
        const now = JSON.parse(engine.book());
        if ([...now.bids, ...now.asks].some((l) => l.orders.some((o) => o.id === order.id))) cancelOrder(order.id);
        else go(run.frames.length - 1);
      });
      queue.append(chip);
    }
    if (!level.orders.length) queue.append(el("span", "none", "queue is empty"));
    row.append(queue);
    return row;
  }));
  if (!levels.length) container.append(el("p", "none", side === "buy" ? "No buyers waiting" : "No sellers waiting"));
}

function drawLookup(book, step) {
  const entries = [];
  for (const [side, levels] of [["Buy", book.bids], ["Sell", book.asks]]) {
    for (const level of levels) level.orders.forEach((o, i) => entries.push({ id: o.id, side, price: level.price, place: i + 1 }));
  }
  entries.sort((a, b) => a.id - b.id);
  const box = $("lookup");
  box.replaceChildren(...entries.map((e) => {
    const row = el("div", "entry");
    if (step && ["CANCEL_FOUND", "RESTED"].includes(step.kind) && step.restingId === e.id) row.classList.add("focus");
    row.append(el("span", "order-id", `#${e.id}`), el("span", "", `${e.side} at ${e.price}, place ${e.place}`));
    return row;
  }));
  if (!entries.length) box.append(el("p", "none", "No orders waiting"));
}

function drawTrades(frame) {
  const current = run ? run.trades.slice(0, frame.tradeCount).reverse() : [];
  const list = current.concat(trades).slice(0, 12);
  $("trades").replaceChildren(...list.map((t, i) => {
    const row = el("div", "entry");
    if (i < current.length) row.classList.add("new");
    row.append(el("strong", "", `${t.quantity} at ${t.price}`), el("span", "", `buyer #${t.buyId}, seller #${t.sellId}`));
    return row;
  }));
  if (!list.length) $("trades").append(el("p", "none", "No trades yet"));
}

function drawCode(frame) {
  const lines = run && run.cancel ? CANCEL_CODE : MATCH_CODE;
  $("code").replaceChildren(...lines.map((line, i) => {
    const item = el("li", frame.lines.includes(i) ? "current" : "", line);
    if (frame.lines.includes(i)) item.setAttribute("aria-current", "step");
    return item;
  }));
}

function render() {
  const frame = run
    ? run.frames[index]
    : { book: JSON.parse(engine.book()), title: "Ready", text: "Place an order, or pick an example above.", lines: [], tradeCount: 0 };

  drawSide($("asks"), [...frame.book.asks].reverse(), "sell", frame.step);
  drawSide($("bids"), frame.book.bids, "buy", frame.step);
  const [bid, ask] = [frame.book.bids[0], frame.book.asks[0]];
  $("spread").textContent = bid && ask ? `Best buyer ${bid.price}, best seller ${ask.price}: ${ask.price - bid.price} apart` : "Sellers above, buyers below";

  const order = run && run.order;
  $("incoming").hidden = !order;
  if (order) {
    $("incoming").className = `incoming ${order.side}`;
    $("incoming-label").textContent = `#${order.id} ${order.side === "buy" ? "Buy" : "Sell"} ${order.quantity} ${order.market ? "at market" : `at ${order.price}`}`;
    $("incoming-bar").style.width = `${(100 * frame.left) / order.quantity}%`;
    $("incoming-left").textContent = `${frame.left} left`;
  }

  $("step-title").textContent = frame.title;
  $("step-text").textContent = frame.text;
  $("counter").textContent = run ? `Step ${index + 1} of ${run.frames.length}` : "";
  const last = !run || index === run.frames.length - 1;
  $("back").disabled = !run || index === 0;
  $("next").disabled = last;
  $("end").disabled = last;
  $("play").disabled = !run;
  $("play").textContent = timer ? "Pause" : last && run ? "Replay" : "Play";

  drawCode(frame);
  drawLookup(frame.book, frame.step);
  drawTrades(frame);
}

// ── Start ───────────────────────────────────────────────────────────────────

function updateForm() {
  const form = $("order-form");
  const market = form.elements.type.value === "market";
  form.elements.price.disabled = market;
  $("type-hint").textContent = market
    ? "Trades now at the best prices available. Anything left over is cancelled."
    : "Trades only at this price or better. Anything left over waits in the book.";
}

async function start() {
  const module = await createEngine();
  engine = {
    add: module.cwrap("engine_add", "string", ["number", "number", "number", "number"]),
    cancel: module.cwrap("engine_cancel", "string", ["number"]),
    book: module.cwrap("engine_book", "string", []),
    reset: module.cwrap("engine_reset", null, []),
  };

  for (const example of EXAMPLES) {
    const button = el("button", "", example.name);
    button.type = "button";
    button.addEventListener("click", () => runExample(example));
    $("examples").append(button);
  }
  $("order-form").addEventListener("change", updateForm);
  $("order-form").addEventListener("submit", (event) => {
    event.preventDefault();
    const f = event.target.elements;
    placeOrder(f.side.value, Number(f.quantity.value), f.type.value === "market" ? "market" : Number(f.price.value));
  });
  $("clear").addEventListener("click", () => { resetAll(); render(); });
  $("back").addEventListener("click", () => go(index - 1));
  $("next").addEventListener("click", () => go(index + 1));
  $("end").addEventListener("click", () => go(run.frames.length - 1));
  $("play").addEventListener("click", () => {
    if (timer) { stop(); render(); return; }
    if (index === run.frames.length - 1) index = 0;
    play();
  });

  updateForm();
  // Open with orders already waiting, so the first order has something to meet.
  for (const order of EXAMPLES[0].setup) add(...order);
  render();
}

start().catch((error) => {
  $("step-title").textContent = "The engine did not load";
  $("step-text").textContent = String(error);
});
