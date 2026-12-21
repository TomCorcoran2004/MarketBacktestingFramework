#include "data/pmdata.hpp"
#include "replay.hpp"
#include <algorithm>
#include <arrow/api.h>
#include <arrow/io/api.h>
#include <charconv>
#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <numeric>
#include <ostream>
#include <parquet/arrow/reader.h>
#include <set>

namespace pmdata {
using namespace sim;
using namespace std::chrono;
namespace {
using Error = std::runtime_error;
std::string utf8(const fs::path& path) {
    auto s = path.u8string();
    return {s.begin(), s.end()};
}
std::int64_t integer(std::string_view s) {
    std::int64_t n{};
    auto [end, err] = std::from_chars(s.data(), s.data() + s.size(), n);
    if (err != std::errc{} || end != s.data() + s.size())
        throw Error("invalid integer " + std::string(s));
    return n;
}
Time dayStart(const std::string& s) {
    if (s.size() != 10 || s.find_first_not_of("0123456789-") != s.npos || s[4] != '-' ||
        s[7] != '-')
        throw Error("expected UTC YYYY-MM-DD");
    year_month_day d{year(static_cast<int>(integer(s.substr(0, 4)))),
                     month(static_cast<unsigned>(integer(s.substr(5, 2)))),
                     day(static_cast<unsigned>(integer(s.substr(8))))};
    if (!d.ok() || int(d.year()) < 1000)
        throw Error("invalid date " + s);
    return duration_cast<microseconds>(sys_days(d).time_since_epoch()).count();
}
constexpr Time dayUs = 86400 * second;
} // namespace
std::string date(Time t) {
    year_month_day d{floor<days>(sys_time<microseconds>{microseconds{t}})};
    auto two = [](unsigned n) { return std::to_string(100 + n).substr(1); };
    return std::to_string(int(d.year())) + "-" + two(unsigned(d.month())) + "-" +
           two(unsigned(d.day()));
}
Money decimal(std::string_view s) {
    // Drop twelve sub-microdollar digits before parsing the significant part.
    if (s.empty() || s.find_first_not_of("0123456789") != s.npos)
        throw Error("invalid Chainlink decimal");
    if (s.size() <= 12)
        return 0;
    return integer(s.substr(0, s.size() - 12));
}
namespace {
template <class T> T checked(arrow::Result<T> r) {
    if (!r.ok())
        throw Error(r.status().ToString());
    return std::move(r).ValueOrDie();
}
void checked(arrow::Status s) {
    if (!s.ok())
        throw Error(s.ToString());
}
using Type = arrow::Type;
enum Kind { Text, Number, Count, Stamp, Array };
bool matches(const arrow::DataType& t, Kind kind) {
    auto id = t.id();
    switch (kind) {
    case Text:
        return id == Type::STRING || id == Type::LARGE_STRING;
    case Count:
        return arrow::is_integer(id);
    case Stamp:
        return id == Type::TIMESTAMP || matches(t, Count);
    case Number:
        return arrow::is_floating(id) || matches(t, Count);
    case Array:
        return (id == Type::LIST || id == Type::LARGE_LIST) && matches(*t.field(0)->type(), Number);
    }
    return false;
}
using Schema = std::map<std::string, Kind>;
const Schema catalogue{
    {"market_slug", Text},     {"start_time", Stamp},           {"end_time", Stamp},
    {"winning_outcome", Text}, {"resolved_received_at", Stamp}, {"l2_rows", Count}};
const Schema book{{"market_slug", Text}, {"local_timestamp", Stamp}, {"event_type", Text},
                  {"bid_prices", Array}, {"bid_sizes", Array},       {"ask_prices", Array},
                  {"ask_sizes", Array},  {"pc_side", Text},          {"pc_price", Number},
                  {"pc_size", Number},   {"new_tick_size", Number}};
const Schema signal{{"observationsTimestamp", Stamp},
                    {"receiveMicrosecondTimestamp", Stamp},
                    {"price", Text},
                    {"bid", Text},
                    {"ask", Text}};
struct Row {
    const arrow::RecordBatch& batch;
    std::int64_t index;
    bool missing(const std::string& key) const {
        auto a = batch.GetColumnByName(key);
        return !a || a->IsNull(index);
    }
    std::shared_ptr<arrow::Scalar> get(const std::string& key) const {
        if (missing(key))
            throw Error("null " + key);
        return checked(batch.GetColumnByName(key)->GetScalar(index));
    }
    std::string text(const std::string& key) const { return get(key)->ToString(); }
    Time time(const std::string& key, Time scale = 1) const {
        auto v = get(key);
        Time raw;
        if (v->type->id() == Type::TIMESTAMP) {
            auto& ts = static_cast<const arrow::TimestampScalar&>(*v);
            raw = ts.value;
            switch (static_cast<const arrow::TimestampType&>(*ts.type).unit()) {
            case arrow::TimeUnit::SECOND:
                scale = second;
                break;
            case arrow::TimeUnit::MILLI:
                scale = 1000;
                break;
            case arrow::TimeUnit::MICRO:
                scale = 1;
                break;
            case arrow::TimeUnit::NANO:
                return raw / 1000;
            }
        } else
            raw = integer(v->ToString());
        if (raw > 253402300799999999LL / scale || raw < -62135596800000000LL / scale)
            throw Error("out of range " + key);
        return raw * scale;
    }
};
double numeric(const arrow::Scalar& value, const std::string& key) {
    if (!value.is_valid)
        throw Error("null in " + key);
    auto v = checked(value.CastTo(arrow::float64()));
    double n = static_cast<const arrow::DoubleScalar&>(*v).value;
    if (!std::isfinite(n) || n < 0 || n > std::numeric_limits<int>::max())
        throw Error("out of range " + key);
    return n;
}
Money price(const arrow::Scalar& value, const std::string& key) {
    double p = numeric(value, key);
    if (p > 1)
        throw Error("out of range " + key);
    auto micro = std::llround(p * usd);
    if (micro <= 0 || micro >= usd)
        throw Error("invalid contract price " + key);
    return micro;
}
Levels levels(const Row& r, std::string side) {
    auto pk = side + "_prices", sk = side + "_sizes";
    auto list = [&](auto key) {
        return static_cast<const arrow::BaseListScalar&>(*r.get(key)).value;
    };
    auto prices = list(pk), sizes = list(sk);
    if (prices->length() != sizes->length())
        throw Error(pk + " length differs from " + sk);
    Levels out;
    for (std::int64_t i = 0; i < prices->length(); ++i) {
        auto p = price(*checked(prices->GetScalar(i)), pk);
        int n = static_cast<int>(numeric(*checked(sizes->GetScalar(i)), sk));
        if (n && !out.emplace(p, n).second)
            throw Error("duplicate " + pk);
    }
    return out;
}
using Visit = std::function<void(const Row&)>;
void read(const fs::path& file, const Schema& required, Visit visit = {},
          std::ostream* report = nullptr) {
    try {
        auto input = checked(arrow::io::ReadableFile::Open(utf8(file)));
        parquet::ArrowReaderProperties props;
        props.set_pre_buffer(false);
        props.set_batch_size(2048);
        parquet::arrow::FileReaderBuilder builder;
        checked(builder.Open(input));
        auto reader = checked(builder.properties(props)->Build());
        std::shared_ptr<arrow::Schema> schema;
        checked(reader->GetSchema(&schema));
        if (report) {
            *report << "File: " << utf8(file)
                    << " | rows: " << reader->parquet_reader()->metadata()->num_rows()
                    << " | row groups: " << reader->num_row_groups() << "\nSchema:\n"
                    << schema->ToString() << "\n";
        }
        auto fields = required;
        if (required.contains("pc_side")) {
            for (auto [name, kind] : Schema{{"timestamp", Stamp},
                                            {"winning_outcome", Text},
                                            {"best_bid", Number},
                                            {"best_ask", Number},
                                            {"orientation", Text}})
                if (schema->GetFieldByName(name))
                    fields.emplace(name, kind);
        }
        std::string errors;
        for (auto& [name, kind] : fields) {
            auto f = schema->GetFieldByName(name);
            if (!f || !matches(*f->type(), kind))
                errors += name +
                          (f ? " has incompatible type " + f->type()->ToString() : " missing") +
                          "; ";
        }
        if (!errors.empty())
            throw Error(errors);
        if (!visit)
            return;
        std::vector<int> groups(reader->num_row_groups()), columns;
        std::iota(groups.begin(), groups.end(), 0);
        auto parquetSchema = reader->parquet_reader()->metadata()->schema();
        for (int i = 0; i < parquetSchema->num_columns(); ++i)
            if (fields.contains(parquetSchema->GetColumnRoot(i)->name()))
                columns.push_back(i);

        auto batches = checked(reader->GetRecordBatchReader(groups, columns));
        std::int64_t row = 0;
        while (auto batch = checked(batches->Next())) {
            for (std::int64_t i = 0; i < batch->num_rows(); ++i) {
                ++row;
                try {
                    visit({*batch, i});
                } catch (const std::exception& ex) {
                    throw Error("row " + std::to_string(row) + ": " + ex.what());
                }
            }
        }
    } catch (const std::exception& e) {
        throw Error(utf8(file) + ": " + e.what());
    }
}
Outcome outcome(const std::string& s) {
    if (s == "yes" || s == "YES" || s == "Up")
        return Outcome::Yes;
    if (s == "no" || s == "NO" || s == "Down")
        return Outcome::No;
    throw Error("unknown winning_outcome " + s);
}
} // namespace
Dataset inspect(fs::path path) {
    Dataset d;
    if (path.empty())
        throw Error("expected dataset directory or markets.parquet");
    d.root = path.filename() == "markets.parquet" ? path.parent_path() : path;
    if (d.root.empty())
        d.root = ".";
    std::set<std::string> seen;
    read(d.root / "markets.parquet", catalogue, [&](const Row& r) {
        auto slug = r.text("market_slug");
        if (slug.empty() || !seen.insert(slug).second)
            throw Error("empty or duplicate market_slug " + slug);
        Market m{Id{static_cast<unsigned>(seen.size())}, r.time("start_time", second),
                 r.time("end_time", second)};
        if (m.start >= m.end)
            throw Error("invalid start_time/end_time for " + slug);
        Entry e{m, slug, {}, {}, integer(r.text("l2_rows"))};
        if (e.rows < 0)
            throw Error("negative l2_rows");
        if (!r.missing("winning_outcome"))
            e.winner = outcome(r.text("winning_outcome"));
        if (!r.missing("resolved_received_at"))
            e.receipt = r.time("resolved_received_at");
        d.entries.push_back(e);
    });
    if (d.entries.empty())
        d.warnings.push_back("empty markets.parquet");
    std::stable_sort(d.entries.begin(), d.entries.end(),
                     [](auto& a, auto& b) { return a.market.start < b.market.start; });
    for (std::string feed :
         {"l2", "chainlink_streams", "chainlink_streams_twap60s", "trades", "onchain_fills"}) {
        auto dir = d.root / feed;
        if (!fs::is_directory(dir))
            continue;
        auto& dates = d.files[feed];
        for (auto& partition : fs::directory_iterator(dir)) {
            auto name = utf8(partition.path().filename());
            if (!partition.is_directory() || !name.starts_with("date="))
                continue;
            auto day = name.substr(5);
            for (auto& item : fs::directory_iterator(partition)) {
                auto file = item.path();
                if (!item.is_regular_file() || file.extension() != ".parquet")
                    continue;
                if (feed.starts_with("chainlink") ? file.filename() != "BTCUSD.parquet"
                                                  : !utf8(file.filename()).starts_with("part-"))
                    continue;
                try {
                    if (feed == "l2")
                        read(file, book);
                    if (feed.starts_with("chainlink"))
                        read(file, signal);
                    dates[day].push_back(file);
                } catch (const Error& ex) {
                    d.warnings.push_back(ex.what());
                }
            }
            if (auto it = dates.find(day); it != dates.end())
                std::sort(it->second.begin(), it->second.end());
        }
    }
    for (auto feed : {"l2", "chainlink_streams"}) {
        std::set<std::string> missing;
        for (auto& e : d.entries) {
            auto key = date(e.market.start);
            if (!d.files.contains(feed) || !d.files.at(feed).contains(key))
                missing.insert(key);
        }
        for (auto& key : missing)
            d.warnings.push_back(std::string("missing ") + feed + " for " + key);
    }
    return d;
}
namespace {
struct Selected : Source {
    std::vector<Market> windows;
    std::optional<Replay> replay;
    int backwards = 0;
    void emit(Event e) {
        if (replay)
            replay->add(std::move(e));
    }
    std::vector<Market> markets() const override { return windows; }
    std::unique_ptr<Cursor> open() const override { return replay.value().open(); }
};
struct History {
    Entry entry;
    std::optional<Time> last;
    std::int64_t count = 0;
    std::optional<std::pair<Outcome, Time>> fallback;
    bool snapshot = false;
    bool mismatch = false;
    Levels bids, asks;
    explicit History(Entry e) : entry(std::move(e)) {}
};
using Paths = std::set<fs::path>;
Paths partitions(const Dataset& d, const std::set<std::string>& dates, const std::string& feed) {
    Paths files;
    std::string gaps;
    for (auto& day : dates) {
        auto t = dayStart(day);
        for (auto offset : {-dayUs, Time{0}, dayUs}) {
            auto key = date(t + offset);
            if (d.files.contains(feed) && d.files.at(feed).contains(key) &&
                !d.files.at(feed).at(key).empty()) {
                auto& paths = d.files.at(feed).at(key);
                files.insert(paths.begin(), paths.end());
            } else if (!offset)
                gaps += " " + key;
        }
    }
    if (!gaps.empty())
        throw Error("missing or invalid " + feed + " partitions:" + gaps);
    return files;
}
void loadBooks(const Paths& paths, std::map<std::string, History>& histories, Selected& out,
               std::uint64_t& seq) {
    for (auto& file : paths)
        read(file, book, [&](const Row& r) {
            auto it = histories.find(r.text("market_slug"));
            if (it == histories.end())
                return;
            auto& h = it->second;
            ++h.count;
            if (!r.missing("orientation") && r.text("orientation") != "YES")
                throw Error("unsupported orientation");
            auto received = r.time("local_timestamp");
            auto source = r.missing("timestamp") ? received : r.time("timestamp");
            if (h.last && received < *h.last) {
                received = *h.last;
                ++out.backwards;
            }
            h.last = received;
            auto type = r.text("event_type");
            Payload payload;
            if (type == "book") {
                Snapshot snapshot{levels(r, "bid"), levels(r, "ask")};
                h.bids = snapshot.bids;
                h.asks = snapshot.asks;
                h.snapshot = true;
                payload = std::move(snapshot);
            } else if (type == "price_change") {
                auto side = r.text("pc_side");
                if (side != "BUY" && side != "SELL")
                    throw Error("invalid pc_side " + side);
                Change c{side == "BUY", price(*r.get("pc_price"), "pc_price"),
                         static_cast<int>(numeric(*r.get("pc_size"), "pc_size"))};
                auto& depth = c.bid ? h.bids : h.asks;
                if (c.size)
                    depth[c.price] = c.size;
                else
                    depth.erase(c.price);
                payload = c;
            } else if (type == "tick_size_change") {
                auto tick = price(*r.get("new_tick_size"), "new_tick_size");
                if (tick <= 0 || tick >= usd)
                    throw Error("invalid new_tick_size");
                payload = Tick{tick};
            } else if (type == "market_resolved") {
                if (!r.missing("winning_outcome")) {
                    auto winner = outcome(r.text("winning_outcome"));
                    if ((h.entry.winner && winner != h.entry.winner) ||
                        (h.fallback && winner != h.fallback->first))
                        throw Error("conflicting winning_outcome for " + h.entry.slug);
                    if (!h.fallback)
                        h.fallback = {{winner, received}};
                }
                return;
            } else
                throw Error("unknown event_type " + type);
            if (!out.replay && !h.bids.empty() && !h.asks.empty() &&
                h.bids.rbegin()->first >= h.asks.begin()->first)
                throw Error("crossed book " + h.entry.slug);
            if (!r.missing("best_bid") &&
                (h.bids.empty() || h.bids.rbegin()->first != price(*r.get("best_bid"), "best_bid")))
                h.mismatch = true;
            if (!r.missing("best_ask") &&
                (h.asks.empty() || h.asks.begin()->first != price(*r.get("best_ask"), "best_ask")))
                h.mismatch = true;
            out.emit({h.entry.market.id, source, received, seq++, std::move(payload)});
        });
    for (auto& [slug, h] : histories) {
        auto& e = h.entry;
        if (!h.count)
            throw Error(slug + " missing L2 rows for " + date(e.market.start));
        if (!h.snapshot)
            throw Error(slug + " missing book snapshot");
        if (e.winner && !e.receipt && !h.fallback)
            out.warnings.push_back(slug + " missing resolution receipt");
        if (h.count != e.rows)
            out.warnings.push_back(slug + " l2_rows mismatch");
        if (h.mismatch)
            out.warnings.push_back(slug + " best quote mismatch");
        if (e.winner && e.receipt)
            h.fallback = {{*e.winner, *e.receipt}};
        if (h.fallback) {
            auto [winner, t] = *h.fallback;
            out.emit({e.market.id, t, t, seq++, Resolution{winner}});
        }
    }
}
Reference decodeReference(const Row& r, bool twap) {
    auto amount = [&](std::string key) -> std::optional<Money> {
        try {
            auto text = r.text(key);
            if (twap && key != "price" && text == "none")
                return {};
            return decimal(text);
        } catch (const Error& ex) {
            throw Error(key + ": " + ex.what());
        }
    };
    Reference quote{amount("price").value(), amount("bid"), amount("ask")};
    if (quote.btc <= 0 || quote.btc > std::numeric_limits<Money>::max() / 10000)
        throw Error("invalid BTC price");
    return quote;
}
void loadSignals(const Paths& files, Selected& out, std::uint64_t& seq) {
    auto& windows = out.windows;
    std::map<Time, Event> anchors;
    std::set<Id> covered;
    Time longest = 0;
    for (auto m : windows)
        longest = std::max(longest, m.end - m.start);
    for (auto& file : files)
        read(file, signal, [&](const Row& r) {
            auto t = r.time("receiveMicrosecondTimestamp");
            // Include the prior partition to initialise the opening anchor. Keep
            // only the newest observation per market before its first callback.
            auto it = std::lower_bound(windows.begin(), windows.end(), t - longest,
                                       [](Market m, Time time) { return m.start < time; });
            auto observed = r.time("observationsTimestamp", second);
            auto quote = decodeReference(r, false);
            for (; it != windows.end(); ++it) {
                if (t >= it->end)
                    continue;
                Event event{it->id, observed, t, seq++, quote};
                if (t >= it->start) {
                    covered.insert(it->id);
                    out.emit(event);
                    continue;
                }
                // Bucket pre-open reports by the next opening, then carry the best
                // observation forward once per opening rather than once per future market.
                auto pos = anchors.find(it->start);
                if (pos == anchors.end() ||
                    std::tie(pos->second.source, pos->second.available) <= std::tie(observed, t))
                    anchors.insert_or_assign(it->start, event);
                break;
            }
        });
    std::optional<Event> best;
    for (auto m : windows) {
        if (!files.empty() && !covered.contains(m.id))
            out.warnings.push_back("no BTC updates in market " +
                                   std::to_string(static_cast<unsigned>(m.id)));
        auto it = anchors.find(m.start);
        if (it != anchors.end()) {
            auto& e = it->second;
            if (!best || std::tie(best->source, best->available) <= std::tie(e.source, e.available))
                best = e;
        }
        if (best && best->available >= m.start - dayUs) {
            best->id = m.id;
            best->sequence = seq++;
            out.emit(*best);
        }
    }
}
} // namespace
namespace {
std::unique_ptr<Selected> prepare(const Dataset& d, const Selection& s, bool cache) {
    if (!s.day.empty() && (!s.slug.empty() || !s.from.empty() || !s.until.empty()))
        throw Error("choose --day, --market or a UTC range");
    if (!s.slug.empty() && (!s.from.empty() || !s.until.empty()))
        throw Error("choose --market or a UTC range");
    auto from = s.from.empty() ? std::numeric_limits<Time>::min() : dayStart(s.from);
    auto until = s.until.empty() ? std::numeric_limits<Time>::max() : dayStart(s.until);
    if (!s.day.empty()) {
        from = dayStart(s.day);
        until = from + dayUs;
    }
    if (from >= until)
        throw Error("--until must follow --from");
    auto out = std::make_unique<Selected>();
    if (cache)
        out->replay.emplace();
    std::map<std::string, History> histories;
    std::set<std::string> dates;
    for (auto& entry : d.entries) {
        auto m = entry.market;
        if ((!s.slug.empty() && entry.slug != s.slug) || m.start < from || m.start >= until)
            continue;
        histories.try_emplace(entry.slug, entry);
        out->windows.push_back(m);
        for (auto t = dayStart(date(m.start)); t < m.end; t += dayUs)
            dates.insert(date(t));
    }
    if (histories.empty())
        throw Error("no matching markets");
    auto books = partitions(d, dates, "l2");
    auto signals = s.require_btc ? partitions(d, dates, "chainlink_streams") : Paths{};
    std::uint64_t seq = 0;
    loadBooks(books, histories, *out, seq);
    loadSignals(signals, *out, seq);
    if (!cache && d.files.contains("chainlink_streams_twap60s")) {
        for (auto& [key, paths] : d.files.at("chainlink_streams_twap60s")) {
            if (!dates.contains(key))
                continue;
            for (auto& file : paths)
                read(file, signal, [](const Row& r) {
                    r.time("observationsTimestamp", second);
                    r.time("receiveMicrosecondTimestamp");
                    decodeReference(r, true);
                });
        }
    }
    if (cache) {
        out->replay->backwards = out->backwards;
        out->replay->finish();
    }
    return out;
}
} // namespace
std::unique_ptr<Source> select(const Dataset& d, const Selection& s) { return prepare(d, s, true); }

bool validate(const fs::path& path, const Selection& selection, std::ostream& report) {
    auto root = path.filename() == "markets.parquet" ? path.parent_path() : path;
    if (root.empty())
        root = ".";
    int errors = 0;
    auto error = [&](const std::exception& ex) {
        report << "ERROR: " << ex.what() << "\n";
        ++errors;
    };
    // Inspect physical files even when the catalogue cannot be decoded.
    auto metadata = [&](const fs::path& file, const Schema& schema) {
        try {
            read(file, schema, {}, &report);
        } catch (const std::exception& ex) {
            error(ex);
        }
    };
    metadata(root / "markets.parquet", catalogue);
    for (std::string feed :
         {"l2", "chainlink_streams", "chainlink_streams_twap60s", "trades", "onchain_fills"}) {
        auto dir = root / feed;
        if (!fs::is_directory(dir))
            continue;
        std::set<fs::path> files;
        for (auto& item : fs::recursive_directory_iterator(dir))
            if (item.is_regular_file() && item.path().extension() == ".parquet")
                files.insert(item.path());
        const Schema unchecked{};
        for (auto& file : files)
            metadata(file, feed == "l2"                    ? book
                           : feed.starts_with("chainlink") ? signal
                                                           : unchecked);
    }
    try {
        auto dataset = inspect(path);
        auto unknown = std::count_if(dataset.entries.begin(), dataset.entries.end(),
                                     [](auto& e) { return !e.winner; });
        report << "PMData YES book | markets: " << dataset.entries.size()
               << " | recorded winners: " << dataset.entries.size() - unknown
               << " | unknown outcomes: " << unknown << "\n";
        for (auto& w : dataset.warnings)
            report << "WARNING: " << w << "\n";
        auto checked = prepare(dataset, selection, false);
        report << "Markets checked: " << checked->windows.size()
               << " | backwards L2 receipts: " << checked->backwards << "\n";
        for (auto& w : checked->warnings)
            report << "WARNING: " << w << "\n";
    } catch (const std::exception& ex) {
        error(ex);
    }
    report << "Integrity errors: " << errors << "\n";
    return errors == 0;
}
} // namespace pmdata
