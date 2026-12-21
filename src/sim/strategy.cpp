#include "strategy.hpp"
#include <stdexcept>
namespace sim {
namespace {
struct Idle : Strategy {
    void on_update(const View&, const Submit&) override {}
};
struct Move : Strategy {
    Time wait;
    Money threshold, cap;
    int shares;
    std::optional<Money> anchor;
    bool attempted = false;
    explicit Move(const Settings& p)
        : wait(p.at("wait_seconds") * second), threshold(p.at("threshold_bps")),
          cap(p.at("max_price")), shares(static_cast<int>(p.at("shares"))) {}
    void on_market_open(const View& v) override { anchor = v.btc; }
    void on_update(const View& v, const Submit& submit) override {
        if (attempted || !anchor || !v.btc ||
            static_cast<std::uint64_t>(v.now) - static_cast<std::uint64_t>(v.market.start) <
                static_cast<std::uint64_t>(wait))
            return;
        auto delta = *v.btc - *anchor;
        auto magnitude = delta < 0 ? -delta : delta;
        // Compare integer basis points exactly, including the threshold itself.
        if (!delta || magnitude * 10000 < threshold * *anchor)
            return;
        auto ask = delta > 0 ? v.yes_ask : v.no_ask;
        if (!ask || *ask > cap)
            return;
        submit({delta > 0 ? Outcome::Yes : Outcome::No, Side::Buy, shares, cap,
                static_cast<double>(delta * 10000) / static_cast<double>(*anchor)});
        attempted = true;
    }
};
} // namespace
Factory Definition::configure(Settings values) const {
    for (auto& p : parameters) {
        auto value = values.try_emplace(p.name, p.initial).first->second;
        if (value < p.min || value > p.max)
            throw std::invalid_argument("out of range: " + p.name);
    }
    if (values.size() != parameters.size())
        throw std::invalid_argument("unknown strategy setting");
    return create(values);
}
const Definition& strategy(std::string_view id) {
    static const Definition registry[]{
        {"do_nothing", {}, {}, [](Settings) { return [] { return std::make_unique<Idle>(); }; }},
        {"btc_move",
         {"book", "btc"},
         {{"wait_seconds", "seconds", 30, 0, 86400},
          {"threshold_bps", "bps", 5, 0, 10000},
          {"shares", "shares", 10, 1, 1000000},
          {"max_price", "USD", 600000, 1, usd - 1}},
         [](Settings p) { return [p] { return std::make_unique<Move>(p); }; }}};
    for (auto& d : registry)
        if (d.id == id)
            return d;
    throw std::invalid_argument("unknown strategy");
}
} // namespace sim
