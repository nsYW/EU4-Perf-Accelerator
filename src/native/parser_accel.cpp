#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include "parser_accel.h"
#include "parser_simd_avx2.h"
#include "eu4_rvas.h"
#include "eu4_version.h"
#include "hook_util.h"
#include "async_log.h"
#include "compat_shield.h"
#include "sim_cache.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace eu4_parser {

namespace {

ParserConfig g_cfg{};
uintptr_t    g_eu4_base = 0;
bool         g_lexer_installed = false;
bool         g_fixed_installed = false;
bool         g_vfs_installed   = false;
bool         g_vfs_open_installed = false;
bool         g_vfs_exists_installed = false;
bool         g_checksum_installed = false;
bool         g_meta_installed  = false;
bool         g_isspace_is_ascii_std = false;
eu4_parser_simd::SimdLevel g_simd_level = eu4_parser_simd::SimdLevel::Scalar;

struct PhysfsStat {
    int64_t filesize;    // +0x00
    int64_t modtime;     // +0x08
    int64_t createtime;  // +0x10
    int64_t accesstime;  // +0x18
    int32_t filetype;    // +0x20 (0=REG, 1=DIR, 2=SYMLINK, 3=OTHER)
    int32_t readonly;    // +0x24 (dwFileAttributes & 1)
};
static_assert(sizeof(PhysfsStat) == 40, "PhysfsStat must be 40 bytes");

struct MetaCondEntry {
    eu4::MsvcString key;         // +0x00 (32B)
    eu4::MsvcString replacement; // +0x20 (32B)
    int32_t         start;       // +0x40
    int32_t         end;         // +0x44
    uint8_t         invert_flag; // +0x48
    uint8_t         pad_[7];
};
static_assert(sizeof(MetaCondEntry) == 0x50, "MetaCondEntry must be 80 bytes");

struct MetaParamEntry {
    eu4::MsvcString name;  // +0x00 (32B)
    int32_t         start; // +0x20
    int32_t         end;   // +0x24
};
static_assert(sizeof(MetaParamEntry) == 0x28, "MetaParamEntry must be 40 bytes");

struct MetaArgPair {
    eu4::MsvcString name;  // +0x00 (32B)
    eu4::MsvcString value; // +0x20 (32B)
};
static_assert(sizeof(MetaArgPair) == 0x40, "MetaArgPair must be 64 bytes");

using FnLexerGnt        = int32_t(__fastcall*)(void* lexer);
using FnQuotedStr       = void(__fastcall*)(void* stream, void* tok_field);
using FnTokenLookup     = void*(__fastcall*)(void* token_map, const char* key);
using FnReadFixed       = bool(__fastcall*)(const void* token, int32_t* out_val);
using FnCrtIsspace      = int(__cdecl*)(int ch);
using FnPhysfsStat      = int(__fastcall*)(const char* fname, PhysfsStat* st, int follow_sym);
using FnPhysfsOpenRead  = HANDLE(__fastcall*)(const char* fname, DWORD access, DWORD creation);
using FnPhysfsExists    = int(__fastcall*)(const char* fname);
using FnPhysfsReadBytes = int64_t(__fastcall*)(void* physfs_file, void* buf, uint32_t obj_sz, uint32_t obj_cnt);
using FnMd5Update       = void(__fastcall*)(void* md5_ctx, const void* data, uint32_t len);
using FnChecksumHash    = int64_t(__fastcall*)(void** file_ptr, void* hasher);
using FnPhysfsFtToUnix  = int64_t(__fastcall*)(const FILETIME* ft);
using FnPhysfsSetErr    = void(__fastcall*)(int32_t err);
using FnPhysfsWinErrMap = int32_t(__fastcall*)(uint32_t win_err);
using FnMsvcStrAssign   = eu4::MsvcString*(__fastcall*)(eu4::MsvcString* dst, const char* src, size_t len);
using FnMetaCond        = void(__fastcall*)(const void* meta, eu4::MsvcString* out_str, const void* args_vec);
using FnMetaParam       = void(__fastcall*)(const void* meta, eu4::MsvcString* out_str, const void* args_vec, const void* params_vec);

FnLexerGnt        g_orig_lexer_gnt       = nullptr;
FnQuotedStr       g_fn_quoted_str        = nullptr;
FnTokenLookup     g_fn_token_lookup      = nullptr;
FnReadFixed       g_orig_read_fixed      = nullptr;
FnCrtIsspace      g_fn_crt_isspace       = nullptr;
FnPhysfsStat      g_orig_physfs_stat     = nullptr;
FnPhysfsOpenRead  g_orig_physfs_open     = nullptr;
FnPhysfsExists    g_orig_physfs_exists   = nullptr;
FnChecksumHash    g_orig_checksum_hash   = nullptr;
FnPhysfsReadBytes g_fn_physfs_read_bytes = nullptr;
FnMd5Update       g_fn_md5_update        = nullptr;
FnPhysfsFtToUnix  g_fn_physfs_ft_to_unix = nullptr;
FnPhysfsSetErr    g_fn_physfs_set_err    = nullptr;
FnPhysfsWinErrMap g_fn_physfs_win_err    = nullptr;
FnMsvcStrAssign   g_fn_str_assign        = nullptr;
FnMetaCond        g_orig_meta_cond       = nullptr;
FnMetaParam       g_orig_meta_param      = nullptr;

uint8_t g_isspace_lut[256]{};
uint8_t g_stop_lut[256]{};
uint8_t g_punct_tok[256]{}; // 0=ident, 1..254=single-char token (0xFE=comment, 0xFF=quote, 0xFD='>', 0xFC='<')

__forceinline uint64_t RapidMix(uint64_t a, uint64_t b) {
    uint64_t hi = 0;
    uint64_t lo = _umul128(a, b, &hi);
    return lo ^ hi;
}

__forceinline uint64_t HashLowerAscii64(const char* s, uint32_t len, char* out_lower, bool& out_has_non_ascii) {
    out_has_non_ascii = false;
    uint64_t h = 0x2D358DCCAA6C78A5ULL ^ (static_cast<uint64_t>(len) * 0x8BB84B93962EACC9ULL);
    uint32_t i = 0;
    while (i < len) {
        uint8_t c = static_cast<uint8_t>(s[i]);
        if (c == 0u || c >= 0x80u) {
            out_has_non_ascii = true;
            return 0;
        }
        if (c >= 'A' && c <= 'Z') c = static_cast<uint8_t>(c + 32);
        out_lower[i] = static_cast<char>(c);
        ++i;
    }
    const uint8_t* p = reinterpret_cast<const uint8_t*>(out_lower);
    uint32_t rem = len;
    while (rem >= 8u) {
        uint64_t w = 0;
        memcpy(&w, p, 8);
        h = RapidMix(h ^ w, 0xE7037ED1A0B428DBULL);
        p += 8;
        rem -= 8;
    }
    if (rem > 0) {
        uint64_t tail = 0;
        if (rem >= 4u) {
            uint32_t w32 = 0;
            memcpy(&w32, p, 4);
            tail = w32;
            p += 4;
            rem -= 4;
            tail <<= 32;
        }
        uint32_t shift = 0;
        while (rem > 0) {
            tail |= static_cast<uint64_t>(*p++) << shift;
            shift += 8;
            --rem;
        }
        h = RapidMix(h ^ tail, 0xA0761D6478BD642FULL);
    }
    h = RapidMix(h ^ len, 0x8BB84B93962EACC9ULL);
    return h ? h : 1ULL;
}

__forceinline uint64_t HashStringView64(std::string_view sv) {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(sv.data());
    size_t rem = sv.size();
    uint64_t h = 0x2D358DCCAA6C78A5ULL ^ (static_cast<uint64_t>(rem) * 0x8BB84B93962EACC9ULL);
    while (rem >= 8u) {
        uint64_t w = 0;
        memcpy(&w, p, 8);
        h = RapidMix(h ^ w, 0xE7037ED1A0B428DBULL);
        p += 8;
        rem -= 8;
    }
    if (rem > 0) {
        uint64_t tail = 0;
        for (size_t i = 0; i < rem; ++i) tail |= static_cast<uint64_t>(p[i]) << (i * 8);
        h = RapidMix(h ^ tail, 0xA0761D6478BD642FULL);
    }
    return RapidMix(h ^ sv.size(), 0x8BB84B93962EACC9ULL);
}

// Supports safe QSBR table swap on menu reload (never permanently disables!).
constexpr uint32_t kTokHashSize   = 524288u;
constexpr uint32_t kTokHashMask   = kTokHashSize - 1u;
constexpr size_t   kTokArenaBytes = 16u * 1024u * 1024u;

struct TokHashSlot {
    uint64_t             hash;       // 8B
    char                 prefix[12]; // 12B Umbra inline prefix (handles <=12B tokens with 0 arena deref!)
    uint32_t             str_off;    // 4B (used only when len > 12)
    uint16_t             len;        // 2B
    uint16_t             pad_;       // 2B
    std::atomic<int32_t> tok_id;     // 4B (0 = empty, >0 = valid token id)
};
static_assert(sizeof(TokHashSlot) == 32, "TokHashSlot must be 32 bytes");

struct TokTable {
    TokHashSlot*          slots = nullptr;
    char*                 arena = nullptr;
    size_t                arena_used = 1;
    std::atomic<uint32_t> entries{0};
    std::atomic<bool>     incomplete{false};

    TokTable() {
        slots = new TokHashSlot[kTokHashSize]();
        arena = new char[kTokArenaBytes];
        arena[0] = '\0';
        arena_used = 1;
    }
    ~TokTable() {
        delete[] slots;
        delete[] arena;
    }
};

SRWLOCK                 g_tok_build_lock = SRWLOCK_INIT;
std::atomic<TokTable*>  g_active_tok_tbl{nullptr};
std::atomic<uint32_t>   g_tok_synced_dyn{0};
std::atomic<uintptr_t>  g_tok_synced_beg{0};
std::atomic<uint64_t>   g_tok_synced_ses{0};
const void*             g_tok_synced_first    = nullptr;
const void*             g_tok_synced_last     = nullptr;
uint64_t                g_tok_synced_first_fp = 0;
uint64_t                g_tok_synced_last_fp  = 0;
std::vector<TokTable*>  g_retired_tok_tbls;

inline uint64_t ComputeCTokenFp(const void* ctok_void) {
    if (!ctok_void) return 0;
    const auto* ctok = reinterpret_cast<const uint8_t*>(ctok_void);
    int32_t tid = *reinterpret_cast<const int32_t*>(ctok);
    const char* nm = reinterpret_cast<const char*>(ctok + 4);
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < 64 && nm[i] != '\0'; ++i) {
        h ^= static_cast<uint8_t>(nm[i]);
        h *= 1099511628211ULL;
    }
    return (h ^ (static_cast<uint64_t>(static_cast<uint32_t>(tid)) << 32)) | 1ULL;
}

// Lazy foreign-hook re-probe epoch
std::atomic<uint32_t>   g_last_probed_dll_epoch{0};

std::atomic<uint64_t> g_lexer_calls{0};
std::atomic<uint64_t> g_lexer_fast_hits{0};
std::atomic<uint64_t> g_lexer_qstr_hits{0};
std::atomic<uint64_t> g_lexer_unicode_fallbacks{0};
std::atomic<uint64_t> g_lexer_tok_lookups{0};
std::atomic<uint64_t> g_fixed_calls{0};
std::atomic<uint64_t> g_fixed_fast_hits{0};
std::atomic<uint64_t> g_tok_verified{0};
std::atomic<uint64_t> g_tok_mismatches{0};
std::atomic<uint32_t> g_tok_mismatch_logged{0};
std::atomic<uint64_t> g_fixed_verified{0};
std::atomic<uint64_t> g_fixed_mismatches{0};
std::atomic<uint32_t> g_fixed_mismatch_logged{0};
std::atomic<uint64_t> g_vfs_calls{0};
std::atomic<uint64_t> g_vfs_fast_hits{0};
std::atomic<uint64_t> g_vfs_neg_hits{0};
std::atomic<uint64_t> g_vfs_verified{0};
std::atomic<uint64_t> g_vfs_mismatches{0};
std::atomic<uint32_t> g_vfs_mismatch_logged{0};
std::atomic<uint32_t> g_vfs_dirs_cached{0};
std::atomic<bool>     g_vfs_startup_done{false};
std::atomic<uint64_t> g_meta_calls{0};
std::atomic<uint64_t> g_meta_fast_hits{0};
std::atomic<uint64_t> g_meta_verified{0};
std::atomic<uint64_t> g_meta_mismatches{0};
std::atomic<uint32_t> g_meta_mismatch_logged{0};
thread_local int32_t  t_in_lex_verify = 0;

struct TransparentSvHash {
    using is_transparent = void;
    size_t operator()(std::string_view sv) const noexcept {
        return static_cast<size_t>(HashStringView64(sv));
    }
};

struct TransparentSvEq {
    using is_transparent = void;
    bool operator()(std::string_view a, std::string_view b) const noexcept {
        return a == b;
    }
};

struct CachedFileEntry {
    DWORD    attrs;
    int64_t  filesize;
    FILETIME ft_create;
    FILETIME ft_access;
    FILETIME ft_write;
};

struct CachedDir {
    bool exists = false;
    bool has_case_collision = false;
    std::unordered_map<std::string, CachedFileEntry, TransparentSvHash, TransparentSvEq> entries;
};

SRWLOCK g_vfs_lock = SRWLOCK_INIT;
std::unordered_map<std::string, CachedDir*, TransparentSvHash, TransparentSvEq> g_vfs_dir_cache;
std::string g_eu4_dir_lower;
std::string g_userdir_lower;

