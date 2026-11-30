#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <emmintrin.h>
#include "var_accel.h"
#include "deep_xray.h"
#include "startup_xray.h"
#include "rk_accel.h"
#include "parser_accel.h"
#include "slab_alloc.h"
#include "jit_x64.h"
#include "mt_custom.h"
#include "eu4_rvas.h"
#include "hook_util.h"
#include "async_log.h"
#include "os_tune.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace eu4_accel {

namespace {

constexpr uint32_t kAstCacheSize     = 262144;
constexpr uint32_t kAstCacheMask     = kAstCacheSize - 1;
constexpr uint32_t kCountryMapSize   = 16384;
constexpr uint32_t kCountryMapMask   = kCountryMapSize - 1;
constexpr uint32_t kBlockCacheSize   = 131072;
constexpr uint32_t kBlockCacheMask   = kBlockCacheSize - 1;
constexpr uint32_t kTrigCacheSize    = 262144;
constexpr uint32_t kTrigCacheMask    = kTrigCacheSize - 1;
constexpr uint32_t kEventCacheSize   = 32768;
constexpr uint32_t kEventCacheMask   = kEventCacheSize - 1;
constexpr uint32_t kVarArithCacheSz  = 65536;
constexpr uint32_t kVarArithCacheMsk = kVarArithCacheSz - 1;

struct GenericSlabPool {
    SRWLOCK lock = SRWLOCK_INIT;
    uint8_t* cur_slab = nullptr;
    size_t cur_off = 0;
    static constexpr size_t kSlabBytes = 4 * 1024 * 1024;

    void* Alloc(size_t bytes, size_t align = 16) {
        AcquireSRWLockExclusive(&lock);
        size_t mask = align - 1;
        size_t aligned = (cur_off + mask) & ~mask;
        if (!cur_slab || aligned + bytes > kSlabBytes) {
            size_t alloc_sz = (bytes > kSlabBytes) ? ((bytes + 4095) & ~size_t(4095)) : kSlabBytes;
            cur_slab = reinterpret_cast<uint8_t*>(
                VirtualAlloc(nullptr, alloc_sz, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
            cur_off = 0;
            aligned = 0;
        }
        void* out = nullptr;
        if (cur_slab) {
            out = cur_slab + aligned;
            cur_off = aligned + bytes;
        }
        ReleaseSRWLockExclusive(&lock);
        return out;
    }
};

struct AstSlot {
    std::atomic<uintptr_t> key{0};
    uint32_t var_id = 0;
};

struct CountryPtrSlot {
    std::atomic<uintptr_t> cv_ptr{0};
    std::atomic<uint32_t>  country_id{0};
};

struct InternedString {
    std::string storage;
    eu4::MsvcString msvc{};
};

struct BlockCacheSlot {
    std::atomic<uintptr_t> key{0};
    CompiledBlock*   block = nullptr;
    CompiledTrigger* if_limit_trig = nullptr;
    void*            if_else_obj = nullptr;
    uint8_t          kind = 0;
    uint8_t          has_else = 0;
};

struct TrigCacheSlot {
    std::atomic<uintptr_t> key{0};
    CompiledTrigger* trig = nullptr;
};

enum EventCacheState : uint8_t {
    EV_FALLBACK = 0,
    EV_FALSE    = 1,
    EV_TRUE     = 2,
    EV_COMPILED = 3,
};
// 64-byte K-SWI Tier-0 EventCertSlot: 0B Trigger-JIT required for instant O(1) rejection!
struct alignas(64) EventCacheSlot {
    std::atomic<uintptr_t> key{0};
    CompiledTrigger*       trig = nullptr;
    int32_t                min_year = -1000000;
    uint32_t               cached_gflag_epoch = 0;
    uint16_t               dlc_mask = 0;
    uint16_t               req_gflag_id = 0xFFFFu;
    uint8_t                state = EV_FALLBACK;
    uint8_t                req_ai = 0;       // 0=any, 1=must_be_ai, 2=must_be_human
    uint8_t                req_war = 0;      // 0=any, 1=must_be_at_war, 2=must_be_peace
    uint8_t                req_subj = 0;     // 0=any, 1=must_be_subject, 2=must_be_indep
    uint8_t                cached_gflag_val = 0;
    uint8_t                has_tier0_guards = 0;
    uint8_t                pad_[6]{};
};
static_assert(sizeof(EventCacheSlot) == 64, "EventCacheSlot must fit in 1 cache line");

std::atomic<uint32_t> g_global_flag_epoch{1};
bool                  g_flag_hooks_installed = false;
std::atomic<uint64_t> g_kswi_tier0_skips{0};

struct LocalArithStep {
    uint8_t  eff_op;
    uint8_t  trig_op;
    uint16_t eff_lhs;
    uint16_t eff_rhs;
    uint16_t trig_lhs;
    uint16_t trig_rhs;
    int32_t  eff_imm;
    int32_t  trig_imm;
};

struct CompiledVarArith {
    uint32_t step_count;
    bool     pure_local;
    LocalArithStep steps[1];
};

struct VarArithSlot {
    std::atomic<uintptr_t> key{0};
    CompiledVarArith* va = nullptr;
};

AccelConfig g_cfg{};
uintptr_t g_eu4_base = 0;
double g_qpc_to_ms = 0.0;

uintptr_t g_vtbl_set = 0;
uintptr_t g_vtbl_chg = 0;
uintptr_t g_vtbl_sub = 0;
uintptr_t g_vtbl_mul = 0;
uintptr_t g_vtbl_div = 0;
uintptr_t g_vtbl_if  = 0;
uintptr_t g_vtbl_chk = 0;
uintptr_t g_vtbl_iseq = 0;
uintptr_t g_vtbl_prov_flag = 0;
uintptr_t g_vtbl_ctry_flag = 0;
uintptr_t g_vtbl_or        = 0;
uintptr_t g_vtbl_not       = 0;
uintptr_t g_vtbl_estate1   = 0;
uintptr_t g_vtbl_estate2   = 0;
uintptr_t g_vtbl_custom_tooltip = 0;
uintptr_t g_vtbl_add_prov_mod   = 0;
uintptr_t g_vtbl_rem_prov_mod   = 0;
uintptr_t g_vtbl_add_ctry_mod   = 0;
uintptr_t g_vtbl_rem_ctry_mod   = 0;
uintptr_t g_vtbl_has_prov_mod   = 0;
uintptr_t g_vtbl_has_ctry_mod   = 0;
uintptr_t g_vtbl_and_bool_wrap  = 0;
uintptr_t g_vtbl_scope_switch   = 0;
uintptr_t g_vtbl_has_dlc        = 0;
uintptr_t g_vtbl_trig_gov_ref   = 0;
uintptr_t g_vtbl_trig_gov_attr  = 0;
uintptr_t g_vtbl_trig_gov_flag  = 0;
uintptr_t g_vtbl_trig_overlord  = 0;
uintptr_t g_vtbl_trig_ctry_int  = 0;
uintptr_t g_vtbl_trig_prov_ptr  = 0;
uintptr_t g_vtbl_trig_is_year   = 0;
uintptr_t g_vtbl_trig_ai        = 0;
uintptr_t g_vtbl_trig_is_at_war = 0;
uintptr_t g_vtbl_trig_is_subj   = 0;
uintptr_t g_vtbl_has_glob_flag  = 0;
uintptr_t g_fn_and_eval    = 0;

GenericSlabPool g_chunk_pool{};
GenericSlabPool g_jit_pool{};
FlatTable* g_prov_tables = nullptr;
FlatTable* g_country_tables = nullptr;
AstSlot* g_ast_cache = nullptr;
CountryPtrSlot* g_country_ptr_map = nullptr;
BlockCacheSlot* g_block_cache = nullptr;
TrigCacheSlot* g_trig_cache = nullptr;
EventCacheSlot* g_event_cache = nullptr;
VarArithSlot* g_var_arith_cache = nullptr;

constexpr uint32_t kInternHashSize = 65536u;
constexpr uint32_t kInternHashMask = kInternHashSize - 1u;

// 32-byte Umbra German-String slot: 12B inline prefix eliminates pointer chasing for >80% of variable names!
struct InternHashSlot {
    uint64_t              hash;
    char                  prefix[12];
    uint16_t              len;
    uint16_t              pad_;
    std::atomic<uint32_t> var_id; // 0 = empty, >0 = valid var_id (published with release)
};
static_assert(sizeof(InternHashSlot) == 32, "InternHashSlot must be 32 bytes");

SRWLOCK g_intern_lock = SRWLOCK_INIT;
InternHashSlot* g_intern_table = nullptr;
InternedString* g_id_to_str = nullptr;
uint16_t* g_var_sort_rank = nullptr;
std::atomic<uint32_t> g_next_var_id{1};

std::atomic<uint64_t> g_verify_ops{0};
std::atomic<uint64_t> g_verify_mismatches{0};
uint64_t g_fallback_localvar = 0;
uint64_t g_overlay_localvar_hits = 0;
uint64_t g_overlay_localvar_misses = 0;
uint64_t g_fast_localvar_exec = 0;
std::atomic<uint64_t> g_flush_count{0};
std::atomic<uint64_t> g_import_count{0};
uint64_t g_fast_readmember_cnt = 0;
uint64_t g_fast_savewrite_calls = 0;
uint64_t g_fast_savewrite_vars = 0;
uint64_t g_fast_savewrite_flushes_avoided = 0;
int64_t  g_fast_savewrite_qpc = 0;
SRWLOCK  g_sorted_var_lock = SRWLOCK_INIT;
std::vector<uint16_t> g_sorted_var_ids;
uint32_t g_sorted_var_gen = 0;
std::atomic<uint64_t> g_bytecode_blocks_compiled{0};
uint64_t g_bytecode_ops_executed = 0;
uint64_t g_jit_exec_calls = 0;
uint64_t g_vm_tier0_calls = 0;
std::atomic<uint64_t> g_if_branches_compiled{0};
std::atomic<uint64_t> g_logic_flattened_ops{0};
std::atomic<uint64_t> g_trigs_compiled{0};
std::atomic<uint64_t> g_trigs_fused_executed{0};
std::atomic<uint64_t> g_trig_jit_calls{0};
std::atomic<uint64_t> g_simd_flag_checks{0};
uint64_t g_div0_fast_cnt = 0;
uint64_t g_round_fast_cnt = 0;
uint64_t g_mod_fast_cnt = 0;
uint64_t g_loc_var_syncs = 0;
uint64_t g_estate_coalesced = 0;
uint64_t g_estate_startup_coalesced = 0;
uint64_t g_estate_executed = 0;
uint64_t g_prov_mod_noop_skips = 0;
uint64_t g_prov_mod_coalesced = 0;
uint64_t g_prov_mod_flushed = 0;
uint64_t g_ctry_mod_coalesced = 0;
uint64_t g_ctry_mod_flushed = 0;
uint64_t g_while_fast_calls = 0;
uint64_t g_while_fast_iters = 0;
std::atomic<uint64_t> g_fast_has_prov_mod{0};
std::atomic<uint64_t> g_fast_has_ctry_mod{0};
std::atomic<uint64_t> g_bitset_flag_hits{0};
std::atomic<uint64_t> g_fast_event_can_trig{0};
std::atomic<uint64_t> g_fast_event_dlc_skips{0};
uint64_t g_fast_if_early_false = 0;
std::atomic<uint64_t> g_fast_native_trig_hits{0};
std::atomic<uint64_t> g_has_dlc_folded{0};
std::atomic<uint64_t> g_and_wrap_flattened{0};
std::atomic<uint64_t> g_scope_switch_fast{0};
std::atomic<uint64_t> g_trig_verified{0};
std::atomic<uint64_t> g_trig_mismatches{0};
std::atomic<uint32_t> g_trig_mismatch_logged{0};

thread_local int32_t t_in_trig_verify = 0;
thread_local bool    t_force_native_trig = false;

// Zero-contention multi-thread counter increment (batches 256 per thread to avoid false sharing on TBB workers).
#define HOT_INC(atom_var) do { \
    thread_local uint32_t tl_b_ = 0; \
    if ((++tl_b_ & 255u) == 0u) (atom_var).fetch_add(256u, std::memory_order_relaxed); \
} while (0)

constexpr uint32_t kMaxDirtyEstates = 256;
constexpr uint32_t kMaxDirtyProvMods = 256;
constexpr uint32_t kMaxDirtyCtryMods = 256;
struct DirtyProvModEntry {
    void* prov;
    bool  needs_revolt;
};
struct DirtyCtryModEntry {
    uint64_t country;
    uint64_t src_file;
    uint8_t  flag_r8;
    uint8_t  mask;
};
thread_local int32_t  t_estate_batch_depth = 0;
thread_local bool     t_flushing_estates = false;
thread_local uint64_t t_dirty_estates[kMaxDirtyEstates]{};
thread_local uint32_t t_dirty_estate_cnt = 0;
thread_local DirtyProvModEntry t_dirty_prov_mods[kMaxDirtyProvMods]{};
thread_local uint32_t t_dirty_prov_mod_cnt = 0;
thread_local DirtyCtryModEntry t_dirty_ctry_mods[kMaxDirtyCtryMods]{};
thread_local uint32_t t_dirty_ctry_mod_cnt = 0;
thread_local int32_t  t_in_ctry_mod_eff = 0;
thread_local int32_t  t_bypass_flat_vars = 0;

__forceinline bool HasAnyDirtyBatch() {
    return (t_dirty_estate_cnt | t_dirty_prov_mod_cnt | t_dirty_ctry_mod_cnt) != 0;
}

std::atomic<int64_t> g_xray_daily_sub_qpc{0};
std::atomic<int64_t> g_xray_monthly_sub_qpc{0};
std::atomic<int64_t> g_xray_calc_mod_qpc{0};
std::atomic<int64_t> g_xray_calc_mod_startup_qpc{0};
std::atomic<uint64_t> g_xray_calc_mod_calls{0};
std::atomic<uint64_t> g_xray_calc_mod_startup_calls{0};

constexpr uint32_t kMaxCalcModCallers = 128;
struct CalcModCallerSlot {
    std::atomic<uintptr_t> key{0};
    uintptr_t src_ptr = 0;
    uint8_t   flag_r8 = 0;
    uint64_t  calls = 0;
    int64_t   qpc = 0;
    uint64_t  startup_calls = 0;
    int64_t   startup_qpc = 0;
};
CalcModCallerSlot g_calcmod_callers[kMaxCalcModCallers]{};

struct BenchCum {
    uint64_t days = 0;
    double total_ms = 0.0;
    double jan1_ms = 0.0; uint64_t jan1_n = 0;
    double jan2_ms = 0.0; uint64_t jan2_n = 0;
    double feb1_ms = 0.0; uint64_t feb1_n = 0;
    double month1_ms = 0.0; uint64_t month1_n = 0;
    double other_ms = 0.0; uint64_t other_n = 0;
};
BenchCum g_bench{};
bool g_csv_hdr = false;

using Fn4 = uint64_t(__fastcall*)(uint64_t, uint64_t, uint64_t, uint64_t);
using FnGetVar = int32_t*(__fastcall*)(void* cv, int32_t* out, const eu4::MsvcString* name);
using FnSetVar = void(__fastcall*)(void* cv, const eu4::MsvcString* name, const int32_t* val);
using FnHasVar = bool(__fastcall*)(void* cv, const eu4::MsvcString* name);
using FnGetFromScope = int32_t*(__fastcall*)(int32_t* out, void* scope, const eu4::MsvcString* name);
using FnEffExec = void(__fastcall*)(void* eff, void* scope, uint64_t a3, uint64_t a4);
using FnTrigEval = bool(__fastcall*)(void* trig, void* scope, uint64_t a3, uint64_t a4);
using FnGetSrcProv = int32_t(__fastcall*)(void* obj, void* scope);
using FnGetSrcCountry = uint64_t*(__fastcall*)(void* obj, uint64_t* out_tag, void* scope);
using FnReadFixed = bool(__fastcall*)(void* token, int32_t* out_val);
using FnReadError = void(__fastcall*)(void* reader);
using FnProvAddTempMod = void(__fastcall*)(void* prov, void* mod_def, int32_t dur, uint64_t zero, uint8_t hidden);
using FnProvRemTempMod = void(__fastcall*)(void* prov, void* mod_def);
using FnProvCalcRevolt = void(__fastcall*)(void* prov, uint64_t zero, uint8_t flag1);
using FnProvCalcMod = void(__fastcall*)(void* prov);
using FnModIsValid = bool(__fastcall*)(void* mod_def);
using FnCheckDlcFlag = bool(__fastcall*)(const uint8_t* global_dlc_byte);
using FnResolveTargetScope = void(__fastcall*)(void* out_scope, void* src_scope, void* target_desc);
using FnScopeDtor = void(__fastcall*)(void* scope);
using FnGetPtr1 = void*(__fastcall*)(void* obj);
using FnBool1 = bool(__fastcall*)(void* obj);
using FnBool2Ptr = bool(__fastcall*)(void* a, void* b);
using FnBool2I32 = bool(__fastcall*)(void* a, int32_t b);
using FnGetDateYear = int32_t(__fastcall*)(const void* date_ptr);

Fn4 g_orig_daily_update = nullptr;
Fn4 g_orig_daily_sub = nullptr;
Fn4 g_orig_monthly_sub = nullptr;
Fn4 g_orig_country_calc_mod = nullptr;
Fn4 g_orig_recalc_estate = nullptr;
Fn4 g_orig_ctry_34d160 = nullptr;
Fn4 g_orig_ctry_34dea0 = nullptr;
Fn4 g_orig_ctry_2e1670 = nullptr;
Fn4 g_orig_loc_resolve = nullptr;
Fn4 g_orig_flags_set = nullptr;
Fn4 g_orig_flags_clear = nullptr;
Fn4 g_orig_flags_clear_all = nullptr;
Fn4 g_orig_flags_read_member = nullptr;
FnGetVar g_orig_get_var = nullptr;
FnSetVar g_orig_set_var = nullptr;
FnHasVar g_orig_has_var = nullptr;
FnGetFromScope g_orig_get_from_scope = nullptr;
FnEffExec g_orig_set_var_eff = nullptr;
FnEffExec g_orig_change_var_eff = nullptr;
FnEffExec g_orig_sub_var_eff = nullptr;
FnEffExec g_orig_mul_var_eff = nullptr;
FnEffExec g_orig_div_var_eff = nullptr;
FnEffExec g_orig_round_var_eff = nullptr;
FnEffExec g_orig_sqrt_var_eff = nullptr;
FnEffExec g_orig_mod_var_eff = nullptr;
FnTrigEval g_orig_check_trig = nullptr;
FnTrigEval g_orig_iseq_trig = nullptr;
FnTrigEval g_orig_var_arith_trig = nullptr;
FnTrigEval g_orig_has_prov_flag = nullptr;
FnTrigEval g_orig_has_ctry_flag = nullptr;
Fn4 g_orig_write_members = nullptr;
Fn4 g_orig_prov_write_members = nullptr;
Fn4 g_orig_country_write_members = nullptr;
Fn4 g_orig_read_member = nullptr;
Fn4 g_orig_prov_reset = nullptr;
Fn4 g_orig_country_reset = nullptr;
Fn4 g_orig_map_clear = nullptr;
Fn4 g_orig_mut1 = nullptr;
Fn4 g_orig_mut2 = nullptr;
Fn4 g_orig_mut3 = nullptr;
Fn4 g_orig_mut4 = nullptr;
Fn4 g_orig_change_tags = nullptr;
FnEffExec g_orig_compound_eff = nullptr;
FnEffExec g_orig_if_eff = nullptr;
FnEffExec g_orig_while_eff = nullptr;
FnEffExec g_orig_add_prov_mod = nullptr;
FnEffExec g_orig_rem_prov_mod = nullptr;
FnEffExec g_orig_add_ctry_mod = nullptr;
FnEffExec g_orig_rem_ctry_mod = nullptr;
FnTrigEval g_orig_and_trig = nullptr;
FnTrigEval g_orig_or_trig = nullptr;
FnTrigEval g_orig_not_trig = nullptr;
FnTrigEval g_orig_has_prov_mod = nullptr;
FnTrigEval g_orig_has_ctry_mod = nullptr;
FnTrigEval g_orig_and_bool_wrap = nullptr;
FnTrigEval g_orig_scope_switch_trig = nullptr;
FnTrigEval g_orig_event_can_trigger = nullptr;

FnGetSrcProv g_fn_eff_src_prov = nullptr;
FnGetSrcCountry g_fn_eff_src_country = nullptr;
FnGetSrcProv g_fn_trig_src_prov = nullptr;
FnGetSrcCountry g_fn_trig_src_country = nullptr;
FnReadFixed g_fn_read_fixed = nullptr;
FnReadError g_fn_read_error = nullptr;
FnProvAddTempMod g_fn_prov_add_mod = nullptr;
FnProvRemTempMod g_fn_prov_rem_mod = nullptr;
FnProvCalcRevolt g_fn_prov_calc_revolt = nullptr;
FnProvCalcMod g_fn_prov_calc_mod = nullptr;
FnCheckDlcFlag g_fn_check_dlc = nullptr;
FnResolveTargetScope g_fn_resolve_target_scope = nullptr;
FnScopeDtor g_fn_cscope_dtor = nullptr;
FnGetPtr1 g_fn_get_country_gov = nullptr;
FnBool1 g_fn_gov_check_7ac920 = nullptr;
FnGetPtr1 g_fn_get_overlord = nullptr;
FnBool2Ptr g_fn_gov_attr_7b1a80 = nullptr;
FnBool2I32 g_fn_gov_ref_7a6020 = nullptr;
FnBool2I32 g_fn_gov_ref_7a6650 = nullptr;
FnTrigEval g_fn_has_dlc_eval = nullptr;
FnTrigEval g_fn_orig_gov_ref = nullptr;
FnTrigEval g_fn_orig_gov_attr = nullptr;
FnTrigEval g_fn_orig_gov_flag = nullptr;
FnTrigEval g_fn_orig_overlord_b = nullptr;
FnTrigEval g_fn_orig_ctry_int = nullptr;
FnTrigEval g_fn_orig_prov_ptr = nullptr;
FnGetDateYear g_fn_get_date_year = nullptr;
FnTrigEval g_fn_orig_is_year = nullptr;
FnTrigEval g_fn_orig_ai = nullptr;
FnTrigEval g_fn_orig_is_at_war = nullptr;
FnTrigEval g_fn_orig_is_subj = nullptr;
FnTrigEval g_fn_orig_has_glob_flag = nullptr;

void LogLine(const char* path, const char* line) {
    eu4_log::AppendLinePath(path, line);
}

void ReportMismatch(const char* where, const char* var_name, int32_t flat_v, int32_t native_v, uintptr_t cv) {
    uint64_t n = g_verify_mismatches.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n <= 100) {
        char buf[320];
        sprintf_s(buf, "[MISMATCH #%llu] %s var='%s' flat=%d native=%d cv=0x%llX",
                  static_cast<unsigned long long>(n), where, var_name ? var_name : "?",
                  flat_v, native_v, static_cast<unsigned long long>(cv));
        LogLine(g_cfg.verify_log_path, buf);
    }
}

__forceinline int32_t FastGetLocalVarDepth() {
    const auto* tbl = *reinterpret_cast<const uint64_t* const*>(g_eu4_base + eu4::RVA_g_LocalVarDepth + 8);
    if (!tbl) return 0;
    thread_local const uint64_t* tl_tbl = nullptr;
    thread_local const int32_t*  tl_ptr = nullptr;
    if (tbl == tl_tbl && tl_ptr) return *tl_ptr;

    uint32_t tid = __readgsdword(0x48);
    uint64_t hash = static_cast<uint64_t>(tid) * 0x9e3779b97f4a7c15ULL;
    const uint64_t* cur = tbl;
    while (cur) {
        uint64_t log2_sz = cur[1];
        uint64_t mask = (1ULL << log2_sz) - 1ULL;
        uint64_t idx = hash >> (64 - log2_sz);
        for (;;) {
            const auto* ent = reinterpret_cast<const uint8_t*>(cur) + ((idx + 1) << 4);
            uint32_t key = *reinterpret_cast<const uint32_t*>(ent);
            if (key == 0) break;
            if (key == tid) {
                const int32_t* val_ptr = *reinterpret_cast<const int32_t* const*>(ent + 8);
                if (val_ptr) {
                    tl_tbl = tbl;
                    tl_ptr = val_ptr;
                    return *val_ptr;
                }
                return 0;
            }
            idx = (idx + 1) & mask;
        }
        cur = reinterpret_cast<const uint64_t*>(cur[0]);
    }
    return 0;
}

__forceinline bool SimdScanU16Array(const uint16_t* beg, const uint16_t* end, uint16_t flag_id) {
    if (!beg || beg >= end) return false;
    ptrdiff_t n = end - beg;
    if (n >= 8) {
        __m128i needle = _mm_set1_epi16(static_cast<short>(flag_id));
        const uint16_t* p = beg;
        const uint16_t* vec_end = beg + (n & ~ptrdiff_t(7));
        for (; p < vec_end; p += 8) {
            __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
            if (_mm_movemask_epi8(_mm_cmpeq_epi16(v, needle)) != 0) return true;
        }
        for (; p < end; ++p) {
            if (*p == flag_id) return true;
        }
        return false;
    }
    for (const uint16_t* p = beg; p < end; ++p) {
        if (*p == flag_id) return true;
    }
    return false;
}

__forceinline bool CheckProvFlagSimd(int32_t pid, uint16_t flag_id) {
    if (pid <= 0 || static_cast<uint32_t>(pid) >= kMaxProvinces) return false;
    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) return false;
    uintptr_t prov_arr = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
    if (!prov_arr) return false;
    const auto* prov = reinterpret_cast<const uint8_t*>(prov_arr + static_cast<uintptr_t>(pid) * eu4::OFF_Province_Stride);
    const auto* b1 = *reinterpret_cast<const uint16_t* const*>(prov + eu4::OFF_Province_Flags1);
    const auto* e1 = *reinterpret_cast<const uint16_t* const*>(prov + eu4::OFF_Province_Flags1 + 8);
    if (SimdScanU16Array(b1, e1, flag_id)) return true;
    const auto* b2 = *reinterpret_cast<const uint16_t* const*>(prov + eu4::OFF_Province_Flags2);
    const auto* e2 = *reinterpret_cast<const uint16_t* const*>(prov + eu4::OFF_Province_Flags2 + 8);
    return SimdScanU16Array(b2, e2, flag_id);
}

__forceinline bool CheckCountryFlagSimd(int16_t cid, uint16_t flag_id) {
    if (cid < 0 || static_cast<uint32_t>(cid) >= kMaxCountries) return false;
    uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
    if (!cm) return false;
    int32_t cnt = *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C);
    if (cnt <= 0 || cid >= cnt) return false;
    const auto* arr = *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array);
    if (!arr || !arr[cid]) return false;
    const auto* country = reinterpret_cast<const uint8_t*>(arr[cid]);
    const auto* b1 = *reinterpret_cast<const uint16_t* const*>(country + eu4::OFF_Country_Flags1);
    const auto* e1 = *reinterpret_cast<const uint16_t* const*>(country + eu4::OFF_Country_Flags1 + 8);
    if (SimdScanU16Array(b1, e1, flag_id)) return true;
    const auto* b2 = *reinterpret_cast<const uint16_t* const*>(country + eu4::OFF_Country_Flags2);
    const auto* e2 = *reinterpret_cast<const uint16_t* const*>(country + eu4::OFF_Country_Flags2 + 8);
    return SimdScanU16Array(b2, e2, flag_id);
}

bool __fastcall JitProvFlagCb(void* scope, uint16_t flag_id) {
    HOT_INC(g_simd_flag_checks);
    if (eu4_xray::IsDeepXRayEnabled()) eu4_xray::RecordFeb1Flag(eu4_xray::FSRC_JIT_PROV, flag_id);
    int32_t pid = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(scope) + 0x28);
    bool bres = false;
    if (mt_custom::TryQueryProvFlagBitset(pid, flag_id, bres)) {
        HOT_INC(g_bitset_flag_hits);
        return bres;
    }
    return CheckProvFlagSimd(pid, flag_id);
}

bool __fastcall JitCountryFlagCb(void* scope, uint16_t flag_id) {
    HOT_INC(g_simd_flag_checks);
    if (eu4_xray::IsDeepXRayEnabled()) eu4_xray::RecordFeb1Flag(eu4_xray::FSRC_JIT_CTRY, flag_id);
    auto* sc = reinterpret_cast<const uint8_t*>(scope);
    uint32_t off = (sc[0x4B] != 0) ? 0x44u : 0x2Cu;
    uint64_t tag = *reinterpret_cast<const uint64_t*>(sc + off);
    if ((tag >> 56) == 0) return false;
    return CheckCountryFlagSimd(static_cast<int16_t>(tag >> 32), flag_id);
}

__forceinline uint64_t RapidMixVar(uint64_t a, uint64_t b) {
    uint64_t hi = 0;
    uint64_t lo = _umul128(a, b, &hi);
    return lo ^ hi;
}

__forceinline uint64_t HashVarSlice64(const char* s, size_t len) {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(s);
    size_t rem = len;
    uint64_t h = 0x2D358DCCAA6C78A5ULL ^ (static_cast<uint64_t>(len) * 0x8BB84B93962EACC9ULL);
    while (rem >= 8u) {
        uint64_t w = 0;
        memcpy(&w, p, 8);
        h = RapidMixVar(h ^ w, 0xE7037ED1A0B428DBULL);
        p += 8;
        rem -= 8;
    }
    if (rem > 0) {
        uint64_t tail = 0;
        for (size_t i = 0; i < rem; ++i) tail |= static_cast<uint64_t>(p[i]) << (i * 8);
        h = RapidMixVar(h ^ tail, 0xA0761D6478BD642FULL);
    }
    h = RapidMixVar(h ^ len, 0x8BB84B93962EACC9ULL);
    return h ? h : 1ULL;
}

// Lock-free zero-allocation lookup in 65536-slot Umbra 12B German-String table!
__forceinline uint16_t FindExistingVarId(const char* s, size_t len) {
    if (!s || len == 0 || len > 512 || !g_intern_table) return 0;
    uint64_t h = HashVarSlice64(s, len);
    uint32_t idx = static_cast<uint32_t>(h ^ (h >> 32)) & kInternHashMask;
    size_t plen = (len < 12u) ? len : 12u;
    for (;;) {
        const InternHashSlot& sl = g_intern_table[idx];
        uint32_t id = sl.var_id.load(std::memory_order_acquire);
        if (id == 0) return 0;
        if (sl.hash == h && sl.len == len && memcmp(sl.prefix, s, plen) == 0) {
            if (len <= 12u || memcmp(g_id_to_str[id].storage.data(), s, len) == 0) {
                return static_cast<uint16_t>(id);
            }
        }
        idx = (idx + 1u) & kInternHashMask;
    }
}

uint16_t InternSlice(const char* s, size_t len) {
    if (!s || len == 0 || len > 512 || !g_intern_table) return 0;
    uint16_t fast = FindExistingVarId(s, len);
    if (fast != 0) return fast;

    AcquireSRWLockExclusive(&g_intern_lock);
    uint64_t h = HashVarSlice64(s, len);
    uint32_t idx = static_cast<uint32_t>(h ^ (h >> 32)) & kInternHashMask;
    size_t plen = (len < 12u) ? len : 12u;
    for (;;) {
        InternHashSlot& sl = g_intern_table[idx];
        uint32_t cur = sl.var_id.load(std::memory_order_relaxed);
        if (cur == 0) break;
        if (sl.hash == h && sl.len == len && memcmp(sl.prefix, s, plen) == 0) {
            if (len <= 12u || memcmp(g_id_to_str[cur].storage.data(), s, len) == 0) {
                ReleaseSRWLockExclusive(&g_intern_lock);
                return static_cast<uint16_t>(cur);
            }
        }
        idx = (idx + 1u) & kInternHashMask;
    }

    uint32_t nid = g_next_var_id.load(std::memory_order_relaxed);
    if (nid >= kMaxVarIds || nid >= (kInternHashSize * 3u) / 4u) {
        ReleaseSRWLockExclusive(&g_intern_lock);
        return 0;
    }
    uint16_t id = static_cast<uint16_t>(nid);
    InternedString& slot = g_id_to_str[id];
    slot.storage.assign(s, len);
    if (slot.storage.capacity() < 16) slot.storage.reserve(32);
    slot.msvc.ptr  = slot.storage.data();
    slot.msvc.size = slot.storage.size();
    slot.msvc.cap  = slot.storage.capacity();

    InternHashSlot& hsl = g_intern_table[idx];
    hsl.hash = h;
    memset(hsl.prefix, 0, sizeof(hsl.prefix));
    memcpy(hsl.prefix, s, plen);
    hsl.len  = static_cast<uint16_t>(len);
    hsl.var_id.store(id, std::memory_order_release);

    g_next_var_id.store(nid + 1, std::memory_order_release);
    ReleaseSRWLockExclusive(&g_intern_lock);
    return id;
}

__forceinline uint16_t InternByContent(const eu4::MsvcString* ms) {
    if (!ms) return 0;
    return InternSlice(ms->c_str(), ms->size);
}

__forceinline uint16_t InternAstString(const eu4::MsvcString* ast_str) {
    uintptr_t k = reinterpret_cast<uintptr_t>(ast_str);
    uint32_t idx = static_cast<uint32_t>((k * 0x9e3779b97f4a7c15ULL) >> (64 - 18)) & kAstCacheMask;
    for (uint32_t probe = 0; probe < 16; ++probe) {
        AstSlot& slot = g_ast_cache[(idx + probe) & kAstCacheMask];
        uintptr_t cur = slot.key.load(std::memory_order_acquire);
        if (cur == k) return static_cast<uint16_t>(slot.var_id);
        if (cur == 0) {
            uint16_t id = InternByContent(ast_str);
            if (id == 0) return 0;
            uintptr_t expected = 0;
            if (slot.key.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
                slot.var_id = id;
                slot.key.store(k, std::memory_order_release);
                return id;
            }
            if (expected == k) return static_cast<uint16_t>(slot.var_id);
            if (expected == 1) {
                while (slot.key.load(std::memory_order_acquire) == 1) { _mm_pause(); }
                if (slot.key.load(std::memory_order_acquire) == k) return static_cast<uint16_t>(slot.var_id);
            }
        } else if (cur == 1) {
            while (slot.key.load(std::memory_order_acquire) == 1) { _mm_pause(); }
            if (slot.key.load(std::memory_order_acquire) == k) return static_cast<uint16_t>(slot.var_id);
        }
    }
    return InternByContent(ast_str);
}

