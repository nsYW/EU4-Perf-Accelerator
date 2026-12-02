#pragma once
#include <cstdint>
#include <cstddef>

namespace eu4_parser_simd {

enum class SimdLevel : uint8_t {
    Scalar = 0,
    Ssse3  = 1,
    Avx2   = 2,
};

// Runtime CPUID + XGETBV detection (OSXSAVE + AVX2 + BMI1).
SimdLevel DetectSimdLevel();

// Page-safe AVX2 kernels (compiled in parser_simd_avx2.cpp with /arch:AVX2).
// Never read past data + total (strict pos + 32 <= total guard).

// Advances pos over ASCII whitespace (0x09..0x0D, 0x20) and accumulates '\n' count into out_newlines.
int32_t SkipWhitespaceAvx2(const uint8_t* data, int32_t pos, int32_t total, int32_t& out_newlines);

// Stops at '"', '\\', '\n', '\0' (and also <0x20 or >=0x7F when reject_non_ascii is true).
int32_t ScanQuotedAvx2(const uint8_t* data, int32_t pos, int32_t lim, bool reject_non_ascii);

// Stops at ASCII whitespace (0x09..0x0D, 0x20), 12 EU4 stops (! " # ( ) , ; < = > { }), or '\0'
// (and also <0x20 or >=0x7F when reject_non_ascii is true).
int32_t ScanIdentAvx2(const uint8_t* data, int32_t pos, int32_t lim, bool reject_non_ascii);

// Finds first '\n' starting at pos up to total using 32B AVX2 chunks.
int32_t FindNewlineAvx2(const uint8_t* data, int32_t pos, int32_t total);

// Bit-exact CRLF -> LF normalizer matching EU4 CalcChecksum (0x171E3A2..0x171E3CF):
size_t NormalizeCrLfAvx2(const uint8_t* src, size_t len, uint8_t* dst, bool& carry_cr);
size_t NormalizeCrLfScalar(const uint8_t* src, size_t len, uint8_t* dst, bool& carry_cr);

int32_t SkipWhitespaceScalar(const uint8_t* data, int32_t pos, int32_t total, int32_t& out_newlines);
int32_t ScanQuotedScalar(const uint8_t* data, int32_t pos, int32_t lim, bool reject_non_ascii);
int32_t ScanIdentScalar(const uint8_t* data, int32_t pos, int32_t lim, bool reject_non_ascii);

} // namespace eu4_parser_simd
