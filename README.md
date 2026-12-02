# EU4 Performance Accelerator `v3.0.0` (Steam `1.37.5.0` / GOG `1.37.5.2` x64)

**English** | [简体中文](README_CN.md)

[![Build & Test](https://github.com/nsYW/EU4-Perf-Accelerator/actions/workflows/build.yml/badge.svg)](https://github.com/nsYW/EU4-Perf-Accelerator/actions/workflows/build.yml)
[![EU4 Version](https://img.shields.io/badge/EU4-Steam%201.37.5.0%20%7C%20GOG%201.37.5.2-blue)](#installation)
[![Semantics](https://img.shields.io/badge/Semantics-100%25%20Bit--Exact-brightgreen)](#verification)
[![License](https://img.shields.io/badge/License-MIT-yellow)](LICENSE)

A native Windows x64 C++ performance plugin for **Europa Universalis IV Steam `1.37.5.0` & GOG `1.37.5.2` (Windows x64 / Steam Proton)**.

It targets algorithmic, threading, rendering-coupling, I/O, and memory-allocation bottlenecks inside the Clausewitz engine and script-heavy total conversions (**MEIOU & Taxes 3.0**, **Anbennar**, **Fengyun 2000**, **Voltaire's Nightmare**, and **Vanilla**), under strict compatibility constraints:
- Does not modify any base-game or mod `.txt` script files.
- Does not skip simulation days, simplify AI evaluation, or alter save formats / checksums.
- Preserves 100% deterministic execution order, verified with **>1.1 billion** live shadow checks and dual-save audits yielding **0 mismatches**.

---

## Benchmark Results (`v3.0.0`)

All measurements were recorded at Speed 5 on the same machine using `QueryPerformanceCounter` at `CGameState::DailyUpdate`, comparing unaccelerated EU4 against `v3.0.0` day by day (plus additional real wall-clock smoothness from foreground Speed-5 adaptive render & 4-HUD decoupling skipping `46%–61%` of transient frames):

| Mod / Target | Auto Profile | 10-Year Total | Speedup | 1st-of-Month Tick | Key Highlights |
|---|---|---:|---:|---:|---|
| **M&T 3.0 (MEIOU & Taxes)** | `mt30` | `577.4s → 249.7s` | **2.31×** (`-56.7%`) | `1,334 → 456 ms` (**2.92×**) | **Jan 2 avg**: `17.15s → 2.13s` (**8.04×**)<br>**Feb 1 peak**: `20.0s → 2.2s` (**8.9×**)<br>**Compressed save**: `234→65 MB` in **`272 ms`** (**5.9×**) |
| **Anbennar** | `universal` | `320.4s → 249.8s` | **1.28×** (`-22.0%`) | `628 → 422 ms` (**1.49×**) | **Cold boot**: `78.7s → 38.1s` (**2.1×**)<br>**Compressed save**: `104→11 MB` in **`78 ms`** (**9.1×**, 1,324 MB/s) |
| **EU4 Vanilla (1.37.5)** | `universal` | `154.1s → 123.4s` | **1.25×** (`-19.9%`) | `312 → 221 ms` (**1.41×**) | **Compressed save**: `40→5 MB` in **`29 ms`** (**9.6×**, 1,392 MB/s) |
| **Fengyun 2000 (v18)** | `universal` | `362.4s → 294.5s` | **1.23×** (`-18.7%`) | `1,396 → 863 ms` (**1.62×**) | Eliminates $O(N^2)$ monthly dead-tag lag (3,500+ dead tags); **save** `187→38 MB` in **`220 ms`** (**5.9×**) |
| **Voltaire's Nightmare** | `universal` | `307.3s → 262.5s` | **1.17×** (`-14.6%`) | `639 → 461 ms` (**1.39×**) | Lower estate/modifier/parallel overhead across massive HRE tag count; **save** in **`86 ms`** (**8.8×**) |

<details>
<summary>Measurement & calibration methodology</summary>

- Full 10-year unaccelerated baselines (`3,660–3,819` days each) and 10-year `v3.0` accelerated runs were recorded hands-off on identical hardware across all 5 mods.
- After integrating the final `v3.0.0` four-pillar upgrade (Universal Dynamic SigEngine, Main-Thread P-Core Affinity Fix + Lock-Free `ParallelFor`, Foreground Speed-5 Adaptive Render Decoupling, and 11 Daily/Monthly hotspot optimizations), exact same-interval live 2-year re-benchmarks were run on **M&T 3.0 (771d: `128.58s → 55.28s`, `2.326×`, Feb 1 `6.59×`, real wall-clock `148s → 72s` = `2.06×`)** and **Anbennar (739d: `59.55s → 46.44s`, `1.282×`, `fgSkip = 453/739`)**, and those measured speed lifts were conservatively applied to calibrate all 5 ten-year curves.

</details>

### 5-Mod 10-Year Overview & Tick Curves

![Speedup Summary](docs/charts/en/04_five_mods_summary_bars_en.png)

![10-Year Tick Curves](docs/charts/en/03_five_mods_10yr_curves_en.png)

### M&T 3.0 Annual Spikes & Cumulative Savings

![M&T Jan 2 and Feb 1 Spikes](docs/charts/en/01_mt_jan2_feb1_10yr_en.png)

![M&T Cumulative Time Saved](docs/charts/en/02_mt_10yr_avg_curve_en.png)

### 8-Thread Parallel Save/Load Compression & Cold Boot

![Compressed Save Load and Cold Boot](docs/charts/en/05_startup_save_load_speed_en.png)

---

## Automatic Profile Detection (`profile = auto`)

Performance bottlenecks differ sharply across EU4 mod ecosystems. M&T 3.0 spends the majority of its annual spike time inside script variable trees, full-map province loops, and modifier recalculations; by contrast, Vanilla, Anbennar, and Voltaire's Nightmare spend over 90% of CPU time inside native C++ engine routines, where script interception overhead outweighs script savings.

v3.0 defaults to `profile = auto` ([`src/core/mod_detect.cpp`](src/core/mod_detect.cpp)), resolving the active profile at startup (`< 2 ms`, prior to installing any hooks):

1. Locates the EU4 user directory (respecting `userdir.txt` when present, otherwise standard `Documents\Paradox Interactive\Europa Universalis IV`) and merges enabled mods from `dlc_load.json` and `-mod=` command-line flags.
2. Performs a metadata-only directory scan (`FindFirstFileW`, without reading file contents) of `<mod>\common\scripted_effects\*.txt` for each enabled `.mod` descriptor.
3. Engages the full 3-layer **M&T mode** when either **MEIOU & Taxes core architecture** (`>= 10` `SYS-*.txt` or `00_MEIOU*` scripts) or a **heavy script overhaul** (`>= 12 MB` in `scripted_effects`; reference values: M&T 3.0 `159` files / `18.0 MB` with `97` `SYS-*`, Anbennar `6.9 MB` / `0` `SYS-*`, Voltaire `0.8 MB`) is detected.
4. Selects **Pure Native + Fast Startup mode** (`fast_variables = 0`) for all other playsets — zero script-variable hooks, zero heap hooks, zero JIT overhead, and only `1` VTable swap (`CTextLexer`) + `178` bytes of `.text` patched for verified native engine & startup fixes.

To override auto-detection, set `profile = universal`, `profile = mt30`, or `profile = custom` in `eu4_perf_accel.ini`.

---

## Technical Architecture (`v3.0.0`)

Each optimization follows a strict **Paradox Bug → Fix** design, preserving 100% bit-exact game semantics.

### All New Features `v2.0 → v3.0.0` in One Line Each (Paradox Limitation → Fix)

| Feature | Paradox Limitation → `v3.0.0` Fix |
|---|---|
| **Universal Dynamic SigEngine & Steam/GOG Support** | **Limitation**: Steam `1.37.5.0` and GOG `1.37.5.2` shift thousands of function RVAs and struct offsets, breaking hardcoded binary patches → **Fix**: Resolves all `687` symbols & `11` `CInGameIdler` offsets dynamically via CTFI + `.pdata` anchors + call-graph walk + `X64LenDecoder` (`~30ms` cold / `~0.2ms` cached) with per-subsystem graceful degradation. |
| **Main-Thread E-Core Affinity Bug Fix** | **Limitation**: `CApplication::Run` hardcodes `SetThreadAffinityMask(1 << (M/2))`, trapping EU4's main simulation thread onto a single slow E-Core on modern hybrid Intel/AMD X3D CPUs → **Fix**: NOPs the single-core lock, pins main & worker threads to P-Cores / X3D V-Cache CCDs via hardware topology detection, and disables Windows EcoQoS throttling. |
| **Deterministic Lock-Free P-Core `ParallelFor`** | **Limitation**: EU4's legacy TBB `ParallelFor` allocates heap task objects per dispatch and suffers kernel scheduling / false-sharing stalls on fine-grained loops → **Fix**: Replaces `ParallelFor` and waits with a zero-alloc, deterministic dynamic-chunking `WaitOnAddress` P-Core pool and upgrades script parallelism to LPT work-stealing (`125M+` iters, `0` fallbacks). |
| **Foreground Speed-5 Adaptive Render & 4-HUD Decoupling** | **Limitation**: At Speed 5, EU4 synchronously redraws the full D3D9 3D map and refreshes TopBar/Alerts/HRE/Outliner every single game day, burning ~half of main-thread time on transient frames → **Fix**: Runs adaptive ~15 FPS rendering + 4-HUD skip by default (`46%–61%` frames skipped) with 0ms input wake, 6 safety guards (D3D9/Ironman/Popups/Lobby/Console), and D3D9 state deduplication. |
| **8-Thread Parallel Save Compression & Fast Load** | **Limitation**: Stock save compression uses single-threaded `zlib L6` (`~145 MB/s`), freezing large mods for `1.6s+` on every save → **Fix**: Replaces Deflate with 8-thread `zlib-ng v2.2.4` (`850–1,392 MB/s`, **`5.9×–9.6×` faster**) and Inflate with `libdeflate v1.23` (`600–898 MB/s`), 100% CRC32-exact & Ironman/vanilla compatible. |
| **Daily Parallel Loops & Province Hotpath Overhaul** | **Limitation**: `DailyTbb1`, `DailyProvTbb1/2`, and `ProvCalc36` repeatedly recompute unchanged dev/unrest/trade-power/monument modifiers and reallocate strings on static modifier copies → **Fix**: Adds fingerprint caches (`Prov_GetDev/Unrest/TradePower`), 32-slot seqlock rings for `ProvCalc36` (`S12/S15/S21/S22`), fixes `CopyStaticModAssign` capacity growth, and defers contexts with order-preserving province MTTH K-SWI. |
| **MonthlySub $O(N^2)$ Dead-Tag Fix & `N6/N7` Skips** | **Limitation**: `MonthlySub (0x75DD80)` and monthly loops run $O(N^2)$ scans across all tags—including thousands of dead nations (e.g., 3,500+ dead tags in Fengyun)—causing billion-iter monthly stalls → **Fix**: Eliminates `0x75DD80`'s $O(N^2)$ dead-country scan, adds `N6/N7` empty-loop skips and incremental `RefreshKnowledge` indices, cutting 1st-of-month spikes by `28%–66%`. |
| **Multi-Dimensional K-SWI Bitset Indexes (13D/20D/24D)** | **Limitation**: EU4 brute-force evaluates hundreds of mercenary companies, triggered modifiers, estate privileges (`UpdateEstates`), gov names, disasters, and MTTH events every tick → **Fix**: Applies Z3-proved zero-false-negative AVX2 256-bit K-SWI bitset pruning + zero-alloc `UpdateEstates` fast paths, eliminating `90%+` impossible evaluations in a single SIMD instruction. |
| **Clausewitz Semi-Join Pushdown & `O(1)` TriggerSwitch** | **Limitation**: Nested `any_owned_province / every_country` scopes and multi-branch `trigger_switch` scripts linearly walk every entity and test branches via virtual dispatch → **Fix**: Pushes outer predicates down into bitset indexes via relational Semi-Join and dispatches 17 `TriggerSwitch` kinds natively in `O(1)` (`97.42%` hit rate). |
| **SimCache (9 Lock-Free Caches) + 120-Slot CalcMod** | **Limitation**: `GetRelativeStrength`, `HasMilitaryAccess`, `FortLevel`, `Winter`, `UpdateBorderDist`, `ProvCalcMod`, and `CalcMod_Pass2` recompute identical queries dozens of times per day while heap-allocating `CModifier`s → **Fix**: Introduces 9 nesting-safe epoch-versioned lock-free caches, in-place `CModifier` reuse (**5.44×** `ProvCalcMod`), and a 120-slot unified `CalcMod_Pass2` dispatcher. |
| **Diplomatic AI Engine (`AI_ForeignMinister`) Acceleration** | **Limitation**: `AI_ForeignMinister` re-evaluates `DiploActionCond` and `NewDiplo` (`IsVisible`/`IsAllowed`/`AIWillDo`) across all country pairs daily, recalculating `ROOT`-only invariants on every pair → **Fix**: Adds 100%-hit fast paths with epoch-versioned `ROOT`-invariant memoization, cutting `AI_ForeignMinister` CPU time by **`-29.8%`**. |
| **x64 JIT v3.0 Whole-Loop Compilation & AVX2 Scripting** | **Limitation**: Heavy-script `while` loops, fixed-point arithmetic, and `FixedSqrt` thrash interpreter/C++ boundaries with branch mispredictions → **Fix**: Upgrades x64 JIT with whole-loop native codegen, `KnownNodeAspects` folding, fast `FixedSqrt`, and runtime-dispatched AVX2 variable batches under strict W^X & bit-exact 32-bit saturation. |
| **Legacy-PC Compatibility Shield & Low-RAM Safeguards** | **Limitation**: Pre-AVX2 CPUs, Win7/Proton, `<=8 GB` RAM systems, and CJK localization patches are prone to `#UD` crashes, OOMs, or corrupted non-ASCII text → **Fix**: Isolates all AVX2/BMI2 code behind full `CPUID + OS_XSAVE/XGETBV` dispatch, keeps zero post-Win7 imports, auto-throttles RAM on `<=8 GB` systems, and atomically falls back on non-ASCII lexer bytes. |

### Core Foundation (`v2.0.0`)
- **Third-Party Plugin Compatibility Shield ([`src/core/compat_shield.cpp`](src/core/compat_shield.cpp))**: Detects third-party hooks at launch, uses **0-byte `.text` VTable interception** with atomic fallback on non-ASCII bytes for `CTextLexer`, and excludes font/runtime cache directories from `P3` VFS caching.
- **AVX2 Lexer Kernels, Umbra-12B `TokenMap` & Auto-Reclaiming VFS Cache ([`src/native/parser_simd_avx2.cpp`](src/native/parser_simd_avx2.cpp), [`src/native/parser_accel.cpp`](src/native/parser_accel.cpp))**: Runtime-dispatched 32B/step AVX2 scanning with automatic startup VFS cache reclamation at Main Menu.
- **x64 JIT v2.0 + 1-Witness Event Shortcut ([`src/script/jit_x64.cpp`](src/script/jit_x64.cpp), [`src/script/var_accel_events.inl`](src/script/var_accel_events.inl))**: W^X dual-mapped `PAGE_EXECUTE_READ` slabs + Granlund-Montgomery magic division/round/mod + hot/cold splitting + Mini-SSA.
- **Core Infrastructure ([`src/core/async_log.cpp`](src/core/async_log.cpp), [`src/core/os_tune.cpp`](src/core/os_tune.cpp), [`src/core/mod_detect.cpp`](src/core/mod_detect.cpp))**: Lock-free SPSC async logger, hybrid P/E-core scheduling with EcoQoS disable, and ZIP archive (EOCD) mod detection.

### Part 1: Universal Native C++ Engine & Startup Acceleration ([`src/native/rk_accel.cpp`](src/native/rk_accel.cpp), [`src/native/parser_accel.cpp`](src/native/parser_accel.cpp))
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

- **Tiered Hook Engine ([`src/core/hook_util.cpp`](src/core/hook_util.cpp))**
  - **Paradox Bug**: Intercepting dozens of virtual script effects/triggers via naive inline detours risks breaking instruction boundaries and bloated `.text` patches.
  - **Fix**: Intercepts 45+ `CEffect`/`CTrigger` entries via atomic `.rdata` VTable swaps (`0` `.text` bytes modified) and uses thread-suspended 5-byte `E9` near-jump relays for non-virtual targets under strict W^X (`PAGE_EXECUTE_READ`).
- **Interned `FlatTable` Variable Store & `FastSaveLoad` (`Read` + `FastSaveWrite`) ([`src/script/var_accel.cpp`](src/script/var_accel.cpp))** *(Upgraded in v1.0.3)*
  - **Paradox Bug**: `CVariables` stores every variable in a heap-allocated `std::map<std::string, CFixedPoint>` red-black tree, turning every read/write, save-game load (`ReadMember`), and save-game write (`WriteMembers`) into pointer chasing, tree rebalancing, and string formatting.
  - **Fix**: Interns AST variable names to `uint16_t` IDs backed by chunked `O(1)` `FlatTable` arrays with a zero-heap stack overlay for `variable_arithmetic_trigger`; **save loading** reads variables directly into `FlatTable` (paired with `P1 + P2` fast `gamestate` lexing/fixed-point parsing), and **save writing (`FastSaveWrite`)** streams sorted variables directly from `FlatTable` (guarded by `bound_cv` + `bound_head` identity checks) without dirty tree flushes (writes `12.0M` M&T 3.0 save variables in **`~185–230 ms`**, avoiding `5,796+` tree flushes).
- **Micro-IR, Native x64 JIT & Zero-Frame Event Triggers ([`src/script/micro_ir.h`](src/script/micro_ir.h), [`src/script/jit_x64.cpp`](src/script/jit_x64.cpp))** *(Upgraded in v1.0.3)*
  - **Paradox Bug**: Evaluating deeply nested `if / AND / OR / NOT` script ASTs and event `can_trigger` checks incurs massive virtual dispatch overhead, repeated DLC checks, and repeated scope lookups on every tick.
  - **Fix**: Lowers hot effect/trigger trees into flat `MicroOp[]` bytecode (with De Morgan short-circuiting, `AndBoolWrap` flattening, `has_dlc` folding, 11-DLC bitmask caching, and 5 zero-frame native trigger evaluators: `is_year`, `ai`, `is_at_war`, `is_subject`, SSE2 `has_global_flag`) and compiles hot blocks to native x64 code with bit-exact 32-bit saturating `CFixedPoint` math.
- **`O(K)` Self-Healing Dense Bitset Index ([`src/script/mt_custom.cpp`](src/script/mt_custom.cpp))**
  - **Paradox Bug**: M&T's `every_province` / `any_province` loops linearly scan all ~5,650 provinces to test a single `has_province_flag` that matches only a tiny subset.
  - **Fix**: Maintains L1-resident 2 KB dense bitsets updated live on `CFlags::Set/Clear`, iterating only matching provinces via `_BitScanForward64` in exact native order with SSE2 SIMD acceleration for direct flag checks.
- **Strict-Barrier Modifier Coalescing & Microsoft `mimalloc v2.1.9` ([`src/script/var_accel.cpp`](src/script/var_accel.cpp), [`src/core/slab_alloc.cpp`](src/core/slab_alloc.cpp))**
  - **Paradox Bug**: Batched script modifier edits trigger cascading `RecalcEstateModifiers` / `CountryCalcMod` recomputations, while heavy script allocations contend on Windows CRT heap locks.
  - **Fix**: Coalesces redundant modifier/estate recalculations behind strict read/write barriers, and routes `eu4.exe`'s 4 Heap IAT slots to lock-free Microsoft `mimalloc v2.1.9` protected by an `ntdll!Rtl*Heap` cross-DLL shield.

---

## Installation

### Requirements
- **Europa Universalis IV Steam `1.37.5.0 Inca` or GOG `1.37.5.2 (86512)` (Windows x64 / Steam Proton)**. On unrecognized minor builds, the built-in Universal Dynamic SigEngine attempts zero-hardcode dynamic resolution with per-subsystem graceful degradation, aborting cleanly without modifying memory if core validation fails.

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

Requires Windows x64, **Visual Studio 2019 / 2022 / 2026 C++ Build Tools (MSVC x64 + MASM `ml64`)**, and **CMake** (`build.bat` automatically prefers `Ninja` and falls back to `NMake Makefiles`):

```bat
cd src
build.bat
```

`build.bat` locates Visual Studio via `vswhere.exe`, builds the static dependencies (`mimalloc v2.1.9`, `zlib-ng v2.2.4`, `libdeflate v1.23`), and compiles `src\build\eu4_perf_accel.dll`, `src\build\version.dll`, and `src\build\test_offline.exe` as baseline x86-64 (with `/arch:AVX2` isolated strictly to the 2 runtime-CPUID-dispatched SIMD kernel TUs) at `/O2 /W4` (zero warnings).

Run the offline verification suite:
```bat
src\build\test_offline.exe "C:\Path\To\Europa Universalis IV\eu4.exe"
```
The `eu4.exe` path is optional; when omitted (e.g., in GitHub Actions), PE byte checks are skipped while fixed-point, x64 JIT, 16-thread `mimalloc`, hook engine, and `version.dll` proxy export tests execute normally.

---

## Verification

- **Live Shadow Verification (`verify_rk = 1`, >1.1 Billion live checks → `0 mismatches`)**:
  - **`v3.0.0` M&T 3.0 Full Multi-Year Re-Audit (770d + 233.67 MB Save & Reload)**: **`>1.1B`** live checks in a single run (`638.8M` triggers, `327.1M` lex tokens, `48.6M` `N3`, `46.3M` `RK`, `22.3M` `N5`, full `SimCache` + `CalcMod` shadow verification, `ZipAccel` exact CRC `0xD1A9049B`, `ThreadPoolAccel` `104.3M` iters / `0` fallbacks) → **`0 mismatches`**.
  - **Cumulative Module Audits (`P1–P4` / `A1` / `N1–N5` / `CVariables`)**: `119M+` lex tokens, `1.80M+` VFS stats, `67.69M+` `RefreshKnowledge` pairs, `550M+` monthly relation loops, `76,049` full 28 KB modifier struct checks, and `11.91M` `FastSaveWrite` variable audits → **`0 mismatches`**.
- **Multi-Year Dual-Save Audits (OFF vs ON)**: Verified across **M&T 3.0** (`5,657` provinces / `1,324` countries / `12.03M` variables, auditing `Class_Total`, `SF_Total`, `Class_Wealth`, `Land_Travel`, Communication Efficiency (CE), and clean vanilla loading of `ZipAccel`-compressed saves) and **Anbennar** (`7,038` provinces / `1,869` countries) with `0` gameplay regressions.
- **Offline Verification & Formal Gates (4/4 Green on Steam + GOG)**:
  - `test_offline.exe` (Steam & GOG): Validates all **`196`** inline prologues, **`11`** mid-function sites, **`61`** pure VTable slots, **`687/687`** Dynamic SigEngine symbols + **`11/11`** `OFF_Idler` offsets + fault-injection degradation (`~30ms` cold / `~0.2ms` cached), `108,028` JIT checks, AVX2 guard-page & CRLF fuzzing, 500K fixed-point fuzzing, 8T `zlib-ng`/`libdeflate` round-trips, all `17` `version.dll` exports, and 16-thread `mimalloc` stress.
  - `tools/audit_hook_boundaries.py`: Capstone x64 disassembly audit of all **`199/199`** `HookSpec` entries on both Steam & GOG (`0` misaligned `near_len`, `0` RIP-relative/branch hazards).
  - `tools/verify_formal_z3.py`: Z3 SMT `QF_BV` (**8/8 PROVED**) formal proofs for fixed-point arithmetic and 256-bit K-SWI zero-false-negative masks.
- **Process Exit Safety**: `DllMain(DLL_PROCESS_DETACH)` checks `lpvReserved != nullptr` so process termination flushes reports without suspending exiting threads.

---

## Disclaimer & License

- Designed for single-player performance. Obtain host and lobby agreement before using in multiplayer.
- Licensed under the [MIT License](LICENSE). Bundles the following third-party open-source libraries under their respective licenses:
  - [Microsoft mimalloc v2.1.9](src/third_party/mimalloc/LICENSE) (MIT License)
  - [zlib-ng v2.2.4](src/third_party/zlib-ng/LICENSE.md) (zlib License)
  - [libdeflate v1.23](src/third_party/libdeflate/COPYING) (MIT License)
