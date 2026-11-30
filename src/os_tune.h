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
    bool     eco_qos_disabled   = false;
    char     summary[192]       = {};
};

// Detects L3 cache / hybrid P+E topology and disables Win11 EcoQoS throttling.
// Safe to call during startup (no threads spawned, no loader-lock unsafe calls).
void InitOsTune();

// Applies soft SetThreadSelectedCpuSets preference for the simulation thread
// (highest-L3 AMD X3D CCD or Intel P-Cores). No-op on symmetric CPUs.
void SteerSimThreadToPerfCores();

// Applies soft SetThreadSelectedCpuSets preference for background helper threads
// (E-Cores or non-X3D CCD if heterogeneous).
void SteerBackgroundThreadToEfficiencyCores();

const CpuTopologyInfo& GetTopologyInfo();

} // namespace eu4_ostune
