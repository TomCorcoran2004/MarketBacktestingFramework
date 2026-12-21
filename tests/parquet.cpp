#include "data/pmdata.hpp"
#include "data/pmdata/replay.hpp"
#include "sim/strategy.hpp"
#include <arrow/api.h>
#include <arrow/io/api.h>
#include <iostream>
#include <parquet/arrow/writer.h>
#include <sstream>
using namespace sim;
namespace fs = std::filesystem;
namespace {
void check(bool ok, const std::string& message) {
    if (!ok)
        throw std::runtime_error(message);
}
void ok(arrow::Status s) { check(s.ok(), s.ToString()); }
template <class T> T unwrap(arrow::Result<T> r) {
    ok(r.status());
    return std::move(r).ValueOrDie();
}
using Array = std::shared_ptr<arrow::Array>;
template <class Builder, class T> Array column(const std::vector<T>& values) {
    Builder b;
    for (auto& value : values)
        ok(b.Append(value));
    return unwrap(b.Finish());
}
Array strings(std::vector<std::string> values) { return column<arrow::LargeStringBuilder>(values); }
Array times(std::vector<Time> values) { return column<arrow::Int64Builder>(values); }
Array empty(std::shared_ptr<arrow::DataType> t, int n) {
    return unwrap(arrow::MakeArrayOfNull(t, n));
}
Array lists(const std::vector<Snapshot>& snapshots, bool bids, bool prices) {
    auto b = std::make_shared<arrow::DoubleBuilder>();
    arrow::ListBuilder list(arrow::default_memory_pool(), b);
    for (auto& book : snapshots) {
        ok(list.Append());
        for (auto [p, n] : bids ? book.bids : book.asks)
            ok(b->Append(prices ? double(p) / usd : n + 0.75));
    }
    return unwrap(list.Finish());
}
using Columns = std::map<std::string, Array>;
void write(fs::path path, Columns columns) {
    fs::create_directories(path.parent_path());
    std::vector<std::shared_ptr<arrow::Field>> fields;
    std::vector<Array> arrays;
    for (auto& [name, a] : columns) {
        fields.push_back(arrow::field(name, a->type()));
        arrays.push_back(a);
    }
    auto table = arrow::Table::Make(arrow::schema(fields), arrays);
    ok(table->ValidateFull());
    auto output = unwrap(arrow::io::FileOutputStream::Open(path.generic_string()));
    auto props =
        parquet::WriterProperties::Builder().compression(parquet::Compression::ZSTD)->build();
    ok(parquet::arrow::WriteTable(*table, arrow::default_memory_pool(), output,
                                  table->num_rows() > 2 ? 128 : 1, props));
    ok(output->Close());
}
template <class F> void fails(F f, std::string expected) {
    try {
        f();
    } catch (const std::exception& e) {
        check(std::string(e.what()).find(expected) != std::string::npos, e.what());
        return;
    }
    throw std::runtime_error("expected failure: " + expected);
}
} // namespace
int main() try {
    fs::path root = "PMData fixture";
    auto memory = partial_fill();
    auto m = memory.catalogue.front();
    std::vector<Snapshot> snapshots;
    std::vector<Time> received, observed, local;
    std::vector<std::string> prices;
    Columns catalog{{"market_slug", strings({"example"})},
                    {"start_time", times({m.start / second})},
                    {"end_time", times({m.end / second})},
                    {"l2_rows", times({2})}};
    for (auto& e : memory.events) {
        if (auto book = std::get_if<Snapshot>(&e.payload)) {
            snapshots.push_back(*book);
            local.push_back(e.available);
        } else if (auto ref = std::get_if<Reference>(&e.payload)) {
            received.push_back(e.available);
            observed.push_back(e.source / second);
            prices.push_back(std::to_string(ref->btc) + "000000000000");
        } else if (auto result = std::get_if<Resolution>(&e.payload)) {
            catalog["winning_outcome"] = strings({result->winner == Outcome::Yes ? "yes" : "no"});
            catalog["resolved_received_at"] = times({e.available});
        }
    }
    auto file = root / "markets.parquet";
    auto l2 = root / "l2/date=1970-01-01/part-000.parquet";
    auto btc = root / "chainlink_streams/date=1970-01-01/BTCUSD.parquet";
    auto unused = empty(arrow::float64(), 2);
    Columns books{{"market_slug", strings({"example", "example"})},
                  {"event_type", strings({"book", "book"})},
                  {"local_timestamp", times(local)},
                  {"bid_prices", lists(snapshots, true, true)},
                  {"bid_sizes", lists(snapshots, true, false)},
                  {"ask_prices", lists(snapshots, false, true)},
                  {"ask_sizes", lists(snapshots, false, false)},
                  {"pc_price", unused},
                  {"pc_size", unused},
                  {"pc_side", empty(arrow::utf8(), 2)},
                  {"new_tick_size", unused}};
    Columns signals{{"price", strings(prices)},
                    {"bid", strings(prices)},
                    {"ask", strings(prices)},
                    {"observationsTimestamp", times(observed)},
                    {"receiveMicrosecondTimestamp", times(received)}};
    write(file, catalog);
    write(l2, books);
    write(btc, signals);
    auto dataset = pmdata::inspect(file);
    for (auto& w : dataset.warnings)
        std::cerr << w << "\n";
    auto source = pmdata::select(dataset, {"example", "", ""});
    auto factory = strategy("btc_move").configure();
    auto expected = run(memory, {}, factory);
    auto actual = run(*source, {}, factory);
    check(actual.orders == expected.orders && actual.fills == expected.fills &&
              actual.cash == expected.cash && actual.fees == expected.fees &&
              actual.closes.at(0).cash == expected.closes.at(0).cash &&
              actual.settlements.at(0).time == expected.settlements.at(0).time,
          "ledger mismatch");
    check(run(*source, {}, factory).fills == expected.fills, "cursor reset");
    check(pmdata::decimal("60000000000000000000000") == 60000 * usd, "decimal");
    fails([] { pmdata::decimal("12x"); }, "decimal");
    fails([&] { pmdata::inspect(root / "absent"); }, "markets.parquet");
    fails([&] { pmdata::select(dataset, {"", "", "1970-01-01"}); }, "no matching");
    fails([&] { pmdata::select(dataset, {"", "1970-02-30", ""}); }, "invalid date");
    auto partial = dataset;
    partial.files.erase("chainlink_streams");
    fails([&] { pmdata::select(partial, {}); }, "1970-01-01");
    check(pmdata::select(partial, {"", "", "", false})->markets().size() == 1, "optional BTC");
    auto broken = books;
    broken.erase("pc_price");
    write(l2, broken);
    check(pmdata::inspect(root).warnings.at(0).find("pc_price") != std::string::npos,
          "missing column");
    write(l2, books);
    auto nulls = catalog;
    nulls["winning_outcome"] = empty(arrow::utf8(), 1);
    write(file, nulls);
    check(run(*pmdata::select(pmdata::inspect(root), {}), {}, factory).unsettled.at(0).yes == 7,
          "null outcome");
    nulls["start_time"] = empty(arrow::int64(), 1);
    write(file, nulls);
    fails([&] { pmdata::inspect(root); }, "null start_time");
    write(file, catalog);
    // The first snapshot lives in the preceding partition and arrives pre-open.
    auto adjacent = root / "l2/date=1969-12-31/part-001.parquet";
    Columns first, secondBook;
    for (auto& [key, array] : books) {
        first[key] = array->Slice(0, 1);
        secondBook[key] = array->Slice(1, 1);
    }
    first["local_timestamp"] = times({-1});
    write(adjacent, first);
    write(l2, secondBook);
    auto split = pmdata::select(pmdata::inspect(root), {"", "1970-01-01", "1970-01-02"});
    check(run(*split, {}, factory).orders == expected.orders, "adjacent pre-open book");
    auto fallback = secondBook;
    fallback["event_type"] = strings({"market_resolved"});
    fallback["winning_outcome"] = strings({"yes"});
    fallback["local_timestamp"] = times({450 * second});
    auto extra = root / "l2/date=1970-01-01/part-002.parquet";
    write(extra, fallback);
    auto unknown = catalog;
    unknown["winning_outcome"] = empty(arrow::utf8(), 1);
    write(file, unknown);
    check(run(*pmdata::select(pmdata::inspect(root), {}), {}, factory).cash == expected.cash,
          "L2 fallback");
    fs::remove(extra);
    fs::remove(adjacent);
    write(l2, books);
    write(file, catalog);
    auto twap = signals;
    twap["bid"] = strings({"none", "none"});
    twap["ask"] = strings({"none", "none"});
    write(root / "chainlink_streams_twap60s/date=1970-01-01/BTCUSD.parquet", twap);
    std::ostringstream report;
    check(pmdata::validate(root, {}, report), "validation success");
    for (auto phrase :
         {"rows: 2", "market_slug: string", "pc_price: double", "Integrity errors: 0"})
        check(report.str().find(phrase) != std::string::npos, phrase);
    std::ostringstream invalid;
    write(l2, broken);
    check(!pmdata::validate(root, {}, invalid) &&
              invalid.str().find("pc_price missing") != std::string::npos,
          "validation error context");
    write(l2, books);
    std::ostringstream nullReport;
    write(file, nulls);
    check(!pmdata::validate(root, {}, nullReport) &&
              nullReport.str().find("row 1: null start_time") != std::string::npos,
          "invalid row report");
    write(file, catalog);

    // Repeat the hand-checkable input across a UTC day. The extra catalogue
    // market starts exactly at the exclusive end and must never be loaded.
    constexpr int perDay = 288;
    std::vector<Time> starts, ends, receipts, bookTimes, observations, arrivals;
    std::vector<std::string> slugs, bookSlugs;
    for (Time i = 0; i <= perDay; ++i) {
        Time start = i * 300;
        starts.push_back(start);
        ends.push_back(start + 300);
        receipts.push_back((start + 450) * second);
        slugs.push_back("market-" + std::to_string(i));
        if (i == perDay)
            break;
        for (auto time : local) {
            bookSlugs.push_back(slugs.back());
            bookTimes.push_back(start * second + time);
        }
        for (auto time : observed)
            observations.push_back(start + time);
        for (auto time : received)
            arrivals.push_back(start * second + time);
    }
    auto dailyRoot = fs::path("PMData day");
    write(dailyRoot / "markets.parquet",
          {{"market_slug", strings(slugs)},
           {"start_time", times(starts)},
           {"end_time", times(ends)},
           {"resolved_received_at", times(receipts)},
           {"winning_outcome", strings(std::vector<std::string>(perDay + 1, "yes"))},
           {"l2_rows", times(std::vector<Time>(perDay + 1, 2))}});
    auto repeat = [=](Columns cols) {
        for (auto& entry : cols)
            entry.second = unwrap(arrow::Concatenate(arrow::ArrayVector(perDay, entry.second)));
        return cols;
    };
    auto dayBooks = repeat(books);
    dayBooks["market_slug"] = strings(bookSlugs);
    dayBooks["local_timestamp"] = times(bookTimes);
    write(dailyRoot / l2.lexically_relative(root), dayBooks);
    auto daySignals = repeat(signals);
    daySignals["observationsTimestamp"] = times(observations);
    daySignals["receiveMicrosecondTimestamp"] = times(arrivals);
    write(dailyRoot / btc.lexically_relative(root), daySignals);
    auto multiple = pmdata::inspect(dailyRoot);
    pmdata::Selection firstDay;
    firstDay.day = "1970-01-01";
    auto daily = pmdata::select(multiple, firstDay);
    auto dayResult = run(*daily, {}, factory);
    check(dayResult.closes.size() == perDay && dayResult.orders.size() == perDay &&
              dayResult.fills.size() == 2 * perDay && dayResult.settlements.size() == perDay &&
              dayResult.cash == 100 * usd + perDay * 2914500LL,
          "full day ledger");
    check(pmdata::select(multiple, {"market-175", "", ""})->markets().size() == 1,
          "market selection");
    // Force more than one sorted run and interleave two independent cursors.
    pmdata::Replay replay;
    constexpr int count = 140000;
    for (int i = count; i > 0; --i)
        replay.add({Id{1}, i, i, 0, Change{true, 500000, i}});
    replay.finish();
    auto a = replay.open(), b = replay.open();
    for (int i = 1; i <= count; ++i)
        check(a->next().value().available == i, "cache merge order");
    check(!a->next() && b->next().value().available == 1, "independent cursors");
} catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
}