__forceinline bool VerifyCountryPtrCid(uintptr_t cv, uint32_t cid) {
    if (cid >= kMaxCountries) return false;
    uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
    if (!cm) return false;
    int32_t cnt = *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C);
    if (cnt <= 0 || cid >= static_cast<uint32_t>(cnt)) return false;
    const auto* arr = *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array);
    if (!arr) return false;
    uintptr_t cptr = arr[cid];
    return cptr != 0 && (cptr + eu4::OFF_Country_Variables) == cv;
}

void RegisterCountryPtr(uintptr_t cv, uint32_t cid) {
    uint32_t idx = static_cast<uint32_t>((cv * 0x9e3779b97f4a7c15ULL) >> (64 - 14)) & kCountryMapMask;
    uint32_t first_stale = UINT32_MAX;
    uint32_t first_empty = UINT32_MAX;
    for (uint32_t probe = 0; probe < 64; ++probe) {
        uint32_t sidx = (idx + probe) & kCountryMapMask;
        CountryPtrSlot& slot = g_country_ptr_map[sidx];
        uintptr_t cur = slot.cv_ptr.load(std::memory_order_acquire);
        while (cur == 1) {
            _mm_pause();
            cur = slot.cv_ptr.load(std::memory_order_acquire);
        }
        if (cur == cv) {
            slot.country_id.store(cid, std::memory_order_release);
            return;
        }
        if (cur == 0) {
            if (first_empty == UINT32_MAX) first_empty = sidx;
            break;
        }
        if (first_stale == UINT32_MAX && !VerifyCountryPtrCid(cur, slot.country_id.load(std::memory_order_acquire))) {
            first_stale = sidx;
        }
    }

    uint32_t start = (first_stale != UINT32_MAX) ? first_stale
                   : ((first_empty != UINT32_MAX) ? first_empty : idx);
    for (uint32_t step = 0; step < 64; ++step) {
        CountryPtrSlot& slot = g_country_ptr_map[(start + step) & kCountryMapMask];
        for (;;) {
            uintptr_t cur = slot.cv_ptr.load(std::memory_order_acquire);
            if (cur == 1) {
                _mm_pause();
                continue;
            }
            if (cur == cv) {
                slot.country_id.store(cid, std::memory_order_release);
                return;
            }
            if (cur == 0 || !VerifyCountryPtrCid(cur, slot.country_id.load(std::memory_order_acquire))) {
                uintptr_t expected = cur;
                if (slot.cv_ptr.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
                    slot.country_id.store(cid, std::memory_order_relaxed);
                    slot.cv_ptr.store(cv, std::memory_order_release);
                    return;
                }
                continue;
            }
            break;
        }
    }
}

__forceinline FlatTable* LookupTableForCVariables(void* cv_void) {
    uintptr_t cv = reinterpret_cast<uintptr_t>(cv_void);
    if (!cv) return nullptr;

    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (gs) {
        uintptr_t prov_arr = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
        if (prov_arr) {
            uintptr_t base_cv = prov_arr + eu4::OFF_Province_Variables;
            if (cv >= base_cv) {
                uintptr_t diff = cv - base_cv;
                if (diff < static_cast<uintptr_t>(kMaxProvinces) * eu4::OFF_Province_Stride) {
                    uintptr_t pid = diff / eu4::OFF_Province_Stride;
                    if (pid * eu4::OFF_Province_Stride == diff) {
                        return &g_prov_tables[pid];
                    }
                }
            }
        }
    }

    uint32_t idx = static_cast<uint32_t>((cv * 0x9e3779b97f4a7c15ULL) >> (64 - 14)) & kCountryMapMask;
    for (uint32_t probe = 0; probe < 64; ++probe) {
        CountryPtrSlot& slot = g_country_ptr_map[(idx + probe) & kCountryMapMask];
        uintptr_t cur = slot.cv_ptr.load(std::memory_order_acquire);
        while (cur == 1) {
            _mm_pause();
            cur = slot.cv_ptr.load(std::memory_order_acquire);
        }
        if (cur == cv) {
            uint32_t cid = slot.country_id.load(std::memory_order_acquire);
            if (VerifyCountryPtrCid(cv, cid)) {
                return &g_country_tables[cid];
            }
            uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
            if (cm) {
                const auto* arr = *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array);
                int32_t cnt = *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C);
                if (arr && cnt > 0) {
                    uint32_t lim = static_cast<uint32_t>(cnt);
                    if (lim > kMaxCountries) lim = kMaxCountries;
                    for (uint32_t i = 0; i < lim; ++i) {
                        if (arr[i] && (arr[i] + eu4::OFF_Country_Variables) == cv) {
                            slot.country_id.store(i, std::memory_order_release);
                            return &g_country_tables[i];
                        }
                    }
                }
            }
            return nullptr;
        }
        if (cur == 0) break;
    }

    uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
    if (cm) {
        const auto* arr = *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array);
        int32_t cnt = *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C);
        if (arr && cnt > 0) {
            uint32_t lim = static_cast<uint32_t>(cnt);
            if (lim > kMaxCountries) lim = kMaxCountries;
            for (uint32_t i = 0; i < lim; ++i) {
                if (arr[i] && (arr[i] + eu4::OFF_Country_Variables) == cv) {
                    RegisterCountryPtr(cv, i);
                    return &g_country_tables[i];
                }
            }
        }
    }

    return nullptr;
}

__forceinline FlatTable* ResolveProvTable(int32_t pid, void*& out_cv) {
    if (pid < 0 || static_cast<uint32_t>(pid) >= kMaxProvinces) return nullptr;
    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) return nullptr;
    uintptr_t prov_arr = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
    if (!prov_arr) return nullptr;
    out_cv = reinterpret_cast<void*>(prov_arr + static_cast<uintptr_t>(pid) * eu4::OFF_Province_Stride + eu4::OFF_Province_Variables);
    return &g_prov_tables[pid];
}

__forceinline FlatTable* ResolveCountryTable(int16_t cid, void*& out_cv) {
    if (cid < 0 || static_cast<uint32_t>(cid) >= kMaxCountries) return nullptr;
    uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
    if (!cm) return nullptr;
    int32_t cnt = *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C);
    if (cnt <= 0 || cid >= cnt) return nullptr;
    const auto* arr = *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array);
    if (!arr) return nullptr;
    uintptr_t cptr = arr[cid];
    if (!cptr) return nullptr;
    uintptr_t cv = cptr + eu4::OFF_Country_Variables;
    out_cv = reinterpret_cast<void*>(cv);
    FlatTable* tbl = &g_country_tables[cid];
    if (tbl->bound_cv.load(std::memory_order_relaxed) != cv) {
        RegisterCountryPtr(cv, static_cast<uint32_t>(cid));
    }
    return tbl;
}

__forceinline FlatTable* ResolveReadScope(void* scope, void*& out_cv) {
    auto* sc = reinterpret_cast<const uint8_t*>(scope);
    int32_t pid = *reinterpret_cast<const int32_t*>(sc + 0x28);
    if (pid > 0) return ResolveProvTable(pid, out_cv);
    uint32_t off = (sc[0x4B] != 0) ? 0x44u : 0x2Cu;
    uint64_t tag = *reinterpret_cast<const uint64_t*>(sc + off);
    if ((tag >> 56) != 0) {
        return ResolveCountryTable(static_cast<int16_t>(tag >> 32), out_cv);
    }
    out_cv = nullptr;
    return nullptr;
}

__forceinline FlatTable* ResolveTargetScope(void* scope, void*& out_cv) {
    auto* sc = reinterpret_cast<const uint8_t*>(scope);
    uint32_t off = (sc[0x4B] != 0) ? 0x44u : 0x2Cu;
    uint64_t tag = *reinterpret_cast<const uint64_t*>(sc + off);
    if ((tag >> 56) != 0) {
        return ResolveCountryTable(static_cast<int16_t>(tag >> 32), out_cv);
    }
    int32_t pid = *reinterpret_cast<const int32_t*>(sc + 0x28);
    if (pid >= 0) return ResolveProvTable(pid, out_cv);
    out_cv = nullptr;
    return nullptr;
}

VarChunk* __fastcall GetOrAllocChunk(FlatTable* tbl, uint32_t ci) {
    VarChunk* c = tbl->chunks[ci].load(std::memory_order_acquire);
    if (c) return c;
    VarChunk* fresh = reinterpret_cast<VarChunk*>(g_chunk_pool.Alloc(sizeof(VarChunk), 64));
    if (!fresh) return nullptr;
    VarChunk* expected = nullptr;
    if (!tbl->chunks[ci].compare_exchange_strong(expected, fresh, std::memory_order_acq_rel)) {
        return expected;
    }
    uint16_t cur_max = tbl->max_chunk.load(std::memory_order_relaxed);
    while (cur_max <= ci && !tbl->max_chunk.compare_exchange_weak(cur_max, static_cast<uint16_t>(ci + 1), std::memory_order_relaxed)) {}
    return fresh;
}

void ClearTableChunks(FlatTable* tbl) {
    uint16_t mc = tbl->max_chunk.load(std::memory_order_acquire);
    for (uint32_t ci = 0; ci < mc; ++ci) {
        VarChunk* c = tbl->chunks[ci].load(std::memory_order_acquire);
        if (c) {
            memset(c->val, 0, sizeof(c->val));
            for (uint32_t w = 0; w < kChunkWords; ++w) {
                c->present[w] = 0;
                c->dirty[w]   = 0;
            }
        }
    }
    tbl->has_dirty.store(0, std::memory_order_relaxed);
}

void EnsureImported(FlatTable* tbl, void* cv) {
    uintptr_t cv_addr = reinterpret_cast<uintptr_t>(cv);
    uint64_t native_head = *reinterpret_cast<const uint64_t*>(cv_addr + 0x18);

    uint8_t st = tbl->state.load(std::memory_order_acquire);
    if (st == 2 &&
        tbl->bound_cv.load(std::memory_order_relaxed) == cv_addr &&
        tbl->bound_head.load(std::memory_order_relaxed) == native_head) {
        return;
    }

    AcquireSRWLockExclusive(&tbl->flush_lock);
    st = tbl->state.load(std::memory_order_acquire);
    if (st == 2 &&
        tbl->bound_cv.load(std::memory_order_relaxed) == cv_addr &&
        tbl->bound_head.load(std::memory_order_relaxed) == native_head) {
        ReleaseSRWLockExclusive(&tbl->flush_lock);
        return;
    }

    tbl->state.store(1, std::memory_order_release);
    ClearTableChunks(tbl);
    g_import_count.fetch_add(1, std::memory_order_relaxed);

    uintptr_t head = static_cast<uintptr_t>(native_head);
    if (head) {
        uintptr_t node = *reinterpret_cast<const uintptr_t*>(head);
        size_t guard = 0;
        while (node && node != head && guard < 100000) {
            const auto* key_str = reinterpret_cast<const eu4::MsvcString*>(node + 0x10);
            int32_t val = *reinterpret_cast<const int32_t*>(node + 0x30);
            uint16_t id = InternByContent(key_str);
            if (id != 0) {
                uint32_t ci = id >> kChunkShift;
                uint32_t slot = id & kChunkMask;
                VarChunk* c = GetOrAllocChunk(tbl, ci);
                if (c) {
                    c->val[slot] = val;
                    c->present[slot >> 6] |= (1ULL << (slot & 63));
                }
            }
            node = *reinterpret_cast<const uintptr_t*>(node);
            ++guard;
        }
    }

    tbl->bound_cv.store(cv_addr, std::memory_order_relaxed);
    tbl->bound_head.store(native_head, std::memory_order_relaxed);
    tbl->state.store(2, std::memory_order_release);
    ReleaseSRWLockExclusive(&tbl->flush_lock);
}

__forceinline int32_t FlatGetNoImport(FlatTable* tbl, uint16_t var_id) {
    VarChunk* c = tbl->chunks[var_id >> kChunkShift].load(std::memory_order_acquire);
    return c ? c->val[var_id & kChunkMask] : 0;
}

__forceinline void FlatSetNoImport(FlatTable* tbl, uint16_t var_id, int32_t val) {
    uint32_t ci = var_id >> kChunkShift;
    uint32_t slot = var_id & kChunkMask;
    VarChunk* c = GetOrAllocChunk(tbl, ci);
    if (!c) return;
    c->val[slot] = val;
    uint64_t bit = 1ULL << (slot & 63);
    // Single-writer (sim thread): zero LOCK OR overhead!
    c->present[slot >> 6] |= bit;
    if (!g_cfg.verify_mode) {
        c->dirty[slot >> 6] |= bit;
        if (tbl->has_dirty.load(std::memory_order_relaxed) == 0) {
            tbl->has_dirty.store(1, std::memory_order_release);
        }
    }
}

__forceinline int32_t FlatGet(FlatTable* tbl, void* cv, uint16_t var_id) {
    EnsureImported(tbl, cv);
    return FlatGetNoImport(tbl, var_id);
}

__forceinline bool FlatHas(FlatTable* tbl, void* cv, uint16_t var_id) {
    EnsureImported(tbl, cv);
    VarChunk* c = tbl->chunks[var_id >> kChunkShift].load(std::memory_order_acquire);
    if (!c) return false;
    uint32_t slot = var_id & kChunkMask;
    return (c->present[slot >> 6] & (1ULL << (slot & 63))) != 0;
}

__forceinline void FlatSet(FlatTable* tbl, void* cv, uint16_t var_id, int32_t val) {
    EnsureImported(tbl, cv);
    FlatSetNoImport(tbl, var_id, val);
}

__forceinline bool IsFlatTableBoundToCv(const FlatTable* tbl, const void* cv) {
    uintptr_t cv_addr = reinterpret_cast<uintptr_t>(cv);
    return tbl->state.load(std::memory_order_acquire) == 2 &&
           tbl->bound_cv.load(std::memory_order_relaxed) == cv_addr &&
           tbl->bound_head.load(std::memory_order_relaxed) == *reinterpret_cast<const uint64_t*>(cv_addr + 0x18);
}

void SyncSingleVarIfDirty(FlatTable* tbl, void* cv, uint16_t var_id) {
    if (!tbl || !cv || var_id == 0) return;
    if (!IsFlatTableBoundToCv(tbl, cv)) return;
    uint32_t ci = var_id >> kChunkShift;
    uint32_t slot = var_id & kChunkMask;
    VarChunk* c = tbl->chunks[ci].load(std::memory_order_acquire);
    if (!c) return;
    uint64_t bit = 1ULL << (slot & 63);
    if ((static_cast<const volatile uint64_t*>(c->dirty)[slot >> 6] & bit) == 0) return;

    // Single-writer invariant: UI thread reads dirty & syncs value under flush_lock WITHOUT clearing dirty[]!
    // Sim thread remains the sole writer to present[]/dirty[], eliminating all LOCK OR prefixes in JIT & VM.
    AcquireSRWLockExclusive(&tbl->flush_lock);
    if (IsFlatTableBoundToCv(tbl, cv)) {
        if ((static_cast<const volatile uint64_t*>(c->dirty)[slot >> 6] & bit) != 0) {
            int32_t v = static_cast<const volatile int32_t*>(c->val)[slot];
            g_orig_set_var(cv, &g_id_to_str[var_id].msvc, &v);
            ++g_loc_var_syncs;
        }
    }
    ReleaseSRWLockExclusive(&tbl->flush_lock);
}

void FlushTableToNative(FlatTable* tbl, void* cv) {
    if (!tbl || !cv) return;
    if (!IsFlatTableBoundToCv(tbl, cv)) return;
    if (!tbl->has_dirty.load(std::memory_order_acquire)) return;

    AcquireSRWLockExclusive(&tbl->flush_lock);
    if (IsFlatTableBoundToCv(tbl, cv) &&
        tbl->has_dirty.load(std::memory_order_acquire)) {
        g_flush_count.fetch_add(1, std::memory_order_relaxed);
        tbl->has_dirty.store(0, std::memory_order_release);
        uint16_t mc = tbl->max_chunk.load(std::memory_order_acquire);
        for (uint32_t ci = 0; ci < mc; ++ci) {
            VarChunk* c = tbl->chunks[ci].load(std::memory_order_acquire);
            if (!c) continue;
            for (uint32_t w = 0; w < kChunkWords; ++w) {
                uint64_t mask = c->dirty[w];
                if (!mask) continue;
                c->dirty[w] = 0;
                while (mask) {
                    unsigned long bit = 0;
                    _BitScanForward64(&bit, mask);
                    mask &= (mask - 1);
                    uint32_t slot = (w << 6) | static_cast<uint32_t>(bit);
                    uint32_t var_id = (ci << kChunkShift) | slot;
                    int32_t v = c->val[slot];
                    g_orig_set_var(cv, &g_id_to_str[var_id].msvc, &v);
                }
            }
        }
    }
    ReleaseSRWLockExclusive(&tbl->flush_lock);
}

void InvalidateTable(FlatTable* tbl) {
    if (!tbl) return;
    AcquireSRWLockExclusive(&tbl->flush_lock);
    tbl->state.store(0, std::memory_order_release);
    tbl->has_dirty.store(0, std::memory_order_release);
    ReleaseSRWLockExclusive(&tbl->flush_lock);
}

void FlushAllDirtyTables() {
    for (uint32_t i = 0; i < kMaxProvinces; ++i) {
        FlatTable* t = &g_prov_tables[i];
        if (t->has_dirty.load(std::memory_order_acquire)) {
            void* cv = reinterpret_cast<void*>(t->bound_cv.load(std::memory_order_relaxed));
            if (cv) FlushTableToNative(t, cv);
        }
    }
    for (uint32_t i = 0; i < kMaxCountries; ++i) {
        FlatTable* t = &g_country_tables[i];
        if (t->has_dirty.load(std::memory_order_acquire)) {
            void* cv = reinterpret_cast<void*>(t->bound_cv.load(std::memory_order_relaxed));
            if (cv) FlushTableToNative(t, cv);
        }
    }
}

void InvalidateAllCountryTables() {
    for (uint32_t i = 0; i < kMaxCountries; ++i) {
        if (g_country_tables[i].state.load(std::memory_order_relaxed) != 0) {
            InvalidateTable(&g_country_tables[i]);
        }
    }
}

void __fastcall JitDivZeroCb(void* eff, void* scope, uint64_t arg3, FlatTable* dst_tbl, FlatTable* rd_tbl) {
    void* dst_cv = reinterpret_cast<void*>(dst_tbl->bound_cv.load(std::memory_order_relaxed));
    if (dst_cv) FlushTableToNative(dst_tbl, dst_cv);
    g_orig_div_var_eff(eff, scope, arg3, 0);
    if (dst_cv) EnsureImported(dst_tbl, dst_cv);
    if (rd_tbl && rd_tbl != dst_tbl) {
        void* rd_cv = reinterpret_cast<void*>(rd_tbl->bound_cv.load(std::memory_order_relaxed));
        if (rd_cv) EnsureImported(rd_tbl, rd_cv);
    }
}

void FlushDirtyEstatesInternal(const char* reason = "unspecified", uintptr_t vtbl_rva = 0) {
    if (t_flushing_estates || !HasAnyDirtyBatch()) return;
    t_flushing_estates = true;

    // Dependency order: RecalcEstate (updates country+0x28C0 & prov+0x2DF0) -> CountryCalcMod (bit 1)
    // -> ProvCalcRevolt/ProvCalcMod -> Country secondary recalcs (bits 2/4/8).
    uint64_t estate_snap[kMaxDirtyEstates];
    uint32_t estate_cnt = 0;
    if (t_dirty_estate_cnt > 0) {
        estate_cnt = t_dirty_estate_cnt;
        t_dirty_estate_cnt = 0;
        memcpy(estate_snap, t_dirty_estates, estate_cnt * sizeof(uint64_t));
        uint64_t t0 = eu4_xray::IsDeepXRayEnabled() ? __rdtsc() : 0;
        for (uint32_t i = 0; i < estate_cnt; ++i) {
            g_orig_recalc_estate(estate_snap[i], 0, 0, 0);
            ++g_estate_executed;
        }
        if (t0) eu4_xray::RecordEstateFlush(reason, vtbl_rva, estate_cnt, __rdtsc() - t0);
    }

    DirtyCtryModEntry csnap[kMaxDirtyCtryMods];
    uint32_t ccnt = 0;
    if (t_dirty_ctry_mod_cnt > 0) {
        ccnt = t_dirty_ctry_mod_cnt;
        t_dirty_ctry_mod_cnt = 0;
        memcpy(csnap, t_dirty_ctry_mods, ccnt * sizeof(DirtyCtryModEntry));
        for (uint32_t i = 0; i < ccnt; ++i) {
            if (csnap[i].mask & 1u) {
                bool already_calc = false;
                if (csnap[i].flag_r8 == 0) {
                    for (uint32_t j = 0; j < estate_cnt; ++j) {
                        if (estate_snap[j] == csnap[i].country) { already_calc = true; break; }
                    }
                }
                if (!already_calc) {
                    g_orig_country_calc_mod(csnap[i].country, csnap[i].src_file, csnap[i].flag_r8, 0);
                }
            }
        }
    }

    if (t_dirty_prov_mod_cnt > 0) {
        uint32_t pcnt = t_dirty_prov_mod_cnt;
        t_dirty_prov_mod_cnt = 0;
        DirtyProvModEntry psnap[kMaxDirtyProvMods];
        memcpy(psnap, t_dirty_prov_mods, pcnt * sizeof(DirtyProvModEntry));
        for (uint32_t i = 0; i < pcnt; ++i) {
            if (psnap[i].needs_revolt) {
                g_fn_prov_calc_revolt(psnap[i].prov, 0, 1);
            }
            g_fn_prov_calc_mod(psnap[i].prov);
            ++g_prov_mod_flushed;
        }
    }

    if (ccnt > 0) {
        for (uint32_t i = 0; i < ccnt; ++i) {
            uint64_t c = csnap[i].country;
            uint8_t m = csnap[i].mask;
            if (m & 2u) g_orig_ctry_34d160(c, 0, 0, 0);
            if (m & 4u) g_orig_ctry_34dea0(c, 0, 0, 0);
            if (m & 8u) g_orig_ctry_2e1670(c, 0, 0, 0);
            ++g_ctry_mod_flushed;
        }
    }

    t_flushing_estates = false;
}

struct EstateBatchGuard {
    bool active = false;
    EstateBatchGuard() {
        if (!g_cfg.verify_mode && !t_flushing_estates) {
            ++t_estate_batch_depth;
            active = true;
        }
    }
    ~EstateBatchGuard() {
        if (active) {
            if (--t_estate_batch_depth == 0 && HasAnyDirtyBatch()) {
                FlushDirtyEstatesInternal("guard_exit", 0);
            }
        }
    }
};

bool IsPureCompoundVtbl(uintptr_t vtbl);

__forceinline bool IsEstateBatchSafeEffect(void* child_void) {
    if (!child_void) return true;
    uintptr_t vt = *reinterpret_cast<const uintptr_t*>(child_void);
    if (vt == g_vtbl_estate1) {
        return (t_dirty_prov_mod_cnt == 0 && t_dirty_ctry_mod_cnt == 0);
    }
    return vt == g_vtbl_custom_tooltip ||
           vt == g_vtbl_add_prov_mod || vt == g_vtbl_rem_prov_mod ||
           vt == g_vtbl_add_ctry_mod || vt == g_vtbl_rem_ctry_mod ||
           vt == g_vtbl_if || IsPureCompoundVtbl(vt) ||
           vt == g_vtbl_set || vt == g_vtbl_chg || vt == g_vtbl_sub ||
           vt == g_vtbl_mul || vt == g_vtbl_div;
}

void __fastcall JitNativeChildCb(void* child, void* scope, uint64_t arg3, FlatTable* dst_tbl, FlatTable* rd_tbl) {
    auto* vtbl = *reinterpret_cast<void* const* const*>(child);
    uintptr_t vtbl_rva = reinterpret_cast<uintptr_t>(vtbl) - g_eu4_base;
    if (HasAnyDirtyBatch() && !IsEstateBatchSafeEffect(child)) {
        FlushDirtyEstatesInternal("jit_native_child", vtbl_rva);
    }
    uint64_t t0 = eu4_xray::IsDeepXRayEnabled() ? __rdtsc() : 0;
    auto fn = reinterpret_cast<FnEffExec>(vtbl[0x78 / 8]);
    fn(child, scope, arg3, 0);
    uint64_t t1 = t0 ? __rdtsc() : 0;
    void* dst_cv = reinterpret_cast<void*>(dst_tbl->bound_cv.load(std::memory_order_relaxed));
    if (dst_cv) EnsureImported(dst_tbl, dst_cv);
    if (rd_tbl && rd_tbl != dst_tbl) {
        void* rd_cv = reinterpret_cast<void*>(rd_tbl->bound_cv.load(std::memory_order_relaxed));
        if (rd_cv) EnsureImported(rd_tbl, rd_cv);
    }
    if (t0) {
        uint64_t t2 = __rdtsc();
        eu4_xray::RecordNativeChild(vtbl_rva, t2 - t0, t2 - t1);
    }
}

bool __fastcall JitNativeTrigCb(void* trig, void* scope) {
    auto* vtbl = *reinterpret_cast<void* const* const*>(trig);
    uintptr_t vtbl_rva = reinterpret_cast<uintptr_t>(vtbl) - g_eu4_base;
    if (HasAnyDirtyBatch()) FlushDirtyEstatesInternal("jit_native_trig", vtbl_rva);
    uint64_t t0 = eu4_xray::IsDeepXRayEnabled() ? __rdtsc() : 0;
    auto fn = reinterpret_cast<FnTrigEval>(vtbl[0x30 / 8]);
    bool r = fn(trig, scope, 0, 0);
    if (t0) eu4_xray::RecordNativeTrig(vtbl_rva, __rdtsc() - t0);
    return r;
}

const JitRuntime g_jit_runtime = {
    &GetOrAllocChunk,
    &JitDivZeroCb,
    &JitNativeChildCb,
    &JitNativeTrigCb,
    &JitProvFlagCb,
    &JitCountryFlagCb
};

void __fastcall DetourCompoundEffect(void* eff, void* scope, uint64_t a3, uint64_t a4);
bool __fastcall DetourHasProvModTrig(void* trig_void, void* scope, uint64_t a3, uint64_t a4);
bool __fastcall DetourHasCtryModTrig(void* trig_void, void* scope, uint64_t a3, uint64_t a4);
bool __fastcall DetourScopeSwitchTrig(void* trig_void, void* scope, uint64_t a3, uint64_t a4);
bool EmitEffectIR(void* child_void, std::vector<MicroOp>& out_ops,
                  uint32_t& pure_cnt, uint32_t& if_cnt, int depth);

__forceinline const uint8_t* GetCountryFromScopeFast(void* scope) {
    auto* sc = reinterpret_cast<const uint8_t*>(scope);
    uint32_t off = (sc[0x4B] != 0) ? 0x44u : 0x2Cu;
    uint64_t tag = *reinterpret_cast<const uint64_t*>(sc + off);
    if ((tag >> 56) == 0) return nullptr;
    int16_t cid = static_cast<int16_t>(tag >> 32);
    uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
    if (!cm || cid < 0) return nullptr;
    int32_t cnt = *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C);
    if (cnt <= 0 || cid >= cnt) return nullptr;
    const auto* carr = *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array);
    if (!carr) return nullptr;
    return reinterpret_cast<const uint8_t*>(carr[cid]);
}

bool __fastcall FastTrig_CtryInt_1D079F0(void* trig, void* scope, uint64_t a3, uint64_t a4) {
    const uint8_t* c = GetCountryFromScopeFast(scope);
    if (!c) return g_fn_orig_ctry_int(trig, scope, a3, a4);
    HOT_INC(g_fast_native_trig_hits);
    return *reinterpret_cast<const int32_t*>(c + 0x286C) ==
           *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(trig) + 0x68);
}

bool __fastcall FastTrig_ProvPtr_1CF2668(void* trig, void* scope, uint64_t a3, uint64_t a4) {
    int32_t pid = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(scope) + 0x28);
    if (pid == 0) return g_fn_orig_prov_ptr(trig, scope, a3, a4);
    int32_t sp = g_fn_trig_src_prov(trig, scope);
    if (sp != 0) pid = sp;
    if (pid < 0 || static_cast<uint32_t>(pid) >= kMaxProvinces) return g_fn_orig_prov_ptr(trig, scope, a3, a4);
    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) return g_fn_orig_prov_ptr(trig, scope, a3, a4);
    uintptr_t prov_arr = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
    if (!prov_arr) return g_fn_orig_prov_ptr(trig, scope, a3, a4);
    const uint8_t* prov = reinterpret_cast<const uint8_t*>(prov_arr + static_cast<int64_t>(pid) * eu4::OFF_Province_Stride);
    const uint8_t* sub = *reinterpret_cast<const uint8_t* const*>(prov + 0x28);
    if (!sub) return g_fn_orig_prov_ptr(trig, scope, a3, a4);
    HOT_INC(g_fast_native_trig_hits);
    return *reinterpret_cast<void* const*>(sub + 0x30) ==
           *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(trig) + 0x68);
}

bool __fastcall FastTrig_OverlordB_1CF3AE8(void* trig, void* scope, uint64_t a3, uint64_t a4) {
    const uint8_t* c = GetCountryFromScopeFast(scope);
    if (!c) return g_fn_orig_overlord_b(trig, scope, a3, a4);
    void* ov = g_fn_get_overlord(const_cast<uint8_t*>(c));
    bool has = (ov != nullptr && *reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(ov) + 0x145) != 0);
    HOT_INC(g_fast_native_trig_hits);
    return has == (*reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(trig) + 0x68) != 0);
}

bool __fastcall FastTrig_GovFlag_1CF3168(void* trig, void* scope, uint64_t a3, uint64_t a4) {
    const uint8_t* c = GetCountryFromScopeFast(scope);
    if (!c) return g_fn_orig_gov_flag(trig, scope, a3, a4);
    void* gov = g_fn_get_country_gov(const_cast<uint8_t*>(c));
    bool val = g_fn_gov_check_7ac920(gov);
    HOT_INC(g_fast_native_trig_hits);
    return val == (*reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(trig) + 0x68) != 0);
}

bool __fastcall FastTrig_GovAttr_1D05760(void* trig, void* scope, uint64_t a3, uint64_t a4) {
    const uint8_t* c = GetCountryFromScopeFast(scope);
    if (!c) return g_fn_orig_gov_attr(trig, scope, a3, a4);
    void* gov = g_fn_get_country_gov(const_cast<uint8_t*>(c));
    HOT_INC(g_fast_native_trig_hits);
    return g_fn_gov_attr_7b1a80(gov, *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(trig) + 0x88));
}

bool __fastcall FastTrig_GovReform_1D07830(void* trig, void* scope, uint64_t a3, uint64_t a4) {
    const uint8_t* c = GetCountryFromScopeFast(scope);
    if (!c) return g_fn_orig_gov_ref(trig, scope, a3, a4);
    const uint8_t* gov = reinterpret_cast<const uint8_t*>(g_fn_get_country_gov(const_cast<uint8_t*>(c)));
    int32_t target_id = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(trig) + 0x6C);
    uint64_t sz = *reinterpret_cast<const uint64_t*>(gov + 0x38);
    HOT_INC(g_fast_native_trig_hits);
    if (sz == 0) return false;
    const uint8_t* deq = gov + 0x18;
    uint64_t map_mask = *reinterpret_cast<const uint64_t*>(deq + 0x10) - 1ULL;
    const uintptr_t* map_ptr = *reinterpret_cast<const uintptr_t* const*>(deq + 0x08);
    uint64_t myoff = *reinterpret_cast<const uint64_t*>(deq + 0x18);
    for (uint64_t idx = sz - 1; idx < sz; --idx) {
        uint64_t pos = myoff + idx;
        uintptr_t blk = map_ptr[(pos >> 1) & map_mask];
        void* reform = *reinterpret_cast<void* const*>(blk + (pos & 1ULL) * 8ULL);
        if (g_fn_gov_ref_7a6020(reform, target_id)) {
            return !g_fn_gov_ref_7a6650(reform, target_id);
        }
    }
    return false;
}

bool __fastcall FastTrig_IsYear_1D04660(void* trig, void* scope, uint64_t a3, uint64_t a4) {
    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) return g_fn_orig_is_year(trig, scope, a3, a4);
    int32_t raw_date = *reinterpret_cast<const int32_t*>(gs + eu4::OFF_GameState_Date);
    thread_local int32_t t_date_raw  = static_cast<int32_t>(0x80000000u);
    thread_local int32_t t_date_year = 0;
    if (raw_date != t_date_raw) {
        t_date_year = g_fn_get_date_year(reinterpret_cast<const void*>(gs + eu4::OFF_GameState_Date));
        t_date_raw  = raw_date;
    }
    HOT_INC(g_fast_native_trig_hits);
    return t_date_year >= *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(trig) + 0x68);
}

