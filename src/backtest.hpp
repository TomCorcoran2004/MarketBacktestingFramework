#pragma once

namespace market {
struct Account {
    int cash = 10000; // USD cents
    int shares = 0;
    int sales = 0;

    // Buy one share at or below $10 and sell all above $10.
    constexpr void trade(int price) {
        if (price <= 0) return;
        if (price <= 1000 && cash >= price) {
            cash -= price;
            ++shares;
        } else if (price > 1000 && shares > 0) {
            cash += shares * price;
            shares = 0;
            ++sales;
        }
    }

    constexpr int equity(int price) const {
        return cash + shares * price;
    }
};
}
