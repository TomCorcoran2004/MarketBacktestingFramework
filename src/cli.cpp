#include "cli.hpp"
#include "sim/strategy.hpp"
#ifdef ENABLE_PMDATA
#include "data/pmdata.hpp"
#endif
#include <algorithm>
#include <charconv>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <stdexcept>
using namespace sim;

namespace {
Money number(std::string_view text, int decimals = 0) {
    Money value = 0;
    auto dot = text.find('.');
    auto whole = text.substr(0, dot);
    auto fraction = dot == text.npos ? std::string_view{} : text.substr(dot + 1);
    if (whole.empty() || fraction.size() > static_cast<unsigned>(decimals) ||
        (dot != text.npos && fraction.empty()) ||
        text.find_first_not_of("0123456789.") != text.npos)
        throw std::invalid_argument("invalid number");
    auto digits =
        std::string(whole) + std::string(fraction) + std::string(decimals - fraction.size(), '0');
    auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
    if (error != std::errc{} || end != digits.data() + digits.size())
        throw std::invalid_argument("invalid number");
    return value;
}
void dollars(Money amount) {
    if (amount < 0)
        std::cout << "-";
    std::cout << "$" << std::abs(amount / usd) << "." << std::setfill('0') << std::setw(6)
              << std::abs(amount % usd);
}
} // namespace
#if defined(_WIN32) && defined(ENABLE_PMDATA)
int wmain(int argc, wchar_t** args) try {
    std::vector<std::string> argv;
    for (int i = 0; i < argc; ++i) {
        auto bytes = std::filesystem::path(args[i]).u8string();
        argv.emplace_back(bytes.begin(), bytes.end());
    }
#else
int main(int argc, char** argv) try {
#endif
    if (argc == 1)
        return interactive();
    Options options;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--validate") {
            options.validate = true;
            continue;
        }
        if (std::string_view(argv[i]) == "--inspect") {
            options.inspect = true;
            continue;
        }
        if (i + 1 >= argc)
            throw std::invalid_argument("missing argument");
        std::string key = argv[i], value = argv[++i];
        if (value.empty())
            throw std::invalid_argument("empty argument");
        if (key == "--data")
            options.path = value;
        else if (key == "--day")
            options.day = value;
        else if (key == "--market")
            options.slug = value;
        else if (key == "--from")
            options.from = value;
        else if (key == "--until")
            options.until = value;
        else if (key == "--fixture")
            options.fixture = value;
        else if (key == "--strategy")
            options.id = value;
        else if (key == "--set") {
            options.set(value);
        } else
            throw std::invalid_argument("unknown option: " + key);
    }
    return options.execute();
} catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
}

void Options::set(const std::string& assignment) {
    auto eq = assignment.find('=');
    if (eq == assignment.npos ||
        !raw.emplace(assignment.substr(0, eq), assignment.substr(eq + 1)).second)
        throw std::invalid_argument("expected unique name=value");
}

int Options::execute() const {
    if (!path.empty() && !fixture.empty())
        throw std::invalid_argument("choose --data or --fixture");
    if (inspect && validate)
        throw std::invalid_argument("choose --inspect or --validate");
    if (path.empty() &&
        (inspect || validate || !day.empty() || !slug.empty() || !from.empty() || !until.empty()))
        throw std::invalid_argument("selection requires --data");
    if (path.empty() && fixture != "partial_fill")
        throw std::invalid_argument("expected --fixture partial_fill");
    auto& definition = strategy(id);
    Config config;
    Settings settings;
    for (auto& [name, value] : raw) {
        if (name == "starting_cash_usd")
            config.cash = number(value, 6);
        else if (name == "fee_rate")
            config.fee_rate = number(value, 6);
        else if (name == "initial_tick_usd")
            config.tick = number(value, 6);
        else if (name == "delay_ms")
            config.delay = number(value, 3);
        else if (name == "max_shares_per_outcome") {
            auto n = number(value);
            if (n > 1000000)
                throw std::invalid_argument("position limit too large");
            config.limit = static_cast<int>(n);
        } else {
            auto it = std::find_if(definition.parameters.begin(), definition.parameters.end(),
                                   [&](auto& p) { return p.name == name; });
            if (it == definition.parameters.end())
                throw std::invalid_argument("unknown setting: " + name);
            settings[name] = number(value, it->unit == "USD" ? 6 : 0);
        }
    }
    auto factory = definition.configure(settings);
    std::unique_ptr<Source> source;
    if (path.empty())
        source = std::make_unique<MemorySource>(partial_fill());
    else {
#ifdef ENABLE_PMDATA
        auto root = std::filesystem::path(std::u8string(path.begin(), path.end()));
        bool btc = std::find(definition.feeds.begin(), definition.feeds.end(), "btc") !=
                   definition.feeds.end();
        pmdata::Selection selection{slug, from, until, btc, day};
        if (validate)
            return pmdata::validate(root, selection, std::cout) ? 0 : 1;
        auto dataset = pmdata::inspect(root);
        auto missing = std::count_if(dataset.entries.begin(), dataset.entries.end(),
                                     [](auto& e) { return !e.winner; });
        std::cout << "PMData (YES book), markets: " << dataset.entries.size()
                  << ", unknown outcomes: " << missing << "\n";
        if (!dataset.entries.empty())
            std::cout << "UTC starts: " << pmdata::date(dataset.entries.front().market.start)
                      << " to " << pmdata::date(dataset.entries.back().market.start) << "\n";
        for (auto& [name, dates] : dataset.files)
            std::cout << name << ": " << dates.size() << " partitions\n";
        for (auto& warning : dataset.warnings)
            std::cerr << warning << "\n";
        if (inspect) {
            for (auto& e : dataset.entries)
                std::cout << static_cast<unsigned>(e.market.id) << " "
                          << pmdata::date(e.market.start) << " " << e.slug << "\n";
            return 0;
        }
        source = pmdata::select(dataset, selection);
        for (auto& warning : source->warnings)
            std::cerr << warning << "\n";
#else
        throw std::invalid_argument("rebuild with -DENABLE_PMDATA=ON for --data");
#endif
    }
    auto r = run(*source, config, factory);
    if (!path.empty())
        std::cout << "Markets replayed: " << r.closes.size()
                  << "\nBackwards receipts: " << r.backwards
                  << ", invalid books: " << r.invalid_books
                  << ", missing opening BTC: " << r.skipped << "\n";
    std::cout << "Orders: " << r.orders.size() << "\n";
    for (auto& q : r.orders)
        std::cout << "Market " << static_cast<unsigned>(q.id) << " " << q.decision
                  << " us: " << q.order.reason_bps << " bps, " << q.filled << "/"
                  << q.order.quantity << " " << (q.order.outcome == Outcome::Yes ? "YES" : "NO")
                  << " " << q.status << "\n";
    for (auto& f : r.fills) {
        std::cout << "Market " << static_cast<unsigned>(f.id) << " " << f.time
                  << " us: " << f.quantity << " at ";
        dollars(f.price);
        std::cout << "\n";
    }
    for (auto& b : r.closes) {
        std::cout << "Market " << static_cast<unsigned>(b.id) << " Close: ";
        dollars(b.cash);
        std::cout << ", " << b.yes << " YES, " << b.no << " NO\n";
    }
    std::cout << "Fees: ";
    dollars(r.fees);
    std::cout << "\nFinal cash: ";
    dollars(r.cash);
    if (r.unsettled.empty()) {
        std::cout << "\nNet profit: ";
        dollars(r.cash - config.cash);
    } else
        std::cout << "\nIncomplete";
    std::cout << "\n";
    return 0;
}