bool __fastcall FastTrig_Ai_1CF49E8(void* trig, void* scope, uint64_t a3, uint64_t a4) {
    auto* sc = reinterpret_cast<const uint8_t*>(scope);
    uint32_t off = (sc[0x4B] != 0) ? 0x44u : 0x2Cu;
    uint64_t tag = *reinterpret_cast<const uint64_t*>(sc + off);
    if ((tag >> 56) == 0) return g_fn_orig_ai(trig, scope, a3, a4);
    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) return g_fn_orig_ai(trig, scope, a3, a4);
    uintptr_t beg = *reinterpret_cast<const uintptr_t*>(gs + 0x1D48);
    uintptr_t end = *reinterpret_cast<const uintptr_t*>(gs + 0x1D50);
    if (!beg || end < beg) return g_fn_orig_ai(trig, scope, a3, a4);
    int32_t cnt = static_cast<int32_t>((end - beg) >> 2);
    uint8_t is_ai = 0;
    if (cnt > 0) {
        int16_t cid = static_cast<int16_t>(tag >> 32);
        if (cid < 0 || cid >= cnt) return g_fn_orig_ai(trig, scope, a3, a4);
        is_ai = (*reinterpret_cast<const int32_t*>(beg + static_cast<int64_t>(cid) * 4) == 0) ? 1u : 0u;
    }
    HOT_INC(g_fast_native_trig_hits);
    return is_ai == *reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(trig) + 0x68);
}

bool __fastcall FastTrig_IsAtWar_1D04248(void* trig, void* scope, uint64_t a3, uint64_t a4) {
    const uint8_t* c = GetCountryFromScopeFast(scope);
    if (!c) return g_fn_orig_is_at_war(trig, scope, a3, a4);
    HOT_INC(g_fast_native_trig_hits);
    return c[0x289B] == *reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(trig) + 0x68);
}

bool __fastcall FastTrig_IsSubject_1CF38E8(void* trig, void* scope, uint64_t a3, uint64_t a4) {
    const uint8_t* c = GetCountryFromScopeFast(scope);
    if (!c) return g_fn_orig_is_subj(trig, scope, a3, a4);
    uint8_t has_ov = static_cast<uint8_t>((*reinterpret_cast<const uint64_t*>(c + 0x18F0)) >> 56);
    HOT_INC(g_fast_native_trig_hits);
    return has_ov == *reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(trig) + 0x68);
}

bool __fastcall FastTrig_HasGlobalFlag_1CFC140(void* trig, void* scope, uint64_t a3, uint64_t a4) {
    auto* ft = reinterpret_cast<const uint8_t*>(trig);
    if (*reinterpret_cast<const uint64_t*>(ft + 0x80) != 0) {
        return g_fn_orig_has_glob_flag(trig, scope, a3, a4);
    }
    uint16_t fid = *reinterpret_cast<const uint16_t*>(ft + 0x68);
    if (fid == 0xFFFFu) return g_fn_orig_has_glob_flag(trig, scope, a3, a4);
    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) return false;
    const auto* b = *reinterpret_cast<const uint16_t* const*>(gs + 0xB48);
    const auto* e = *reinterpret_cast<const uint16_t* const*>(gs + 0xB50);
    HOT_INC(g_simd_flag_checks);
    return SimdScanU16Array(b, e, fid);
}

void* ResolveDirectTrigFn(uintptr_t vt) {
    if (g_cfg.fast_native_triggers && !g_cfg.verify_mode) {
        if (vt == g_vtbl_trig_is_year)   return reinterpret_cast<void*>(&FastTrig_IsYear_1D04660);
        if (vt == g_vtbl_trig_ai)        return reinterpret_cast<void*>(&FastTrig_Ai_1CF49E8);
        if (vt == g_vtbl_trig_is_at_war) return reinterpret_cast<void*>(&FastTrig_IsAtWar_1D04248);
        if (vt == g_vtbl_trig_is_subj)   return reinterpret_cast<void*>(&FastTrig_IsSubject_1CF38E8);
        if (vt == g_vtbl_has_glob_flag)  return reinterpret_cast<void*>(&FastTrig_HasGlobalFlag_1CFC140);
        if (vt == g_vtbl_trig_gov_ref)   return reinterpret_cast<void*>(&FastTrig_GovReform_1D07830);
        if (vt == g_vtbl_trig_gov_attr)  return reinterpret_cast<void*>(&FastTrig_GovAttr_1D05760);
        if (vt == g_vtbl_trig_gov_flag)  return reinterpret_cast<void*>(&FastTrig_GovFlag_1CF3168);
        if (vt == g_vtbl_trig_overlord)  return reinterpret_cast<void*>(&FastTrig_OverlordB_1CF3AE8);
        if (vt == g_vtbl_trig_ctry_int)  return reinterpret_cast<void*>(&FastTrig_CtryInt_1D079F0);
        if (vt == g_vtbl_trig_prov_ptr)  return reinterpret_cast<void*>(&FastTrig_ProvPtr_1CF2668);
        if (g_cfg.bytecode_triggers && vt == g_vtbl_scope_switch) return reinterpret_cast<void*>(&DetourScopeSwitchTrig);
    }
    if (g_cfg.fast_mod_triggers && !g_cfg.verify_mode) {
        if (vt == g_vtbl_has_prov_mod)  return reinterpret_cast<void*>(&DetourHasProvModTrig);
        if (vt == g_vtbl_has_ctry_mod)  return reinterpret_cast<void*>(&DetourHasCtryModTrig);
    }

    if (vt == g_vtbl_or && g_orig_or_trig)                   return reinterpret_cast<void*>(g_orig_or_trig);
    if (vt == g_vtbl_not && g_orig_not_trig)                 return reinterpret_cast<void*>(g_orig_not_trig);
    if (vt == g_vtbl_and_bool_wrap && g_orig_and_bool_wrap)  return reinterpret_cast<void*>(g_orig_and_bool_wrap);
    if (*reinterpret_cast<const uintptr_t*>(vt + 0x30) == g_fn_and_eval && g_orig_and_trig)
        return reinterpret_cast<void*>(g_orig_and_trig);
    auto* vtbl = reinterpret_cast<void* const*>(vt);
    return vtbl[0x30 / 8];
}

bool IsPureCompoundVtbl(uintptr_t vtbl) {
    uintptr_t exec_fn = *reinterpret_cast<const uintptr_t*>(vtbl + 0x78);
    return exec_fn == reinterpret_cast<uintptr_t>(&DetourCompoundEffect) ||
           exec_fn == (g_eu4_base + eu4::kCompoundEffFnRva);
}

__forceinline bool IsAndTriggerVtbl(uintptr_t vtbl) {
    return *reinterpret_cast<const uintptr_t*>(vtbl + 0x30) == g_fn_and_eval;
}

struct TrigEmitStats {
    uint32_t pure_cnt = 0;
    uint32_t native_cnt = 0;
    bool     uses_vars = false;
    bool     has_native_trig = false;
};

void EmitTrigBranch(void* trig_void, bool jump_if_true, std::vector<MicroOp>& out_ops,
                    std::vector<size_t>& target_jumps, TrigEmitStats& st, int depth,
                    bool force_and_children = false) {
    if (!trig_void) return;
    uintptr_t vt = *reinterpret_cast<const uintptr_t*>(trig_void);

    if (depth < 12 && out_ops.size() < 14000) {
        bool is_and  = force_and_children || IsAndTriggerVtbl(vt);
        bool is_or   = (!is_and && vt == g_vtbl_or);
        bool is_not  = (!is_and && !is_or && vt == g_vtbl_not);
        bool is_nand = false;

        if (!is_and && !is_or && !is_not && g_cfg.fast_native_triggers && vt == g_vtbl_and_bool_wrap) {
            auto* tr = reinterpret_cast<const uint8_t*>(trig_void);
            uint8_t exp_b = tr[0xA0];
            if (exp_b == 1) {
                is_and = true;
                g_and_wrap_flattened.fetch_add(1, std::memory_order_relaxed);
                ++st.pure_cnt;
            } else if (exp_b == 0) {
                is_nand = true;
                g_and_wrap_flattened.fetch_add(1, std::memory_order_relaxed);
                ++st.pure_cnt;
            } else {
                // cmp byte ptr [rbx+0xA0], al (al in {0,1}) is always false when exp_b > 1!
                if (!jump_if_true) {
                    MicroOp jmp{}; jmp.op = MOP_JMP;
                    target_jumps.push_back(out_ops.size());
                    out_ops.push_back(jmp);
                }
                g_and_wrap_flattened.fetch_add(1, std::memory_order_relaxed);
                ++st.pure_cnt;
                return;
            }
        }

        if (is_and || is_or || is_not || is_nand) {
            auto* tr = reinterpret_cast<const uint8_t*>(trig_void);
            auto* arr = *reinterpret_cast<void* const* const*>(tr + 0x08);
            int32_t cnt = *reinterpret_cast<const int32_t*>(tr + 0x14);
            if (cnt >= 0 && cnt <= 256 && (cnt == 0 || arr != nullptr)) {
                g_logic_flattened_ops.fetch_add(1, std::memory_order_relaxed);
                if (is_and) {
                    if (!jump_if_true) {
                        for (int32_t i = 0; i < cnt; ++i) {
                            EmitTrigBranch(arr[i], false, out_ops, target_jumps, st, depth + 1);
                        }
                        return;
                    }
                    if (cnt == 0) {
                        MicroOp jmp{}; jmp.op = MOP_JMP;
                        target_jumps.push_back(out_ops.size());
                        out_ops.push_back(jmp);
                        return;
                    }
                    if (cnt == 1) {
                        EmitTrigBranch(arr[0], true, out_ops, target_jumps, st, depth + 1);
                        return;
                    }
                    std::vector<size_t> skip_jumps;
                    for (int32_t i = 0; i < cnt; ++i) {
                        EmitTrigBranch(arr[i], false, out_ops, skip_jumps, st, depth + 1);
                    }
                    MicroOp jmp{}; jmp.op = MOP_JMP;
                    target_jumps.push_back(out_ops.size());
                    out_ops.push_back(jmp);
                    uint16_t after_ip = static_cast<uint16_t>(out_ops.size());
                    for (size_t ji : skip_jumps) out_ops[ji].target_ip = after_ip;
                    return;
                } else if (is_nand) {

                    if (jump_if_true) {

                        for (int32_t i = 0; i < cnt; ++i) {
                            EmitTrigBranch(arr[i], false, out_ops, target_jumps, st, depth + 1);
                        }
                        return;
                    }

                    if (cnt == 0) {
                        MicroOp jmp{}; jmp.op = MOP_JMP;
                        target_jumps.push_back(out_ops.size());
                        out_ops.push_back(jmp);
                        return;
                    }
                    if (cnt == 1) {
                        EmitTrigBranch(arr[0], true, out_ops, target_jumps, st, depth + 1);
                        return;
                    }
                    std::vector<size_t> skip_jumps;
                    for (int32_t i = 0; i < cnt; ++i) {
                        EmitTrigBranch(arr[i], false, out_ops, skip_jumps, st, depth + 1);
                    }
                    MicroOp jmp{}; jmp.op = MOP_JMP;
                    target_jumps.push_back(out_ops.size());
                    out_ops.push_back(jmp);
                    uint16_t after_ip = static_cast<uint16_t>(out_ops.size());
                    for (size_t ji : skip_jumps) out_ops[ji].target_ip = after_ip;
                    return;
                } else if (is_or) {
                    if (jump_if_true) {
                        for (int32_t i = 0; i < cnt; ++i) {
                            EmitTrigBranch(arr[i], true, out_ops, target_jumps, st, depth + 1);
                        }
                        return;
                    }
                    if (cnt == 0) {
                        MicroOp jmp{}; jmp.op = MOP_JMP;
                        target_jumps.push_back(out_ops.size());
                        out_ops.push_back(jmp);
                        return;
                    }
                    if (cnt == 1) {
                        EmitTrigBranch(arr[0], false, out_ops, target_jumps, st, depth + 1);
                        return;
                    }
                    std::vector<size_t> pass_jumps;
                    for (int32_t i = 0; i < cnt; ++i) {
                        EmitTrigBranch(arr[i], true, out_ops, pass_jumps, st, depth + 1);
                    }
                    MicroOp jmp{}; jmp.op = MOP_JMP;
                    target_jumps.push_back(out_ops.size());
                    out_ops.push_back(jmp);
                    uint16_t after_ip = static_cast<uint16_t>(out_ops.size());
                    for (size_t ji : pass_jumps) out_ops[ji].target_ip = after_ip;
                    return;
                } else {

                    if (!jump_if_true) {
                        for (int32_t i = 0; i < cnt; ++i) {
                            EmitTrigBranch(arr[i], true, out_ops, target_jumps, st, depth + 1);
                        }
                        return;
                    }
                    if (cnt == 0) {
                        MicroOp jmp{}; jmp.op = MOP_JMP;
                        target_jumps.push_back(out_ops.size());
                        out_ops.push_back(jmp);
                        return;
                    }
                    if (cnt == 1) {
                        EmitTrigBranch(arr[0], false, out_ops, target_jumps, st, depth + 1);
                        return;
                    }
                    std::vector<size_t> skip_jumps;
                    for (int32_t i = 0; i < cnt; ++i) {
                        EmitTrigBranch(arr[i], true, out_ops, skip_jumps, st, depth + 1);
                    }
                    MicroOp jmp{}; jmp.op = MOP_JMP;
                    target_jumps.push_back(out_ops.size());
                    out_ops.push_back(jmp);
                    uint16_t after_ip = static_cast<uint16_t>(out_ops.size());
                    for (size_t ji : skip_jumps) out_ops[ji].target_ip = after_ip;
                    return;
                }
            }
        }
    }

    uint8_t flg = jump_if_true ? MOP_FLAG_INVERT : 0u;
    if (g_cfg.fast_variables && (vt == g_vtbl_chk || vt == g_vtbl_iseq)) {
        auto* ct = reinterpret_cast<const uint8_t*>(trig_void);
        if ((*reinterpret_cast<const uint32_t*>(ct + 0x60) & 0x4000u) == 0) {
            uint16_t lhs_id = InternAstString(reinterpret_cast<const eu4::MsvcString*>(ct + 0x68));
            bool has_rhs = (*reinterpret_cast<const uint64_t*>(ct + 0x98) != 0);
            uint16_t rhs_id = has_rhs ? InternAstString(reinterpret_cast<const eu4::MsvcString*>(ct + 0x88)) : 0;
            if (lhs_id != 0 && (!has_rhs || rhs_id != 0)) {
                MicroOp m{};
                m.flags = flg;
                m.lhs_id = lhs_id;
                m.rhs_id = rhs_id;
                m.imm = *reinterpret_cast<const int32_t*>(ct + 0xA8);
                if (vt == g_vtbl_chk) m.op = has_rhs ? MOP_JZ_CHECK_VAR : MOP_JZ_CHECK_IMM;
                else                  m.op = has_rhs ? MOP_JZ_ISEQ_VAR  : MOP_JZ_ISEQ_IMM;
                target_jumps.push_back(out_ops.size());
                out_ops.push_back(m);
                ++st.pure_cnt;
                st.uses_vars = true;
                return;
            }
        }
    } else if (g_cfg.simd_flags && (vt == g_vtbl_prov_flag || vt == g_vtbl_ctry_flag)) {
        auto* ft = reinterpret_cast<const uint8_t*>(trig_void);
        if (*reinterpret_cast<const uint64_t*>(ft + 0x80) == 0) {
            uint16_t fid = *reinterpret_cast<const uint16_t*>(ft + 0x68);
            if (fid != 0xFFFFu) {
                MicroOp m{};
                m.op = (vt == g_vtbl_prov_flag) ? MOP_JZ_PROV_FLAG : MOP_JZ_COUNTRY_FLAG;
                m.flags = flg;
                m.lhs_id = fid;
                target_jumps.push_back(out_ops.size());
                out_ops.push_back(m);
                ++st.pure_cnt;
                return;
            }
        }
    }
    MicroOp m{};
    m.op = MOP_JZ_NATIVE_TRIG;
    m.flags = flg;
    m.native_ptr = trig_void;
    m.direct_fn = ResolveDirectTrigFn(vt);
    target_jumps.push_back(out_ops.size());
    out_ops.push_back(m);
    ++st.native_cnt;
    st.has_native_trig = true;
}

bool EmitIfEffectIR(void* if_void, std::vector<MicroOp>& out_ops,
                    uint32_t& pure_cnt, uint32_t& if_cnt, int depth) {
    if (out_ops.size() > 14000) return false;
    auto* ie = reinterpret_cast<const uint8_t*>(if_void);

    auto* lim_arr = *reinterpret_cast<void* const* const*>(ie + 0x40);
    int32_t lim_cnt = *reinterpret_cast<const int32_t*>(ie + 0x4C);
    if (lim_cnt < 0 || lim_cnt > 64 || (lim_cnt > 0 && !lim_arr)) return false;

    std::vector<size_t> fail_jumps;
    fail_jumps.reserve(static_cast<size_t>(lim_cnt) * 2 + 4);
    TrigEmitStats tst{};
    for (int32_t i = 0; i < lim_cnt; ++i) {
        EmitTrigBranch(lim_arr[i], false, out_ops, fail_jumps, tst, 0);
    }
    pure_cnt += tst.pure_cnt;

    auto* beg = *reinterpret_cast<void* const* const*>(ie + 0x10);
    auto* end = *reinterpret_cast<void* const* const*>(ie + 0x18);
    ptrdiff_t body_cnt = end - beg;
    if (body_cnt < 0 || body_cnt > 4096) return false;
    for (ptrdiff_t i = 0; i < body_cnt; ++i) {
        if (!EmitEffectIR(beg[i], out_ops, pure_cnt, if_cnt, depth + 1)) return false;
    }

    void* next_else_if = *reinterpret_cast<void* const*>(ie + 0xF0);
    void* emb_else = const_cast<uint8_t*>(ie + 0xB8);
    bool has_else = false;
    if (next_else_if) {
        has_else = true;
    } else {
        auto* e_beg = *reinterpret_cast<void* const* const*>(ie + 0xB8 + 0x10);
        auto* e_end = *reinterpret_cast<void* const* const*>(ie + 0xB8 + 0x18);
        has_else = (e_end > e_beg);
    }

    size_t skip_else_jmp_idx = SIZE_MAX;
    if (has_else) {
        MicroOp jmp{};
        jmp.op = MOP_JMP;
        skip_else_jmp_idx = out_ops.size();
        out_ops.push_back(jmp);
    }

    uint16_t else_start_ip = static_cast<uint16_t>(out_ops.size());
    for (size_t ji : fail_jumps) {
        out_ops[ji].target_ip = else_start_ip;
    }

    if (has_else) {
        void* else_obj = next_else_if ? next_else_if : emb_else;
        if (!EmitEffectIR(else_obj, out_ops, pure_cnt, if_cnt, depth + 1)) return false;
        out_ops[skip_else_jmp_idx].target_ip = static_cast<uint16_t>(out_ops.size());
    }

    ++if_cnt;
    return true;
}

bool EmitEffectIR(void* child_void, std::vector<MicroOp>& out_ops,
                  uint32_t& pure_cnt, uint32_t& if_cnt, int depth) {
    if (!child_void) return true;
    if (out_ops.size() > 15500) return false;
    uintptr_t vtbl = *reinterpret_cast<const uintptr_t*>(child_void);

    if (depth < 32 && IsPureCompoundVtbl(vtbl)) {
        auto* ce = reinterpret_cast<const uint8_t*>(child_void);
        auto* beg = *reinterpret_cast<void* const* const*>(ce + 0x10);
        auto* end = *reinterpret_cast<void* const* const*>(ce + 0x18);
        ptrdiff_t cnt = end - beg;
        if (cnt >= 0 && cnt <= 4096) {
            for (ptrdiff_t i = 0; i < cnt; ++i) {
                if (!EmitEffectIR(beg[i], out_ops, pure_cnt, if_cnt, depth + 1)) return false;
            }
            return true;
        }
    }

    if (depth < 32 && vtbl == g_vtbl_if) {
        size_t save_sz = out_ops.size();
        uint32_t save_pure = pure_cnt;
        uint32_t save_if = if_cnt;
        if (EmitIfEffectIR(child_void, out_ops, pure_cnt, if_cnt, depth + 1)) {
            return true;
        }

        out_ops.resize(save_sz);
        pure_cnt = save_pure;
        if_cnt = save_if;
    }

    int op_kind = -1;
    if (vtbl == g_vtbl_set) op_kind = 0;
    else if (vtbl == g_vtbl_chg) op_kind = 1;
    else if (vtbl == g_vtbl_sub) op_kind = 2;
    else if (vtbl == g_vtbl_mul) op_kind = 3;
    else if (vtbl == g_vtbl_div) op_kind = 4;

    if (op_kind >= 0) {
        auto* eff = reinterpret_cast<const uint8_t*>(child_void);
        uint32_t flags = *reinterpret_cast<const uint32_t*>(eff + 0x2C);
        if ((flags & 0x400u) == 0) {
            uint16_t lhs_id = InternAstString(reinterpret_cast<const eu4::MsvcString*>(eff + 0x38));
            if (lhs_id != 0) {
                bool has_rhs_var = (*reinterpret_cast<const uint64_t*>(eff + 0x68) != 0);
                uint16_t rhs_id = has_rhs_var ? InternAstString(reinterpret_cast<const eu4::MsvcString*>(eff + 0x58)) : 0;
                if (!has_rhs_var || rhs_id != 0) {
                    MicroOp mop{};
                    mop.lhs_id = lhs_id;
                    mop.rhs_id = rhs_id;
                    mop.imm = *reinterpret_cast<const int32_t*>(eff + 0x78);
                    mop.div_fallback_eff = (op_kind == 4) ? child_void : nullptr;
                    static constexpr MicroOpCode kImmMap[5] = {
                        MOP_SET_IMM, MOP_ADD_IMM, MOP_SUB_IMM, MOP_MUL_IMM, MOP_DIV_IMM
                    };
                    static constexpr MicroOpCode kVarMap[5] = {
                        MOP_SET_VAR, MOP_ADD_VAR, MOP_SUB_VAR, MOP_MUL_VAR, MOP_DIV_VAR
                    };
                    mop.op = has_rhs_var ? kVarMap[op_kind] : kImmMap[op_kind];
                    out_ops.push_back(mop);
                    ++pure_cnt;
                    return true;
                }
            }
        }
    }

    MicroOp mop{};
    mop.op = MOP_NATIVE_CHILD;
    mop.native_ptr = child_void;
    out_ops.push_back(mop);
    return true;
}

CompiledTrigger* GetOrCompileTrigger(void* trig_void, bool allow_native_only = false, bool force_and_children = false);
bool EvalCompiledTrigger(CompiledTrigger* ct, void* scope);

BlockCacheSlot* LookupOrCompileBlockSlot(void* eff_void, bool is_if_root) {
    uintptr_t k = reinterpret_cast<uintptr_t>(eff_void);
    uint32_t idx = static_cast<uint32_t>((k * 0x9e3779b97f4a7c15ULL) >> (64 - 17)) & kBlockCacheMask;
    for (uint32_t probe = 0; probe < 16; ++probe) {
        BlockCacheSlot& slot = g_block_cache[(idx + probe) & kBlockCacheMask];
        uintptr_t cur = slot.key.load(std::memory_order_acquire);
        if (cur == k) return &slot;
        if (cur == 0) {
            std::vector<MicroOp> ops;
            uint32_t pure_cnt = 0;
            uint32_t if_cnt = 0;
            bool ok = false;

            if (is_if_root) {
                ops.reserve(32);
                ok = EmitIfEffectIR(eff_void, ops, pure_cnt, if_cnt, 0);
            } else {
                auto* ce = reinterpret_cast<const uint8_t*>(eff_void);
                auto* beg = *reinterpret_cast<void* const* const*>(ce + 0x10);
                auto* end = *reinterpret_cast<void* const* const*>(ce + 0x18);
                ptrdiff_t cnt = end - beg;
                if (cnt > 0 && cnt <= 4096) {
                    ops.reserve(static_cast<size_t>(cnt));
                    ok = true;
                    for (ptrdiff_t i = 0; i < cnt; ++i) {
                        if (!EmitEffectIR(beg[i], ops, pure_cnt, if_cnt, 0)) {
                            ok = false;
                            break;
                        }
                    }
                }
            }

            CompiledBlock* blk = nullptr;
            CompiledTrigger* if_lim = nullptr;
            void* if_else_obj = nullptr;
            uint8_t kind = 0;
            uint8_t has_else = 0;

            if (ok && pure_cnt >= 2 && ops.size() <= 16384) {
                size_t bytes = sizeof(CompiledBlock) + (ops.size() > 1 ? (ops.size() - 1) * sizeof(MicroOp) : 0);
                blk = reinterpret_cast<CompiledBlock*>(g_jit_pool.Alloc(bytes, 16));
                if (blk) {
                    blk->count = static_cast<uint32_t>(ops.size());
                    blk->pure_var_ops = pure_cnt;
                    blk->if_branches = if_cnt;
                    blk->exec_count.store(0, std::memory_order_relaxed);
                    blk->jit_state.store(0, std::memory_order_relaxed);
                    blk->jit_fn.store(nullptr, std::memory_order_relaxed);
                    memcpy(blk->ops, ops.data(), ops.size() * sizeof(MicroOp));
                    g_bytecode_blocks_compiled.fetch_add(1, std::memory_order_relaxed);
                    if (if_cnt) g_if_branches_compiled.fetch_add(if_cnt, std::memory_order_relaxed);
                    kind = 1;
                }
            } else if (is_if_root && g_cfg.bytecode_triggers) {

                auto* ie = reinterpret_cast<const uint8_t*>(eff_void);
                void* next_else_if = *reinterpret_cast<void* const*>(ie + 0xF0);
                if (next_else_if) {
                    has_else = 1;
                    if_else_obj = next_else_if;
                } else {
                    auto* e_beg = *reinterpret_cast<void* const* const*>(ie + 0xB8 + 0x10);
                    auto* e_end = *reinterpret_cast<void* const* const*>(ie + 0xB8 + 0x18);
                    if (e_end > e_beg) {
                        has_else = 1;
                        if_else_obj = const_cast<uint8_t*>(ie + 0xB8);
                    }
                }
                int32_t lim_cnt = *reinterpret_cast<const int32_t*>(ie + 0x4C);
                if (lim_cnt > 0) {
                    if_lim = GetOrCompileTrigger(const_cast<uint8_t*>(ie + 0x38), true, false);
                }
                if (lim_cnt == 0 || if_lim != nullptr) {
                    kind = 2;
                }
            }

            uintptr_t expected = 0;
            if (slot.key.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
                slot.block = blk;
                slot.if_limit_trig = if_lim;
                slot.if_else_obj = if_else_obj;
                slot.kind = kind;
                slot.has_else = has_else;
                slot.key.store(k, std::memory_order_release);
                return &slot;
            }
            if (expected == k) return &slot;
            if (expected == 1) {
                while (slot.key.load(std::memory_order_acquire) == 1) { _mm_pause(); }
                if (slot.key.load(std::memory_order_acquire) == k) return &slot;
            }
        } else if (cur == 1) {
            while (slot.key.load(std::memory_order_acquire) == 1) { _mm_pause(); }
            if (slot.key.load(std::memory_order_acquire) == k) return &slot;
        }
    }
    return nullptr;
}

CompiledBlock* GetOrCompileBlock(void* eff_void, bool is_if_root) {
    BlockCacheSlot* slot = LookupOrCompileBlockSlot(eff_void, is_if_root);
    return (slot && slot->kind == 1) ? slot->block : nullptr;
}

bool RunCompiledBlock(CompiledBlock* blk, void* scope, uint64_t arg3) {
    void* dst_cv = nullptr;
    FlatTable* dst_tbl = ResolveTargetScope(scope, dst_cv);
    if (!dst_tbl || !dst_cv) return false;

    void* rd_cv = nullptr;
    FlatTable* rd_tbl = ResolveReadScope(scope, rd_cv);
    EnsureImported(dst_tbl, dst_cv);
    if (rd_tbl && rd_cv && rd_tbl != dst_tbl) {
        EnsureImported(rd_tbl, rd_cv);
    }

    g_bytecode_ops_executed += blk->pure_var_ops;

    JitBlockFn jfn = blk->jit_fn.load(std::memory_order_acquire);
    if (jfn) {
        ++g_jit_exec_calls;
        if (eu4_xray::IsDeepXRayEnabled()) {
            eu4_xray::OnBlockEnter();
            uint64_t t0 = __rdtsc();
            jfn(dst_tbl, rd_tbl, scope, arg3, &g_jit_runtime);
            eu4_xray::OnBlockExit(__rdtsc() - t0, true);
        } else {
            jfn(dst_tbl, rd_tbl, scope, arg3, &g_jit_runtime);
        }
        return true;
    }

    if (g_cfg.x64_jit && blk->pure_var_ops >= 3) {
        uint32_t ec = blk->exec_count.fetch_add(1, std::memory_order_relaxed) + 1;
        if (ec == 16) {
            uint8_t expected = 0;
            if (blk->jit_state.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
                JitBlockFn compiled = eu4_jit::CompileBlockToX64(blk->ops, blk->count);
                blk->jit_fn.store(compiled, std::memory_order_release);
                blk->jit_state.store(2, std::memory_order_release);
                if (compiled) {
                    ++g_jit_exec_calls;
                    if (eu4_xray::IsDeepXRayEnabled()) {
                        eu4_xray::OnBlockEnter();
                        uint64_t t0 = __rdtsc();
                        compiled(dst_tbl, rd_tbl, scope, arg3, &g_jit_runtime);
                        eu4_xray::OnBlockExit(__rdtsc() - t0, true);
                    } else {
                        compiled(dst_tbl, rd_tbl, scope, arg3, &g_jit_runtime);
                    }
                    return true;
                }
            }
        }
    }
    ++g_vm_tier0_calls;

    const bool xr_vm = eu4_xray::IsDeepXRayEnabled();
    if (xr_vm) eu4_xray::OnBlockEnter();
    uint64_t vm_t0 = xr_vm ? __rdtsc() : 0;
    const uint32_t n = blk->count;
    const MicroOp* ops = blk->ops;
    uint32_t ip = 0;
    while (ip < n) {
        const MicroOp& m = ops[ip++];
        switch (m.op) {
            case MOP_SET_IMM:
                FlatSetNoImport(dst_tbl, m.lhs_id, m.imm);
                break;
            case MOP_SET_VAR:
                FlatSetNoImport(dst_tbl, m.lhs_id, rd_tbl ? FlatGetNoImport(rd_tbl, m.rhs_id) : 0);
                break;
            case MOP_ADD_IMM:
                FlatSetNoImport(dst_tbl, m.lhs_id, eu4::FixedAdd(FlatGetNoImport(dst_tbl, m.lhs_id), m.imm));
                break;
            case MOP_ADD_VAR:
                FlatSetNoImport(dst_tbl, m.lhs_id,
                    eu4::FixedAdd(FlatGetNoImport(dst_tbl, m.lhs_id), rd_tbl ? FlatGetNoImport(rd_tbl, m.rhs_id) : 0));
                break;
            case MOP_SUB_IMM:
                FlatSetNoImport(dst_tbl, m.lhs_id, eu4::FixedSub(FlatGetNoImport(dst_tbl, m.lhs_id), m.imm));
                break;
            case MOP_SUB_VAR:
                FlatSetNoImport(dst_tbl, m.lhs_id,
                    eu4::FixedSub(FlatGetNoImport(dst_tbl, m.lhs_id), rd_tbl ? FlatGetNoImport(rd_tbl, m.rhs_id) : 0));
                break;
            case MOP_MUL_IMM:
                FlatSetNoImport(dst_tbl, m.lhs_id, eu4::FixedMul(FlatGetNoImport(dst_tbl, m.lhs_id), m.imm));
                break;
            case MOP_MUL_VAR:
                FlatSetNoImport(dst_tbl, m.lhs_id,
                    eu4::FixedMul(FlatGetNoImport(dst_tbl, m.lhs_id), rd_tbl ? FlatGetNoImport(rd_tbl, m.rhs_id) : 0));
                break;
            case MOP_DIV_IMM: {
                int32_t d = (m.imm == 0) ? 1 : m.imm;
                if (m.imm == 0) ++g_div0_fast_cnt;
                FlatSetNoImport(dst_tbl, m.lhs_id, eu4::FixedDiv(FlatGetNoImport(dst_tbl, m.lhs_id), d));
                break;
            }
            case MOP_DIV_VAR: {
                int32_t rhs = rd_tbl ? FlatGetNoImport(rd_tbl, m.rhs_id) : 0;
                if (rhs == 0) {
                    rhs = 1;
                    ++g_div0_fast_cnt;
                }
                FlatSetNoImport(dst_tbl, m.lhs_id, eu4::FixedDiv(FlatGetNoImport(dst_tbl, m.lhs_id), rhs));
                break;
            }
            case MOP_NATIVE_CHILD:
                JitNativeChildCb(m.native_ptr, scope, arg3, dst_tbl, rd_tbl);
                break;
            case MOP_JZ_CHECK_IMM: {
                bool cond = ((rd_tbl ? FlatGetNoImport(rd_tbl, m.lhs_id) : 0) >= m.imm);
                if (cond == ((m.flags & MOP_FLAG_INVERT) != 0)) ip = m.target_ip;
                break;
            }
            case MOP_JZ_CHECK_VAR: {
                bool cond = ((rd_tbl ? FlatGetNoImport(rd_tbl, m.lhs_id) : 0) >= (rd_tbl ? FlatGetNoImport(rd_tbl, m.rhs_id) : 0));
                if (cond == ((m.flags & MOP_FLAG_INVERT) != 0)) ip = m.target_ip;
                break;
            }
            case MOP_JZ_ISEQ_IMM: {
                bool cond = ((rd_tbl ? FlatGetNoImport(rd_tbl, m.lhs_id) : 0) == m.imm);
                if (cond == ((m.flags & MOP_FLAG_INVERT) != 0)) ip = m.target_ip;
                break;
            }
            case MOP_JZ_ISEQ_VAR: {
                bool cond = ((rd_tbl ? FlatGetNoImport(rd_tbl, m.lhs_id) : 0) == (rd_tbl ? FlatGetNoImport(rd_tbl, m.rhs_id) : 0));
                if (cond == ((m.flags & MOP_FLAG_INVERT) != 0)) ip = m.target_ip;
                break;
            }
            case MOP_JZ_PROV_FLAG: {
                bool cond = JitProvFlagCb(scope, m.lhs_id);
                if (cond == ((m.flags & MOP_FLAG_INVERT) != 0)) ip = m.target_ip;
                break;
            }
            case MOP_JZ_COUNTRY_FLAG: {
                bool cond = JitCountryFlagCb(scope, m.lhs_id);
                if (cond == ((m.flags & MOP_FLAG_INVERT) != 0)) ip = m.target_ip;
                break;
            }
            case MOP_JZ_NATIVE_TRIG: {
                bool cond = JitNativeTrigCb(m.native_ptr, scope);
                if (cond == ((m.flags & MOP_FLAG_INVERT) != 0)) ip = m.target_ip;
                break;
            }
            case MOP_JMP:
                ip = m.target_ip;
                break;
            case MOP_ROUND_IMM:
                FlatSetNoImport(dst_tbl, m.lhs_id, eu4::FixedRound(FlatGetNoImport(dst_tbl, m.lhs_id), m.imm));
                break;
            case MOP_MOD_IMM:
                FlatSetNoImport(dst_tbl, m.lhs_id, eu4::FixedMod(FlatGetNoImport(dst_tbl, m.lhs_id), m.imm));
                break;
            case MOP_MOD_VAR:
                FlatSetNoImport(dst_tbl, m.lhs_id,
                    eu4::FixedMod(FlatGetNoImport(dst_tbl, m.lhs_id), rd_tbl ? FlatGetNoImport(rd_tbl, m.rhs_id) : 0));
                break;
        }
    }
    if (xr_vm) eu4_xray::OnBlockExit(__rdtsc() - vm_t0, false);
    return true;
}

