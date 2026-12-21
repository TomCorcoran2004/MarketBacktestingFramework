#include "backtest.hpp"
#include <stdio.h>
#include <string.h>

int main(int argc, char** argv) {
    constexpr int prices[]{1000, 1050, 980, 1020};
    market::Account account;
    const int initial = account.cash;

    puts("Market Backtesting Framework | Demo\n"
         "Buy one share at $10 or less. Sell all above $10.\n"
         "Starting cash: $100.00\n\n"
         "Day    Price    Action    Shares     Cash");
    int day = 0;
    for (int price : prices) {
        const int previous = account.shares;
        account.trade(price);
        const char* action = account.shares > previous ? "Buy" :
                             account.shares < previous ? "Sell" : "Hold";
        printf("%3d   %6.2f    %-6s    %4d   %7.2f\n",
               ++day, price / 100.0, action, account.shares, account.cash / 100.0);
    }
    const int final_value = account.equity(prices[day - 1]);
    printf("\nFinal equity: $%.2f    Profit: $%.2f    Sales: %d\n",
           final_value / 100.0, (final_value - initial) / 100.0, account.sales);
    if (argc == 1 || strcmp(argv[1], "--no-pause") != 0) {
        puts("\nPress Enter to exit.");
        getchar();
    }
}
