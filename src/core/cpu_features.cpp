#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include "cpu_features.h"
#include "parser_simd_avx2.h"
#include "var_simd_avx2.h"
#include <atomic>

// IMPORTANT: This translation unit MUST be compiled with baseline x86-64 (NO /arch:AVX2).
// All CPUID probes and scalar fallbacks live here so pre-AVX2 CPUs (Sandy Bridge,
// Ivy Bridge, AMD FX, older laptops, Win7 without AVX OS-save) can NEVER hit #UD.

namespace eu4_cpu {

namespace {

CpuFeatures DetectCpuFeaturesOnce() {
    CpuFeatures f{};

    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    f.logical_cpus = (si.dwNumberOfProcessors > 0) ? si.dwNumberOfProcessors : 1u;

    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        f.total_phys_mb = ms.ullTotalPhys / (1024ULL * 1024ULL);
    }

    int regs[4]{};
    __cpuidex(regs, 0, 0);
    int max_leaf = regs[0];
    if (max_leaf < 1) return f;

    __cpuidex(regs, 1, 0);
    f.has_ssse3      = (regs[2] & (1 << 9))  != 0;
    bool has_fma     = (regs[2] & (1 << 12)) != 0;
    f.has_popcnt     = (regs[2] & (1 << 23)) != 0;
    bool has_osxsave = (regs[2] & (1 << 27)) != 0;
    bool has_avx     = (regs[2] & (1 << 28)) != 0;

    // MSVC /arch:AVX2 may emit AVX, AVX2, FMA3, BMI1, BMI2 (shlx/shrx/bzhi), and POPCNT.
    // Require ALL of them + OS XMM/YMM save support (XCR0 bits 1 and 2).
    if (max_leaf >= 7 && has_osxsave && has_avx && has_fma && f.has_popcnt) {
        uint64_t xcr0 = _xgetbv(0);
        if ((xcr0 & 0x6ULL) == 0x6ULL) {
            __cpuidex(regs, 7, 0);
            bool has_bmi1 = (regs[1] & (1 << 3)) != 0;
            bool has_avx2 = (regs[1] & (1 << 5)) != 0;
            bool has_bmi2 = (regs[1] & (1 << 8)) != 0;
            if (has_avx2 && has_bmi1 && has_bmi2) {
                f.has_avx2_full = true;
            }
        }
    }
    return f;
}

} // namespace

const CpuFeatures& GetCpuFeatures() {
    static const CpuFeatures s_features = DetectCpuFeaturesOnce();
    return s_features;
}

} // namespace eu4_cpu

// Baseline-x64 SIMD detectors & scalar fallbacks (moved out of /arch:AVX2 TUs)

namespace eu4_parser_simd {

SimdLevel DetectSimdLevel() {
    const auto& f = eu4_cpu::GetCpuFeatures();
    if (f.has_avx2_full) return SimdLevel::Avx2;
    if (f.has_ssse3)     return SimdLevel::Ssse3;
    return SimdLevel::Scalar;
}

size_t NormalizeCrLfScalar(const uint8_t* src, size_t len, uint8_t* dst, bool& carry_cr) {
    size_t out = 0;
    bool prev_cr = carry_cr;
    for (size_t i = 0; i < len; ++i) {
        uint8_t c = src[i];
        if (prev_cr && c != '\n') {
            dst[out++] = '\r';
        }
        prev_cr = (c == '\r');
        if (!prev_cr) {
            dst[out++] = c;
        }
    }
    carry_cr = prev_cr;
    return out;
}

int32_t SkipWhitespaceScalar(const uint8_t* data, int32_t pos, int32_t total, int32_t& out_newlines) {
    while (pos < total) {
        uint8_t c = data[pos];
        if (c == ' ' || (c >= 0x09 && c <= 0x0D)) {
            if (c == '\n') ++out_newlines;
            ++pos;
        } else {
            break;
        }
    }
    return pos;
}

int32_t ScanQuotedScalar(const uint8_t* data, int32_t pos, int32_t lim, bool reject_non_ascii) {
    while (pos < lim) {
        uint8_t c = data[pos];
        if (c == '"' || c == '\\' || c == '\n' || c == 0u) break;
        if (reject_non_ascii && (c < 0x20u || c >= 0x7Fu)) break;
        ++pos;
    }
    return pos;
}

int32_t ScanIdentScalar(const uint8_t* data, int32_t pos, int32_t lim, bool reject_non_ascii) {
    while (pos < lim) {
        uint8_t c = data[pos];
        if (c == 0u || c == ' ' || (c >= 0x09 && c <= 0x0D) ||
            c == '!' || c == '"' || c == '#' || c == '(' || c == ')' ||
            c == ',' || c == ';' || c == '<' || c == '=' || c == '>' ||
            c == '{' || c == '}') {
            break;
        }
        if (reject_non_ascii && (c < 0x20u || c >= 0x7Fu)) break;
        ++pos;
    }
    return pos;
}

} // namespace eu4_parser_simd

namespace eu4_var_simd {

bool HasVarSimdAvx2() {
    return eu4_cpu::HasFullAvx2();
}

bool ScanU16ArrayScalar(const uint16_t* beg, const uint16_t* end, uint16_t needle) {
    if (!beg || beg >= end) return false;
    for (const uint16_t* p = beg; p < end; ++p) {
        if (*p == needle) return true;
    }
    return false;
}

bool BitsetHasAll256Scalar(const uint64_t state4[4], const uint64_t req4[4]) {
    uint64_t missing =
        (req4[0] & ~state4[0]) |
        (req4[1] & ~state4[1]) |
        (req4[2] & ~state4[2]) |
        (req4[3] & ~state4[3]);
    return missing == 0ULL;
}

} // namespace eu4_var_simd
