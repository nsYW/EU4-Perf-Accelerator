#include "parser_simd_avx2.h"
#include <immintrin.h>
#include <intrin.h>

// Compiled with /arch:AVX2. ONLY call these functions after eu4_cpu::HasFullAvx2()
// (which verifies OSXSAVE + XCR0(XMM|YMM) + AVX + AVX2 + BMI1 + BMI2 + POPCNT).
// CPUID detection and all scalar fallbacks live in core/cpu_features.cpp (baseline x64).

namespace eu4_parser_simd {

int32_t SkipWhitespaceAvx2(const uint8_t* data, int32_t pos, int32_t total, int32_t& out_newlines) {
    const __m256i v_sp   = _mm256_set1_epi8(' ');
    const __m256i v_nl   = _mm256_set1_epi8('\n');
    const __m256i v_09   = _mm256_set1_epi8(0x09);
    const __m256i v_04   = _mm256_set1_epi8(0x04);
    const __m256i v_zero = _mm256_setzero_si256();

    int32_t nl_cnt = 0;
    while (pos + 32 <= total) {
        __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(data + pos));
        __m256i is_sp   = _mm256_cmpeq_epi8(v, v_sp);
        __m256i sub9    = _mm256_sub_epi8(v, v_09);
        __m256i is_ctrl = _mm256_cmpeq_epi8(_mm256_subs_epu8(sub9, v_04), v_zero);
        __m256i is_ws   = _mm256_or_si256(is_sp, is_ctrl);

        uint32_t ws_mask = static_cast<uint32_t>(_mm256_movemask_epi8(is_ws));
        uint32_t nl_mask = static_cast<uint32_t>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(v, v_nl)));

        if (ws_mask == 0xFFFFFFFFu) {
            nl_cnt += static_cast<int32_t>(__popcnt(nl_mask));
            pos += 32;
        } else {
            unsigned long idx = 0;
            _BitScanForward(&idx, ~ws_mask);
            uint32_t before_mask = (idx == 0) ? 0u : ((1u << idx) - 1u);
            nl_cnt += static_cast<int32_t>(__popcnt(nl_mask & before_mask));
            pos += static_cast<int32_t>(idx);
            out_newlines += nl_cnt;
            return pos;
        }
    }
    out_newlines += nl_cnt;
    return pos;
}

int32_t ScanQuotedAvx2(const uint8_t* data, int32_t pos, int32_t lim, bool reject_non_ascii) {
    const __m256i v_qt  = _mm256_set1_epi8('"');
    const __m256i v_bs  = _mm256_set1_epi8('\\');
    const __m256i v_nl  = _mm256_set1_epi8('\n');
    const __m256i v_nul = _mm256_setzero_si256();
    const __m256i v_20  = _mm256_set1_epi8(0x20);
    const __m256i v_7f  = _mm256_set1_epi8(0x7F);

    while (pos + 32 <= lim) {
        __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(data + pos));
        __m256i stop = _mm256_or_si256(
            _mm256_or_si256(_mm256_cmpeq_epi8(v, v_qt), _mm256_cmpeq_epi8(v, v_bs)),
            _mm256_or_si256(_mm256_cmpeq_epi8(v, v_nl), _mm256_cmpeq_epi8(v, v_nul)));
        if (reject_non_ascii) {
            // Signed v < 0x20 matches BOTH 0x00..0x1F and 0x80..0xFF!
            __m256i bad = _mm256_or_si256(_mm256_cmpgt_epi8(v_20, v), _mm256_cmpeq_epi8(v, v_7f));
            stop = _mm256_or_si256(stop, bad);
        }
        uint32_t mask = static_cast<uint32_t>(_mm256_movemask_epi8(stop));
        if (mask != 0u) {
            unsigned long idx = 0;
            _BitScanForward(&idx, mask);
            return pos + static_cast<int32_t>(idx);
        }
        pos += 32;
    }
    return pos;
}

