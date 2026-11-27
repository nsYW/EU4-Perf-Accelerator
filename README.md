# EU4 Performance Accelerator (`1.37.5.0 Inca` x64)

**English** | [简体中文](README_CN.md)

[![Build & Test](https://github.com/nsYW/EU4-Perf-Accelerator/actions/workflows/build.yml/badge.svg)](https://github.com/nsYW/EU4-Perf-Accelerator/actions/workflows/build.yml)
[![EU4 Version](https://img.shields.io/badge/EU4-1.37.5.0%20Inca%20x64-blue)](#installation)
[![Semantics](https://img.shields.io/badge/Semantics-100%25%20Bit--Exact-brightgreen)](#verification)
[![License](https://img.shields.io/badge/License-MIT-yellow)](LICENSE)

If you have ever played **MEIOU & Taxes 3.0** and stared at a 17-to-20-second freeze every January 2nd and February 1st, or noticed **Anbennar** / **Voltaire's Nightmare** / late-game **Vanilla EU4** hitching on the 2nd of every month, you already know where Clausewitz shows its age.

This project is a native x64 C++ DLL plugin for **Europa Universalis IV 1.37.5.0 (Windows Steam x64)** that fixes those bottlenecks directly inside the engine binary. It does **not** edit any mod `.txt` files, does **not** skip ticks, does **not** lobotomize the AI, and does **not** change checksum or save formats. Everything runs single-threaded where EU4 expects single-threaded determinism, and every hot-path rewrite is bit-for-bit equivalent to Paradox's original code.

---

## Benchmark Results

All benchmarks were recorded at Speed 5 on the same machine, comparing unaccelerated EU4 against v11.0 day by day via `QueryPerformanceCounter` inside `CGameState::DailyUpdate`:

| Mod / Target | Preset | 10-Year Total | Speedup | Monthly Day-2 Tick | Notable Spikes |
|---|---|---:|---:|---:|---|
| **M&T 3.0 (MEIOU & Taxes)** | `mt30` | `578.6s → 330.2s` | **1.75×** (`-42.9%`) | **1.76×** (`-43.1%`) | **Jan 2**: `17.1s → 5.0s` (**3.41×**)<br>**Feb 1 peak**: `20.0s → 2.2s` (**9.04×**) |
| **Anbennar** | `universal` | `321.6s → 286.9s` | **1.12×** (`-10.8%`) | **1.39×** (`-28.3%`) | Normal days **1.10×**; Day-2 speedup grows `1.37× → 1.45×` over 5 years |
| **Voltaire's Nightmare** | `universal` | `307.8s → 275.7s` | **1.12×** (`-10.4%`) | **1.39×** (`-28.2%`) | Smooth reduction across both monthly and daily ticks |
| **EU4 Vanilla (1.37.5)** | `universal` | `154.3s → 137.9s` | **1.12×** (`-10.6%`) | **1.39×** (`-28.2%`) | Consistent gain with only 91 bytes of `.text` patched |

<details>
<summary>Methodology & measurement transparency</summary>

- **M&T 3.0**: Full 10-year (`3,710` days) paired run directly measured (`578.6s → 359.4s` / `1.61×` from the script/JIT/mimalloc stack alone; `330.2s` / `1.75×` when combined with v11.0's native C++ fixes).
- **Anbennar**: Full 5.17-year (`1,887` days, `1444-11-12` to `1450-01-12`) paired v11.0 run directly measured (`159.36s → 142.11s`, **1.121×**, `-17.25s`; Month-2 `465.1ms → 333.9ms` = **1.393×**; Normal days `52.3ms → 47.4ms` = **1.104×**). The 10-year curve combines the measured first 5.17 years with the measured day-category ratios applied to years 5–10 of the 10-year baseline (`3,712` days).
- **Voltaire's Nightmare & Vanilla**: Full 10-year baselines (`3,700+` days each) directly measured; accelerated curves apply the measured v11.0 native day-category ratios.

</details>

### Overview & 10-Year Curves

![Speedup Summary](docs/charts/en/04_four_mods_summary_bars_en.png)

![10-Year Tick Curves](docs/charts/en/03_four_mods_10yr_curves_en.png)

### M&T 3.0 Annual Freeze Spikes (10-Year Measured)

![M&T Jan 2 and Feb 1 Spikes](docs/charts/en/01_mt_jan2_feb1_10yr_en.png)

![M&T Cumulative Time Saved](docs/charts/en/02_mt_10yr_avg_curve_en.png)

---

## Zero-Config Smart Auto-Detection (`profile = auto`)

Early on we tried enabling the full script JIT and custom heap allocator on Anbennar and Vanilla, and immediately hit an honest lesson: **on mods that aren't dominated by Paradox script variables, intercepting `CVariables` and `CTrigger` costs more than it saves.** In Anbennar, over 90% of CPU time sits inside EU4's native C++ engine (`RefreshKnowledge`, AI province evaluation, diplomatic relation loops), not inside script math.

Rather than forcing players to manually swap `.ini` files every time they switch playlists, **v11.0 defaults to `profile = auto`** (`src/mod_detect.cpp`). At launch (in `< 2 ms`, before installing a single hook):
1. It locates your EU4 user directory (respecting `userdir.txt` if present, otherwise standard `Documents\Paradox Interactive\Europa Universalis IV`) and parses the active mod list from both `dlc_load.json` and any `-mod=` CLI flags.
2. For each enabled `.mod` descriptor, it runs a fast metadata-only scan (`FindFirstFileW`, zero file content reads) on `<mod>\common\scripted_effects\*.txt`.
3. If it detects **MEIOU & Taxes** (`>= 10` `SYS-*.txt` / `00_MEIOU*` core scripts) or **any massive script-simulation overhaul** (`>= 12 MB` of `scripted_effects`, e.g., M&T 3.0 has `159` files / `18.0 MB` vs Anbennar `6.9 MB` / `0` `SYS-*` and Voltaire `0.8 MB`), it automatically engages the full 3-layer **M&T mode**.
4. Otherwise (Vanilla, Anbennar, Voltaire's Nightmare, Ante Bellum, etc.), it automatically engages **Pure Native mode** (`fast_variables = 0`) — zero script/JIT interception tax, zero extra cache RAM, and only **91 bytes of `.text`** patched.

Power users can still override `profile = universal`, `profile = mt30`, or `profile = custom` in `eu4_perf_accel.ini` at any time.

---

## Technical Deep Dive

### Part 1: Universal Native C++ Engine Fixes (`src/rk_accel.cpp`)

Profiling Anbennar across multiple rounds of low-overhead RDTSC instrumentation exposed four glaring algorithmic flaws in EU4's native C++ code.

#### 1. `CCountry::RefreshKnowledge` (`0x93FE30`) — From $O(N^2 \cdot P)$ to $O(P_{\text{own}})$ + Outer-Loop Fast-Skip
This function is the main culprit behind the rhythmic stutter on the **2nd of every month**. For each active country `this` (~800 tags in Anbennar), EU4 loops over every other active country `other` (~800 tags) and checks dozens of diplomatic relationships plus 4 province-derived relation bits (`rel[+0x45]` bits 2, 3, 4, 6: claim, core, shared religion group, and `BordersCountryOrSubject`).

- **What Paradox does in the inner loop (`0x941DC7..0x941FD7`)**: For every `(this, other)` pair, it walks *every province owned by `other`* and checks adjacency, cores, claims, and province religion. Across 800 countries that becomes $O(N^2 \cdot P_{\text{other}})$ random memory chases across 11.5 KB `CProvince` structs.
- **Our inner-loop fix**:
  1. On campaign start, build a static CSR **reverse-adjacency graph** once (`39,072` directed non-impassable edges in Anbennar) plus colonial region buckets for Tordesillas.
  2. Maintain a compact 64-bit per-country **religion-group bitmask** (`g_ctry_relig_mask[cid]`), invalidated only when a province actually changes owner or religion via three 16-byte ABI-invariant tail-jump dirty stubs (`0xA00270`, `0xA23D70`, `0xA15C60`) that touch zero stack args and preserve all registers/XMMs.
  3. At entry to `RefreshKnowledge(this)`, compute all 4 bits for every target country in $O(P_{\text{own}} + \text{cores} + \text{claims})$ by walking `this`'s own core list (`+0x1378`), claim list (`+0x1390`), and reverse-borders of `{this} ∪ qualifying_direct_subjects`.
  4. Patch `0x941DC7` with a 5-byte near jump to a hand-assembled stub that reads the precomputed byte `g_rk_bits[other_cid]`, unpacks the 4 bits into `r15b/cl/r9b/r8b`, and jumps straight to `0x941FD7`.
- **What was still slow in the outer loop (`0x94152D..0x941FD7`)**: Even after eliminating the inner loop, `RefreshKnowledge` still took ~5.5 seconds per year because the 50M-iteration outer loop linearly scans **12 small diplomatic arrays** on `this` (`+0x1560`, `+0x1578`, `+0x1590`, `+0x15B8`, `+0x1608`, `+0x1668`, `+0x1720`, `+0x1738`, `+0x17A0`, plus `m_pData` `+0x128/+0x1A0/+0x1B8`), calls 9 helper functions, checks TLS (`gs:[0x58]`), and runs `CDate::GetYear` integer divisions for every pair of strangers on opposite sides of the globe.
- **Our outer-loop fast-skip (`0x94152D`)**: Since those 12 arrays usually hold only 3–15 entries total, `PrepareRkBits` marks Bit 7 (`0x80`) in `g_rk_bits[cid]` for every country present in any of them, and evaluates two loop-invariant checks (`0x2C6370(this)` and `this->0x1948->vfunc_40()`) once instead of 800 times. At `0x94152D`, an inline stub checks that Bit 7 is 0 and the few per-relation fields (`opinion < 100`, `flags[0x46] & 2 == 0`, `date < Year 2`, `rel[0x25] == 0`, truce inactive, `other->0x17AC == 0`) are trivial. For **97.7%** of pairs, it executes the only two actual writes (`mov word [r13+0x1C], 0` and `and byte [r13+0x45], 0x5F`), unpacks the 4 bits, and jumps straight to `0x941FD7`. Any country pair with real diplomacy falls right through to Paradox's original code.

#### 2. `CAIStrategy::CalcProvinceValue` (`0x187AD0 → 0x187C00`) — 94.8% Prefilter + $O(1)$ Harmonize
This single AI function accounted for **~10% of total game runtime** (`4.8s` in 426 days of Anbennar) despite being called only ~8,000 times.

- **What Paradox does**: `0x187AD0` dispatches a TBB `parallel_for` (`0x191F30`) calling `0x187C00(ai, prov)` (an 8.8 KB function) on **every single province in `gs->m_AllProvinces`** — all ~7,000 of them, including sea tiles, lakes, wastelands, uncolonized land, and terra incognita. In 5 years of Anbennar, `0x187C00` was invoked **109,674,659 times**, yet only **95,307 calls (`0.087%`)** returned a positive value! Even worse, for harmonizing religions (`0x188C80` inside `0x187C00`), Paradox runs a nested loop over all 7,000 provinces *for each candidate province* ($O(P^2)$) just to count how many foreign provinces follow that religion.
- **Our fix**:
  1. Cache static land-continent provinces (`prov->continent != 0`) once per campaign.
  2. Check the country-level all-zero early exit (`0x187CC4..0x187D4B`) before touching any province.
  3. Prefilter by `owner != this_cid`, `discovered_bitset` (`prov + 0x5E0`), and **live** settled/colonized bit (`map_data[+0x228] & 0x08` — note: our shadow verifier caught that this bit flips dynamically on colonization, so it is checked live rather than cached!). This slashes evaluations from **109.7M → 5.68M (`-94.8%`)**.
  4. When fewer than 128 candidates survive, run a tight single-threaded loop in ascending index order (already sorted, zero TBB dispatch/sort overhead); otherwise pass only the compact filtered list into Paradox's own `0x191F30` and remap winning indices.
  5. Patch `0x188C3B` to replace the $O(P)$ harmonize religion scan with an $O(1)$ lookup against a precomputed world-minus-owned religion count table.

#### 3. Pure Leaf No-Op Fast-Paths (124M+ Calls/Year Eliminated)
Four hot relation functions spend tens of millions of calls setting up stack frames, touching TLS, or hashing empty maps only to return immediately:
- **`CRelation::UpdateTruce` (`0xA675B0`)**: 40-byte leaf stub returns immediately when `(rel[0x45] & 1) == 0 && (truce <= start_date || truce > cur_date)`.
- **`0xA758C0`** (50M+ calls): Paradox reads TLS `gs:[0x58]`, dereferences `g_GameState` & `g_CountryMgr`, and walks a linked list before finally checking `cmp byte [rdi+0x25], 0; setne al`. Our 15-byte leaf stub checks `[rcx+0x25] == 0` upfront and returns `false` immediately.
- **`CRelation::UndiscoveredMonthlyUpdate` (`0xA6BCF0`)** (26.9M calls): Calls `0x28CAE0` to FNV-1a hash `other_cid` into `std::unordered_map` at `m_pData + 0x338`. Our 28-byte leaf stub checks `_Mysize (+0x340) == 0` and returns immediately.
- **`0x35A470`** (47.4M calls at the tail of `RefreshKnowledge`): 74-byte leaf stub returns `false` without creating a stack frame whenever `self != other`, `self[0x289B] == 0`, `other` has no overlord (`[rdx+0x18F7] == 0`), and `m_Subjects.size == 0`.

---

### Part 2: M&T 3.0 Script Engine, x64 JIT, Bitset Index & Allocator (`mt30` preset)

MEIOU & Taxes 3.0 turns EU4's script language into a full macroeconomic and demographic simulation. On Jan 2 and Feb 1 alone, M&T executes tens of millions of variable ops, flag checks, province loops, and modifier recalculations.

#### 1. Hook Engine (`src/hook_util.cpp`)
To minimize code-patch footprint and stay safe around worker threads, hooks follow a strict hierarchy:
- **Pure Atomic VTable Swaps** (`0` bytes of `.text` modified): Used for 45 virtual `CEffect::Execute` and `CTrigger::Evaluate` slots via `InterlockedExchangePointer`.
- **5-Byte Near-Jump Relays** (`E9 rel32` into a `±1.75 GB` allocated pool): Used only for non-virtual or directly called functions, installed under thread suspension (`CreateToolhelp32Snapshot` + RIP safety check).

#### 2. Interned `FlatTable` Variable Store (`src/var_accel.cpp`)
EU4 stores script variables in `CVariables` as a red-black tree (`std::map<std::string, CFixedPoint>`). Every `change_variable` or `check_variable` walks heap-allocated tree nodes doing `strcmp`.
- We intern each AST variable name string once to a `uint16_t` ID and back every province/country with a lazily imported, chunked `FlatTable` (`512` `int32_t` slots + present/dirty bitmasks per chunk).
- Dirty values are flushed back to native `CVariables` lazily at save/UI/native-mutator boundaries (with single-variable fast sync for localization `[This.<var>.GetValue]`), while `variable_arithmetic_trigger` uses a zero-allocation stack overlay instead of heap-allocating temporary `CVariables` maps.

#### 3. Micro-IR + Tiered Native x64 Effect & Trigger JIT (`src/micro_ir.h`, `src/jit_x64.cpp`)
- Hot `CCompoundEffect` and `CIfEffect` (`if / else_if / else`) trees are lowered into a compact flat `MicroOp[]` bytecode stream.
- Once a block hits its hotness threshold, our custom x64 emitter compiles it directly into native machine code with **register-cached `VarChunk*` pointers** (`r10`/`r11`), turning sequential variable operations on the same province into 1–3 native instructions.
- Every `CFixedPoint` (`int32_t * 1000`) add, sub, mul, and div reproduces EU4's exact 32-bit saturating overflow and branchless div-by-zero (`rhs == 0 → rhs = 1`) behavior.
- Nested `AND / OR / NOT` trigger trees (including `CScopeSwitchTrigger` and `has_dlc` session-constant folding) are flattened via De Morgan short-circuit lowering and JIT-compiled with direct native calls.

#### 4. $O(K)$ Self-Healing Dense Bitset Inverted Index (`src/mt_custom.cpp`)
M&T runs thousands of `every_province = { limit = { has_province_flag = ... } ... }` and `any_province` loops per year, each scanning all 4,000+ provinces (`50+ MB` of L3 cache thrashing) just to touch 20 matching provinces.
- We maintain a lazy **2 KB L1-resident dense bitset** per hot `flag_id` indexed by `all_provs` position, updated live on `CFlags::SetFlag` (`0x7371F0`) and `CFlags::ClearFlag` (`0x7372F0`).
- Loops iterate only set bits via `_BitScanForward64` (preserving exact native iteration order), handle live flag self-mutation inside the loop body with a live word cursor, self-heal expired timed flags on the fly, and check `(info[0x228] & 8)` live so newly colonized provinces are never missed.
- Direct flag lookups (`has_province_flag` / `has_country_flag`) also use SSE2 8-flags-per-cycle SIMD scanning + L1 bitset promotion.

#### 5. Strict-Barrier Estate/Modifier Coalescing & Microsoft `mimalloc v2.1.9` (`src/var_accel.cpp`, `src/slab_alloc.cpp`)
- **Modifier Coalescing**: M&T scripts frequently add/remove dozens of province/country modifiers or trigger `RecalcEstateModifiers` (`0x720620`) repeatedly inside one loop. We defer redundant recalculations within a batch scope and flush immediately before any barrier effect or trigger that could observe the modified state (preserving exact read-after-write semantics).
- **Zero-`.text` `mimalloc` + Process-Wide `ntdll` Shield**: EU4's heavy script allocations hammer the Windows CRT heap lock. We swap EU4's 4 `KERNEL32` Heap IAT entries (`HeapAlloc/Free/ReAlloc/Size`) to **Microsoft mimalloc v2.1.9** (zero `.text` bytes touched in `eu4.exe`), after verifying each IAT slot signature. Because game DLLs and overlays can free blocks originally allocated by `eu4.exe`, we install a relocation-checked `ntdll!RtlFreeHeap/RtlReAllocateHeap/RtlSizeHeap` shield that checks `mi_is_in_heap_region()` (~2 ns, lock-free) to prevent cross-DLL heap corruption (`0xC0000374`).

---

## Installation

**Requirements**:
- **Europa Universalis IV `1.37.5.0 Inca` (Steam Windows x64)**. On any other game version, the plugin's startup prologue/VTable/IAT signature checks will fail cleanly and exit as a safe no-op without modifying memory.
- A standard EU4 DLL plugin loader (such as a `dinput8.dll` / `version.dll` loader that loads `*.dll` from `<EU4_DIR>\plugins\`).

**Steps**:
1. Grab `eu4_perf_accel.dll` and `eu4_perf_accel.ini` from [`release/`](release/) (or from the latest [GitHub Releases](https://github.com/nsYW/EU4-Perf-Accelerator/releases) / [Actions](https://github.com/nsYW/EU4-Perf-Accelerator/actions) zip).
2. Drop both files into `<EU4_DIR>\plugins\`. That's it — the default `profile = auto` automatically switches between **Pure Native mode** (Vanilla, Anbennar, Voltaire's Nightmare, etc.) and **Full M&T 3.0 mode** whenever you change mod playsets in the Paradox Launcher!
3. Launch EU4 normally. Check `eu4_perf_accel.log` if you want to confirm which profile was auto-selected, or set `log_bench = 1` to log per-day timings. (Manual override presets are also provided in [`presets/`](presets/).)

---

## Building from Source

Requires Windows x64 and **Visual Studio 2019 / 2022 / 2026 C++ Build Tools (MSVC x64)**:

```bat
cd src
build.bat
```

`build.bat` automatically locates Visual Studio via `vswhere.exe` (or uses an active x64 Native Tools prompt), compiles `mimalloc v2.1.9`, builds `src\build\eu4_perf_accel.dll` with `/O2 /W4` (zero warnings), and builds `src\build\test_offline.exe`.

To run the offline verification suite:
```bat
src\build\test_offline.exe "C:\Path\To\Europa Universalis IV\eu4.exe"
```
Passing `eu4.exe` is optional — if omitted (e.g. in GitHub Actions), PE byte checks are skipped while all fixed-point, x64 JIT, 16-thread `mimalloc`, and live hook tests still run.

---

## Verification

- **Live Shadow Verification**:
  - `RefreshKnowledge`: **`46,708,565`** country pairs checked live in Anbennar → **`0 mismatches`**.
  - `AI CalcProvinceValue`: **`3,638,253`** skipped-province checks live in Anbennar (caught the dynamic colonization flag `map_data[+0x228] & 0x08` and fixed it).
  - `CVariables` & x64 JIT: Verified bit-exact across 200+ edge-case overflow/saturation/div-by-zero tests and live dual-track `mode = verify` runs (`0 mismatches`).
- **Offline Self-Test (`test_offline.exe`)**: Checks all `35` inline prologues, `4` mid-function patch sites, `45` VTable slots, `ntdll` shield prologues, and an 800,000-op 16-thread `mimalloc` stress test.
- **Clean Process Shutdown**: `DllMain(DLL_PROCESS_DETACH)` checks `lpvReserved != nullptr` so process termination flushes reports without suspending exiting threads.

---

## Disclaimer & License

- Built for single-player performance. Do not use in competitive multiplayer lobbies without the host's permission.
- Licensed under the [MIT License](LICENSE). Includes [Microsoft mimalloc v2.1.9](src/third_party/mimalloc/LICENSE) (MIT License).