#define PARSER_HOT_INC(atom_var) do { \
    thread_local uint32_t tl_p_ = 0; \
    if ((++tl_p_ & 255u) == 0u) (atom_var).fetch_add(256u, std::memory_order_relaxed); \
} while (0)

void AppendLog(const char* line) {
    eu4_log::AppendLinePath(g_cfg.log_path, line);
}

void InitCharTables() {
    memset(g_isspace_lut, 0, sizeof(g_isspace_lut));
    memset(g_stop_lut, 0, sizeof(g_stop_lut));
    memset(g_punct_tok, 0, sizeof(g_punct_tok));

    bool all_ascii_std = true;
    for (int i = 0; i < 256; ++i) {
        int signed_c = static_cast<int>(static_cast<int8_t>(static_cast<uint8_t>(i)));
        uint8_t std_ws = (i == ' ' || (i >= 0x09 && i <= 0x0D)) ? 1u : 0u;
        if (g_fn_crt_isspace) {
            g_isspace_lut[i] = (g_fn_crt_isspace(signed_c) != 0) ? 1u : 0u;
        } else {
            g_isspace_lut[i] = std_ws;
        }
        if (g_isspace_lut[i] != std_ws) all_ascii_std = false;
    }
    g_isspace_is_ascii_std = all_ascii_std;

    static constexpr uint8_t kStops[12] = {'!', '"', '#', '(', ')', ',', ';', '<', '=', '>', '{', '}'};
    for (uint8_t c : kStops) g_stop_lut[c] = 1u;

    g_punct_tok['='] = 1u;
    g_punct_tok['"'] = 0xFFu;
    g_punct_tok['{'] = 3u;
    g_punct_tok['}'] = 4u;
    g_punct_tok['('] = 5u;
    g_punct_tok[')'] = 6u;
    g_punct_tok[','] = 8u;
    g_punct_tok['!'] = 0xFEu;
    g_punct_tok['#'] = 0xFEu;
    g_punct_tok[';'] = 0xFEu;
    g_punct_tok['>'] = 0xFDu; // token 0x1D3
    g_punct_tok['<'] = 0xFCu; // token 0x1D4
}

struct TstNode {
    void*    val;
    int8_t   ch;
    uint8_t  pad[7];
    TstNode* left;
    TstNode* right;
    TstNode* mid;
};

void WalkTst(const TstNode* node, std::string& prefix,
             std::vector<std::pair<std::string, int32_t>>& out) {
    if (!node) return;
    WalkTst(node->left, prefix, out);
    prefix.push_back(static_cast<char>(node->ch));
    if (node->val) {
        int32_t tid = *reinterpret_cast<const int32_t*>(node->val);
        if (tid > 0) out.emplace_back(prefix, tid);
    }
    WalkTst(node->mid, prefix, out);
    prefix.pop_back();
    WalkTst(node->right, prefix, out);
}

// Caller must hold g_tok_build_lock exclusively.
bool InsertTokenLocked(TokTable* tbl, const char* s, size_t len, int32_t tid) {
    if (!tbl || !s || len == 0 || tid <= 0) return false;
    if (len > 511) return false;
    if (tbl->entries.load(std::memory_order_relaxed) >= (kTokHashSize * 3u) / 4u ||
        tbl->arena_used + len + 1 >= kTokArenaBytes) {
        tbl->incomplete.store(true, std::memory_order_release);
        return false;
    }

    char lower_buf[512];
    bool has_non_ascii = false;
    uint64_t h = HashLowerAscii64(s, static_cast<uint32_t>(len), lower_buf, has_non_ascii);
    if (has_non_ascii) return false;

    uint32_t idx = static_cast<uint32_t>(h ^ (h >> 32)) & kTokHashMask;
    for (;;) {
        TokHashSlot& sl = tbl->slots[idx];
        int32_t cur = sl.tok_id.load(std::memory_order_relaxed);
        if (cur == 0) break;
        if (sl.hash == h && sl.len == len) {
            size_t plen = (len < 12u) ? len : 12u;
            if (memcmp(sl.prefix, lower_buf, plen) == 0 &&
                (len <= 12u || memcmp(tbl->arena + sl.str_off, lower_buf, len) == 0)) {
                sl.tok_id.store(tid, std::memory_order_release);
                return true;
            }
        }
        idx = (idx + 1u) & kTokHashMask;
    }

    uint32_t soff = 0;
    if (len > 12u) {
        soff = static_cast<uint32_t>(tbl->arena_used);
        memcpy(tbl->arena + tbl->arena_used, lower_buf, len);
        tbl->arena[tbl->arena_used + len] = '\0';
        tbl->arena_used += len + 1;
    }

    TokHashSlot& sl = tbl->slots[idx];
    sl.hash = h;
    memset(sl.prefix, 0, sizeof(sl.prefix));
    memcpy(sl.prefix, lower_buf, (len < 12u) ? len : 12u);
    sl.str_off = soff;
    sl.len     = static_cast<uint16_t>(len);
    sl.tok_id.store(tid, std::memory_order_release);
    tbl->entries.fetch_add(1u, std::memory_order_relaxed);
    return true;
}

// Fast lock-free x86-64 TSO read of dynamic token count (no atomic_thread_fence on hot path!).
__forceinline bool ReadDynTokensFast(uintptr_t& out_beg, uint32_t& out_cnt) {
    const auto* p_beg = reinterpret_cast<const volatile uintptr_t*>(g_eu4_base + eu4::RVA_g_DynTokensBeg);
    const auto* p_end = reinterpret_cast<const volatile uintptr_t*>(g_eu4_base + eu4::RVA_g_DynTokensEnd);
    uintptr_t b1 = *p_beg;
    uintptr_t e1 = *p_end;
    if (b1 == 0 && e1 == 0) {
        out_beg = 0;
        out_cnt = 0;
        return true;
    }
    if (!b1 || e1 < b1 || ((e1 - b1) & 7u) != 0u) return false;
    uintptr_t cnt = (e1 - b1) >> 3;
    if (cnt > 4000000u) return false;
    out_beg = b1;
    out_cnt = static_cast<uint32_t>(cnt);
    return true;
}

bool ReadDynTokensConsistent(uintptr_t& out_beg, uint32_t& out_cnt) {
    const auto* p_beg = reinterpret_cast<const volatile uintptr_t*>(g_eu4_base + eu4::RVA_g_DynTokensBeg);
    const auto* p_end = reinterpret_cast<const volatile uintptr_t*>(g_eu4_base + eu4::RVA_g_DynTokensEnd);
    uintptr_t b1 = *p_beg;
    _ReadBarrier();
    uintptr_t e1 = *p_end;
    _ReadBarrier();
    uintptr_t b2 = *p_beg;
    if (b1 != b2) return false;
    if (b1 == 0 && e1 == 0) {
        out_beg = 0;
        out_cnt = 0;
        return true;
    }
    if (!b1 || e1 < b1 || ((e1 - b1) & 7u) != 0u) return false;
    uintptr_t cnt = (e1 - b1) >> 3;
    if (cnt > 4000000u) return false;
    out_beg = b1;
    out_cnt = static_cast<uint32_t>(cnt);
    return true;
}

TokTable* BuildFreshTokenTableLocked(uintptr_t dbeg, uint32_t dcnt) {
    const auto* root = *reinterpret_cast<const TstNode* const*>(g_eu4_base + eu4::RVA_g_TokenMap + 8);
    if (!root) return nullptr;

    auto* tbl = new TokTable();
    std::vector<std::pair<std::string, int32_t>> entries;
    entries.reserve(8192);
    std::string prefix;
    prefix.reserve(128);
    WalkTst(root, prefix, entries);
    for (const auto& kv : entries) {
        InsertTokenLocked(tbl, kv.first.data(), kv.first.size(), kv.second);
    }
    if (dbeg && dcnt > 0) {
        const auto* arr = reinterpret_cast<const uint8_t* const*>(dbeg);
        for (uint32_t i = 0; i < dcnt; ++i) {
            const uint8_t* ctok = arr[i];
            if (!ctok) continue;
            int32_t tid = *reinterpret_cast<const int32_t*>(ctok);
            const char* nm = reinterpret_cast<const char*>(ctok + 4);
            InsertTokenLocked(tbl, nm, strlen(nm), tid);
        }
    }
    return tbl;
}

__declspec(noinline) void SyncTokenHashTable() {
    if (*reinterpret_cast<const uint8_t*>(g_eu4_base + eu4::RVA_g_TokenTableInit) == 0) return;

    AcquireSRWLockExclusive(&g_tok_build_lock);
    uintptr_t dbeg = 0;
    uint32_t  dcnt = 0;
    if (!ReadDynTokensConsistent(dbeg, dcnt)) {
        ReleaseSRWLockExclusive(&g_tok_build_lock);
        return;
    }

    const uint64_t cur_ses = eu4_simcache::GetSessionEpoch();
    TokTable* cur_tbl = g_active_tok_tbl.load(std::memory_order_relaxed);
    if (!cur_tbl) {
        TokTable* fresh = BuildFreshTokenTableLocked(dbeg, dcnt);
        if (fresh) {
            const auto* arr = dbeg ? reinterpret_cast<const void* const*>(dbeg) : nullptr;
            g_tok_synced_first    = (arr && dcnt > 0) ? arr[0] : nullptr;
            g_tok_synced_last     = (arr && dcnt > 0) ? arr[dcnt - 1] : nullptr;
            g_tok_synced_first_fp = ComputeCTokenFp(g_tok_synced_first);
            g_tok_synced_last_fp  = ComputeCTokenFp(g_tok_synced_last);
            g_active_tok_tbl.store(fresh, std::memory_order_release);
            g_tok_synced_beg.store(dbeg, std::memory_order_release);
            g_tok_synced_dyn.store(dcnt, std::memory_order_release);
            g_tok_synced_ses.store(cur_ses, std::memory_order_release);
            char buf[180];
            sprintf_s(buf, "  [Parser " EU4_PERF_VERSION_TAG "] Built Umbra-12B O(1) TokenMap: %u keywords (dyn=%u) in %u slots",
                      fresh->entries.load(std::memory_order_relaxed), dcnt, kTokHashSize);
            AppendLog(buf);
        }
    } else {
        uint32_t  synced     = g_tok_synced_dyn.load(std::memory_order_relaxed);
        uintptr_t synced_beg = g_tok_synced_beg.load(std::memory_order_relaxed);
        uint64_t  synced_ses = g_tok_synced_ses.load(std::memory_order_relaxed);
        const auto* arr_v = dbeg ? reinterpret_cast<const void* const*>(dbeg) : nullptr;
        // Normal std::vector 1.5x growth moves the backing buffer (dbeg != synced_beg) while preserving
        // the exact CToken* pointers AND content fingerprints in [0..synced-1].
        // Guard against pointer-reuse ABA by requiring non-null endpoints + matching (tid, name_hash) + same session!
        bool same_prefix = (cur_ses == synced_ses) && (dcnt >= synced) && (synced == 0 ||
            (arr_v != nullptr && arr_v[0] != nullptr && arr_v[synced - 1] != nullptr &&
             arr_v[0] == g_tok_synced_first && arr_v[synced - 1] == g_tok_synced_last &&
             ComputeCTokenFp(arr_v[0]) == g_tok_synced_first_fp &&
             ComputeCTokenFp(arr_v[synced - 1]) == g_tok_synced_last_fp));
        if (same_prefix && dcnt > synced) {
            const auto* arr = reinterpret_cast<const uint8_t* const*>(dbeg);
            for (uint32_t i = synced; i < dcnt; ++i) {
                const uint8_t* ctok = arr[i];
                if (!ctok) continue;
                int32_t tid = *reinterpret_cast<const int32_t*>(ctok);
                const char* nm = reinterpret_cast<const char*>(ctok + 4);
                InsertTokenLocked(cur_tbl, nm, strlen(nm), tid);
            }
            if (arr_v && dcnt > 0) {
                g_tok_synced_first    = arr_v[0];
                g_tok_synced_last     = arr_v[dcnt - 1];
                g_tok_synced_first_fp = ComputeCTokenFp(g_tok_synced_first);
                g_tok_synced_last_fp  = ComputeCTokenFp(g_tok_synced_last);
            }
            g_tok_synced_beg.store(dbeg, std::memory_order_release);
            g_tok_synced_dyn.store(dcnt, std::memory_order_release);
            g_tok_synced_ses.store(cur_ses, std::memory_order_release);
        } else if (same_prefix && dcnt == synced && dbeg != synced_beg) {
            g_tok_synced_beg.store(dbeg, std::memory_order_release);
        } else if (!same_prefix) {
            // Dynamic tokens genuinely reset (e.g., menu/mod/session reload): rebuild fresh table & swap atomically!
            TokTable* fresh = BuildFreshTokenTableLocked(dbeg, dcnt);
            if (fresh) {
                g_tok_synced_first    = (arr_v && dcnt > 0) ? arr_v[0] : nullptr;
                g_tok_synced_last     = (arr_v && dcnt > 0) ? arr_v[dcnt - 1] : nullptr;
                g_tok_synced_first_fp = ComputeCTokenFp(g_tok_synced_first);
                g_tok_synced_last_fp  = ComputeCTokenFp(g_tok_synced_last);
                g_active_tok_tbl.store(fresh, std::memory_order_release);
                g_tok_synced_beg.store(dbeg, std::memory_order_release);
                g_tok_synced_dyn.store(dcnt, std::memory_order_release);
                g_tok_synced_ses.store(cur_ses, std::memory_order_release);
                g_retired_tok_tbls.push_back(cur_tbl);
                char buf[180];
                sprintf_s(buf, "  [Parser " EU4_PERF_VERSION_TAG "] Dynamic tokens reset (%u -> %u); rebuilt TokenMap (%u entries) cleanly!",
                          synced, dcnt, fresh->entries.load(std::memory_order_relaxed));
                AppendLog(buf);
            }
        }
    }
    ReleaseSRWLockExclusive(&g_tok_build_lock);
}

