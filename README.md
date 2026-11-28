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
| **EU4 Vanilla (1.37.5)** | `universal` | `154.3s → 137.9s` | **1.12×** (`-10.6%`) | **1.39×** (`-28.2%`) | Consistent gain with `91` bytes of `.text` patched |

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
4. Selects **Pure Native mode** (`fast_variables = 0`) for all other playsets — no script hooks, no unused variable-cache allocations, and only `91` bytes of `.text` patched.

To override auto-detection, set `profile = universal`, `profile = mt30`, or `profile = custom` in `eu4_perf_accel.ini`.

---

## Technical Architecture

### Part 1: Universal Native C++ Engine Fixes ([`src/rk_accel.cpp`](src/rk_accel.cpp))

Applies to Vanilla and all mods. Addresses three native hotspots identified via low-overhead RDTSC profiling:

#### 1. `CCountry::RefreshKnowledge` (`0x93FE30`): $O(N^2 \cdot P) \to O(P_{\text{own}})$ & Outer-Loop Fast-Skip
This function drives the recurring tick spike on the 2nd of each month. For every active country `this`, it iterates over every other active country `other`, updating diplomatic state and 4 province-derived relation flags (`rel[+0x45]` bits 2, 3, 4, 6: claim, core, shared religion group, and `BordersCountryOrSubject`).

- **Inner province scan (`0x941DC7..0x941FD7`)**: For each `(this, other)` pair, native code walks every province owned by `other`, producing $O(N^2 \cdot P_{\text{other}})$ pointer chasing across `11.5 KB` `CProvince` objects and heavy L3 cache misses.
  - **Implementation**: Builds a static CSR reverse-adjacency graph once per campaign (`39,072` non-impassable directed edges in Anbennar) along with colonial region buckets; maintains a 64-bit per-country religion-group bitmask invalidated only on province ownership/religion changes via three 16-byte ABI-invariant tail-jump dirty stubs (`0xA00270`, `0xA23D70`, `0xA15C60`). On entry to `RefreshKnowledge(this)`, all 4 bits for every country are precomputed in $O(P_{\text{own}})$ from `this`'s core list (`+0x1378`), claim list (`+0x1390`), and reverse-borders of `{this} ∪ qualifying_direct_subjects`. A 5-byte near jump at `0x941DC7` reads the precomputed byte, unpacks the 4 bits, and jumps to `0x941FD7`.
- **Outer diplomatic loop (`0x94152D..0x941FD7`)**: Even with the inner loop eliminated, ~50M outer iterations still consumed ~`5.5s`/year scanning 12 diplomatic arrays on `this` (`+0x1560`, `+0x1578`, `+0x1590`, `+0x15B8`, `+0x1608`, `+0x1668`, `+0x1720`, `+0x1738`, `+0x17A0`, and `m_pData` `+0x128/+0x1A0/+0x1B8`), invoking 9 helpers, reading TLS, and running date divisions for unrelated country pairs.
  - **Implementation**: Because those 12 arrays typically contain only 3–15 entries total, `PrepareRkBits` marks Bit 7 (`0x80`) for every referenced country and hoists two loop-invariant checks (`0x2C6370(this)` and `this->0x1948->vfunc_40()`). At `0x94152D`, an inline assembly fast-path checks Bit 7 and trivial relation fields (`opinion < 100`, no active flags/truce/state); for `97.7%` of pairs it executes only the two effective state writes (`mov word [r13+0x1C], 0` and `and byte [r13+0x45], 0x5F`), unpacks the 4 precomputed bits, and jumps to `0x941FD7`. All non-trivial pairs fall through to native code.

#### 2. `CAIStrategy::CalcProvinceValue` (`0x187AD0 → 0x187C00`): 94.8% Prefilter & $O(1)$ Harmonize Lookup
Accounted for ~`10%` of total runtime (`4.79s` over 426 days in Anbennar).

