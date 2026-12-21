#include "sim/execution.hpp"
#include "sim/strategy.hpp"
#include <iostream>
using namespace sim;
#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            std::cerr << __LINE__ << ": " << #condition << "\n";                                   \
            return 1;                                                                              \
        }                                                                                          \
    } while (false)
int main() {
    auto move = strategy("btc_move").configure();
    auto data = partial_fill();
    auto r = run(data, {}, move);
    CHECK(r.orders.size() == 1 && r.fills.size() == 2);
    auto& q = r.orders.front();
    CHECK(q.decision == 30000000 && q.arrival == 30100000 && q.order.reason_bps == 6);
    CHECK(q.order.outcome == Outcome::Yes && q.order.quantity == 10 && q.order.limit == 600000 &&
          q.filled == 7);
    CHECK(r.fills[0].time == q.arrival && r.fills[0].quantity == 4 && r.fills[0].price == 550000);
    CHECK(r.fills[1].time == q.arrival && r.fills[1].quantity == 3 && r.fills[1].price == 600000);
    CHECK(r.fees == 85500 && r.closes.size() == 1 && r.closes[0].cash == 95914500 &&
          r.closes[0].yes == 7);
    CHECK(r.settlements.size() == 1 && r.settlements.front().time == 450 * second);
    CHECK(r.cash == 102914500 && r.realized - r.fees == 2914500);
    auto loss = run(partial_fill(Outcome::No), {}, move);
    CHECK(loss.cash == 95914500 && loss.orders == r.orders && loss.fills == r.fills);
    auto pending = run(partial_fill({}), {}, move);
    CHECK(pending.unsettled.size() == 1 && pending.unsettled.front().yes == 7 &&
          pending.cash == 95914500 && pending.fills == r.fills);
    auto quiet = run(data, {}, strategy("btc_move").configure({{"threshold_bps", 7}}));
    CHECK(quiet.cash == 100 * usd && quiet.orders.empty());
    CHECK(run(data, {}, strategy("do_nothing").configure()).orders.empty());
    CHECK(run(data, {}, move).fills == r.fills);
    auto down = partial_fill(Outcome::No);
    down.events[2].payload = Reference{59964 * usd};
    auto negative = run(down, {}, move);
    CHECK(negative.fills.at(0).outcome == Outcome::No && negative.fills.at(0).price == 480000);
    auto missing = partial_fill();
    missing.events.erase(missing.events.begin());
    auto skipped = run(missing, {}, move);
    CHECK(skipped.skipped == 1 && skipped.orders.empty());
    auto tied = partial_fill();
    tied.events.push_back({Id{1}, 30100000, 30100000, 6, Tick{70000}});
    CHECK(run(tied, {}, move).orders.at(0).status == "invalid limit");

    // A second market can spend the first payout only at or after receipt.
    auto pair = partial_fill();
    pair.catalogue.push_back({Id{2}, 420 * second, 720 * second});
    for (auto e : partial_fill().events) {
        e.id = Id{2};
        e.source += 420 * second;
        e.available += 420 * second;
        pair.events.push_back(e);
    }
    Config shared;
    shared.cash = 5 * usd;
    CHECK(run(pair, shared, move).fills.size() == 4);
    pair.events[4].available += second;
    CHECK(run(pair, shared, move).orders.at(1).status == "insufficient cash");
    Config c;
    c.cash = 4 * usd;
    auto poor = run(data, c, move);
    CHECK(poor.fills.empty() && poor.cash == c.cash &&
          poor.orders.front().status == "insufficient cash");
    c = {};
    c.delay = 270 * second;
    CHECK(run(data, c, move).orders.at(0).status == "market closed");
    c.delay = 0;
    CHECK(run(data, c, move).fills.at(0).time == 30000001);
    data.events.push_back(data.events.back());
    data.events.push_back({Id{1}, 1, 30 * second, 20, Reference{59000 * usd}});
    data.events.push_back({Id{1}, 1, 30 * second, 21, Change{false, 550000, 0}});
    auto changed = run(data, {}, move);
    CHECK(changed.backwards == 1 && changed.settlements.size() == 1 &&
          changed.orders.at(0).filled == 3);
    CHECK(fee(500000, 2, 1) == 1);
    Book book{{}, false, 10000};
    book.replace({{{520000, 5}}, {{540000, 3}, {550000, 4}}});
    CHECK(book.ask(Outcome::No) == 480000);
    Portfolio portfolio;
    Result ledger;
    ledger.cash = 20 * usd;
    c.fee_rate = 0;
    auto trade = [&](Side side, int n, Money price) {
        Request request{0, 1, Id{1}, {Outcome::Yes, side, n, price}};
        execute(request, book, portfolio, c, ledger);
        return request.filled;
    };
    CHECK(trade(Side::Buy, 8, 550000) == 7);
    CHECK(trade(Side::Buy, 1, 550000) == 0);
    CHECK(book.quotes(Outcome::No, Side::Sell).empty());
    CHECK(trade(Side::Sell, 8, 520000) == 0);
    CHECK(trade(Side::Sell, 4, 520000) == 4 && ledger.realized == -90000);
    book.change({false, 500000, 1});
    book.change({false, 500000, 0});
    CHECK(!book.valid);
    book.replace({{}, {{540000, 1}}});
    CHECK(book.valid && trade(Side::Buy, 1, 540000) == 1);
}
