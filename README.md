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
| **M&T 3.0 (MEIOU & Taxes)** | `mt30` | `578.6s → 330.2s` | **1.75×** (`-42.9%`) | **1.76×** (`-43.1%`) | **Jan 2**: `17.1s → 5.0s` (**3.41×**)<br>**Feb 1 peak**: `20.0s → 2.2s` (**9.04×**) |
| **Anbennar** | `universal` | `321.6s → 286.9s` | **1.12×** (`-10.8%`) | **1.39×** (`-28.3%`) | Normal days **1.10×**; Day-2 speedup grows from `1.37×` to `1.45×` over 5 years |
| **Voltaire's Nightmare** | `universal` | `307.8s → 275.7s` | **1.12×** (`-10.4%`) | **1.39×** (`-28.2%`) | Consistent reduction across both daily and monthly ticks |
| **EU4 Vanilla (1.37.5)** | `universal` | `154.3s → 137.9s` | **1.12×** (`-10.6%`) | **1.39×** (`-28.2%`) | Consistent gain with pure native engine fixes (`0` VTable / heap hooks) |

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
4. Selects **Pure Native mode** (`fast_variables = 0`) for all other playsets — zero VTable hooks, zero heap hooks, zero JIT overhead, and only `140` bytes of `.text` patched for verified C++ engine fixes.

To override auto-detection, set `profile = universal`, `profile = mt30`, or `profile = custom` in `eu4_perf_accel.ini`.

---

## Technical Architecture (v1.0.2)

Each optimization follows a strict **Paradox Bug → Fix** design, preserving 100% bit-exact game semantics.

### Part 1: Universal Native C++ Engine Fixes ([`src/rk_accel.cpp`](src/rk_accel.cpp))
Active on **Vanilla and all mods** (`profile = auto` / `universal` / `mt30`):