- **Bottleneck**: `0x187AD0` dispatches a TBB `parallel_for` (`0x191F30`) calling the `8.8 KB` `0x187C00` routine on all ~7,000 entries of `m_AllProvinces`, including sea tiles, lakes, wastelands, uncolonized provinces, and undiscovered tiles. Over 5 years in Anbennar, `109,674,659` calls were made while only `95,307` (`0.087%`) returned a positive value. Additionally, the harmonize-religion path (`0x188C80`) scans all global provinces per candidate province ($O(P^2)$).
- **Implementation**:
  1. Caches static land provinces (`prov->continent != 0`) once per campaign.
  2. Evaluates the country-level all-zero early exit (`0x187CC4..0x187D4B`) before iterating provinces.
  3. Prefilters self-owned provinces, undiscovered provinces (`prov + 0x5E0` bitset), and unsettled/wasteland provinces (checking `map_data[+0x228] & 0x08` live so newly colonized provinces are never skipped), cutting evaluations from `109.7M` to `5.68M` (`-94.8%`).
  4. Runs a single-threaded ascending loop when `< 128` candidates remain (avoiding TBB dispatch and sorting overhead); delegates `>= 128` compact candidates to native `0x191F30` with index remapping.
  5. Patches `0x188C3B` to replace the $O(P)$ harmonize religion count scan with an $O(1)$ lookup against precomputed global-minus-owned counts.

#### 3. Pure Leaf Fast-Paths (124M+ Calls/Year Bypassed)
Four high-frequency relation functions receive 15–74 byte frameless leaf fast-paths that preserve all non-volatile registers:
- **`CRelation::UpdateTruce` (`0xA675B0`)**: 40-byte stub returns when `(rel[0x45] & 1) == 0` and truce expiry is inactive or in the future.
- **`0xA758C0`** (50M+ calls): Native code queries TLS `gs:[0x58]`, dereferences global managers, and walks a linked list before checking `[rdi+0x25] == 0`. A 15-byte leaf stub checks `[rcx+0x25] == 0` at entry and returns `0`.
- **`CRelation::UndiscoveredMonthlyUpdate` (`0xA6BCF0`)** (26.9M calls): 28-byte leaf stub returns early when hash map `_Mysize (+0x340) == 0`, skipping FNV-1a hashing and bucket access.
- **`0x35A470`** (47.4M calls at the tail of `RefreshKnowledge`): 74-byte leaf stub returns `false` without allocating a stack frame for unrelated non-subject country pairs.

---

### Part 2: M&T 3.0 Script Engine, x64 JIT, Bitset Index & Allocator (`mt30` mode)

MEIOU & Taxes 3.0 runs a demographic and macroeconomic simulation in Paradox script. Its annual Jan 2 and Feb 1 spikes stem from red-black tree variable maps, full-map province loops, cascading modifier recalculations, and Windows CRT heap lock contention.

#### 1. Tiered Hook Engine ([`src/hook_util.cpp`](src/hook_util.cpp))
- **Atomic VTable Swaps (`0` bytes `.text` modified)**: 45 virtual `CEffect::Execute` and `CTrigger::Evaluate` entries are intercepted in `.rdata` via `InterlockedExchangePointer`.
- **5-Byte Near-Jump Relays**: Non-virtual and direct-call targets allocate relays within `±1.75 GB` and patch `E9 rel32` under thread suspension with `RIP` range verification.

#### 2. Interned `FlatTable` Variable Store ([`src/var_accel.cpp`](src/var_accel.cpp))
- Replaces repeated `std::map<std::string, CFixedPoint>` tree traversals by interning AST variable names once to `uint16_t` IDs and backing provinces/countries with lazily imported chunked `FlatTable` arrays (`512` `int32_t` slots + present/dirty bitmasks per chunk).
- Flushes dirty values back to native `CVariables` at save, localization (`[This.<var>.GetValue]` single-variable sync), and native-mutator boundaries; `variable_arithmetic_trigger` uses a stack-allocated overlay with zero heap allocation.