void __fastcall DetourCompoundEffect(void* eff, void* scope, uint64_t a3, uint64_t a4) {
    eu4_xray::NoteSimThread();
    if (!g_cfg.bytecode_effects || g_cfg.verify_mode || !eff || !scope ||
        t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        if (HasAnyDirtyBatch()) FlushDirtyEstatesInternal("compound_bypass", 0);
        g_orig_compound_eff(eff, scope, a3, a4);
        return;
    }

    auto* ce = reinterpret_cast<const uint8_t*>(eff);
    auto* beg = *reinterpret_cast<void* const* const*>(ce + 0x10);
    auto* end = *reinterpret_cast<void* const* const*>(ce + 0x18);
    if (beg == end) return;

    BlockCacheSlot* slot = LookupOrCompileBlockSlot(eff, false);
    if (slot && slot->kind == 1 && slot->block) {
        EstateBatchGuard guard;
        if (RunCompiledBlock(slot->block, scope, a3)) return;
    }

    const bool xr = eu4_xray::IsDeepXRayEnabled();
    const bool batch_enabled = (g_cfg.estate_batch || g_cfg.prov_mod_opt || g_cfg.country_mod_opt);

    // Only bypass EstateBatchGuard when batch coalescing is disabled; otherwise top-level
    // compound effects must raise t_estate_batch_depth so estate/modifier recalcs coalesce.
    if (!xr && !batch_enabled && !HasAnyDirtyBatch() && t_estate_batch_depth == 0) {
        g_orig_compound_eff(eff, scope, a3, a4);
        return;
    }

    EstateBatchGuard guard;
    if (!beg || end < beg) {
        if (HasAnyDirtyBatch()) FlushDirtyEstatesInternal("compound_empty", 0);
        g_orig_compound_eff(eff, scope, a3, a4);
        return;
    }
    for (auto* p = beg; p < end; ++p) {
        void* ch = *p;
        if (!ch) continue;
        auto* vtbl = *reinterpret_cast<void* const* const*>(ch);
        uintptr_t vtbl_rva = reinterpret_cast<uintptr_t>(vtbl) - g_eu4_base;
        if (HasAnyDirtyBatch() && !IsEstateBatchSafeEffect(ch)) {
            FlushDirtyEstatesInternal("compound_fbk_child", vtbl_rva);
        }
        uint64_t t0 = xr ? __rdtsc() : 0;
        auto fn = reinterpret_cast<FnEffExec>(vtbl[0x78 / 8]);
        fn(ch, scope, a3, a4);
        if (t0) eu4_xray::RecordFallbackChild(vtbl_rva, __rdtsc() - t0);
    }
}

void __fastcall DetourIfEffect(void* eff, void* scope, uint64_t a3, uint64_t a4) {
    if (!g_cfg.bytecode_effects || g_cfg.verify_mode || !eff || !scope ||
        t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        if (HasAnyDirtyBatch()) FlushDirtyEstatesInternal("if_bypass", 0);
        g_orig_if_eff(eff, scope, a3, a4);
        return;
    }
    BlockCacheSlot* slot = LookupOrCompileBlockSlot(eff, true);
    if (slot) {
        if (slot->kind == 1 && slot->block) {
            EstateBatchGuard guard;
            if (RunCompiledBlock(slot->block, scope, a3)) return;
        } else if (slot->kind == 2) {

            bool cond = slot->if_limit_trig ? EvalCompiledTrigger(slot->if_limit_trig, scope) : true;
            if (!cond) {
                if (!slot->has_else) {
                    ++g_fast_if_early_false;
                    return;
                }
                void* eo = slot->if_else_obj;
                auto* vtbl = *reinterpret_cast<void* const* const*>(eo);
                auto fn = reinterpret_cast<FnEffExec>(vtbl[0x78 / 8]);
                fn(eo, scope, a3, a4);
                return;
            }

            const bool batch_enabled = (g_cfg.estate_batch || g_cfg.prov_mod_opt || g_cfg.country_mod_opt);
            if (!batch_enabled && !HasAnyDirtyBatch() && t_estate_batch_depth == 0) {
                g_orig_compound_eff(eff, scope, a3, a4);
                return;
            }
            EstateBatchGuard guard;
            auto* ce = reinterpret_cast<const uint8_t*>(eff);
            auto* beg = *reinterpret_cast<void* const* const*>(ce + 0x10);
            auto* end = *reinterpret_cast<void* const* const*>(ce + 0x18);
            for (auto* p = beg; p < end; ++p) {
                void* ch = *p;
                if (!ch) continue;
                auto* vtbl = *reinterpret_cast<void* const* const*>(ch);
                if (HasAnyDirtyBatch() && !IsEstateBatchSafeEffect(ch)) {
                    FlushDirtyEstatesInternal("fast_if_then", reinterpret_cast<uintptr_t>(vtbl) - g_eu4_base);
                }
                auto fn = reinterpret_cast<FnEffExec>(vtbl[0x78 / 8]);
                fn(ch, scope, a3, a4);
            }
            return;
        }
    }

    EstateBatchGuard guard;
    if (HasAnyDirtyBatch()) {
        uintptr_t lim_vt = 0;
        auto* ie = reinterpret_cast<const uint8_t*>(eff);
        auto* lim_arr = *reinterpret_cast<void* const* const*>(ie + 0x40);
        int32_t lim_cnt = *reinterpret_cast<const int32_t*>(ie + 0x4C);
        if (lim_cnt > 0 && lim_arr && lim_arr[0]) {
            lim_vt = *reinterpret_cast<const uintptr_t*>(lim_arr[0]) - g_eu4_base;
        }
        FlushDirtyEstatesInternal("if_uncompiled", lim_vt);
    }
    uint64_t t0 = eu4_xray::IsDeepXRayEnabled() ? __rdtsc() : 0;
    g_orig_if_eff(eff, scope, a3, a4);
    if (t0) eu4_xray::RecordFallbackChild(eu4::RVA_Vtbl_IfEff, __rdtsc() - t0);
}

CompiledTrigger* GetOrCompileTrigger(void* trig_void, bool allow_native_only, bool force_and_children) {
    // Distinguish force_and_children (raw CAndTrigger::Eval / ScopeSwitch body) from vtable-dispatched
    // AndBoolWrap (0x1D07670) which shares the same object pointer; pointers are >=8B aligned so bit 1 is free.
    uintptr_t k = reinterpret_cast<uintptr_t>(trig_void) | (force_and_children ? 2ULL : 0ULL);
    uint32_t idx = static_cast<uint32_t>((k * 0x9e3779b97f4a7c15ULL) >> (64 - 18)) & kTrigCacheMask;
    for (uint32_t probe = 0; probe < 16; ++probe) {
        TrigCacheSlot& slot = g_trig_cache[(idx + probe) & kTrigCacheMask];
        uintptr_t cur = slot.key.load(std::memory_order_acquire);
        if (cur == k) return slot.trig;
        if (cur == 0) {
            std::vector<MicroOp> ops;
            ops.reserve(16);
            std::vector<size_t> fail_jumps;
            fail_jumps.reserve(16);
            TrigEmitStats tst{};

            EmitTrigBranch(trig_void, false, ops, fail_jumps, tst, 0, force_and_children);

            bool self_ref = (ops.size() == 1 && ops[0].op == MOP_JZ_NATIVE_TRIG && ops[0].native_ptr == trig_void);
            CompiledTrigger* ct_out = nullptr;
            bool should_compile = !self_ref && ((tst.pure_cnt >= 1) ||
                                  ((allow_native_only || g_cfg.fast_native_triggers) && tst.native_cnt >= 1));
            if (should_compile && ops.size() <= 1024) {
                uint8_t const_res = 0;
                if (ops.empty()) {
                    const_res = 2;
                } else if (ops[0].op == MOP_JMP && !fail_jumps.empty() && fail_jumps[0] == 0) {
                    const_res = 1;
                }
                uint16_t fail_ip = static_cast<uint16_t>(ops.size() + 1);
                for (size_t ji : fail_jumps) {
                    ops[ji].target_ip = fail_ip;
                }
                size_t bytes = sizeof(CompiledTrigger) + (ops.size() > 1 ? (ops.size() - 1) * sizeof(MicroOp) : 0);
                ct_out = reinterpret_cast<CompiledTrigger*>(g_jit_pool.Alloc(bytes, 16));
                if (ct_out) {
                    ct_out->count = static_cast<uint32_t>(ops.size());
                    ct_out->fused_ops = tst.pure_cnt + tst.native_cnt;
                    ct_out->uses_vars = tst.uses_vars ? 1u : 0u;
                    ct_out->has_native_trig = tst.has_native_trig ? 1u : 0u;
                    ct_out->const_result = const_res;
                    ct_out->pad_ = 0;
                    ct_out->exec_count.store(0, std::memory_order_relaxed);
                    ct_out->jit_state.store(0, std::memory_order_relaxed);
                    ct_out->jit_fn.store(nullptr, std::memory_order_relaxed);
                    if (!ops.empty()) {
                        memcpy(ct_out->ops, ops.data(), ops.size() * sizeof(MicroOp));
                    }
                    g_trigs_compiled.fetch_add(1, std::memory_order_relaxed);
                }
            }

            uintptr_t expected = 0;
            if (slot.key.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
                slot.trig = ct_out;
                slot.key.store(k, std::memory_order_release);
                return ct_out;
            }
            if (expected == k) return slot.trig;
            if (expected == 1) {
                while (slot.key.load(std::memory_order_acquire) == 1) { _mm_pause(); }
                if (slot.key.load(std::memory_order_acquire) == k) return slot.trig;
            }
        } else if (cur == 1) {
            while (slot.key.load(std::memory_order_acquire) == 1) { _mm_pause(); }
            if (slot.key.load(std::memory_order_acquire) == k) return slot.trig;
        }
    }
    return nullptr;
}

bool EvalCompiledTrigger(CompiledTrigger* ct, void* scope) {

    if (ct->const_result != 0) {
        return (ct->const_result == 2);
    }

    if (ct->has_native_trig && HasAnyDirtyBatch()) {
        FlushDirtyEstatesInternal("trig_pre_barrier", 0);
    }

    FlatTable* tbl = nullptr;
    if (ct->uses_vars) {
        void* cv = nullptr;
        tbl = ResolveReadScope(scope, cv);
        if (tbl && cv) EnsureImported(tbl, cv);
    }

    HOT_INC(g_trigs_fused_executed);

    JitTrigFn jfn = ct->jit_fn.load(std::memory_order_acquire);
    if (jfn) {
        HOT_INC(g_trig_jit_calls);
        if (eu4_xray::IsDeepXRayEnabled()) {
            uint64_t t0 = __rdtsc();
            bool r = jfn(tbl, scope, &g_jit_runtime);
            eu4_xray::RecordLogicTrig(__rdtsc() - t0, true);
            return r;
        }
        return jfn(tbl, scope, &g_jit_runtime);
    }

    if (g_cfg.x64_jit && ct->count >= 1) {
        uint32_t ec = ct->exec_count.fetch_add(1, std::memory_order_relaxed) + 1;
        if (ec == 8) {
            uint8_t expected = 0;
            if (ct->jit_state.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
                const bool direct_calls = !eu4_xray::IsDeepXRayEnabled();
                JitTrigFn compiled = eu4_jit::CompileTriggerToX64(ct->ops, ct->count, direct_calls);
                ct->jit_fn.store(compiled, std::memory_order_release);
                ct->jit_state.store(2, std::memory_order_release);
                if (compiled) {
                    HOT_INC(g_trig_jit_calls);
                    return compiled(tbl, scope, &g_jit_runtime);
                }
            }
        }
    }

    const uint32_t n = ct->count;
    const MicroOp* ops = ct->ops;
    const bool xr = eu4_xray::IsDeepXRayEnabled();
    uint32_t ip = 0;
    while (ip < n) {
        const MicroOp& m = ops[ip++];
        bool cond = false;
        switch (m.op) {
            case MOP_JZ_CHECK_IMM:
                cond = ((tbl ? FlatGetNoImport(tbl, m.lhs_id) : 0) >= m.imm);
                break;
            case MOP_JZ_CHECK_VAR:
                cond = ((tbl ? FlatGetNoImport(tbl, m.lhs_id) : 0) >= (tbl ? FlatGetNoImport(tbl, m.rhs_id) : 0));
                break;
            case MOP_JZ_ISEQ_IMM:
                cond = ((tbl ? FlatGetNoImport(tbl, m.lhs_id) : 0) == m.imm);
                break;
            case MOP_JZ_ISEQ_VAR:
                cond = ((tbl ? FlatGetNoImport(tbl, m.lhs_id) : 0) == (tbl ? FlatGetNoImport(tbl, m.rhs_id) : 0));
                break;
            case MOP_JZ_PROV_FLAG:
                cond = JitProvFlagCb(scope, m.lhs_id);
                break;
            case MOP_JZ_COUNTRY_FLAG:
                cond = JitCountryFlagCb(scope, m.lhs_id);
                break;
            case MOP_JZ_NATIVE_TRIG:
                if (!xr && m.direct_fn) {
                    cond = reinterpret_cast<FnTrigEval>(m.direct_fn)(m.native_ptr, scope, 0, 0);
                } else {
                    cond = JitNativeTrigCb(m.native_ptr, scope);
                }
                break;
            case MOP_JMP:
                ip = m.target_ip;
                continue;
        }
        if (cond == ((m.flags & MOP_FLAG_INVERT) != 0)) {
            ip = m.target_ip;
        }
    }
    return (ip == n);
}

void RecordTrigVerify(const char* kind, void* obj, bool fast_res, bool orig_res) {
    HOT_INC(g_trig_verified);
    if (fast_res != orig_res) {
        g_trig_mismatches.fetch_add(1, std::memory_order_relaxed);
        uint32_t n = g_trig_mismatch_logged.fetch_add(1, std::memory_order_relaxed) + 1;
        if (n <= 32) {
            uintptr_t vt = obj ? (*reinterpret_cast<const uintptr_t*>(obj) - g_eu4_base) : 0;
            char buf[200];
            sprintf_s(buf, "[TRIG_VERIFY MISMATCH #%u] kind=%s obj=0x%llX vtbl=+0x%llX fast=%d orig=%d",
                      n, kind, static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(obj)),
                      static_cast<unsigned long long>(vt), fast_res ? 1 : 0, orig_res ? 1 : 0);
            LogLine(g_cfg.log_path, buf);
        }
    }
}

template <int LogicMode>
bool __fastcall DetourLogicTrigger(void* trig_void, void* scope, uint64_t a3, uint64_t a4) {
    FnTrigEval orig_fn = (LogicMode == 0) ? g_orig_and_trig
                       : ((LogicMode == 1) ? g_orig_or_trig
                       : ((LogicMode == 2) ? g_orig_not_trig : g_orig_and_bool_wrap));
    if (t_force_native_trig || !g_cfg.bytecode_triggers || g_cfg.verify_mode || !trig_void || !scope ||
        t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        if (HasAnyDirtyBatch()) FlushDirtyEstatesInternal("logic_trig_bypass", 0);
        return orig_fn(trig_void, scope, a3, a4);
    }

    // LogicMode == 0 is CAndTrigger::Eval (0xB98200), which ALWAYS evaluates AND(children) even when called
    // on an AndBoolWrap (0x1D07670) subclass object (which itself negates afterward when [this+0xA0]==0).
    CompiledTrigger* ct = GetOrCompileTrigger(trig_void, false, (LogicMode == 0));
    if (!ct) {
        if (HasAnyDirtyBatch()) {
            uintptr_t vt = *reinterpret_cast<const uintptr_t*>(trig_void) - g_eu4_base;
            FlushDirtyEstatesInternal("logic_trig_uncomp", vt);
        }
        return orig_fn(trig_void, scope, a3, a4);
    }

    if (g_cfg.verify_rk && t_in_trig_verify == 0) {
        ++t_in_trig_verify;
        bool fast_r = EvalCompiledTrigger(ct, scope);
        bool prev_force = t_force_native_trig;
        t_force_native_trig = true;
        bool orig_r = orig_fn(trig_void, scope, a3, a4);
        t_force_native_trig = prev_force;
        --t_in_trig_verify;
        RecordTrigVerify("LogicTrig", trig_void, fast_r, orig_r);
        return orig_r;
    }

    return EvalCompiledTrigger(ct, scope);
}

bool __fastcall DetourScopeSwitchTrig(void* trig_void, void* scope, uint64_t a3, uint64_t a4) {
    if (t_force_native_trig || !g_cfg.bytecode_triggers || !g_cfg.fast_native_triggers || g_cfg.verify_mode ||
        !trig_void || !scope || t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        return g_orig_scope_switch_trig(trig_void, scope, a3, a4);
    }
    const bool do_verify = (g_cfg.verify_rk && t_in_trig_verify == 0);
    if (do_verify) ++t_in_trig_verify;
    alignas(16) uint8_t new_scope[0x100];
    void* target_desc = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(trig_void) + 0x68);
    g_fn_resolve_target_scope(new_scope, scope, target_desc);
    bool res = false;
    if (new_scope[0x34] != 0) {
        HOT_INC(g_scope_switch_fast);
        CompiledTrigger* ct = GetOrCompileTrigger(trig_void, true, true);
        if (ct) {
            res = EvalCompiledTrigger(ct, new_scope);
        } else {
            if (HasAnyDirtyBatch()) FlushDirtyEstatesInternal("scope_switch_uncomp", 0);
            auto* tr = reinterpret_cast<const uint8_t*>(trig_void);
            auto* arr = *reinterpret_cast<void* const* const*>(tr + 0x08);
            int32_t cnt = *reinterpret_cast<const int32_t*>(tr + 0x14);
            res = true;
            for (int32_t i = 0; i < cnt; ++i) {
                void* ch = arr[i];
                auto* vt = *reinterpret_cast<void* const* const*>(ch);
                auto fn = reinterpret_cast<FnTrigEval>(vt[0x30 / 8]);
                if (!fn(ch, new_scope, 0, 0)) { res = false; break; }
            }
        }
    }
    g_fn_cscope_dtor(new_scope);
    if (do_verify) {
        bool prev_force = t_force_native_trig;
        t_force_native_trig = true;
        bool orig_r = g_orig_scope_switch_trig(trig_void, scope, a3, a4);
        t_force_native_trig = prev_force;
        --t_in_trig_verify;
        RecordTrigVerify("ScopeSwitch", trig_void, res, orig_r);
        return orig_r;
    }
    return res;
}

static constexpr struct { uint32_t off; uintptr_t global_rva; } kEventDlcPairs[11] = {
    {0xA64, 0x233FF54}, {0xA62, 0x233FF58}, {0xA63, 0x233FF5C}, {0xA65, 0x233FF60},
    {0xA66, 0x233FF50}, {0xA68, 0x233FED4}, {0xA67, 0x233FF94}, {0xA69, 0x233FF64},
    {0xA6A, 0x233FF40}, {0xA6C, 0x233FF30}, {0xA6B, 0x233FF68},
};

uint16_t ComputeEventDlcMask(const uint8_t* ev) {
    uint16_t mask = 0;
    for (uint32_t i = 0; i < 11; ++i) {
        if (ev[kEventDlcPairs[i].off] != 0) {
            mask |= static_cast<uint16_t>(1u << i);
        }
    }
    return mask;
}

__forceinline bool CheckEventDlcMaskExact(uint16_t mask) {
    uint32_t m = mask;
    unsigned long bit = 0;
    while (_BitScanForward(&bit, m)) {
        m &= (m - 1);
        if (!g_fn_check_dlc(reinterpret_cast<const uint8_t*>(g_eu4_base + kEventDlcPairs[bit].global_rva))) {
            return false;
        }
    }
    return true;
}

// Fast helper: cached current game year (1 integer compare per day)
__forceinline int32_t GetCurrentYearCached(uintptr_t gs) {
    int32_t raw_date = *reinterpret_cast<const int32_t*>(gs + eu4::OFF_GameState_Date);
    thread_local int32_t t_raw = static_cast<int32_t>(0x80000000u);
    thread_local int32_t t_yr  = 0;
    if (raw_date != t_raw) {
        t_yr  = g_fn_get_date_year(reinterpret_cast<const void*>(gs + eu4::OFF_GameState_Date));
        t_raw = raw_date;
    }
    return t_yr;
}

// K-SWI Tier-0 O(1) certificate check: returns true if event is PROVABLY FALSE (instant skip!).
__forceinline bool CheckEventTier0Reject(EventCacheSlot& slot, void* scope) {
    if (!slot.has_tier0_guards) return false;
    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) return false;

    if (slot.min_year > -1000000) {
        if (GetCurrentYearCached(gs) < slot.min_year) return true;
    }
    if (slot.req_gflag_id != 0xFFFFu) {
        uint32_t ep = g_global_flag_epoch.load(std::memory_order_acquire);
        bool has_gf = false;
        if (g_flag_hooks_installed && slot.cached_gflag_epoch == ep) {
            has_gf = (slot.cached_gflag_val != 0);
        } else {
            const auto* b = *reinterpret_cast<const uint16_t* const*>(gs + 0xB48);
            const auto* e = *reinterpret_cast<const uint16_t* const*>(gs + 0xB50);
            has_gf = SimdScanU16Array(b, e, slot.req_gflag_id);
            if (g_flag_hooks_installed) {
                slot.cached_gflag_val   = has_gf ? 1u : 0u;
                slot.cached_gflag_epoch = ep;
            }
        }
        if (!has_gf) return true;
    }
    if (slot.req_ai | slot.req_war | slot.req_subj) {
        auto* sc = reinterpret_cast<const uint8_t*>(scope);
        uint32_t off = (sc[0x4B] != 0) ? 0x44u : 0x2Cu;
        uint64_t tag = *reinterpret_cast<const uint64_t*>(sc + off);
        if ((tag >> 56) != 0) {
            int16_t cid = static_cast<int16_t>(tag >> 32);
            if (slot.req_ai != 0) {
                uintptr_t beg = *reinterpret_cast<const uintptr_t*>(gs + 0x1D48);
                uintptr_t end = *reinterpret_cast<const uintptr_t*>(gs + 0x1D50);
                int32_t cnt = (beg && end >= beg) ? static_cast<int32_t>((end - beg) >> 2) : 0;
                if (cnt > 0 && cid >= 0 && cid < cnt) {
                    uint8_t is_ai = (*reinterpret_cast<const int32_t*>(beg + static_cast<int64_t>(cid) * 4) == 0) ? 1u : 0u;
                    uint8_t want  = (slot.req_ai == 1u) ? 1u : 0u;
                    if (is_ai != want) return true;
                }
            }
            if (slot.req_war | slot.req_subj) {
                const uint8_t* c = GetCountryFromScopeFast(scope);
                if (c) {
                    if (slot.req_war != 0) {
                        uint8_t want = (slot.req_war == 1u) ? 1u : 0u;
                        if (c[0x289B] != want) return true;
                    }
                    if (slot.req_subj != 0) {
                        uint8_t has_ov = static_cast<uint8_t>((*reinterpret_cast<const uint64_t*>(c + 0x18F0)) >> 56);
                        uint8_t want = (slot.req_subj == 1u) ? 1u : 0u;
                        if (has_ov != want) return true;
                    }
                }
            }
        }
    }
    return false;
}

// Extracts K-SWI Tier-0 top-level conjunction guards from CEvent::m_Trigger (ev + 0x40).
// Returns true if any immutable HasDlcTrig evaluated permanently FALSE.
bool ExtractEventTier0Cert(const uint8_t* ev, void* live_scope, EventCacheSlot& out_cert) {
    auto* arr = *reinterpret_cast<void* const* const*>(ev + 0x40 + 0x08);
    int32_t cnt = *reinterpret_cast<const int32_t*>(ev + 0x40 + 0x14);
    if (!arr || cnt <= 0 || cnt > 256) return false;

    bool perm_false = false;
    bool any_guard = false;
    for (int32_t i = 0; i < cnt; ++i) {
        void* ch = arr[i];
        if (!ch) continue;
        uintptr_t vt = *reinterpret_cast<const uintptr_t*>(ch);
        auto* tb = reinterpret_cast<const uint8_t*>(ch);
        if (vt == g_vtbl_has_dlc && g_fn_has_dlc_eval) {
            if (!g_fn_has_dlc_eval(ch, live_scope, 0, 0)) {
                g_has_dlc_folded.fetch_add(1, std::memory_order_relaxed);
                perm_false = true;
                break;
            }
        } else if (vt == g_vtbl_trig_is_year) {
            int32_t y = *reinterpret_cast<const int32_t*>(tb + 0x68);
            if (y > out_cert.min_year) out_cert.min_year = y;
            any_guard = true;
        } else if (vt == g_vtbl_trig_ai) {
            uint8_t want = tb[0x68] ? 1u : 2u;
            if (out_cert.req_ai != 0 && out_cert.req_ai != want) { perm_false = true; break; }
            out_cert.req_ai = want;
            any_guard = true;
        } else if (vt == g_vtbl_trig_is_at_war) {
            uint8_t want = tb[0x68] ? 1u : 2u;
            if (out_cert.req_war != 0 && out_cert.req_war != want) { perm_false = true; break; }
            out_cert.req_war = want;
            any_guard = true;
        } else if (vt == g_vtbl_trig_is_subj) {
            uint8_t want = tb[0x68] ? 1u : 2u;
            if (out_cert.req_subj != 0 && out_cert.req_subj != want) { perm_false = true; break; }
            out_cert.req_subj = want;
            any_guard = true;
        } else if (vt == g_vtbl_has_glob_flag && out_cert.req_gflag_id == 0xFFFFu) {
            if (*reinterpret_cast<const uint64_t*>(tb + 0x80) == 0) {
                uint16_t fid = *reinterpret_cast<const uint16_t*>(tb + 0x68);
                if (fid != 0xFFFFu) {
                    out_cert.req_gflag_id = fid;
                    any_guard = true;
                }
            }
        }
    }
    out_cert.has_tier0_guards = any_guard ? 1u : 0u;
    return perm_false;
}

bool EvalEventCanTriggerFast(void* ev_void, void* scope, uint64_t a3, uint64_t a4, bool& out_used_fast) {
    out_used_fast = true;
    auto* ev = reinterpret_cast<const uint8_t*>(ev_void);
    uintptr_t k = reinterpret_cast<uintptr_t>(ev_void);
    uint32_t idx = static_cast<uint32_t>((k * 0x9e3779b97f4a7c15ULL) >> (64 - 15)) & kEventCacheMask;
    for (uint32_t probe = 0; probe < 16; ++probe) {
        EventCacheSlot& slot = g_event_cache[(idx + probe) & kEventCacheMask];
        uintptr_t cur = slot.key.load(std::memory_order_acquire);
        if (cur == k) {
            HOT_INC(g_fast_event_can_trig);
            if (slot.dlc_mask != 0 && !CheckEventDlcMaskExact(slot.dlc_mask)) {
                HOT_INC(g_fast_event_dlc_skips);
                return false;
            }
            uint8_t st = slot.state;
            if (st == EV_FALSE) { HOT_INC(g_fast_event_dlc_skips); return false; }
            if (st == EV_TRUE)  return true;
            if (CheckEventTier0Reject(slot, scope)) {
                HOT_INC(g_kswi_tier0_skips);
                return false;
            }
            if (st == EV_COMPILED) return EvalCompiledTrigger(slot.trig, scope);
            out_used_fast = false;
            return g_orig_event_can_trigger(ev_void, scope, a3, a4);
        }
        if (cur == 0) {
            EventCacheSlot tmp{};
            tmp.dlc_mask = ComputeEventDlcMask(ev);
            uint8_t st = EV_FALLBACK;
            CompiledTrigger* ct = nullptr;
            int32_t cnt = *reinterpret_cast<const int32_t*>(ev + 0x40 + 0x14);
            if (cnt == 0) {
                st = EV_TRUE;
            } else if (ExtractEventTier0Cert(ev, scope, tmp)) {
                st = EV_FALSE;
            } else if (g_cfg.bytecode_triggers) {
                ct = GetOrCompileTrigger(const_cast<uint8_t*>(ev + 0x40), true, false);
                if (ct) {
                    if (ct->const_result == 1)      st = EV_FALSE;
                    else if (ct->const_result == 2) st = EV_TRUE;
                    else                            st = EV_COMPILED;
                }
            }
            uintptr_t expected = 0;
            if (slot.key.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
                slot.trig             = ct;
                slot.min_year         = tmp.min_year;
                slot.dlc_mask         = tmp.dlc_mask;
                slot.req_gflag_id     = tmp.req_gflag_id;
                slot.state            = st;
                slot.req_ai           = tmp.req_ai;
                slot.req_war          = tmp.req_war;
                slot.req_subj         = tmp.req_subj;
                slot.has_tier0_guards = tmp.has_tier0_guards;
                slot.key.store(k, std::memory_order_release);
            } else if (expected == 1) {
                while (slot.key.load(std::memory_order_acquire) == 1) { _mm_pause(); }
            }
            HOT_INC(g_fast_event_can_trig);
            if (tmp.dlc_mask != 0 && !CheckEventDlcMaskExact(tmp.dlc_mask)) {
                HOT_INC(g_fast_event_dlc_skips);
                return false;
            }
            if (st == EV_FALSE) { HOT_INC(g_fast_event_dlc_skips); return false; }
            if (st == EV_TRUE)  return true;
            if (CheckEventTier0Reject(tmp, scope)) {
                HOT_INC(g_kswi_tier0_skips);
                return false;
            }
            if (st == EV_COMPILED) return EvalCompiledTrigger(ct, scope);
            out_used_fast = false;
            return g_orig_event_can_trigger(ev_void, scope, a3, a4);
        } else if (cur == 1) {
            while (slot.key.load(std::memory_order_acquire) == 1) { _mm_pause(); }
            if (slot.key.load(std::memory_order_acquire) == k) {
                HOT_INC(g_fast_event_can_trig);
                if (slot.dlc_mask != 0 && !CheckEventDlcMaskExact(slot.dlc_mask)) {
                    HOT_INC(g_fast_event_dlc_skips);
                    return false;
                }
                uint8_t st = slot.state;
                if (st == EV_FALSE) { HOT_INC(g_fast_event_dlc_skips); return false; }
                if (st == EV_TRUE)  return true;
                if (CheckEventTier0Reject(slot, scope)) {
                    HOT_INC(g_kswi_tier0_skips);
                    return false;
                }
                if (st == EV_COMPILED) return EvalCompiledTrigger(slot.trig, scope);
                out_used_fast = false;
                return g_orig_event_can_trigger(ev_void, scope, a3, a4);
            }
        }
    }
    out_used_fast = false;
    return g_orig_event_can_trigger(ev_void, scope, a3, a4);
}

bool __fastcall DetourEventCanTrigger(void* ev_void, void* scope, uint64_t a3, uint64_t a4) {
    if (t_force_native_trig || !g_cfg.fast_event_triggers || g_cfg.verify_mode || !ev_void || !scope ||
        t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        return g_orig_event_can_trigger(ev_void, scope, a3, a4);
    }
    if (g_cfg.verify_rk && t_in_trig_verify == 0) {
        ++t_in_trig_verify;
        bool used_fast = false;
        bool fast_r = EvalEventCanTriggerFast(ev_void, scope, a3, a4, used_fast);
        bool prev_force = t_force_native_trig;
        t_force_native_trig = true;
        bool orig_r = g_orig_event_can_trigger(ev_void, scope, a3, a4);
        t_force_native_trig = prev_force;
        --t_in_trig_verify;
        if (used_fast) RecordTrigVerify("EventCanTrig", ev_void, fast_r, orig_r);
        return orig_r;
    }
    bool unused_fast = false;
    return EvalEventCanTriggerFast(ev_void, scope, a3, a4, unused_fast);
}

