#pragma once
#include "sim/core.hpp"
#include <filesystem>
#include <iosfwd>
#include <string_view>
namespace pmdata {
namespace fs = std::filesystem;
struct Entry {
    sim::Market market;
    std::string slug;
    std::optional<sim::Outcome> winner;
    std::optional<sim::Time> receipt;
    std::int64_t rows;
};
struct Dataset {
    fs::path root;
    std::vector<Entry> entries;
    std::map<std::string, std::map<std::string, std::vector<fs::path>>> files;
    std::vector<std::string> warnings;
};
struct Selection {
    std::string slug, from, until;
    bool require_btc = true;
    std::string day{};
};
bool validate(const fs::path&, const Selection&, std::ostream&);
Dataset inspect(fs::path path);
std::unique_ptr<sim::Source> select(const Dataset&, const Selection&);
std::string date(sim::Time);
sim::Money decimal(std::string_view);
} // namespace pmdata
