#pragma once
#include <cstdint>

namespace eu4_cpu {

struct CpuFeatures {
    bool has_ssse3  = false;
    bool has_popcnt = false;
    bool has_avx2_full = false; // OSXSAVE + XCR0(XMM|YMM) + AVX + AVX2 + BMI1 + BMI2 + POPCNT
    uint64_t total_phys_mb = 0; // Total physical RAM in MiB (0 if unknown)
    uint32_t logical_cpus  = 1; // Always >= 1 (Win7+ safe via GetSystemInfo)
};

// Thread-safe, baseline-x64-only CPU & RAM capability detection.
// Guaranteed to contain ZERO AVX/AVX2/BMI1/BMI2/POPCNT instructions.
const CpuFeatures& GetCpuFeatures();

inline bool HasFullAvx2() { return GetCpuFeatures().has_avx2_full; }
inline bool IsLowRamMachine() {
    uint64_t mb = GetCpuFeatures().total_phys_mb;
    return mb > 0 && mb <= 8192;
}

} // namespace eu4_cpu
