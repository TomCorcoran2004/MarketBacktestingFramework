#include "replay.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <queue>
#include <random>
#include <tuple>

namespace pmdata {
using namespace sim;
namespace {
bool before(const Event& a, const Event& b) {
    return std::tie(a.available, a.sequence) < std::tie(b.available, b.sequence);
}
// Process-local scratch format. Only fixed-width fields and counted levels
// are written, never object pointers or variant internals.
template <class Stream, class T> void field(Stream& file, T& value) {
    static_assert(std::is_trivially_copyable_v<T>);
    if constexpr (std::is_same_v<Stream, std::ofstream>)
        file.write(reinterpret_cast<const char*>(&value), sizeof value);
    else
        file.read(reinterpret_cast<char*>(&value), sizeof value);
}
template <class Stream> void levels(Stream& file, Levels& values) {
    auto n = values.size();
    field(file, n);
    if constexpr (std::is_same_v<Stream, std::ofstream>) {
        for (auto [price, size] : values) {
            field(file, price);
            field(file, size);
        }
    } else {
        while (n--) {
            Money price;
            int size;
            field(file, price);
            field(file, size);
            values.emplace(price, size);
        }
    }
}
template <class Stream> void transfer(Stream& file, Event& e) {
    field(file, e.id);
    field(file, e.source);
    field(file, e.available);
    field(file, e.sequence);
    auto kind = e.payload.index();
    field(file, kind);
    if constexpr (std::is_same_v<Stream, std::ifstream>) {
        switch (kind) {
        case 0:
            e.payload = Snapshot{};
            break;
        case 1:
            e.payload = Change{};
            break;
        case 2:
            e.payload = Tick{};
            break;
        case 3:
            e.payload = Reference{};
            break;
        case 4:
            e.payload = Resolution{};
            break;
        default:
            throw std::runtime_error("invalid replay cache");
        }
    }
    std::visit(
        [&](auto& value) {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, Snapshot>) {
                levels(file, value.bids);
                levels(file, value.asks);
            } else if constexpr (std::is_same_v<T, Change>) {
                field(file, value.bid);
                field(file, value.price);
                field(file, value.size);
            } else
                field(file, value);
        },
        e.payload);
}
struct Run {
    std::streampos offset;
    std::size_t left;
};
struct Head {
    Event event;
    Run run;
    bool operator<(const Head& b) const { return before(b.event, event); }
};
} // namespace
struct Replay::Storage {
    std::filesystem::path path;
    std::ofstream output;
    std::vector<Run> runs;
    std::vector<Event> chunk;
    std::size_t weight = 0;
    Storage() {
        auto dir = std::filesystem::temp_directory_path() /
                   ("market-" + std::to_string(std::random_device{}()));
        if (!std::filesystem::create_directory(dir))
            throw std::runtime_error("cannot create replay cache");
        path = dir / "events";
#ifndef _WIN32
        std::filesystem::permissions(dir, std::filesystem::perms::owner_all,
                                     std::filesystem::perm_options::replace);
#endif
    }
    ~Storage() {
        output.exceptions(std::ios::goodbit);
        output.close();
        std::error_code ec;
        std::filesystem::remove(path, ec);
        std::filesystem::remove(path.parent_path(), ec);
    }
    void flush() {
        if (chunk.empty())
            return;
        std::sort(chunk.begin(), chunk.end(), before);
        runs.push_back({output.tellp(), chunk.size()});
        for (auto& e : chunk)
            transfer(output, e);
        chunk.clear();
        weight = 0;
    }
};
Replay::Replay() : storage(std::make_shared<Storage>()) {
    storage->output.exceptions(std::ios::failbit | std::ios::badbit);
    storage->output.open(storage->path, std::ios::binary);
}
void Replay::add(Event e) {
    if (auto book = std::get_if<Snapshot>(&e.payload))
        storage->weight += book->bids.size() + book->asks.size();
    storage->chunk.push_back(std::move(e));
    if (++storage->weight >= 131072)
        storage->flush();
}
void Replay::finish() {
    storage->flush();
    storage->output.close();
    storage->chunk.shrink_to_fit();
}
std::unique_ptr<Cursor> Replay::open() const {
    struct Merge : Cursor {
        std::shared_ptr<Storage> owner;
        std::ifstream input;
        std::priority_queue<Head> heads;
        void advance(Run run) {
            if (!run.left)
                return;
            if (input.tellg() != run.offset)
                input.seekg(run.offset);
            Event event{};
            transfer(input, event);
            heads.push({std::move(event), {input.tellg(), run.left - 1}});
        }
        explicit Merge(std::shared_ptr<Storage> s) : owner(s) {
            input.exceptions(std::ios::failbit | std::ios::badbit);
            input.open(s->path, std::ios::binary);
            for (auto run : s->runs)
                advance(run);
        }
        std::optional<Event> next() override {
            if (heads.empty())
                return {};
            auto head = heads.top();
            heads.pop();
            advance(head.run);
            return std::move(head.event);
        }
    };
    auto cursor = std::make_unique<Merge>(storage);
    cursor->backwards = backwards;
    return cursor;
}
} // namespace pmdata