bool __fastcall DetourHasProvFlag(void* trig_void, void* scope, uint64_t a3, uint64_t a4) {
    if (t_force_native_trig || !g_cfg.simd_flags || g_cfg.verify_mode || !trig_void || !scope) {
        return g_orig_has_prov_flag(trig_void, scope, a3, a4);
    }
    int32_t pid = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(scope) + 0x28);
    auto* ft = reinterpret_cast<const uint8_t*>(trig_void);
    if (pid <= 0 || *reinterpret_cast<const uint64_t*>(ft + 0x80) != 0) {
        return g_orig_has_prov_flag(trig_void, scope, a3, a4);
    }
    uint16_t fid = *reinterpret_cast<const uint16_t*>(ft + 0x68);
    if (fid == 0xFFFFu) return g_orig_has_prov_flag(trig_void, scope, a3, a4);
    HOT_INC(g_simd_flag_checks);
    if (eu4_xray::IsDeepXRayEnabled()) eu4_xray::RecordFeb1Flag(eu4_xray::FSRC_DETOUR_PROV, fid);
    bool bres = false;
    bool fast_r = false;
    if (mt_custom::TryQueryProvFlagBitset(pid, fid, bres)) {
        HOT_INC(g_bitset_flag_hits);
        fast_r = bres;
    } else {
        fast_r = CheckProvFlagSimd(pid, fid);
    }
    if (g_cfg.verify_rk && t_in_trig_verify == 0) {
        ++t_in_trig_verify;
        bool orig_r = g_orig_has_prov_flag(trig_void, scope, a3, a4);
        --t_in_trig_verify;
        RecordTrigVerify("HasProvFlag", trig_void, fast_r, orig_r);
        return orig_r;
    }
    return fast_r;
}

bool __fastcall DetourHasCountryFlag(void* trig_void, void* scope, uint64_t a3, uint64_t a4) {
    if (t_force_native_trig || !g_cfg.simd_flags || g_cfg.verify_mode || !trig_void || !scope) {
        return g_orig_has_ctry_flag(trig_void, scope, a3, a4);
    }
    auto* sc = reinterpret_cast<const uint8_t*>(scope);
    uint32_t off = (sc[0x4B] != 0) ? 0x44u : 0x2Cu;
    uint64_t tag = *reinterpret_cast<const uint64_t*>(sc + off);
    auto* ft = reinterpret_cast<const uint8_t*>(trig_void);
    if ((tag >> 56) == 0 || *reinterpret_cast<const uint64_t*>(ft + 0x80) != 0) {
        return g_orig_has_ctry_flag(trig_void, scope, a3, a4);
    }
    uint16_t fid = *reinterpret_cast<const uint16_t*>(ft + 0x68);
    if (fid == 0xFFFFu) return g_orig_has_ctry_flag(trig_void, scope, a3, a4);
    HOT_INC(g_simd_flag_checks);
    if (eu4_xray::IsDeepXRayEnabled()) eu4_xray::RecordFeb1Flag(eu4_xray::FSRC_DETOUR_CTRY, fid);
    bool fast_r = CheckCountryFlagSimd(static_cast<int16_t>(tag >> 32), fid);
    if (g_cfg.verify_rk && t_in_trig_verify == 0) {
        ++t_in_trig_verify;
        bool orig_r = g_orig_has_ctry_flag(trig_void, scope, a3, a4);
        --t_in_trig_verify;
        RecordTrigVerify("HasCtryFlag", trig_void, fast_r, orig_r);
        return orig_r;
    }
    return fast_r;
}

CompiledVarArith* GetOrCompileVarArith(void* va_void) {
    uintptr_t k = reinterpret_cast<uintptr_t>(va_void);
    uint32_t idx = static_cast<uint32_t>((k * 0x9e3779b97f4a7c15ULL) >> (64 - 16)) & kVarArithCacheMsk;
    for (uint32_t probe = 0; probe < 16; ++probe) {
        VarArithSlot& slot = g_var_arith_cache[(idx + probe) & kVarArithCacheMsk];
        uintptr_t cur = slot.key.load(std::memory_order_acquire);
        if (cur == k) return slot.va;
        if (cur == 0) {
            auto* va = reinterpret_cast<const uint8_t*>(va_void);
            // Only pure local blocks without export_to_variable (va+0x68..0x70) can bypass native setup.
            auto* exp_beg  = *reinterpret_cast<void* const* const*>(va + 0x68);
            auto* exp_end  = *reinterpret_cast<void* const* const*>(va + 0x70);
            auto* trig_beg = *reinterpret_cast<void* const* const*>(va + 0x80);
            auto* trig_end = *reinterpret_cast<void* const* const*>(va + 0x88);
            auto* eff_beg  = *reinterpret_cast<void* const* const*>(va + 0x98);
            ptrdiff_t cnt = trig_end - trig_beg;

            CompiledVarArith* out = nullptr;
            if (exp_beg == exp_end && trig_beg && eff_beg && cnt > 0 && cnt <= 64) {
                std::vector<LocalArithStep> steps(static_cast<size_t>(cnt));
                bool pure = true;
                for (ptrdiff_t i = 0; i < cnt && pure; ++i) {
                    LocalArithStep& st = steps[static_cast<size_t>(i)];
                    st.eff_op = 0xFF;
                    st.trig_op = 0xFF;

                    void* e = eff_beg[i];
                    if (e) {
                        // Native VarArithTrig without export_to_variable routes effect writes to
                        // TLS fallback 0x1FD6008 (invisible to subsequent checks); fall back natively.
                        pure = false;
                        break;
                    }

                    void* t = trig_beg[i];
                    if (t) {
                        uintptr_t vt = *reinterpret_cast<const uintptr_t*>(t);
                        if (vt != g_vtbl_chk && vt != g_vtbl_iseq) { pure = false; break; }
                        auto* tb = reinterpret_cast<const uint8_t*>(t);
                        if ((*reinterpret_cast<const uint32_t*>(tb + 0x60) & 0x4000u) != 0) { pure = false; break; }
                        uint16_t lhs = InternAstString(reinterpret_cast<const eu4::MsvcString*>(tb + 0x68));
                        bool has_rhs = (*reinterpret_cast<const uint64_t*>(tb + 0x98) != 0);
                        uint16_t rhs = has_rhs ? InternAstString(reinterpret_cast<const eu4::MsvcString*>(tb + 0x88)) : 0;
                        if (lhs == 0 || (has_rhs && rhs == 0)) { pure = false; break; }
                        if (vt == g_vtbl_chk) st.trig_op = has_rhs ? MOP_JZ_CHECK_VAR : MOP_JZ_CHECK_IMM;
                        else                  st.trig_op = has_rhs ? MOP_JZ_ISEQ_VAR  : MOP_JZ_ISEQ_IMM;
                        st.trig_lhs = lhs;
                        st.trig_rhs = rhs;
                        st.trig_imm = *reinterpret_cast<const int32_t*>(tb + 0xA8);
                    }
                }
                if (pure) {
                    size_t bytes = sizeof(CompiledVarArith) + (steps.size() > 1 ? (steps.size() - 1) * sizeof(LocalArithStep) : 0);
                    out = reinterpret_cast<CompiledVarArith*>(g_jit_pool.Alloc(bytes, 16));
                    if (out) {
                        out->step_count = static_cast<uint32_t>(steps.size());
                        out->pure_local = true;
                        memcpy(out->steps, steps.data(), steps.size() * sizeof(LocalArithStep));
                    }
                }
            }

            uintptr_t expected = 0;
            if (slot.key.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
                slot.va = out;
                slot.key.store(k, std::memory_order_release);
                return out;
            }
            if (expected == k) return slot.va;
            if (expected == 1) {
                while (slot.key.load(std::memory_order_acquire) == 1) { _mm_pause(); }
                if (slot.key.load(std::memory_order_acquire) == k) return slot.va;
            }
        } else if (cur == 1) {
            while (slot.key.load(std::memory_order_acquire) == 1) { _mm_pause(); }
            if (slot.key.load(std::memory_order_acquire) == k) return slot.va;
        }
    }
    return nullptr;
}

bool __fastcall DetourVarArithTrig(void* va_void, void* scope, uint64_t a3, uint64_t a4) {
    if (t_force_native_trig || !g_cfg.fast_localvar || g_cfg.verify_mode || !va_void || !scope ||
        t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        return g_orig_var_arith_trig(va_void, scope, a3, a4);
    }

    CompiledVarArith* cva = GetOrCompileVarArith(va_void);
    if (!cva || !cva->pure_local) {
        return g_orig_var_arith_trig(va_void, scope, a3, a4);
    }

    void* rd_cv = nullptr;
    FlatTable* rd_tbl = ResolveReadScope(scope, rd_cv);
    if (rd_tbl && rd_cv) EnsureImported(rd_tbl, rd_cv);

    uint16_t loc_ids[64];
    int32_t  loc_vals[64];
    uint32_t loc_cnt = 0;

    auto read_var = [&](uint16_t id) -> int32_t {
        for (uint32_t j = 0; j < loc_cnt; ++j) {
            if (loc_ids[j] == id) return loc_vals[j];
        }
        return rd_tbl ? FlatGetNoImport(rd_tbl, id) : 0;
    };
    auto write_var = [&](uint16_t id, int32_t v) {
        for (uint32_t j = 0; j < loc_cnt; ++j) {
            if (loc_ids[j] == id) { loc_vals[j] = v; return; }
        }
        if (loc_cnt < 64) {
            loc_ids[loc_cnt] = id;
            loc_vals[loc_cnt] = v;
            ++loc_cnt;
        }
    };

    ++g_fast_localvar_exec;
    for (uint32_t i = 0; i < cva->step_count; ++i) {
        const LocalArithStep& st = cva->steps[i];
        if (st.eff_op != 0xFF) {
            int32_t rhs = st.eff_imm;
            if (st.eff_op == MOP_SET_VAR || st.eff_op == MOP_ADD_VAR || st.eff_op == MOP_SUB_VAR ||
                st.eff_op == MOP_MUL_VAR || st.eff_op == MOP_DIV_VAR) {
                rhs = read_var(st.eff_rhs);
            }
            int32_t res = rhs;
            if (st.eff_op == MOP_ADD_IMM || st.eff_op == MOP_ADD_VAR) {
                res = eu4::FixedAdd(read_var(st.eff_lhs), rhs);
            } else if (st.eff_op == MOP_SUB_IMM || st.eff_op == MOP_SUB_VAR) {
                res = eu4::FixedSub(read_var(st.eff_lhs), rhs);
            } else if (st.eff_op == MOP_MUL_IMM || st.eff_op == MOP_MUL_VAR) {
                res = eu4::FixedMul(read_var(st.eff_lhs), rhs);
            } else if (st.eff_op == MOP_DIV_IMM || st.eff_op == MOP_DIV_VAR) {
                if (rhs == 0) {

                    return g_orig_var_arith_trig(va_void, scope, a3, a4);
                }
                res = eu4::FixedDiv(read_var(st.eff_lhs), rhs);
            }
            write_var(st.eff_lhs, res);
        }
        if (st.trig_op != 0xFF) {
            int32_t lhs = read_var(st.trig_lhs);
            int32_t rhs = (st.trig_op == MOP_JZ_CHECK_VAR || st.trig_op == MOP_JZ_ISEQ_VAR)
                              ? read_var(st.trig_rhs) : st.trig_imm;
            bool ok = (st.trig_op == MOP_JZ_ISEQ_IMM || st.trig_op == MOP_JZ_ISEQ_VAR)
                          ? (lhs == rhs) : (lhs >= rhs);
            if (!ok) return false;
        }
    }
    return true;
}

bool ResolveEffectRhs(void* eff_void, void* scope, uint16_t lhs_id, int32_t& out_rhs) {
    auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
    int32_t rhs = *reinterpret_cast<const int32_t*>(eff + 0x78);
    uint32_t flags = *reinterpret_cast<const uint32_t*>(eff + 0x2C);

    if (flags & 0x400u) {
        int32_t src_pid = g_fn_eff_src_prov(eff_void, scope);
        void* src_cv = nullptr;
        FlatTable* src_tbl = nullptr;
        if (src_pid > 0) {
            src_tbl = ResolveProvTable(src_pid, src_cv);
        } else {
            uint64_t tag = 0;
            g_fn_eff_src_country(eff_void, &tag, scope);
            if ((tag >> 56) != 0) {
                src_tbl = ResolveCountryTable(static_cast<int16_t>(tag >> 32), src_cv);
            } else {
                goto check_rhs_name;
            }
        }
        if (!src_tbl || !src_cv) return false;
        rhs = FlatGet(src_tbl, src_cv, lhs_id);
    }

check_rhs_name:
    if (*reinterpret_cast<const uint64_t*>(eff + 0x68) != 0) {
        uint16_t rhs_id = InternAstString(reinterpret_cast<const eu4::MsvcString*>(eff + 0x58));
        if (rhs_id == 0) return false;
        void* rcv = nullptr;
        FlatTable* rtbl = ResolveReadScope(scope, rcv);
        rhs = (rtbl && rcv) ? FlatGet(rtbl, rcv, rhs_id) : 0;
    }

    out_rhs = rhs;
    return true;
}

__forceinline const uint8_t* FastGetLocalVarMap() {
    const auto* tbl = *reinterpret_cast<const uint64_t* const*>(g_eu4_base + eu4::RVA_g_LocalVarMap + 8);
    if (!tbl) return nullptr;
    thread_local const uint64_t* tl_tbl = nullptr;
    thread_local const uint8_t*  tl_map = nullptr;
    if (tbl == tl_tbl && tl_map) return tl_map;

    uint32_t tid = __readgsdword(0x48);
    uint64_t hash = static_cast<uint64_t>(tid) * 0x9e3779b97f4a7c15ULL;
    const uint64_t* cur = tbl;
    while (cur) {
        uint64_t log2_sz = cur[1];
        uint64_t mask = (1ULL << log2_sz) - 1ULL;
        uint64_t idx = hash >> (64 - log2_sz);
        for (;;) {
            const auto* ent = reinterpret_cast<const uint8_t*>(cur) + ((idx + 1) << 4);
            uint32_t key = *reinterpret_cast<const uint32_t*>(ent);
            if (key == 0) break;
            if (key == tid) {
                const uint8_t* mp = *reinterpret_cast<const uint8_t* const*>(ent + 8);
                if (mp) {
                    tl_tbl = tbl;
                    tl_map = mp;
                }
                return mp;
            }
            idx = (idx + 1) & mask;
        }
        cur = reinterpret_cast<const uint64_t*>(cur[0]);
    }
    return nullptr;
}

bool TryReadLocalOverlay(void* scope, const eu4::MsvcString* name, int32_t& out_val) {
    const uint8_t* lmap = FastGetLocalVarMap();
    if (!lmap || !scope || !name) return false;

    const uint64_t sz = *reinterpret_cast<const uint64_t*>(lmap + 0x10);
    if (sz == 0) {
        ++g_overlay_localvar_misses;
        return false;
    }
    const uintptr_t head = *reinterpret_cast<const uintptr_t*>(lmap + 0x08);
    if (!head) {
        ++g_overlay_localvar_misses;
        return false;
    }

    if (sz == 1) {
        const uintptr_t node = *reinterpret_cast<const uintptr_t*>(head);
        if (node && node != head) {
            const uintptr_t only_key = *reinterpret_cast<const uintptr_t*>(node + 0x10);
            void* cur = scope;
            for (int depth = 0; depth < 256 && cur; ++depth) {
                if (reinterpret_cast<uintptr_t>(cur) == only_key) {
                    auto* beg = *reinterpret_cast<void* const* const*>(node + 0x18);
                    auto* end = *reinterpret_cast<void* const* const*>(node + 0x20);
                    for (ptrdiff_t i = (end - beg) - 1; i >= 0; --i) {
                        void* lcv = beg[i];
                        if (lcv && g_orig_has_var(lcv, name)) {
                            g_orig_get_var(lcv, &out_val, name);
                            ++g_overlay_localvar_hits;
                            return true;
                        }
                    }
                    break;
                }
                void* next = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(cur) + 0x18);
                if (next == cur) break;
                cur = next;
            }
        }
        ++g_overlay_localvar_misses;
        return false;
    }

    const auto* buckets  = *reinterpret_cast<const uintptr_t* const*>(lmap + 0x18);
    const uint64_t mask  = *reinterpret_cast<const uint64_t*>(lmap + 0x30);
    if (!buckets) return false;

    void* cur = scope;
    for (int depth = 0; depth < 256 && cur; ++depth) {
        uintptr_t key = reinterpret_cast<uintptr_t>(cur);

        uint64_t h = 0xcbf29ce484222325ULL;
        for (int b = 0; b < 8; ++b) {
            h ^= ((key >> (b * 8)) & 0xFFu);
            h *= 0x100000001b3ULL;
        }
        uint64_t bi = (h & mask) << 1;
        uintptr_t node = buckets[bi + 1];
        if (node && node != head) {
            uintptr_t last = buckets[bi];
            for (;;) {
                if (*reinterpret_cast<const uintptr_t*>(node + 0x10) == key) {
                    auto* beg = *reinterpret_cast<void* const* const*>(node + 0x18);
                    auto* end = *reinterpret_cast<void* const* const*>(node + 0x20);
                    for (ptrdiff_t i = (end - beg) - 1; i >= 0; --i) {
                        void* lcv = beg[i];
                        if (lcv && g_orig_has_var(lcv, name)) {
                            g_orig_get_var(lcv, &out_val, name);
                            ++g_overlay_localvar_hits;
                            return true;
                        }
                    }
                    break;
                }
                if (node == last) break;
                node = *reinterpret_cast<const uintptr_t*>(node + 8);
            }
        }
        void* next = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(cur) + 0x18);
        if (next == cur) break;
        cur = next;
    }
    ++g_overlay_localvar_misses;
    return false;
}

int32_t* __fastcall DetourGetFromScope(int32_t* out, void* scope, const eu4::MsvcString* name) {
    if (!scope || !name || t_bypass_flat_vars > 0) {
        return g_orig_get_from_scope(out, scope, name);
    }

    if (FastGetLocalVarDepth() > 0) {
        if (!g_cfg.verify_mode && g_cfg.fast_localvar) {
            int32_t lv = 0;
            if (TryReadLocalOverlay(scope, name, lv)) {
                *out = lv;
                return out;
            }

        } else {
            ++g_fallback_localvar;
            void* cv = nullptr;
            FlatTable* tbl = ResolveReadScope(scope, cv);
            if (tbl && cv) FlushTableToNative(tbl, cv);
            return g_orig_get_from_scope(out, scope, name);
        }
    }

    void* cv = nullptr;
    FlatTable* tbl = ResolveReadScope(scope, cv);
    if (!tbl || !cv) {
        if (!g_cfg.verify_mode) { *out = 0; return out; }
        int32_t* nat = g_orig_get_from_scope(out, scope, name);
        if (*nat != 0) ReportMismatch("GetFromScope(null)", name->c_str(), 0, *nat, 0);
        return nat;
    }

    uint16_t id = InternByContent(name);
    if (id == 0) {
        FlushTableToNative(tbl, cv);
        return g_orig_get_from_scope(out, scope, name);
    }

    int32_t fv = FlatGet(tbl, cv, id);
    if (g_cfg.verify_mode) {
        g_verify_ops.fetch_add(1, std::memory_order_relaxed);
        int32_t nv = 0;
        g_orig_get_from_scope(&nv, scope, name);
        if (fv != nv) ReportMismatch("GetFromScope", name->c_str(), fv, nv, reinterpret_cast<uintptr_t>(cv));
        *out = nv;
        return out;
    }
    *out = fv;
    return out;
}

int32_t* __fastcall DetourGetVariable(void* cv, int32_t* out, const eu4::MsvcString* name) {
    if (t_bypass_flat_vars > 0) return g_orig_get_var(cv, out, name);
    FlatTable* tbl = LookupTableForCVariables(cv);
    if (!tbl || !name) return g_orig_get_var(cv, out, name);
    uint16_t id = InternByContent(name);
    if (id == 0) {
        FlushTableToNative(tbl, cv);
        return g_orig_get_var(cv, out, name);
    }
    int32_t fv = FlatGet(tbl, cv, id);
    if (g_cfg.verify_mode) {
        g_verify_ops.fetch_add(1, std::memory_order_relaxed);
        int32_t nv = 0;
        g_orig_get_var(cv, &nv, name);
        if (fv != nv) ReportMismatch("GetVariable", name->c_str(), fv, nv, reinterpret_cast<uintptr_t>(cv));
        *out = nv;
        return out;
    }
    *out = fv;
    return out;
}

void __fastcall DetourSetVariable(void* cv, const eu4::MsvcString* name, const int32_t* val) {
    if (t_bypass_flat_vars > 0) {
        g_orig_set_var(cv, name, val);
        if (FlatTable* tbl = LookupTableForCVariables(cv)) InvalidateTable(tbl);
        return;
    }
    FlatTable* tbl = LookupTableForCVariables(cv);
    if (!tbl || !name || !val) {
        g_orig_set_var(cv, name, val);
        return;
    }
    uint16_t id = InternByContent(name);
    if (id == 0) {
        FlushTableToNative(tbl, cv);
        g_orig_set_var(cv, name, val);
        return;
    }
    FlatSet(tbl, cv, id, *val);
    if (g_cfg.verify_mode) {
        g_verify_ops.fetch_add(1, std::memory_order_relaxed);
        g_orig_set_var(cv, name, val);
    }
}

bool __fastcall DetourHasVariable(void* cv, const eu4::MsvcString* name) {
    if (t_bypass_flat_vars > 0) return g_orig_has_var(cv, name);
    FlatTable* tbl = LookupTableForCVariables(cv);
    if (!tbl || !name) return g_orig_has_var(cv, name);
    uint16_t id = InternByContent(name);
    if (id == 0) {
        FlushTableToNative(tbl, cv);
        return g_orig_has_var(cv, name);
    }
    bool fh = FlatHas(tbl, cv, id);
    if (g_cfg.verify_mode) {
        g_verify_ops.fetch_add(1, std::memory_order_relaxed);
        bool nh = g_orig_has_var(cv, name);
        if (fh != nh) ReportMismatch("HasVariable", name->c_str(), fh ? 1 : 0, nh ? 1 : 0, reinterpret_cast<uintptr_t>(cv));
        return nh;
    }
    return fh;
}

template <bool IsEq>
bool __fastcall DetourVarTrigger(void* trig_void, void* scope, uint64_t a3, uint64_t a4) {
    auto orig_fn = IsEq ? g_orig_iseq_trig : g_orig_check_trig;
    if (t_force_native_trig || !trig_void || !scope || t_bypass_flat_vars > 0) {
        return orig_fn(trig_void, scope, a3, a4);
    }

    bool in_local = (FastGetLocalVarDepth() > 0);
    if (in_local && (g_cfg.verify_mode || !g_cfg.fast_localvar)) {
        ++g_fallback_localvar;
        void* cv = nullptr;
        FlatTable* tbl = ResolveReadScope(scope, cv);
        if (tbl && cv) FlushTableToNative(tbl, cv);
        return orig_fn(trig_void, scope, a3, a4);
    }

    auto* trig = reinterpret_cast<const uint8_t*>(trig_void);
    const auto* lhs_str = reinterpret_cast<const eu4::MsvcString*>(trig + 0x68);
    void* cv = nullptr;
    FlatTable* tbl = ResolveReadScope(scope, cv);

    int32_t lhs = 0;
    uint16_t lhs_id = 0;
    if (in_local && TryReadLocalOverlay(scope, lhs_str, lhs)) {

    } else {
        lhs_id = InternAstString(lhs_str);
        if (lhs_id == 0) {
            if (tbl && cv) FlushTableToNative(tbl, cv);
            return orig_fn(trig_void, scope, a3, a4);
        }
        lhs = (tbl && cv) ? FlatGet(tbl, cv, lhs_id) : 0;
    }

    int32_t rhs = *reinterpret_cast<const int32_t*>(trig + 0xA8);
    if (*reinterpret_cast<const uint64_t*>(trig + 0x98) != 0) {
        const auto* rhs_str = reinterpret_cast<const eu4::MsvcString*>(trig + 0x88);
        if (!in_local || !TryReadLocalOverlay(scope, rhs_str, rhs)) {
            uint16_t rhs_id = InternAstString(rhs_str);
            if (rhs_id == 0) {
                if (tbl && cv) FlushTableToNative(tbl, cv);
                return orig_fn(trig_void, scope, a3, a4);
            }
            rhs = (tbl && cv) ? FlatGet(tbl, cv, rhs_id) : 0;
        }
    }

    if ((*reinterpret_cast<const uint32_t*>(trig + 0x60) & 0x4000u) != 0) {
        if (lhs_id == 0) {
            lhs_id = InternAstString(lhs_str);
            if (lhs_id == 0) {
                if (tbl && cv) FlushTableToNative(tbl, cv);
                return orig_fn(trig_void, scope, a3, a4);
            }
        }
        int32_t src_pid = g_fn_trig_src_prov(trig_void, scope);
        void* scv = nullptr;
        FlatTable* stbl = nullptr;
        bool valid_scope = true;
        if (src_pid > 0) {
            stbl = ResolveProvTable(src_pid, scv);
        } else {
            uint64_t tag = 0;
            g_fn_trig_src_country(trig_void, &tag, scope);
            if ((tag >> 56) != 0) {
                stbl = ResolveCountryTable(static_cast<int16_t>(tag >> 32), scv);
            } else {
                valid_scope = false;
            }
        }
        if (valid_scope) {
            if (!stbl || !scv) {
                if (tbl && cv) FlushTableToNative(tbl, cv);
                return orig_fn(trig_void, scope, a3, a4);
            }
            rhs = FlatGet(stbl, scv, lhs_id);
        }
    }

    bool res = IsEq ? (lhs == rhs) : (lhs >= rhs);
    if (g_cfg.verify_mode) {
        g_verify_ops.fetch_add(1, std::memory_order_relaxed);
        bool nres = orig_fn(trig_void, scope, a3, a4);
        if (res != nres) {
            ReportMismatch(IsEq ? "IsEqVarTrig" : "CheckVarTrig", lhs_str->c_str(),
                           res ? 1 : 0, nres ? 1 : 0, reinterpret_cast<uintptr_t>(cv));
        }
        return nres;
    }
    return res;
}

enum class VarOp { Set, Add, Sub, Mul, Div };

template <VarOp Op>
void __fastcall DetourVarEffect(void* eff_void, void* scope, uint64_t a3, uint64_t a4) {
    FnEffExec orig_fn = nullptr;
    const char* op_name = "";
    switch (Op) {
        case VarOp::Set: orig_fn = g_orig_set_var_eff; op_name = "SetVarEff"; break;
        case VarOp::Add: orig_fn = g_orig_change_var_eff; op_name = "ChangeVarEff"; break;
        case VarOp::Sub: orig_fn = g_orig_sub_var_eff; op_name = "SubVarEff"; break;
        case VarOp::Mul: orig_fn = g_orig_mul_var_eff; op_name = "MulVarEff"; break;
        case VarOp::Div: orig_fn = g_orig_div_var_eff; op_name = "DivVarEff"; break;
    }

    if (!eff_void || !scope || t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        if (t_bypass_flat_vars == 0 && FastGetLocalVarDepth() > 0) {

            if (g_cfg.verify_mode || !g_cfg.fast_localvar) {
                ++g_fallback_localvar;
                void* cv = nullptr;
                FlatTable* tbl = ResolveTargetScope(scope, cv);
                if (tbl && cv) FlushTableToNative(tbl, cv);
            }
        }
        orig_fn(eff_void, scope, a3, a4);
        return;
    }

    auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
    const auto* lhs_str = reinterpret_cast<const eu4::MsvcString*>(eff + 0x38);
    uint16_t lhs_id = InternAstString(lhs_str);
    void* dst_cv = nullptr;
    FlatTable* dst_tbl = ResolveTargetScope(scope, dst_cv);

    int32_t rhs = 0;
    if (lhs_id == 0 || !dst_tbl || !dst_cv || !ResolveEffectRhs(eff_void, scope, lhs_id, rhs)) {
        if (dst_tbl && dst_cv) FlushTableToNative(dst_tbl, dst_cv);
        orig_fn(eff_void, scope, a3, a4);
        if (dst_tbl) InvalidateTable(dst_tbl);
        return;
    }

    if constexpr (Op == VarOp::Div) {
        if (rhs == 0) {

            rhs = 1;
            ++g_div0_fast_cnt;
        }
    }

    int32_t res = rhs;
    if constexpr (Op != VarOp::Set) {
        int32_t lhs = FlatGet(dst_tbl, dst_cv, lhs_id);
        if constexpr (Op == VarOp::Add) res = eu4::FixedAdd(lhs, rhs);
        else if constexpr (Op == VarOp::Sub) res = eu4::FixedSub(lhs, rhs);
        else if constexpr (Op == VarOp::Mul) res = eu4::FixedMul(lhs, rhs);
        else if constexpr (Op == VarOp::Div) res = eu4::FixedDiv(lhs, rhs);
    }

    if (g_cfg.verify_mode) {
        g_verify_ops.fetch_add(1, std::memory_order_relaxed);
        orig_fn(eff_void, scope, a3, a4);
        int32_t nv = 0;
        g_orig_get_var(dst_cv, &nv, lhs_str);
        if (res != nv) ReportMismatch(op_name, lhs_str->c_str(), res, nv, reinterpret_cast<uintptr_t>(dst_cv));
        FlatSet(dst_tbl, dst_cv, lhs_id, nv);
        return;
    }

    FlatSet(dst_tbl, dst_cv, lhs_id, res);
}

void __fastcall DetourRoundVarEff(void* eff_void, void* scope, uint64_t a3, uint64_t a4) {
    if (!eff_void || !scope || g_cfg.verify_mode || t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        g_orig_round_var_eff(eff_void, scope, a3, a4);
        return;
    }
    auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
    const auto* lhs_str = reinterpret_cast<const eu4::MsvcString*>(eff + 0x38);
    uint16_t lhs_id = InternAstString(lhs_str);
    void* dst_cv = nullptr;
    FlatTable* dst_tbl = ResolveTargetScope(scope, dst_cv);
    int32_t rhs = 0;
    if (lhs_id == 0 || !dst_tbl || !dst_cv || !ResolveEffectRhs(eff_void, scope, lhs_id, rhs)) {
        if (dst_tbl && dst_cv) FlushTableToNative(dst_tbl, dst_cv);
        g_orig_round_var_eff(eff_void, scope, a3, a4);
        if (dst_tbl) InvalidateTable(dst_tbl);
        return;
    }
    int32_t lhs = FlatGet(dst_tbl, dst_cv, lhs_id);
    FlatSetNoImport(dst_tbl, lhs_id, eu4::FixedRound(lhs, rhs));
    ++g_round_fast_cnt;
}

void __fastcall DetourModVarEff(void* eff_void, void* scope, uint64_t a3, uint64_t a4) {
    if (!eff_void || !scope || g_cfg.verify_mode || t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        g_orig_mod_var_eff(eff_void, scope, a3, a4);
        return;
    }
    auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
    const auto* lhs_str = reinterpret_cast<const eu4::MsvcString*>(eff + 0x38);
    uint16_t lhs_id = InternAstString(lhs_str);
    void* dst_cv = nullptr;
    FlatTable* dst_tbl = ResolveTargetScope(scope, dst_cv);
    int32_t rhs = 0;
    if (lhs_id == 0 || !dst_tbl || !dst_cv || !ResolveEffectRhs(eff_void, scope, lhs_id, rhs)) {
        if (dst_tbl && dst_cv) FlushTableToNative(dst_tbl, dst_cv);
        g_orig_mod_var_eff(eff_void, scope, a3, a4);
        if (dst_tbl) InvalidateTable(dst_tbl);
        return;
    }
    int32_t lhs = FlatGet(dst_tbl, dst_cv, lhs_id);
    FlatSetNoImport(dst_tbl, lhs_id, eu4::FixedMod(lhs, rhs));
    ++g_mod_fast_cnt;
}

void __fastcall DetourSqrtVarEff(void* eff_void, void* scope, uint64_t a3, uint64_t a4) {
    if (eff_void && scope && !g_cfg.verify_mode && t_bypass_flat_vars == 0 && FastGetLocalVarDepth() == 0) {
        auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
        const auto* lhs_str = reinterpret_cast<const eu4::MsvcString*>(eff + 0x38);
        uint16_t lhs_id = InternAstString(lhs_str);
        void* dst_cv = nullptr;
        FlatTable* dst_tbl = ResolveTargetScope(scope, dst_cv);
        if (dst_tbl && dst_cv) {
            if (lhs_id != 0) {
                int32_t cur_v = FlatGet(dst_tbl, dst_cv, lhs_id);
                // SqrtVarEff reads lhs directly from the native CVariables map (bypassing
                // GetVariable), then writes the result through CVariables::SetVariable
                // (DetourSetVariable -> FlatTable). Sync cur_v under flush_lock, then release
                // before invoking g_orig_sqrt_var_eff.
                AcquireSRWLockExclusive(&dst_tbl->flush_lock);
                g_orig_set_var(dst_cv, lhs_str, &cur_v);
                ReleaseSRWLockExclusive(&dst_tbl->flush_lock);
                g_orig_sqrt_var_eff(eff_void, scope, a3, a4);
                return;
            }
            FlushTableToNative(dst_tbl, dst_cv);
        }
    }
    g_orig_sqrt_var_eff(eff_void, scope, a3, a4);
}

bool FlatHasAnyPresent(FlatTable* tbl) {
    if (!tbl || tbl->state.load(std::memory_order_acquire) != 2) return false;
    uint16_t mc = tbl->max_chunk.load(std::memory_order_acquire);
    const uint32_t limit_mc = (mc <= kMaxChunks) ? mc : kMaxChunks;
    for (uint32_t ci = 0; ci < limit_mc; ++ci) {
        VarChunk* c = tbl->chunks[ci].load(std::memory_order_acquire);
        if (!c) continue;
        for (uint32_t w = 0; w < kChunkWords; ++w) {
            if (c->present[w] != 0) return true;
        }
    }
    return false;
}

// 200-byte 2-digit decimal LUT + fast unsigned /1000 (zero idiv on save serialization!)
static constexpr char kDigits200[201] =
    "0001020304050607080910111213141516171819"
    "2021222324252627282930313233343536373839"
    "4041424344454647484950515253545556575859"
    "6061626364656667686970717273747576777879"
    "8081828384858687888990919293949596979899";

