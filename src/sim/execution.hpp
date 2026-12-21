#pragma once
#include "core.hpp"
#include <deque>
namespace sim {
struct Book {
    Snapshot depth;
    bool valid = false;
    Money tick;
    void replace(Snapshot snapshot);
    void change(Change level);
    Levels quotes(Outcome, Side) const;
    std::optional<Money> ask(Outcome) const;
    void consume(const Fill&);
};
struct Lot {
    int quantity;
    Money price;
};
struct Position {
    std::deque<Lot> lots;
    int shares = 0;
    void book(const Fill&, Result&);
};
struct Portfolio {
    std::map<std::pair<Id, Outcome>, Position> positions;
    Balance balance(Id, Time, Money);
    void settle(Id, Time, Outcome, Result&);
};
Money fee(Money price, int quantity, Money rate);
void execute(Request&, Book&, Portfolio&, const Config&, Result&);
} // namespace sim
