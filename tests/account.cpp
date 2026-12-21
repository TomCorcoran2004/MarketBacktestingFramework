#include "backtest.hpp"

int main() {
    market::Account account{1900};
    account.trade(1100);
    account.trade(0);
    account.trade(-1);
    if (account.cash != 1900 || account.shares || account.sales) return 1;

    account.trade(1000);
    account.trade(900);
    account.trade(800);
    if (account.cash || account.shares != 2 || account.equity(800) != 1600) return 2;

    account.trade(1100);
    if (account.cash != 2200 || account.shares || account.sales != 1) return 3;
}
