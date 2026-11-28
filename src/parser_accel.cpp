#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include "parser_accel.h"
#include "eu4_rvas.h"
#include "hook_util.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace eu4_parser {

namespace {

ParserConfig g_cfg{};
uintptr_t    g_eu4_base = 0;
bool         g_lexer_installed = false;
bool         g_fixed_installed = false;
bool         g_vfs_installed   = false;
bool         g_meta_installed  = false;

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
FnPhysfsFtToUnix  g_fn_physfs_ft_to_unix = nullptr;
FnPhysfsSetErr    g_fn_physfs_set_err    = nullptr;
FnPhysfsWinErrMap g_fn_physfs_win_err    = nullptr;
FnMsvcStrAssign   g_fn_str_assign        = nullptr;
FnMetaCond        g_orig_meta_cond       = nullptr;
FnMetaParam       g_orig_meta_param      = nullptr;

uint8_t g_isspace_lut[256]{};
uint8_t g_stop_lut[256]{};
uint8_t g_punct_tok[256]{}; // 0=ident, 1..254=single-char token (0xFE=comment, 0xFF=quote, 0xFD='>', 0xFC='<')

// Lock-free reader / SRWLOCK incremental writer O(1) flat hash table for g_TokenMap + g_DynamicTokens.
// 512K slots (~12 MB) + 16 MB arena holds up to 393,216 keywords (M&T 3.0 exceeds 100K dynamic tokens!).
constexpr uint32_t kTokHashSize   = 524288u;
constexpr uint32_t kTokHashMask   = kTokHashSize - 1u;
constexpr size_t   kTokArenaBytes = 16u * 1024u * 1024u;

struct TokHashSlot {
    uint64_t              hash;
    uint32_t              str_off;
    uint16_t              len;
    uint16_t              pad_;
    std::atomic<int32_t>  tok_id; // 0 = empty, >0 = valid token id (published with release)
};

SRWLOCK               g_tok_build_lock = SRWLOCK_INIT;
std::atomic<bool>     g_tok_hash_ready{false};
std::atomic<bool>     g_tok_disabled{false};
std::atomic<bool>     g_tok_incomplete{false};
std::atomic<uint32_t> g_tok_synced_dyn{0};
TokHashSlot*          g_tok_slots = nullptr;
char*                 g_tok_arena = nullptr;
size_t                g_tok_arena_used = 1;
std::atomic<uint32_t> g_tok_entries{0};

std::atomic<uint64_t> g_lexer_calls{0};
std::atomic<uint64_t> g_lexer_fast_hits{0};
std::atomic<uint64_t> g_lexer_qstr_hits{0};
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

struct CachedFileEntry {
    DWORD    attrs;
    int64_t  filesize;
    FILETIME ft_create;
    FILETIME ft_access;
    FILETIME ft_write;
    std::atomic<uint8_t> ts_state{0}; // 0=uninit, 1=computing, 2=ready
    int64_t  modtime    = 0;
    int64_t  createtime = 0;
    int64_t  accesstime = 0;

    CachedFileEntry() = default;
    CachedFileEntry(const CachedFileEntry& o)
        : attrs(o.attrs), filesize(o.filesize),
          ft_create(o.ft_create), ft_access(o.ft_access), ft_write(o.ft_write),
          ts_state(o.ts_state.load(std::memory_order_relaxed)),
          modtime(o.modtime), createtime(o.createtime), accesstime(o.accesstime) {}
};

struct CachedDir {
    bool exists = false;
    bool has_case_collision = false;
    std::unordered_map<std::string, CachedFileEntry> entries;
};

SRWLOCK g_vfs_lock = SRWLOCK_INIT;
std::unordered_map<std::string, CachedDir*> g_vfs_dir_cache;
std::string g_eu4_dir_lower;
std::string g_userdir_lower;

#define PARSER_HOT_INC(atom_var) do { \
    thread_local uint32_t tl_p_ = 0; \
    if ((++tl_p_ & 255u) == 0u) (atom_var).fetch_add(256u, std::memory_order_relaxed); \
} while (0)

