#include "execution.hpp"
#include "strategy.hpp"
#include <algorithm>
#include <limits>
#include <set>
#include <stdexcept>
namespace sim {
namespace {
struct State {
    Market market;
    Book book;
    std::unique_ptr<Strategy> strategy;
    std::optional<Money> btc{};
    Time observed = std::numeric_limits<Time>::min();
    std::optional<Outcome> winner{};
    bool settled = false;
    View view(Time t) const {
        return {market, t, btc, book.ask(Outcome::Yes), book.ask(Outcome::No)};
    }
    void apply(const Event& e, Result& result) {
        if (auto ref = std::get_if<Reference>(&e.payload)) {
            if (ref->btc > 0 && ref->btc <= std::numeric_limits<Money>::max() / 10000 &&
                e.source >= observed) {
                btc = ref->btc;
                observed = e.source;
            }
        } else if (auto resolution = std::get_if<Resolution>(&e.payload)) {
            if (winner && winner != resolution->winner)
                throw std::invalid_argument("conflicting outcomes");
            winner = resolution->winner;
        } else {
            if (auto snapshot = std::get_if<Snapshot>(&e.payload))
                book.replace(*snapshot);
            if (auto change = std::get_if<Change>(&e.payload))
                book.change(*change);
            if (auto tick = std::get_if<Tick>(&e.payload)) {
                if (tick->value <= 0 || tick->value >= usd)
                    throw std::invalid_argument("invalid tick");
                book.tick = tick->value;
            }
            if (!book.valid)
                ++result.invalid_books;
        }
    }
};
} // namespace
Result run(const Source& source, const Config& config, const Factory& factory) {
    if (config.cash < 0 || config.tick <= 0 || config.tick >= usd || config.fee_rate < 0 ||
        config.fee_rate > usd || config.limit <= 0 || config.limit > 1000000 || config.delay < 0)
        throw std::invalid_argument("invalid run settings");
    Result result;
    result.cash = config.cash;
    Portfolio portfolio;
    std::map<Id, State> states;
    std::map<Time, std::set<Id>> boundaries;
    for (auto m : source.markets()) {
        if (m.start >= m.end || states.contains(m.id))
            throw std::invalid_argument("invalid market");
        states.emplace(m.id, State{m, Book{{}, false, config.tick}, factory()});
        boundaries[m.start].insert(m.id);
        boundaries[m.end].insert(m.id);
    }
    auto cursor = source.open();
    auto event = cursor->next();
    std::deque<std::size_t> queue;
    while (event || !boundaries.empty() || !queue.empty()) {
        Time now = event ? event->available : std::numeric_limits<Time>::max();
        if (!boundaries.empty())
            now = std::min(now, boundaries.begin()->first);
        if (!queue.empty())
            now = std::min(now, result.orders[queue.front()].arrival);
        std::set<Id> affected;
        if (boundaries.contains(now))
            affected = std::move(boundaries.extract(now).mapped());
        for (auto id : affected) {
            auto& s = states.at(id);
            if (now == s.market.end) {
                s.strategy->on_market_close(s.view(now));
                result.closes.push_back(portfolio.balance(id, now, result.cash));
            }
        }
        while (event && event->available == now) {
            affected.insert(event->id);
            states.at(event->id).apply(*event, result);
            event = cursor->next();
            if (event && event->available < now)
                throw std::invalid_argument("unordered cursor");
        }
        for (auto id : affected) {
            auto& s = states.at(id);
            if (s.winner && !s.settled && now >= s.market.end) {
                portfolio.settle(id, now, *s.winner, result);
                s.settled = true;
            }
        }
        while (!queue.empty() && result.orders[queue.front()].arrival == now) {
            auto& request = result.orders[queue.front()];
            queue.pop_front();
            auto& s = states.at(request.id);
            if (now >= s.market.end) {
                request.status = "market closed";
                continue;
            }
            affected.insert(request.id);
            auto before = result.fills.size();
            execute(request, s.book, portfolio, config, result);
            for (auto i = before; i < result.fills.size(); ++i)
                s.strategy->on_fill(result.fills[i]);
        }
        for (auto id : affected) {
            auto& s = states.at(id);
            if (now < s.market.start || now >= s.market.end)
                continue;
            auto view = s.view(now);
            if (now == s.market.start) {
                s.strategy->on_market_open(view);
                if (!view.btc)
                    ++result.skipped;
            }
            s.strategy->on_update(view, [&](Order order) {
                auto delay = std::max<Time>(1, config.delay);
                if (now > std::numeric_limits<Time>::max() - delay)
                    throw std::overflow_error("order time overflow");
                queue.push_back(result.orders.size());
                result.orders.push_back({now, now + delay, id, order});
            });
        }
    }
    result.backwards = cursor->backwards;
    for (auto& [id, s] : states) {
        auto b = portfolio.balance(id, s.market.end, result.cash);
        if (b.yes || b.no)
            result.unsettled.push_back(b);
    }
    return result;
}
} // namespace sim