__forceinline int32_t FastTokenLookupId(const char* key, uint32_t len) {
    uintptr_t dbeg = 0;
    uint32_t  dcnt = 0;
    if (!ReadDynTokensFast(dbeg, dcnt)) {
        void* p = g_fn_token_lookup(reinterpret_cast<void*>(g_eu4_base + eu4::RVA_g_TokenMap), key);
        return p ? *reinterpret_cast<const int32_t*>(p) : 0;
    }

    uint32_t  synced     = g_tok_synced_dyn.load(std::memory_order_acquire);
    uintptr_t synced_beg = g_tok_synced_beg.load(std::memory_order_acquire);
    uint64_t  synced_ses = g_tok_synced_ses.load(std::memory_order_acquire);
    uint64_t  cur_ses    = eu4_simcache::GetSessionEpoch();
    TokTable* tbl = g_active_tok_tbl.load(std::memory_order_acquire);
    if (!tbl || dcnt != synced || dbeg != synced_beg || cur_ses != synced_ses) {
        SyncTokenHashTable();
        synced     = g_tok_synced_dyn.load(std::memory_order_acquire);
        synced_beg = g_tok_synced_beg.load(std::memory_order_acquire);
        synced_ses = g_tok_synced_ses.load(std::memory_order_acquire);
        tbl = g_active_tok_tbl.load(std::memory_order_acquire);
        if (!tbl || dcnt != synced || dbeg != synced_beg || cur_ses != synced_ses) {
            void* p = g_fn_token_lookup(reinterpret_cast<void*>(g_eu4_base + eu4::RVA_g_TokenMap), key);
            return p ? *reinterpret_cast<const int32_t*>(p) : 0;
        }
    }
    PARSER_HOT_INC(g_lexer_tok_lookups);

    if (len == 0u || len >= 512u) {
        void* p = g_fn_token_lookup(reinterpret_cast<void*>(g_eu4_base + eu4::RVA_g_TokenMap), key);
        return p ? *reinterpret_cast<const int32_t*>(p) : 0;
    }

    char lower_buf[512];
    bool has_non_ascii = false;
    uint64_t h = HashLowerAscii64(key, len, lower_buf, has_non_ascii);
    if (has_non_ascii) {
        void* p = g_fn_token_lookup(reinterpret_cast<void*>(g_eu4_base + eu4::RVA_g_TokenMap), key);
        return p ? *reinterpret_cast<const int32_t*>(p) : 0;
    }

    const TokHashSlot* slots = tbl->slots;
    const char* arena = tbl->arena;
    uint32_t idx = static_cast<uint32_t>(h ^ (h >> 32)) & kTokHashMask;
    const size_t plen = (len < 12u) ? len : 12u;

    for (;;) {
        const TokHashSlot& sl = slots[idx];
        int32_t tid = sl.tok_id.load(std::memory_order_acquire);
        if (tid == 0) {
            if (tbl->incomplete.load(std::memory_order_acquire)) {
                void* p = g_fn_token_lookup(reinterpret_cast<void*>(g_eu4_base + eu4::RVA_g_TokenMap), key);
                return p ? *reinterpret_cast<const int32_t*>(p) : 0;
            }
            return 0;
        }
        if (sl.hash == h && sl.len == len && memcmp(sl.prefix, lower_buf, plen) == 0) {
            if (len <= 12u || memcmp(arena + sl.str_off, lower_buf, len) == 0) {
                return tid;
            }
        }
        idx = (idx + 1u) & kTokHashMask;
    }
}

__forceinline uint8_t MemStreamReadByte(const uint8_t* data, int32_t total,
                                        int32_t& pos, int32_t& line_num,
                                        uint8_t& last_char, uint8_t& put_back,
                                        bool& is_good) {
    if (last_char == 0x0Au) ++line_num;
    if (put_back != 0u) {
        put_back = 0u;
        is_good = (pos <= total);
        return last_char;
    }
    if (pos < total) {
        uint8_t c = data[pos++];
        last_char = c;
        is_good = true;
        return c;
    }
    ++pos;
    last_char = 0xFFu;
    is_good = false;
    return 0xFFu;
}

bool TryFastLexerGetNextToken(void* lexer_void, int32_t& out_ret, bool foreign_lex) {
    auto* lex = reinterpret_cast<uint8_t*>(lexer_void);
    if (lex[0x21C] == 1u) {
        lex[0x21C] = 0u;
        out_ret = *reinterpret_cast<int32_t*>(lex + 0x10);
        return true;
    }

    auto* stream = *reinterpret_cast<uint8_t**>(lex + 0x08);
    if (!stream) return false;
    if (*reinterpret_cast<const uintptr_t*>(stream) != (g_eu4_base + eu4::RVA_Vtbl_MemoryStream)) return false;
    if (stream[0x54] != 0u) return false;
    if (*reinterpret_cast<const int32_t*>(stream + 0x48) != 0) return false;
    if (*reinterpret_cast<const int32_t*>(stream + 0x50) != 0) return false;

    const auto* vec = *reinterpret_cast<const uint8_t* const* const*>(stream + 0x38);
    if (!vec) return false;
    const uint8_t* data = vec[0];
    const uint8_t* end  = vec[1];
    if (!data || end < data) return false;
    size_t span = static_cast<size_t>(end - data);
    if (span > 0x7FFFFFFFu) return false;
    int32_t total = static_cast<int32_t>(span);

    int32_t line_num  = *reinterpret_cast<int32_t*>(stream + 0x08);
    uint8_t last_char = stream[0x0C];
    uint8_t put_back  = stream[0x0D];
    int32_t pos       = *reinterpret_cast<int32_t*>(stream + 0x4C);
    if (pos < 0) return false;

    const bool use_avx2 = (g_isspace_is_ascii_std && g_simd_level == eu4_parser_simd::SimdLevel::Avx2);

    auto sync_stream = [&]() {
        *reinterpret_cast<int32_t*>(stream + 0x08) = line_num;
        stream[0x0C] = last_char;
        stream[0x0D] = put_back;
        *reinterpret_cast<int32_t*>(stream + 0x4C) = pos;
    };

    bool saw_comment = false;
    uint8_t comment_ch = '#';
restart_token:
    bool is_good = false;
    uint8_t c = MemStreamReadByte(data, total, pos, line_num, last_char, put_back, is_good);

    if (is_good && g_isspace_lut[c]) {
        if (use_avx2 && pos + 32 <= total) {
            if (last_char == 0x0Au) ++line_num;
            int32_t nl_add = 0;
            pos = eu4_parser_simd::SkipWhitespaceAvx2(data, pos, total, nl_add);
            line_num += nl_add;
            if (pos < total) {
                c = data[pos++];
                last_char = c;
                is_good = true;
                if (g_isspace_lut[c]) {
                    for (;;) {
                        if (last_char == 0x0Au) ++line_num;
                        if (pos < total) {
                            c = data[pos++];
                            last_char = c;
                            if (!g_isspace_lut[c]) { is_good = true; break; }
                        } else {
                            ++pos;
                            last_char = 0xFFu;
                            c = 0xFFu;
                            is_good = false;
                            break;
                        }
                    }
                }
            } else {
                ++pos;
                last_char = 0xFFu;
                c = 0xFFu;
                is_good = false;
            }
        } else {
            for (;;) {
                if (last_char == 0x0Au) ++line_num;
                if (pos < total) {
                    c = data[pos++];
                    last_char = c;
                    if (!g_isspace_lut[c]) { is_good = true; break; }
                } else {
                    ++pos;
                    last_char = 0xFFu;
                    c = 0xFFu;
                    is_good = false;
                    break;
                }
            }
        }
    }

    if (!is_good && c == 0xFFu) {
        if (saw_comment) {
            *reinterpret_cast<int32_t*>(lex + 0x14) = 9;
            lex[0x218] = 0u;
            reinterpret_cast<char*>(lex + 0x18)[0] = static_cast<char>(comment_ch);
            reinterpret_cast<char*>(lex + 0x18)[1] = '\0';
        }
        sync_stream();
        out_ret = 0;
        return true;
    }

    // Universal Unicode / CJK coexistence gate: ALWAYS fall back atomically on any non-ASCII
    // or control byte (< 0x20 or >= 0x7F) regardless of foreign_lex detection timing, so
    if (c < 0x20u || c >= 0x7Fu) {
        PARSER_HOT_INC(g_lexer_unicode_fallbacks);
        return false;
    }

    char* tok_buf = reinterpret_cast<char*>(lex + 0x18);
    uint8_t pt = g_punct_tok[c];
    if (pt != 0u) {
        if (pt == 0xFEu) {
            saw_comment = true;
            comment_ch  = c;
            if (pos < total) {
                int32_t nl_idx = -1;
                if (use_avx2 && pos + 32 <= total) {
                    nl_idx = eu4_parser_simd::FindNewlineAvx2(data, pos, total);
                } else {
                    const void* nl = memchr(data + pos, '\n', static_cast<size_t>(total - pos));
                    if (nl) nl_idx = static_cast<int32_t>(reinterpret_cast<const uint8_t*>(nl) - data);
                }
                if (nl_idx >= 0) {
                    pos = nl_idx + 1;
                    last_char = 0x0Au;
                } else {
                    pos = total + 1;
                    last_char = 0xFFu;
                }
            } else {
                ++pos;
                last_char = 0xFFu;
            }
            goto restart_token;
        }
        if (pt == 0xFFu) {
            int32_t start = pos;
            int32_t lim = (total < start + 511) ? total : (start + 511);
            int32_t p = start;
            if (use_avx2 && p + 32 <= lim) {
                p = eu4_parser_simd::ScanQuotedAvx2(data, p, lim, true);
            }
            while (p < lim) {
                uint8_t ch = data[p];
                if (ch == '"' || ch == '\\' || ch == '\n' || ch == 0u) break;
                if (ch < 0x20u || ch >= 0x7Fu) {
                    // Non-ASCII / control byte inside quoted string -> atomic fallback to native/CJK lexer!
                    PARSER_HOT_INC(g_lexer_unicode_fallbacks);
                    return false;
                }
                ++p;
            }
            if (p < lim && (data[p] < 0x20u || data[p] >= 0x7Fu)) {
                PARSER_HOT_INC(g_lexer_unicode_fallbacks);
                return false;
            }
            if (p < lim && data[p] == '"') {
                int32_t slen = p - start;
                if (slen > 0) memcpy(tok_buf, data + start, static_cast<size_t>(slen));
                tok_buf[slen] = '\0';
                *reinterpret_cast<int32_t*>(lex + 0x14) = 0x0F;
                lex[0x218] = 1u;
                pos = p + 1;
                last_char = '"';
                put_back = 0u;
                sync_stream();
                PARSER_HOT_INC(g_lexer_qstr_hits);
                out_ret = 1;
                return true;
            }
            if (foreign_lex) {
                PARSER_HOT_INC(g_lexer_unicode_fallbacks);
                return false;
            }
            tok_buf[0] = static_cast<char>(c);
            tok_buf[1] = '\0';
            *reinterpret_cast<int32_t*>(lex + 0x14) = 2;
            lex[0x218] = 0u;
            sync_stream();
            g_fn_quoted_str(stream, lex + 0x14);
            out_ret = 1;
            return true;
        }
        tok_buf[0] = static_cast<char>(c);
        tok_buf[1] = '\0';
        int32_t tok_id = (pt == 0xFDu) ? 0x1D3 : ((pt == 0xFCu) ? 0x1D4 : static_cast<int32_t>(pt));
        *reinterpret_cast<int32_t*>(lex + 0x14) = tok_id;
        lex[0x218] = 0u;
        sync_stream();
        out_ret = 1;
        return true;
    }

    // Identifier / number scan (scan before mutating lex so non-ASCII fallback stays 100% atomic!)
    int32_t id_start = pos;
    int32_t id_p = pos;
    bool has_nul = (c == 0x00u);
    uint8_t stop_c = 0u;

    if (use_avx2) {
        int32_t scan_lim = total;
        id_p = eu4_parser_simd::ScanIdentAvx2(data, id_p, scan_lim, true);
    }
    while (id_p < total) {
        uint8_t ch = data[id_p];
        if (g_isspace_lut[ch] || g_stop_lut[ch]) {
            stop_c = ch;
            break;
        }
        if (ch < 0x20u || ch >= 0x7Fu) {
            PARSER_HOT_INC(g_lexer_unicode_fallbacks);
            return false;
        }
        if (ch == 0x00u) has_nul = true;
        ++id_p;
    }

    if (id_p < total) {
        pos = id_p + 1;
        last_char = stop_c;
        if (g_stop_lut[stop_c]) {
            put_back = 1u;
        }
    } else {
        pos = total + 1;
        last_char = 0xFFu;
        stop_c = 0xFFu;
    }

    tok_buf[0] = static_cast<char>(c);
    uint32_t tail_len = static_cast<uint32_t>(id_p - id_start);
    uint32_t copy_len = (tail_len > 510u) ? 510u : tail_len;
    if (copy_len > 0) {
        memcpy(tok_buf + 1, data + id_start, copy_len);
    }
    uint32_t eff_len = 1u + copy_len;
    tok_buf[eff_len] = '\0';

    *reinterpret_cast<int32_t*>(lex + 0x14) = 0;
    lex[0x218] = 0u;
    sync_stream();

    uint32_t cstr_len = has_nul ? static_cast<uint32_t>(strlen(tok_buf)) : eff_len;
    uint8_t c0 = static_cast<uint8_t>(tok_buf[0]);
    int32_t tok_id = 0x0C;
    if ((c0 >= '0' && c0 <= '9') || c0 == '-') {
        tok_id = 0x0C;
    } else {
        int32_t found = 0;
        if (has_nul) {
            void* p = g_fn_token_lookup(reinterpret_cast<void*>(g_eu4_base + eu4::RVA_g_TokenMap), tok_buf);
            found = p ? *reinterpret_cast<const int32_t*>(p) : 0;
        } else {
            found = FastTokenLookupId(tok_buf, eff_len);
        }
        if (found != 0) {
            tok_id = found;
        } else {
            bool all_num = true;
            for (uint32_t i = 0; i < cstr_len; ++i) {
                uint8_t ch = static_cast<uint8_t>(tok_buf[i]);
                if (!((ch >= '0' && ch <= '9') || ch == '-' || ch == '.')) {
                    all_num = false;
                    break;
                }
            }
            tok_id = all_num ? 0x0C : 0x0F;
        }
    }

    *reinterpret_cast<int32_t*>(lex + 0x14) = tok_id;
    out_ret = (stop_c == 0xFFu) ? 0 : 1;
    return true;
}