inline char* AppendFixedPointFast(char* p, int32_t val) {
    uint32_t uval;
    if (val < 0) {
        *p++ = '-';
        uval = static_cast<uint32_t>(-static_cast<int64_t>(val));
    } else {
        uval = static_cast<uint32_t>(val);
    }
    // Exact unsigned /1000 for uval <= 2^31 via magic multiply: (uval * 0x10624DD3ULL) >> 38
    uint32_t uwhole = static_cast<uint32_t>((static_cast<uint64_t>(uval) * 0x10624DD3ULL) >> 38);
    uint32_t ufrac  = uval - uwhole * 1000u;

    // Format uwhole (up to 7 digits: max 2147483) using 2-digit LUT
    char tmp[12];
    char* t = tmp + 12;
    while (uwhole >= 100u) {
        uint32_t q = static_cast<uint32_t>((static_cast<uint64_t>(uwhole) * 0x51EB851FULL) >> 37);
        uint32_t r = uwhole - q * 100u;
        uwhole = q;
        t -= 2;
        t[0] = kDigits200[r * 2];
        t[1] = kDigits200[r * 2 + 1];
    }
    if (uwhole >= 10u) {
        t -= 2;
        t[0] = kDigits200[uwhole * 2];
        t[1] = kDigits200[uwhole * 2 + 1];
    } else {
        *--t = static_cast<char>('0' + uwhole);
    }
    size_t wlen = static_cast<size_t>((tmp + 12) - t);
    memcpy(p, t, wlen);
    p += wlen;

    *p++ = '.';
    uint32_t f_hi = (ufrac * 0x51EB851FULL) >> 37; // ufrac / 100 (0..9)
    uint32_t f_lo = ufrac - f_hi * 100u;           // ufrac % 100 (0..99)
    p[0] = static_cast<char>('0' + f_hi);
    p[1] = kDigits200[f_lo * 2];
    p[2] = kDigits200[f_lo * 2 + 1];
    return p + 3;
}

void EnsureSortedVarIds() {
    uint32_t cur_next = g_next_var_id.load(std::memory_order_acquire);
    if (cur_next <= 1) return;
    if (g_sorted_var_gen == cur_next) return;
    AcquireSRWLockExclusive(&g_sorted_var_lock);
    AcquireSRWLockShared(&g_intern_lock);
    cur_next = g_next_var_id.load(std::memory_order_acquire);
    if (g_sorted_var_gen != cur_next) {
        g_sorted_var_ids.resize(cur_next - 1);
        for (uint32_t i = 1; i < cur_next; ++i) {
            g_sorted_var_ids[i - 1] = static_cast<uint16_t>(i);
        }
        std::sort(g_sorted_var_ids.begin(), g_sorted_var_ids.end(), [](uint16_t a, uint16_t b) {
            return g_id_to_str[a].storage < g_id_to_str[b].storage;
        });
        if (g_var_sort_rank) {
            for (size_t r = 0; r < g_sorted_var_ids.size(); ++r) {
                g_var_sort_rank[g_sorted_var_ids[r]] = static_cast<uint16_t>(r);
            }
        }
        g_sorted_var_gen = cur_next;
    }
    ReleaseSRWLockShared(&g_intern_lock);
    ReleaseSRWLockExclusive(&g_sorted_var_lock);
}

using FnStreamWriteCstr = void(__fastcall*)(void* stream, const char* cstr);

bool TryFastWriteMembersFromFlat(FlatTable* tbl, void* cv, uint64_t writer_u) {
    if (!g_cfg.fast_save_load || g_cfg.verify_mode || !tbl || !cv || !writer_u) return false;
    auto* writer = reinterpret_cast<const uint8_t*>(writer_u);
    if (writer[0x18] != 0) return false; // Binary / ironman save: fall back to native writer.
    void* stream = *reinterpret_cast<void* const*>(writer + 0x10);
    if (!stream) return false;
    int32_t indent = *reinterpret_cast<const int32_t*>(writer + 0x08);
    if (indent < 0) indent = 0;
    if (indent > 511) indent = 511;

    if (!IsFlatTableBoundToCv(tbl, cv)) return false;

    EnsureSortedVarIds();
    AcquireSRWLockShared(&tbl->flush_lock);
    if (!IsFlatTableBoundToCv(tbl, cv)) {
        ReleaseSRWLockShared(&tbl->flush_lock);
        return false;
    }

    LARGE_INTEGER q0{}, q1{};
    QueryPerformanceCounter(&q0);

    const uint16_t mc = tbl->max_chunk.load(std::memory_order_acquire);
    const uint32_t limit_mc = (mc <= kMaxChunks) ? mc : kMaxChunks;
    VarChunk* chunks[kMaxChunks];
    for (uint32_t ci = 0; ci < limit_mc; ++ci) {
        chunks[ci] = tbl->chunks[ci].load(std::memory_order_acquire);
    }

    auto* vtbl = *reinterpret_cast<void* const* const*>(stream);
    auto fn_write_cstr = reinterpret_cast<FnStreamWriteCstr>(vtbl[0x38 / 8]);

    constexpr size_t kBufSize = 65536;
    thread_local char tl_buf[kBufSize];
    char* cur = tl_buf;
    char* const end = tl_buf + kBufSize - 1;
    uint64_t vars_written = 0;

    auto emit_var_line = [&](uint16_t id, int32_t val) {
        const std::string& name = g_id_to_str[id].storage;
        const size_t need = static_cast<size_t>(indent) + name.size() + 24;
        if (need >= kBufSize) {
            if (cur > tl_buf) {
                *cur = '\0';
                fn_write_cstr(stream, tl_buf);
                cur = tl_buf;
            }
            char num_buf[24];
            char* num_end = AppendFixedPointFast(num_buf, val);
            std::string big_line;
            big_line.reserve(need);
            if (indent > 0) big_line.append(static_cast<size_t>(indent), '\t');
            big_line.append(name);
            big_line.push_back('=');
            big_line.append(num_buf, static_cast<size_t>(num_end - num_buf));
            big_line.push_back('\n');
            fn_write_cstr(stream, big_line.c_str());
            ++vars_written;
            return;
        }
        if (static_cast<size_t>(end - cur) < need) {
            *cur = '\0';
            fn_write_cstr(stream, tl_buf);
            cur = tl_buf;
        }
        if (indent > 0) {
            memset(cur, '\t', static_cast<size_t>(indent));
            cur += indent;
        }
        memcpy(cur, name.data(), name.size());
        cur += name.size();
        *cur++ = '=';
        cur = AppendFixedPointFast(cur, val);
        *cur++ = '\n';
        ++vars_written;
    };

    AcquireSRWLockShared(&g_sorted_var_lock);
    uint32_t cur_next = g_next_var_id.load(std::memory_order_acquire);
    if (cur_next > 1 && g_sorted_var_gen != cur_next) {
        ReleaseSRWLockShared(&g_sorted_var_lock);
        ReleaseSRWLockShared(&tbl->flush_lock);
        return false;
    }

    // Fast O(ActiveVars) tzcnt extraction + stack sort (instead of O(AllGlobalVars) scan!)
    struct ActiveVar { uint16_t rank; uint16_t id; int32_t val; };
    constexpr uint32_t kStackCap = 1024u;
    ActiveVar active[kStackCap];
    uint32_t active_cnt = 0;
    bool overflowed = false;

    if (g_var_sort_rank) {
        for (uint32_t ci = 0; ci < limit_mc && !overflowed; ++ci) {
            VarChunk* c = chunks[ci];
            if (!c) continue;
            for (uint32_t w = 0; w < kChunkWords; ++w) {
                uint64_t mask = c->present[w];
                while (mask) {
                    unsigned long bit = 0;
                    _BitScanForward64(&bit, mask);
                    mask &= (mask - 1);
                    uint32_t slot = (w << 6) | static_cast<uint32_t>(bit);
                    uint16_t id = static_cast<uint16_t>((ci << kChunkShift) | slot);
                    if (id == 0 || id >= cur_next) continue;
                    if (active_cnt >= kStackCap) {
                        overflowed = true;
                        break;
                    }
                    active[active_cnt++] = {g_var_sort_rank[id], id, c->val[slot]};
                }
            }
        }
    } else {
        overflowed = true;
    }

    if (!overflowed) {
        if (active_cnt > 1) {
            std::sort(active, active + active_cnt, [](const ActiveVar& a, const ActiveVar& b) {
                return a.rank < b.rank;
            });
        }
        for (uint32_t i = 0; i < active_cnt; ++i) {
            emit_var_line(active[i].id, active[i].val);
        }
    } else {
        const size_t n_sorted = g_sorted_var_ids.size();
        const uint16_t* sorted_ids = g_sorted_var_ids.data();
        for (size_t i = 0; i < n_sorted; ++i) {
            uint16_t id = sorted_ids[i];
            uint32_t ci = id >> kChunkShift;
            if (ci >= limit_mc) continue;
            VarChunk* c = chunks[ci];
            if (!c) continue;
            uint32_t slot = id & kChunkMask;
            if ((c->present[slot >> 6] & (1ULL << (slot & 63))) == 0) continue;
            emit_var_line(id, c->val[slot]);
        }
    }

    ReleaseSRWLockShared(&g_sorted_var_lock);
    ReleaseSRWLockShared(&tbl->flush_lock);

    if (cur > tl_buf) {
        *cur = '\0';
        fn_write_cstr(stream, tl_buf);
    }

    QueryPerformanceCounter(&q1);
    g_fast_savewrite_qpc += (q1.QuadPart - q0.QuadPart);
    ++g_fast_savewrite_calls;
    g_fast_savewrite_vars += vars_written;
    return true;
}

uint64_t __fastcall DetourWriteMembers(uint64_t cv, uint64_t a2, uint64_t a3, uint64_t a4) {
    FlatTable* tbl = LookupTableForCVariables(reinterpret_cast<void*>(cv));
    if (tbl && TryFastWriteMembersFromFlat(tbl, reinterpret_cast<void*>(cv), a2)) {
        return 0;
    }
    if (tbl) FlushTableToNative(tbl, reinterpret_cast<void*>(cv));
    return g_orig_write_members(cv, a2, a3, a4);
}

uint64_t __fastcall DetourProvWriteMembers(uint64_t prov, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (prov) {
        void* cv = reinterpret_cast<void*>(prov + eu4::OFF_Province_Variables);
        FlatTable* tbl = LookupTableForCVariables(cv);
        if (tbl) {
            bool can_skip_flush = g_cfg.fast_save_load && !g_cfg.verify_mode && a2 != 0 &&
                                  (*reinterpret_cast<const uint8_t*>(a2 + 0x18) == 0) &&
                                  IsFlatTableBoundToCv(tbl, cv);
            if (can_skip_flush) {
                bool has_any = FlatHasAnyPresent(tbl);
                bool native_nonempty = (*reinterpret_cast<const uint64_t*>(reinterpret_cast<uintptr_t>(cv) + 0x20) != 0);
                if (has_any == native_nonempty) {
                    ++g_fast_savewrite_flushes_avoided;
                } else {
                    FlushTableToNative(tbl, cv);
                }
            } else {
                FlushTableToNative(tbl, cv);
            }
        }
    }
    return g_orig_prov_write_members(prov, a2, a3, a4);
}

uint64_t __fastcall DetourCountryWriteMembers(uint64_t country, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (country) {
        void* cv = reinterpret_cast<void*>(country + eu4::OFF_Country_Variables);
        FlatTable* tbl = LookupTableForCVariables(cv);
        if (tbl) {
            bool can_skip_flush = g_cfg.fast_save_load && !g_cfg.verify_mode && a2 != 0 &&
                                  (*reinterpret_cast<const uint8_t*>(a2 + 0x18) == 0) &&
                                  IsFlatTableBoundToCv(tbl, cv);
            if (can_skip_flush) {
                bool has_any = FlatHasAnyPresent(tbl);
                bool native_nonempty = (*reinterpret_cast<const uint64_t*>(reinterpret_cast<uintptr_t>(cv) + 0x20) != 0);
                if (has_any == native_nonempty) {
                    ++g_fast_savewrite_flushes_avoided;
                } else {
                    FlushTableToNative(tbl, cv);
                }
            } else {
                FlushTableToNative(tbl, cv);
            }
        }
    }
    return g_orig_country_write_members(country, a2, a3, a4);
}

uint64_t __fastcall DetourReadMember(uint64_t cv_u, uint64_t reader_u, uint64_t a3, uint64_t a4) {
    void* cv = reinterpret_cast<void*>(cv_u);
    if (g_cfg.fast_save_load && !g_cfg.verify_mode && cv && reader_u) {
        FlatTable* tbl = LookupTableForCVariables(cv);
        if (tbl) {
            auto* reader = reinterpret_cast<uint8_t*>(reader_u);
            const char* key_cstr = reinterpret_cast<const char*>(reader + 0x34);
            size_t key_len = strlen(key_cstr);
            uint16_t id = InternSlice(key_cstr, key_len);
            if (id != 0) {
                int32_t val = 0;
                if (!g_fn_read_fixed(reader + 0x440, &val)) {
                    g_fn_read_error(reader);
                }
                FlatSet(tbl, cv, id, val);
                ++g_fast_readmember_cnt;
                return 0;
            }
        }
    }
    FlatTable* tbl = LookupTableForCVariables(cv);
    if (tbl && cv) FlushTableToNative(tbl, cv);
    uint64_t r = g_orig_read_member(cv_u, reader_u, a3, a4);
    if (tbl) InvalidateTable(tbl);
    return r;
}

uint64_t __fastcall DetourProvReset(uint64_t prov, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (t_dirty_prov_mod_cnt > 0 && prov) {
        void* pp = reinterpret_cast<void*>(prov);
        for (uint32_t i = 0; i < t_dirty_prov_mod_cnt; ++i) {
            if (t_dirty_prov_mods[i].prov == pp) {
                t_dirty_prov_mods[i] = t_dirty_prov_mods[--t_dirty_prov_mod_cnt];
                break;
            }
        }
    }
    uint64_t r = g_orig_prov_reset(prov, a2, a3, a4);
    if (prov && g_prov_tables) {
        FlatTable* tbl = LookupTableForCVariables(reinterpret_cast<void*>(prov + eu4::OFF_Province_Variables));
        if (tbl) InvalidateTable(tbl);
    }
    mt_custom::InvalidateFlagIndex();
    g_global_flag_epoch.fetch_add(1, std::memory_order_release);
    eu4_rk::InvalidateStaticMap();
    return r;
}

__forceinline int32_t ResolveProvIdFromFlagsPtr(uintptr_t fptr) {
    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) return -1;
    uintptr_t prov_arr = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
    if (!prov_arr || fptr < prov_arr) return -1;
    uintptr_t diff = fptr - prov_arr;
    if (diff >= static_cast<uintptr_t>(kMaxProvinces) * eu4::OFF_Province_Stride) return -1;
    uintptr_t pid = diff / eu4::OFF_Province_Stride;
    uintptr_t rem = diff - pid * eu4::OFF_Province_Stride;
    if (rem == 0x1B8 || rem == 0x1F8) return static_cast<int32_t>(pid);
    return -1;
}

uint64_t __fastcall DetourFlagsSet(uint64_t flags_u, uint64_t flag_id_u, uint64_t date_u, uint64_t a4) {
    uint64_t r = g_orig_flags_set(flags_u, flag_id_u, date_u, a4);
    uint16_t fid = static_cast<uint16_t>(flag_id_u);
    int32_t pid = ResolveProvIdFromFlagsPtr(static_cast<uintptr_t>(flags_u));
    if (pid > 0 && fid != 0xFFFFu) {
        mt_custom::NotifyProvFlagSet(pid, fid);
    } else {
        // Non-province (global/country) flag mutated: bump Salsa global-flag epoch!
        g_global_flag_epoch.fetch_add(1, std::memory_order_release);
    }
    return r;
}

uint64_t __fastcall DetourFlagsClear(uint64_t flags_u, uint64_t flag_id_u, uint64_t a3, uint64_t a4) {
    uint64_t r = g_orig_flags_clear(flags_u, flag_id_u, a3, a4);
    int32_t pid = ResolveProvIdFromFlagsPtr(static_cast<uintptr_t>(flags_u));
    if (pid > 0) {
        mt_custom::NotifyProvFlagClear(pid, static_cast<uint16_t>(flag_id_u));
    } else {
        g_global_flag_epoch.fetch_add(1, std::memory_order_release);
    }
    return r;
}

uint64_t __fastcall DetourFlagsClearAll(uint64_t flags_u, uint64_t a2, uint64_t a3, uint64_t a4) {
    uint64_t r = g_orig_flags_clear_all(flags_u, a2, a3, a4);
    int32_t pid = ResolveProvIdFromFlagsPtr(static_cast<uintptr_t>(flags_u));
    if (pid > 0) {
        mt_custom::InvalidateFlagIndex();
    } else {
        g_global_flag_epoch.fetch_add(1, std::memory_order_release);
    }
    return r;
}

uint64_t __fastcall DetourFlagsReadMember(uint64_t flags_u, uint64_t reader_u, uint64_t a3, uint64_t a4) {
    uint64_t r = g_orig_flags_read_member(flags_u, reader_u, a3, a4);
    mt_custom::InvalidateFlagIndex();
    g_global_flag_epoch.fetch_add(1, std::memory_order_release);
    return r;
}

uint64_t __fastcall DetourDailySubXRay(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    // v2.0: ProvSetReligion1/2/3 + ProvSetOwner1/2/3 are all hooked in rk_accel.cpp;
    // no blanket MarkWorldReligDirty() needed every tick!
    LARGE_INTEGER q0{}, q1{};
    QueryPerformanceCounter(&q0);
    uint64_t r = g_orig_daily_sub(a1, a2, a3, a4);
    QueryPerformanceCounter(&q1);
    g_xray_daily_sub_qpc.fetch_add(q1.QuadPart - q0.QuadPart, std::memory_order_relaxed);
    return r;
}

uint64_t __fastcall DetourMonthlySubXRay(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    LARGE_INTEGER q0{}, q1{};
    QueryPerformanceCounter(&q0);
    uint64_t r = g_orig_monthly_sub(a1, a2, a3, a4);
    QueryPerformanceCounter(&q1);
    g_xray_monthly_sub_qpc.fetch_add(q1.QuadPart - q0.QuadPart, std::memory_order_relaxed);
    return r;
}

void RecordCalcModCaller(uintptr_t src_ptr, uint8_t flag_r8, int64_t dt_qpc, bool is_startup) {
    uintptr_t k = (src_ptr << 1) | (flag_r8 != 0 ? 1u : 0u);
    if (k == 0) k = 2;
    uint32_t idx = static_cast<uint32_t>((k * 0x9e3779b97f4a7c15ULL) >> (64 - 7)) & (kMaxCalcModCallers - 1);
    for (uint32_t probe = 0; probe < 16; ++probe) {
        CalcModCallerSlot& slot = g_calcmod_callers[(idx + probe) & (kMaxCalcModCallers - 1)];
        uintptr_t cur = slot.key.load(std::memory_order_acquire);
        if (cur == k) {
            ++slot.calls;
            slot.qpc += dt_qpc;
            if (is_startup) { ++slot.startup_calls; slot.startup_qpc += dt_qpc; }
            return;
        }
        if (cur == 0) {
            uintptr_t expected = 0;
            if (slot.key.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
                slot.src_ptr = src_ptr;
                slot.flag_r8 = flag_r8;
                slot.calls = 1;
                slot.qpc = dt_qpc;
                slot.startup_calls = is_startup ? 1 : 0;
                slot.startup_qpc = is_startup ? dt_qpc : 0;
                slot.key.store(k, std::memory_order_release);
                return;
            }
            if (expected == k) {
                ++slot.calls;
                slot.qpc += dt_qpc;
                if (is_startup) { ++slot.startup_calls; slot.startup_qpc += dt_qpc; }
                return;
            }
        }
    }
}

void QueueDirtyCtryModBit(uint64_t country, uint8_t bit, uint64_t src_file, uint8_t flag_r8) {
    for (uint32_t i = 0; i < t_dirty_ctry_mod_cnt; ++i) {
        if (t_dirty_ctry_mods[i].country == country) {
            if (bit == 1u && (t_dirty_ctry_mods[i].mask & 1u) != 0) {
                ++g_ctry_mod_coalesced;
            }
            if (bit == 1u) {
                t_dirty_ctry_mods[i].src_file = src_file;
                t_dirty_ctry_mods[i].flag_r8 |= flag_r8;
            }
            t_dirty_ctry_mods[i].mask |= bit;
            return;
        }
    }
    if (t_dirty_ctry_mod_cnt >= kMaxDirtyCtryMods) {
        FlushDirtyEstatesInternal("ctry_mod_full", 0);
    }
    t_dirty_ctry_mods[t_dirty_ctry_mod_cnt++] = {country, src_file, flag_r8, bit};
}

uint64_t __fastcall DetourCalcModXRay(uint64_t country, uint64_t src_file, uint64_t flag_r8, uint64_t a4) {
    if (g_cfg.country_mod_opt && !g_cfg.verify_mode && t_in_ctry_mod_eff > 0 && !t_flushing_estates && country != 0) {
        QueueDirtyCtryModBit(country, 1u, src_file, static_cast<uint8_t>(flag_r8 & 0xFF));
        return 0;
    }
    if (!eu4_xray::IsDeepXRayEnabled()) {
        return g_orig_country_calc_mod(country, src_file, flag_r8, a4);
    }
    eu4_xray::NoteSimThread();
    eu4_xray::CalcModKind prev_cmk = eu4_xray::CMK_OTHER;
    eu4_xray::OnCalcModEnter(static_cast<uintptr_t>(src_file), country, prev_cmk);
    LARGE_INTEGER q0{}, q1{};
    QueryPerformanceCounter(&q0);
    uint64_t r = g_orig_country_calc_mod(country, src_file, flag_r8, a4);
    QueryPerformanceCounter(&q1);
    eu4_xray::OnCalcModExit(prev_cmk);
    int64_t dt = q1.QuadPart - q0.QuadPart;
    bool is_startup = (g_bench.days == 0);
    g_xray_calc_mod_calls.fetch_add(1, std::memory_order_relaxed);
    g_xray_calc_mod_qpc.fetch_add(dt, std::memory_order_relaxed);
    if (is_startup) {
        g_xray_calc_mod_startup_calls.fetch_add(1, std::memory_order_relaxed);
        g_xray_calc_mod_startup_qpc.fetch_add(dt, std::memory_order_relaxed);
    }
    RecordCalcModCaller(static_cast<uintptr_t>(src_file), static_cast<uint8_t>(flag_r8 & 0xFF), dt, is_startup);
    return r;
}

uint64_t __fastcall DetourCtryMod34D160(uint64_t country, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (g_cfg.country_mod_opt && !g_cfg.verify_mode && t_in_ctry_mod_eff > 0 && !t_flushing_estates && country != 0) {
        QueueDirtyCtryModBit(country, 2u, 0, 0);
        return 0;
    }
    return g_orig_ctry_34d160(country, a2, a3, a4);
}

uint64_t __fastcall DetourCtryMod34DEA0(uint64_t country, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (g_cfg.country_mod_opt && !g_cfg.verify_mode && t_in_ctry_mod_eff > 0 && !t_flushing_estates && country != 0) {
        QueueDirtyCtryModBit(country, 4u, 0, 0);
        return 0;
    }
    return g_orig_ctry_34dea0(country, a2, a3, a4);
}

uint64_t __fastcall DetourCtryMod2E1670(uint64_t country, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (g_cfg.country_mod_opt && !g_cfg.verify_mode && t_in_ctry_mod_eff > 0 && !t_flushing_estates && country != 0) {
        QueueDirtyCtryModBit(country, 8u, 0, 0);
        return 0;
    }
    return g_orig_ctry_2e1670(country, a2, a3, a4);
}

__forceinline bool ProvHasModDef(const uint8_t* prov, void* mod_def) {
    auto* beg = *reinterpret_cast<const uint8_t* const* const*>(prov + 0x2F0);
    auto* end = *reinterpret_cast<const uint8_t* const* const*>(prov + 0x2F8);
    for (auto* p = beg; p < end; ++p) {
        const uint8_t* entry = *p;
        if (entry && *reinterpret_cast<void* const*>(entry + 0x30) == mod_def) return true;
    }
    return false;
}

void QueueDirtyProvMod(void* prov, bool needs_revolt) {
    for (uint32_t i = 0; i < t_dirty_prov_mod_cnt; ++i) {
        if (t_dirty_prov_mods[i].prov == prov) {
            if (needs_revolt) t_dirty_prov_mods[i].needs_revolt = true;
            ++g_prov_mod_coalesced;
            return;
        }
    }
    if (t_dirty_prov_mod_cnt >= kMaxDirtyProvMods) {
        FlushDirtyEstatesInternal("prov_mod_full", 0);
    }
    t_dirty_prov_mods[t_dirty_prov_mod_cnt++] = {prov, needs_revolt};
}

void __fastcall DetourAddProvModEff(void* eff_void, void* scope, uint64_t a3, uint64_t a4) {
    if (!g_cfg.prov_mod_opt || g_cfg.verify_mode || !eff_void || !scope ||
        t_estate_batch_depth <= 0 || t_flushing_estates) {
        g_orig_add_prov_mod(eff_void, scope, a3, a4);
        return;
    }
    int32_t pid = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(scope) + 0x28);
    if (pid <= 0 || static_cast<uint32_t>(pid) >= kMaxProvinces) {
        g_orig_add_prov_mod(eff_void, scope, a3, a4);
        return;
    }
    auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
    void* mod_def = *reinterpret_cast<void* const*>(eff + 0x40);
    if (!mod_def) {
        g_orig_add_prov_mod(eff_void, scope, a3, a4);
        return;
    }
    auto* mv = *reinterpret_cast<void* const* const*>(mod_def);
    auto is_valid = reinterpret_cast<FnModIsValid>(mv[0x90 / 8]);
    if (!is_valid(mod_def)) return;

    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) { g_orig_add_prov_mod(eff_void, scope, a3, a4); return; }
    uintptr_t prov_arr = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
    if (!prov_arr) { g_orig_add_prov_mod(eff_void, scope, a3, a4); return; }
    auto* prov = reinterpret_cast<uint8_t*>(prov_arr + static_cast<uintptr_t>(pid) * eu4::OFF_Province_Stride);

    if (ProvHasModDef(prov, mod_def)) {
        ++g_prov_mod_noop_skips;
        return;
    }
    int32_t dur = *reinterpret_cast<const int32_t*>(eff + 0x38);
    uint8_t hidden = *reinterpret_cast<const uint8_t*>(eff + 0x68);
    g_fn_prov_add_mod(prov, mod_def, dur, 0, hidden);
    QueueDirtyProvMod(prov, true);
}

void __fastcall DetourRemProvModEff(void* eff_void, void* scope, uint64_t a3, uint64_t a4) {
    if (!g_cfg.prov_mod_opt || g_cfg.verify_mode || !eff_void || !scope) {
        g_orig_rem_prov_mod(eff_void, scope, a3, a4);
        return;
    }
    auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
    void* mod_def = *reinterpret_cast<void* const*>(eff + 0x38);
    if (!mod_def) return;

    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) { g_orig_rem_prov_mod(eff_void, scope, a3, a4); return; }
    uintptr_t prov_arr = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
    if (!prov_arr) { g_orig_rem_prov_mod(eff_void, scope, a3, a4); return; }

    auto* sc = reinterpret_cast<const uint8_t*>(scope);
    int32_t pid = *reinterpret_cast<const int32_t*>(sc + 0x28);
    if (pid != 0) {
        if (pid < 0 || static_cast<uint32_t>(pid) >= kMaxProvinces) {
            g_orig_rem_prov_mod(eff_void, scope, a3, a4);
            return;
        }
        auto* prov = reinterpret_cast<uint8_t*>(prov_arr + static_cast<uintptr_t>(pid) * eu4::OFF_Province_Stride);
        if (!ProvHasModDef(prov, mod_def)) {
            ++g_prov_mod_noop_skips;
            return;
        }
        g_fn_prov_rem_mod(prov, mod_def);
        if (t_estate_batch_depth > 0 && !t_flushing_estates) {
            QueueDirtyProvMod(prov, false);
        } else {
            g_fn_prov_calc_mod(prov);
        }
        return;
    }

    uint32_t off = (sc[0x4B] != 0) ? 0x44u : 0x2Cu;
    uint64_t tag = *reinterpret_cast<const uint64_t*>(sc + off);
    if ((tag >> 56) == 0) return;
    int16_t cid = static_cast<int16_t>(tag >> 32);
    uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
    if (!cm || cid < 0) return;
    int32_t ctry_cnt = *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C);
    if (ctry_cnt <= 0 || cid >= ctry_cnt) return;
    const auto* carr = *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array);
    if (!carr || !carr[cid]) return;
    const auto* country = reinterpret_cast<const uint8_t*>(carr[cid]);
    const int32_t* pids = *reinterpret_cast<const int32_t* const*>(country + eu4::OFF_Country_OwnedProvs + 0x08);
    int32_t cnt = *reinterpret_cast<const int32_t*>(country + eu4::OFF_Country_OwnedProvs + 0x14);
    for (int32_t i = 0; i < cnt; ++i) {
        int32_t opid = pids[i];
        if (opid <= 0 || static_cast<uint32_t>(opid) >= kMaxProvinces) continue;
        auto* prov = reinterpret_cast<uint8_t*>(prov_arr + static_cast<uintptr_t>(opid) * eu4::OFF_Province_Stride);
        if (!ProvHasModDef(prov, mod_def)) {
            ++g_prov_mod_noop_skips;
            continue;
        }
        g_fn_prov_rem_mod(prov, mod_def);
        if (t_estate_batch_depth > 0 && !t_flushing_estates) {
            QueueDirtyProvMod(prov, false);
        } else {
            g_fn_prov_calc_mod(prov);
        }
    }
}

void __fastcall DetourAddCtryModEff(void* eff_void, void* scope, uint64_t a3, uint64_t a4) {
    if (g_cfg.country_mod_opt && !g_cfg.verify_mode && t_estate_batch_depth > 0 && !t_flushing_estates) {
        ++t_in_ctry_mod_eff;
        g_orig_add_ctry_mod(eff_void, scope, a3, a4);
        --t_in_ctry_mod_eff;
        return;
    }
    g_orig_add_ctry_mod(eff_void, scope, a3, a4);
}

void __fastcall DetourRemCtryModEff(void* eff_void, void* scope, uint64_t a3, uint64_t a4) {
    if (g_cfg.country_mod_opt && !g_cfg.verify_mode && t_estate_batch_depth > 0 && !t_flushing_estates) {
        ++t_in_ctry_mod_eff;
        g_orig_rem_ctry_mod(eff_void, scope, a3, a4);
        --t_in_ctry_mod_eff;
        return;
    }
    g_orig_rem_ctry_mod(eff_void, scope, a3, a4);
}

void __fastcall DetourWhileEffect(void* eff_void, void* scope, uint64_t a3, uint64_t a4) {
    if (!g_cfg.fast_while_loop || g_cfg.verify_mode || !eff_void || !scope ||
        t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        if (HasAnyDirtyBatch()) FlushDirtyEstatesInternal("while_bypass", 0);
        g_orig_while_eff(eff_void, scope, a3, a4);
        return;
    }
    auto* we = reinterpret_cast<uint8_t*>(eff_void);
    int32_t lim_cnt = *reinterpret_cast<const int32_t*>(we + 0x4C);
    if (lim_cnt <= 0) return;

    CompiledTrigger* lim_ct = GetOrCompileTrigger(we + 0x38);
    CompiledBlock* body_blk = GetOrCompileBlock(eff_void, false);
    if (!lim_ct && !body_blk) {
        if (HasAnyDirtyBatch()) FlushDirtyEstatesInternal("while_uncomp", 0);
        g_orig_while_eff(eff_void, scope, a3, a4);
        return;
    }

    void* dst_cv = nullptr;
    FlatTable* dst_tbl = ResolveTargetScope(scope, dst_cv);
    void* rd_cv = nullptr;
    FlatTable* rd_tbl = ResolveReadScope(scope, rd_cv);
    if (!dst_tbl || !dst_cv) {
        if (HasAnyDirtyBatch()) FlushDirtyEstatesInternal("while_noscope", 0);
        g_orig_while_eff(eff_void, scope, a3, a4);
        return;
    }
    EnsureImported(dst_tbl, dst_cv);
    if (rd_tbl && rd_cv && rd_tbl != dst_tbl) EnsureImported(rd_tbl, rd_cv);

    ++g_while_fast_calls;
    EstateBatchGuard guard;

    auto* lim_arr = *reinterpret_cast<void* const* const*>(we + 0x40);
    auto* b_beg = *reinterpret_cast<void* const* const*>(we + 0x10);
    auto* b_end = *reinterpret_cast<void* const* const*>(we + 0x18);

    uint32_t iter = 0;
    for (; iter < 100000u; ++iter) {
        EnsureImported(dst_tbl, dst_cv);
        if (rd_tbl && rd_cv && rd_tbl != dst_tbl) EnsureImported(rd_tbl, rd_cv);
        bool cond = true;
        if (lim_ct) {
            if (lim_ct->const_result != 0) {
                cond = (lim_ct->const_result == 2);
            } else {
                JitTrigFn tj = lim_ct->jit_fn.load(std::memory_order_acquire);
                if (tj) {
                    if (lim_ct->has_native_trig && HasAnyDirtyBatch()) {
                        FlushDirtyEstatesInternal("while_lim_jit", 0);
                    }
                    HOT_INC(g_trig_jit_calls);
                    cond = tj(rd_tbl, scope, &g_jit_runtime);
                } else {
                    cond = DetourLogicTrigger<0>(we + 0x38, scope, 0, 0);
                }
            }
        } else {
            if (HasAnyDirtyBatch()) FlushDirtyEstatesInternal("while_lim_nat", 0);
            for (int32_t i = 0; i < lim_cnt; ++i) {
                void* lt = lim_arr[i];
                auto* vt = *reinterpret_cast<void* const* const*>(lt);
                auto fn = reinterpret_cast<FnTrigEval>(vt[0x30 / 8]);
                if (!fn(lt, scope, 0, 0)) { cond = false; break; }
            }
        }
        if (!cond) break;

        ++g_while_fast_iters;
        if (body_blk) {
            JitBlockFn bj = body_blk->jit_fn.load(std::memory_order_acquire);
            if (bj) {
                ++g_jit_exec_calls;
                g_bytecode_ops_executed += body_blk->pure_var_ops;
                bj(dst_tbl, rd_tbl, scope, a3, &g_jit_runtime);
            } else {
                RunCompiledBlock(body_blk, scope, a3);
            }
        } else {
            for (auto* p = b_beg; p < b_end; ++p) {
                void* ch = *p;
                if (!ch) continue;
                if (HasAnyDirtyBatch() && !IsEstateBatchSafeEffect(ch)) {
                    auto* vt = *reinterpret_cast<void* const* const*>(ch);
                    FlushDirtyEstatesInternal("while_body_ch", reinterpret_cast<uintptr_t>(vt) - g_eu4_base);
                }
                auto* vt = *reinterpret_cast<void* const* const*>(ch);
                auto fn = reinterpret_cast<FnEffExec>(vt[0x78 / 8]);
                fn(ch, scope, a3, a4);
            }
        }
    }
}

