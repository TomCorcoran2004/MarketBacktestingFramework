#include "cli.hpp"
#include "sim/strategy.hpp"
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#include <fcntl.h>
#include <filesystem>
#include <io.h>
#endif

namespace {
struct EndOfInput {};

std::string prompt(const std::string& label) {
    std::cout << label << "> " << std::flush;
    std::string line;
#ifdef _WIN32
    // Use the wide console for pasted paths. Redirected input stays UTF-8.
    if (_isatty(_fileno(stdin))) {
        std::wstring wide;
        if (!std::getline(std::wcin, wide))
            throw EndOfInput{};
        auto utf8 = std::filesystem::path(wide).u8string();
        line.assign(utf8.begin(), utf8.end());
    } else {
#endif
        if (!std::getline(std::cin, line))
            throw EndOfInput{};
#ifdef _WIN32
    }
#endif
    const auto first = line.find_first_not_of(" \t\r");
    if (first == line.npos)
        return {};
    return line.substr(first, line.find_last_not_of(" \t\r") - first + 1);
}

#ifdef ENABLE_PMDATA
std::string required(const std::string& label) {
    auto value = prompt(label);
    if (value.empty())
        throw std::invalid_argument("A value is required for " + label);
    return value;
}

void dataset(Options& options, std::string& lastPath) {
    auto path = prompt("Dataset folder or markets.parquet" +
                       (lastPath.empty() ? std::string{} : " [" + lastPath + "]"));
    if (path.size() >= 2 && path.front() == '"' && path.back() == '"')
        path = path.substr(1, path.size() - 2);
    if (!path.empty())
        lastPath = path;
    if (lastPath.empty())
        throw std::invalid_argument("Enter a dataset path.");
    options.path = lastPath;
    if (options.inspect)
        return;

    auto scope = prompt("1 Single market   2 UTC day   3 UTC range   4 All markets");
    if (scope == "1")
        options.slug = required("Market slug");
    else if (scope == "2")
        options.day = required("UTC day (YYYY-MM-DD)");
    else if (scope == "3") {
        options.from = required("First UTC day (YYYY-MM-DD)");
        options.until = required("Exclusive end day (YYYY-MM-DD)");
    } else if (scope != "4")
        throw std::invalid_argument("Choose a scope from 1 to 4.");
}
#endif

void configure(Options& options) {
    auto choice = prompt("Strategy [1 btc_move]   2 do_nothing");
    if (choice == "2")
        options.id = "do_nothing";
    else if (!choice.empty() && choice != "1")
        throw std::invalid_argument("Choose strategy 1 or 2.");
    if (options.validate)
        return;
    auto edit = prompt("Customize settings? (y/N)");
    if (edit.empty() || edit == "n" || edit == "N")
        return;
    if (edit != "y" && edit != "Y")
        throw std::invalid_argument("Enter y or n.");

    std::cout << "Press Enter to keep each default.\n";
    auto ask = [&](const std::string& name, std::string initial) {
        auto value = prompt(name + " [" + initial + "]");
        if (!value.empty())
            options.raw.emplace(name, value);
    };
    const sim::Config defaults;
    ask("starting_cash_usd", std::to_string(double(defaults.cash) / sim::usd));
    ask("delay_ms", std::to_string(double(defaults.delay) / 1000));
    ask("fee_rate", std::to_string(double(defaults.fee_rate) / sim::usd));
    ask("initial_tick_usd", std::to_string(double(defaults.tick) / sim::usd));
    ask("max_shares_per_outcome", std::to_string(defaults.limit));
    for (const auto& p : sim::strategy(options.id).parameters) {
        auto initial = p.unit == "USD" ? std::to_string(double(p.initial) / sim::usd)
                                       : std::to_string(p.initial);
        ask(p.name, initial);
    }
}
} // namespace

int interactive() {
#ifdef _WIN32
    if (_isatty(_fileno(stdin)))
        _setmode(_fileno(stdin), _O_U16TEXT);
#endif
#ifdef ENABLE_PMDATA
    std::string lastPath;
#endif
    for (;;) {
        try {
            std::cout << "\nMarket Backtest\n1  Run the partial-fill fixture\n"
#ifdef ENABLE_PMDATA
                         "2  Inspect dataset and list market slugs\n"
                         "3  Validate dataset\n"
                         "4  Run historical replay\n"
#else
                         "For historical data select the windows-pmdata preset.\n"
#endif
                         "0  Exit\n";
            auto choice = prompt("Choice");
            if (choice == "0")
                return 0;
            Options options;
            if (choice == "1") {
                options.fixture = "partial_fill";
#ifdef ENABLE_PMDATA
            } else if (choice == "2" || choice == "3" || choice == "4") {
                options.inspect = choice == "2";
                options.validate = choice == "3";
                dataset(options, lastPath);
#endif
            } else {
                std::cout << "Choose a listed number.\n";
                continue;
            }
            if (!options.inspect)
                configure(options);
            std::cout << "Running...\n" << std::flush;
            if (options.execute() != 0)
                std::cout << "Validation failed. Review the errors above.\n";
        } catch (const EndOfInput&) {
            return 0;
        } catch (const std::exception& e) {
            std::cerr << "Error: " << e.what() << "\n";
        }
    }
}