struct LexVerifyGuard {
    LexVerifyGuard() { ++t_in_lex_verify; }
    ~LexVerifyGuard() { --t_in_lex_verify; }
};

__forceinline bool CheckForeignLexerActiveLazy() {
    uint32_t ep = eu4_compat::g_dll_load_epoch.load(std::memory_order_acquire);
    if (ep != g_last_probed_dll_epoch.load(std::memory_order_relaxed)) {
        eu4_compat::ProbeForeignLexerHooks(g_eu4_base);
        g_last_probed_dll_epoch.store(ep, std::memory_order_release);
    }
    return eu4_compat::g_foreign_lexer_hooked.load(std::memory_order_relaxed) ||
           eu4_compat::g_foreign_qstr_hooked.load(std::memory_order_relaxed);
}

__declspec(noinline) int32_t VerifyTextLexerGnt(void* lexer_void) {
    PARSER_HOT_INC(g_lexer_calls);
    if (!lexer_void) return g_orig_lexer_gnt(lexer_void);

    auto* lex = reinterpret_cast<uint8_t*>(lexer_void);
    auto* stream = *reinterpret_cast<uint8_t**>(lex + 0x08);
    if (!stream || *reinterpret_cast<const uintptr_t*>(stream) != (g_eu4_base + eu4::RVA_Vtbl_MemoryStream)) {
        LexVerifyGuard g;
        return g_orig_lexer_gnt(lexer_void);
    }

    int32_t s_line = *reinterpret_cast<int32_t*>(stream + 0x08);
    uint8_t s_last = stream[0x0C];
    uint8_t s_pb   = stream[0x0D];
    int32_t s_pos  = *reinterpret_cast<int32_t*>(stream + 0x4C);
    int32_t l_t10  = *reinterpret_cast<int32_t*>(lex + 0x10);
    int32_t l_t14  = *reinterpret_cast<int32_t*>(lex + 0x14);
    uint8_t l_218  = lex[0x218];
    uint8_t l_21c  = lex[0x21C];
    char    l_buf_save[512];
    memcpy(l_buf_save, lex + 0x18, 512);

    bool foreign_lex = CheckForeignLexerActiveLazy();
    int32_t fast_ret = 0;
    if (!TryFastLexerGetNextToken(lexer_void, fast_ret, foreign_lex)) {
        LexVerifyGuard g;
        return g_orig_lexer_gnt(lexer_void);
    }
    PARSER_HOT_INC(g_lexer_fast_hits);

    int32_t f_line = *reinterpret_cast<int32_t*>(stream + 0x08);
    uint8_t f_last = stream[0x0C];
    uint8_t f_pb   = stream[0x0D];
    int32_t f_pos  = *reinterpret_cast<int32_t*>(stream + 0x4C);
    int32_t f_t14  = *reinterpret_cast<int32_t*>(lex + 0x14);
    uint8_t f_218  = lex[0x218];
    uint8_t f_21c  = lex[0x21C];
    char    f_buf[512];
    memcpy(f_buf, lex + 0x18, 512);

    *reinterpret_cast<int32_t*>(stream + 0x08) = s_line;
    stream[0x0C] = s_last;
    stream[0x0D] = s_pb;
    *reinterpret_cast<int32_t*>(stream + 0x4C) = s_pos;
    *reinterpret_cast<int32_t*>(lex + 0x10) = l_t10;
    *reinterpret_cast<int32_t*>(lex + 0x14) = l_t14;
    lex[0x218] = l_218;
    lex[0x21C] = l_21c;
    memcpy(lex + 0x18, l_buf_save, 512);

    int32_t orig_ret = 0;
    {
        LexVerifyGuard g;
        orig_ret = g_orig_lexer_gnt(lexer_void);
    }

    int32_t o_line = *reinterpret_cast<int32_t*>(stream + 0x08);
    uint8_t o_last = stream[0x0C];
    uint8_t o_pb   = stream[0x0D];
    int32_t o_pos  = *reinterpret_cast<int32_t*>(stream + 0x4C);
    int32_t o_t14  = *reinterpret_cast<int32_t*>(lex + 0x14);
    uint8_t o_218  = lex[0x218];
    uint8_t o_21c  = lex[0x21C];
    const char* o_buf = reinterpret_cast<const char*>(lex + 0x18);

    PARSER_HOT_INC(g_tok_verified);
    bool buf_ok = (orig_ret == 0 && o_t14 == l_t14) || (strcmp(f_buf, o_buf) == 0);
    bool last_ok = (f_last == o_last) || (f_pb == 0 && o_pb == 0 && f_last != 0x0A && o_last != 0x0A);
    if (fast_ret != orig_ret || f_t14 != o_t14 || f_pos != o_pos ||
        f_line != o_line || f_pb != o_pb || !last_ok || f_218 != o_218 || f_21c != o_21c || !buf_ok) {
        g_tok_mismatches.fetch_add(1, std::memory_order_relaxed);
        uint32_t n = g_tok_mismatch_logged.fetch_add(1, std::memory_order_relaxed) + 1;
        if (n <= 32) {
            const auto* vec = *reinterpret_cast<const uint8_t* const* const*>(stream + 0x38);
            unsigned b0 = 0x100u;
            int32_t tot = -1;
            if (vec && vec[0] && vec[1] >= vec[0]) {
                tot = static_cast<int32_t>(vec[1] - vec[0]);
                if (s_pos >= 0 && s_pos < tot) b0 = static_cast<unsigned>(vec[0][s_pos]);
            }
            char msg[360];
            sprintf_s(msg, "[LEXER_VERIFY MISMATCH #%u] ret=%d/%d tok=%d/%d spos=%d/%d pos=%d/%d b0=%02X line=%d/%d pb=%u/%u last=%02X/%02X q=%u/%u f='%.*s' o='%.*s'",
                      n, fast_ret, orig_ret, f_t14, o_t14, s_pos, tot, f_pos, o_pos, b0, f_line, o_line,
                      static_cast<unsigned>(f_pb), static_cast<unsigned>(o_pb),
                      static_cast<unsigned>(f_last), static_cast<unsigned>(o_last),
                      static_cast<unsigned>(f_218), static_cast<unsigned>(o_218),
                      24, f_buf, 24, o_buf);
            AppendLog(msg);
        }
    }
    return orig_ret;
}

int32_t __fastcall DetourTextLexerGnt(void* lexer_void) {
    if (t_in_lex_verify > 0) return g_orig_lexer_gnt(lexer_void);
    if (g_cfg.verify_parser) return VerifyTextLexerGnt(lexer_void);

    PARSER_HOT_INC(g_lexer_calls);
    if (!lexer_void) return g_orig_lexer_gnt(lexer_void);
    bool foreign_lex = CheckForeignLexerActiveLazy();
    int32_t fast_ret = 0;
    if (TryFastLexerGetNextToken(lexer_void, fast_ret, foreign_lex)) {
        PARSER_HOT_INC(g_lexer_fast_hits);
        return fast_ret;
    }
    return g_orig_lexer_gnt(lexer_void);
}

bool __fastcall DetourReadFixedPoint(const void* token, int32_t* out_val) {
    PARSER_HOT_INC(g_fixed_calls);
    if (!token || !out_val) return g_orig_read_fixed(token, out_val);
    const char* s = reinterpret_cast<const char*>(token) + 4;

    int32_t fast_val = 0;
    bool fast_ok = FastParseFixedPointAscii(s, fast_val);

    if (g_cfg.verify_parser) {
        if (fast_ok) {
            PARSER_HOT_INC(g_fixed_fast_hits);
            int32_t orig_val = 0x5A5A5A5A;
            bool orig_ok = g_orig_read_fixed(token, &orig_val);
            PARSER_HOT_INC(g_fixed_verified);
            if (!orig_ok || fast_val != orig_val) {
                g_fixed_mismatches.fetch_add(1, std::memory_order_relaxed);
                uint32_t n = g_fixed_mismatch_logged.fetch_add(1, std::memory_order_relaxed) + 1;
                if (n <= 32) {
                    char msg[200];
                    sprintf_s(msg, "[FIXED_VERIFY MISMATCH #%u] s='%.*s' fast=%d orig_ok=%d orig=%d",
                              n, 32, s, fast_val, orig_ok ? 1 : 0, orig_val);
                    AppendLog(msg);
                }
            }
            if (orig_ok) *out_val = orig_val;
            return orig_ok;
        }
        return g_orig_read_fixed(token, out_val);
    }

    if (fast_ok) {
        PARSER_HOT_INC(g_fixed_fast_hits);
        *out_val = fast_val;
        return true;
    }
    return g_orig_read_fixed(token, out_val);
}

