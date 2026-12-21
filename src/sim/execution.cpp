#include "execution.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>
namespace sim {
namespace {
Money add(Money a, Money b) {
    if ((b > 0 && a > std::numeric_limits<Money>::max() - b) ||
        (b < 0 && a < std::numeric_limits<Money>::min() - b))
        throw std::overflow_error("balance overflow");
    return a + b;
}
bool sane(const Levels& levels) {
    return std::all_of(levels.begin(), levels.end(),
                       [](auto& l) { return l.first > 0 && l.first < usd && l.second > 0; });
}
bool uncrossed(const Snapshot& s) {
    return s.bids.empty() || s.asks.empty() || s.bids.rbegin()->first < s.asks.begin()->first;
}
bool uses_bids(Outcome o, Side side) { return (o == Outcome::Yes) == (side == Side::Sell); }
Money convert(Outcome o, Money p) { return o == Outcome::Yes ? p : usd - p; }
Money payout(Outcome held, Outcome winner) { return held == winner ? usd : 0; }
} // namespace
void Book::replace(Snapshot snapshot) {
    depth = std::move(snapshot);
    valid = sane(depth.bids) && sane(depth.asks) && uncrossed(depth);
}
void Book::change(Change level) {
    if (!valid || level.size < 0 || level.price <= 0 || level.price >= usd) {
        valid = false;
        return;
    }
    auto& levels = level.bid ? depth.bids : depth.asks;
    if (level.size)
        levels[level.price] = level.size;
    else
        levels.erase(level.price);
    valid = uncrossed(depth);
}
Levels Book::quotes(Outcome outcome, Side side) const {
    Levels levels;
    if (valid)
        for (auto [p, n] : uses_bids(outcome, side) ? depth.bids : depth.asks)
            if (n)
                levels.emplace(convert(outcome, p), n);
    return levels;
}
std::optional<Money> Book::ask(Outcome outcome) const {
    auto levels = quotes(outcome, Side::Buy);
    if (levels.empty())
        return {};
    return levels.begin()->first;
}
void Book::consume(const Fill& f) {
    auto& levels = uses_bids(f.outcome, f.side) ? depth.bids : depth.asks;
    auto p = convert(f.outcome, f.price);
    levels.at(p) -= f.quantity;
}

// Config bounds quantity to 10^6 and rate to one. Split before multiplying
// by quantity to keep both products in signed 64 bits, rounding once.
Money fee(Money price, int quantity, Money rate) {
    constexpr Money scale = usd * usd;
    auto unit = price * (usd - price) * rate;
    return unit / scale * quantity + (unit % scale * quantity + scale / 2) / scale;
}
void Position::book(const Fill& f, Result& result) {
    auto amount = f.quantity * f.price;
    if (f.side == Side::Buy) {
        lots.push_back({f.quantity, f.price});
        shares += f.quantity;
        result.cash = add(result.cash, -amount - f.fee);
    } else {
        result.cash = add(result.cash, amount - f.fee);
        shares -= f.quantity;
        int remaining = f.quantity;
        while (remaining) {
            auto& lot = lots.front();
            int n = std::min(remaining, lot.quantity);
            result.realized = add(result.realized, n * (f.price - lot.price));
            remaining -= n;
            lot.quantity -= n;
            if (!lot.quantity)
                lots.pop_front();
        }
    }
    result.fees = add(result.fees, f.fee);
}
Balance Portfolio::balance(Id id, Time time, Money cash) {
    return {time, id, cash, positions[{id, Outcome::Yes}].shares,
            positions[{id, Outcome::No}].shares};
}
void Portfolio::settle(Id id, Time time, Outcome winner, Result& result) {
    for (auto outcome : {Outcome::Yes, Outcome::No}) {
        auto& held = positions[{id, outcome}];
        if (held.shares)
            held.book({time, id, outcome, Side::Sell, held.shares, payout(outcome, winner), 0},
                      result);
    }
    result.settlements.push_back(balance(id, time, result.cash));
}

void execute(Request& request, Book& book, Portfolio& portfolio, const Config& config,
             Result& result) {
    auto& o = request.order;
    auto& status = request.status;
    auto& held = portfolio.positions[{request.id, o.outcome}];
    bool buy = o.side == Side::Buy;
    if (o.quantity <= 0)
        status = "invalid quantity";
    else if (o.limit <= 0 || o.limit >= usd || o.limit % book.tick)
        status = "invalid limit";
    else if (!book.valid)
        status = "invalid book";
    else if (buy && o.quantity > config.limit - held.shares)
        status = "position limit";
    else if (!buy && o.quantity > held.shares)
        status = "insufficient holdings";
    if (!status.empty())
        return;

    // Stage the whole sweep so an unaffordable order consumes no depth.
    auto levels = book.quotes(o.outcome, o.side);
    std::vector<Fill> plan;
    int left = o.quantity;
    Money cost = 0;
    while (left && !levels.empty()) {
        auto it = buy ? levels.begin() : std::prev(levels.end());
        auto [p, size] = *it;
        if (buy ? p > o.limit : p < o.limit)
            break;
        int n = std::min(left, size);
        Money charge = fee(p, n, config.fee_rate);
        cost += p * n + charge;
        plan.push_back({request.arrival, request.id, o.outcome, o.side, n, p, charge});
        left -= n;
        levels.erase(it);
    }
    if (buy && cost > result.cash) {
        status = "insufficient cash";
        return;
    }
    for (auto& f : plan) {
        held.book(f, result);
        book.consume(f);
        result.fills.push_back(f);
    }
    request.filled = o.quantity - left;
    status = !left ? "filled" : request.filled ? "partial, remainder cancelled" : "no liquidity";
}
} // namespace sim
