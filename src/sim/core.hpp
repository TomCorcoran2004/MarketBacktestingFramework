#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace sim {
using Time = std::int64_t;  // UTC microseconds
using Money = std::int64_t; // USD microdollars
constexpr Money usd = 1000000;
constexpr Time second = 1000000;
enum class Id : unsigned {};
enum class Outcome { Yes, No };
enum class Side { Buy, Sell };
struct Market {
    Id id;
    Time start, end;
};
using Levels = std::map<Money, int>;
struct Snapshot {
    Levels bids, asks;
};
struct Change {
    bool bid;
    Money price;
    int size;
};
struct Tick {
    Money value;
};
struct Reference {
    Money btc;
    std::optional<Money> bid{}, ask{};
};
struct Resolution {
    Outcome winner;
};
using Payload = std::variant<Snapshot, Change, Tick, Reference, Resolution>;
struct Event {
    Id id;
    Time source, available;
    std::uint64_t sequence;
    Payload payload;
};
struct Cursor {
    int backwards = 0;
    virtual ~Cursor() = default;
    virtual std::optional<Event> next() = 0;
};
struct Source {
    virtual ~Source() = default;
    std::vector<std::string> warnings;
    virtual std::vector<Market> markets() const = 0;
    virtual std::unique_ptr<Cursor> open() const = 0;
};
struct MemorySource : Source {
    std::vector<Market> catalogue;
    std::vector<Event> events;
    std::vector<Market> markets() const override { return catalogue; }
    std::unique_ptr<Cursor> open() const override;
};
MemorySource partial_fill(std::optional<Outcome> winner = Outcome::Yes);

struct Config {
    Money cash = 100 * usd, fee_rate = 50000, tick = 10000;
    Time delay = 100000;
    int limit = 100;
};
struct Order {
    Outcome outcome;
    Side side;
    int quantity;
    Money limit;
    double reason_bps = 0;
    bool operator==(const Order&) const = default;
};
struct Fill {
    Time time;
    Id id;
    Outcome outcome;
    Side side;
    int quantity;
    Money price, fee;
    bool operator==(const Fill&) const = default;
};
struct Request {
    Time decision, arrival;
    Id id;
    Order order;
    int filled = 0;
    std::string status{};
    bool operator==(const Request&) const = default;
};
struct Balance {
    Time time;
    Id id;
    Money cash;
    int yes, no;
};
struct Result {
    Money cash = 0, fees = 0, realized = 0;
    int skipped = 0, backwards = 0, invalid_books = 0;
    std::vector<Request> orders;
    std::vector<Fill> fills;
    std::vector<Balance> closes, settlements, unsettled;
};
} // namespace sim
