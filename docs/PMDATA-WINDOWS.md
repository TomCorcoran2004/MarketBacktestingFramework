# Run and test in Visual Studio 2022

Use Visual Studio 2022 on Windows 10/11 x64. Everything below runs from the
IDE. Leave the startup arguments empty.

## Open and build

1. In **Visual Studio Installer**, select **Modify** on Visual Studio 2022.
   Install **Desktop development with C++** with the MSVC v143 x64 tools,
   a Windows SDK, **C++ CMake tools for Windows**, and **vcpkg package
   manager**. Use an up-to-date Visual Studio 2022 installation.
2. In Visual Studio, choose **Git → Clone Repository** for
   `https://github.com/TomCorcoran2004/MarketBacktestingFramework.git`,
   or **File → Open → Folder** for your existing checkout. Open the folder
   containing `CMakePresets.json`. For PR #3, use **Git → Manage Branches**,
   fetch, and check out `origin/feature/pmdata-replay` as a local branch.
3. Choose the local machine and **Windows x64 Release with PMData**
   (`windows-pmdata`) in the CMake configuration dropdown. If the presets
   are missing, enable CMake presets under **Tools → Options → CMake →
   General** and reopen the folder.
4. Watch **View → Output → CMake**. The first configuration downloads and
   builds Arrow, Parquet and Zstandard with vcpkg. This needs internet access
   and may take a while. The preset uses the static x64 Windows triplet.
   If CMake cannot find vcpkg, check the installer component, restart the
   IDE and select **Project → Delete Cache and Reconfigure**. An existing
   bootstrapped installation identified by `VCPKG_ROOT` also works.
5. Select **Build → Build All**. In **Test → Test Explorer**, choose
   **Run All Tests**. Expect 12 passing tests including the generated Parquet
   data and menu sessions. Tests need no local dataset.
6. Select **MarketBacktest.exe** in the startup item dropdown. Use
   **Ctrl+F5** to run or **F5** to debug. Type a number at the console
   prompt and press Enter. Results stay visible and the menu returns after
   each operation. Enter **0** to exit.

The **Windows x64 Release fixtures only** preset skips vcpkg and Parquet.
It supports the built-in example and six tests. To run the separate original
demo, select **MarketDemo.exe** and press **Ctrl+F5**. Expect $100.90 equity
and two sales. Switch back to **MarketBacktest.exe** for the checks below.

## Check the built-in example

Choose **1**. Press Enter twice to use `btc_move` and its defaults. Expect
seven shares filled, $0.085500 fees and $102.914500 final cash. Repeat with
**1**, **1**, **y** and enter **7** at `threshold_bps`. Leave other fields
blank. Expect zero orders and $100.000000. Each run starts from defaults.

## Check your local release before merging

Use the PMData preset. The synthetic tests cannot establish compatibility
with your Hugging Face files. Keep the dataset outside the checkout.

1. Choose **3** and paste the directory containing `markets.parquet`,
   `l2` and `chainlink_streams`, for example `D:\Market Data\pm_dataset`.
   You can also paste the full path to `markets.parquet`. Quoted paths
   from Explorer work. Choose scope **4** for all markets and press Enter
   for `btc_move`. This checks the required BTC signal feed too.
2. Read the validation output. Each Parquet file lists rows, row groups,
   column names and Arrow types. Check the summary for **Integrity errors: 0**.
   The reference release has 4,032 markets, 3,990 recorded winners and 42
   unknown outcomes. Investigate differences, timestamp units and warnings
   before interpreting a replay. Other releases may have different counts.
3. Choose **2** and press Enter to reuse the path for this session. Copy a
   market slug and note its UTC date. The listing shows ID, date and slug.
4. Choose **4**, press Enter for the path, choose scope **1**, and paste
   the exact slug. Press Enter twice for default strategy and settings.
   Check **Markets replayed: 1**, fills, fees and the final balance.
5. Choose **4**, press Enter, choose scope **2**, and enter a full UTC day
   from the listing in `YYYY-MM-DD` format. Press Enter twice. Compare
   **Markets replayed** with the catalogue for that day. A complete day of
   five-minute markets normally has 288 starts. Scope **3** accepts a date
   range with an inclusive first day and exclusive end day. Scope **4**
   replays the entire archive and can use substantial temporary disk space.

Validation scans schemas across the dataset. The chosen scope limits replay
row checks. Validation checks catalogue identities and windows, partition
coverage, L2 snapshots and changes, resolutions, Chainlink decimals and
optional TWAP values. Trades and on-chain fills receive metadata inspection
only. The row scan stops at the first fatal error. Record the affected
file name, detected schema and diagnostic without sharing private paths.
Correct any issues and rerun validation before merging.

A real market may produce zero orders. Check missing opening BTC, invalid
books and backwards receipts. Unsettled holdings should produce
`Incomplete` with no final return. Real-data profit has no fixed expected value.