void InitEu4DirLower() {
    char path[MAX_PATH]{};
    DWORD n = GetModuleFileNameA(nullptr, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return;
    char* slash = strrchr(path, '\\');
    if (!slash) return;
    *(slash + 1) = '\0';
    g_eu4_dir_lower.clear();
    g_eu4_dir_lower.reserve(strlen(path));
    for (const char* p = path; *p; ++p) {
        uint8_t c = static_cast<uint8_t>(*p);
        if (c == '/') c = '\\';
        if (c >= 'A' && c <= 'Z') c = static_cast<uint8_t>(c + 32);
        g_eu4_dir_lower.push_back(static_cast<char>(c));
    }

    g_userdir_lower.clear();
    std::string ud_txt = std::string(path) + "userdir.txt";
    HANDLE hf = CreateFileA(ud_txt.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
        char raw[260]{};
        DWORD rd = 0;
        if (ReadFile(hf, raw, sizeof(raw) - 1, &rd, nullptr) && rd > 0) {
            raw[rd] = '\0';
            char* nl = strpbrk(raw, "\r\n");
            if (nl) *nl = '\0';
            const char* s = raw;
            if (static_cast<uint8_t>(s[0]) == 0xEF && static_cast<uint8_t>(s[1]) == 0xBB && static_cast<uint8_t>(s[2]) == 0xBF) {
                s += 3;
            }
            while (*s == ' ' || *s == '\t' || *s == '"') ++s;
            size_t slen = strlen(s);
            while (slen > 0 && (s[slen - 1] == ' ' || s[slen - 1] == '\t' || s[slen - 1] == '"' || s[slen - 1] == '/' || s[slen - 1] == '\\')) --slen;
            if (slen > 0) {
                std::string cand;
                if (slen >= 2 && s[1] == ':') {
                    cand.assign(s, slen);
                } else if (s[0] == '.' && (slen == 1 || s[1] == '/' || s[1] == '\\')) {
                    cand = g_eu4_dir_lower + (slen > 2 ? std::string(s + 2, slen - 2) : std::string());
                } else {
                    cand = g_eu4_dir_lower + std::string(s, slen);
                }
                bool prev_sep = false;
                for (char ch : cand) {
                    uint8_t c = static_cast<uint8_t>(ch);
                    if (c == '/' || c == '\\') {
                        if (prev_sep) continue;
                        c = '\\';
                        prev_sep = true;
                    } else {
                        prev_sep = false;
                        if (c >= 'A' && c <= 'Z') c = static_cast<uint8_t>(c + 32);
                    }
                    g_userdir_lower.push_back(static_cast<char>(c));
                }
                if (!g_userdir_lower.empty() && g_userdir_lower.back() != '\\') {
                    g_userdir_lower.push_back('\\');
                }
            }
        }
        CloseHandle(hf);
    }
}

bool HasPathSeg(const char* norm, size_t nlen, const char* seg) {
    size_t slen = strlen(seg);
    const char* p = norm;
    while ((p = strchr(p, '\\')) != nullptr) {
        size_t rem = nlen - static_cast<size_t>((p + 1) - norm);
        if (rem >= slen && memcmp(p + 1, seg, slen) == 0) {
            if (rem == slen || p[1 + slen] == '\\') return true;
        }
        ++p;
    }
    return false;
}

bool IsAllowedUserSubdir(const char* sub) {
    static constexpr const char* kRoSubdirs[] = {
        "mod\\", "common\\", "interface\\", "history\\", "events\\",
        "decisions\\", "missions\\", "localisation\\",
        "music\\", "sound\\", "dlc\\", "tutorial\\",
        "customizable_localization\\", "scripted_effects\\", "scripted_triggers\\",
        "fonts\\", "hints\\", "loadingscreens\\"
    };
    for (const char* prefix : kRoSubdirs) {
        size_t plen_k = strlen(prefix);
        if (strncmp(sub, prefix, plen_k) == 0) return true;
    }
    return false;
}

bool NormalizeAndCheckVfsPathStack(const char* fname,
                                   char (&norm)[260], char (&orig)[260],
                                   std::string_view& out_parent_lower,
                                   std::string_view& out_parent_orig,
                                   std::string_view& out_base_lower) {
    if (!fname) return false;
    size_t nlen = 0;
    bool prev_sep = false;
    for (const char* p = fname; *p; ++p) {
        uint8_t c = static_cast<uint8_t>(*p);
        if (c >= 0x80u || c < 0x20u) return false;
        if (c == '*' || c == '?') return false;
        if (c == ':' && nlen != 1u) return false;
        uint8_t lc = c;
        if (c == '/' || c == '\\') {
            if (prev_sep) continue;
            c = '\\';
            lc = '\\';
            prev_sep = true;
        } else {
            prev_sep = false;
            if (lc >= 'A' && lc <= 'Z') lc = static_cast<uint8_t>(lc + 32);
        }
        if (nlen >= 245u) return false;
        orig[nlen] = static_cast<char>(c);
        norm[nlen] = static_cast<char>(lc);
        ++nlen;
    }
    while (nlen > 3u && norm[nlen - 1] == '\\') --nlen;
    if (nlen < 4u) return false;
    if (!(norm[0] >= 'a' && norm[0] <= 'z' && norm[1] == ':' && norm[2] == '\\')) return false;
    norm[nlen] = '\0';
    orig[nlen] = '\0';

    if (strstr(norm, "\\..") || strstr(norm, "\\.\\") || strchr(norm, '~')) return false;

    static constexpr const char* kDenySegs[] = {
        "logs", "save games", "shadercache", "dumps", "screenshots",
        "map\\cache", "cache", "gfx\\fonts", "eu4-unicode", "plugins",
        "pdx_online_assets", "crashes", "pops_filestorage"
    };
    for (const char* seg : kDenySegs) {
        if (HasPathSeg(norm, nlen, seg)) return false;
    }
    if (strstr(norm, "flagfiles") || strstr(norm, "settings.txt") ||
        strstr(norm, "dlc_load.json") || strstr(norm, "pdx_settings") ||
        strstr(norm, "dlc_signature") || strstr(norm, ".eu4") ||
        strstr(norm, ".fnt") || strstr(norm, ".log") ||
        strstr(norm, ".json") || strstr(norm, ".sqlite")) {
        return false;
    }

    bool allowed = false;
    if (!g_userdir_lower.empty()) {
        size_t ulen = g_userdir_lower.size();
        if (nlen + 1 == ulen && memcmp(norm, g_userdir_lower.data(), nlen) == 0) {
            return false;
        }
        if (nlen >= ulen && memcmp(norm, g_userdir_lower.data(), ulen) == 0) {
            if (!IsAllowedUserSubdir(norm + ulen)) return false;
            allowed = true;
        }
    }
    if (!allowed) {
        if (!g_eu4_dir_lower.empty() && nlen >= g_eu4_dir_lower.size() &&
            memcmp(norm, g_eu4_dir_lower.data(), g_eu4_dir_lower.size()) == 0) {
            allowed = true;
        } else if (strstr(norm, "\\workshop\\content\\236850\\") ||
                   strstr(norm, "\\europa universalis iv\\mod\\")) {
            allowed = true;
        } else if (const char* uroot = strstr(norm, "\\europa universalis iv\\")) {
            allowed = IsAllowedUserSubdir(uroot + 23);
        }
    }
    if (!allowed) return false;

    const char* last_sep = strrchr(norm, '\\');
    if (!last_sep || last_sep <= norm + 2) return false;
    size_t plen = static_cast<size_t>(last_sep - norm);
    const char* bptr = last_sep + 1;
    size_t blen = nlen - plen - 1;
    if (blen == 0u || bptr[blen - 1] == '.' || bptr[blen - 1] == ' ') return false;

    out_parent_lower = std::string_view(norm, plen);
    out_parent_orig  = std::string_view(orig, plen);
    out_base_lower   = std::string_view(bptr, blen);
    return true;
}

__forceinline int64_t FastFileTimeToUnix(const FILETIME& ft) {
    uint64_t ticks = (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    constexpr uint64_t kUnixEpochTicks = 116444736000000000ULL;
    if (ticks >= kUnixEpochTicks) {
        return static_cast<int64_t>((ticks - kUnixEpochTicks) / 10000000ULL);
    }
    return g_fn_physfs_ft_to_unix ? g_fn_physfs_ft_to_unix(&ft) : -1;
}

CachedDir* ScanDirectoryOneShot(std::string_view parent_orig, bool& out_can_cache) {
    out_can_cache = false;
    wchar_t wpat[280];
    if (parent_orig.size() + 3 >= 275) return nullptr;
    for (size_t i = 0; i < parent_orig.size(); ++i) {
        wpat[i] = static_cast<wchar_t>(static_cast<uint8_t>(parent_orig[i]));
    }
    size_t wn = parent_orig.size();
    wpat[wn++] = L'\\';
    wpat[wn++] = L'*';
    wpat[wn]   = L'\0';

    WIN32_FIND_DATAW ffd{};
    HANDLE h = FindFirstFileExW(wpat, FindExInfoBasic, &ffd, FindExSearchNameMatch,
                                nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            auto* d = new CachedDir();
            d->exists = false;
            out_can_cache = true;
            return d;
        }
        return nullptr;
    }

    auto* d = new CachedDir();
    d->exists = true;
    d->entries.reserve(64);
    do {
        const wchar_t* nm = ffd.cFileName;
        if (nm[0] == L'.' && (nm[1] == L'\0' || (nm[1] == L'.' && nm[2] == L'\0'))) continue;
        char ascii_lower[260];
        size_t alen = 0;
        bool pure_ascii = true;
        for (const wchar_t* wp = nm; *wp; ++wp) {
            wchar_t wc = *wp;
            if (wc >= 0x80u || alen >= 255u) { pure_ascii = false; break; }
            uint8_t c = static_cast<uint8_t>(wc);
            if (c >= 'A' && c <= 'Z') c = static_cast<uint8_t>(c + 32);
            ascii_lower[alen++] = static_cast<char>(c);
        }
        if (!pure_ascii || alen == 0u) continue;
        ascii_lower[alen] = '\0';

        CachedFileEntry fe{};
        fe.attrs     = ffd.dwFileAttributes;
        fe.filesize  = (static_cast<int64_t>(ffd.nFileSizeHigh) << 32) | static_cast<int64_t>(ffd.nFileSizeLow);
        fe.ft_create = ffd.ftCreationTime;
        fe.ft_access = ffd.ftLastAccessTime;
        fe.ft_write  = ffd.ftLastWriteTime;
        auto ins = d->entries.emplace(std::string(ascii_lower, alen), fe);
        if (!ins.second) {
            d->has_case_collision = true;
        }
    } while (FindNextFileW(h, &ffd));
    FindClose(h);

    out_can_cache = true;
    return d;
}

bool TryFastPhysfsStat(const char* fname, PhysfsStat* st, int& out_ret, bool& out_is_neg, uint32_t& out_win_err) {
    out_is_neg = false;
    out_win_err = ERROR_FILE_NOT_FOUND;
    if (!st) return false;

    char norm[260], orig[260];
    std::string_view parent_lower, parent_orig, base;
    if (!NormalizeAndCheckVfsPathStack(fname, norm, orig, parent_lower, parent_orig, base)) return false;

    // Hold shared lock across lookup + entry read so post-startup reclaim can safely delete CachedDirs!
    AcquireSRWLockShared(&g_vfs_lock);
    if (g_vfs_startup_done.load(std::memory_order_acquire)) {
        ReleaseSRWLockShared(&g_vfs_lock);
        return false;
    }
    CachedDir* dir = nullptr;
    auto it = g_vfs_dir_cache.find(parent_lower);
    if (it != g_vfs_dir_cache.end()) dir = it->second;

    if (!dir) {
        ReleaseSRWLockShared(&g_vfs_lock);
        bool can_cache = false;
        CachedDir* scanned = ScanDirectoryOneShot(parent_orig, can_cache);
        if (!can_cache || !scanned) return false;

        AcquireSRWLockExclusive(&g_vfs_lock);
        if (g_vfs_startup_done.load(std::memory_order_acquire)) {
            ReleaseSRWLockExclusive(&g_vfs_lock);
            delete scanned;
            return false;
        }
        auto ins = g_vfs_dir_cache.emplace(std::string(parent_lower), scanned);
        if (ins.second) {
            dir = scanned;
            g_vfs_dirs_cached.fetch_add(1, std::memory_order_relaxed);
        } else {
            dir = ins.first->second;
            delete scanned;
        }
        // Answer directly under exclusive lock (rare cache-miss path)
        bool answered = false;
        if (!dir->has_case_collision) {
            if (!dir->exists) {
                out_ret = 0; out_is_neg = true; out_win_err = ERROR_PATH_NOT_FOUND; answered = true;
            } else {
                auto fit = dir->entries.find(base);
                if (fit == dir->entries.end()) {
                    out_ret = 0; out_is_neg = true; out_win_err = ERROR_FILE_NOT_FOUND; answered = true;
                } else if ((fit->second.attrs & FILE_ATTRIBUTE_REPARSE_POINT) == 0) {
                    const CachedFileEntry& fe = fit->second;
                    st->modtime    = FastFileTimeToUnix(fe.ft_write);
                    st->createtime = FastFileTimeToUnix(fe.ft_create);
                    st->accesstime = FastFileTimeToUnix(fe.ft_access);
                    st->readonly   = (fe.attrs & FILE_ATTRIBUTE_READONLY) ? 1 : 0;
                    if (fe.attrs & FILE_ATTRIBUTE_DIRECTORY) { st->filesize = 0; st->filetype = 1; }
                    else if (fe.attrs & 0x1040u)             { st->filesize = fe.filesize; st->filetype = 3; }
                    else                                     { st->filesize = fe.filesize; st->filetype = 0; }
                    out_ret = 1;
                    answered = true;
                }
            }
        }
        ReleaseSRWLockExclusive(&g_vfs_lock);
        return answered;
    }

    // Fast path under shared lock (0 heap allocations!)
    if (dir->has_case_collision) {
        ReleaseSRWLockShared(&g_vfs_lock);
        return false;
    }
    if (!dir->exists) {
        ReleaseSRWLockShared(&g_vfs_lock);
        out_ret = 0;
        out_is_neg = true;
        out_win_err = ERROR_PATH_NOT_FOUND;
        return true;
    }
    auto fit = dir->entries.find(base);
    if (fit == dir->entries.end()) {
        ReleaseSRWLockShared(&g_vfs_lock);
        out_ret = 0;
        out_is_neg = true;
        out_win_err = ERROR_FILE_NOT_FOUND;
        return true;
    }

    const CachedFileEntry fe = fit->second;
    ReleaseSRWLockShared(&g_vfs_lock);

    if (fe.attrs & FILE_ATTRIBUTE_REPARSE_POINT) {
        return false;
    }

    st->modtime    = FastFileTimeToUnix(fe.ft_write);
    st->createtime = FastFileTimeToUnix(fe.ft_create);
    st->accesstime = FastFileTimeToUnix(fe.ft_access);
    st->readonly   = (fe.attrs & FILE_ATTRIBUTE_READONLY) ? 1 : 0;
    if (fe.attrs & FILE_ATTRIBUTE_DIRECTORY) {
        st->filesize = 0;
        st->filetype = 1;
    } else if (fe.attrs & 0x1040u) {
        st->filesize = fe.filesize;
        st->filetype = 3;
    } else {
        st->filesize = fe.filesize;
        st->filetype = 0;
    }
    out_ret = 1;
    return true;
}

int __fastcall DetourPhysfsPlatformStat(const char* fname, PhysfsStat* st, int follow_sym) {
    if (g_vfs_startup_done.load(std::memory_order_relaxed)) {
        return g_orig_physfs_stat(fname, st, follow_sym);
    }
    PARSER_HOT_INC(g_vfs_calls);

    PhysfsStat fast_st{};
    int fast_ret = 0;
    bool is_neg = false;
    uint32_t win_err = ERROR_FILE_NOT_FOUND;

    if (g_cfg.verify_parser) {
        if (TryFastPhysfsStat(fname, &fast_st, fast_ret, is_neg, win_err)) {
            PARSER_HOT_INC(g_vfs_fast_hits);
            if (is_neg) PARSER_HOT_INC(g_vfs_neg_hits);

            PhysfsStat orig_st{};
            int orig_ret = g_orig_physfs_stat(fname, &orig_st, follow_sym);
            PARSER_HOT_INC(g_vfs_verified);

            bool ok = (fast_ret == orig_ret);
            if (ok && orig_ret != 0) {
                ok = (fast_st.filesize   == orig_st.filesize &&
                      fast_st.modtime    == orig_st.modtime &&
                      fast_st.createtime == orig_st.createtime &&
                      fast_st.filetype   == orig_st.filetype &&
                      fast_st.readonly   == orig_st.readonly);
            }
            if (!ok) {
                g_vfs_mismatches.fetch_add(1, std::memory_order_relaxed);
                uint32_t n = g_vfs_mismatch_logged.fetch_add(1, std::memory_order_relaxed) + 1;
                if (n <= 32) {
                    char msg[360];
                    sprintf_s(msg, "[VFS_VERIFY MISMATCH #%u] ret=%d/%d sz=%lld/%lld type=%d/%d ro=%d/%d mt=%lld/%lld p='%.*s'",
                              n, fast_ret, orig_ret,
                              static_cast<long long>(fast_st.filesize), static_cast<long long>(orig_st.filesize),
                              fast_st.filetype, orig_st.filetype,
                              fast_st.readonly, orig_st.readonly,
                              static_cast<long long>(fast_st.modtime), static_cast<long long>(orig_st.modtime),
                              120, fname ? fname : "");
                    AppendLog(msg);
                }
            }
            if (orig_ret != 0 && st) *st = orig_st;
            return orig_ret;
        }
        return g_orig_physfs_stat(fname, st, follow_sym);
    }

    if (TryFastPhysfsStat(fname, st, fast_ret, is_neg, win_err)) {
        PARSER_HOT_INC(g_vfs_fast_hits);
        if (is_neg) {
            PARSER_HOT_INC(g_vfs_neg_hits);
            SetLastError(win_err);
            int32_t perr = g_fn_physfs_win_err(win_err);
            if (perr != 0) g_fn_physfs_set_err(perr);
        }
        return fast_ret;
    }
    return g_orig_physfs_stat(fname, st, follow_sym);
}

void InvalidateVfsDirForPath(const char* fname) {
    if (!fname || g_vfs_startup_done.load(std::memory_order_relaxed)) return;
    char norm[260], orig[260];
    std::string_view parent_lower, parent_orig, base;
    if (!NormalizeAndCheckVfsPathStack(fname, norm, orig, parent_lower, parent_orig, base)) return;

    AcquireSRWLockExclusive(&g_vfs_lock);
    if (!g_vfs_startup_done.load(std::memory_order_relaxed)) {
        auto it = g_vfs_dir_cache.find(parent_lower);
        if (it != g_vfs_dir_cache.end()) {
            delete it->second;
            g_vfs_dir_cache.erase(it);
        }
    }
    ReleaseSRWLockExclusive(&g_vfs_lock);
}

// P5A __PHYSFS_platformDelete (0x1A05860) cache-coherent invalidator &
// __PHYSFS_platformOpenRead (0x1A06840) fast path.
int __fastcall DetourPhysfsPlatformDelete(const char* fname) {
    InvalidateVfsDirForPath(fname);
    return g_orig_physfs_exists(fname);
}

HANDLE __fastcall DetourPhysfsPlatformOpenRead(const char* fname, DWORD access, DWORD creation) {
    // Any write/create open invalidates cached parent directory before forwarding to PhysFS!
    if (fname && (access != GENERIC_READ || creation != OPEN_EXISTING)) {
        InvalidateVfsDirForPath(fname);
        return g_orig_physfs_open(fname, access, creation);
    }
    if (g_vfs_startup_done.load(std::memory_order_relaxed) || !fname) {
        return g_orig_physfs_open(fname, access, creation);
    }

    PhysfsStat fast_st{};
    int fast_ret = 0;
    bool is_neg = false;
    uint32_t win_err = ERROR_FILE_NOT_FOUND;
    if (TryFastPhysfsStat(fname, &fast_st, fast_ret, is_neg, win_err)) {
        PARSER_HOT_INC(g_vfs_fast_hits);
        if (is_neg) {
            PARSER_HOT_INC(g_vfs_neg_hits);
            SetLastError(win_err);
            int32_t perr = g_fn_physfs_win_err(win_err);
            if (perr != 0) g_fn_physfs_set_err(perr);
            return INVALID_HANDLE_VALUE; // Verified at 0x1A0694A: mov rax, -1
        }
        if (fast_st.filetype == 0) {
            wchar_t wpath[280];
            size_t len = 0;
            bool ok_ascii = true;
            for (; fname[len] != '\0'; ++len) {
                uint8_t c = static_cast<uint8_t>(fname[len]);
                if (c >= 0x80u || len >= 255u) { ok_ascii = false; break; }
                wpath[len] = (c == '/') ? L'\\' : static_cast<wchar_t>(c);
            }
            if (ok_ascii && len > 0) {
                wpath[len] = L'\0';
                HANDLE h = CreateFileW(
                    wpath,
                    GENERIC_READ,
                    FILE_SHARE_READ | FILE_SHARE_WRITE,
                    nullptr,
                    OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
                    nullptr);
                if (h != INVALID_HANDLE_VALUE) {
                    return h;
                }
            }
        }
    }
    return g_orig_physfs_open(fname, access, creation);
}

// P5C CVersion::CalcChecksum_HashFile (0x171E330) AVX2 zero-copy CRLF
int64_t __fastcall DetourCalcChecksumHashFile(void** file_ptr, void* hasher) {
    if (!file_ptr || !*file_ptr || !hasher || !g_fn_physfs_read_bytes || !g_fn_md5_update) {
        return g_orig_checksum_hash(file_ptr, hasher);
    }

    void* physfs_file = *reinterpret_cast<void**>(*file_ptr);
    if (!physfs_file) {
        return g_orig_checksum_hash(file_ptr, hasher);
    }
    void* md5_ctx = reinterpret_cast<uint8_t*>(hasher) + 0x80;

    constexpr uint32_t kChunkBytes = 512u * 1024u;
    thread_local std::vector<uint8_t> raw_buf;
    thread_local std::vector<uint8_t> norm_buf;
    if (raw_buf.size() < kChunkBytes) {
        raw_buf.resize(kChunkBytes);
        norm_buf.resize(kChunkBytes + 4u);
    }

    const bool use_avx2 = (g_simd_level == eu4_parser_simd::SimdLevel::Avx2);
    int64_t total_bytes = 0;
    bool carry_cr = false;

    for (;;) {
        int64_t n = g_fn_physfs_read_bytes(physfs_file, raw_buf.data(), 1u, kChunkBytes);
        if (n <= 0) break;

        size_t chunk_len = static_cast<size_t>(n);
        if (use_avx2) {
            size_t out_len = eu4_parser_simd::NormalizeCrLfAvx2(raw_buf.data(), chunk_len, norm_buf.data(), carry_cr);
            if (out_len == static_cast<size_t>(-1)) {
                g_fn_md5_update(md5_ctx, raw_buf.data(), static_cast<uint32_t>(chunk_len));
                total_bytes += static_cast<int64_t>(chunk_len);
            } else if (out_len > 0) {
                g_fn_md5_update(md5_ctx, norm_buf.data(), static_cast<uint32_t>(out_len));
                total_bytes += static_cast<int64_t>(out_len);
            }
        } else {
            size_t out_len = eu4_parser_simd::NormalizeCrLfScalar(raw_buf.data(), chunk_len, norm_buf.data(), carry_cr);
            if (out_len > 0) {
                g_fn_md5_update(md5_ctx, norm_buf.data(), static_cast<uint32_t>(out_len));
                total_bytes += static_cast<int64_t>(out_len);
            }
        }
    }

    if (carry_cr) {
        const uint8_t cr = 0x0Du;
        g_fn_md5_update(md5_ctx, &cr, 1u);
        total_bytes += 1;
    }

    return total_bytes;
}

struct PrehashedMetaArg {
    uint64_t    hash;
    const char* name_ptr;
    size_t      name_len;
    const char* val_ptr;
    size_t      val_cstr_len;
};

bool TryFastMetaCond(const void* meta_void, const eu4::MsvcString* src_str, const void* args_vec, std::string& out_buf) {
    if (!meta_void || !src_str || !args_vec) return false;
    const auto* meta = reinterpret_cast<const uint8_t*>(meta_void);
    int32_t count = *reinterpret_cast<const int32_t*>(meta + 0x84);
    if (count <= 0) return false;
    const auto* entries = *reinterpret_cast<const MetaCondEntry* const*>(meta + 0x78);
    if (!entries) return false;

    const char* src = src_str->c_str();
    size_t src_len = src_str->size;
    if (memchr(src, 0, src_len) != nullptr) return false;

    int32_t prev_end = 0;
    size_t est_len = src_len;
    for (int32_t i = 0; i < count; ++i) {
        int32_t s = entries[i].start;
        int32_t e = entries[i].end;
        if (s < prev_end || e < s || static_cast<size_t>(e) > src_len) return false;
        prev_end = e;
        est_len += entries[i].replacement.size;
    }

    const auto* av = reinterpret_cast<const uint8_t*>(args_vec);
    int32_t arg_cnt = *reinterpret_cast<const int32_t*>(av + 0x14);
    if (arg_cnt < 0) return false;
    const auto* args = (arg_cnt > 0) ? *reinterpret_cast<const MetaArgPair* const*>(av + 0x08) : nullptr;
    if (arg_cnt > 0 && !args) return false;

    PrehashedMetaArg pargs[64];
    bool use_prehash = (arg_cnt > 0 && arg_cnt <= 64);
    if (use_prehash) {
        for (int32_t j = 0; j < arg_cnt; ++j) {
            const char* np = args[j].name.c_str();
            size_t nl = args[j].name.size;
            pargs[j].name_ptr = np;
            pargs[j].name_len = nl;
            pargs[j].hash     = HashStringView64(std::string_view(np, nl));
        }
    }

    out_buf.clear();
    if (out_buf.capacity() < est_len) out_buf.reserve(est_len);

    size_t pos = 0;
    for (int32_t i = 0; i < count; ++i) {
        const auto& en = entries[i];
        size_t s = static_cast<size_t>(en.start);
        size_t e = static_cast<size_t>(en.end);
        if (s > pos) out_buf.append(src + pos, s - pos);

        bool found = false;
        const char* kptr = en.key.c_str();
        size_t klen = en.key.size;
        if (use_prehash) {
            uint64_t kh = HashStringView64(std::string_view(kptr, klen));
            for (int32_t j = 0; j < arg_cnt; ++j) {
                if (pargs[j].hash == kh && pargs[j].name_len == klen && memcmp(pargs[j].name_ptr, kptr, klen) == 0) {
                    found = true;
                    break;
                }
            }
        } else {
            for (int32_t j = 0; j < arg_cnt; ++j) {
                if (args[j].name.size == klen && memcmp(args[j].name.c_str(), kptr, klen) == 0) {
                    found = true;
                    break;
                }
            }
        }
        if (en.invert_flag != (found ? 1u : 0u)) {
            const char* rptr = en.replacement.c_str();
            size_t rlen = en.replacement.size;
            if (rlen > 0) {
                if (memchr(rptr, 0, rlen) != nullptr) return false;
                out_buf.append(rptr, rlen);
            }
        }
        pos = e;
    }
    if (src_len > pos) out_buf.append(src + pos, src_len - pos);
    return true;
}

void __fastcall DetourMetaCond(const void* meta_void, eu4::MsvcString* out_str, const void* args_vec) {
    PARSER_HOT_INC(g_meta_calls);
    if (!meta_void || !out_str || !args_vec) {
        g_orig_meta_cond(meta_void, out_str, args_vec);
        return;
    }
    thread_local std::string tl_meta_buf;
    if (!TryFastMetaCond(meta_void, out_str, args_vec, tl_meta_buf)) {
        g_orig_meta_cond(meta_void, out_str, args_vec);
        return;
    }
    PARSER_HOT_INC(g_meta_fast_hits);

    if (g_cfg.verify_parser) {
        g_orig_meta_cond(meta_void, out_str, args_vec);
        PARSER_HOT_INC(g_meta_verified);
        if (out_str->size != tl_meta_buf.size() ||
            memcmp(out_str->c_str(), tl_meta_buf.data(), tl_meta_buf.size()) != 0) {
            g_meta_mismatches.fetch_add(1, std::memory_order_relaxed);
            uint32_t n = g_meta_mismatch_logged.fetch_add(1, std::memory_order_relaxed) + 1;
            if (n <= 16) {
                char msg[240];
                sprintf_s(msg, "[META_COND MISMATCH #%u] fast_len=%zu orig_len=%zu",
                          n, tl_meta_buf.size(), out_str->size);
                AppendLog(msg);
            }
        }
        return;
    }

    g_fn_str_assign(out_str, tl_meta_buf.data(), tl_meta_buf.size());
}

bool TryFastMetaParam(const eu4::MsvcString* src_str, const void* args_vec, const void* params_vec, std::string& out_buf) {
    if (!src_str || !args_vec || !params_vec) return false;
    const auto* pv = reinterpret_cast<const uint8_t*>(params_vec);
    int32_t count = *reinterpret_cast<const int32_t*>(pv + 0x14);
    if (count <= 0) return false;
    const auto* entries = *reinterpret_cast<const MetaParamEntry* const*>(pv + 0x08);
    if (!entries) return false;

    const char* src = src_str->c_str();
    size_t src_len = src_str->size;
    if (memchr(src, 0, src_len) != nullptr) return false;

    int32_t prev_end = 0;
    for (int32_t i = 0; i < count; ++i) {
        int32_t s = entries[i].start;
        int32_t e = entries[i].end;
        if (s < prev_end || e < s || static_cast<size_t>(e) > src_len) return false;
        prev_end = e;
    }

    const auto* av = reinterpret_cast<const uint8_t*>(args_vec);
    int32_t arg_cnt = *reinterpret_cast<const int32_t*>(av + 0x14);
    if (arg_cnt < 0) return false;
    const auto* args = (arg_cnt > 0) ? *reinterpret_cast<const MetaArgPair* const*>(av + 0x08) : nullptr;
    if (arg_cnt > 0 && !args) return false;

    PrehashedMetaArg pargs[64];
    bool use_prehash = (arg_cnt > 0 && arg_cnt <= 64);
    if (use_prehash) {
        for (int32_t j = 0; j < arg_cnt; ++j) {
            const char* np = args[j].name.c_str();
            size_t nl = args[j].name.size;
            const char* vp = args[j].value.c_str();
            pargs[j].name_ptr     = np;
            pargs[j].name_len     = nl;
            pargs[j].hash         = HashStringView64(std::string_view(np, nl));
            pargs[j].val_ptr      = vp;
            pargs[j].val_cstr_len = strlen(vp);
        }
    }

    out_buf.clear();
    if (out_buf.capacity() < src_len + 256u) out_buf.reserve(src_len + 256u);

    size_t pos = 0;
    for (int32_t i = 0; i < count; ++i) {
        const auto& en = entries[i];
        size_t s = static_cast<size_t>(en.start);
        size_t e = static_cast<size_t>(en.end);
        if (s > pos) out_buf.append(src + pos, s - pos);

        const char* kptr = en.name.c_str();
        size_t klen = en.name.size;
        if (use_prehash) {
            uint64_t kh = HashStringView64(std::string_view(kptr, klen));
            for (int32_t j = 0; j < arg_cnt; ++j) {
                if (pargs[j].hash == kh && pargs[j].name_len == klen && memcmp(pargs[j].name_ptr, kptr, klen) == 0) {
                    if (pargs[j].val_cstr_len > 0) out_buf.append(pargs[j].val_ptr, pargs[j].val_cstr_len);
                    break;
                }
            }
        } else {
            for (int32_t j = 0; j < arg_cnt; ++j) {
                if (args[j].name.size == klen && memcmp(args[j].name.c_str(), kptr, klen) == 0) {
                    const char* vptr = args[j].value.c_str();
                    size_t vlen = strlen(vptr);
                    if (vlen > 0) out_buf.append(vptr, vlen);
                    break;
                }
            }
        }
        pos = e;
    }
    if (src_len > pos) out_buf.append(src + pos, src_len - pos);
    return true;
}

void __fastcall DetourMetaParam(const void* meta_void, eu4::MsvcString* out_str,
                                const void* args_vec, const void* params_vec) {
    PARSER_HOT_INC(g_meta_calls);
    if (!out_str || !args_vec || !params_vec) {
        g_orig_meta_param(meta_void, out_str, args_vec, params_vec);
        return;
    }
    thread_local std::string tl_meta_buf;
    if (!TryFastMetaParam(out_str, args_vec, params_vec, tl_meta_buf)) {
        g_orig_meta_param(meta_void, out_str, args_vec, params_vec);
        return;
    }
    PARSER_HOT_INC(g_meta_fast_hits);

    if (g_cfg.verify_parser) {
        g_orig_meta_param(meta_void, out_str, args_vec, params_vec);
        PARSER_HOT_INC(g_meta_verified);
        if (out_str->size != tl_meta_buf.size() ||
            memcmp(out_str->c_str(), tl_meta_buf.data(), tl_meta_buf.size()) != 0) {
            g_meta_mismatches.fetch_add(1, std::memory_order_relaxed);
            uint32_t n = g_meta_mismatch_logged.fetch_add(1, std::memory_order_relaxed) + 1;
            if (n <= 16) {
                char msg[240];
                sprintf_s(msg, "[META_PARAM MISMATCH #%u] fast_len=%zu orig_len=%zu",
                          n, tl_meta_buf.size(), out_str->size);
                AppendLog(msg);
            }
        }
        return;
    }

    g_fn_str_assign(out_str, tl_meta_buf.data(), tl_meta_buf.size());
}

} // namespace

