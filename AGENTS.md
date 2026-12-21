# Market Backtesting Framework

## Build and test
- Target Windows 10/11 x64 with Visual Studio 2022, MSVC, the Windows SDK and CMake 3.21+. Use standard C++20 with extensions disabled. Keep the simulation portable to GCC and Clang.
- Follow the README commands from the repository root. Use out-of-source builds under build/. Run CTest in Release and run MarketDemo --no-pause after changes. Report the platform tested and any unverified Windows behavior.
- Use vcpkg manifest mode for third-party libraries. Declare direct dependencies in vcpkg.json, pin a builtin-baseline when adding the first package, and link imported CMake targets privately where possible. Use x64-windows-static with the static MSVC runtime. Keep local paths and toolchains out of version control.
- Keep generated files, binaries, credentials and private market data out of source commits.

## Implementation
- Separate simulation logic from console output and file access. Prefer value types, RAII and standard library facilities. Keep compiler warnings enabled.
- Represent money in integer minor units. Check ranges before extending the demo to external inputs or larger balances. Document currency, rounding, fees, fill timing and end-of-run valuation.
- Process observations chronologically. Never use future data for decisions. Document any simplified execution assumptions in examples.
- Add deterministic tests for changed behavior, including boundary prices, available cash, open positions and realized results. Ensure checks still run with NDEBUG. Update README examples when output changes.

## Git workflow

- Never push directly to main.
- Never merge your own pull requests.
- Start each task from the latest main branch.
- Create a descriptive feature or fix branch.
- Keep changes focused on the assigned task.
- Compile and run tests before committing.
- Push the completed branch to GitHub.
- Open a pull request targeting main.
- Include a summary, test results and known limitations.
- Wait for human review and approval.