bool __fastcall DetourHasProvModTrig(void* trig_void, void* scope, uint64_t a3, uint64_t a4) {
    if (t_force_native_trig || !g_cfg.fast_mod_triggers || g_cfg.verify_mode || !trig_void || !scope) {
        return g_orig_has_prov_mod(trig_void, scope, a3, a4);
    }
    int32_t pid = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(scope) + 0x28);
    if (pid <= 0 || static_cast<uint32_t>(pid) >= kMaxProvinces) {
        return g_orig_has_prov_mod(trig_void, scope, a3, a4);
    }
    auto* tr = reinterpret_cast<const uint8_t*>(trig_void);
    if (*reinterpret_cast<void* const*>(tr + 0x70) != nullptr) {
        return g_orig_has_prov_mod(trig_void, scope, a3, a4);
    }
    void* mod_def = *reinterpret_cast<void* const*>(tr + 0x68);
    if (!mod_def) return false;
    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) return g_orig_has_prov_mod(trig_void, scope, a3, a4);
    uintptr_t prov_arr = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
    if (!prov_arr) return g_orig_has_prov_mod(trig_void, scope, a3, a4);
    const auto* prov = reinterpret_cast<const uint8_t*>(prov_arr + static_cast<uintptr_t>(pid) * eu4::OFF_Province_Stride);
    HOT_INC(g_fast_has_prov_mod);
    bool fast_r = ProvHasModDef(prov, mod_def);
    if (g_cfg.verify_rk && t_in_trig_verify == 0) {
        ++t_in_trig_verify;
        bool orig_r = g_orig_has_prov_mod(trig_void, scope, a3, a4);
        --t_in_trig_verify;
        RecordTrigVerify("HasProvMod", trig_void, fast_r, orig_r);
        return orig_r;
    }
    return fast_r;
}

bool __fastcall DetourHasCtryModTrig(void* trig_void, void* scope, uint64_t a3, uint64_t a4) {
    if (t_force_native_trig || !g_cfg.fast_mod_triggers || g_cfg.verify_mode || !trig_void || !scope) {
        return g_orig_has_ctry_mod(trig_void, scope, a3, a4);
    }
    auto* sc = reinterpret_cast<const uint8_t*>(scope);
    uint32_t off = (sc[0x4B] != 0) ? 0x44u : 0x2Cu;
    uint64_t tag = *reinterpret_cast<const uint64_t*>(sc + off);
    if ((tag >> 56) == 0) {
        return g_orig_has_ctry_mod(trig_void, scope, a3, a4);
    }
    int16_t cid = static_cast<int16_t>(tag >> 32);
    uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
    if (!cm || cid < 0) return g_orig_has_ctry_mod(trig_void, scope, a3, a4);
    int32_t ctry_cnt = *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C);
    if (ctry_cnt <= 0 || cid >= ctry_cnt) return g_orig_has_ctry_mod(trig_void, scope, a3, a4);
    const auto* carr = *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array);
    if (!carr || !carr[cid]) return false;
    const auto* country = reinterpret_cast<const uint8_t*>(carr[cid]);
    void* mod_def = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(trig_void) + 0x68);
    if (!mod_def) return false;

    HOT_INC(g_fast_has_ctry_mod);
    bool fast_r = false;
    const uint8_t* n1 = *reinterpret_cast<const uint8_t* const*>(country + 0x1F0);
    while (n1) {
        const uint8_t* next = *reinterpret_cast<const uint8_t* const*>(n1 + 0x10);
        if (next) _mm_prefetch(reinterpret_cast<const char*>(next), _MM_HINT_T0);
        const uint8_t* entry = *reinterpret_cast<const uint8_t* const*>(n1);
        if (entry && *reinterpret_cast<void* const*>(entry + 0x30) == mod_def) { fast_r = true; break; }
        n1 = next;
    }
    if (!fast_r) {
        const uint8_t* n2 = *reinterpret_cast<const uint8_t* const*>(country + 0x220);
        while (n2) {
            const uint8_t* next = *reinterpret_cast<const uint8_t* const*>(n2 + 0x10);
            if (next) _mm_prefetch(reinterpret_cast<const char*>(next), _MM_HINT_T0);
            if (*reinterpret_cast<void* const*>(n2) == mod_def) { fast_r = true; break; }
            n2 = next;
        }
    }
    if (g_cfg.verify_rk && t_in_trig_verify == 0) {
        ++t_in_trig_verify;
        bool orig_r = g_orig_has_ctry_mod(trig_void, scope, a3, a4);
        --t_in_trig_verify;
        RecordTrigVerify("HasCtryMod", trig_void, fast_r, orig_r);
        return orig_r;
    }
    return fast_r;
}

uint64_t __fastcall DetourLocResolve(uint64_t parser_u, uint64_t slice_u, uint64_t a3, uint64_t a4) {
    if (parser_u && slice_u && !g_cfg.verify_mode) {
        auto* parser = reinterpret_cast<const uint8_t*>(parser_u);
        int32_t stype = *reinterpret_cast<const int32_t*>(parser + 0x28);
        void* cv = nullptr;
        FlatTable* tbl = nullptr;
        if (stype == 2) {
            uintptr_t prov = *reinterpret_cast<const uintptr_t*>(parser + 0x40);
            if (prov) {
                cv = reinterpret_cast<void*>(prov + eu4::OFF_Province_Variables);
                tbl = LookupTableForCVariables(cv);
            }
        } else if (stype == 1) {
            uintptr_t ctry = *reinterpret_cast<const uintptr_t*>(parser + 0x38);
            if (ctry) {
                cv = reinterpret_cast<void*>(ctry + eu4::OFF_Country_Variables);
                tbl = LookupTableForCVariables(cv);
            }
        } else if (stype == 0) {
            void* sc = *reinterpret_cast<void* const*>(parser + 0x30);
            if (sc) tbl = ResolveTargetScope(sc, cv);
        }
        if (tbl && cv) {
            const char* ptr = *reinterpret_cast<const char* const*>(slice_u);
            uint32_t len = *reinterpret_cast<const uint32_t*>(slice_u + 8);
            if (ptr && len > 0) {
                uint16_t vid = (len <= 512) ? FindExistingVarId(ptr, len) : 0;
                if (vid == 0) {
                    const void* dot = memchr(ptr, '.', len);
                    if (dot) {
                        size_t tok_len = static_cast<size_t>(reinterpret_cast<const char*>(dot) - ptr);
                        if (tok_len > 0 && tok_len <= 512) {
                            vid = FindExistingVarId(ptr, tok_len);
                        }
                    }
                }
                if (vid != 0) SyncSingleVarIfDirty(tbl, cv, vid);
            }
        }
    }
    return g_orig_loc_resolve(parser_u, slice_u, a3, a4);
}

uint64_t __fastcall DetourRecalcEstate(uint64_t country, uint64_t a2, uint64_t a3, uint64_t a4) {
    uintptr_t ret_rva = eu4_xray::IsDeepXRayEnabled()
                        ? (reinterpret_cast<uintptr_t>(_ReturnAddress()) - g_eu4_base) : 0;
    if (g_cfg.estate_batch && !g_cfg.verify_mode && country != 0 && t_estate_batch_depth > 0 && !t_flushing_estates) {
        for (uint32_t i = 0; i < t_dirty_estate_cnt; ++i) {
            if (t_dirty_estates[i] == country) {
                ++g_estate_coalesced;
                if (g_bench.days == 0) ++g_estate_startup_coalesced;
                if (ret_rva) eu4_xray::RecordRecalcEstateRet(ret_rva, true);
                return 0;
            }
        }
        if (ret_rva) eu4_xray::RecordRecalcEstateRet(ret_rva, false);
        if (t_dirty_estate_cnt < kMaxDirtyEstates) {
            t_dirty_estates[t_dirty_estate_cnt++] = country;
            return 0;
        }
        FlushDirtyEstatesInternal("batch_full", 0);
        t_dirty_estates[t_dirty_estate_cnt++] = country;
        return 0;
    }
    if (ret_rva) eu4_xray::RecordRecalcEstateRet(ret_rva, false);
    ++g_estate_executed;
    return g_orig_recalc_estate(country, a2, a3, a4);
}

uint64_t __fastcall DetourCountryReset(uint64_t country, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (t_dirty_estate_cnt > 0) {
        for (uint32_t i = 0; i < t_dirty_estate_cnt; ++i) {
            if (t_dirty_estates[i] == country) {
                t_dirty_estates[i] = t_dirty_estates[--t_dirty_estate_cnt];
                break;
            }
        }
    }
    if (t_dirty_ctry_mod_cnt > 0) {
        for (uint32_t i = 0; i < t_dirty_ctry_mod_cnt; ++i) {
            if (t_dirty_ctry_mods[i].country == country) {
                t_dirty_ctry_mods[i] = t_dirty_ctry_mods[--t_dirty_ctry_mod_cnt];
                break;
            }
        }
    }
    uint64_t r = g_orig_country_reset(country, a2, a3, a4);
    if (country) {
        FlatTable* tbl = LookupTableForCVariables(reinterpret_cast<void*>(country + eu4::OFF_Country_Variables));
        if (tbl) InvalidateTable(tbl);
    }
    return r;
}

uint64_t __fastcall DetourMapClear(uint64_t map_ptr, uint64_t a2, uint64_t a3, uint64_t a4) {
    uint64_t r = g_orig_map_clear(map_ptr, a2, a3, a4);
    if (map_ptr > 0x10) {
        FlatTable* tbl = LookupTableForCVariables(reinterpret_cast<void*>(map_ptr - 0x10));
        if (tbl) InvalidateTable(tbl);
    }
    return r;
}

uint64_t __fastcall DetourNativeMutGlobal(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, Fn4 orig) {
    FlushAllDirtyTables();
    InvalidateAllCountryTables();
    ++t_bypass_flat_vars;
    uint64_t r = orig(a1, a2, a3, a4);
    --t_bypass_flat_vars;
    InvalidateAllCountryTables();
    return r;
}

uint64_t __fastcall DetourMut1(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    return DetourNativeMutGlobal(a1, a2, a3, a4, g_orig_mut1);
}
uint64_t __fastcall DetourMut2(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    return DetourNativeMutGlobal(a1, a2, a3, a4, g_orig_mut2);
}
uint64_t __fastcall DetourMut3(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    return DetourNativeMutGlobal(a1, a2, a3, a4, g_orig_mut3);
}
uint64_t __fastcall DetourMut4(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    FlushAllDirtyTables();
    return g_orig_mut4(a1, a2, a3, a4);
}
uint64_t __fastcall DetourChangeTags(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    return DetourNativeMutGlobal(a1, a2, a3, a4, g_orig_change_tags);
}

