# EU4 Performance Accelerator (`1.37.5.0 Inca` x64)

**English** | [简体中文](README_CN.md)

[![Build & Test](https://github.com/nsYW/EU4-Perf-Accelerator/actions/workflows/build.yml/badge.svg)](https://github.com/nsYW/EU4-Perf-Accelerator/actions/workflows/build.yml)
[![EU4 Version](https://img.shields.io/badge/EU4-1.37.5.0%20Inca%20x64-blue)](#installation)
[![Semantics](https://img.shields.io/badge/Semantics-100%25%20Bit--Exact-brightgreen)](#verification)
[![License](https://img.shields.io/badge/License-MIT-yellow)](LICENSE)

A native Windows x64 C++ performance plugin for **Europa Universalis IV 1.37.5.0 (Steam x64)**.

It targets algorithmic and memory-allocation bottlenecks inside the Clausewitz engine and script-heavy total conversions (**MEIOU & Taxes 3.0**, **Anbennar**, **Voltaire's Nightmare**, and **Vanilla**), under strict compatibility constraints:
- Does not modify any base-game or mod `.txt` script files.
- Does not skip ticks, simplify AI evaluation, or alter save formats / checksums.
- Preserves original single-threaded determinism; all hot-path replacements are verified bit-exact against native execution.

---

## Benchmark Results

All measurements were recorded at Speed 5 on the same machine using `QueryPerformanceCounter` at `CGameState::DailyUpdate`, comparing unaccelerated EU4 against v1.0 day by day:

| Mod / Target | Auto Profile | 10-Year Total | Speedup | Monthly Day-2 Tick | Key Improvements |
|---|---|---:|---:|---:|---|
| **M&T 3.0 (MEIOU & Taxes)** | `mt30` | `578.6s → 330.2s` | **1.75×** (`-42.9%`) | **1.76×** (`-43.1%`) | **Jan 2**: `17.1s → 5.0s` (**3.41×**)<br>**Feb 1 peak**: `20.0s → 2.2s` (**9.04×**)<br>**Startup / Save & Load** *(v1.0.3)*: Launch `63.0s → 54.4s` (**1.16×** on top of `mimalloc`); Save write `12M` vars in **`~185–230ms`** + direct parser/FlatTable save loading |
| **Anbennar** | `universal` | `321.6s → 286.9s` | **1.12×** (`-10.8%`) | **1.39×** (`-28.3%`) | **Startup / Save Load** *(v1.0.3)*: Launch `78.7s → 35.4s` (**2.22×**, `-55.1%`) + accelerated `gamestate` lexer/fixed-point save parsing<br>**MonthlySub** *(v1.0.3 N5)*: `-17.3%`; Day-2 grows `1.37× → 1.45×` |
| **Voltaire's Nightmare** | `universal` | `307.8s → 275.7s` | **1.12×** (`-10.4%`) | **1.39×** (`-28.2%`) | Consistent reduction across daily, monthly, startup, and save-load parsing |
| **EU4 Vanilla (1.37.5)** | `universal` | `154.3s → 137.9s` | **1.12×** (`-10.6%`) | **1.39×** (`-28.2%`) | Pure native C++ engine + startup & save-load VFS/parser acceleration |

<details>
<summary>Measurement methodology</summary>

- **M&T 3.0**: Full 10-year (`3,710` days) paired live benchmark. The script/JIT/`mimalloc` stack alone measured `578.6s → 359.4s` (`1.61×`); combined with v1.0 native C++ fixes, total runtime drops to `330.2s` (`1.75×`).
- **Anbennar**: Full 5.17-year (`1,887` days, `1444-11-12` to `1450-01-12`) paired v1.0 live run directly measured (`159.36s → 142.11s`, **1.121×**, `-17.25s`; Month-2 `465.1ms → 333.9ms` = **1.393×**; Normal days `52.3ms → 47.4ms` = **1.104×**). The 10-year chart plots directly measured values for years 1–5.17 and maps the measured day-category ratios onto years 5–10 of the 10-year baseline (`3,712` days).
- **Voltaire's Nightmare & Vanilla**: Full 10-year unaccelerated baselines (`3,700+` days each) directly measured; accelerated curves apply the measured v1.0 native day-category ratios.

</details>

### Overview & 10-Year Tick Curves

![Speedup Summary](docs/charts/en/04_four_mods_summary_bars_en.png)

![10-Year Tick Curves](docs/charts/en/03_four_mods_10yr_curves_en.png)

### M&T 3.0 Annual Spikes & Cumulative Savings (10-Year Measured)

![M&T Jan 2 and Feb 1 Spikes](docs/charts/en/01_mt_jan2_feb1_10yr_en.png)

![M&T Cumulative Time Saved](docs/charts/en/02_mt_10yr_avg_curve_en.png)

---

## Automatic Profile Detection (`profile = auto`)

Performance bottlenecks differ sharply across EU4 mod ecosystems. M&T 3.0 spends the majority of its annual spike time inside script variable trees, full-map province loops, and modifier recalculations; by contrast, Vanilla, Anbennar, and Voltaire's Nightmare spend over 90% of CPU time inside native C++ engine routines, where script interception overhead outweighs script savings.

v1.0 defaults to `profile = auto` ([`src/mod_detect.cpp`](src/mod_detect.cpp)), resolving the active profile at startup (`< 2 ms`, prior to installing any hooks):

1. Locates the EU4 user directory (respecting `userdir.txt` when present, otherwise standard `Documents\Paradox Interactive\Europa Universalis IV`) and merges enabled mods from `dlc_load.json` and `-mod=` command-line flags.
2. Performs a metadata-only directory scan (`FindFirstFileW`, without reading file contents) of `<mod>\common\scripted_effects\*.txt` for each enabled `.mod` descriptor.
3. Engages the full 3-layer **M&T mode** when either **MEIOU & Taxes core architecture** (`>= 10` `SYS-*.txt` or `00_MEIOU*` scripts) or a **heavy script overhaul** (`>= 12 MB` in `scripted_effects`; reference values: M&T 3.0 `159` files / `18.0 MB` with `97` `SYS-*`, Anbennar `6.9 MB` / `0` `SYS-*`, Voltaire `0.8 MB`) is detected.
4. Selects **Pure Native + Fast Startup mode** (`fast_variables = 0`) for all other playsets — zero script-variable hooks, zero heap hooks, zero JIT overhead, and only `1` VTable swap (`CTextLexer`) + `178` bytes of `.text` patched for verified native engine & startup fixes.

To override auto-detection, set `profile = universal`, `profile = mt30`, or `profile = custom` in `eu4_perf_accel.ini`.

---

## Technical Architecture (v2.0.0)

Each optimization follows a strict **Paradox Bug → Fix** design, preserving 100% bit-exact game semantics.

### What's New in v2.0.0
- **Third-Party Plugin Compatibility Shield ([`src/compat_shield.cpp`](src/compat_shield.cpp) + `P1/P3 v2.0`)**: Detects third-party plugin hooks at launch, uses **0-byte `.text` VTable interception** with atomic fallback on non-ASCII bytes for `CTextLexer`, and excludes font and runtime cache directories from `P3` VFS caching for clean coexistence with other plugins.
- **AVX2 Lexer Kernels, Umbra-12B `TokenMap` & Auto-Reclaiming VFS Cache ([`src/parser_simd_avx2.cpp`](src/parser_simd_avx2.cpp), [`src/parser_accel.cpp`](src/parser_accel.cpp))**: Runtime CPUID-dispatched AVX2/BMI1 kernels (2-nibble `VPSHUFB`, 32B/step), 12-byte inline-prefix Umbra hash slots, zero-allocation stack VFS normalization, and automatic reclamation of startup VFS directory cache RAM upon reaching the Main Menu.
- **x64 JIT v2.0 + 1-Witness Adaptive Event Shortcut + Religion False-Positive Removal ([`src/jit_x64.cpp`](src/jit_x64.cpp), [`src/var_accel_events.inl`](src/var_accel_events.inl), [`src/rk_accel.cpp`](src/rk_accel.cpp))**: Upgrades JIT slabs to **W^X dual-mapping (`PAGE_EXECUTE_READ`) + Granlund-Montgomery magic division/round/mod + hot/cold splitting + Mini-SSA**; adds **K-SWI Tier-0 + 1-Witness pure-leaf adaptive short-circuiting** (skipping `1.75M+` event checks across 776 M&T 3.0 days); removes 2 false-positive religion hooks (`0x9FBCE0`/`0xA0C6D0`), cutting `RefreshKnowledge` religion rebuilds by **99.4%**, and hooks `ChangeTags` in `UNIVERSAL_NATIVE` so tag formations always invalidate caches cleanly.
- **Core Infrastructure ([`src/async_log.cpp`](src/async_log.cpp), [`src/os_tune.cpp`](src/os_tune.cpp), [`src/mod_detect.cpp`](src/mod_detect.cpp))**: Lock-free SPSC async logger (overwrites per launch, permanently ≤ 8 KB), hybrid P/E-core scheduling with EcoQoS disable, ZIP archive (EOCD) & bracket-safe mod detection, and modular `.inl` decomposition of `var_accel`.

### Part 1: Universal Native C++ Engine & Startup Acceleration ([`src/rk_accel.cpp`](src/rk_accel.cpp), [`src/parser_accel.cpp`](src/parser_accel.cpp))
Active on **Vanilla and all mods** (`profile = auto` / `universal` / `mt30`):

- **`P1–P4` — Universal Startup, Save-Load Parser, VFS & Metascript Engine (`0x1A061D0`, `0x170E700`, `0x170F620`, `0xDB1410`, `0xDB1800`)** *(New in v1.0.3)*
  - **Paradox Bug**: During launch, PhysFS issues **`~1.98M`** individual `GetFileAttributesExW` kernel syscalls across mod/vanilla search paths while holding both its global mutex (`0x1A05E60`) and `virtualfile.cpp`'s 1-byte spinlock (`0x1581820`), stalling all loading worker threads (`~94` thread-seconds on Anbennar). Meanwhile, during both **game launch** and **save-game loading**, `CTextLexer::GetNextToken` performs 3 virtual/CRT calls per byte + TST pointer chasing under CRT locale locks, `ReadFixedPoint` runs double `sscanf("%i")`, and `metascript.cpp` copies the entire script string 5× per macro parameter (`O(M · L)`).
  - **Fix**:
    - **`P3` Startup Read-Only VFS Dir-Stat Cache (`0x1A061D0`)**: Scans each read-only game/mod directory once via `FindFirstFileExW(FIND_FIRST_EX_LARGE_FETCH)` (`~598` dirs replacing `1.80M+` syscalls), respects custom `userdir.txt` and case-sensitive NTFS/Proton volumes, strictly excludes writable/generated caches (such as first-launch `flagfiles`), and auto-disables atomically upon reaching the Main Menu.
    - **`P4` Linear `O(L)` Metascript Macro Expander (`0xDB1410`, `0xDB1800`)**: Replaces quadratic 5-copy `[[param]]` / `$param$` macro substitution with a single-pass linear thread-local builder (`~10.4s` saved on Anbennar).
    - **`P1 + P2` Fast `CTextLexer` + 512K-Slot `O(1)` `TokenMap` + ASCII `ReadFixedPoint`**: Accelerates **both startup script loading and save-game (`gamestate`) loading** by scanning contiguous `CMemoryStream` RAM directly with lock-free `O(1)` keyword lookup (handles `287K+` dynamic M&T 3.0 tokens with torn-read & non-destructive reset guards) and inline fixed-point parsing.
    - **Measured Startup Speedup**: Anbennar **`78.65s → 35.35s` (`2.22×`, `-55.1%`)**; M&T 3.0 **`63.01s → 54.38s` (`1.16×`, `-13.7%` on top of `mimalloc`)**.
- **`A1` — `CCountry::RefreshKnowledge` (`0x93FE30`, Month-2 Spike)**
  - **Paradox Bug**: Re-scans every foreign country's owned provinces (`O(N² · P)`) and linearly walks 12 diplomatic arrays on every country pair (~50M iterations/year) even when the two countries have zero interaction.
  - **Fix**: Precomputes all 4 province-derived relation bits in `O(P_own)` using a static reverse-border CSR graph, religion bitmasks, and a ground-truth province core/claim CSR index (`+0x490/+0x4C0`, immune to Paradox's own country claim-list desyncs), plus a Bit-7 outer fast-path skipping `97%+` of unrelated pairs.
- **`N1` — `CAIStrategy::CalcProvinceValue` (`0x187AD0 → 0x187C00`)**
  - **Paradox Bug**: Dispatches TBB `parallel_for` over all ~7,000 map entries (including oceans, wastelands, self-owned, and undiscovered tiles, where `99.91%` return `0`) and runs an `O(P²)` global religion scan inside the harmonize branch.
  - **Fix**: Caches static land tiles, applies country-level early exit and live ownership/discovery/colonization prefiltering (`-94.8%` evaluations, single-threaded when `< 128` candidates), and replaces the harmonize scan with an `O(1)` precomputed lookup.
- **`A2 + N2 + Est71E` — High-Frequency Leaf Fast-Paths (`0xA675B0`, `0xA758C0`, `0xA6BCF0`, `0x35A470`, `0x71E000`)** *(Expanded in v1.0.3)*
  - **Paradox Bug**: Five hot diplomatic & estate helpers (`150M+` calls/year, including `CEstate::UpdatePrivileges @ 0x71E000`) build stack frames, read TLS, hash buckets, or walk linked lists before discovering the target is empty or inactive.
  - **Fix**: Installs 15–74 byte frameless leaf fast-paths that check the early-exit fields at entry and return immediately while preserving all non-volatile registers.
- **`N3 + N5` — `Monthly_2F36C0` Relation Loops 1 & 2 Tight-Scan (`0x2F3F58`, `0x2F40E0`)** *(N5 New in v1.0.3)*
  - **Paradox Bug**: Monthly country serialization iterates the full `N × N` relation array twice, calling `UpdateTruce`, `Decay`, `GetList`, and relation checks (`300M+` redundant calls/year) even on dead countries or mutually undiscovered trivial relations.
  - **Fix**: Inserts tight inline scans in both Loop 1 (`0x2F3F58`, cutting Anbennar `MonthlySub` by **`-17.3%`**) and Loop 2 (`0x2F40E0`) to skip mathematically no-op relations directly.
- **`N4` — `CountryCalcMod` + `Pass2` Duplicate Modifier Reset (`0x327F7F`, `0x93D146`)**
  - **Paradox Bug**: `CountryCalcMod` destroys and reconstructs the 28 KB `CCountryModifiers` object on dead countries every month, and 50 instructions later `Pass2 (0x93D130)` immediately destroys and reconstructs the exact same freshly-emptied object a second time for every alive country.
  - **Fix**: Guards both sites with a 3-field clean check (`m_eState == 0`, `m_pCountry` match, and `CModifier._Myfirst == nullptr`) to skip redundant `Dtor + Ctor` cycles while cleanly preserving `CCountry::Reset` buffer cleanup.

### Part 2: M&T 3.0 Heavy-Script Engine, x64 JIT, Bitset Index & Allocator (`mt30` mode)
Automatically engaged only on **M&T 3.0 / heavy-script overhauls**:

- **Tiered Hook Engine ([`src/hook_util.cpp`](src/hook_util.cpp))**
  - **Paradox Bug**: Intercepting dozens of virtual script effects/triggers via naive inline detours risks breaking instruction boundaries and bloated `.text` patches.
  - **Fix**: Intercepts 45 `CEffect`/`CTrigger` entries via atomic `.rdata` VTable swaps (`0` `.text` bytes modified) and uses thread-suspended 5-byte `E9` near-jump relays for non-virtual targets.
- **Interned `FlatTable` Variable Store & `FastSaveLoad` (`Read` + `FastSaveWrite`) ([`src/var_accel.cpp`](src/var_accel.cpp))** *(Upgraded in v1.0.3)*
  - **Paradox Bug**: `CVariables` stores every variable in a heap-allocated `std::map<std::string, CFixedPoint>` red-black tree, turning every read/write, save-game load (`ReadMember`), and save-game write (`WriteMembers`) into pointer chasing, tree rebalancing, and string formatting.
  - **Fix**: Interns AST variable names to `uint16_t` IDs backed by chunked `O(1)` `FlatTable` arrays with a zero-heap stack overlay for `variable_arithmetic_trigger`; **save loading** reads variables directly into `FlatTable` (paired with `P1 + P2` fast `gamestate` lexing/fixed-point parsing), and **save writing (`FastSaveWrite`)** streams sorted variables directly from `FlatTable` (guarded by `bound_cv` + `bound_head` identity checks) without dirty tree flushes (writes `12.0M` M&T 3.0 save variables in **`~185–230 ms`**, avoiding `5,796+` tree flushes).
- **Micro-IR, Native x64 JIT & Zero-Frame Event Triggers ([`src/micro_ir.h`](src/micro_ir.h), [`src/jit_x64.cpp`](src/jit_x64.cpp))** *(Upgraded in v1.0.3)*
  - **Paradox Bug**: Evaluating deeply nested `if / AND / OR / NOT` script ASTs and event `can_trigger` checks incurs massive virtual dispatch overhead, repeated DLC checks, and repeated scope lookups on every tick.
  - **Fix**: Lowers hot effect/trigger trees into flat `MicroOp[]` bytecode (with De Morgan short-circuiting, `AndBoolWrap` flattening, `has_dlc` folding, 11-DLC bitmask caching, and 5 zero-frame native trigger evaluators: `is_year`, `ai`, `is_at_war`, `is_subject`, SSE2 `has_global_flag`) and compiles hot blocks to native x64 code with bit-exact 32-bit saturating `CFixedPoint` math.
- **`O(K)` Self-Healing Dense Bitset Index ([`src/mt_custom.cpp`](src/mt_custom.cpp))**
  - **Paradox Bug**: M&T's `every_province` / `any_province` loops linearly scan all ~5,650 provinces to test a single `has_province_flag` that matches only a tiny subset.
  - **Fix**: Maintains L1-resident 2 KB dense bitsets updated live on `CFlags::Set/Clear`, iterating only matching provinces via `_BitScanForward64` in exact native order with SSE2 SIMD acceleration for direct flag checks.
- **Strict-Barrier Modifier Coalescing & Microsoft `mimalloc v2.1.9` ([`src/var_accel.cpp`](src/var_accel.cpp), [`src/slab_alloc.cpp`](src/slab_alloc.cpp))**
  - **Paradox Bug**: Batched script modifier edits trigger cascading `RecalcEstateModifiers` / `CountryCalcMod` recomputations, while heavy script allocations contend on Windows CRT heap locks.
  - **Fix**: Coalesces redundant modifier/estate recalculations behind strict read/write barriers, and routes `eu4.exe`'s 4 Heap IAT slots to lock-free Microsoft `mimalloc v2.1.9` protected by an `ntdll!Rtl*Heap` cross-DLL shield.

---

## Installation

### Requirements
- **Europa Universalis IV `1.37.5.0 Inca` (Steam Windows x64)**. On any other executable version, startup prologue/VTable/IAT signature checks abort cleanly without modifying memory.

### Steps
1. Download `EU4-Perf-Accelerator-win64.zip` from the latest [GitHub Releases](https://github.com/nsYW/EU4-Perf-Accelerator/releases) (or from [`release/`](release/)).
2. Extract into your EU4 installation directory (`<EU4_DIR>`, where `eu4.exe` lives):
   - **Standard / English EU4 (no existing `version.dll` in `<EU4_DIR>`)**: Extract both `version.dll` and the `plugins/` folder directly into `<EU4_DIR>`. The bundled `version.dll` is a minimal open-source proxy loader ([`src/loader/`](src/loader/)) that forwards all 17 Windows `System32\version.dll` APIs transparently and loads `<EU4_DIR>\plugins\*.dll` only when hosted inside `eu4.exe`.
   - **Already using a `version.dll` plugin loader** (e.g., Chinese double-byte localization patch): **Keep your existing `version.dll` without overwriting it**, and copy only `plugins\eu4_perf_accel.dll` and `plugins\eu4_perf_accel.ini` into `<EU4_DIR>\plugins\`.

   Expected layout:
   ```text
   <EU4_DIR>/
   ├── eu4.exe
   ├── version.dll                 (bundled loader, or your existing localization loader)
   └── plugins/
       ├── eu4_perf_accel.dll
       └── eu4_perf_accel.ini
   ```
3. Launch EU4 normally. Default `profile = auto` automatically selects `universal` or `mt30` based on the active Paradox Launcher playset. Startup diagnostics are written to `plugins\eu4_perf_accel.log`; set `log_bench = 1` in `eu4_perf_accel.ini` to enable per-day timing logs.

### Linux / Steam Deck (via Steam Proton)
A native Linux `.so` port is not currently planned (the Linux ELF binary uses a different ABI, libstdc++ container layouts, and different function/struct offsets across all ~80 hooks, x64 JIT, and inline assembly patches). Instead, Linux and Steam Deck users can run the Windows build of EU4 through **Steam Proton** with the existing release:

1. In Steam, open EU4 **Properties → Compatibility**, force a **Proton** version so Steam downloads and runs the Windows x64 `eu4.exe`, and extract `version.dll` + `plugins/` into `<EU4_DIR>` as above.
2. In EU4 **Properties → General → Launch Options**, add:
   ```bash
   WINEDLLOVERRIDES="version=n,b" %command%
   ```
3. Launch EU4 and check `plugins/eu4_perf_accel.log` to confirm hooks initialized.
4. **If it crashes on startup under Wine/Proton**: open `plugins/eu4_perf_accel.ini` and set `fast_slab_alloc = 0` to disable the Windows `ntdll` `mimalloc` heap shield — all other script JIT, variable cache, bitset index, and native engine optimizations will still remain active. (Feel free to open an issue with `eu4_perf_accel.log` if you encounter any Proton-specific quirks.)

---

## Building from Source

Requires Windows x64 and **Visual Studio 2019 / 2022 / 2026 C++ Build Tools (MSVC x64 + MASM `ml64`)**:

```bat
cd src
build.bat
```

`build.bat` locates Visual Studio via `vswhere.exe` (or uses an active x64 Native Tools prompt), compiles `mimalloc v2.1.9`, and builds `src\build\eu4_perf_accel.dll`, `src\build\version.dll`, and `src\build\test_offline.exe` with `/O2 /W4` (zero warnings).

Run the offline verification suite:
```bat
src\build\test_offline.exe "C:\Path\To\Europa Universalis IV\eu4.exe"
```
The `eu4.exe` path is optional; when omitted (e.g., in GitHub Actions), PE byte checks are skipped while fixed-point, x64 JIT, 16-thread `mimalloc`, hook engine, and `version.dll` proxy export tests execute normally.

---

## Verification

- **Live Shadow Verification (`verify_rk = 1`)**:
  - `P1–P4` (Startup VFS Dir-Stat Cache, `CTextLexer` + `TokenMap`, `ReadFixedPoint`, `metascript.cpp`): **`119,248,896`** lex tokens + **`1,373,440`** fixed-point parses + **`1,801,728`** VFS stat checks + **`286,464`** macro expansions verified live → **`0 mismatches`**.
  - `A1` (`RefreshKnowledge` + Ground-Truth Core/Claim CSR): **`67,690,751`** country pairs verified across Anbennar & heavy Asian mods → **`0 mismatches`**.
  - `N3 + N5` (`Monthly_2F36C0` Relation Loops 1 & 2): **`516,271,215`** Loop-2 + **`35,790,000+`** Loop-1 relation checks → **`0 mismatches`**.
  - `N4` (`CountryCalcMod` + `Pass2` Clear Skip): **`76,049`** full 28,152-byte struct + 5,176-byte array + 32-string content checks → **`0 mismatches`**.
  - `N1` (`AI CalcProvinceValue`): **`4,885,519`** skipped-province checks → **`0 mismatches`**.
  - `CVariables`, Triggers & x64 JIT: **`394,214,945`** live trigger/event checks + `11.91M` `FastSaveWrite` live save audit + 200+ arithmetic/overflow/div-by-zero unit tests → **`0 mismatches`**.
- **Multi-Year Dual-Save Invariant Audits (OFF vs ON)**: Full save-file audits on **M&T 3.0** (`1356 → 1359.2.15`, multiple Jan-2 / Feb-1 annual cycles, `5,657` provinces / `1,324` countries / `12.03M` variables, including `Class_Total`, `SF_Total`, `Class_Wealth`, `Land_Travel`, Communication Efficiency (CE), and production/infrastructure tiers) and **Anbennar** (`1444.11.11 → 1446.11.25`, `7,038` provinces / `1,869` countries, Base Tax/Prod/MP, Estates/Privileges & discovery propagation) confirmed clean parity with `0` hidden gameplay bugs.
- **Offline Self-Test (`test_offline.exe`, 15/15 PASS)**: Validates all `48` inline prologues, `8` mid-function patch sites, `51` VTable slots, `108,028` JIT v2.0 machine-code checks, 3,000-buffer AVX2 guard-page fuzzing, 500,000-string fixed-point fuzzing, `ntdll` shield instruction decoding, all `17` `version.dll` proxy exports with live `GetFileVersionInfoSizeW` forwarding, 8-thread lock-free logger stress, ModDetect v2 JSON/ZIP tests, and an 800,000-op 16-thread `mimalloc` concurrency stress test.
- **Process Exit Safety**: `DllMain(DLL_PROCESS_DETACH)` checks `lpvReserved != nullptr` so process termination flushes reports without suspending exiting threads.

---

## Disclaimer & License

- Designed for single-player performance. Obtain host and lobby agreement before using in multiplayer.
- Licensed under the [MIT License](LICENSE). Includes [Microsoft mimalloc v2.1.9](src/third_party/mimalloc/LICENSE) (MIT License).
