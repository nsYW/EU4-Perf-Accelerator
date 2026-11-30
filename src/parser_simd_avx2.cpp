#include "parser_simd_avx2.h"
#include <immintrin.h>
#include <intrin.h>

namespace eu4_parser_simd {

SimdLevel DetectSimdLevel() {
    int regs[4]{};
    __cpuidex(regs, 0, 0);
    int max_leaf = regs[0];
    if (max_leaf < 1) return SimdLevel::Scalar;

    __cpuidex(regs, 1, 0);
    bool has_ssse3   = (regs[2] & (1 << 9)) != 0;
    bool has_popcnt  = (regs[2] & (1 << 23)) != 0;
    bool has_osxsave = (regs[2] & (1 << 27)) != 0;
    bool has_avx     = (regs[2] & (1 << 28)) != 0;

    if (max_leaf >= 7 && has_osxsave && has_avx && has_popcnt) {
        uint64_t xcr0 = _xgetbv(0);
        if ((xcr0 & 0x6ULL) == 0x6ULL) {
            __cpuidex(regs, 7, 0);
            bool has_bmi1 = (regs[1] & (1 << 3)) != 0;
            bool has_avx2 = (regs[1] & (1 << 5)) != 0;
            if (has_avx2 && has_bmi1) {
                return SimdLevel::Avx2;
            }
        }
    }
    if (has_ssse3) return SimdLevel::Ssse3;
    return SimdLevel::Scalar;
}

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
    // 2-nibble VPSHUFB exact structural classification for all 19 stop/ws/nul bytes:
    //   hi=0 (0x01): 0x00, 0x09..0x0D
    //   hi=2 (0x02): 0x20 ' ', 0x21 '!', 0x22 '"', 0x23 '#', 0x28 '(', 0x29 ')', 0x2C ','
    //   hi=3 (0x04): 0x3B ';', 0x3C '<', 0x3D '=', 0x3E '>'
    //   hi=7 (0x08): 0x7B '{', 0x7D '}'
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
        __m256i is_stop = _mm256_cmpeq_epi8(cls, v_zero); // 0xFF where NOT stop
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
