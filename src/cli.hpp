#pragma once
#include <map>
#include <string>

struct Options {
    std::string path, slug, from, until, day;
    bool inspect = false, validate = false;
    std::string fixture, id = "btc_move";
    std::map<std::string, std::string> raw;

    void set(const std::string& assignment);
    int execute() const;
};

int interactive();
