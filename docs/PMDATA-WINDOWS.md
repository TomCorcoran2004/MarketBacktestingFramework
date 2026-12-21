# Windows pre-merge check for PMData

Use Windows 10/11 x64, Git, CMake 3.21+ and Visual Studio 2022 with
**Desktop development with C++**, MSVC v143 and a Windows SDK. Run these
blocks in the same PowerShell session from your repository root. Keep your
dataset outside the checkout. The first build needs internet access and
can take a while to compile Arrow. Replay and tests run offline.

## 1. Build the review branch

Start with a clean working directory. If you already have a bootstrapped
vcpkg checkout, set `$env:VCPKG_ROOT` to its directory. Otherwise this
block installs a local copy under the ignored build directory.

```powershell
git fetch origin feature/pmdata-replay
if ($LASTEXITCODE) { throw 'Fetch failed' }
git switch --detach FETCH_HEAD
if ($LASTEXITCODE) { throw 'Checkout failed' }
git rev-parse HEAD

if (!$env:VCPKG_ROOT) {
    $env:VCPKG_ROOT = Join-Path $PWD 'build\vcpkg'
    if (!(Test-Path "$env:VCPKG_ROOT\vcpkg.exe")) {
        git clone --branch 2025.06.13 https://github.com/microsoft/vcpkg.git $env:VCPKG_ROOT
        if ($LASTEXITCODE) { throw 'vcpkg clone failed' }
        & "$env:VCPKG_ROOT\bootstrap-vcpkg.bat" -disableMetrics
        if ($LASTEXITCODE) { throw 'vcpkg bootstrap failed' }
    }
}
cmake -S . -B build/pm-win -G "Visual Studio 17 2022" -A x64 "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows-static -DENABLE_PMDATA=ON -DBUILD_TESTING=ON
if ($LASTEXITCODE) { throw 'Configure failed' }
cmake --build build/pm-win --config Release --parallel 2
if ($LASTEXITCODE) { throw 'Build failed' }
ctest --test-dir build/pm-win -C Release --output-on-failure
if ($LASTEXITCODE) { throw 'CTest failed' }
& .\build\pm-win\Release\MarketDemo.exe --no-pause
$exe = (Resolve-Path '.\build\pm-win\Release\MarketBacktest.exe').Path
& $exe --fixture partial_fill --strategy btc_move
```

Expect ten passing tests, demo equity of $100.90, and synthetic final
cash of $102.914500. These checks exercise generated files only. They
cannot establish compatibility with the Hugging Face files.

## 2. Validate your local release

Edit only the path below. Choose the directory containing
`markets.parquet`, `l2` and `chainlink_streams`. The validation report
can be long. Keep the report local as it includes your paths.

```powershell
$data = 'D:\Market Data\pm_dataset'
if (!(Test-Path -LiteralPath (Join-Path $data 'markets.parquet'))) { throw 'Check dataset root' }
& $exe --data $data --validate | Tee-Object -FilePath .\build\pm-win\validation.txt
if ($LASTEXITCODE) { throw 'Check ERROR lines in validation.txt before replay' }
```

Validation lists physical file paths, row counts, row groups, Arrow columns
and types, including for files with incompatible schemas. It checks catalogue
identities and windows, partition coverage, selected L2 snapshots and changes,
resolutions, Chainlink decimals and optional TWAP values. Trades and on-chain
fills get metadata inspection only. Schema errors are collected across files.
The row scan stops at the first fatal data error. Correct that issue and
rerun. A nonzero exit or `ERROR` line needs investigation before merging.
Review warnings about row counts, backwards timestamps and top-of-book
differences even with a zero exit. Compare the complete reference revision
with 4,032 markets, 3,990 recorded winners and 42 unknown outcomes. Explain
differences before trusting results. Other revisions can have different counts.

To shorten the row scan you can append `--market <slug>` or
`--day YYYY-MM-DD` to `--validate`. The file schema inventory still spans
the dataset. Validation does not write a replay cache.

## 3. Run one market and one full UTC day

The commands select the busiest UTC start date in your catalogue and a
slug from that date. A full five-minute day normally contains 288 starts.
Check the actual count and date. You can override either variable from the
inspection listing before running the last two commands.

```powershell
$listing = & $exe --data $data --inspect
if ($LASTEXITCODE) { throw 'Inspection failed' }
$listing | Set-Content .\build\pm-win\markets.txt
$markets = foreach ($line in $listing) {
    if ($line -match '^\d+ (\d{4}-\d{2}-\d{2}) (.+)$') {
        [pscustomobject]@{ Day = $Matches[1]; Slug = $Matches[2] }
    }
}
$group = $markets | Group-Object Day | Sort-Object Count -Descending | Select-Object -First 1
if (!$group) { throw 'No markets found' }
$day = $group.Name
$slug = $group.Group[0].Slug
Write-Host "UTC day $day with $($group.Count) markets. Single market $slug"
& $exe --data $data --market $slug --strategy btc_move | Tee-Object .\build\pm-win\single.txt
if ($LASTEXITCODE) { throw 'Single-market replay failed' }
& $exe --data $data --day $day --strategy btc_move | Tee-Object .\build\pm-win\day.txt
if ($LASTEXITCODE) { throw 'Day replay failed' }
if (@(Select-String ' Close:' .\build\pm-win\single.txt).Count -ne 1) { throw 'Expected one close' }
if (@(Select-String ' Close:' .\build\pm-win\day.txt).Count -ne $group.Count) { throw 'Day coverage mismatch' }
```

Review missing opening BTC, invalid books, fills, fees and final cash.
A real market may produce no orders. Unsettled holdings should produce
`Incomplete` with no final return. There is no predetermined real-data P&L.
If validation fails, record the commit, command, failing file name, detected
schema and diagnostic, redacting private paths. Keep the PR unmerged until
the real-data discrepancy is understood.