- **`A1` — `CCountry::RefreshKnowledge` (`0x93FE30`, Month-2 Spike)**
  - **Paradox Bug**: Re-scans every foreign country's owned provinces ($O(N^2 \cdot P)$) and linearly walks 12 diplomatic arrays on every country pair (~50M iterations/year) even when the two countries have zero interaction.
  - **Fix**: Precomputes all 4 province-derived relation bits in $O(P_{\text{own}})$ using a static reverse-border CSR graph, religion bitmasks, and a ground-truth province core/claim CSR index (`+0x490/+0x4C0`, immune to Paradox's own country claim-list desyncs), plus a Bit-7 outer fast-path skipping `97%+` of unrelated pairs.
- **`N1` — `CAIStrategy::CalcProvinceValue` (`0x187AD0 → 0x187C00`)**
  - **Paradox Bug**: Dispatches TBB `parallel_for` over all ~7,000 map entries (including oceans, wastelands, self-owned, and undiscovered tiles, where `99.91%` return `0`) and runs an $O(P^2)$ global religion scan inside the harmonize branch.
  - **Fix**: Caches static land tiles, applies country-level early exit and live ownership/discovery/colonization prefiltering (`-94.8%` evaluations, single-threaded when `< 128` candidates), and replaces the harmonize scan with an $O(1)$ precomputed lookup.
- **`A2 + N2` — High-Frequency Relation Leaf Fast-Paths (`0xA675B0`, `0xA758C0`, `0xA6BCF0`, `0x35A470`)**
  - **Paradox Bug**: Four hot diplomatic helpers (`124M+` calls/year) build stack frames, read TLS, hash buckets, or walk linked lists before discovering the relation is empty or inactive.
  - **Fix**: Installs 15–74 byte frameless leaf fast-paths that check the early-exit fields at entry and return immediately while preserving all non-volatile registers.
- **`N3` — `Monthly_2F36C0` Relation Loop 2 Tight-Scan (`0x2F40E0`)** *(New in v1.0.2)*
  - **Paradox Bug**: Monthly country serialization iterates the full $N \times N$ relation array invoking `UpdateTruce`, `Decay`, and `GetList` (~`200M+` redundant calls/year) even on completely inactive relations.
  - **Fix**: Inserts a tight inline scan at `0x2F40E0` that directly advances past any relation proven to be a mathematical no-op across all three calls, jumping straight out when the remaining tail is trivial.
- **`N4` — `CountryCalcMod` + `Pass2` Duplicate Modifier Reset (`0x327F7F`, `0x93D146`)** *(New in v1.0.2)*
  - **Paradox Bug**: `CountryCalcMod` destroys and reconstructs the 28 KB `CCountryModifiers` object (5 KB array + 10 localization lookups + 15 heap allocs/frees) on dead countries every month, and then 50 instructions later `Pass2 (0x93D130)` immediately destroys and reconstructs the exact same freshly-emptied object a second time for every alive country.
  - **Fix**: Guards both sites with a 3-field clean check (`m_eState == 0`, `m_pCountry` match, and `CModifier._Myfirst == nullptr`) to skip redundant `Dtor + Ctor` cycles while cleanly preserving `CCountry::Reset` buffer cleanup.

### Part 2: M&T 3.0 Heavy-Script Engine, x64 JIT, Bitset Index & Allocator (`mt30` mode)
Automatically engaged only on **M&T 3.0 / heavy-script overhauls**:

- **Tiered Hook Engine ([`src/hook_util.cpp`](src/hook_util.cpp))**
  - **Paradox Bug**: Intercepting dozens of virtual script effects/triggers via naive inline detours risks breaking instruction boundaries and bloated `.text` patches.
  - **Fix**: Intercepts 45 `CEffect`/`CTrigger` entries via atomic `.rdata` VTable swaps (`0` `.text` bytes modified) and uses thread-suspended 5-byte `E9` near-jump relays for non-virtual targets.
- **Interned `FlatTable` Variable Store ([`src/var_accel.cpp`](src/var_accel.cpp))**
  - **Paradox Bug**: `CVariables` stores every variable in a heap-allocated `std::map<std::string, CFixedPoint>` red-black tree, turning every read/write into pointer chasing and string comparisons.
  - **Fix**: Interns AST variable names to `uint16_t` IDs backed by chunked $O(1)$ `FlatTable` arrays with dirty-bit flushes at save, localization, and native boundaries, plus a zero-heap stack overlay for `variable_arithmetic_trigger`.
- **Micro-IR & Native x64 JIT ([`src/micro_ir.h`](src/micro_ir.h), [`src/jit_x64.cpp`](src/jit_x64.cpp))**
  - **Paradox Bug**: Evaluating deeply nested `if / AND / OR / NOT` script ASTs incurs massive virtual dispatch overhead and repeated scope lookups on every tick.
  - **Fix**: Lowers hot effect/trigger trees into flat `MicroOp[]` bytecode (with De Morgan short-circuiting, `AndBoolWrap` flattening, and `has_dlc` folding) and compiles hot blocks to native x64 code with bit-exact 32-bit saturating `CFixedPoint` math.
- **$O(K)$ Self-Healing Dense Bitset Index ([`src/mt_custom.cpp`](src/mt_custom.cpp))**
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
  - `A1` (`RefreshKnowledge` + Ground-Truth Core/Claim CSR): **`67,690,751`** country pairs verified across Anbennar & heavy Asian mods → **`0 mismatches`**.
  - `N3` (`Monthly_2F36C0` Relation Loop 2): **`516,271,215`** relation checks → **`0 mismatches`**.
  - `N4` (`CountryCalcMod` + `Pass2` Clear Skip): **`76,049`** full 28,152-byte struct + 5,176-byte array + 32-string content checks → **`0 mismatches`**.
  - `N1` (`AI CalcProvinceValue`): **`4,885,519`** skipped-province checks → **`0 mismatches`**.
  - `CVariables`, Triggers & x64 JIT: **`256,915,712`** live trigger checks + 200+ arithmetic/overflow/div-by-zero unit tests → **`0 mismatches`**.
- **2-Year Dual-Save Invariant Audits (OFF vs ON)**: Full save-file audits on **M&T 3.0** (`5,657` provinces / `1,325` countries / `11.1M` variables, including full Communication Efficiency `pv_ce` & `Land_Travel` verification) and **Anbennar** (`7,038` provinces / `1,870` countries) confirmed `0.000%` deviation on deterministic variables and `0` hidden gameplay bugs.
- **Offline Self-Test (`test_offline.exe`)**: Validates all `43` inline prologues, `7` mid-function patch sites, `45` VTable slots, `ntdll` shield instruction decoding, all `17` `version.dll` proxy exports with live `GetFileVersionInfoSizeW` forwarding, and an 800,000-op 16-thread `mimalloc` concurrency stress test.
- **Process Exit Safety**: `DllMain(DLL_PROCESS_DETACH)` checks `lpvReserved != nullptr` so process termination flushes reports without suspending exiting threads.

---

## Disclaimer & License

- Designed for single-player performance. Obtain host and lobby agreement before using in multiplayer.
- Licensed under the [MIT License](LICENSE). Includes [Microsoft mimalloc v2.1.9](src/third_party/mimalloc/LICENSE) (MIT License).