bool SafeReadDate(uintptr_t gs, eu4::DecodedDate& out) {
    __try {
        if (!gs) return false;
        int32_t raw = *reinterpret_cast<const int32_t*>(gs + eu4::OFF_GameState_Date);
        out = eu4::DecodeEu4Date(raw);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void SafeCopyCallerLabel(uintptr_t src_ptr, char* out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    out[0] = '\0';
    if (src_ptr < 0x10000) {
        sprintf_s(out, out_sz, "<null/0x%llX>", static_cast<unsigned long long>(src_ptr));
        return;
    }
    __try {
        const char* s = reinterpret_cast<const char*>(src_ptr);
        size_t n = 0;
        while (n < 120 && s[n] >= 32 && s[n] < 127) ++n;
        if (n >= 4 && s[n] == '\0') {
            const char* base = s;
            for (size_t i = 0; i < n; ++i) {
                if (s[i] == '\\' || s[i] == '/') base = s + i + 1;
            }
            strncpy_s(out, out_sz, base, _TRUNCATE);
            return;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    sprintf_s(out, out_sz, "0x%llX", static_cast<unsigned long long>(src_ptr));
}

void WriteAccelSummary() {
    auto ps_chk = eu4_parser::GetParserStats();
    if (!g_cfg.summary_path[0] || (g_bench.days == 0 && ps_chk.lexer_calls == 0)) return;
    FILE* f = nullptr;
    if (fopen_s(&f, g_cfg.summary_path, "wb") != 0 || !f) return;

    auto hs = perf_hook::GetHookStats();
    fprintf(f, "================================================================================\n");
    fprintf(f, "  EU4 1.37.5.0 v2.0.0-dev (%s) Benchmark Summary\n",
            g_cfg.verify_mode ? "DUAL-TRACK VERIFY" : "UNIVERSAL NATIVE ALGO + MIMALLOC + MOD-BATCH + O(K) BITSET + TIERED JIT");
    fprintf(f, "================================================================================\n");
    fprintf(f, "Total Days          : %llu\n", static_cast<unsigned long long>(g_bench.days));
    fprintf(f, "Total DailyUpdate   : %.2f ms (avg %.2f ms/day)\n",
            g_bench.total_ms, g_bench.days ? (g_bench.total_ms / static_cast<double>(g_bench.days)) : 0.0);
    if (g_bench.jan1_n)
        fprintf(f, "  Jan 1 (%llu days)  : total %.2f ms (avg %.2f ms/day)\n",
                static_cast<unsigned long long>(g_bench.jan1_n), g_bench.jan1_ms, g_bench.jan1_ms / g_bench.jan1_n);
    if (g_bench.jan2_n)
        fprintf(f, "  Jan 2 (%llu days)  : total %.2f ms (avg %.2f ms/day)\n",
                static_cast<unsigned long long>(g_bench.jan2_n), g_bench.jan2_ms, g_bench.jan2_ms / g_bench.jan2_n);
    if (g_bench.feb1_n)
        fprintf(f, "  Feb 1 (%llu days)  : total %.2f ms (avg %.2f ms/day)\n",
                static_cast<unsigned long long>(g_bench.feb1_n), g_bench.feb1_ms, g_bench.feb1_ms / g_bench.feb1_n);
    if (g_bench.month1_n)
        fprintf(f, "  Other 1st (%llu)   : total %.2f ms (avg %.2f ms/day)\n",
                static_cast<unsigned long long>(g_bench.month1_n), g_bench.month1_ms, g_bench.month1_ms / g_bench.month1_n);
    if (g_bench.other_n)
        fprintf(f, "  Normal (%llu days) : total %.2f ms (avg %.2f ms/day)\n",
                static_cast<unsigned long long>(g_bench.other_n), g_bench.other_ms, g_bench.other_ms / g_bench.other_n);

    double ds_ms = static_cast<double>(g_xray_daily_sub_qpc.load()) * g_qpc_to_ms;
    double ms_ms = static_cast<double>(g_xray_monthly_sub_qpc.load()) * g_qpc_to_ms;
    double cm_ms = static_cast<double>(g_xray_calc_mod_qpc.load()) * g_qpc_to_ms;
    double cm_st_ms = static_cast<double>(g_xray_calc_mod_startup_qpc.load()) * g_qpc_to_ms;
    double tot_nz = (g_bench.total_ms > 0.0) ? g_bench.total_ms : 1.0;
    fprintf(f, "\nRemaining Hotspot X-Ray:\n");
    fprintf(f, "  DailySub             : %8.2f ms (%5.1f%% of DailyUpdate)\n", ds_ms, 100.0 * ds_ms / tot_nz);
    fprintf(f, "  MonthlySub           : %8.2f ms (%5.1f%% of DailyUpdate)\n", ms_ms, 100.0 * ms_ms / tot_nz);
    fprintf(f, "  CountryCalcMod       : %8.2f ms (%5.1f%% | total=%llu | startup=%llu calls, %.2f ms)\n",
            cm_ms, 100.0 * cm_ms / tot_nz,
            static_cast<unsigned long long>(g_xray_calc_mod_calls.load()),
            static_cast<unsigned long long>(g_xray_calc_mod_startup_calls.load()), cm_st_ms);

    struct CallerSnap { uintptr_t src; uint8_t r8; uint64_t calls; int64_t qpc; uint64_t st_calls; int64_t st_qpc; };
    std::vector<CallerSnap> snaps;
    snaps.reserve(64);
    for (uint32_t i = 0; i < kMaxCalcModCallers; ++i) {
        uintptr_t k = g_calcmod_callers[i].key.load(std::memory_order_acquire);
        if (k > 1 && g_calcmod_callers[i].calls > 0) {
            snaps.push_back({g_calcmod_callers[i].src_ptr, g_calcmod_callers[i].flag_r8,
                             g_calcmod_callers[i].calls, g_calcmod_callers[i].qpc,
                             g_calcmod_callers[i].startup_calls, g_calcmod_callers[i].startup_qpc});
        }
    }
    for (size_t i = 0; i < snaps.size(); ++i) {
        for (size_t j = i + 1; j < snaps.size(); ++j) {
            if (snaps[j].qpc > snaps[i].qpc) std::swap(snaps[i], snaps[j]);
        }
    }
    if (!snaps.empty()) {
        fprintf(f, "  Top CountryCalcMod Callers:\n");
        size_t lim = (snaps.size() < 15) ? snaps.size() : 15;
        for (size_t i = 0; i < lim; ++i) {
            char lbl[64];
            SafeCopyCallerLabel(snaps[i].src, lbl, sizeof(lbl));
            fprintf(f, "    #%-2zu %-34s r8=%u : %7llu calls, %8.2f ms (startup: %6llu, %7.2f ms)\n",
                    i + 1, lbl, static_cast<unsigned>(snaps[i].r8),
                    static_cast<unsigned long long>(snaps[i].calls),
                    static_cast<double>(snaps[i].qpc) * g_qpc_to_ms,
                    static_cast<unsigned long long>(snaps[i].st_calls),
                    static_cast<double>(snaps[i].st_qpc) * g_qpc_to_ms);
        }
    }

    fprintf(f, "\nLayer 0 (Imperceptible Hook Engine):\n");
    fprintf(f, "  Pure VTable Hooks    : %zu (0 .text bytes modified!)\n", hs.vtable_hooks);
    fprintf(f, "  5-Byte Near Inline   : %zu (fallback 14B: %zu, total .text patched: %zu bytes)\n",
            hs.inline_near5_hooks, hs.inline_abs14_hooks, hs.total_text_bytes_patched);

    fprintf(f, "\nLayer 1 (Universal Clausewitz v1.0) Stats:\n");
    fprintf(f, "  Interned Var Names   : %u\n", g_next_var_id.load() - 1);
    fprintf(f, "  Native Imports       : %llu\n", static_cast<unsigned long long>(g_import_count.load()));
    fprintf(f, "  Fast SaveLoad Vars   : read=%llu | write=%llu (calls=%llu, flush_avoid=%llu, %.1fms)\n",
            static_cast<unsigned long long>(g_fast_readmember_cnt),
            static_cast<unsigned long long>(g_fast_savewrite_vars),
            static_cast<unsigned long long>(g_fast_savewrite_calls),
            static_cast<unsigned long long>(g_fast_savewrite_flushes_avoided),
            static_cast<double>(g_fast_savewrite_qpc) * g_qpc_to_ms);
    fprintf(f, "  Dirty Flushes        : %llu (UI LocVar 1-var syncs=%llu | fast div0=%llu, round=%llu, mod=%llu)\n",
            static_cast<unsigned long long>(g_flush_count.load()),
            static_cast<unsigned long long>(g_loc_var_syncs),
            static_cast<unsigned long long>(g_div0_fast_cnt),
            static_cast<unsigned long long>(g_round_fast_cnt),
            static_cast<unsigned long long>(g_mod_fast_cnt));
    fprintf(f, "  Estate Recalc Batch  : coalesced=%llu (startup=%llu), executed=%llu\n",
            static_cast<unsigned long long>(g_estate_coalesced),
            static_cast<unsigned long long>(g_estate_startup_coalesced),
            static_cast<unsigned long long>(g_estate_executed));
    fprintf(f, "  ProvMod / CtryMod    : prov_noop=%llu prov_coal=%llu prov_flush=%llu | ctry_coal=%llu ctry_flush=%llu\n",
            static_cast<unsigned long long>(g_prov_mod_noop_skips),
            static_cast<unsigned long long>(g_prov_mod_coalesced),
            static_cast<unsigned long long>(g_prov_mod_flushed),
            static_cast<unsigned long long>(g_ctry_mod_coalesced),
            static_cast<unsigned long long>(g_ctry_mod_flushed));
    fprintf(f, "  WhileJIT / ModTrigs  : while_calls=%llu (iters=%llu) | fast_prov_mod=%llu fast_ctry_mod=%llu\n",
            static_cast<unsigned long long>(g_while_fast_calls),
            static_cast<unsigned long long>(g_while_fast_iters),
            static_cast<unsigned long long>(g_fast_has_prov_mod.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_fast_has_ctry_mod.load(std::memory_order_relaxed)));
    auto ss = eu4_slab::GetSlabStats();
    if (ss.active) {
        fprintf(f, "  mimalloc v2.1.9 Alloc: zero-lock active (cross_dll=%llu, shielded=%llu, pass=%llu) commit=%llu MB (peak %llu MB)\n",
                static_cast<unsigned long long>(ss.cross_dll_frees),
                static_cast<unsigned long long>(ss.shielded_dlls),
                static_cast<unsigned long long>(ss.passthrough_allocs),
                static_cast<unsigned long long>(ss.current_commit_mb),
                static_cast<unsigned long long>(ss.peak_commit_mb));
    }
    fprintf(f, "  Fast Stack LocalVars : %llu | Zero-Flush Overlay hits=%llu misses=%llu (fallbacks: %llu)\n",
            static_cast<unsigned long long>(g_fast_localvar_exec),
            static_cast<unsigned long long>(g_overlay_localvar_hits),
            static_cast<unsigned long long>(g_overlay_localvar_misses),
            static_cast<unsigned long long>(g_fallback_localvar));
    fprintf(f, "  IR Blocks Compiled   : %llu (if-branches: %llu, AND/OR/NOT flattened: %llu, ops exec: %llu, Tier0 VM: %llu)\n",
            static_cast<unsigned long long>(g_bytecode_blocks_compiled.load()),
            static_cast<unsigned long long>(g_if_branches_compiled.load()),
            static_cast<unsigned long long>(g_logic_flattened_ops.load()),
            static_cast<unsigned long long>(g_bytecode_ops_executed),
            static_cast<unsigned long long>(g_vm_tier0_calls));
    fprintf(f, "  Tiered x64 Effect JIT: %llu fns (%llu bytes total JIT, calls: %llu)\n",
            static_cast<unsigned long long>(eu4_jit::GetJitCompiledCount()),
            static_cast<unsigned long long>(eu4_jit::GetJitBytesEmitted()),
            static_cast<unsigned long long>(g_jit_exec_calls));
    fprintf(f, "  Tiered x64 Trig JIT  : %llu fns (compiled trigs: %llu, evals: %llu, jit calls: %llu)\n",
            static_cast<unsigned long long>(eu4_jit::GetJitTrigCompiledCount()),
            static_cast<unsigned long long>(g_trigs_compiled.load()),
            static_cast<unsigned long long>(g_trigs_fused_executed.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_trig_jit_calls.load(std::memory_order_relaxed)));
    fprintf(f, "  Event/Trig Accel     : events=%llu (dlc/const_skips=%llu, kswi_t0_skips=%llu) | fast_if_false=%llu | fast_nat_trigs=%llu (wrap_flat=%llu, dlc_fold=%llu, scope_sw=%llu)\n",
            static_cast<unsigned long long>(g_fast_event_can_trig.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_fast_event_dlc_skips.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_kswi_tier0_skips.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_fast_if_early_false),
            static_cast<unsigned long long>(g_fast_native_trig_hits.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_and_wrap_flattened.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_has_dlc_folded.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_scope_switch_fast.load(std::memory_order_relaxed)));
    fprintf(f, "  SSE2 SIMD Flag Checks: %llu (O(1) L1 Bitset hits: %llu)\n",
            static_cast<unsigned long long>(g_simd_flag_checks.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_bitset_flag_hits.load(std::memory_order_relaxed)));
    {
        auto rks = eu4_rk::GetRkStats();
        if (rks.rk_active || rks.truce_active || rks.rel_noop_active || rks.n3_loop2_active || rks.n4_cm_clear_active || rks.n5_loop1_active || rks.estate_71e000_active || rks.ai_pv_active) {
            fprintf(f, "  Native Algo          : RK=%d(%s,outer=%d) Truce=%d RelNoop=%d N3Loop2=%d N4CmClr=%d N5Loop1=%d Est71E=%d AiPV=%d | rk_calls=%llu (fast=%llu, out=%llu, fbk=%llu) rk_tot=%.1fms (prep=%.1fms) relig_rb=%llu | map=%u (%u land), %u rev_edges\n",
                    rks.rk_active ? 1 : 0, rks.verify_mode ? "VERIFY" : "ACCEL",
                    rks.rk_outer_active ? 1 : 0,
                    rks.truce_active ? 1 : 0,
                    rks.rel_noop_active ? 1 : 0,
                    rks.n3_loop2_active ? 1 : 0,
                    rks.n4_cm_clear_active ? 1 : 0,
                    rks.n5_loop1_active ? 1 : 0,
                    rks.estate_71e000_active ? 1 : 0,
                    rks.ai_pv_active ? 1 : 0,
                    static_cast<unsigned long long>(rks.rk_calls),
                    static_cast<unsigned long long>(rks.rk_fast_prepared),
                    static_cast<unsigned long long>(rks.rk_outer_prepared),
                    static_cast<unsigned long long>(rks.rk_fallbacks),
                    rks.rk_total_ms, rks.rk_prep_ms,
                    static_cast<unsigned long long>(rks.relig_rebuilds),
                    rks.static_provs, rks.static_valid_land, rks.static_rev_edges);
            if (rks.n5_loop1_active) {
                fprintf(f, "  RelLoop1 N5          : calls=%llu | skip_dead=%llu skip_undisc=%llu exec=%llu | tot=%.1fms\n",
                        static_cast<unsigned long long>(rks.n5_calls),
                        static_cast<unsigned long long>(rks.n5_skip_dead),
                        static_cast<unsigned long long>(rks.n5_skip_undisc),
                        static_cast<unsigned long long>(rks.n5_exec),
                        rks.n5_total_ms);
            }
            if (rks.ai_pv_active) {
                fprintf(f, "  AI CalcProvVal       : calls=%llu (ctry_skip=%llu, harm=%llu) tot=%.1fms | provs=%llu -> land=%llu -> disc=%llu -> nonzero=%llu\n",
                        static_cast<unsigned long long>(rks.pv_calls),
                        static_cast<unsigned long long>(rks.pv_early_ctry_skips),
                        static_cast<unsigned long long>(rks.pv_harm_calls),
                        rks.pv_total_ms,
                        static_cast<unsigned long long>(rks.pv_total_provs),
                        static_cast<unsigned long long>(rks.pv_after_static),
                        static_cast<unsigned long long>(rks.pv_after_disc),
                        static_cast<unsigned long long>(rks.pv_nonzero));
            }
        }
        auto ps = eu4_parser::GetParserStats();
        if (rks.verify_mode || g_cfg.verify_rk) {
            fprintf(f, "  ShadowVerify         : rk_pairs=%llu (MISMATCHES=%llu) | n3_rels=%llu (MISMATCHES=%llu) | n4_cm=%llu (MISMATCHES=%llu) | n5_rels=%llu (MISMATCHES=%llu) | ai_pv=%llu (MISMATCHES=%llu) | trigs=%llu (MISMATCHES=%llu) | lex_tok=%llu (MISMATCHES=%llu) | fix_pt=%llu (MISMATCHES=%llu) | vfs_stat=%llu (MISMATCHES=%llu) | meta=%llu (MISMATCHES=%llu)\n",
                    static_cast<unsigned long long>(rks.verified_pairs),
                    static_cast<unsigned long long>(rks.verify_mismatches),
                    static_cast<unsigned long long>(rks.n3_verified),
                    static_cast<unsigned long long>(rks.n3_mismatches),
                    static_cast<unsigned long long>(rks.n4_verified),
                    static_cast<unsigned long long>(rks.n4_mismatches),
                    static_cast<unsigned long long>(rks.n5_verified),
                    static_cast<unsigned long long>(rks.n5_mismatches),
                    static_cast<unsigned long long>(rks.pv_verified),
                    static_cast<unsigned long long>(rks.pv_mismatches),
                    static_cast<unsigned long long>(g_trig_verified.load(std::memory_order_relaxed)),
                    static_cast<unsigned long long>(g_trig_mismatches.load(std::memory_order_relaxed)),
                    static_cast<unsigned long long>(ps.tok_verified),
                    static_cast<unsigned long long>(ps.tok_mismatches),
                    static_cast<unsigned long long>(ps.fixed_verified),
                    static_cast<unsigned long long>(ps.fixed_mismatches),
                    static_cast<unsigned long long>(ps.vfs_verified),
                    static_cast<unsigned long long>(ps.vfs_mismatches),
                    static_cast<unsigned long long>(ps.meta_verified),
                    static_cast<unsigned long long>(ps.meta_mismatches));
        }
        if (ps.lexer_active || ps.fixed_active || ps.vfs_active || ps.meta_active) {
            fprintf(f, "  Fast Parser / VFS    : Lexer=%d(%s) FixedPt=%d VfsStat=%d(dirs=%u) Meta=%d | tok_map=%u | lex=%llu(fast=%llu) | fixed=%llu(fast=%llu) | vfs=%llu(fast=%llu,neg=%llu) | meta=%llu(fast=%llu)\n",
                    ps.lexer_active ? 1 : 0, ps.verify_mode ? "VERIFY" : "ACCEL",
                    ps.fixed_active ? 1 : 0, ps.vfs_active ? 1 : 0, ps.vfs_dirs_cached,
                    ps.meta_active ? 1 : 0, ps.tok_map_entries,
                    static_cast<unsigned long long>(ps.lexer_calls),
                    static_cast<unsigned long long>(ps.lexer_fast_hits),
                    static_cast<unsigned long long>(ps.fixed_calls),
                    static_cast<unsigned long long>(ps.fixed_fast_hits),
                    static_cast<unsigned long long>(ps.vfs_calls),
                    static_cast<unsigned long long>(ps.vfs_fast_hits),
                    static_cast<unsigned long long>(ps.vfs_neg_hits),
                    static_cast<unsigned long long>(ps.meta_calls),
                    static_cast<unsigned long long>(ps.meta_fast_hits));
        }
    }
    if (g_cfg.verify_mode) {
        fprintf(f, "  Verified Ops         : %llu\n", static_cast<unsigned long long>(g_verify_ops.load()));
        fprintf(f, "  MISMATCHES           : %llu\n", static_cast<unsigned long long>(g_verify_mismatches.load()));
    }
    fclose(f);
}

bool SafeReadDateNext(uintptr_t gs, eu4::DecodedDate& out) {
    __try {
        if (!gs) return false;
        int32_t raw = *reinterpret_cast<const int32_t*>(gs + eu4::OFF_GameState_Date);
        out = eu4::DecodeEu4Date(raw + 24);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uint64_t __fastcall DetourDailyUpdateBench(uint64_t gs, uint64_t a2, uint64_t a3, uint64_t a4) {
    static bool s_startup_done_notified = false;
    if (!s_startup_done_notified) {
        s_startup_done_notified = true;
        eu4_log::StartBackgroundDrainThread();
        eu4_ostune::SteerSimThreadToPerfCores();
        eu4_parser::OnStartupPhaseDone();
    }
    if (HasAnyDirtyBatch()) FlushDirtyEstatesInternal("daily_pre", 0);
    eu4::DecodedDate dt_pred{0, 0, 0};
    eu4_xray::SimPhase ph = eu4_xray::PHASE_NORMAL;
    if (SafeReadDateNext(gs, dt_pred)) {
        if (dt_pred.month == 1 && dt_pred.day == 2) ph = eu4_xray::PHASE_JAN2;
        else if (dt_pred.month == 2 && dt_pred.day == 1) ph = eu4_xray::PHASE_FEB1;
        else if (dt_pred.day == 1) ph = eu4_xray::PHASE_MONTH1;
        else if (dt_pred.day == 2) ph = eu4_xray::PHASE_MONTH2;
        else ph = eu4_xray::PHASE_NORMAL;
    }
    LARGE_INTEGER q0{}, q1{};
    QueryPerformanceCounter(&q0);
    uint64_t tsc0 = __rdtsc();
    eu4_xray::OnDailyUpdateBegin(ph, q0.QuadPart, tsc0);
    uint64_t ret = g_orig_daily_update(gs, a2, a3, a4);
    if (HasAnyDirtyBatch()) FlushDirtyEstatesInternal("daily_post", 0);
    uint64_t tsc1 = __rdtsc();
    QueryPerformanceCounter(&q1);
    eu4_xray::OnDailyUpdateEnd(ph, q1.QuadPart - q0.QuadPart, tsc1 - tsc0);

    double ms = static_cast<double>(q1.QuadPart - q0.QuadPart) * g_qpc_to_ms;
    eu4::DecodedDate dt{0, 0, 0};
    SafeReadDate(gs, dt);

    g_bench.days++;
    g_bench.total_ms += ms;
    if (dt.month == 1 && dt.day == 1) { g_bench.jan1_ms += ms; g_bench.jan1_n++; }
    else if (dt.month == 1 && dt.day == 2) { g_bench.jan2_ms += ms; g_bench.jan2_n++; }
    else if (dt.month == 2 && dt.day == 1) { g_bench.feb1_ms += ms; g_bench.feb1_n++; }
    else if (dt.day == 1) { g_bench.month1_ms += ms; g_bench.month1_n++; }
    else { g_bench.other_ms += ms; g_bench.other_n++; }

    bool force = (dt.day == 1) || (dt.month == 1 && dt.day <= 5) || (dt.month == 2 && dt.day <= 3);
    if (g_cfg.log_bench && (force || ms >= g_cfg.log_min_day_ms)) {
        if (!g_csv_hdr) {
            g_csv_hdr = true;
            LogLine(g_cfg.csv_path, "Date,DayTotalMs,InternedVars,JitCalls,BytecodeOps,FusedTrigs,SimdFlags,FastLocalVars,FastReadVars");
        }
        char line[320];
        sprintf_s(line, "%04d-%02d-%02d,%.2f,%u,%llu,%llu,%llu,%llu,%llu,%llu",
                  dt.year, dt.month, dt.day, ms,
                  g_next_var_id.load(std::memory_order_relaxed) - 1,
                  static_cast<unsigned long long>(g_jit_exec_calls),
                  static_cast<unsigned long long>(g_bytecode_ops_executed),
                  static_cast<unsigned long long>(g_trigs_fused_executed.load(std::memory_order_relaxed)),
                  static_cast<unsigned long long>(g_simd_flag_checks.load(std::memory_order_relaxed)),
                  static_cast<unsigned long long>(g_fast_localvar_exec),
                  static_cast<unsigned long long>(g_fast_readmember_cnt));
        LogLine(g_cfg.csv_path, line);
    }

    if (dt.day == 1 || (g_bench.days % 30) == 0) {
        WriteAccelSummary();
        eu4_xray::WriteDeepXRayReport();
        mt_custom::FlushMtCustomStats();
    }
    return ret;
}

template <typename FnPtr>
bool InstallVTableTyped(const eu4::VTableHookSpec& spec, void* detour, FnPtr* out_orig) {
    bool ok = perf_hook::InstallVTableHook(spec.name,
                                           g_eu4_base + spec.slot_rva,
                                           g_eu4_base + spec.fn_rva,
                                           detour,
                                           reinterpret_cast<void**>(out_orig));
    char buf[160];
    sprintf_s(buf, "  [VTable 0B .text] %-16s @ slot +0x%07llX : %s",
              spec.name, static_cast<unsigned long long>(spec.slot_rva), ok ? "OK" : "MISMATCH");
    LogLine(g_cfg.log_path, buf);
    return ok;
}

template <typename FnPtr>
bool InstallNear5Typed(const eu4::HookSpec& spec, void* detour, FnPtr* out_orig) {
    bool ok = perf_hook::InstallHookNear5(spec.name,
                                          g_eu4_base + spec.rva,
                                          spec.prologue, spec.len, spec.near_len,
                                          detour,
                                          reinterpret_cast<void**>(out_orig));
    char buf[160];
    sprintf_s(buf, "  [Near%zuB .text]   %-16s @ fn   +0x%07llX : %s",
              spec.near_len, spec.name, static_cast<unsigned long long>(spec.rva), ok ? "OK" : "MISMATCH");
    LogLine(g_cfg.log_path, buf);
    return ok;
}

}

uintptr_t GetEu4Base() { return g_eu4_base; }
int32_t GetLocalVarDepthFast() { return FastGetLocalVarDepth(); }
uint16_t InternAstStr(const eu4::MsvcString* ast_str) { return InternAstString(ast_str); }
FlatTable* GetProvTable(int32_t pid, void*& out_cv) { return ResolveProvTable(pid, out_cv); }
FlatTable* GetCountryTable(int16_t cid, void*& out_cv) { return ResolveCountryTable(cid, out_cv); }
int32_t ReadFlatVar(FlatTable* tbl, void* cv, uint16_t var_id) { return FlatGet(tbl, cv, var_id); }
void WriteFlatVar(FlatTable* tbl, void* cv, uint16_t var_id, int32_t val) { FlatSet(tbl, cv, var_id, val); }
void FlushFlatTable(FlatTable* tbl, void* cv) { FlushTableToNative(tbl, cv); }
bool HasProvinceFlagFast(int32_t pid, uint16_t flag_id) {
    HOT_INC(g_simd_flag_checks);
    if (eu4_xray::IsDeepXRayEnabled()) eu4_xray::RecordFeb1Flag(eu4_xray::FSRC_MT_LOOP, flag_id);
    return CheckProvFlagSimd(pid, flag_id);
}
bool HasCountryFlagFast(int16_t cid, uint16_t flag_id) {
    HOT_INC(g_simd_flag_checks);
    return CheckCountryFlagSimd(cid, flag_id);
}
bool IsVerifyMode() { return g_cfg.verify_mode; }
void AppendAccelLog(const char* line) { LogLine(g_cfg.log_path, line); }

void ExecuteCompoundFast(void* compound_eff, void* scope, uint64_t arg3) {
    if (g_cfg.bytecode_effects && !g_cfg.verify_mode && FastGetLocalVarDepth() == 0) {
        CompiledBlock* blk = GetOrCompileBlock(compound_eff, false);
        if (blk && RunCompiledBlock(blk, scope, arg3)) return;
    }
    auto* ce = reinterpret_cast<const uint8_t*>(compound_eff);
    auto* beg = *reinterpret_cast<void* const* const*>(ce + 0x10);
    auto* end = *reinterpret_cast<void* const* const*>(ce + 0x18);
    for (auto* p = beg; p < end; ++p) {
        void* ch = *p;
        if (!ch) continue;
        if (HasAnyDirtyBatch() && !IsEstateBatchSafeEffect(ch)) {
            auto* vtbl = *reinterpret_cast<void* const* const*>(ch);
            FlushDirtyEstatesInternal("compound_fast_fb", reinterpret_cast<uintptr_t>(vtbl) - g_eu4_base);
        }
        auto* vtbl = *reinterpret_cast<void* const* const*>(ch);
        auto fn = reinterpret_cast<FnEffExec>(vtbl[0x78 / 8]);
        fn(ch, scope, arg3, 0);
    }
}

bool EnterBatchScope() {
    if (!g_cfg.verify_mode && !t_flushing_estates) {
        ++t_estate_batch_depth;
        return true;
    }
    return false;
}

void LeaveBatchScope(bool active) {
    if (active && t_estate_batch_depth > 0) {
        if (--t_estate_batch_depth == 0 && HasAnyDirtyBatch()) {
            FlushDirtyEstatesInternal("loop_batch_exit", 0);
        }
    }
}

void FlushPendingBatchesIfAny() {
    if (HasAnyDirtyBatch()) {
        FlushDirtyEstatesInternal("mt_loop_barrier", 0);
    }
}

bool InitVarAccel(uintptr_t eu4_base, const AccelConfig& cfg_in) {
    g_eu4_base = eu4_base;
    g_cfg = cfg_in;
    // Only FlatTable-dependent features require fast_variables hooks; read-only triggers/events/flags/JIT work standalone!
    if (!g_cfg.fast_variables && !g_cfg.verify_mode) {
        g_cfg.fast_save_load      = false;
        g_cfg.bytecode_effects    = false;
        g_cfg.fast_localvar       = false;
        g_cfg.fast_while_loop     = false;
    }
    const AccelConfig& cfg = g_cfg;

    perf_hook::InitNearPool(eu4_base);

    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    g_qpc_to_ms = 1000.0 / static_cast<double>(freq.QuadPart);

    g_vtbl_set       = eu4_base + eu4::RVA_Vtbl_SetVarEff;
    g_vtbl_chg       = eu4_base + eu4::RVA_Vtbl_ChangeVarEff;
    g_vtbl_sub       = eu4_base + eu4::RVA_Vtbl_SubVarEff;
    g_vtbl_mul       = eu4_base + eu4::RVA_Vtbl_MulVarEff;
    g_vtbl_div       = eu4_base + eu4::RVA_Vtbl_DivVarEff;
    g_vtbl_if        = eu4_base + eu4::RVA_Vtbl_IfEff;
    g_vtbl_chk       = eu4_base + eu4::RVA_Vtbl_CheckVarTrig;
    g_vtbl_iseq      = eu4_base + eu4::RVA_Vtbl_IsEqVarTrig;
    g_vtbl_prov_flag = eu4_base + eu4::RVA_Vtbl_HasProvFlag;
    g_vtbl_ctry_flag = eu4_base + eu4::RVA_Vtbl_HasCountryFlag;
    g_vtbl_or        = eu4_base + eu4::RVA_Vtbl_OrTrig;
    g_vtbl_not       = eu4_base + eu4::RVA_Vtbl_NotTrig;
    g_vtbl_estate1   = eu4_base + eu4::RVA_Vtbl_EstateEff1;
    g_vtbl_estate2   = eu4_base + eu4::RVA_Vtbl_EstateEff2;
    g_vtbl_custom_tooltip = eu4_base + eu4::RVA_Vtbl_CustomTooltip;
    g_vtbl_add_prov_mod   = eu4_base + eu4::RVA_Vtbl_AddProvModEff;
    g_vtbl_rem_prov_mod   = eu4_base + eu4::RVA_Vtbl_RemProvModEff;
    g_vtbl_add_ctry_mod   = eu4_base + eu4::RVA_Vtbl_AddCtryModEff;
    g_vtbl_rem_ctry_mod   = eu4_base + eu4::RVA_Vtbl_RemCtryModEff;
    g_vtbl_has_prov_mod   = eu4_base + eu4::RVA_Vtbl_HasProvModTrig;
    g_vtbl_has_ctry_mod   = eu4_base + eu4::RVA_Vtbl_HasCtryModTrig;
    g_vtbl_and_bool_wrap  = eu4_base + eu4::RVA_Vtbl_AndBoolWrap;
    g_vtbl_scope_switch   = eu4_base + eu4::RVA_Vtbl_ScopeSwitchTrig;
    g_vtbl_has_dlc        = eu4_base + eu4::RVA_Vtbl_HasDlcTrig;
    g_vtbl_trig_gov_ref   = eu4_base + eu4::RVA_Vtbl_TrigGovReform;
    g_vtbl_trig_gov_attr  = eu4_base + eu4::RVA_Vtbl_TrigGovAttr;
    g_vtbl_trig_gov_flag  = eu4_base + eu4::RVA_Vtbl_TrigGovFlag;
    g_vtbl_trig_overlord  = eu4_base + eu4::RVA_Vtbl_TrigOverlordB;
    g_vtbl_trig_ctry_int  = eu4_base + eu4::RVA_Vtbl_TrigCtryInt;
    g_vtbl_trig_prov_ptr  = eu4_base + eu4::RVA_Vtbl_TrigProvPtr;
    g_vtbl_trig_is_year   = eu4_base + eu4::RVA_Vtbl_TrigIsYear;
    g_vtbl_trig_ai        = eu4_base + eu4::RVA_Vtbl_TrigAi;
    g_vtbl_trig_is_at_war = eu4_base + eu4::RVA_Vtbl_TrigIsAtWar;
    g_vtbl_trig_is_subj   = eu4_base + eu4::RVA_Vtbl_TrigIsSubject;
    g_vtbl_has_glob_flag  = eu4_base + eu4::RVA_Vtbl_HasGlobalFlag;
    g_fn_and_eval    = eu4_base + eu4::RVA_Fn_AndTrigEval;

    g_fn_eff_src_prov     = reinterpret_cast<FnGetSrcProv>(eu4_base + eu4::RVA_EffGetSrcProvId);
    g_fn_eff_src_country  = reinterpret_cast<FnGetSrcCountry>(eu4_base + eu4::RVA_EffGetSrcCountry);
    g_fn_trig_src_prov    = reinterpret_cast<FnGetSrcProv>(eu4_base + eu4::RVA_TrigGetSrcProvId);
    g_fn_trig_src_country = reinterpret_cast<FnGetSrcCountry>(eu4_base + eu4::RVA_TrigGetSrcCountry);
    g_fn_read_fixed       = reinterpret_cast<FnReadFixed>(eu4_base + eu4::RVA_ReadFixedPoint);
    g_fn_read_error       = reinterpret_cast<FnReadError>(eu4_base + eu4::RVA_ReadError);
    g_fn_prov_add_mod     = reinterpret_cast<FnProvAddTempMod>(eu4_base + eu4::RVA_ProvAddTempMod);
    g_fn_prov_rem_mod     = reinterpret_cast<FnProvRemTempMod>(eu4_base + eu4::RVA_ProvRemTempMod);
    g_fn_prov_calc_revolt = reinterpret_cast<FnProvCalcRevolt>(eu4_base + eu4::RVA_ProvCalcRevolt);
    g_fn_prov_calc_mod    = reinterpret_cast<FnProvCalcMod>(eu4_base + eu4::RVA_ProvCalcMod);
    g_fn_check_dlc        = reinterpret_cast<FnCheckDlcFlag>(eu4_base + eu4::RVA_CheckDlcFlag);
    g_fn_resolve_target_scope = reinterpret_cast<FnResolveTargetScope>(eu4_base + eu4::RVA_ResolveTargetScope);
    g_fn_cscope_dtor      = reinterpret_cast<FnScopeDtor>(eu4_base + eu4::RVA_CScope_Dtor);
    g_fn_get_country_gov  = reinterpret_cast<FnGetPtr1>(eu4_base + eu4::RVA_GetCountryGov);
    g_fn_gov_check_7ac920 = reinterpret_cast<FnBool1>(eu4_base + eu4::RVA_GovCheck7AC920);
    g_fn_get_overlord     = reinterpret_cast<FnGetPtr1>(eu4_base + eu4::RVA_GetOverlord);
    g_fn_gov_attr_7b1a80  = reinterpret_cast<FnBool2Ptr>(eu4_base + eu4::RVA_GovAttr7B1A80);
    g_fn_gov_ref_7a6020   = reinterpret_cast<FnBool2I32>(eu4_base + eu4::RVA_GovRef7A6020);
    g_fn_gov_ref_7a6650   = reinterpret_cast<FnBool2I32>(eu4_base + eu4::RVA_GovRef7A6650);
    g_fn_has_dlc_eval     = reinterpret_cast<FnTrigEval>(eu4_base + eu4::RVA_HasDlcEval);
    g_fn_orig_gov_ref     = reinterpret_cast<FnTrigEval>(eu4_base + 0xD135C0);
    g_fn_orig_gov_attr    = reinterpret_cast<FnTrigEval>(eu4_base + 0xD10C70);
    g_fn_orig_gov_flag    = reinterpret_cast<FnTrigEval>(eu4_base + 0xCB1FA0);
    g_fn_orig_overlord_b  = reinterpret_cast<FnTrigEval>(eu4_base + 0xC983B0);
    g_fn_orig_ctry_int    = reinterpret_cast<FnTrigEval>(eu4_base + 0xD17F70);
    g_fn_orig_prov_ptr    = reinterpret_cast<FnTrigEval>(eu4_base + 0xCD8E40);
    g_fn_get_date_year    = reinterpret_cast<FnGetDateYear>(eu4_base + eu4::RVA_GetDateYear);
    g_fn_orig_is_year     = reinterpret_cast<FnTrigEval>(eu4_base + 0xBBE5C0);
    g_fn_orig_ai          = reinterpret_cast<FnTrigEval>(eu4_base + 0xC96E00);
    g_fn_orig_is_at_war   = reinterpret_cast<FnTrigEval>(eu4_base + 0xBCA2D0);
    g_fn_orig_is_subj     = reinterpret_cast<FnTrigEval>(eu4_base + 0xC98CE0);
    g_fn_orig_has_glob_flag = reinterpret_cast<FnTrigEval>(eu4_base + 0xC4D500);

    if (cfg.fast_variables || cfg.bytecode_effects || cfg.fast_localvar || cfg.verify_mode) {
        g_prov_tables     = new FlatTable[kMaxProvinces]();
        g_country_tables  = new FlatTable[kMaxCountries]();
        g_ast_cache       = new AstSlot[kAstCacheSize]();
        g_country_ptr_map = new CountryPtrSlot[kCountryMapSize]();
        g_block_cache     = new BlockCacheSlot[kBlockCacheSize]();
        g_var_arith_cache = new VarArithSlot[kVarArithCacheSz]();
        g_intern_table    = new InternHashSlot[kInternHashSize]();
        g_id_to_str       = new InternedString[kMaxVarIds]();
        g_var_sort_rank   = new uint16_t[kMaxVarIds]();
    }
    if (cfg.bytecode_triggers || cfg.fast_event_triggers || cfg.bytecode_effects || cfg.verify_mode) {
        g_trig_cache      = new TrigCacheSlot[kTrigCacheSize]();
        g_event_cache     = new EventCacheSlot[kEventCacheSize]();
    }

    char hdr[440];
    sprintf_s(hdr, "=== eu4_perf_accel v2.0.0-dev Next-Gen Engine Accelerator (%s, vars=%d, rk=%d(v=%d), truce=%d, relnoop=%d, aipv=%d, parser=%d, mimalloc=%d, evt=%d, ir=%d, jit=%d) ===",
              cfg.verify_mode ? "VERIFY" : "ACCEL", cfg.fast_variables ? 1 : 0,
              cfg.fast_refresh_knowledge ? 1 : 0, cfg.verify_rk ? 1 : 0,
              cfg.fast_truce_check ? 1 : 0, cfg.fast_rel_noop ? 1 : 0, cfg.fast_ai_prov_val ? 1 : 0,
              cfg.fast_parser ? 1 : 0,
              cfg.fast_slab_alloc ? 1 : 0,
              cfg.fast_event_triggers ? 1 : 0,
              cfg.bytecode_effects ? 1 : 0, cfg.x64_jit ? 1 : 0);
    LogLine(g_cfg.log_path, hdr);

    const eu4::HookSpec* req_inline[] = {
        &eu4::kHookDailyUpdate, &eu4::kHookDailySub, &eu4::kHookMonthlySub, &eu4::kHookCountryCalcMod,
        &eu4::kHookRecalcEstate, &eu4::kHookCtryMod34D160, &eu4::kHookCtryMod34DEA0, &eu4::kHookCtryMod2E1670,
        &eu4::kHookGetFromScope, &eu4::kHookGetVariable, &eu4::kHookSetVariable, &eu4::kHookHasVariable,
        &eu4::kHookProvReset, &eu4::kHookCountryReset, &eu4::kHookMapClear,
        &eu4::kHookNativeMut1, &eu4::kHookNativeMut2, &eu4::kHookNativeMut3, &eu4::kHookNativeMut4,
        &eu4::kHookChangeTags,
        &eu4::kHookAndTrig, &eu4::kHookFlagsSet, &eu4::kHookFlagsClear, &eu4::kHookFlagsClearAll,
        &eu4::kHookEventCanTrigger
    };
    for (const auto* s : req_inline) {
        if (!perf_hook::CheckPrologue(eu4_base + s->rva, s->prologue, s->len)) {
            char err[160];
            sprintf_s(err, "[ABORT] Inline prologue mismatch on %s @ +0x%06llX — safe no-op!",
                      s->name, static_cast<unsigned long long>(s->rva));
            LogLine(g_cfg.log_path, err);
            return false;
        }
    }

    const eu4::VTableHookSpec* req_vtable[] = {
        &eu4::kVHookSetVarEff, &eu4::kVHookChangeVarEff, &eu4::kVHookSubVarEff,
        &eu4::kVHookMulVarEff, &eu4::kVHookDivVarEff,
        &eu4::kVHookRoundVarEff, &eu4::kVHookSqrtVarEff, &eu4::kVHookModVarEff,
        &eu4::kVHookCheckVarTrig, &eu4::kVHookIsEqVarTrig, &eu4::kVHookVarArithTrig,
        &eu4::kVHookWriteMembers, &eu4::kVHookReadMember,
        &eu4::kVHookProvWriteMem, &eu4::kVHookCountryWriteMem,
        &eu4::kVHookOrTrig, &eu4::kVHookNotTrig, &eu4::kVHookIfEff,
        &eu4::kVHookWhileEff, &eu4::kVHookAddProvModEff, &eu4::kVHookRemProvModEff,
        &eu4::kVHookAddCtryModEff, &eu4::kVHookRemCtryModEff,
        &eu4::kVHookHasProvModTrig, &eu4::kVHookHasCtryModTrig,
        &eu4::kVHookHasProvFlag, &eu4::kVHookHasCountryFlag, &eu4::kVHookFlagsReadMember,
        &eu4::kVHookLocResolve, &eu4::kVHookAndBoolWrap, &eu4::kVHookScopeSwitchTrig
    };
    for (const auto* v : req_vtable) {
        if (!perf_hook::CheckVTableSlot(eu4_base + v->slot_rva, eu4_base + v->fn_rva)) {
            char err[160];
            sprintf_s(err, "[ABORT] VTable mismatch on %s @ +0x%07llX — safe no-op!",
                      v->name, static_cast<unsigned long long>(v->slot_rva));
            LogLine(g_cfg.log_path, err);
            return false;
        }
    }

    bool ok = true;

    ok &= InstallNear5Typed(eu4::kHookDailyUpdate, &DetourDailyUpdateBench, &g_orig_daily_update);
    ok &= InstallNear5Typed(eu4::kHookDailySub, &DetourDailySubXRay, &g_orig_daily_sub);
    ok &= InstallNear5Typed(eu4::kHookMonthlySub, &DetourMonthlySubXRay, &g_orig_monthly_sub);
    ok &= InstallNear5Typed(eu4::kHookProvReset, &DetourProvReset, &g_orig_prov_reset);

    if (cfg.country_mod_opt || cfg.deep_xray) {
        ok &= InstallNear5Typed(eu4::kHookCountryCalcMod, &DetourCalcModXRay, &g_orig_country_calc_mod);
    }
    if (cfg.estate_batch || cfg.deep_xray) {
        ok &= InstallNear5Typed(eu4::kHookRecalcEstate, &DetourRecalcEstate, &g_orig_recalc_estate);
    }
    if (cfg.country_mod_opt && !cfg.verify_mode) {
        ok &= InstallNear5Typed(eu4::kHookCtryMod34D160, &DetourCtryMod34D160, &g_orig_ctry_34d160);
        ok &= InstallNear5Typed(eu4::kHookCtryMod34DEA0, &DetourCtryMod34DEA0, &g_orig_ctry_34dea0);
        ok &= InstallNear5Typed(eu4::kHookCtryMod2E1670, &DetourCtryMod2E1670, &g_orig_ctry_2e1670);
    }
    // Flag-mutator hooks (FlagsSet/Clear/ClearAll/ReadMember) are only needed to maintain mt_custom's bitset;
    // standalone SSE2 SIMD flag scans read EU4's native CFlags directly with zero mutator hooks.
    const bool need_flag_hooks = cfg.fast_variables;
    if (cfg.fast_variables) {
        ok &= InstallNear5Typed(eu4::kHookGetFromScope, &DetourGetFromScope, &g_orig_get_from_scope);
        ok &= InstallNear5Typed(eu4::kHookGetVariable, &DetourGetVariable, &g_orig_get_var);
        ok &= InstallNear5Typed(eu4::kHookSetVariable, &DetourSetVariable, &g_orig_set_var);
        ok &= InstallNear5Typed(eu4::kHookHasVariable, &DetourHasVariable, &g_orig_has_var);
        ok &= InstallNear5Typed(eu4::kHookCountryReset, &DetourCountryReset, &g_orig_country_reset);
        ok &= InstallNear5Typed(eu4::kHookMapClear, &DetourMapClear, &g_orig_map_clear);
        ok &= InstallNear5Typed(eu4::kHookNativeMut1, &DetourMut1, &g_orig_mut1);
        ok &= InstallNear5Typed(eu4::kHookNativeMut2, &DetourMut2, &g_orig_mut2);
        ok &= InstallNear5Typed(eu4::kHookNativeMut3, &DetourMut3, &g_orig_mut3);
        ok &= InstallNear5Typed(eu4::kHookNativeMut4, &DetourMut4, &g_orig_mut4);
        ok &= InstallNear5Typed(eu4::kHookChangeTags, &DetourChangeTags, &g_orig_change_tags);
    }
    if (need_flag_hooks) {
        bool fh = true;
        fh &= InstallNear5Typed(eu4::kHookFlagsSet, &DetourFlagsSet, &g_orig_flags_set);
        fh &= InstallNear5Typed(eu4::kHookFlagsClear, &DetourFlagsClear, &g_orig_flags_clear);
        fh &= InstallNear5Typed(eu4::kHookFlagsClearAll, &DetourFlagsClearAll, &g_orig_flags_clear_all);
        g_flag_hooks_installed = fh;
        ok &= fh;
    }
    if (cfg.bytecode_triggers) {
        ok &= InstallNear5Typed(eu4::kHookAndTrig, &DetourLogicTrigger<0>, &g_orig_and_trig);
    }
    if (cfg.fast_event_triggers && !cfg.verify_mode) {
        ok &= InstallNear5Typed(eu4::kHookEventCanTrigger, &DetourEventCanTrigger, &g_orig_event_can_trigger);
    }

    if (need_flag_hooks) {
        ok &= InstallVTableTyped(eu4::kVHookFlagsReadMember, &DetourFlagsReadMember, &g_orig_flags_read_member);
    }
    if (cfg.fast_variables) {
        ok &= InstallVTableTyped(eu4::kVHookLocResolve, &DetourLocResolve, &g_orig_loc_resolve);
        ok &= InstallVTableTyped(eu4::kVHookSetVarEff, &DetourVarEffect<VarOp::Set>, &g_orig_set_var_eff);
        ok &= InstallVTableTyped(eu4::kVHookChangeVarEff, &DetourVarEffect<VarOp::Add>, &g_orig_change_var_eff);
        ok &= InstallVTableTyped(eu4::kVHookSubVarEff, &DetourVarEffect<VarOp::Sub>, &g_orig_sub_var_eff);
        ok &= InstallVTableTyped(eu4::kVHookMulVarEff, &DetourVarEffect<VarOp::Mul>, &g_orig_mul_var_eff);
        ok &= InstallVTableTyped(eu4::kVHookDivVarEff, &DetourVarEffect<VarOp::Div>, &g_orig_div_var_eff);
        ok &= InstallVTableTyped(eu4::kVHookRoundVarEff, &DetourRoundVarEff, &g_orig_round_var_eff);
        ok &= InstallVTableTyped(eu4::kVHookSqrtVarEff, &DetourSqrtVarEff, &g_orig_sqrt_var_eff);
        ok &= InstallVTableTyped(eu4::kVHookModVarEff, &DetourModVarEff, &g_orig_mod_var_eff);
        ok &= InstallVTableTyped(eu4::kVHookCheckVarTrig, &DetourVarTrigger<false>, &g_orig_check_trig);
        ok &= InstallVTableTyped(eu4::kVHookIsEqVarTrig, &DetourVarTrigger<true>, &g_orig_iseq_trig);
        ok &= InstallVTableTyped(eu4::kVHookWriteMembers, &DetourWriteMembers, &g_orig_write_members);
        ok &= InstallVTableTyped(eu4::kVHookReadMember, &DetourReadMember, &g_orig_read_member);
        ok &= InstallVTableTyped(eu4::kVHookProvWriteMem, &DetourProvWriteMembers, &g_orig_prov_write_members);
        ok &= InstallVTableTyped(eu4::kVHookCountryWriteMem, &DetourCountryWriteMembers, &g_orig_country_write_members);
    }

    if (cfg.fast_localvar) {
        ok &= InstallVTableTyped(eu4::kVHookVarArithTrig, &DetourVarArithTrig, &g_orig_var_arith_trig);
    }
    if (cfg.simd_flags) {
        ok &= InstallVTableTyped(eu4::kVHookHasProvFlag, &DetourHasProvFlag, &g_orig_has_prov_flag);
        ok &= InstallVTableTyped(eu4::kVHookHasCountryFlag, &DetourHasCountryFlag, &g_orig_has_ctry_flag);
    }
    if (cfg.bytecode_effects) {
        uintptr_t ce_slots[8];
        for (int i = 0; i < 8; ++i) ce_slots[i] = eu4_base + eu4::kCompoundEffSlots[i];
        bool ce_ok = perf_hook::InstallVTableHookMulti("CCompoundEffect", ce_slots, 8,
                                                       eu4_base + eu4::kCompoundEffFnRva,
                                                       reinterpret_cast<void*>(&DetourCompoundEffect),
                                                       reinterpret_cast<void**>(&g_orig_compound_eff));
        char buf[160];
        sprintf_s(buf, "  [VTable 0B .text] CCompoundEffect  (8 vtable slots) : %s", ce_ok ? "OK" : "MISMATCH");
        LogLine(g_cfg.log_path, buf);
        ok &= ce_ok;
        ok &= InstallVTableTyped(eu4::kVHookIfEff, &DetourIfEffect, &g_orig_if_eff);
    }
    if (cfg.bytecode_triggers) {
        ok &= InstallVTableTyped(eu4::kVHookOrTrig, &DetourLogicTrigger<1>, &g_orig_or_trig);
        ok &= InstallVTableTyped(eu4::kVHookNotTrig, &DetourLogicTrigger<2>, &g_orig_not_trig);
        if (cfg.fast_native_triggers && !cfg.verify_mode) {
            ok &= InstallVTableTyped(eu4::kVHookAndBoolWrap, &DetourLogicTrigger<3>, &g_orig_and_bool_wrap);
            ok &= InstallVTableTyped(eu4::kVHookScopeSwitchTrig, &DetourScopeSwitchTrig, &g_orig_scope_switch_trig);
        }
    }
    if (cfg.fast_while_loop && !cfg.verify_mode) {
        ok &= InstallVTableTyped(eu4::kVHookWhileEff, &DetourWhileEffect, &g_orig_while_eff);
    }
    if (cfg.prov_mod_opt && !cfg.verify_mode) {
        ok &= InstallVTableTyped(eu4::kVHookAddProvModEff, &DetourAddProvModEff, &g_orig_add_prov_mod);
        ok &= InstallVTableTyped(eu4::kVHookRemProvModEff, &DetourRemProvModEff, &g_orig_rem_prov_mod);
    }
    if (cfg.country_mod_opt && !cfg.verify_mode) {
        ok &= InstallVTableTyped(eu4::kVHookAddCtryModEff, &DetourAddCtryModEff, &g_orig_add_ctry_mod);
        ok &= InstallVTableTyped(eu4::kVHookRemCtryModEff, &DetourRemCtryModEff, &g_orig_rem_ctry_mod);
    }
    if (cfg.fast_mod_triggers && !cfg.verify_mode) {
        ok &= InstallVTableTyped(eu4::kVHookHasProvModTrig, &DetourHasProvModTrig, &g_orig_has_prov_mod);
        ok &= InstallVTableTyped(eu4::kVHookHasCtryModTrig, &DetourHasCtryModTrig, &g_orig_has_ctry_mod);
    }

    if (cfg.fast_parser && !cfg.verify_mode) {
        eu4_parser::ParserConfig pcfg{};
        pcfg.fast_lexer      = true;
        pcfg.fast_fixedpoint = true;
        pcfg.fast_vfs_stat   = true;
        pcfg.fast_metascript = true;
        pcfg.verify_parser   = cfg.verify_rk;
        strncpy_s(pcfg.log_path, cfg.log_path, _TRUNCATE);
        ok &= eu4_parser::InitParserAccel(eu4_base, pcfg);
    }

    if ((cfg.fast_refresh_knowledge || cfg.fast_truce_check || cfg.fast_rel_noop || cfg.fast_ai_prov_val) && !cfg.verify_mode) {
        eu4_rk::RkConfig rk_cfg{};
        rk_cfg.fast_refresh_knowledge = cfg.fast_refresh_knowledge;
        rk_cfg.fast_truce_check       = cfg.fast_truce_check;
        rk_cfg.fast_rel_noop          = cfg.fast_rel_noop;
        rk_cfg.fast_ai_prov_val       = cfg.fast_ai_prov_val;
        rk_cfg.verify_rk              = cfg.verify_rk;
        strncpy_s(rk_cfg.log_path, cfg.log_path, _TRUNCATE);
        ok &= eu4_rk::InitRkAccel(eu4_base, rk_cfg);
    }

    if (cfg.fast_slab_alloc && !cfg.verify_mode) {
        eu4_slab::InitSlabAllocator(eu4_base, cfg.log_path);
    }
    if (cfg.deep_xray && !cfg.verify_mode) {
        eu4_xray::InitDeepXRay(eu4_base, cfg.xray_path, cfg.log_path, g_qpc_to_ms);
    }
    if (cfg.startup_xray && !cfg.verify_mode) {
        eu4_startup_xray::InitStartupXRay(eu4_base, cfg.startup_xray_path, cfg.log_path);
    }

    auto hs = perf_hook::GetHookStats();
    char sbuf[256];
    sprintf_s(sbuf, "Layer 0+1 Ready (v2.0.0-dev): %zu Pure VTable hooks (0B .text) + %zu 5B Near hooks (%zu total .text bytes, W^X_pool=%d)!",
              hs.vtable_hooks, hs.inline_near5_hooks, hs.total_text_bytes_patched, hs.pool_is_wx_sealed ? 1 : 0);
    LogLine(g_cfg.log_path, sbuf);
    return ok;
}

void ShutdownVarAccel(bool process_terminating) {
    WriteAccelSummary();
    eu4_parser::ShutdownParserAccel();
    eu4_rk::ShutdownRkAccel();
    eu4_xray::ShutdownDeepXRay();
    eu4_startup_xray::ShutdownStartupXRay(process_terminating);
    eu4_slab::ShutdownSlabAllocator();
    if (!process_terminating) {
        perf_hook::UninstallAllHooks();
    }
}

}
