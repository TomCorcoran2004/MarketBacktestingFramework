#include "core.hpp"
#include <algorithm>
#include <tuple>
namespace sim {
namespace {
struct MemoryCursor final : Cursor {
    std::vector<Event> rows;
    std::size_t index = 0;
    std::optional<Event> next() override {
        if (index == rows.size())
            return {};
        return rows[index++];
    }
};
} // namespace
std::unique_ptr<Cursor> MemorySource::open() const {
    auto cursor = std::make_unique<MemoryCursor>();
    cursor->rows = events;
    // Preserve recorded book order before merging with the reference feed.
    std::map<Id, Time> last;
    for (auto& e : cursor->rows) {
        if (std::holds_alternative<Reference>(e.payload) ||
            std::holds_alternative<Resolution>(e.payload))
            continue;
        auto& t = last.try_emplace(e.id, e.available).first->second;
        if (e.available < t)
            ++cursor->backwards;
        e.available = t = std::max(e.available, t);
    }
    std::stable_sort(cursor->rows.begin(), cursor->rows.end(), [](auto& a, auto& b) {
        return std::tie(a.available, a.sequence) < std::tie(b.available, b.sequence);
    });
    return cursor;
}
MemorySource partial_fill(std::optional<Outcome> winner) {
    MemorySource data;
    Id id{1};
    data.catalogue = {{id, 0, 300 * second}};
    Levels bids{{520000, 20}};
    auto add = [&](Time t, Payload payload) {
        data.events.push_back({id, t, t, data.events.size(), payload});
    };
    add(0, Reference{60000 * usd});
    add(0, Snapshot{bids, {{540000, 10}}});
    add(30 * second, Reference{60036 * usd});
    add(30050000, Snapshot{bids, {{550000, 4}, {600000, 3}, {610000, 20}}});
    if (winner)
        add(450 * second, Resolution{*winner});
    return data;
}
} // namespace sim
