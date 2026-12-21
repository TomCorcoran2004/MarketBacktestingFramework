# Market Backtesting Framework

A C++ project for developing and testing market trading simulations.

## Run the demo on Windows x64

Copy MarketDemo.exe to your Desktop and double-click it. Press Enter to close.
The demo uses four synthetic daily prices and needs no data files or network access.

Starting with $100, it buys one share at $10 or less when affordable and sells
all shares above $10. It assumes immediate fills at the observed price, no fees
or slippage, and values open shares at the last price. Expect two sales and
$100.90 in final equity, a $0.90 profit. This is a simulation only.

## Build from source

Install Visual Studio 2022 with Desktop development with C++, a Windows SDK
and CMake 3.21 or later. In PowerShell from the repository root run

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
Copy-Item .\build\Release\MarketDemo.exe ([Environment]::GetFolderPath('Desktop'))
```

The C++20 demo has no third-party dependencies. To use the optional vcpkg
manifest, set VCPKG_ROOT to your bootstrapped vcpkg checkout and use this
configure command in a fresh build directory before building and testing.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows-static
```

On Linux with a C++20 compiler and CMake, run

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/MarketDemo --no-pause
```

## Offline backtest (milestone 1)

The default build also produces MarketCore and MarketBacktest. No external
data, GUI, or third-party libraries are needed. After the build above, run

```powershell
.\build\Release\MarketBacktest.exe --fixture partial_fill --strategy btc_move
```

```sh
./build/MarketBacktest --fixture partial_fill --strategy btc_move
./build/MarketBacktest --fixture partial_fill --strategy btc_move --set threshold_bps=7
./build/MarketBacktest --fixture partial_fill --strategy do_nothing
```

For core tests without the fixture CLI, configure a separate build. On Windows
add the Visual Studio generator and architecture flags shown above.

```sh
cmake -S . -B build/core -DCMAKE_BUILD_TYPE=Release -DBUILD_BACKTEST_CLI=OFF
cmake --build build/core --config Release
ctest --test-dir build/core -C Release --output-on-failure
```

The fixture opens at time zero with BTC at $60,000. At 30 seconds a six
basis point rise triggers one YES buy. The book changes 50 ms later.
At 100 ms after submission the order takes four shares at $0.55 and three
at $0.60. The remaining three cancel. Cash at close is $95.914500 after
$0.085500 in fees. At 450 seconds YES pays out, leaving $102.914500
(net +$2.914500). Both control commands keep the starting $100.

Repeat `--set name=value` to override defaults without rebuilding.

| Setting | Default | Allowed values |
| --- | --- | --- |
| starting_cash_usd | 100 | Nonnegative USD fitting signed 64-bit microdollars |
| fee_rate | 0.05 | 0 to 1 |
| delay_ms | 100 | Nonnegative, microsecond precision, minimum effective delay 1 µs |
| initial_tick_usd | 0.01 | Greater than 0 and less than 1 |
| max_shares_per_outcome | 100 | 1 to 1,000,000 |
| btc_move wait_seconds | 30 | 0 to 86,400 |
| btc_move threshold_bps | 5 | 0 to 10,000 |
| btc_move shares | 10 | 1 to 1,000,000 |
| btc_move max_price | 0.60 | Greater than 0 and less than 1 |

The last four names omit the strategy prefix on the command line. USD and
rates accept six decimal places. Counts, seconds and basis points are integers.
BTC is a signal only. A fall selects NO, whose asks mirror YES bids at
$1 minus the bid. Both sides share depth until a level refresh or snapshot.
Orders are immediate-or-cancel and use whole shares. The simulation assumes
no further market impact. Fees per filled level are quantity × rate × price ×
(1 − price), rounded half up to a microdollar. This rate is illustrative.
Sales use FIFO cost. Expired shares remain pending until a recorded result
pays $1 per winner and zero per loser. Missing results leave exposure open
and the run incomplete. Cash excludes pending shares.

To try another decision rule, copy `Move` in `src/sim/strategy.cpp`, edit
`on_update`, then copy its registry entry with a new ID and factory.
The engine creates fresh strategy state per market and run. A source supplies
public market windows and a fresh ordered event cursor. Only the engine
receives resolution events. The demo's $10 rule stays separate.
