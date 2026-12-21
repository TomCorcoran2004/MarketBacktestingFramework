#pragma once
#include "core.hpp"
#include <functional>
#include <string_view>
namespace sim {
struct View {
    Market market;
    Time now;
    std::optional<Money> btc, yes_ask, no_ask;
};
using Submit = std::function<void(Order)>;
struct Strategy {
    virtual ~Strategy() = default;
    virtual void on_market_open(const View&) {}
    virtual void on_update(const View&, const Submit&) = 0;
    virtual void on_fill(const Fill&) {}
    virtual void on_market_close(const View&) {}
};
using Factory = std::function<std::unique_ptr<Strategy>()>;
using Settings = std::map<std::string, Money>;
struct Parameter {
    std::string name, unit;
    Money initial, min, max;
};
struct Definition {
    std::string_view id;
    std::vector<std::string> feeds;
    std::vector<Parameter> parameters;
    std::function<Factory(Settings)> create;
    Factory configure(Settings values = {}) const;
};
const Definition& strategy(std::string_view id);
Result run(const Source&, const Config&, const Factory&);
} // namespace sim