// 100% bit-exact ASCII fast parser matching EU4's ReadFixedPoint (0x170F620).
bool FastParseFixedPointAscii(const char* s, int32_t& out_val) {
    if (!s) return false;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(s);
    bool neg = false;
    if (*p == '-') {
        neg = true;
        ++p;
    }
    uint8_t d0 = static_cast<uint8_t>(*p - '0');
    if (d0 > 9u) return false;
    if (d0 == 0u && p[1] != '\0' && p[1] != '.') return false;

    int32_t int_part = d0;
    ++p;
    int digits = 1;
    while (static_cast<uint8_t>(*p - '0') <= 9u) {
        if (++digits > 6) return false;
        int_part = int_part * 10 + static_cast<int32_t>(*p - '0');
        ++p;
    }

    int32_t frac = 0;
    if (*p == '.') {
        ++p;
        int fdig = 0;
        static constexpr int32_t kMult[3] = {100, 10, 1};
        while (static_cast<uint8_t>(*p - '0') <= 9u) {
            if (fdig < 3) {
                frac += static_cast<int32_t>(*p - '0') * kMult[fdig];
            }
            ++fdig;
            ++p;
        }
        if (*p != '\0') return false;
    } else if (*p != '\0') {
        return false;
    }

    int32_t val = int_part * 1000 + frac;
    if (neg) val = -val;
    out_val = val;
    return true;
}

