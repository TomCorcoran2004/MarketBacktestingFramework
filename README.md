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