void AppendLog(const char* line) {
    if (!g_cfg.log_path[0]) return;
    HANDLE h = CreateFileA(g_cfg.log_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    WriteFile(h, line, static_cast<DWORD>(strlen(line)), &w, nullptr);
    WriteFile(h, "\r\n", 2, &w, nullptr);
    CloseHandle(h);
}

void InitCharTables() {
    memset(g_isspace_lut, 0, sizeof(g_isspace_lut));
    memset(g_stop_lut, 0, sizeof(g_stop_lut));
    memset(g_punct_tok, 0, sizeof(g_punct_tok));

    for (int i = 0; i < 256; ++i) {
        int signed_c = static_cast<int>(static_cast<int8_t>(static_cast<uint8_t>(i)));
        if (g_fn_crt_isspace) {
            g_isspace_lut[i] = (g_fn_crt_isspace(signed_c) != 0) ? 1u : 0u;
        } else {
            g_isspace_lut[i] = (i == ' ' || (i >= 0x09 && i <= 0x0D)) ? 1u : 0u;
        }
    }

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
bool InsertTokenLocked(const char* s, size_t len, int32_t tid) {
    if (!s || len == 0 || tid <= 0) return false;
    if (len > 511) return false; // FastTokenLookupId already falls back for len >= 512
    if (g_tok_entries.load(std::memory_order_relaxed) >= (kTokHashSize * 3u) / 4u ||
        g_tok_arena_used + len + 1 >= kTokArenaBytes) {
        g_tok_incomplete.store(true, std::memory_order_release);
        return false;
    }

    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        uint8_t c = static_cast<uint8_t>(s[i]);
        if (c >= 0x80u) return false; // non-ASCII falls back to native lookup
        if (c >= 'A' && c <= 'Z') c = static_cast<uint8_t>(c + 32);
        h ^= c;
        h *= 1099511628211ULL;
    }
    if (h == 0) h = 1;

    uint32_t idx = static_cast<uint32_t>(h ^ (h >> 32)) & kTokHashMask;
    for (;;) {
        int32_t cur = g_tok_slots[idx].tok_id.load(std::memory_order_relaxed);
        if (cur == 0) break;
        if (g_tok_slots[idx].hash == h && g_tok_slots[idx].len == len) {
            const char* existing = g_tok_arena + g_tok_slots[idx].str_off;
            bool eq = true;
            for (size_t i = 0; i < len; ++i) {
                uint8_t c = static_cast<uint8_t>(s[i]);
                if (c >= 'A' && c <= 'Z') c = static_cast<uint8_t>(c + 32);
                if (static_cast<uint8_t>(existing[i]) != c) { eq = false; break; }
            }
            if (eq) {
                g_tok_slots[idx].tok_id.store(tid, std::memory_order_release);
                return true;
            }
        }
        idx = (idx + 1u) & kTokHashMask;
    }

    uint32_t soff = static_cast<uint32_t>(g_tok_arena_used);
    for (size_t i = 0; i < len; ++i) {
        uint8_t c = static_cast<uint8_t>(s[i]);
        if (c >= 'A' && c <= 'Z') c = static_cast<uint8_t>(c + 32);
        g_tok_arena[g_tok_arena_used++] = static_cast<char>(c);
    }
    g_tok_arena[g_tok_arena_used++] = '\0';

    g_tok_slots[idx].hash    = h;
    g_tok_slots[idx].str_off = soff;
    g_tok_slots[idx].len     = static_cast<uint16_t>(len);
    g_tok_slots[idx].tok_id.store(tid, std::memory_order_release);
    g_tok_entries.fetch_add(1u, std::memory_order_relaxed);
    return true;
}

// Consistent double-read of EU4's g_DynamicTokens [beg, end] pair to prevent torn reads
// during std::vector reallocation or ClearDynamicTokens.
__forceinline bool ReadDynTokensSafe(uintptr_t& out_beg, uint32_t& out_cnt) {
    const auto* p_beg = reinterpret_cast<const volatile uintptr_t*>(g_eu4_base + eu4::RVA_g_DynTokensBeg);
    const auto* p_end = reinterpret_cast<const volatile uintptr_t*>(g_eu4_base + eu4::RVA_g_DynTokensEnd);
    uintptr_t b1 = *p_beg;
    std::atomic_thread_fence(std::memory_order_acquire);
    uintptr_t e1 = *p_end;
    std::atomic_thread_fence(std::memory_order_acquire);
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

__declspec(noinline) void SyncTokenHashTable() {
    if (g_tok_disabled.load(std::memory_order_acquire)) return;
    if (*reinterpret_cast<const uint8_t*>(g_eu4_base + eu4::RVA_g_TokenTableInit) == 0) return;

    AcquireSRWLockExclusive(&g_tok_build_lock);
    if (g_tok_disabled.load(std::memory_order_relaxed)) {
        ReleaseSRWLockExclusive(&g_tok_build_lock);
        return;
    }
    uintptr_t dbeg = 0;
    uint32_t  dcnt = 0;
    if (!ReadDynTokensSafe(dbeg, dcnt)) {
        ReleaseSRWLockExclusive(&g_tok_build_lock);
        return;
    }

    if (!g_tok_hash_ready.load(std::memory_order_relaxed)) {
        const auto* root = *reinterpret_cast<const TstNode* const*>(g_eu4_base + eu4::RVA_g_TokenMap + 8);
        if (root) {
            if (!g_tok_slots) g_tok_slots = new TokHashSlot[kTokHashSize]();
            if (!g_tok_arena) g_tok_arena = new char[kTokArenaBytes];
            g_tok_arena[0]   = '\0';
            g_tok_arena_used = 1;
            g_tok_entries.store(0u, std::memory_order_relaxed);

            std::vector<std::pair<std::string, int32_t>> entries;
            entries.reserve(8192);
            std::string prefix;
            prefix.reserve(128);
            WalkTst(root, prefix, entries);
            for (const auto& kv : entries) {
                InsertTokenLocked(kv.first.data(), kv.first.size(), kv.second);
            }
            g_tok_synced_dyn.store(dcnt, std::memory_order_release);
            g_tok_hash_ready.store(true, std::memory_order_release);

            char buf[160];
            sprintf_s(buf, "  [Parser] Built O(1) TokenMap hash table: %u keywords (dyn=%u) in %u slots",
                      g_tok_entries.load(std::memory_order_relaxed), dcnt, kTokHashSize);
            AppendLog(buf);
        }
    } else {
        uint32_t synced = g_tok_synced_dyn.load(std::memory_order_relaxed);
        if (dcnt > synced) {
            const auto* arr = reinterpret_cast<const uint8_t* const*>(dbeg);
            for (uint32_t i = synced; i < dcnt; ++i) {
                const uint8_t* ctok = arr[i];
                if (!ctok) continue;
                int32_t tid = *reinterpret_cast<const int32_t*>(ctok);
                const char* nm = reinterpret_cast<const char*>(ctok + 4);
                InsertTokenLocked(nm, strlen(nm), tid);
            }
            g_tok_synced_dyn.store(dcnt, std::memory_order_release);
        } else if (dcnt < synced) {
            // Dynamic token vector shrunk/cleared (e.g. shutdown or reload).
            // Never wipe slots/arena in-place while lock-free readers may probe them;
            // disable the fast table cleanly and let all future lookups use EU4's native TST.
            g_tok_disabled.store(true, std::memory_order_release);
            AppendLog("  [Parser] Dynamic tokens shrunk/reset; switching TokenMap to native fallback cleanly.");
        }
    }
    ReleaseSRWLockExclusive(&g_tok_build_lock);
}

// Returns >0 token_id if found in g_TokenMap, or 0 if not found.
__forceinline int32_t FastTokenLookupId(const char* key, uint32_t len) {
    if (g_tok_disabled.load(std::memory_order_acquire)) {
        void* p = g_fn_token_lookup(reinterpret_cast<void*>(g_eu4_base + eu4::RVA_g_TokenMap), key);
        return p ? *reinterpret_cast<const int32_t*>(p) : 0;
    }

    uintptr_t dbeg = 0;
    uint32_t  dcnt = 0;
    if (!ReadDynTokensSafe(dbeg, dcnt)) {
        void* p = g_fn_token_lookup(reinterpret_cast<void*>(g_eu4_base + eu4::RVA_g_TokenMap), key);
        return p ? *reinterpret_cast<const int32_t*>(p) : 0;
    }

    if (!g_tok_hash_ready.load(std::memory_order_acquire) ||
        dcnt != g_tok_synced_dyn.load(std::memory_order_acquire)) {
        SyncTokenHashTable();
        if (g_tok_disabled.load(std::memory_order_acquire) ||
            !g_tok_hash_ready.load(std::memory_order_acquire) ||
            dcnt != g_tok_synced_dyn.load(std::memory_order_acquire)) {
            void* p = g_fn_token_lookup(reinterpret_cast<void*>(g_eu4_base + eu4::RVA_g_TokenMap), key);
            return p ? *reinterpret_cast<const int32_t*>(p) : 0;
        }
    }
    PARSER_HOT_INC(g_lexer_tok_lookups);

    if (len == 0u || len >= 512u) {
        void* p = g_fn_token_lookup(reinterpret_cast<void*>(g_eu4_base + eu4::RVA_g_TokenMap), key);
        return p ? *reinterpret_cast<const int32_t*>(p) : 0;
    }

    uint64_t h = 14695981039346656037ULL;
    for (uint32_t i = 0; i < len; ++i) {
        uint8_t c = static_cast<uint8_t>(key[i]);
        if (c == 0u || c >= 0x80u) {
            void* p = g_fn_token_lookup(reinterpret_cast<void*>(g_eu4_base + eu4::RVA_g_TokenMap), key);
            return p ? *reinterpret_cast<const int32_t*>(p) : 0;
        }
        if (c >= 'A' && c <= 'Z') c = static_cast<uint8_t>(c + 32);
        h ^= c;
        h *= 1099511628211ULL;
    }
    if (h == 0) h = 1;

    const TokHashSlot* slots = g_tok_slots;
    const char* arena = g_tok_arena;
    uint32_t idx = static_cast<uint32_t>(h ^ (h >> 32)) & kTokHashMask;
    for (;;) {
        const TokHashSlot& sl = slots[idx];
        int32_t tid = sl.tok_id.load(std::memory_order_acquire);
        if (tid == 0) {
            if (g_tok_incomplete.load(std::memory_order_acquire)) {
                void* p = g_fn_token_lookup(reinterpret_cast<void*>(g_eu4_base + eu4::RVA_g_TokenMap), key);
                return p ? *reinterpret_cast<const int32_t*>(p) : 0;
            }
            return 0;
        }
        if (sl.hash == h && sl.len == len) {
            const char* cand = arena + sl.str_off;
            bool eq = true;
            for (uint32_t i = 0; i < len; ++i) {
                uint8_t c = static_cast<uint8_t>(key[i]);
                if (c >= 'A' && c <= 'Z') c = static_cast<uint8_t>(c + 32);
                if (static_cast<uint8_t>(cand[i]) != c) { eq = false; break; }
            }
            if (eq) return tid;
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

bool TryFastLexerGetNextToken(void* lexer_void, int32_t& out_ret) {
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
    int32_t total = static_cast<int32_t>(end - data);
    if (total < 0) return false;

    int32_t line_num  = *reinterpret_cast<int32_t*>(stream + 0x08);
    uint8_t last_char = stream[0x0C];
    uint8_t put_back  = stream[0x0D];
    int32_t pos       = *reinterpret_cast<int32_t*>(stream + 0x4C);
    if (pos < 0) return false;

    auto sync_stream = [&]() {
        *reinterpret_cast<int32_t*>(stream + 0x08) = line_num;
        stream[0x0C] = last_char;
        stream[0x0D] = put_back;
        *reinterpret_cast<int32_t*>(stream + 0x4C) = pos;
    };

restart_token:
    bool is_good = false;
    uint8_t c = MemStreamReadByte(data, total, pos, line_num, last_char, put_back, is_good);

    if (is_good && g_isspace_lut[c]) {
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

    if (!is_good && c == 0xFFu) {
        sync_stream();
        out_ret = 0;
        return true;
    }

    char* tok_buf = reinterpret_cast<char*>(lex + 0x18);
    tok_buf[0] = static_cast<char>(c);
    tok_buf[1] = '\0';

    uint8_t pt = g_punct_tok[c];
    if (pt != 0u) {
        if (pt == 0xFEu) {
            *reinterpret_cast<int32_t*>(lex + 0x14) = 9;
            lex[0x218] = 0u;
            if (pos < total) {
                const void* nl = memchr(data + pos, '\n', static_cast<size_t>(total - pos));
                if (nl) {
                    pos = static_cast<int32_t>(reinterpret_cast<const uint8_t*>(nl) - data) + 1;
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
            *reinterpret_cast<int32_t*>(lex + 0x14) = 2;
            lex[0x218] = 0u;
            int32_t start = pos;
            int32_t p = start;
            int32_t lim = (total < start + 511) ? total : (start + 511);
            while (p < lim) {
                uint8_t ch = data[p];
                if (ch == '"' || ch == '\\' || ch == '\n' || ch == 0u) break;
                ++p;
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
            sync_stream();
            g_fn_quoted_str(stream, lex + 0x14);
            out_ret = 1;
            return true;
        }
        int32_t tok_id = (pt == 0xFDu) ? 0x1D3 : ((pt == 0xFCu) ? 0x1D4 : static_cast<int32_t>(pt));
        *reinterpret_cast<int32_t*>(lex + 0x14) = tok_id;
        lex[0x218] = 0u;
        sync_stream();
        out_ret = 1;
        return true;
    }

    *reinterpret_cast<int32_t*>(lex + 0x14) = 0;
    lex[0x218] = 0u;
    uint32_t len = 1u;
    uint8_t stop_c = 0u;
    bool has_nul = (c == 0x00u);

    for (;;) {
        if (last_char == 0x0Au) ++line_num;
        if (pos < total) {
            stop_c = data[pos++];
            last_char = stop_c;
            if (g_isspace_lut[stop_c] || g_stop_lut[stop_c]) break;
            if (stop_c == 0x00u) has_nul = true;
            if (len < 512u) tok_buf[len++] = static_cast<char>(stop_c);
        } else {
            ++pos;
            last_char = 0xFFu;
            stop_c = 0xFFu;
            break;
        }
    }

    if (g_stop_lut[stop_c]) {
        put_back = 1u;
        if (last_char == 0x0Au) --line_num;
    }
    if (len < 512u) tok_buf[len] = '\0';
    else            tok_buf[511] = '\0';

    sync_stream();

    uint32_t eff_len = (len < 512u) ? len : 511u;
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

// Keep 1 KB shadow snapshot buffers isolated in a noinline helper so recursive native comment
// calls re-entering DetourTextLexerGnt execute a 0-byte stack frame tail-jump.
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

    int32_t fast_ret = 0;
    if (!TryFastLexerGetNextToken(lexer_void, fast_ret)) {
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
    int32_t fast_ret = 0;
    if (TryFastLexerGetNextToken(lexer_void, fast_ret)) {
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

    // Check optional <EU4_DIR>\userdir.txt so writable user directories placed inside <EU4_DIR>
    // are never treated as read-only game assets.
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
            while (*s == ' ' || *s == '\t') ++s;
            size_t slen = strlen(s);
            while (slen > 0 && (s[slen - 1] == ' ' || s[slen - 1] == '\t' || s[slen - 1] == '/' || s[slen - 1] == '\\')) --slen;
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

// Normalizes a pure-ASCII Windows path (keeping both lowercased key and original-case parent for
// case-sensitive NTFS / Wine / Proton volumes), splits into (parent, base), and checks that it
// lies strictly inside read-only EU4 game or mod directories.
bool NormalizeAndCheckVfsPath(const char* fname, std::string& out_parent_lower,
                              std::string& out_parent_orig, std::string& out_base_lower) {
    if (!fname) return false;
    char norm[260];
    char orig[260];
    size_t nlen = 0;
    bool prev_sep = false;
    for (const char* p = fname; *p; ++p) {
        uint8_t c = static_cast<uint8_t>(*p);
        if (c >= 0x80u || c < 0x20u) return false; // non-ASCII or control char -> fallback
        if (c == '*' || c == '?') return false;    // wildcard -> fallback
        if (c == ':' && nlen != 1u) return false;  // ADS / stray colon -> fallback
        uint8_t lc = c;
        if (c == '/' || c == '\\') {
            if (prev_sep) continue; // collapse consecutive slashes
            c = '\\';
            lc = '\\';
            prev_sep = true;
        } else {
            prev_sep = false;
            if (lc >= 'A' && lc <= 'Z') lc = static_cast<uint8_t>(lc + 32);
        }
        if (nlen >= 245u) return false; // near MAX_PATH -> fallback
        orig[nlen] = static_cast<char>(c);
        norm[nlen] = static_cast<char>(lc);
        ++nlen;
    }
    while (nlen > 3u && norm[nlen - 1] == '\\') --nlen;
    if (nlen < 4u) return false;
    if (!(norm[0] >= 'a' && norm[0] <= 'z' && norm[1] == ':' && norm[2] == '\\')) return false;
    norm[nlen] = '\0';
    orig[nlen] = '\0';

    // Reject relative traversal or 8.3 short names
    if (strstr(norm, "\\..") || strstr(norm, "\\.\\") || strchr(norm, '~')) return false;

    // Allow ONLY read-only game/mod directories; never cache writable user folders or generated caches
    // (including directory-itself queries like "...\logs" or "...\shadercache" after trailing-slash strip).
    static constexpr const char* kDenySegs[] = {
        "logs", "save games", "shadercache", "dumps", "screenshots",
        "map\\cache", "pdx_online_assets", "crashes", "pops_filestorage"
    };
    for (const char* seg : kDenySegs) {
        if (HasPathSeg(norm, nlen, seg)) return false;
    }
    if (strstr(norm, "flagfiles") || strstr(norm, "settings.txt") ||
        strstr(norm, "dlc_load.json") || strstr(norm, "pdx_settings") ||
        strstr(norm, "dlc_signature") || strstr(norm, ".eu4") ||
        strstr(norm, ".log") || strstr(norm, ".json") || strstr(norm, ".sqlite")) {
        return false;
    }

    // If custom userdir.txt points inside <EU4_DIR>, apply strict userdir rules first.
    bool allowed = false;
    if (!g_userdir_lower.empty()) {
        size_t ulen = g_userdir_lower.size(); // includes trailing '\'
        if (nlen + 1 == ulen && memcmp(norm, g_userdir_lower.data(), nlen) == 0) {
            return false; // userdir root itself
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
            // Also allow strictly read-only script/asset subdirs under Documents\Paradox Interactive\Europa Universalis IV\
            // (explicitly excludes gfx\, map\, pdx_online_assets\ where EU4 generates flag/map caches on first launch).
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

    out_parent_lower.assign(norm, plen);
    out_parent_orig.assign(orig, plen);
    out_base_lower.assign(bptr, blen);
    return true;
}

CachedDir* ScanDirectoryOneShot(const std::string& parent_orig, bool& out_can_cache) {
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
        return nullptr; // unexpected OS error -> do not cache, let native handle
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

// Returns true if answered from cache (setting out_ret and filling *st if out_ret==1).
// Returns false if caller should fall back to native g_orig_physfs_stat.
bool TryFastPhysfsStat(const char* fname, PhysfsStat* st, int& out_ret, bool& out_is_neg, uint32_t& out_win_err) {
    out_is_neg = false;
    out_win_err = ERROR_FILE_NOT_FOUND;
    if (!st) return false;

    std::string parent_lower, parent_orig, base;
    if (!NormalizeAndCheckVfsPath(fname, parent_lower, parent_orig, base)) return false;

    CachedDir* dir = nullptr;
    AcquireSRWLockShared(&g_vfs_lock);
    auto it = g_vfs_dir_cache.find(parent_lower);
    if (it != g_vfs_dir_cache.end()) dir = it->second;
    ReleaseSRWLockShared(&g_vfs_lock);

    if (!dir) {
        bool can_cache = false;
        CachedDir* scanned = ScanDirectoryOneShot(parent_orig, can_cache);
        if (!can_cache || !scanned) return false;

        AcquireSRWLockExclusive(&g_vfs_lock);
        auto ins = g_vfs_dir_cache.emplace(parent_lower, scanned);
        if (ins.second) {
            dir = scanned;
            g_vfs_dirs_cached.fetch_add(1, std::memory_order_relaxed);
        } else {
            dir = ins.first->second;
            delete scanned;
        }
        ReleaseSRWLockExclusive(&g_vfs_lock);
    }

    if (dir->has_case_collision) {
        return false; // case-sensitive directory with colliding names -> native fallback
    }

    if (!dir->exists) {
        out_ret = 0;
        out_is_neg = true;
        out_win_err = ERROR_PATH_NOT_FOUND;
        return true;
    }

    auto fit = dir->entries.find(base);
    if (fit == dir->entries.end()) {
        out_ret = 0;
        out_is_neg = true;
        out_win_err = ERROR_FILE_NOT_FOUND;
        return true;
    }

    CachedFileEntry& fe = fit->second;
    if (fe.attrs & FILE_ATTRIBUTE_REPARSE_POINT) {
        return false; // symlink/junction -> fallback to native
    }

    int64_t mt = 0, ct = 0, at = 0;
    if (fe.ts_state.load(std::memory_order_acquire) == 2u) {
        mt = fe.modtime;
        ct = fe.createtime;
        at = fe.accesstime;
    } else {
        mt = g_fn_physfs_ft_to_unix(&fe.ft_write);
        at = g_fn_physfs_ft_to_unix(&fe.ft_access);
        ct = g_fn_physfs_ft_to_unix(&fe.ft_create);
        uint8_t exp = 0u;
        if (fe.ts_state.compare_exchange_strong(exp, 1u, std::memory_order_acq_rel)) {
            fe.modtime    = mt;
            fe.createtime = ct;
            fe.accesstime = at;
            fe.ts_state.store(2u, std::memory_order_release);
        }
    }

    st->modtime    = mt;
    st->createtime = ct;
    st->accesstime = at;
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
                // Compare all semantic fields bit-exact; NTFS updates directory $STANDARD_INFORMATION
                // accesstime live when scanning subdirectories while parent $FILE_NAME lags slightly.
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

    // Verify strictly non-overlapping ascending ranges so single-pass O(L) left-to-right build is bit-identical.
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
        for (int32_t j = 0; j < arg_cnt; ++j) {
            if (args[j].name.size == klen && memcmp(args[j].name.c_str(), kptr, klen) == 0) {
                found = true;
                break;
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
        for (int32_t j = 0; j < arg_cnt; ++j) {
            if (args[j].name.size == klen && memcmp(args[j].name.c_str(), kptr, klen) == 0) {
                const char* vptr = args[j].value.c_str();
                size_t vlen = strlen(vptr); // matches native 0xDB18FE C-string length
                if (vlen > 0) out_buf.append(vptr, vlen);
                break;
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

bool InitParserAccel(uintptr_t eu4_base, const ParserConfig& cfg) {
    g_eu4_base = eu4_base;
    g_cfg = cfg;
    g_fn_quoted_str        = reinterpret_cast<FnQuotedStr>(eu4_base + eu4::RVA_Fn_LexerQuotedStr);
    g_fn_token_lookup      = reinterpret_cast<FnTokenLookup>(eu4_base + eu4::RVA_Fn_TokenMapLookup);
    g_fn_crt_isspace       = reinterpret_cast<FnCrtIsspace>(eu4_base + eu4::RVA_Fn_CrtIsspace);
    g_fn_physfs_ft_to_unix = reinterpret_cast<FnPhysfsFtToUnix>(eu4_base + eu4::RVA_Fn_PhysfsFileTimeToUnix);
    g_fn_physfs_set_err    = reinterpret_cast<FnPhysfsSetErr>(eu4_base + eu4::RVA_Fn_PhysfsSetErr);
    g_fn_physfs_win_err    = reinterpret_cast<FnPhysfsWinErrMap>(eu4_base + eu4::RVA_Fn_PhysfsWinErrMap);
    g_fn_str_assign        = reinterpret_cast<FnMsvcStrAssign>(eu4_base + eu4::RVA_Fn_MsvcStrAssign);
    InitCharTables();
    InitEu4DirLower();

    bool ok = true;
    if (cfg.fast_lexer) {
        g_lexer_installed = perf_hook::InstallVTableHook(
            eu4::kVHookTextLexerGnt.name,
            eu4_base + eu4::kVHookTextLexerGnt.slot_rva,
            eu4_base + eu4::kVHookTextLexerGnt.fn_rva,
            reinterpret_cast<void*>(&DetourTextLexerGnt),
            reinterpret_cast<void**>(&g_orig_lexer_gnt));
        ok &= g_lexer_installed;
        char buf[180];
        sprintf_s(buf, "  [P1] Fast CTextLexer + O(1) TokenMap (%s, 0B .text VTable): %s",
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
        ok &= g_vfs_installed;
        char buf[180];
        sprintf_s(buf, "  [P3] Fast Startup VFS Dir-Stat Cache (%s, auto-off at Menu): %s",
                  cfg.verify_parser ? "SHADOW_VERIFY" : "FAST_ACCEL",
                  g_vfs_installed ? "OK" : "FAILED");
        AppendLog(buf);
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
        sprintf_s(buf, "  [P4] Linear O(L) Metascript Macro Expander (%s): %s",
                  cfg.verify_parser ? "SHADOW_VERIFY" : "FAST_ACCEL",
                  g_meta_installed ? "OK" : "FAILED");
        AppendLog(buf);
    }

    return ok;
}

void OnStartupPhaseDone() {
    g_vfs_startup_done.store(true, std::memory_order_release);
}

void ShutdownParserAccel() {
    g_vfs_startup_done.store(true, std::memory_order_release);
    g_lexer_installed = false;
    g_fixed_installed = false;
    g_vfs_installed   = false;
    g_meta_installed  = false;
}

ParserStats GetParserStats() {
    ParserStats s{};
    s.lexer_active      = g_lexer_installed;
    s.fixed_active      = g_fixed_installed;
    s.vfs_active        = g_vfs_installed;
    s.meta_active       = g_meta_installed;
    s.verify_mode       = g_cfg.verify_parser;
    s.tok_map_entries   = g_tok_entries.load(std::memory_order_relaxed);
    s.vfs_dirs_cached   = g_vfs_dirs_cached.load(std::memory_order_relaxed);
    s.lexer_calls       = g_lexer_calls.load(std::memory_order_relaxed);
    s.lexer_fast_hits   = g_lexer_fast_hits.load(std::memory_order_relaxed);
    s.lexer_qstr_hits   = g_lexer_qstr_hits.load(std::memory_order_relaxed);
    s.lexer_tok_lookups = g_lexer_tok_lookups.load(std::memory_order_relaxed);
    s.fixed_calls       = g_fixed_calls.load(std::memory_order_relaxed);
    s.fixed_fast_hits   = g_fixed_fast_hits.load(std::memory_order_relaxed);
    s.vfs_calls         = g_vfs_calls.load(std::memory_order_relaxed);
    s.vfs_fast_hits     = g_vfs_fast_hits.load(std::memory_order_relaxed);
    s.vfs_neg_hits      = g_vfs_neg_hits.load(std::memory_order_relaxed);
    s.meta_calls        = g_meta_calls.load(std::memory_order_relaxed);
    s.meta_fast_hits    = g_meta_fast_hits.load(std::memory_order_relaxed);
    s.tok_verified      = g_tok_verified.load(std::memory_order_relaxed);
    s.tok_mismatches    = g_tok_mismatches.load(std::memory_order_relaxed);
    s.fixed_verified    = g_fixed_verified.load(std::memory_order_relaxed);
    s.fixed_mismatches  = g_fixed_mismatches.load(std::memory_order_relaxed);
    s.vfs_verified      = g_vfs_verified.load(std::memory_order_relaxed);
    s.vfs_mismatches    = g_vfs_mismatches.load(std::memory_order_relaxed);
    s.meta_verified     = g_meta_verified.load(std::memory_order_relaxed);
    s.meta_mismatches   = g_meta_mismatches.load(std::memory_order_relaxed);
    return s;
}

} // namespace eu4_parser
