#include "sim/strategy.hpp"
#include <algorithm>
#include <charconv>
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
int main(int argc, char** argv) try {
    std::string fixture, id = "btc_move";
    std::map<std::string, std::string> raw;
    for (int i = 1; i < argc; i += 2) {
        if (i + 1 >= argc)
            throw std::invalid_argument("missing argument");
        std::string key = argv[i], value = argv[i + 1];
        if (key == "--fixture")
            fixture = value;
        else if (key == "--strategy")
            id = value;
        else if (key == "--set") {
            auto eq = value.find('=');
            if (eq == value.npos || !raw.emplace(value.substr(0, eq), value.substr(eq + 1)).second)
                throw std::invalid_argument("expected unique name=value");
        } else
            throw std::invalid_argument("unknown option: " + key);
    }
    if (fixture != "partial_fill")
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
    auto r = run(partial_fill(), config, definition.configure(settings));
    std::cout << "Orders: " << r.orders.size() << "\n";
    for (auto& q : r.orders)
        std::cout << q.decision << " us: " << q.order.reason_bps << " bps, " << q.filled << "/"
                  << q.order.quantity << " " << (q.order.outcome == Outcome::Yes ? "YES" : "NO")
                  << " " << q.status << "\n";
    for (auto& f : r.fills) {
        std::cout << f.time << " us: " << f.quantity << " at ";
        dollars(f.price);
        std::cout << "\n";
    }
    for (auto& b : r.closes) {
        std::cout << "Close: ";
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
} catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
}