#### 3. Micro-IR & Native x64 JIT ([`src/micro_ir.h`](src/micro_ir.h), [`src/jit_x64.cpp`](src/jit_x64.cpp))
- Lowers hot `CCompoundEffect` and `CIfEffect` (`if / else_if / else`) trees into flat `MicroOp[]` bytecode and compiles hot blocks to native x64 machine code with register-cached `VarChunk*` pointers (`r10`/`r11`).
- Reproduces exact EU4 `CFixedPoint` (`int32_t * 1000`) 32-bit saturating arithmetic and branchless divide-by-zero (`rhs == 0 → rhs = 1`).
- Flattens nested `AND / OR / NOT` trigger trees (including `CScopeSwitchTrigger` and `has_dlc` constant folding) via De Morgan short-circuit lowering into direct native x64 trigger functions.

#### 4. $O(K)$ Self-Healing Dense Bitset Inverted Index ([`src/mt_custom.cpp`](src/mt_custom.cpp))
- Builds lazy **2 KB (L1-resident)** dense bitsets indexed by `all_provs` for hot province flags used in `every_province` / `any_province`, maintained live via `CFlags::SetFlag` (`0x7371F0`) and `CFlags::ClearFlag` (`0x7372F0`).
- Iterates set bits via `_BitScanForward64` in exact native order, supports live self-mutation and timed-flag expiration self-healing during iteration, and checks `(info[0x228] & 8)` live for dynamic colonization.
- Accelerates direct `has_province_flag` / `has_country_flag` lookups with SSE2 8-flags-per-cycle SIMD scanning and hot bitset promotion.

#### 5. Strict-Barrier Modifier Coalescing & Microsoft `mimalloc v2.1.9` ([`src/var_accel.cpp`](src/var_accel.cpp), [`src/slab_alloc.cpp`](src/slab_alloc.cpp))
- **Modifier Coalescing**: Defers redundant province/country modifier and `RecalcEstateModifiers` (`0x720620`) recalculations inside batch scopes, flushing before any barrier effect or trigger that reads modified state.
- **IAT `mimalloc` & Process-Wide `ntdll` Shield**: Verifies each `eu4.exe` Heap IAT slot points to `KERNEL32`/`ntdll`, then swaps the 4 Heap IAT entries to **Microsoft mimalloc v2.1.9** (`0` bytes of `eu4.exe` `.text` modified). Installs a relocation-validated `ntdll!RtlFreeHeap/RtlReAllocateHeap/RtlSizeHeap` shield using lock-free `mi_is_in_heap_region()` (~2 ns) so cross-DLL and Steam overlay frees never trigger `0xC0000374` heap corruption.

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

- **Live Shadow Verification**:
  - `RefreshKnowledge`: **`46,708,565`** country pairs checked live in Anbennar → **`0 mismatches`**.
  - `AI CalcProvinceValue`: **`3,638,253`** skipped-province checks live in Anbennar (identified dynamic colonization bit `map_data[+0x228] & 0x08` and switched it to live evaluation).
  - `CVariables` & x64 JIT: Verified across 200+ overflow, saturation, and divide-by-zero unit tests plus dual-track `mode = verify` live runs (`0 mismatches`).
- **Offline Self-Test (`test_offline.exe`)**: Validates all `35` inline prologues, `4` mid-function patch sites, `45` VTable slots, `ntdll` shield instruction decoding, all `17` `version.dll` proxy exports with live `GetFileVersionInfoSizeW` forwarding, and an 800,000-op 16-thread `mimalloc` concurrency stress test.
- **Process Exit Safety**: `DllMain(DLL_PROCESS_DETACH)` checks `lpvReserved != nullptr` so process termination flushes reports without suspending exiting threads.

---

## Disclaimer & License

- Designed for single-player performance. Obtain host and lobby agreement before using in multiplayer.
- Licensed under the [MIT License](LICENSE). Includes [Microsoft mimalloc v2.1.9](src/third_party/mimalloc/LICENSE) (MIT License).
