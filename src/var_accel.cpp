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
// 64-byte K-SWI Tier-0 + 1-Witness EventCertSlot: 0B Trigger-JIT required for instant O(1) rejection!
struct alignas(64) EventCacheSlot {
    std::atomic<uintptr_t> key{0};
    CompiledTrigger*       trig = nullptr;
    std::atomic<uint64_t>  cached_gflag_packed{0}; // (epoch << 1) | val
    int32_t                min_year = -1000000;
    std::atomic<uint32_t>  witness_packed{0}; // 0=unlearned, 0xFFFFFFFF=none, else (WitnessKind << 16) | child_idx
    uint16_t               dlc_mask = 0;
    uint16_t               req_gflag_id = 0xFFFFu;
    uint8_t                state = EV_FALLBACK;
    uint8_t                req_ai = 0;       // 0=any, 1=must_be_ai, 2=must_be_human
    uint8_t                req_war = 0;      // 0=any, 1=must_be_at_war, 2=must_be_peace
    uint8_t                req_subj = 0;     // 0=any, 1=must_be_subject, 2=must_be_indep
    uint8_t                has_tier0_guards = 0;
    std::atomic<uint8_t>   witness_misses{0}; // consecutive witness-true-but-event-false (rotates at 8)
    uint8_t                pad_[22]{};
};
static_assert(sizeof(EventCacheSlot) == 64, "EventCacheSlot must fit in 1 cache line");

std::atomic<uint32_t> g_global_flag_epoch{1};
bool                  g_flag_hooks_installed = false;
std::atomic<uint64_t> g_kswi_tier0_skips{0};
std::atomic<uint64_t> g_event_witness_skips{0};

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
std::atomic<uint32_t> g_sorted_var_gen{0};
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
bool __fastcall DetourHasProvFlag(void* trig_void, void* scope, uint64_t a3, uint64_t a4);
bool __fastcall DetourHasCountryFlag(void* trig_void, void* scope, uint64_t a3, uint64_t a4);
bool EmitEffectIR(void* child_void, std::vector<MicroOp>& out_ops,
                  uint32_t& pure_cnt, uint32_t& if_cnt, int depth);


// Modular implementation units (keep direct TLS + __forceinline zero-overhead across hot paths)
#include "var_accel_ir.inl"
#include "var_accel_events.inl"
#include "var_accel_vars.inl"
#include "var_accel_save.inl"
#include "var_accel_modbatch.inl"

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
    sprintf_s(hdr, "=== eu4_perf_accel v2.0.0 Next-Gen Engine Accelerator (%s, vars=%d, rk=%d(v=%d), truce=%d, relnoop=%d, aipv=%d, parser=%d, mimalloc=%d, evt=%d, ir=%d, jit=%d) ===",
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
    }
    if (cfg.fast_variables || cfg.fast_refresh_knowledge || cfg.fast_ai_prov_val) {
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
    sprintf_s(sbuf, "Layer 0+1 Ready (v2.0.0): %zu Pure VTable hooks (0B .text) + %zu 5B Near hooks (%zu total .text bytes, W^X_pool=%d)!",
              hs.vtable_hooks, hs.inline_near5_hooks, hs.total_text_bytes_patched, hs.pool_is_wx_sealed ? 1 : 0);
    LogLine(g_cfg.log_path, sbuf);
    return ok;
}

void ShutdownVarAccel(bool process_terminating) {
    WriteAccelSummary();
    eu4_parser::ShutdownParserAccel(process_terminating);
    eu4_rk::ShutdownRkAccel();
    eu4_xray::ShutdownDeepXRay();
    eu4_startup_xray::ShutdownStartupXRay(process_terminating);
    eu4_slab::ShutdownSlabAllocator();
    if (!process_terminating) {
        perf_hook::UninstallAllHooks();
    }
}

}
