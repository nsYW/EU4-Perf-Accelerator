#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

// 100% game-agnostic PE x64 signature, RTTI, reverse-pointer, and disk-cache engine.
namespace sig_engine {

struct PeSection {
    const uint8_t* ptr      = nullptr;
    uint32_t       va       = 0;
    uint32_t       vsize    = 0;
    uint32_t       raw_size = 0;

    uint32_t SpanSize() const {
        return (raw_size != 0 && raw_size < vsize) ? raw_size : vsize;
    }
    bool ContainsRva(uint32_t rva, size_t len = 1) const {
        if (!ptr || rva < va) return false;
        const uint64_t off = static_cast<uint64_t>(rva - va);
        return off + len <= SpanSize();
    }
};

struct RuntimeFn {
    uint32_t begin_rva = 0;
    uint32_t end_rva   = 0;
};

struct PeView {
    uintptr_t base           = 0; // Mapped address in current process
    uint64_t  ptr_base       = 0; // Base VA that stored 64-bit pointers in .rdata/.data are relative to
    uint64_t  image_base     = 0; // OptionalHeader.ImageBase
    uint32_t  size_of_image  = 0;
    uint32_t  timestamp      = 0;
    uint32_t  checksum       = 0;
    uint32_t  import_dir_rva = 0;
    uint32_t  import_dir_sz  = 0;
    bool      valid          = false;

    PeSection text{};
    PeSection rdata{};
    PeSection data{};
    PeSection pdata{};

    std::vector<RuntimeFn> pdata_fns;

    // Parse a mapped x64 PE image (either live loaded module with is_live_relocated=true,
    // or offline section-mapped raw image buffer with is_live_relocated=false).
    bool InitFromMappedImage(uintptr_t module_base, bool is_live_relocated = true);

    bool LookupFunction(uint32_t rva, uint32_t& out_begin, uint32_t& out_end) const;
    bool IsTextRva(uint32_t rva, size_t len = 1) const { return text.ContainsRva(rva, len); }
    bool IsRdataRva(uint32_t rva, size_t len = 1) const { return rdata.ContainsRva(rva, len); }
    bool IsDataRva(uint32_t rva, size_t len = 1) const { return data.ContainsRva(rva, len); }

    const uint8_t* RvaToPtr(uint32_t rva, size_t min_bytes = 1) const;
    bool ReadU32(uint32_t rva, uint32_t& out) const;
    bool ReadU64(uint32_t rva, uint64_t& out) const;
    bool ReadPtrRva(uint32_t rva, uint32_t& out_target_rva) const;

    // Walk IMAGE_DIRECTORY_ENTRY_IMPORT and return IAT slot RVA (0 if not found).
    uint32_t ResolveIatSlot(const char* dll_name_ci, const char* func_name) const;

    // Find a unique NUL-terminated byte string inside .rdata (0 if missing or ambiguous).
    uint32_t FindUniqueStringRdata(const char* str, size_t len_with_nul) const;
};

struct AobPattern {
    uint32_t       id         = 0;
    const uint8_t* bytes      = nullptr;
    const uint8_t* mask       = nullptr;
    uint16_t       len        = 0;
    uint8_t        anchor_off = 0;
    uint8_t        anchor_len = 0;
};

struct AobHitList {
    uint32_t id        = 0;
    uint32_t hit_count = 0;
    uint32_t first_rva = 0;
    uint32_t second_rva = 0;
};

// Single-pass .pdata-bucketed multi-pattern scanner with automatic linear fallback for leaf functions.
class MultiAobScanner {
public:
    void Clear();
    void Reserve(size_t n);
    void AddPattern(uint32_t id, const uint8_t* bytes, const uint8_t* mask, uint16_t len);

    // Scan entry-anchored patterns against all .pdata function starts in 1 pass,
    // falling back to linear .text search ONLY for patterns with 0 .pdata hits.
    // Returns number of patterns that required linear leaf fallback.
    size_t ScanEntryPatterns(const PeView& pe, std::vector<AobHitList>& out_hits) const;

    // Scan body-anchored patterns across .text and resolve each match to its enclosing .pdata function start.
    void ScanBodyPatterns(const PeView& pe, std::vector<AobHitList>& out_hits) const;

    size_t PatternCount() const { return patterns_.size(); }

private:
    std::vector<AobPattern> patterns_;
};

// Match a masked AOB pattern strictly inside [fn_begin, fn_end).
// Returns total matches written to out_hits (up to max_hits; stops scanning after max_hits+1 if needed).
size_t ScanScopedAob(const PeView& pe,
                     uint32_t fn_begin,
                     uint32_t fn_end,
                     const uint8_t* pat,
                     const uint8_t* mask,
                     size_t pat_len,
                     uint32_t* out_hits,
                     size_t max_hits);

// Reverse pointer scanner over 8-byte aligned QWORDs in .rdata or .data.
class ReversePtrScanner {
public:
    // Single linear pass over `sec` resolving all `needles[0..needle_count-1]` simultaneously.
    static void BatchFindQwords(const PeView& pe,
                                const PeSection& sec,
                                const uint64_t* needles,
                                size_t needle_count,
                                std::vector<std::vector<uint32_t>>& out_hits);
};

// Game-agnostic MSVC x64 RTTI CompleteObjectLocator -> VTable RVA index.
class RttiIndex {
public:
    bool Build(const PeView& pe);
    const std::vector<uint32_t>* FindByMangledName(const std::string& mangled_name) const;
    size_t ClassCount() const { return by_name_.size(); }

private:
    std::unordered_map<std::string, std::vector<uint32_t>> by_name_;
};

// Binary on-disk RVA cache keyed by (PE TimeDateStamp, SizeOfImage, CheckSum, descriptor table hash) with CRC32.
class RvaDiskCache {
public:
    static constexpr uint32_t kMagic         = 0x43533445u; // 'E4SC'
    static constexpr uint32_t kFormatVersion = 2u;

    static bool Load(const wchar_t* cache_dir,
                     uint32_t pe_timestamp,
                     uint32_t pe_size_of_image,
                     uint32_t pe_checksum,
                     uint64_t table_hash,
                     uint32_t expected_rva_count,
                     uint32_t expected_off_count,
                     std::vector<uint32_t>& out_rvas,
                     std::vector<uint32_t>& out_offs,
                     uint8_t out_gov_bytes[5]);

    static bool Save(const wchar_t* cache_dir,
                     uint32_t pe_timestamp,
                     uint32_t pe_size_of_image,
                     uint32_t pe_checksum,
                     uint64_t table_hash,
                     const std::vector<uint32_t>& rvas,
                     const std::vector<uint32_t>& offs,
                     const uint8_t gov_bytes[5]);
};

// Utility: compute longest contiguous unmasked (0xFF) anchor run inside a pattern mask.
void ComputeBestAnchor(const uint8_t* mask, size_t len, uint8_t& out_off, uint8_t& out_len);

// Utility: FNV-1a 64-bit hash and IEEE CRC32.
uint64_t Fnv1a64(const void* data, size_t len, uint64_t seed = 14695981039346656037ULL);
uint32_t Crc32(const void* data, size_t len, uint32_t seed = 0);

} // namespace sig_engine
