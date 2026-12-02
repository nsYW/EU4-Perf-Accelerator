#pragma once
#include <cstdint>

namespace eu4_ostune {

struct CpuTopologyInfo {
    uint32_t logical_cpus       = 0;
    uint32_t perf_cpu_set_count = 0;
    uint32_t bg_cpu_set_count   = 0;
    uint32_t max_l3_kb          = 0;
    uint32_t min_l3_kb          = 0;
    bool     is_asymmetric_l3   = false; // e.g., AMD 7950X3D / 9950X3D
    bool     is_hybrid_p_e      = false; // e.g., Intel 12th-15th Gen P/E cores
    bool     has_soc_lpe        = false; // e.g., Intel Meteor/Arrow Lake LP-E (l3_kb == 0)
    bool     is_wine_proton     = false; // Wine / Steam Proton / Steam Deck
    bool     is_steam_deck      = false;
    bool     has_fast_pdep      = false; // BMI2 PDEP excluding slow AMD Zen 1/2 (Family 0x17)
    bool     large_pages_ready  = false; // SeLockMemoryPrivilege granted & 2MB LargePages available
    size_t   large_page_min     = 0;
    bool     eco_qos_disabled   = false;
    char     summary[256]       = {};
};

// Detects L3 cache / hybrid P+E / LP-E / Proton / BMI2 / LargePages and disables Win11 EcoQoS.
// Safe to call during startup (no threads spawned, no loader-lock unsafe calls).
void InitOsTune();

bool   CanUseLargePages();
size_t GetLargePageMinBytes();

// Pathology 0 fix: NOPs EU4's AppRun SetThreadAffinityMask(1 << (N/2)) call that hard-pins
// the main simulation thread to a single E-core / non-X3D CCD core.
bool PatchAppRunAffinityCall(uintptr_t eu4_base);
void RestoreAppRunAffinityCall();
bool IsAppRunAffinityPatched();

// Unpins any single-core hard mask to process affinity, optionally hard-pins to P-cores / X3D CCD0
// on hybrid/dual-CCD CPUs, and applies Win10+ SetThreadSelectedCpuSets soft steering.
void SteerSimThreadToPerfCores(bool hard_pin_perf = true);

void SteerBackgroundThreadToEfficiencyCores();

// Bitmask of performance logical CPUs (Group 0, LP < 64) intersected with process affinity mask.
// Returns 0 on uniform CPUs or when unavailable.
uint64_t GetPerfAffinityMask();

// Recommended background worker count W = T - 1 for deterministic ParallelFor
// (total active threads T = min(perf_or_logical_cpus, 12), so W in [0, 11]).
uint32_t GetRecommendedParForWorkers();

const CpuTopologyInfo& GetTopologyInfo();

inline bool IsAsymmetricTopology() {
    const auto& t = GetTopologyInfo();
    return t.is_hybrid_p_e || t.is_asymmetric_l3 || t.has_soc_lpe;
}

} // namespace eu4_ostune
