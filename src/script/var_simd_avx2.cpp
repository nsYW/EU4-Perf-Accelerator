#include "var_simd_avx2.h"
#include <immintrin.h>

// Compiled with /arch:AVX2. ONLY call these functions after eu4_cpu::HasFullAvx2()
// (which verifies OSXSAVE + XCR0(XMM|YMM) + AVX + AVX2 + BMI1 + BMI2 + POPCNT).
// CPUID detection and all scalar fallbacks live in core/cpu_features.cpp (baseline x64).

namespace eu4_var_simd {

bool ScanU16ArrayAvx2(const uint16_t* beg, const uint16_t* end, uint16_t needle) {
    if (!beg || beg >= end) return false;
    ptrdiff_t n = end - beg;
    const uint16_t* p = beg;

    if (n >= 16) {
        const __m256i v_needle = _mm256_set1_epi16(static_cast<short>(needle));
        const uint16_t* vec_end = beg + (n & ~ptrdiff_t(15));
        for (; p < vec_end; p += 16) {
            __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p));
            if (_mm256_movemask_epi8(_mm256_cmpeq_epi16(v, v_needle)) != 0) {
                return true;
            }
        }
    }
    if (end - p >= 8) {
        const __m128i v_needle128 = _mm_set1_epi16(static_cast<short>(needle));
        __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
        if (_mm_movemask_epi8(_mm_cmpeq_epi16(v, v_needle128)) != 0) {
            return true;
        }
        p += 8;
    }
    for (; p < end; ++p) {
        if (*p == needle) return true;
    }
    return false;
}

bool BitsetHasAll256Avx2(const uint64_t state4[4], const uint64_t req4[4]) {
    __m256i st  = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(state4));
    __m256i req = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(req4));
    __m256i missing = _mm256_andnot_si256(st, req);
    return _mm256_testz_si256(missing, missing) != 0;
}

} // namespace eu4_var_simd