LexerTestToken RunLexerStepForTest(const uint8_t* data, int32_t total,
                                   int32_t pos, int32_t line_num,
                                   uint8_t last_char, uint8_t put_back,
                                   bool use_avx2, bool foreign_unicode_hook) {
    static bool s_lut_init = false;
    if (!s_lut_init) {
        InitCharTables();
        s_lut_init = true;
    }

    LexerTestToken out{};
    out.new_pos     = pos;
    out.new_line    = line_num;
    out.new_last    = last_char;
    out.new_putback = put_back;

    int32_t cur_pos  = pos;
    int32_t cur_line = line_num;
    uint8_t cur_last = last_char;
    uint8_t cur_pb   = put_back;

    auto commit_state = [&]() {
        out.new_pos     = cur_pos;
        out.new_line    = cur_line;
        out.new_last    = cur_last;
        out.new_putback = cur_pb;
    };

restart_t:
    bool is_good = false;
    uint8_t c = MemStreamReadByte(data, total, cur_pos, cur_line, cur_last, cur_pb, is_good);

    if (is_good && g_isspace_lut[c]) {
        if (use_avx2 && cur_pos + 32 <= total) {
            if (cur_last == 0x0Au) ++cur_line;
            int32_t nl_add = 0;
            cur_pos = eu4_parser_simd::SkipWhitespaceAvx2(data, cur_pos, total, nl_add);
            cur_line += nl_add;
            if (cur_pos < total) {
                c = data[cur_pos++];
                cur_last = c;
                is_good = true;
                if (g_isspace_lut[c]) {
                    for (;;) {
                        if (cur_last == 0x0Au) ++cur_line;
                        if (cur_pos < total) {
                            c = data[cur_pos++];
                            cur_last = c;
                            if (!g_isspace_lut[c]) { is_good = true; break; }
                        } else {
                            ++cur_pos;
                            cur_last = 0xFFu;
                            c = 0xFFu;
                            is_good = false;
                            break;
                        }
                    }
                }
            } else {
                ++cur_pos;
                cur_last = 0xFFu;
                c = 0xFFu;
                is_good = false;
            }
        } else {
            for (;;) {
                if (cur_last == 0x0Au) ++cur_line;
                if (cur_pos < total) {
                    c = data[cur_pos++];
                    cur_last = c;
                    if (!g_isspace_lut[c]) { is_good = true; break; }
                } else {
                    ++cur_pos;
                    cur_last = 0xFFu;
                    c = 0xFFu;
                    is_good = false;
                    break;
                }
            }
        }
    }

    if (!is_good && c == 0xFFu) {
        commit_state();
        out.handled_fast = true;
        out.ret = 0;
        return out;
    }

    if (foreign_unicode_hook && (c < 0x20u || c >= 0x7Fu)) {
        out.handled_fast = false;
        return out;
    }

    uint8_t pt = g_punct_tok[c];
    if (pt != 0u) {
        if (pt == 0xFEu) {
            if (cur_pos < total) {
                int32_t nl_idx = use_avx2 ? eu4_parser_simd::FindNewlineAvx2(data, cur_pos, total) : -1;
                if (!use_avx2) {
                    const void* nl = memchr(data + cur_pos, '\n', static_cast<size_t>(total - cur_pos));
                    if (nl) nl_idx = static_cast<int32_t>(reinterpret_cast<const uint8_t*>(nl) - data);
                }
                if (nl_idx >= 0) {
                    cur_pos = nl_idx + 1;
                    cur_last = 0x0Au;
                } else {
                    cur_pos = total + 1;
                    cur_last = 0xFFu;
                }
            } else {
                ++cur_pos;
                cur_last = 0xFFu;
            }
            goto restart_t;
        }
        if (pt == 0xFFu) {
            int32_t start = cur_pos;
            int32_t lim = (total < start + 511) ? total : (start + 511);
            int32_t p = start;
            if (use_avx2 && p + 32 <= lim) {
                p = eu4_parser_simd::ScanQuotedAvx2(data, p, lim, foreign_unicode_hook);
            }
            while (p < lim) {
                uint8_t ch = data[p];
                if (ch == '"' || ch == '\\' || ch == '\n' || ch == 0u) break;
                if (foreign_unicode_hook && (ch < 0x20u || ch >= 0x7Fu)) {
                    out.handled_fast = false;
                    return out;
                }
                ++p;
            }
            if (p < lim && foreign_unicode_hook && (data[p] < 0x20u || data[p] >= 0x7Fu)) {
                out.handled_fast = false;
                return out;
            }
            if (p < lim && data[p] == '"') {
                int32_t slen = p - start;
                if (slen > 0) memcpy(out.text, data + start, static_cast<size_t>(slen));
                out.text[slen] = '\0';
                out.tok_id = 0x0F;
                out.is_quoted = 1;
                cur_pos = p + 1;
                cur_last = '"';
                cur_pb = 0;
                commit_state();
                out.handled_fast = true;
                out.ret = 1;
                return out;
            }
            out.handled_fast = false;
            return out;
        }
        out.text[0] = static_cast<char>(c);
        out.text[1] = '\0';
        out.tok_id = (pt == 0xFDu) ? 0x1D3 : ((pt == 0xFCu) ? 0x1D4 : static_cast<int32_t>(pt));
        commit_state();
        out.handled_fast = true;
        out.ret = 1;
        return out;
    }

    int32_t id_start = cur_pos;
    int32_t id_p = cur_pos;
    uint8_t stop_c = 0u;
    if (use_avx2) {
        id_p = eu4_parser_simd::ScanIdentAvx2(data, id_p, total, foreign_unicode_hook);
    }
    while (id_p < total) {
        uint8_t ch = data[id_p];
        if (g_isspace_lut[ch] || g_stop_lut[ch]) {
            stop_c = ch;
            break;
        }
        if (foreign_unicode_hook && (ch < 0x20u || ch >= 0x7Fu)) {
            out.handled_fast = false;
            return out;
        }
        ++id_p;
    }
    if (id_p < total) {
        cur_pos = id_p + 1;
        cur_last = stop_c;
        if (g_stop_lut[stop_c]) cur_pb = 1u;
    } else {
        cur_pos = total + 1;
        cur_last = 0xFFu;
        stop_c = 0xFFu;
    }
    out.text[0] = static_cast<char>(c);
    uint32_t tail_len = static_cast<uint32_t>(id_p - id_start);
    uint32_t copy_len = (tail_len > 510u) ? 510u : tail_len;
    if (copy_len > 0) memcpy(out.text + 1, data + id_start, copy_len);
    out.text[1u + copy_len] = '\0';
    out.tok_id = 0x0F;
    commit_state();
    out.handled_fast = true;
    out.ret = (stop_c == 0xFFu) ? 0 : 1;
    return out;
}

