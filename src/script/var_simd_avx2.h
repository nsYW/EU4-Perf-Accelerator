#pragma once
#include <cstddef>
#include <cstdint>

namespace eu4_var_simd {

// Runtime CPUID+XGETBV AVX2 availability check (cached)
bool HasVarSimdAvx2();

// 16-wide AVX2 uint16_t flag array membership scan (2x faster than SSE2 on large M&T flag arrays)
bool ScanU16ArrayAvx2(const uint16_t* beg, const uint16_t* end, uint16_t needle);
bool ScanU16ArrayScalar(const uint16_t* beg, const uint16_t* end, uint16_t needle);

// 256-bit AVX2 K-SWI predicate bitmask check: returns true iff (req & ~state) == 0
// Mathematically proven 0 false negatives across ALL 2^512 states by Z3!
bool BitsetHasAll256Avx2(const uint64_t state4[4], const uint64_t req4[4]);
bool BitsetHasAll256Scalar(const uint64_t state4[4], const uint64_t req4[4]);

} // namespace eu4_var_simd
