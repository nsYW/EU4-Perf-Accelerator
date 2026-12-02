#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "sig_engine.h"
#include <algorithm>
#include <cstring>
#include <cwchar>

namespace sig_engine {

namespace {

// Isolated POD SEH helper — no C++ objects with destructors allowed in SEH functions.
bool SafeCopyBytes(uintptr_t src, void* dst, size_t len) {
    if (!src || !dst || len == 0) return false;
    __try {
        std::memcpy(dst, reinterpret_cast<const void*>(src), len);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeProbeHeaders(uintptr_t base,
                      uint64_t& out_image_base,
                      uint32_t& out_size_of_image,
                      uint32_t& out_timestamp,
                      uint32_t& out_checksum,
                      uint32_t& out_import_rva,
                      uint32_t& out_import_sz,
                      uint32_t& out_sec_offset,
                      uint16_t& out_num_secs) {
    __try {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        if (dos->e_lfanew < 0 || dos->e_lfanew > 0x10000) return false;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + static_cast<size_t>(dos->e_lfanew));
        if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
        if (nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) return false;
        if (nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return false;

        out_image_base    = nt->OptionalHeader.ImageBase;
        out_size_of_image = nt->OptionalHeader.SizeOfImage;
        out_timestamp     = nt->FileHeader.TimeDateStamp;
        out_checksum      = nt->OptionalHeader.CheckSum;
        out_num_secs      = nt->FileHeader.NumberOfSections;
        out_sec_offset    = static_cast<uint32_t>(
            static_cast<size_t>(dos->e_lfanew) +
            offsetof(IMAGE_NT_HEADERS64, OptionalHeader) +
            nt->FileHeader.SizeOfOptionalHeader);

        if (nt->OptionalHeader.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_IMPORT) {
            const auto& imp = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
            out_import_rva = imp.VirtualAddress;
            out_import_sz  = imp.Size;
        }
        return out_size_of_image >= 0x1000 && out_num_secs > 0 && out_num_secs <= 128;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool MatchAobAt(const uint8_t* buf, const uint8_t* pat, const uint8_t* msk, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        if (msk[i] && buf[i] != pat[i]) return false;
    }
    return true;
}

inline uint8_t X64ByteCommonness(uint8_t b) {
    switch (b) {
        case 0x00: return 100;
        case 0x48: return 95;
        case 0xFF: case 0xCC: case 0x8B: case 0x89: case 0x24: return 85;
        case 0x4C: case 0x49: case 0x41: case 0x44: case 0x40: case 0x83: case 0x8D: return 75;
        case 0x0F: case 0xE8: case 0xE9: case 0x74: case 0x75: case 0x85: case 0xC3:
        case 0x90: case 0x01: case 0x08: case 0x10: case 0x18: case 0x20: case 0x57:
        case 0x56: case 0x53: case 0x55: case 0x33: case 0xC0: case 0xC1: case 0xC9: return 60;
        default: return 10;
    }
}

void PickRareProbeOffsets(const uint8_t* pat, const uint8_t* msk, size_t len,
                          size_t& out_rare1, size_t& out_rare2) {
    out_rare1 = 0;
    out_rare2 = 0;
    uint8_t best1 = 255, best2 = 255;
    for (size_t i = 0; i < len; ++i) {
        if (!msk[i]) continue;
        const uint8_t sc = X64ByteCommonness(pat[i]);
        if (sc < best1) {
            best2 = best1; out_rare2 = out_rare1;
            best1 = sc;    out_rare1 = i;
        } else if (sc < best2) {
            best2 = sc;    out_rare2 = i;
        }
    }
    if (best2 == 255) out_rare2 = out_rare1;
}

template <typename OnHitFn>
void ScanTextLinear(const PeView& pe, const AobPattern& p, OnHitFn&& on_hit) {
    const uint8_t* t_ptr = pe.text.ptr;
    const uint32_t t_va  = pe.text.va;
    const uint32_t t_len = pe.text.SpanSize();
    if (p.len == 0 || p.anchor_len == 0 || p.len > t_len) return;

    size_t r1 = 0, r2 = 0;
    PickRareProbeOffsets(p.bytes, p.mask, p.len, r1, r2);
    const uint8_t b1 = p.bytes[r1];
    const uint8_t b2 = p.bytes[r2];
    const uint8_t* cur = t_ptr + r1;
    const uint8_t* end = t_ptr + (t_len - p.len + r1 + 1);

    while (cur < end) {
        const auto* hit = static_cast<const uint8_t*>(
            std::memchr(cur, b1, static_cast<size_t>(end - cur)));
        if (!hit) break;
        const uint8_t* cand = hit - r1;
        if (cand[r2] == b2 && MatchAobAt(cand, p.bytes, p.mask, p.len)) {
            if (!on_hit(t_va + static_cast<uint32_t>(cand - t_ptr))) break;
        }
        cur = hit + 1;
    }
}

inline void RecordHit(AobHitList& h, uint32_t rva) {
    if (h.hit_count == 0) {
        h.first_rva = rva;
        h.hit_count = 1;
    } else if (h.hit_count == 1) {
        if (h.first_rva == rva) return;
        h.second_rva = rva;
        h.hit_count = 2;
    } else {
        ++h.hit_count;
    }
}

void BuildCacheFilePath(const wchar_t* cache_dir,
                        uint32_t pe_timestamp,
                        uint32_t pe_size_of_image,
                        wchar_t* out_path,
                        size_t out_chars) {
    const size_t dir_len = std::wcslen(cache_dir);
    const wchar_t* sep = (dir_len > 0 && (cache_dir[dir_len - 1] == L'\\' || cache_dir[dir_len - 1] == L'/'))
                             ? L""
                             : L"\\";
    _snwprintf_s(out_path, out_chars, _TRUNCATE, L"%s%seu4_sigs_%08X_%08X.cache",
                 cache_dir, sep, pe_timestamp, pe_size_of_image);
}

#pragma pack(push, 1)
struct CacheHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t crc32; // Covers all header fields from pe_timestamp onward + entire payload
    uint32_t pe_timestamp;
    uint32_t pe_size_of_image;
    uint32_t pe_checksum;
    uint64_t table_hash;
    uint32_t rva_count;
    uint32_t off_count;
    uint8_t  gov_bytes[5];
    uint8_t  reserved[3];
};
#pragma pack(pop)

} // namespace

void ComputeBestAnchor(const uint8_t* mask, size_t len, uint8_t& out_off, uint8_t& out_len) {
    size_t best_off = 0, best_len = 0;
    size_t cur_off = 0, cur_len = 0;
    for (size_t i = 0; i < len; ++i) {
        if (mask[i] != 0) {
            if (cur_len == 0) cur_off = i;
            ++cur_len;
            if (cur_len > best_len) {
                best_off = cur_off;
                best_len = cur_len;
            }
        } else {
            cur_len = 0;
        }
    }
    out_off = static_cast<uint8_t>(best_off < 255 ? best_off : 255);
    out_len = static_cast<uint8_t>(best_len < 255 ? best_len : 255);
}

uint64_t Fnv1a64(const void* data, size_t len, uint64_t seed) {
    const auto* p = static_cast<const uint8_t*>(data);
    uint64_t h = seed;
    for (size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

uint32_t Crc32(const void* data, size_t len, uint32_t seed) {
    static uint32_t s_tbl[256];
    static bool s_init = false;
    if (!s_init) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            s_tbl[i] = c;
        }
        s_init = true;
    }
    const auto* p = static_cast<const uint8_t*>(data);
    uint32_t c = ~seed;
    for (size_t i = 0; i < len; ++i) {
        c = s_tbl[(c ^ p[i]) & 0xFFu] ^ (c >> 8);
    }
    return ~c;
}

bool PeView::InitFromMappedImage(uintptr_t module_base, bool is_live_relocated) {
    *this = PeView{};
    if (!module_base) return false;

    uint32_t sec_offset = 0;
    uint16_t num_secs = 0;
    if (!SafeProbeHeaders(module_base, image_base, size_of_image, timestamp, checksum,
                          import_dir_rva, import_dir_sz, sec_offset, num_secs)) {
        return false;
    }

    base = module_base;
    ptr_base = is_live_relocated ? static_cast<uint64_t>(module_base) : image_base;

    std::vector<IMAGE_SECTION_HEADER> secs(num_secs);
    if (!SafeCopyBytes(module_base + sec_offset, secs.data(), num_secs * sizeof(IMAGE_SECTION_HEADER))) {
        return false;
    }

    for (const auto& s : secs) {
        char nm[9] = {};
        std::memcpy(nm, s.Name, 8);
        PeSection ps{};
        ps.va = s.VirtualAddress;
        ps.vsize = s.Misc.VirtualSize;
        ps.raw_size = s.SizeOfRawData;
        if (ps.va == 0 || ps.va >= size_of_image) continue;
        uint32_t max_span = size_of_image - ps.va;
        if (ps.vsize > max_span) ps.vsize = max_span;
        if (ps.raw_size > max_span) ps.raw_size = max_span;
        ps.ptr = reinterpret_cast<const uint8_t*>(base + ps.va);

        if (std::strcmp(nm, ".text") == 0) text = ps;
        else if (std::strcmp(nm, ".rdata") == 0) rdata = ps;
        else if (std::strcmp(nm, ".data") == 0) data = ps;
        else if (std::strcmp(nm, ".pdata") == 0) pdata = ps;
    }

    if (!text.ptr || !rdata.ptr || !data.ptr || !pdata.ptr) return false;

    // Parse .pdata RUNTIME_FUNCTION table (12 bytes per entry)
    const uint32_t pspan = pdata.SpanSize();
    const size_t max_entries = pspan / 12u;
    pdata_fns.reserve(max_entries);
    for (size_t i = 0; i < max_entries; ++i) {
        uint32_t b = 0, e = 0;
        std::memcpy(&b, pdata.ptr + i * 12u, 4);
        std::memcpy(&e, pdata.ptr + i * 12u + 4, 4);
        if (b == 0 && e == 0) break;
        if (e > b && text.ContainsRva(b, 1)) {
            pdata_fns.push_back({b, e});
        }
    }
    if (pdata_fns.empty()) return false;

    // Ensure sorted by begin_rva (PE spec mandates sorted .pdata, verify cheaply)
    bool sorted = true;
    for (size_t i = 1; i < pdata_fns.size(); ++i) {
        if (pdata_fns[i].begin_rva < pdata_fns[i - 1].begin_rva) {
            sorted = false;
            break;
        }
    }
    if (!sorted) {
        std::sort(pdata_fns.begin(), pdata_fns.end(), [](const RuntimeFn& a, const RuntimeFn& b) {
            return a.begin_rva < b.begin_rva;
        });
    }

    valid = true;
    return true;
}

bool PeView::LookupFunction(uint32_t rva, uint32_t& out_begin, uint32_t& out_end) const {
    if (pdata_fns.empty()) return false;
    auto it = std::upper_bound(
        pdata_fns.begin(), pdata_fns.end(), rva,
        [](uint32_t val, const RuntimeFn& fn) { return val < fn.begin_rva; });
    if (it == pdata_fns.begin()) return false;
    --it;
    if (rva >= it->begin_rva && rva < it->end_rva) {
        out_begin = it->begin_rva;
        out_end = it->end_rva;
        return true;
    }
    return false;
}

const uint8_t* PeView::RvaToPtr(uint32_t rva, size_t min_bytes) const {
    if (!valid || min_bytes == 0) return nullptr;
    if (static_cast<uint64_t>(rva) + min_bytes > size_of_image) return nullptr;
    return reinterpret_cast<const uint8_t*>(base + rva);
}

bool PeView::ReadU32(uint32_t rva, uint32_t& out) const {
    const uint8_t* p = RvaToPtr(rva, 4);
    if (!p) return false;
    std::memcpy(&out, p, 4);
    return true;
}

bool PeView::ReadU64(uint32_t rva, uint64_t& out) const {
    const uint8_t* p = RvaToPtr(rva, 8);
    if (!p) return false;
    std::memcpy(&out, p, 8);
    return true;
}

bool PeView::ReadPtrRva(uint32_t rva, uint32_t& out_target_rva) const {
    uint64_t q = 0;
    if (!ReadU64(rva, q)) return false;
    if (q < ptr_base) return false;
    const uint64_t rel = q - ptr_base;
    if (rel >= size_of_image) return false;
    out_target_rva = static_cast<uint32_t>(rel);
    return true;
}

uint32_t PeView::ResolveIatSlot(const char* dll_name_ci, const char* func_name) const {
    if (!valid || !dll_name_ci || !func_name || import_dir_rva == 0) return 0;
    uint32_t desc_rva = import_dir_rva;
    for (size_t guard = 0; guard < 1024; ++guard, desc_rva += sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
        const auto* desc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(
            RvaToPtr(desc_rva, sizeof(IMAGE_IMPORT_DESCRIPTOR)));
        if (!desc) break;
        if (desc->Name == 0 && desc->FirstThunk == 0) break;
        const char* dll = reinterpret_cast<const char*>(RvaToPtr(desc->Name, 1));
        if (!dll) continue;
        if (_stricmp(dll, dll_name_ci) != 0) continue;

        const uint32_t ilt_rva = (desc->OriginalFirstThunk != 0) ? desc->OriginalFirstThunk : desc->FirstThunk;
        const uint32_t iat_rva = desc->FirstThunk;
        if (ilt_rva == 0 || iat_rva == 0) continue;

        for (uint32_t idx = 0; idx < 16384; ++idx) {
            uint64_t thunk = 0;
            if (!ReadU64(ilt_rva + idx * 8u, thunk) || thunk == 0) break;
            if ((thunk & IMAGE_ORDINAL_FLAG64) != 0) continue;
            const uint32_t ibn_rva = static_cast<uint32_t>(thunk & 0x7FFFFFFFULL);
            const char* imp_name = reinterpret_cast<const char*>(RvaToPtr(ibn_rva + 2u, 1));
            if (imp_name && std::strcmp(imp_name, func_name) == 0) {
                return iat_rva + idx * 8u;
            }
        }
    }
    return 0;
}

uint32_t PeView::FindUniqueStringRdata(const char* str, size_t len_with_nul) const {
    if (!valid || !str || len_with_nul == 0 || !rdata.ptr) return 0;
    const uint32_t span = rdata.SpanSize();
    if (len_with_nul > span) return 0;

    const uint8_t first = static_cast<uint8_t>(str[0]);
    const uint8_t* p = rdata.ptr;
    const uint8_t* end = rdata.ptr + (span - len_with_nul + 1);
    uint32_t found_rva = 0;

    while (p < end) {
        const auto* hit = static_cast<const uint8_t*>(
            std::memchr(p, first, static_cast<size_t>(end - p)));
        if (!hit) break;
        if (std::memcmp(hit, str, len_with_nul) == 0) {
            if (found_rva != 0) return 0; // Ambiguous (> 1 occurrence)
            found_rva = rdata.va + static_cast<uint32_t>(hit - rdata.ptr);
        }
        p = hit + 1;
    }
    return found_rva;
}

void MultiAobScanner::Clear() { patterns_.clear(); }
void MultiAobScanner::Reserve(size_t n) { patterns_.reserve(n); }

void MultiAobScanner::AddPattern(uint32_t id, const uint8_t* bytes, const uint8_t* mask, uint16_t len) {
    AobPattern p{};
    p.id = id;
    p.bytes = bytes;
    p.mask = mask;
    p.len = len;
    ComputeBestAnchor(mask, len, p.anchor_off, p.anchor_len);
    patterns_.push_back(p);
}

size_t MultiAobScanner::ScanEntryPatterns(const PeView& pe, std::vector<AobHitList>& out_hits) const {
    out_hits.clear();
    out_hits.resize(patterns_.size());
    for (size_t i = 0; i < patterns_.size(); ++i) {
        out_hits[i].id = patterns_[i].id;
    }
    if (!pe.valid || patterns_.empty()) return 0;

    // Flat linked-list 65536-bucket table by first 2 bytes (zero heap allocations per bucket!)
    static constexpr uint32_t kNil = 0xFFFFFFFFu;
    std::vector<uint32_t> head(65536, kNil);
    std::vector<uint32_t> next(patterns_.size(), kNil);
    std::vector<uint32_t> fallback_idx;

    for (uint32_t i = 0; i < static_cast<uint32_t>(patterns_.size()); ++i) {
        const auto& p = patterns_[i];
        if (p.len >= 2 && p.mask[0] != 0 && p.mask[1] != 0) {
            const uint16_t key = static_cast<uint16_t>(p.bytes[0] | (static_cast<uint16_t>(p.bytes[1]) << 8));
            next[i] = head[key];
            head[key] = i;
        } else {
            fallback_idx.push_back(i);
        }
    }

    const uint8_t* t_ptr = pe.text.ptr;
    const uint32_t t_va  = pe.text.va;
    const uint32_t t_len = pe.text.SpanSize();

    // Pass 1: Single scan over all .pdata function entrypoints (~100K entries -> ~2-4ms!)
    for (const auto& fn : pe.pdata_fns) {
        if (fn.begin_rva < t_va) continue;
        const uint32_t off = fn.begin_rva - t_va;
        if (off + 2u > t_len) continue;

        const uint16_t key = static_cast<uint16_t>(t_ptr[off] | (static_cast<uint16_t>(t_ptr[off + 1]) << 8));
        for (uint32_t idx = head[key]; idx != kNil; idx = next[idx]) {
            const auto& p = patterns_[idx];
            if (off + p.len <= t_len && MatchAobAt(t_ptr + off, p.bytes, p.mask, p.len)) {
                RecordHit(out_hits[idx], fn.begin_rva);
            }
        }
        for (uint32_t idx : fallback_idx) {
            const auto& p = patterns_[idx];
            if (off + p.len <= t_len && MatchAobAt(t_ptr + off, p.bytes, p.mask, p.len)) {
                RecordHit(out_hits[idx], fn.begin_rva);
            }
        }
    }

    // Pass 2: Linear .text fallback ONLY for patterns that got 0 hits (leaf functions with no .pdata entry)
    size_t leaf_count = 0;
    for (size_t i = 0; i < patterns_.size(); ++i) {
        if (out_hits[i].hit_count != 0) continue;
        ++leaf_count;
        ScanTextLinear(pe, patterns_[i], [&](uint32_t rva) {
            RecordHit(out_hits[i], rva);
            return out_hits[i].hit_count <= 1;
        });
    }
    return leaf_count;
}

void MultiAobScanner::ScanBodyPatterns(const PeView& pe, std::vector<AobHitList>& out_hits) const {
    out_hits.clear();
    out_hits.resize(patterns_.size());
    for (size_t i = 0; i < patterns_.size(); ++i) {
        out_hits[i].id = patterns_[i].id;
    }
    if (!pe.valid || patterns_.empty()) return;

    for (size_t i = 0; i < patterns_.size(); ++i) {
        ScanTextLinear(pe, patterns_[i], [&](uint32_t hit_rva) {
            uint32_t fn_beg = 0, fn_end = 0;
            if (pe.LookupFunction(hit_rva, fn_beg, fn_end)) {
                RecordHit(out_hits[i], fn_beg);
                return out_hits[i].hit_count <= 1;
            }
            return true;
        });
    }
}

size_t ScanScopedAob(const PeView& pe,
                     uint32_t fn_begin,
                     uint32_t fn_end,
                     const uint8_t* pat,
                     const uint8_t* mask,
                     size_t pat_len,
                     uint32_t* out_hits,
                     size_t max_hits) {
    if (!pe.valid || !pat || !mask || pat_len == 0 || fn_end <= fn_begin) return 0;
    if (!pe.text.ContainsRva(fn_begin, fn_end - fn_begin)) return 0;
    if (fn_end - fn_begin < pat_len) return 0;

    uint8_t aoff = 0, alen = 0;
    ComputeBestAnchor(mask, pat_len, aoff, alen);
    if (alen == 0) return 0;

    const uint8_t* t_ptr = pe.text.ptr;
    const uint32_t t_va  = pe.text.va;
    const uint8_t* lo    = t_ptr + (fn_begin - t_va);
    const uint8_t* hi    = t_ptr + (fn_end - t_va);

    const uint8_t* anc = pat + aoff;
    const uint8_t  a0  = anc[0];
    const uint8_t* cur = lo + aoff;
    const uint8_t* end = hi - pat_len + aoff + 1;

    size_t count = 0;
    while (cur < end) {
        const auto* hit = static_cast<const uint8_t*>(
            std::memchr(cur, a0, static_cast<size_t>(end - cur)));
        if (!hit) break;
        if (alen == 1 || std::memcmp(hit, anc, alen) == 0) {
            const uint8_t* cand = hit - aoff;
            if (MatchAobAt(cand, pat, mask, pat_len)) {
                if (count < max_hits && out_hits) {
                    out_hits[count] = t_va + static_cast<uint32_t>(cand - t_ptr);
                }
                ++count;
                if (count > max_hits) break;
            }
        }
        cur = hit + 1;
    }
    return count;
}

void ReversePtrScanner::BatchFindQwords(const PeView& pe,
                                        const PeSection& sec,
                                        const uint64_t* needles,
                                        size_t needle_count,
                                        std::vector<std::vector<uint32_t>>& out_hits) {
    out_hits.clear();
    out_hits.resize(needle_count);
    if (!pe.valid || !sec.ptr || sec.SpanSize() < 8 || !needles || needle_count == 0) return;

    size_t cap = 64;
    while (cap < needle_count * 4) cap <<= 1;
    const size_t mask = cap - 1;

    struct Slot {
        uint64_t key;
        uint32_t head_idx;
    };
    static constexpr uint32_t kEmpty = 0xFFFFFFFFu;
    std::vector<Slot> tbl(cap, {0, kEmpty});
    std::vector<uint32_t> dup_next(needle_count, kEmpty);

    auto hash64 = [](uint64_t x) -> size_t {
        x ^= x >> 33;
        x *= 0xff51afd7ed558ccdULL;
        x ^= x >> 33;
        return static_cast<size_t>(x);
    };

    uint64_t min_needle = ~0ULL;
    uint64_t max_needle = 0ULL;
    for (uint32_t i = 0; i < static_cast<uint32_t>(needle_count); ++i) {
        const uint64_t k = needles[i];
        if (k == 0) continue;
        if (k < min_needle) min_needle = k;
        if (k > max_needle) max_needle = k;
        size_t pos = hash64(k) & mask;
        while (tbl[pos].head_idx != kEmpty && tbl[pos].key != k) {
            pos = (pos + 1) & mask;
        }
        if (tbl[pos].head_idx == kEmpty) {
            tbl[pos].key = k;
            tbl[pos].head_idx = i;
        } else {
            dup_next[i] = tbl[pos].head_idx;
            tbl[pos].head_idx = i;
        }
    }
    if (min_needle > max_needle) return;

    const size_t qcount = sec.SpanSize() / 8u;
    const auto* qptr = reinterpret_cast<const uint64_t*>(sec.ptr);

    for (size_t i = 0; i < qcount; ++i) {
        const uint64_t v = qptr[i];
        if (v < min_needle || v > max_needle) continue;
        size_t pos = hash64(v) & mask;
        while (tbl[pos].head_idx != kEmpty) {
            if (tbl[pos].key == v) {
                const uint32_t rva = sec.va + static_cast<uint32_t>(i * 8u);
                for (uint32_t idx = tbl[pos].head_idx; idx != kEmpty; idx = dup_next[idx]) {
                    if (out_hits[idx].size() < 16) out_hits[idx].push_back(rva);
                }
                break;
            }
            pos = (pos + 1) & mask;
        }
    }
}

bool RttiIndex::Build(const PeView& pe) {
    by_name_.clear();
    if (!pe.valid || !pe.rdata.ptr || pe.rdata.SpanSize() < 16) return false;

    const size_t qcount = pe.rdata.SpanSize() / 8u;
    const auto* qptr = reinterpret_cast<const uint64_t*>(pe.rdata.ptr);
    const uint64_t rdata_lo = pe.ptr_base + pe.rdata.va;
    const uint64_t rdata_hi = rdata_lo + pe.rdata.SpanSize();
    const uint64_t text_lo  = pe.ptr_base + pe.text.va;
    const uint64_t text_hi  = text_lo + pe.text.SpanSize();

    // MSVC x64 RTTI CompleteObjectLocator layout:
    // +0x00 uint32_t signature (1 for x64)
    // +0x04 uint32_t offset
    // +0x08 uint32_t cdOffset
    // +0x0C uint32_t pTypeDescriptor (RVA)
    // +0x10 uint32_t pClassDescriptor (RVA)
    // +0x14 uint32_t pSelf (RVA of this COL)
    for (size_t i = 0; i + 1 < qcount; ++i) {
        const uint64_t col_va = qptr[i];
        if (col_va < rdata_lo || col_va >= rdata_hi || (rdata_hi - col_va) < 24u) continue;
        const uint64_t fn0_va = qptr[i + 1];
        if (fn0_va < text_lo || fn0_va >= text_hi) continue;

        const uint32_t col_rva = static_cast<uint32_t>(col_va - pe.ptr_base);
        const uint8_t* col_ptr = pe.rdata.ptr + (col_rva - pe.rdata.va);
        uint32_t sig = 0, p_td = 0, p_self = 0;
        std::memcpy(&sig, col_ptr + 0x00, 4);
        if (sig != 1u) continue;
        std::memcpy(&p_self, col_ptr + 0x14, 4);
        if (p_self != col_rva) continue;
        std::memcpy(&p_td, col_ptr + 0x0C, 4);
        // TypeDescriptor name sits at p_td + 0x10 (in .data!)
        if (p_td > 0xFFFFFFE0u || !pe.data.ContainsRva(p_td + 0x10u, 5)) continue;
        const char* nm = reinterpret_cast<const char*>(pe.data.ptr + (p_td + 0x10 - pe.data.va));
        if (nm[0] != '.' || nm[1] != '?') continue;
        size_t max_n = pe.data.SpanSize() - (p_td + 0x10 - pe.data.va);
        if (max_n > 256) max_n = 256;
        size_t nlen = 0;
        while (nlen < max_n && nm[nlen] != '\0') ++nlen;
        if (nlen < 4 || nlen == max_n) continue;

        const uint32_t vtbl_rva = pe.rdata.va + static_cast<uint32_t>((i + 1) * 8u);
        by_name_[std::string(nm, nlen)].push_back(vtbl_rva);
    }
    return !by_name_.empty();
}

const std::vector<uint32_t>* RttiIndex::FindByMangledName(const std::string& mangled_name) const {
    auto it = by_name_.find(mangled_name);
    return (it != by_name_.end()) ? &it->second : nullptr;
}

bool RvaDiskCache::Load(const wchar_t* cache_dir,
                        uint32_t pe_timestamp,
                        uint32_t pe_size_of_image,
                        uint32_t pe_checksum,
                        uint64_t table_hash,
                        uint32_t expected_rva_count,
                        uint32_t expected_off_count,
                        std::vector<uint32_t>& out_rvas,
                        std::vector<uint32_t>& out_offs,
                        uint8_t out_gov_bytes[5]) {
    if (!cache_dir || !cache_dir[0]) return false;
    wchar_t path[MAX_PATH] = {};
    BuildCacheFilePath(cache_dir, pe_timestamp, pe_size_of_image, path, MAX_PATH);

    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER fsz{};
    const size_t expected_bytes = sizeof(CacheHeader) +
                                  (static_cast<size_t>(expected_rva_count) + expected_off_count) * sizeof(uint32_t);
    if (!GetFileSizeEx(h, &fsz) || static_cast<uint64_t>(fsz.QuadPart) != expected_bytes) {
        CloseHandle(h);
        return false;
    }

    std::vector<uint8_t> buf(expected_bytes);
    DWORD got = 0;
    const BOOL ok = ReadFile(h, buf.data(), static_cast<DWORD>(expected_bytes), &got, nullptr);
    CloseHandle(h);
    if (!ok || got != expected_bytes) return false;

    CacheHeader hdr{};
    std::memcpy(&hdr, buf.data(), sizeof(hdr));
    if (hdr.magic != kMagic || hdr.version != kFormatVersion ||
        hdr.pe_timestamp != pe_timestamp || hdr.pe_size_of_image != pe_size_of_image ||
        hdr.pe_checksum != pe_checksum || hdr.table_hash != table_hash ||
        hdr.rva_count != expected_rva_count || hdr.off_count != expected_off_count) {
        return false;
    }

    constexpr size_t kCrcStart = offsetof(CacheHeader, pe_timestamp);
    if (Crc32(buf.data() + kCrcStart, expected_bytes - kCrcStart) != hdr.crc32) return false;

    const uint8_t* payload = buf.data() + sizeof(CacheHeader);
    out_rvas.resize(expected_rva_count);
    out_offs.resize(expected_off_count);
    if (expected_rva_count > 0) {
        std::memcpy(out_rvas.data(), payload, expected_rva_count * sizeof(uint32_t));
    }
    if (expected_off_count > 0) {
        std::memcpy(out_offs.data(), payload + expected_rva_count * sizeof(uint32_t),
                    expected_off_count * sizeof(uint32_t));
    }
    std::memcpy(out_gov_bytes, hdr.gov_bytes, 5);
    return true;
}

bool RvaDiskCache::Save(const wchar_t* cache_dir,
                        uint32_t pe_timestamp,
                        uint32_t pe_size_of_image,
                        uint32_t pe_checksum,
                        uint64_t table_hash,
                        const std::vector<uint32_t>& rvas,
                        const std::vector<uint32_t>& offs,
                        const uint8_t gov_bytes[5]) {
    if (!cache_dir || !cache_dir[0]) return false;
    wchar_t final_path[MAX_PATH] = {};
    wchar_t tmp_path[MAX_PATH] = {};
    BuildCacheFilePath(cache_dir, pe_timestamp, pe_size_of_image, final_path, MAX_PATH);
    _snwprintf_s(tmp_path, MAX_PATH, _TRUNCATE, L"%s.tmp", final_path);

    const size_t payload_sz = (rvas.size() + offs.size()) * sizeof(uint32_t);
    std::vector<uint8_t> buf(sizeof(CacheHeader) + payload_sz);
    uint8_t* payload = buf.data() + sizeof(CacheHeader);
    if (!rvas.empty()) std::memcpy(payload, rvas.data(), rvas.size() * sizeof(uint32_t));
    if (!offs.empty()) std::memcpy(payload + rvas.size() * sizeof(uint32_t), offs.data(), offs.size() * sizeof(uint32_t));

    CacheHeader hdr{};
    hdr.magic = kMagic;
    hdr.version = kFormatVersion;
    hdr.pe_timestamp = pe_timestamp;
    hdr.pe_size_of_image = pe_size_of_image;
    hdr.pe_checksum = pe_checksum;
    hdr.table_hash = table_hash;
    hdr.rva_count = static_cast<uint32_t>(rvas.size());
    hdr.off_count = static_cast<uint32_t>(offs.size());
    std::memcpy(hdr.gov_bytes, gov_bytes, 5);
    std::memcpy(buf.data(), &hdr, sizeof(hdr));

    constexpr size_t kCrcStart = offsetof(CacheHeader, pe_timestamp);
    hdr.crc32 = Crc32(buf.data() + kCrcStart, buf.size() - kCrcStart);
    std::memcpy(buf.data() + offsetof(CacheHeader, crc32), &hdr.crc32, sizeof(hdr.crc32));

    HANDLE h = CreateFileW(tmp_path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const BOOL ok = WriteFile(h, buf.data(), static_cast<DWORD>(buf.size()), &written, nullptr);
    CloseHandle(h);
    if (!ok || written != buf.size()) {
        DeleteFileW(tmp_path);
        return false;
    }
    if (!MoveFileExW(tmp_path, final_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp_path);
        return false;
    }
    return true;
}

} // namespace sig_engine