bool InitParserAccel(uintptr_t eu4_base, const ParserConfig& cfg) {
    g_eu4_base = eu4_base;
    g_cfg = cfg;
    g_fn_quoted_str        = reinterpret_cast<FnQuotedStr>(eu4_base + eu4::RVA_Fn_LexerQuotedStr);
    g_fn_token_lookup      = reinterpret_cast<FnTokenLookup>(eu4_base + eu4::RVA_Fn_TokenMapLookup);
    const bool vtbl_ok = perf_hook::CheckVTableSlot(
        eu4_base + eu4::kVHookTextLexerGnt.slot_rva,
        eu4_base + eu4::kVHookTextLexerGnt.fn_rva);
    g_fn_crt_isspace       = vtbl_ok ? reinterpret_cast<FnCrtIsspace>(eu4_base + eu4::RVA_Fn_CrtIsspace) : nullptr;
    g_fn_physfs_ft_to_unix = reinterpret_cast<FnPhysfsFtToUnix>(eu4_base + eu4::RVA_Fn_PhysfsFileTimeToUnix);
    g_fn_physfs_set_err    = reinterpret_cast<FnPhysfsSetErr>(eu4_base + eu4::RVA_Fn_PhysfsSetErr);
    g_fn_physfs_win_err    = reinterpret_cast<FnPhysfsWinErrMap>(eu4_base + eu4::RVA_Fn_PhysfsWinErrMap);
    g_fn_str_assign        = reinterpret_cast<FnMsvcStrAssign>(eu4_base + eu4::RVA_Fn_MsvcStrAssign);
    g_simd_level           = eu4_parser_simd::DetectSimdLevel();
    InitCharTables();
    InitEu4DirLower();

    const char* simd_name = (g_simd_level == eu4_parser_simd::SimdLevel::Avx2)  ? "AVX2" :
                            (g_simd_level == eu4_parser_simd::SimdLevel::Ssse3) ? "SSSE3" : "Scalar";

    bool ok = true;
    if (cfg.fast_lexer) {
        g_lexer_installed = perf_hook::InstallVTableHook(
            eu4::kVHookTextLexerGnt.name,
            eu4_base + eu4::kVHookTextLexerGnt.slot_rva,
            eu4_base + eu4::kVHookTextLexerGnt.fn_rva,
            reinterpret_cast<void*>(&DetourTextLexerGnt),
            reinterpret_cast<void**>(&g_orig_lexer_gnt));
        ok &= g_lexer_installed;
        char buf[220];
        sprintf_s(buf, "  [P1 v2.0] SIMD(%s) CTextLexer + Umbra TokenMap + Unicode-Coexist (%s, 0B .text): %s",
                  simd_name,
                  cfg.verify_parser ? "SHADOW_VERIFY" : "FAST_ACCEL",
                  g_lexer_installed ? "OK" : "FAILED");
        AppendLog(buf);
    }

    if (cfg.fast_fixedpoint) {
        if (perf_hook::CheckPrologue(eu4_base + eu4::kHookReadFixedPoint.rva,
                                     eu4::kHookReadFixedPoint.prologue,
                                     eu4::kHookReadFixedPoint.len)) {
            g_fixed_installed = perf_hook::InstallHookNear5(
                eu4::kHookReadFixedPoint.name,
                eu4_base + eu4::kHookReadFixedPoint.rva,
                eu4::kHookReadFixedPoint.prologue,
                eu4::kHookReadFixedPoint.len,
                eu4::kHookReadFixedPoint.near_len,
                reinterpret_cast<void*>(&DetourReadFixedPoint),
                reinterpret_cast<void**>(&g_orig_read_fixed));
        }
        ok &= g_fixed_installed;
        char buf[180];
        sprintf_s(buf, "  [P2] Fast ReadFixedPoint ASCII Parser (%s): %s",
                  cfg.verify_parser ? "SHADOW_VERIFY" : "FAST_ACCEL",
                  g_fixed_installed ? "OK" : "FAILED");
        AppendLog(buf);
    }

    if (cfg.fast_vfs_stat) {
        if (perf_hook::CheckPrologue(eu4_base + eu4::kHookPhysfsPlatformStat.rva,
                                     eu4::kHookPhysfsPlatformStat.prologue,
                                     eu4::kHookPhysfsPlatformStat.len)) {
            g_vfs_installed = perf_hook::InstallHookNear5(
                eu4::kHookPhysfsPlatformStat.name,
                eu4_base + eu4::kHookPhysfsPlatformStat.rva,
                eu4::kHookPhysfsPlatformStat.prologue,
                eu4::kHookPhysfsPlatformStat.len,
                eu4::kHookPhysfsPlatformStat.near_len,
                reinterpret_cast<void*>(&DetourPhysfsPlatformStat),
                reinterpret_cast<void**>(&g_orig_physfs_stat));
        }
        // P5A also cover __PHYSFS_platformOpenRead & __PHYSFS_platformExists (read-only startup neg-cache + SEQUENTIAL_SCAN)
        if (g_vfs_installed && !cfg.verify_parser) {
            if (perf_hook::CheckPrologue(eu4_base + eu4::kHookPhysfsPlatformOpenRead.rva,
                                         eu4::kHookPhysfsPlatformOpenRead.prologue,
                                         eu4::kHookPhysfsPlatformOpenRead.len)) {
                g_vfs_open_installed = perf_hook::InstallHookNear5(
                    eu4::kHookPhysfsPlatformOpenRead.name,
                    eu4_base + eu4::kHookPhysfsPlatformOpenRead.rva,
                    eu4::kHookPhysfsPlatformOpenRead.prologue,
                    eu4::kHookPhysfsPlatformOpenRead.len,
                    eu4::kHookPhysfsPlatformOpenRead.near_len,
                    reinterpret_cast<void*>(&DetourPhysfsPlatformOpenRead),
                    reinterpret_cast<void**>(&g_orig_physfs_open));
            }
            if (perf_hook::CheckPrologue(eu4_base + eu4::kHookPhysfsPlatformDelete.rva,
                                         eu4::kHookPhysfsPlatformDelete.prologue,
                                         eu4::kHookPhysfsPlatformDelete.len)) {
                g_vfs_exists_installed = perf_hook::InstallHookNear5(
                    eu4::kHookPhysfsPlatformDelete.name,
                    eu4_base + eu4::kHookPhysfsPlatformDelete.rva,
                    eu4::kHookPhysfsPlatformDelete.prologue,
                    eu4::kHookPhysfsPlatformDelete.len,
                    eu4::kHookPhysfsPlatformDelete.near_len,
                    reinterpret_cast<void*>(&DetourPhysfsPlatformDelete),
                    reinterpret_cast<void**>(&g_orig_physfs_exists));
            }
        }
        ok &= g_vfs_installed;
        char buf[220];
        sprintf_s(buf, "  [P3+P5A " EU4_PERF_VERSION_TAG "] VFS Cache Stat=%s OpenRead=%s DeleteInval=%s (SEQUENTIAL_SCAN, auto-reclaim): %s",
                  g_vfs_installed ? "OK" : "OFF",
                  g_vfs_open_installed ? "OK" : "OFF",
                  g_vfs_exists_installed ? "OK" : "OFF",
                  cfg.verify_parser ? "SHADOW_VERIFY" : "FAST_ACCEL");
        AppendLog(buf);

        // P5C AVX2 zero-copy CRLF normalizer + 512KB chunked CalcChecksum_HashFile
        if (!cfg.verify_parser) {
            g_fn_physfs_read_bytes = reinterpret_cast<FnPhysfsReadBytes>(eu4_base + eu4::RVA_Fn_PhysfsReadBytes);
            g_fn_md5_update        = reinterpret_cast<FnMd5Update>(eu4_base + eu4::RVA_Fn_Md5Update);
            if (perf_hook::CheckPrologue(eu4_base + eu4::kHookCalcChecksumHashFile.rva,
                                         eu4::kHookCalcChecksumHashFile.prologue,
                                         eu4::kHookCalcChecksumHashFile.len)) {
                g_checksum_installed = perf_hook::InstallHookNear5(
                    eu4::kHookCalcChecksumHashFile.name,
                    eu4_base + eu4::kHookCalcChecksumHashFile.rva,
                    eu4::kHookCalcChecksumHashFile.prologue,
                    eu4::kHookCalcChecksumHashFile.len,
                    eu4::kHookCalcChecksumHashFile.near_len,
                    reinterpret_cast<void*>(&DetourCalcChecksumHashFile),
                    reinterpret_cast<void**>(&g_orig_checksum_hash));
            }
            sprintf_s(buf, "  [P5C v2.1] AVX2 Zero-Copy CRLF CalcChecksum_HashFile (512KB chunk): %s",
                      g_checksum_installed ? "OK" : "OFF");
            AppendLog(buf);
        }
    }

    if (cfg.fast_metascript) {
        bool mc_ok = false, mp_ok = false;
        if (perf_hook::CheckPrologue(eu4_base + eu4::kHookMetaCond.rva,
                                     eu4::kHookMetaCond.prologue,
                                     eu4::kHookMetaCond.len) &&
            perf_hook::CheckPrologue(eu4_base + eu4::kHookMetaParam.rva,
                                     eu4::kHookMetaParam.prologue,
                                     eu4::kHookMetaParam.len)) {
            mc_ok = perf_hook::InstallHookNear5(
                eu4::kHookMetaCond.name,
                eu4_base + eu4::kHookMetaCond.rva,
                eu4::kHookMetaCond.prologue,
                eu4::kHookMetaCond.len,
                eu4::kHookMetaCond.near_len,
                reinterpret_cast<void*>(&DetourMetaCond),
                reinterpret_cast<void**>(&g_orig_meta_cond));
            mp_ok = perf_hook::InstallHookNear5(
                eu4::kHookMetaParam.name,
                eu4_base + eu4::kHookMetaParam.rva,
                eu4::kHookMetaParam.prologue,
                eu4::kHookMetaParam.len,
                eu4::kHookMetaParam.near_len,
                reinterpret_cast<void*>(&DetourMetaParam),
                reinterpret_cast<void**>(&g_orig_meta_param));
        }
        g_meta_installed = (mc_ok && mp_ok);
        ok &= g_meta_installed;
        char buf[180];
        sprintf_s(buf, "  [P4 v2.0] Pre-Hashed Linear O(L) Metascript Expander (%s): %s",
                  cfg.verify_parser ? "SHADOW_VERIFY" : "FAST_ACCEL",
                  g_meta_installed ? "OK" : "FAILED");
        AppendLog(buf);
    }

    return ok;
}

void OnStartupPhaseDone() {
    bool expected = false;
    if (!g_vfs_startup_done.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return;
    }
    AcquireSRWLockExclusive(&g_vfs_lock);
    uint32_t reclaimed = static_cast<uint32_t>(g_vfs_dir_cache.size());
    for (auto& kv : g_vfs_dir_cache) {
        delete kv.second;
    }
    g_vfs_dir_cache.clear();
    g_vfs_dir_cache.rehash(0);
    ReleaseSRWLockExclusive(&g_vfs_lock);

    if (reclaimed > 0) {
        char buf[160];
        sprintf_s(buf, "  [P3 v2.0] Startup phase complete: reclaimed %u cached VFS directories.", reclaimed);
        AppendLog(buf);
    }
}

void ShutdownParserAccel(bool process_terminating) {
    if (!process_terminating) {
        OnStartupPhaseDone();
        AcquireSRWLockExclusive(&g_tok_build_lock);
        TokTable* cur = g_active_tok_tbl.exchange(nullptr, std::memory_order_acq_rel);
        delete cur;
        for (TokTable* t : g_retired_tok_tbls) {
            delete t;
        }
        g_retired_tok_tbls.clear();
        g_tok_synced_dyn.store(0u, std::memory_order_release);
        g_tok_synced_beg.store(0u, std::memory_order_release);
        g_tok_synced_ses.store(0u, std::memory_order_release);
        g_tok_synced_first    = nullptr;
        g_tok_synced_last     = nullptr;
        g_tok_synced_first_fp = 0;
        g_tok_synced_last_fp  = 0;
        ReleaseSRWLockExclusive(&g_tok_build_lock);
    }
    g_lexer_installed = false;
    g_fixed_installed = false;
    g_vfs_installed   = false;
    g_vfs_open_installed = false;
    g_vfs_exists_installed = false;
    g_checksum_installed = false;
    g_meta_installed  = false;
}

ParserStats GetParserStats() {
    ParserStats s{};
    s.lexer_active           = g_lexer_installed;
    s.fixed_active           = g_fixed_installed;
    s.vfs_active             = g_vfs_installed;
    s.meta_active            = g_meta_installed;
    s.verify_mode            = g_cfg.verify_parser;
    s.simd_level             = static_cast<uint8_t>(g_simd_level);
    s.unicode_coexist_active = eu4_compat::g_foreign_lexer_hooked.load(std::memory_order_relaxed) ||
                               eu4_compat::g_foreign_qstr_hooked.load(std::memory_order_relaxed);
    TokTable* tbl = g_active_tok_tbl.load(std::memory_order_acquire);
    s.tok_map_entries         = tbl ? tbl->entries.load(std::memory_order_relaxed) : 0;
    s.vfs_dirs_cached         = g_vfs_dirs_cached.load(std::memory_order_relaxed);
    s.lexer_calls             = g_lexer_calls.load(std::memory_order_relaxed);
    s.lexer_fast_hits         = g_lexer_fast_hits.load(std::memory_order_relaxed);
    s.lexer_qstr_hits         = g_lexer_qstr_hits.load(std::memory_order_relaxed);
    s.lexer_unicode_fallbacks = g_lexer_unicode_fallbacks.load(std::memory_order_relaxed);
    s.lexer_tok_lookups       = g_lexer_tok_lookups.load(std::memory_order_relaxed);
    s.fixed_calls             = g_fixed_calls.load(std::memory_order_relaxed);
    s.fixed_fast_hits         = g_fixed_fast_hits.load(std::memory_order_relaxed);
    s.vfs_calls               = g_vfs_calls.load(std::memory_order_relaxed);
    s.vfs_fast_hits           = g_vfs_fast_hits.load(std::memory_order_relaxed);
    s.vfs_neg_hits            = g_vfs_neg_hits.load(std::memory_order_relaxed);
    s.meta_calls              = g_meta_calls.load(std::memory_order_relaxed);
    s.meta_fast_hits          = g_meta_fast_hits.load(std::memory_order_relaxed);
    s.tok_verified            = g_tok_verified.load(std::memory_order_relaxed);
    s.tok_mismatches          = g_tok_mismatches.load(std::memory_order_relaxed);
    s.fixed_verified          = g_fixed_verified.load(std::memory_order_relaxed);
    s.fixed_mismatches        = g_fixed_mismatches.load(std::memory_order_relaxed);
    s.vfs_verified            = g_vfs_verified.load(std::memory_order_relaxed);
    s.vfs_mismatches          = g_vfs_mismatches.load(std::memory_order_relaxed);
    s.meta_verified           = g_meta_verified.load(std::memory_order_relaxed);
    s.meta_mismatches         = g_meta_mismatches.load(std::memory_order_relaxed);
    return s;
}

} // namespace eu4_parser