int32_t ScanIdentAvx2(const uint8_t* data, int32_t pos, int32_t lim, bool reject_non_ascii) {
    const __m256i hi_lut = _mm256_setr_epi8(
        0x01, 0x00, 0x02, 0x04, 0x00, 0x00, 0x00, 0x08,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x01, 0x00, 0x02, 0x04, 0x00, 0x00, 0x00, 0x08,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
    const __m256i lo_lut = _mm256_setr_epi8(
        0x03, 0x02, 0x02, 0x02, 0x00, 0x00, 0x00, 0x00,
        0x02, 0x03, 0x01, 0x0D, 0x07, 0x0D, 0x04, 0x00,
        0x03, 0x02, 0x02, 0x02, 0x00, 0x00, 0x00, 0x00,
        0x02, 0x03, 0x01, 0x0D, 0x07, 0x0D, 0x04, 0x00);
    const __m256i v_0f   = _mm256_set1_epi8(0x0F);
    const __m256i v_zero = _mm256_setzero_si256();
    const __m256i v_20   = _mm256_set1_epi8(0x20);
    const __m256i v_7f   = _mm256_set1_epi8(0x7F);

    while (pos + 32 <= lim) {
        __m256i v  = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(data + pos));
        __m256i lo = _mm256_and_si256(v, v_0f);
        __m256i hi = _mm256_and_si256(_mm256_srli_epi16(v, 4), v_0f);
        __m256i cls = _mm256_and_si256(_mm256_shuffle_epi8(hi_lut, hi),
                                       _mm256_shuffle_epi8(lo_lut, lo));
        __m256i is_stop = _mm256_cmpeq_epi8(cls, v_zero);
        uint32_t mask = ~static_cast<uint32_t>(_mm256_movemask_epi8(is_stop));
        if (reject_non_ascii) {
            __m256i bad = _mm256_or_si256(_mm256_cmpgt_epi8(v_20, v), _mm256_cmpeq_epi8(v, v_7f));
            mask |= static_cast<uint32_t>(_mm256_movemask_epi8(bad));
        }
        if (mask != 0u) {
            unsigned long idx = 0;
            _BitScanForward(&idx, mask);
            return pos + static_cast<int32_t>(idx);
        }
        pos += 32;
    }
    return pos;
}

int32_t FindNewlineAvx2(const uint8_t* data, int32_t pos, int32_t total) {
    const __m256i v_nl = _mm256_set1_epi8('\n');
    while (pos + 32 <= total) {
        __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(data + pos));
        uint32_t mask = static_cast<uint32_t>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(v, v_nl)));
        if (mask != 0u) {
            unsigned long idx = 0;
            _BitScanForward(&idx, mask);
            return pos + static_cast<int32_t>(idx);
        }
        pos += 32;
    }
    while (pos < total) {
        if (data[pos] == '\n') return pos;
        ++pos;
    }
    return -1;
}

size_t NormalizeCrLfAvx2(const uint8_t* src, size_t len, uint8_t* dst, bool& carry_cr) {
    const __m256i v_cr = _mm256_set1_epi8('\r');
    size_t i = 0;

    if (!carry_cr) {
        size_t p = 0;
        bool has_cr = false;
        while (p + 32 <= len) {
            __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(src + p));
            if (_mm256_movemask_epi8(_mm256_cmpeq_epi8(v, v_cr)) != 0) {
                has_cr = true;
                break;
            }
            p += 32;
        }
        if (!has_cr) {
            while (p < len) {
                if (src[p] == '\r') { has_cr = true; break; }
                ++p;
            }
        }
        if (!has_cr) {
            return static_cast<size_t>(-1);
        }
        if (p > 0) {
            __movsb(dst, src, p);
        }
        i = p;
    }

    size_t out = i;
    bool prev_cr = carry_cr;
    while (i < len) {
        if (!prev_cr) {
            size_t run_start = i;
            while (i + 32 <= len) {
                __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(src + i));
                uint32_t mask = static_cast<uint32_t>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(v, v_cr)));
                if (mask != 0u) {
                    unsigned long idx = 0;
                    _BitScanForward(&idx, mask);
                    i += static_cast<size_t>(idx);
                    break;
                }
                i += 32;
            }
            if (i > run_start) {
                size_t run_len = i - run_start;
                __movsb(dst + out, src + run_start, run_len);
                out += run_len;
            }
            if (i >= len) break;
        }

        uint8_t c = src[i++];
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

} // namespace eu4_parser_simd
