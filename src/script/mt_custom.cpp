#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include "mt_custom.h"
#include "var_accel.h"
#include "sim_cache.h"
#include "eu4_rvas.h"
#include "hook_util.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <vector>

namespace mt_custom {

namespace {

MtCustomConfig g_cfg{};
uintptr_t g_eu4_base = 0;
uintptr_t g_vtbl_chk = 0;
uintptr_t g_vtbl_iseq = 0;
uintptr_t g_vtbl_prov_flag = 0;

using FnEffExec = void(__fastcall*)(void* eff, void* scope, uint64_t a3, uint64_t a4);
using FnTrigEval = bool(__fastcall*)(void* trig, void* scope, uint64_t a3, uint64_t a4);
using FnScopeCtor = void(__fastcall*)(void* dst_scope, void* zero, void* parent_scope);
using FnScopeDtor = void(__fastcall*)(void* scope);
using FnGetSrcProv = int32_t(__fastcall*)(void* obj, void* scope);
using FnGetSrcCountry = uint64_t*(__fastcall*)(void* obj, uint64_t* out_tag, void* scope);
using FnLookupProvGroup = const uint8_t*(__fastcall*)(void* mgr, const void* msvc_str);
using FnLookupRegion = const uint8_t*(__fastcall*)(void* mgr, const void* msvc_str);

FnEffExec g_orig_every_prov = nullptr;
FnEffExec g_orig_every_owned = nullptr;
FnEffExec g_orig_prov_group = nullptr;
FnEffExec g_orig_prov_group2 = nullptr;
FnEffExec g_orig_region_eff = nullptr;
FnEffExec g_orig_prov_list_6783e0 = nullptr;
FnTrigEval g_orig_any_prov_trig = nullptr;
FnScopeCtor g_fn_scope_ctor = nullptr;
FnScopeDtor g_fn_scope_dtor = nullptr;
FnGetSrcProv g_fn_trig_src_prov = nullptr;
FnGetSrcCountry g_fn_trig_src_country = nullptr;
FnLookupProvGroup g_fn_lookup_prov_group = nullptr;
FnLookupRegion g_fn_lookup_region = nullptr;

uint64_t g_every_prov_calls = 0;
uint64_t g_every_prov_fast_calls = 0;
uint64_t g_every_prov_indexed_calls = 0;
uint64_t g_every_owned_calls = 0;
uint64_t g_every_owned_fast_calls = 0;
uint64_t g_prov_group_calls = 0;
uint64_t g_prov_group_fast_calls = 0;
uint64_t g_prov_group2_calls = 0;
uint64_t g_prov_group2_fast_calls = 0;
std::atomic<uint64_t> g_region_eff_calls{0};
uint64_t g_region_eff_fast_calls = 0;
uint64_t g_prov_list_6783e0_calls = 0;
uint64_t g_prov_list_6783e0_fast_calls = 0;
std::atomic<uint64_t> g_any_prov_calls{0};
std::atomic<uint64_t> g_any_prov_indexed_calls{0};
std::atomic<uint64_t> g_provs_avoided_by_index{0};
uint64_t g_provs_scanned = 0;
uint64_t g_provs_skipped_var = 0;
uint64_t g_provs_skipped_flag = 0;
uint64_t g_provs_body_exec = 0;
uint64_t g_flag_index_builds = 0;
std::atomic<uint64_t> g_flag_index_self_heals{0};
uint64_t g_formula_hits = 0;
std::atomic<uint64_t> g_and_unwraps{0};
std::atomic<uint16_t> g_flag_hot_cnt[65536]{};
std::atomic<uint64_t> g_bs_verify_ctr{0};
SRWLOCK g_bitset_lock = SRWLOCK_INIT;

constexpr uint32_t kMaxAllProvBits = 16384;
constexpr uint32_t kBitsetWords    = kMaxAllProvBits / 64;

struct FlagBitset {
    std::atomic<uint32_t> valid_gen{0};
    std::atomic<uint32_t> word_cnt{0};
    std::atomic<uint64_t> words[kBitsetWords]{};
};

std::atomic<uint32_t> g_flag_idx_gen{1};
std::atomic<FlagBitset*> g_flag_bitsets[65536]{};
std::vector<FlagBitset*> g_retired_bitsets;

SRWLOCK g_map_lock = SRWLOCK_INIT;
std::atomic<uint32_t> g_pid_map_gen{0};
int16_t g_pid_to_allprov_idx[16384];
int32_t g_cached_allprov_cnt = 0;

void EnsurePidMapBuilt(uint8_t* const* all_provs, int32_t prov_cnt, uint32_t gen) {
    if (g_pid_map_gen.load(std::memory_order_acquire) == gen) return;
    AcquireSRWLockExclusive(&g_map_lock);
    if (g_pid_map_gen.load(std::memory_order_relaxed) != gen) {
        memset(g_pid_to_allprov_idx, 0xFF, sizeof(g_pid_to_allprov_idx));
        int32_t lim = (prov_cnt > static_cast<int32_t>(kMaxAllProvBits))
                          ? static_cast<int32_t>(kMaxAllProvBits) : prov_cnt;
        for (int32_t i = 0; i < lim; ++i) {
            uint8_t* p = all_provs[i];
            if (!p) continue;
            int32_t pid = *reinterpret_cast<const int32_t*>(p + 0x20);
            if (pid > 0 && pid < 16384) {
                g_pid_to_allprov_idx[pid] = static_cast<int16_t>(i);
            }
        }
        g_cached_allprov_cnt = lim;
        g_pid_map_gen.store(gen, std::memory_order_release);
    }
    ReleaseSRWLockExclusive(&g_map_lock);
}

FlagBitset* GetOrBuildFlagBitset(uint16_t flag_id, uint8_t* const* all_provs, int32_t prov_cnt) {
    uint32_t gen = g_flag_idx_gen.load(std::memory_order_acquire);
    EnsurePidMapBuilt(all_provs, prov_cnt, gen);

    FlagBitset* bs = g_flag_bitsets[flag_id].load(std::memory_order_acquire);
    if (bs && bs->valid_gen.load(std::memory_order_acquire) == gen) {
        return bs;
    }

    AcquireSRWLockExclusive(&g_bitset_lock);
    gen = g_flag_idx_gen.load(std::memory_order_acquire);
    EnsurePidMapBuilt(all_provs, prov_cnt, gen);
    bs = g_flag_bitsets[flag_id].load(std::memory_order_acquire);
    if (bs && bs->valid_gen.load(std::memory_order_acquire) == gen) {
        ReleaseSRWLockExclusive(&g_bitset_lock);
        return bs;
    }

    // Never mutate an existing FlagBitset in-place while readers might exist — allocate fresh & publish atomically!
    FlagBitset* old_bs = bs;
    FlagBitset* fresh = new FlagBitset();

    int32_t lim = (prov_cnt > static_cast<int32_t>(kMaxAllProvBits))
                      ? static_cast<int32_t>(kMaxAllProvBits) : prov_cnt;
    uint32_t nwords = static_cast<uint32_t>((lim + 63) >> 6);
    for (int32_t i = 0; i < lim; ++i) {
        uint8_t* p = all_provs[i];
        if (!p) continue;
        int32_t pid = *reinterpret_cast<const int32_t*>(p + 0x20);
        if (pid > 0 && eu4_accel::HasProvinceFlagFast(pid, flag_id)) {
            fresh->words[static_cast<uint32_t>(i) >> 6].fetch_or(1ULL << (i & 63), std::memory_order_relaxed);
        }
    }
    fresh->word_cnt.store(nwords, std::memory_order_relaxed);
    fresh->valid_gen.store(gen, std::memory_order_release);
    g_flag_bitsets[flag_id].store(fresh, std::memory_order_release);
    if (old_bs) g_retired_bitsets.push_back(old_bs);
    ++g_flag_index_builds;
    ReleaseSRWLockExclusive(&g_bitset_lock);
    return fresh;
}

constexpr size_t kMaxFormulas = 64;
FormulaEntry g_formulas[kMaxFormulas]{};
size_t g_formula_cnt = 0;

struct VarFilter {
    bool     is_eq;
    bool     is_cross_scope;
    bool     is_local_rhs_var;
    uint16_t lhs_id;
    uint16_t rhs_id;
    int32_t  imm_rhs;
    void*    orig_trig;
};

struct EveryProvPlan {
    bool has_filters = false;
    uint32_t filter_cnt = 0;
    VarFilter filters[4]{};
    uint32_t flag_cnt = 0;
    uint16_t flag_ids[4]{};
    uint32_t body_or_flag_cnt = 0;
    uint16_t body_or_flag_ids[8]{};
    uint32_t rest_cnt = 0;
    void* rest_trigs[16]{};
    FnTrigEval rest_fns[16]{};
    bool rest_needs_batch_flush = false;
    FormulaExecFn custom_formula = nullptr;
    const uint8_t* cached_pgroup = nullptr;
    bool pgroup_cached = false;
    bool region_cached = false;
    bool region_is_dynamic = false;
    uint64_t region_session = 0;
    std::vector<int32_t> cached_region_pids;
    bool usable = false;
    uint8_t par_tier = 0xFFu;
    uint32_t par_ops = 0;
    uintptr_t par_blocker = 0;
    bool oreg_checked = false;
    eu4_accel::OuterRegionInfo oreg{};
};

__forceinline bool ScopeNeedsDtorFast(const uint8_t* sc) {
    return (*reinterpret_cast<const uint64_t*>(sc + 0x68) |
            *reinterpret_cast<const uint64_t*>(sc + 0x80) |
            *reinterpret_cast<const uint64_t*>(sc + 0x98) |
            *reinterpret_cast<const uint64_t*>(sc + 0xB0) |
            *reinterpret_cast<const uint64_t*>(sc + 0xB8) |
            *reinterpret_cast<const uint64_t*>(sc + 0xC0)) != 0;
}

__forceinline void DestroyScopeFast(uint8_t* sc) {
    if (ScopeNeedsDtorFast(sc)) g_fn_scope_dtor(sc);
}

void RunPureProvList(void* eff_void, eu4_accel::CompiledBlock* prep_blk, uint8_t par_tier,
                     const int32_t* pids, uint32_t n, uint8_t* child_scope, uint64_t arg3) {
    if (n == 0) return;
    if (par_tier == 0 && prep_blk && n >= 128u &&
        eu4_accel::TryExecuteParallelPureProvLoop(prep_blk, pids, n, child_scope, arg3)) {
        return;
    }
    for (uint32_t i = 0; i < n; ++i) {
        *reinterpret_cast<int32_t*>(child_scope + 0x28) = pids[i];
        *reinterpret_cast<uint16_t*>(child_scope + 0x2C) = 0x2D2D;
        *reinterpret_cast<uint32_t*>(child_scope + 0x2E) = 0x2D;
        *reinterpret_cast<uint16_t*>(child_scope + 0x32) = 0;
        eu4_accel::ExecutePreparedBlock(prep_blk, eff_void, child_scope, arg3);
    }
}

void FlattenRegionPids(const uint8_t* reg, std::vector<int32_t>& out) {
    out.clear();
    if (!reg) return;
    auto* abeg = *reinterpret_cast<const uint8_t* const* const*>(reg + 0x80);
    auto* aend = *reinterpret_cast<const uint8_t* const* const*>(reg + 0x88);
    if (!abeg || aend <= abeg) return;
    for (auto* ap = abeg; ap < aend; ++ap) {
        const uint8_t* area = *ap;
        if (!area) continue;
        const int32_t* pbeg = *reinterpret_cast<const int32_t* const*>(area + 0x88);
        const int32_t* pend = *reinterpret_cast<const int32_t* const*>(area + 0x90);
        if (pbeg && pend > pbeg) {
            out.insert(out.end(), pbeg, pend);
        }
    }
}

constexpr uint32_t kPlanCacheSize = 32768;
constexpr uint32_t kPlanCacheMask = kPlanCacheSize - 1;
struct PlanSlot {
    std::atomic<uintptr_t> key{0};
    EveryProvPlan* plan = nullptr;
};
PlanSlot* g_plan_cache = nullptr;

__forceinline bool IsHoistableCrossScope(uint32_t flags) {
    // Only hoist loop-invariant scopes (ROOT=0x2, PREV=0x4, FROM=0x8, PREV_PREV=0x10).
    // Never hoist event_target (0x1000), since the loop body may rebind it via save_event_target_as.
    uint32_t sb = flags & ~0x4000u;
    return (sb == 0x0002u) || (sb == 0x0004u) || (sb == 0x0008u) ||
           (sb == 0x0010u);
}

FormulaExecFn LookupRegisteredFormula(void* eff_void) {
    if (!g_cfg.formula_hooks || g_formula_cnt == 0) return nullptr;
    uint64_t fp = ComputeEffectFingerprint(eff_void);
    if (fp == 0) return nullptr;
    for (size_t i = 0; i < g_formula_cnt; ++i) {
        if (g_formulas[i].ast_fingerprint == fp) return g_formulas[i].exec_fn;
    }
    return nullptr;
}

bool ExtractLimitTrigger(void* t, EveryProvPlan* plan, int depth) {
    if (!t) return true;
    uintptr_t vt = *reinterpret_cast<const uintptr_t*>(t);

    if (depth < 8 && *reinterpret_cast<const uintptr_t*>(vt + 0x30) == (g_eu4_base + eu4::RVA_Fn_AndTrigEval)) {
        auto* tr = reinterpret_cast<const uint8_t*>(t);
        auto* arr = *reinterpret_cast<void* const* const*>(tr + 0x08);
        int32_t cnt = *reinterpret_cast<const int32_t*>(tr + 0x14);
        if (arr && cnt >= 0 && cnt <= 32) {
            g_and_unwraps.fetch_add(1u, std::memory_order_relaxed);
            for (int32_t i = 0; i < cnt; ++i) {
                if (!ExtractLimitTrigger(arr[i], plan, depth + 1)) return false;
            }
            return true;
        }
    }

    if ((vt == g_vtbl_chk || vt == g_vtbl_iseq) && plan->filter_cnt < 4) {
        auto* ct = reinterpret_cast<const uint8_t*>(t);
        uint32_t flags = *reinterpret_cast<const uint32_t*>(ct + 0x60);
        bool cross = ((flags & 0x4000u) != 0);
        if (!cross || IsHoistableCrossScope(flags)) {
            uint16_t lhs_id = eu4_accel::InternAstStr(reinterpret_cast<const eu4::MsvcString*>(ct + 0x68));
            bool has_rhs_var = (*reinterpret_cast<const uint64_t*>(ct + 0x98) != 0);
            uint16_t rhs_id = has_rhs_var ? eu4_accel::InternAstStr(reinterpret_cast<const eu4::MsvcString*>(ct + 0x88)) : 0;
            if (lhs_id != 0 && (!has_rhs_var || rhs_id != 0)) {
                VarFilter& vf = plan->filters[plan->filter_cnt++];
                vf.is_eq = (vt == g_vtbl_iseq);
                vf.is_cross_scope = cross;
                vf.is_local_rhs_var = has_rhs_var;
                vf.lhs_id = lhs_id;
                vf.rhs_id = rhs_id;
                vf.imm_rhs = *reinterpret_cast<const int32_t*>(ct + 0xA8);
                vf.orig_trig = t;
                plan->has_filters = true;
                return true;
            }
        }
    } else if (vt == g_vtbl_prov_flag && plan->flag_cnt < 4) {
        auto* ft = reinterpret_cast<const uint8_t*>(t);
        if (*reinterpret_cast<const uint64_t*>(ft + 0x80) == 0) {
            uint16_t fid = *reinterpret_cast<const uint16_t*>(ft + 0x68);
            if (fid != 0xFFFFu) {
                plan->flag_ids[plan->flag_cnt++] = fid;
                plan->has_filters = true;
                return true;
            }
        }
    }
    if (plan->rest_cnt < 16) {
        uint32_t ri = plan->rest_cnt++;
        plan->rest_trigs[ri] = t;
        plan->rest_fns[ri] = reinterpret_cast<FnTrigEval>(eu4_accel::ResolveFastTrigFn(t));
        if (!eu4_accel::IsBatchSafeTrigger(t)) plan->rest_needs_batch_flush = true;
        return true;
    }
    return false;
}

EveryProvPlan* GetOrBuildPlan(void* eff_void) {
    uintptr_t k = reinterpret_cast<uintptr_t>(eff_void);
    uint32_t idx = static_cast<uint32_t>((k * 0x9e3779b97f4a7c15ULL) >> (64 - 15)) & kPlanCacheMask;
    for (uint32_t probe = 0; probe < 16; ++probe) {
        PlanSlot& slot = g_plan_cache[(idx + probe) & kPlanCacheMask];
        uintptr_t cur = slot.key.load(std::memory_order_acquire);
        if (cur == k) return slot.plan;
        if (cur == 0) {
            auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
            auto* lim_arr = *reinterpret_cast<void* const* const*>(eff + 0x40);
            int32_t lim_cnt = *reinterpret_cast<const int32_t*>(eff + 0x4C);

            EveryProvPlan* plan = new EveryProvPlan();
            plan->custom_formula = LookupRegisteredFormula(eff_void);

            if (lim_arr && lim_cnt > 0 && lim_cnt <= 32) {
                bool ok = true;
                for (int32_t i = 0; i < lim_cnt; ++i) {
                    if (!ExtractLimitTrigger(lim_arr[i], plan, 0)) {
                        ok = false;
                        break;
                    }
                }
                if (!ok) plan->has_filters = false;
                plan->usable = ok || (plan->custom_formula != nullptr);
            } else if (plan->custom_formula != nullptr) {
                plan->usable = true;
            }

            // Body-Disjunctive Flag Bitset Hoisting: if limit has no province flag, but EVERY top-level
            // body child is a no-else CIfEffect whose limit requires a province flag (or OR of flags),
            // we can safely iterate only the union of those FlagBitsets (e.g. SYS_Pulse.001).
            if (plan->flag_cnt == 0 && plan->usable) {
                auto* b_beg = *reinterpret_cast<void* const* const*>(eff + 0x10);
                auto* b_end = *reinterpret_cast<void* const* const*>(eff + 0x18);
                ptrdiff_t b_cnt = (b_beg && b_end >= b_beg) ? (b_end - b_beg) : 0;
                const uintptr_t vt_if = g_eu4_base + eu4::RVA_Vtbl_IfEff;
                const uintptr_t vt_or = g_eu4_base + eu4::RVA_Vtbl_OrTrig;
                if (b_cnt >= 1 && b_cnt <= 8) {
                    uint16_t uflags[8]{};
                    uint32_t ucnt = 0;
                    bool all_if_guarded = true;
                    auto add_uflag = [&](uint16_t fid) -> bool {
                        if (fid == 0xFFFFu) return false;
                        for (uint32_t ui = 0; ui < ucnt; ++ui) if (uflags[ui] == fid) return true;
                        if (ucnt >= 8u) return false;
                        uflags[ucnt++] = fid;
                        return true;
                    };
                    for (ptrdiff_t bi = 0; bi < b_cnt && all_if_guarded; ++bi) {
                        auto* ie = reinterpret_cast<const uint8_t*>(b_beg[bi]);
                        if (!ie || *reinterpret_cast<const uintptr_t*>(ie) != vt_if) { all_if_guarded = false; break; }
                        // Must have NO else_if (+0xF0) and NO embedded else (+0xB8+0x10..+0x18).
                        if (*reinterpret_cast<void* const*>(ie + 0xF0) != nullptr) { all_if_guarded = false; break; }
                        auto* eb = *reinterpret_cast<void* const* const*>(ie + 0xB8 + 0x10);
                        auto* ee = *reinterpret_cast<void* const* const*>(ie + 0xB8 + 0x18);
                        if (eb && ee > eb) { all_if_guarded = false; break; }
                        auto* cl_arr = *reinterpret_cast<void* const* const*>(ie + 0x40);
                        int32_t cl_cnt = *reinterpret_cast<const int32_t*>(ie + 0x4C);
                        bool child_guarded = false;
                        for (int32_t ci = 0; ci < cl_cnt && cl_arr; ++ci) {
                            auto* ct = reinterpret_cast<const uint8_t*>(cl_arr[ci]);
                            if (!ct) continue;
                            uintptr_t cvt = *reinterpret_cast<const uintptr_t*>(ct);
                            if (cvt == g_vtbl_prov_flag && *reinterpret_cast<const uint64_t*>(ct + 0x80) == 0) {
                                uint16_t fid = *reinterpret_cast<const uint16_t*>(ct + 0x68);
                                if (add_uflag(fid)) { child_guarded = true; break; }
                            } else if (cvt == vt_or) {
                                auto* oa = *reinterpret_cast<void* const* const*>(ct + 0x08);
                                int32_t oc = *reinterpret_cast<const int32_t*>(ct + 0x14);
                                if (oa && oc >= 1 && oc <= 8) {
                                    bool all_or_pflag = true;
                                    uint16_t tmp_or[8]{};
                                    for (int32_t oi = 0; oi < oc; ++oi) {
                                        auto* ot = reinterpret_cast<const uint8_t*>(oa[oi]);
                                        if (!ot || *reinterpret_cast<const uintptr_t*>(ot) != g_vtbl_prov_flag ||
                                            *reinterpret_cast<const uint64_t*>(ot + 0x80) != 0) {
                                            all_or_pflag = false;
                                            break;
                                        }
                                        tmp_or[oi] = *reinterpret_cast<const uint16_t*>(ot + 0x68);
                                        if (tmp_or[oi] == 0xFFFFu) { all_or_pflag = false; break; }
                                    }
                                    if (all_or_pflag) {
                                        bool fit = true;
                                        for (int32_t oi = 0; oi < oc; ++oi) {
                                            if (!add_uflag(tmp_or[oi])) { fit = false; break; }
                                        }
                                        if (fit) { child_guarded = true; break; }
                                    }
                                }
                            }
                        }
                        if (!child_guarded) all_if_guarded = false;
                    }
                    if (all_if_guarded && ucnt > 0) {
                        plan->body_or_flag_cnt = ucnt;
                        for (uint32_t ui = 0; ui < ucnt; ++ui) plan->body_or_flag_ids[ui] = uflags[ui];
                    }
                }
            }

            uintptr_t expected = 0;
            if (slot.key.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
                slot.plan = plan;
                slot.key.store(k, std::memory_order_release);
                return plan;
            }
            delete plan;
            if (expected == k) return slot.plan;
            if (expected == 1) {
                while (slot.key.load(std::memory_order_acquire) == 1) { _mm_pause(); }
                if (slot.key.load(std::memory_order_acquire) == k) return slot.plan;
            }
        } else if (cur == 1) {
            while (slot.key.load(std::memory_order_acquire) == 1) { _mm_pause(); }
            if (slot.key.load(std::memory_order_acquire) == k) return slot.plan;
        }
    }
    return nullptr;
}

bool ResolveFilterCrossScope(const VarFilter& vf, void* child_scope,
                             eu4_accel::FlatTable*& out_tbl, void*& out_cv,
                             int32_t& out_val, bool& out_valid_scope) {
    out_tbl = nullptr;
    out_cv = nullptr;
    out_valid_scope = true;
    int32_t src_pid = g_fn_trig_src_prov(vf.orig_trig, child_scope);
    if (src_pid > 0) {
        out_tbl = eu4_accel::GetProvTable(src_pid, out_cv);
    } else {
        uint64_t tag = 0;
        g_fn_trig_src_country(vf.orig_trig, &tag, child_scope);
        if ((tag >> 56) != 0) {
            out_tbl = eu4_accel::GetCountryTable(static_cast<int16_t>(tag >> 32), out_cv);
        } else {
            out_valid_scope = false;
            out_val = vf.imm_rhs;
            return true;
        }
    }
    if (!out_tbl || !out_cv) return false;
    out_val = eu4_accel::ReadFlatVar(out_tbl, out_cv, vf.lhs_id);
    return true;
}

__forceinline bool TestProvinceFiltersOnly(const EveryProvPlan* plan, uint8_t* child_scope, int32_t pid,
                                           const int32_t* resolved_rhs, bool check_flags,
                                           uint64_t& local_scanned, uint64_t& local_skip_var,
                                           uint64_t& local_skip_flag) {
    ++local_scanned;
    if (check_flags) {
        for (uint32_t fi = 0; fi < plan->flag_cnt; ++fi) {
            if (!eu4_accel::HasProvinceFlagFast(pid, plan->flag_ids[fi])) {
                ++local_skip_flag;
                return false;
            }
        }
    }
    if (plan->filter_cnt > 0) {
        void* pcv = nullptr;
        eu4_accel::FlatTable* ptbl = eu4_accel::GetProvTable(pid, pcv);
        if (!ptbl || !pcv) return false;
        for (uint32_t f = 0; f < plan->filter_cnt; ++f) {
            const VarFilter& vf = plan->filters[f];
            int32_t lhs = eu4_accel::ReadFlatVar(ptbl, pcv, vf.lhs_id);
            int32_t rhs = resolved_rhs[f];
            if (!vf.is_cross_scope && vf.is_local_rhs_var) {
                rhs = eu4_accel::ReadFlatVar(ptbl, pcv, vf.rhs_id);
            }
            if (vf.is_eq ? (lhs != rhs) : (lhs < rhs)) {
                ++local_skip_var;
                return false;
            }
        }
    }
    if (plan->rest_cnt > 0) {
        *reinterpret_cast<int32_t*>(child_scope + 0x28) = pid;
        *reinterpret_cast<uint16_t*>(child_scope + 0x2C) = 0x2D2D;
        *reinterpret_cast<uint32_t*>(child_scope + 0x2E) = 0x2D;
        *reinterpret_cast<uint16_t*>(child_scope + 0x32) = 0;
        if (plan->rest_needs_batch_flush) eu4_accel::FlushPendingBatchesIfAny();
        for (uint32_t r = 0; r < plan->rest_cnt; ++r) {
            void* rt = plan->rest_trigs[r];
            FnTrigEval fn = plan->rest_fns[r];
            if (!fn) {
                auto* vtbl = *reinterpret_cast<void* const* const*>(rt);
                fn = reinterpret_cast<FnTrigEval>(vtbl[0x30 / 8]);
            }
            if (!fn(rt, child_scope, 0, 0)) return false;
        }
    }
    return true;
}

__forceinline bool TestAndRunProvince(void* eff_void, eu4_accel::CompiledBlock* prep_blk,
                                      const EveryProvPlan* plan,
                                      uint8_t* child_scope, int32_t pid, uint64_t arg3,
                                      int32_t* resolved_rhs, eu4_accel::FlatTable** cross_tbl,
                                      void** cross_cv, const bool* cross_valid, bool any_cross,
                                      bool check_flags,
                                      uint64_t& local_scanned, uint64_t& local_skip_var,
                                      uint64_t& local_skip_flag, uint64_t& local_exec) {
    ++local_scanned;

    if (check_flags) {
        for (uint32_t fi = 0; fi < plan->flag_cnt; ++fi) {
            if (!eu4_accel::HasProvinceFlagFast(pid, plan->flag_ids[fi])) {
                ++local_skip_flag;
                return false;
            }
        }
    }

    if (plan->filter_cnt > 0) {
        void* pcv = nullptr;
        eu4_accel::FlatTable* ptbl = eu4_accel::GetProvTable(pid, pcv);
        if (!ptbl || !pcv) return false;

        for (uint32_t f = 0; f < plan->filter_cnt; ++f) {
            const VarFilter& vf = plan->filters[f];
            int32_t lhs = eu4_accel::ReadFlatVar(ptbl, pcv, vf.lhs_id);
            int32_t rhs = resolved_rhs[f];
            if (!vf.is_cross_scope && vf.is_local_rhs_var) {
                rhs = eu4_accel::ReadFlatVar(ptbl, pcv, vf.rhs_id);
            }
            if (vf.is_eq ? (lhs != rhs) : (lhs < rhs)) {
                ++local_skip_var;
                return false;
            }
        }
    }

    *reinterpret_cast<int32_t*>(child_scope + 0x28) = pid;
    *reinterpret_cast<uint16_t*>(child_scope + 0x2C) = 0x2D2D;
    *reinterpret_cast<uint32_t*>(child_scope + 0x2E) = 0x2D;
    *reinterpret_cast<uint16_t*>(child_scope + 0x32) = 0;

    if (plan->rest_cnt > 0) {
        if (plan->rest_needs_batch_flush) eu4_accel::FlushPendingBatchesIfAny();
        for (uint32_t r = 0; r < plan->rest_cnt; ++r) {
            void* rt = plan->rest_trigs[r];
            FnTrigEval fn = plan->rest_fns[r];
            if (!fn) {
                auto* vtbl = *reinterpret_cast<void* const* const*>(rt);
                fn = reinterpret_cast<FnTrigEval>(vtbl[0x30 / 8]);
            }
            if (!fn(rt, child_scope, 0, 0)) return false;
        }
    }

    ++local_exec;
    eu4_accel::ExecutePreparedBlock(prep_blk, eff_void, child_scope, arg3);

    if (any_cross) {
        for (uint32_t f = 0; f < plan->filter_cnt; ++f) {
            if (plan->filters[f].is_cross_scope && cross_valid[f] && cross_tbl[f] && cross_cv[f]) {
                resolved_rhs[f] = eu4_accel::ReadFlatVar(cross_tbl[f], cross_cv[f], plan->filters[f].lhs_id);
            }
        }
    }
    return true;
}

void __fastcall DetourEveryProvEff(void* eff_void, void* parent_scope, uint64_t arg3, uint64_t a4) {
    ++g_every_prov_calls;
    if (!g_cfg.loop_prefilter || eu4_accel::IsVerifyMode() || !eff_void || !parent_scope ||
        eu4_accel::GetLocalVarDepthFast() > 0) {
        g_orig_every_prov(eff_void, parent_scope, arg3, a4);
        return;
    }

    auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
    int32_t lim_cnt = *reinterpret_cast<const int32_t*>(eff + 0x4C);
    EveryProvPlan* plan = GetOrBuildPlan(eff_void);
    if (lim_cnt > 0 && (!plan || !plan->usable)) {
        g_orig_every_prov(eff_void, parent_scope, arg3, a4);
        return;
    }
    if (plan && plan->custom_formula && plan->custom_formula(eff_void, parent_scope, arg3)) {
        ++g_formula_hits;
        return;
    }

    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) { g_orig_every_prov(eff_void, parent_scope, arg3, a4); return; }
    auto* all_provs = *reinterpret_cast<uint8_t* const* const*>(gs + eu4::OFF_GameState_AllProvs);
    int32_t prov_cnt = *reinterpret_cast<const int32_t*>(gs + eu4::OFF_GameState_AllProvCnt);
    if (!all_provs || prov_cnt <= 0) return;

    alignas(16) uint8_t child_scope[0x100] = {};
    g_fn_scope_ctor(child_scope, nullptr, parent_scope);

    int32_t resolved_rhs[4] = {};
    eu4_accel::FlatTable* cross_tbl[4] = {};
    void* cross_cv[4] = {};
    bool cross_valid[4] = {};
    bool any_cross = false;

    if (plan && plan->filter_cnt > 0) {
        for (uint32_t f = 0; f < plan->filter_cnt; ++f) {
            const VarFilter& vf = plan->filters[f];
            if (vf.is_cross_scope) {
                if (!ResolveFilterCrossScope(vf, child_scope, cross_tbl[f], cross_cv[f], resolved_rhs[f], cross_valid[f])) {
                    DestroyScopeFast(child_scope);
                    g_orig_every_prov(eff_void, parent_scope, arg3, a4);
                    return;
                }
                any_cross = true;
            } else {
                resolved_rhs[f] = vf.imm_rhs;
            }
        }
    }

    ++g_every_prov_fast_calls;
    eu4_accel::CompiledBlock* prep_blk = eu4_accel::PrepareCompoundBlock(eff_void);
    uint8_t par_tier = 4;
    uintptr_t par_blocker = 0;
    uint32_t par_ops = 0;
    if (plan) {
        if (plan->par_tier == 0xFFu) {
            plan->par_tier = eu4_accel::ClassifyLoopBlockPurity(eff_void, prep_blk, plan->par_blocker, plan->par_ops);
        }
        if (!plan->oreg_checked) {
            eu4_accel::AnalyzeOuterRegionLoop(eff_void, plan->oreg);
            plan->oreg_checked = true;
        }
        par_tier = plan->par_tier;
        par_blocker = plan->par_blocker;
        par_ops = plan->par_ops;
    } else {
        par_tier = eu4_accel::ClassifyLoopBlockPurity(eff_void, prep_blk, par_blocker, par_ops);
    }

    const bool log_bench = eu4_accel::IsLogBenchEnabled();
    LARGE_INTEGER cq0{}, cq1{};
    if (log_bench) QueryPerformanceCounter(&cq0);
    uint64_t l_scan = 0, l_skip_v = 0, l_skip_f = 0, l_exec = 0;
    bool oreg_disjoint = false;
    bool batch_active = eu4_accel::EnterBatchScope();

    if (plan && plan->oreg.has_region && plan->oreg.tier == 0 && !any_cross) {
        thread_local std::vector<int32_t> tl_reg_pids;
        tl_reg_pids.clear();
        if (lim_cnt == 0) {
            for (int32_t i = 0; i < prov_cnt; ++i) {
                uint8_t* p = all_provs[i];
                const uint8_t* info = *reinterpret_cast<const uint8_t* const*>(p + 0x28);
                if (!info || (info[0x228] & 8) == 0) continue;
                int32_t pid = *reinterpret_cast<const int32_t*>(p + 0x20);
                if (pid > 0) tl_reg_pids.push_back(pid);
            }
            l_scan = tl_reg_pids.size();
        } else if (plan->flag_cnt >= 1 && prov_cnt <= static_cast<int32_t>(kMaxAllProvBits)) {
            ++g_every_prov_indexed_calls;
            FlagBitset* bsets[4] = {};
            uint32_t nwords = static_cast<uint32_t>((prov_cnt + 63) >> 6);
            for (uint32_t fi = 0; fi < plan->flag_cnt; ++fi) {
                bsets[fi] = GetOrBuildFlagBitset(plan->flag_ids[fi], all_provs, prov_cnt);
            }
            for (uint32_t w = 0; w < nwords; ++w) {
                uint64_t mask = bsets[0]->words[w].load(std::memory_order_acquire);
                for (uint32_t fi = 1; fi < plan->flag_cnt; ++fi) {
                    mask &= bsets[fi]->words[w].load(std::memory_order_acquire);
                }
                while (mask) {
                    unsigned long bit = 0;
                    _BitScanForward64(&bit, mask);
                    mask &= (mask - 1);
                    int32_t idx = static_cast<int32_t>((w << 6) | static_cast<uint32_t>(bit));
                    if (idx >= prov_cnt) break;
                    uint8_t* p = all_provs[idx];
                    const uint8_t* info = *reinterpret_cast<const uint8_t* const*>(p + 0x28);
                    if (!info || (info[0x228] & 8) == 0) continue;
                    int32_t pid = *reinterpret_cast<const int32_t*>(p + 0x20);
                    bool flags_ok = true;
                    for (uint32_t fi = 0; fi < plan->flag_cnt; ++fi) {
                        if (!eu4_accel::HasProvinceFlagFast(pid, plan->flag_ids[fi])) {
                            bsets[fi]->words[w].fetch_and(~(1ULL << bit), std::memory_order_relaxed);
                            ++g_flag_index_self_heals;
                            flags_ok = false;
                            break;
                        }
                    }
                    if (!flags_ok) continue;
                    if (TestProvinceFiltersOnly(plan, child_scope, pid, resolved_rhs, false, l_scan, l_skip_v, l_skip_f)) {
                        tl_reg_pids.push_back(pid);
                    }
                }
            }
            if (static_cast<uint64_t>(prov_cnt) > l_scan) {
                g_provs_avoided_by_index.fetch_add(static_cast<uint64_t>(prov_cnt) - l_scan, std::memory_order_relaxed);
            }
        } else {
            for (int32_t i = 0; i < prov_cnt; ++i) {
                uint8_t* p = all_provs[i];
                const uint8_t* info = *reinterpret_cast<const uint8_t* const*>(p + 0x28);
                if (!info || (info[0x228] & 8) == 0) continue;
                int32_t pid = *reinterpret_cast<const int32_t*>(p + 0x20);
                if (TestProvinceFiltersOnly(plan, child_scope, pid, resolved_rhs, true, l_scan, l_skip_v, l_skip_f)) {
                    tl_reg_pids.push_back(pid);
                }
            }
        }
        l_exec = tl_reg_pids.size();
        if (!tl_reg_pids.empty()) {
            if (!eu4_accel::TryExecuteParallelDisjointRegions(
                    eff_void, prep_blk, tl_reg_pids.data(), static_cast<uint32_t>(tl_reg_pids.size()),
                    child_scope, arg3, oreg_disjoint)) {
                // Overlapping regions fallback: MUST re-evaluate limit per province to preserve 1-pass vanilla semantics!
                l_exec = 0;
                uint64_t dummy_scan = 0;
                for (int32_t pid : tl_reg_pids) {
                    if (lim_cnt > 0 && !TestProvinceFiltersOnly(plan, child_scope, pid, resolved_rhs, true, dummy_scan, l_skip_v, l_skip_f)) {
                        continue;
                    }
                    *reinterpret_cast<int32_t*>(child_scope + 0x28) = pid;
                    *reinterpret_cast<uint16_t*>(child_scope + 0x2C) = 0x2D2D;
                    *reinterpret_cast<uint32_t*>(child_scope + 0x2E) = 0x2D;
                    *reinterpret_cast<uint16_t*>(child_scope + 0x32) = 0;
                    eu4_accel::ExecutePreparedBlock(prep_blk, eff_void, child_scope, arg3);
                    ++l_exec;
                }
            }
        }
    } else if (lim_cnt == 0) {
        if (par_tier == 0 && prep_blk && prov_cnt >= 128) {
            thread_local std::vector<int32_t> tl_par_pids;
            tl_par_pids.clear();
            for (int32_t i = 0; i < prov_cnt; ++i) {
                uint8_t* p = all_provs[i];
                const uint8_t* info = *reinterpret_cast<const uint8_t* const*>(p + 0x28);
                if (!info || (info[0x228] & 8) == 0) continue;
                int32_t pid = *reinterpret_cast<const int32_t*>(p + 0x20);
                if (pid > 0) tl_par_pids.push_back(pid);
            }
            l_scan = tl_par_pids.size();
            l_exec = tl_par_pids.size();
            RunPureProvList(eff_void, prep_blk, par_tier, tl_par_pids.data(),
                            static_cast<uint32_t>(tl_par_pids.size()), child_scope, arg3);
        } else {
            for (int32_t i = 0; i < prov_cnt; ++i) {
                uint8_t* p = all_provs[i];
                const uint8_t* info = *reinterpret_cast<const uint8_t* const*>(p + 0x28);
                if (!info || (info[0x228] & 8) == 0) continue;
                int32_t pid = *reinterpret_cast<const int32_t*>(p + 0x20);
                ++l_scan;
                *reinterpret_cast<int32_t*>(child_scope + 0x28) = pid;
                *reinterpret_cast<uint16_t*>(child_scope + 0x2C) = 0x2D2D;
                *reinterpret_cast<uint32_t*>(child_scope + 0x2E) = 0x2D;
                *reinterpret_cast<uint16_t*>(child_scope + 0x32) = 0;
                ++l_exec;
                eu4_accel::ExecutePreparedBlock(prep_blk, eff_void, child_scope, arg3);
            }
        }
    } else if (plan->flag_cnt >= 1 && prov_cnt <= static_cast<int32_t>(kMaxAllProvBits)) {
        ++g_every_prov_indexed_calls;
        FlagBitset* bsets[4] = {};
        uint32_t nwords = static_cast<uint32_t>((prov_cnt + 63) >> 6);
        for (uint32_t fi = 0; fi < plan->flag_cnt; ++fi) {
            bsets[fi] = GetOrBuildFlagBitset(plan->flag_ids[fi], all_provs, prov_cnt);
        }

        uint64_t local_heals = 0;
        for (uint32_t w = 0; w < nwords; ++w) {

            uint32_t bit_cursor = 0;
            for (;;) {
                uint64_t mask = bsets[0]->words[w].load(std::memory_order_acquire);
                for (uint32_t fi = 1; fi < plan->flag_cnt; ++fi) {
                    mask &= bsets[fi]->words[w].load(std::memory_order_acquire);
                }
                if (bit_cursor > 0) {
                    if (bit_cursor >= 64) break;
                    mask &= (~0ULL << bit_cursor);
                }
                if (!mask) break;

                unsigned long bit = 0;
                _BitScanForward64(&bit, mask);
                bit_cursor = static_cast<uint32_t>(bit) + 1;

                int32_t idx = static_cast<int32_t>((w << 6) | static_cast<uint32_t>(bit));
                if (idx >= prov_cnt) break;

                uint8_t* p = all_provs[idx];
                // Check (info[0x228] & 8) live since colonization toggles it dynamically.
                const uint8_t* info = *reinterpret_cast<const uint8_t* const*>(p + 0x28);
                if (!info || (info[0x228] & 8) == 0) continue;
                int32_t pid = *reinterpret_cast<const int32_t*>(p + 0x20);

                bool flags_ok = true;
                for (uint32_t fi = 0; fi < plan->flag_cnt; ++fi) {
                    if (!eu4_accel::HasProvinceFlagFast(pid, plan->flag_ids[fi])) {
                        bsets[fi]->words[w].fetch_and(~(1ULL << bit), std::memory_order_relaxed);
                        ++local_heals;
                        flags_ok = false;
                        break;
                    }
                }
                if (!flags_ok) continue;

                TestAndRunProvince(eff_void, prep_blk, plan, child_scope, pid, arg3,
                                   resolved_rhs, cross_tbl, cross_cv, cross_valid, any_cross,
                                   false,
                                   l_scan, l_skip_v, l_skip_f, l_exec);
            }
        }

        if (static_cast<uint64_t>(prov_cnt) > l_scan) {
            g_provs_avoided_by_index.fetch_add(static_cast<uint64_t>(prov_cnt) - l_scan, std::memory_order_relaxed);
        }
        if (local_heals) g_flag_index_self_heals.fetch_add(local_heals, std::memory_order_relaxed);
    } else if (plan->body_or_flag_cnt >= 1 && prov_cnt <= static_cast<int32_t>(kMaxAllProvBits)) {
        ++g_every_prov_indexed_calls;
        FlagBitset* bsets[8] = {};
        uint32_t nwords = static_cast<uint32_t>((prov_cnt + 63) >> 6);
        for (uint32_t fi = 0; fi < plan->body_or_flag_cnt; ++fi) {
            bsets[fi] = GetOrBuildFlagBitset(plan->body_or_flag_ids[fi], all_provs, prov_cnt);
        }
        uint64_t local_heals = 0;
        for (uint32_t w = 0; w < nwords; ++w) {
            uint32_t bit_cursor = 0;
            for (;;) {
                uint64_t mask = 0ULL;
                for (uint32_t fi = 0; fi < plan->body_or_flag_cnt; ++fi) {
                    mask |= bsets[fi]->words[w].load(std::memory_order_acquire);
                }
                if (bit_cursor > 0) {
                    if (bit_cursor >= 64) break;
                    mask &= (~0ULL << bit_cursor);
                }
                if (!mask) break;
                unsigned long bit = 0;
                _BitScanForward64(&bit, mask);
                bit_cursor = static_cast<uint32_t>(bit) + 1;
                int32_t idx = static_cast<int32_t>((w << 6) | static_cast<uint32_t>(bit));
                if (idx >= prov_cnt) break;
                uint8_t* p = all_provs[idx];
                const uint8_t* info = *reinterpret_cast<const uint8_t* const*>(p + 0x28);
                if (!info || (info[0x228] & 8) == 0) continue;
                int32_t pid = *reinterpret_cast<const int32_t*>(p + 0x20);
                bool any_flag = false;
                for (uint32_t fi = 0; fi < plan->body_or_flag_cnt; ++fi) {
                    if (eu4_accel::HasProvinceFlagFast(pid, plan->body_or_flag_ids[fi])) {
                        any_flag = true;
                        break;
                    }
                    if (bsets[fi]->words[w].load(std::memory_order_relaxed) & (1ULL << bit)) {
                        bsets[fi]->words[w].fetch_and(~(1ULL << bit), std::memory_order_relaxed);
                        ++local_heals;
                    }
                }
                if (!any_flag) continue;
                TestAndRunProvince(eff_void, prep_blk, plan, child_scope, pid, arg3,
                                   resolved_rhs, cross_tbl, cross_cv, cross_valid, any_cross,
                                   true, l_scan, l_skip_v, l_skip_f, l_exec);
            }
        }
        if (static_cast<uint64_t>(prov_cnt) > l_scan) {
            g_provs_avoided_by_index.fetch_add(static_cast<uint64_t>(prov_cnt) - l_scan, std::memory_order_relaxed);
        }
        if (local_heals) g_flag_index_self_heals.fetch_add(local_heals, std::memory_order_relaxed);
    } else if (par_tier == 0 && prep_blk && !any_cross && plan && !plan->rest_needs_batch_flush && prov_cnt >= 128) {
        thread_local std::vector<int32_t> tl_filt_pids;
        tl_filt_pids.clear();
        for (int32_t i = 0; i < prov_cnt; ++i) {
            uint8_t* p = all_provs[i];
            const uint8_t* info = *reinterpret_cast<const uint8_t* const*>(p + 0x28);
            if (!info || (info[0x228] & 8) == 0) continue;
            int32_t pid = *reinterpret_cast<const int32_t*>(p + 0x20);
            if (TestProvinceFiltersOnly(plan, child_scope, pid, resolved_rhs, true, l_scan, l_skip_v, l_skip_f)) {
                tl_filt_pids.push_back(pid);
            }
        }
        l_exec = tl_filt_pids.size();
        if (!tl_filt_pids.empty()) {
            RunPureProvList(eff_void, prep_blk, par_tier, tl_filt_pids.data(),
                            static_cast<uint32_t>(tl_filt_pids.size()), child_scope, arg3);
        }
    } else {
        for (int32_t i = 0; i < prov_cnt; ++i) {
            uint8_t* p = all_provs[i];
            const uint8_t* info = p ? *reinterpret_cast<const uint8_t* const*>(p + 0x28) : nullptr;
            if (!info || (info[0x228] & 8) == 0) continue;
            int32_t pid = *reinterpret_cast<const int32_t*>(p + 0x20);
            TestAndRunProvince(eff_void, prep_blk, plan, child_scope, pid, arg3,
                               resolved_rhs, cross_tbl, cross_cv, cross_valid, any_cross,
                               true, l_scan, l_skip_v, l_skip_f, l_exec);
        }
    }

    eu4_accel::LeaveBatchScope(batch_active);
    if (log_bench) {
        QueryPerformanceCounter(&cq1);
        int64_t dt_qpc = cq1.QuadPart - cq0.QuadPart;
        eu4_accel::RecordLoopParallelCensus(par_tier, l_exec, l_exec * par_ops, dt_qpc, par_blocker);
        if (plan && plan->oreg.has_region) {
            eu4_accel::RecordOuterRegionAudit(plan->oreg, l_exec, oreg_disjoint, dt_qpc);
        }
    }
    DestroyScopeFast(child_scope);
    g_provs_scanned += l_scan;
    g_provs_skipped_var += l_skip_v;
    g_provs_skipped_flag += l_skip_f;
    g_provs_body_exec += l_exec;
}

void __fastcall DetourProvGroupEff(void* eff_void, void* parent_scope, uint64_t arg3, uint64_t a4) {
    ++g_prov_group_calls;
    if (!g_cfg.loop_prefilter || eu4_accel::IsVerifyMode() || !eff_void || !parent_scope ||
        eu4_accel::GetLocalVarDepthFast() > 0) {
        g_orig_prov_group(eff_void, parent_scope, arg3, a4);
        return;
    }

    auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
    if (*reinterpret_cast<const int32_t*>(eff + 0xB4) != 0) {
        g_orig_prov_group(eff_void, parent_scope, arg3, a4);
        return;
    }

    int32_t lim_cnt = *reinterpret_cast<const int32_t*>(eff + 0x4C);
    EveryProvPlan* plan = GetOrBuildPlan(eff_void);
    if (lim_cnt > 0 && (!plan || !plan->usable)) {
        g_orig_prov_group(eff_void, parent_scope, arg3, a4);
        return;
    }
    if (plan && plan->custom_formula && plan->custom_formula(eff_void, parent_scope, arg3)) {
        ++g_formula_hits;
        return;
    }

    const uint8_t* pgroup = *reinterpret_cast<const uint8_t* const*>(eff + 0xB8);
    if (!pgroup) return;
    const int32_t* pids = *reinterpret_cast<const int32_t* const*>(pgroup + 0x18);
    int32_t pid_cnt = *reinterpret_cast<const int32_t*>(pgroup + 0x24);
    if (!pids || pid_cnt <= 0) return;

    alignas(16) uint8_t child_scope[0x100] = {};
    g_fn_scope_ctor(child_scope, nullptr, parent_scope);

    int32_t resolved_rhs[4] = {};
    eu4_accel::FlatTable* cross_tbl[4] = {};
    void* cross_cv[4] = {};
    bool cross_valid[4] = {};
    bool any_cross = false;

    if (plan && plan->filter_cnt > 0) {
        for (uint32_t f = 0; f < plan->filter_cnt; ++f) {
            const VarFilter& vf = plan->filters[f];
            if (vf.is_cross_scope) {
                if (!ResolveFilterCrossScope(vf, child_scope, cross_tbl[f], cross_cv[f], resolved_rhs[f], cross_valid[f])) {
                    DestroyScopeFast(child_scope);
                    g_orig_prov_group(eff_void, parent_scope, arg3, a4);
                    return;
                }
                any_cross = true;
            } else {
                resolved_rhs[f] = vf.imm_rhs;
            }
        }
    }

    ++g_prov_group_fast_calls;
    eu4_accel::CompiledBlock* prep_blk = eu4_accel::PrepareCompoundBlock(eff_void);
    uint8_t par_tier = 4;
    uintptr_t par_blocker = 0;
    uint32_t par_ops = 0;
    if (plan) {
        if (plan->par_tier == 0xFFu) {
            plan->par_tier = eu4_accel::ClassifyLoopBlockPurity(eff_void, prep_blk, plan->par_blocker, plan->par_ops);
        }
        if (!plan->oreg_checked) {
            eu4_accel::AnalyzeOuterRegionLoop(eff_void, plan->oreg);
            plan->oreg_checked = true;
        }
        par_tier = plan->par_tier;
        par_blocker = plan->par_blocker;
        par_ops = plan->par_ops;
    } else {
        par_tier = eu4_accel::ClassifyLoopBlockPurity(eff_void, prep_blk, par_blocker, par_ops);
    }

    const bool log_bench = eu4_accel::IsLogBenchEnabled();
    LARGE_INTEGER cq0{}, cq1{};
    if (log_bench) QueryPerformanceCounter(&cq0);
    uint64_t l_scan = 0, l_skip_v = 0, l_skip_f = 0, l_exec = 0;
    bool oreg_disjoint = false;
    bool batch_active = eu4_accel::EnterBatchScope();

    if (plan && plan->oreg.has_region && plan->oreg.tier == 0 && !any_cross) {
        thread_local std::vector<int32_t> tl_reg_pids;
        tl_reg_pids.clear();
        for (int32_t i = 0; i < pid_cnt; ++i) {
            int32_t pid = pids[i];
            if (pid <= 0) continue;
            if (lim_cnt == 0) { ++l_scan; tl_reg_pids.push_back(pid); }
            else if (TestProvinceFiltersOnly(plan, child_scope, pid, resolved_rhs, true, l_scan, l_skip_v, l_skip_f)) {
                tl_reg_pids.push_back(pid);
            }
        }
        l_exec = tl_reg_pids.size();
        if (!tl_reg_pids.empty()) {
            if (!eu4_accel::TryExecuteParallelDisjointRegions(
                    eff_void, prep_blk, tl_reg_pids.data(), static_cast<uint32_t>(tl_reg_pids.size()),
                    child_scope, arg3, oreg_disjoint)) {
                // Overlapping regions fallback: MUST re-evaluate limit per province to preserve 1-pass vanilla semantics!
                l_exec = 0;
                uint64_t dummy_scan = 0;
                for (int32_t pid : tl_reg_pids) {
                    if (lim_cnt > 0 && !TestProvinceFiltersOnly(plan, child_scope, pid, resolved_rhs, true, dummy_scan, l_skip_v, l_skip_f)) {
                        continue;
                    }
                    *reinterpret_cast<int32_t*>(child_scope + 0x28) = pid;
                    *reinterpret_cast<uint16_t*>(child_scope + 0x2C) = 0x2D2D;
                    *reinterpret_cast<uint32_t*>(child_scope + 0x2E) = 0x2D;
                    *reinterpret_cast<uint16_t*>(child_scope + 0x32) = 0;
                    eu4_accel::ExecutePreparedBlock(prep_blk, eff_void, child_scope, arg3);
                    ++l_exec;
                }
            }
        }
    } else if (lim_cnt == 0) {
        for (int32_t i = 0; i < pid_cnt; ++i) {
            int32_t pid = pids[i];
            if (pid <= 0) continue;
            ++l_scan;
            *reinterpret_cast<int32_t*>(child_scope + 0x28) = pid;
            *reinterpret_cast<uint16_t*>(child_scope + 0x2C) = 0x2D2D;
            *reinterpret_cast<uint32_t*>(child_scope + 0x2E) = 0x2D;
            *reinterpret_cast<uint16_t*>(child_scope + 0x32) = 0;
            ++l_exec;
            eu4_accel::ExecutePreparedBlock(prep_blk, eff_void, child_scope, arg3);
        }
    } else {
        for (int32_t i = 0; i < pid_cnt; ++i) {
            int32_t pid = pids[i];
            if (pid <= 0) continue;
            TestAndRunProvince(eff_void, prep_blk, plan, child_scope, pid, arg3,
                               resolved_rhs, cross_tbl, cross_cv, cross_valid, any_cross,
                               true, l_scan, l_skip_v, l_skip_f, l_exec);
        }
    }

    eu4_accel::LeaveBatchScope(batch_active);
    if (log_bench) {
        QueryPerformanceCounter(&cq1);
        int64_t dt_qpc = cq1.QuadPart - cq0.QuadPart;
        eu4_accel::RecordLoopParallelCensus(par_tier, l_exec, l_exec * par_ops, dt_qpc, par_blocker);
        if (plan && plan->oreg.has_region) {
            eu4_accel::RecordOuterRegionAudit(plan->oreg, l_exec, oreg_disjoint, dt_qpc);
        }
    }
    DestroyScopeFast(child_scope);
    g_provs_scanned += l_scan;
    g_provs_skipped_var += l_skip_v;
    g_provs_skipped_flag += l_skip_f;
    g_provs_body_exec += l_exec;
}

void __fastcall DetourEveryOwnedProvEff(void* eff_void, void* parent_scope, uint64_t arg3, uint64_t a4) {
    ++g_every_owned_calls;
    if (!g_cfg.loop_prefilter || eu4_accel::IsVerifyMode() || !eff_void || !parent_scope ||
        eu4_accel::GetLocalVarDepthFast() > 0) {
        g_orig_every_owned(eff_void, parent_scope, arg3, a4);
        return;
    }

    auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
    int32_t lim_cnt = *reinterpret_cast<const int32_t*>(eff + 0x4C);
    EveryProvPlan* plan = (lim_cnt > 0) ? GetOrBuildPlan(eff_void) : nullptr;
    if (lim_cnt > 0 && (!plan || !plan->usable)) {
        g_orig_every_owned(eff_void, parent_scope, arg3, a4);
        return;
    }

    auto* psc = reinterpret_cast<const uint8_t*>(parent_scope);
    uint32_t off = (psc[0x4B] != 0) ? 0x44u : 0x2Cu;
    uint64_t tag = *reinterpret_cast<const uint64_t*>(psc + off);
    if ((tag >> 56) == 0) {
        g_orig_every_owned(eff_void, parent_scope, arg3, a4);
        return;
    }
    int16_t cid = static_cast<int16_t>(tag >> 32);
    uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
    if (!cm || cid < 0) { g_orig_every_owned(eff_void, parent_scope, arg3, a4); return; }
    int32_t ctry_cnt = *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C);
    if (cid >= ctry_cnt) { g_orig_every_owned(eff_void, parent_scope, arg3, a4); return; }
    const auto* carr = *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array);
    if (!carr || !carr[cid]) return;
    const auto* country = reinterpret_cast<const uint8_t*>(carr[cid]);
    const int32_t* raw_pids = *reinterpret_cast<const int32_t* const*>(country + eu4::OFF_Country_OwnedProvs + 0x08);
    int32_t cnt = *reinterpret_cast<const int32_t*>(country + eu4::OFF_Country_OwnedProvs + 0x14);
    if (!raw_pids || cnt <= 0) return;

    int32_t stack_buf[256];
    std::vector<int32_t> heap_buf;
    const int32_t* pids = stack_buf;
    if (cnt <= 256) {
        memcpy(stack_buf, raw_pids, static_cast<size_t>(cnt) * sizeof(int32_t));
    } else {
        heap_buf.assign(raw_pids, raw_pids + cnt);
        pids = heap_buf.data();
    }

    alignas(16) uint8_t child_scope[0x100] = {};
    g_fn_scope_ctor(child_scope, nullptr, parent_scope);

    int32_t resolved_rhs[4] = {};
    eu4_accel::FlatTable* cross_tbl[4] = {};
    void* cross_cv[4] = {};
    bool cross_valid[4] = {};
    bool any_cross = false;

    if (plan && plan->filter_cnt > 0) {
        for (uint32_t f = 0; f < plan->filter_cnt; ++f) {
            const VarFilter& vf = plan->filters[f];
            if (vf.is_cross_scope) {
                if (!ResolveFilterCrossScope(vf, child_scope, cross_tbl[f], cross_cv[f], resolved_rhs[f], cross_valid[f])) {
                    g_fn_scope_dtor(child_scope);
                    g_orig_every_owned(eff_void, parent_scope, arg3, a4);
                    return;
                }
                any_cross = true;
            } else {
                resolved_rhs[f] = vf.imm_rhs;
            }
        }
    }

    ++g_every_owned_fast_calls;
    eu4_accel::CompiledBlock* prep_blk = eu4_accel::PrepareCompoundBlock(eff_void);
    uint8_t par_tier = 4;
    uintptr_t par_blocker = 0;
    uint32_t par_ops = 0;
    if (plan) {
        if (plan->par_tier == 0xFFu) {
            plan->par_tier = eu4_accel::ClassifyLoopBlockPurity(eff_void, prep_blk, plan->par_blocker, plan->par_ops);
        }
        if (!plan->oreg_checked) {
            eu4_accel::AnalyzeOuterRegionLoop(eff_void, plan->oreg);
            plan->oreg_checked = true;
        }
        par_tier = plan->par_tier;
        par_blocker = plan->par_blocker;
        par_ops = plan->par_ops;
    } else {
        par_tier = eu4_accel::ClassifyLoopBlockPurity(eff_void, prep_blk, par_blocker, par_ops);
    }

    const bool log_bench = eu4_accel::IsLogBenchEnabled();
    LARGE_INTEGER cq0{}, cq1{};
    if (log_bench) QueryPerformanceCounter(&cq0);
    uint64_t l_scan = 0, l_skip_v = 0, l_skip_f = 0, l_exec = 0;
    bool oreg_disjoint = false;
    bool batch_active = eu4_accel::EnterBatchScope();

    if (lim_cnt == 0) {

        for (int32_t i = 0; i < cnt; ++i) {
            int32_t pid = pids[i];
            if (pid <= 0) continue;
            ++l_scan;
            *reinterpret_cast<int32_t*>(child_scope + 0x28) = pid;
            *reinterpret_cast<uint16_t*>(child_scope + 0x2C) = 0x2D2D;
            *reinterpret_cast<uint32_t*>(child_scope + 0x2E) = 0x2D;
            *reinterpret_cast<uint16_t*>(child_scope + 0x32) = 0;
            ++l_exec;
            eu4_accel::ExecutePreparedBlock(prep_blk, eff_void, child_scope, arg3);
        }
    } else {
        for (int32_t i = 0; i < cnt; ++i) {
            int32_t pid = pids[i];
            if (pid <= 0) continue;
            TestAndRunProvince(eff_void, prep_blk, plan, child_scope, pid, arg3,
                               resolved_rhs, cross_tbl, cross_cv, cross_valid, any_cross,
                               true, l_scan, l_skip_v, l_skip_f, l_exec);
        }
    }

    eu4_accel::LeaveBatchScope(batch_active);
    if (log_bench) {
        QueryPerformanceCounter(&cq1);
        int64_t dt_qpc = cq1.QuadPart - cq0.QuadPart;
        eu4_accel::RecordLoopParallelCensus(par_tier, l_exec, l_exec * par_ops, dt_qpc, par_blocker);
        if (plan && plan->oreg.has_region) {
            eu4_accel::RecordOuterRegionAudit(plan->oreg, l_exec, oreg_disjoint, dt_qpc);
        }
    }
    DestroyScopeFast(child_scope);
    g_provs_scanned += l_scan;
    g_provs_skipped_var += l_skip_v;
    g_provs_skipped_flag += l_skip_f;
    g_provs_body_exec += l_exec;
}

void __fastcall DetourProvGroup2Eff(void* eff_void, void* parent_scope, uint64_t arg3, uint64_t a4) {
    ++g_prov_group2_calls;
    if (!g_cfg.loop_prefilter || eu4_accel::IsVerifyMode() || !eff_void || !parent_scope ||
        eu4_accel::GetLocalVarDepthFast() > 0) {
        g_orig_prov_group2(eff_void, parent_scope, arg3, a4);
        return;
    }

    auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
    if (*reinterpret_cast<const int32_t*>(eff + 0xB4) != 0) {
        g_orig_prov_group2(eff_void, parent_scope, arg3, a4);
        return;
    }

    EveryProvPlan* plan = GetOrBuildPlan(eff_void);
    int32_t lim_cnt = *reinterpret_cast<const int32_t*>(eff + 0x4C);
    if (lim_cnt > 0 && (!plan || !plan->usable)) {
        g_orig_prov_group2(eff_void, parent_scope, arg3, a4);
        return;
    }

    const uint8_t* pgroup = nullptr;
    if (plan && plan->pgroup_cached) {
        pgroup = plan->cached_pgroup;
    } else {
        void* mgr = *reinterpret_cast<void* const*>(g_eu4_base + eu4::RVA_g_ProvGroupMgr);
        if (!mgr) { g_orig_prov_group2(eff_void, parent_scope, arg3, a4); return; }
        pgroup = g_fn_lookup_prov_group(mgr, eff + 0xB8);
        if (plan) {
            plan->cached_pgroup = pgroup;
            plan->pgroup_cached = true;
        }
    }
    if (!pgroup) { g_orig_prov_group2(eff_void, parent_scope, arg3, a4); return; }

    const int32_t* beg = *reinterpret_cast<const int32_t* const*>(pgroup + 0x10);
    const int32_t* end = *reinterpret_cast<const int32_t* const*>(pgroup + 0x18);
    ptrdiff_t cnt = end - beg;
    if (!beg || cnt <= 0) return;
    if (cnt > 16384) { g_orig_prov_group2(eff_void, parent_scope, arg3, a4); return; }

    alignas(16) uint8_t child_scope[0x100] = {};
    g_fn_scope_ctor(child_scope, nullptr, parent_scope);

    int32_t resolved_rhs[4] = {};
    eu4_accel::FlatTable* cross_tbl[4] = {};
    void* cross_cv[4] = {};
    bool cross_valid[4] = {};
    bool any_cross = false;

    if (plan && plan->filter_cnt > 0) {
        for (uint32_t f = 0; f < plan->filter_cnt; ++f) {
            const VarFilter& vf = plan->filters[f];
            if (vf.is_cross_scope) {
                if (!ResolveFilterCrossScope(vf, child_scope, cross_tbl[f], cross_cv[f], resolved_rhs[f], cross_valid[f])) {
                    DestroyScopeFast(child_scope);
                    g_orig_prov_group2(eff_void, parent_scope, arg3, a4);
                    return;
                }
                any_cross = true;
            } else {
                resolved_rhs[f] = vf.imm_rhs;
            }
        }
    }

    ++g_prov_group2_fast_calls;
    eu4_accel::CompiledBlock* prep_blk = eu4_accel::PrepareCompoundBlock(eff_void);
    uint8_t par_tier = 4;
    uintptr_t par_blocker = 0;
    uint32_t par_ops = 0;
    if (plan) {
        if (plan->par_tier == 0xFFu) {
            plan->par_tier = eu4_accel::ClassifyLoopBlockPurity(eff_void, prep_blk, plan->par_blocker, plan->par_ops);
        }
        if (!plan->oreg_checked) {
            eu4_accel::AnalyzeOuterRegionLoop(eff_void, plan->oreg);
            plan->oreg_checked = true;
        }
        par_tier = plan->par_tier;
        par_blocker = plan->par_blocker;
        par_ops = plan->par_ops;
    } else {
        par_tier = eu4_accel::ClassifyLoopBlockPurity(eff_void, prep_blk, par_blocker, par_ops);
    }

    const bool log_bench = eu4_accel::IsLogBenchEnabled();
    LARGE_INTEGER cq0{}, cq1{};
    if (log_bench) QueryPerformanceCounter(&cq0);
    uint64_t l_scan = 0, l_skip_v = 0, l_skip_f = 0, l_exec = 0;
    bool oreg_disjoint = false;
    bool batch_active = eu4_accel::EnterBatchScope();

    if (plan && plan->oreg.has_region && plan->oreg.tier == 0 && !any_cross) {
        thread_local std::vector<int32_t> tl_reg_pids;
        tl_reg_pids.clear();
        for (ptrdiff_t i = 0; i < cnt; ++i) {
            int32_t pid = beg[i];
            if (pid <= 0) continue;
            if (lim_cnt == 0) { ++l_scan; tl_reg_pids.push_back(pid); }
            else if (TestProvinceFiltersOnly(plan, child_scope, pid, resolved_rhs, true, l_scan, l_skip_v, l_skip_f)) {
                tl_reg_pids.push_back(pid);
            }
        }
        l_exec = tl_reg_pids.size();
        if (!tl_reg_pids.empty()) {
            if (!eu4_accel::TryExecuteParallelDisjointRegions(
                    eff_void, prep_blk, tl_reg_pids.data(), static_cast<uint32_t>(tl_reg_pids.size()),
                    child_scope, arg3, oreg_disjoint)) {
                // Overlapping regions fallback: MUST re-evaluate limit per province to preserve 1-pass vanilla semantics!
                l_exec = 0;
                uint64_t dummy_scan = 0;
                for (int32_t pid : tl_reg_pids) {
                    if (lim_cnt > 0 && !TestProvinceFiltersOnly(plan, child_scope, pid, resolved_rhs, true, dummy_scan, l_skip_v, l_skip_f)) {
                        continue;
                    }
                    *reinterpret_cast<int32_t*>(child_scope + 0x28) = pid;
                    *reinterpret_cast<uint16_t*>(child_scope + 0x2C) = 0x2D2D;
                    *reinterpret_cast<uint32_t*>(child_scope + 0x2E) = 0x2D;
                    *reinterpret_cast<uint16_t*>(child_scope + 0x32) = 0;
                    eu4_accel::ExecutePreparedBlock(prep_blk, eff_void, child_scope, arg3);
                    ++l_exec;
                }
            }
        }
    } else if (lim_cnt == 0) {
        if (par_tier == 0 && prep_blk && cnt >= 128) {
            thread_local std::vector<int32_t> tl_par_pids;
            tl_par_pids.clear();
            for (ptrdiff_t i = 0; i < cnt; ++i) {
                int32_t pid = beg[i];
                if (pid > 0) tl_par_pids.push_back(pid);
            }
            l_scan = tl_par_pids.size();
            l_exec = tl_par_pids.size();
            RunPureProvList(eff_void, prep_blk, par_tier, tl_par_pids.data(),
                            static_cast<uint32_t>(tl_par_pids.size()), child_scope, arg3);
        } else {
            for (ptrdiff_t i = 0; i < cnt; ++i) {
                int32_t pid = beg[i];
                if (pid <= 0) continue;
                ++l_scan;
                *reinterpret_cast<int32_t*>(child_scope + 0x28) = pid;
                *reinterpret_cast<uint16_t*>(child_scope + 0x2C) = 0x2D2D;
                *reinterpret_cast<uint32_t*>(child_scope + 0x2E) = 0x2D;
                *reinterpret_cast<uint16_t*>(child_scope + 0x32) = 0;
                ++l_exec;
                eu4_accel::ExecutePreparedBlock(prep_blk, eff_void, child_scope, arg3);
            }
        }
    } else {
        for (ptrdiff_t i = 0; i < cnt; ++i) {
            int32_t pid = beg[i];
            if (pid <= 0) continue;
            TestAndRunProvince(eff_void, prep_blk, plan, child_scope, pid, arg3,
                               resolved_rhs, cross_tbl, cross_cv, cross_valid, any_cross,
                               true, l_scan, l_skip_v, l_skip_f, l_exec);
        }
    }

    eu4_accel::LeaveBatchScope(batch_active);
    if (log_bench) {
        QueryPerformanceCounter(&cq1);
        int64_t dt_qpc = cq1.QuadPart - cq0.QuadPart;
        eu4_accel::RecordLoopParallelCensus(par_tier, l_exec, l_exec * par_ops, dt_qpc, par_blocker);
        if (plan && plan->oreg.has_region) {
            eu4_accel::RecordOuterRegionAudit(plan->oreg, l_exec, oreg_disjoint, dt_qpc);
        }
    }
    DestroyScopeFast(child_scope);
    g_provs_scanned += l_scan;
    g_provs_skipped_var += l_skip_v;
    g_provs_skipped_flag += l_skip_f;
    g_provs_body_exec += l_exec;
}

void __fastcall DetourRegionEff(void* eff_void, void* parent_scope, uint64_t arg3, uint64_t a4) {
    g_region_eff_calls.fetch_add(1u, std::memory_order_relaxed);
    if (!g_cfg.loop_prefilter || eu4_accel::IsVerifyMode() || !eff_void || !parent_scope ||
        eu4_accel::GetLocalVarDepthFast() > 0) {
        g_orig_region_eff(eff_void, parent_scope, arg3, a4);
        return;
    }

    auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
    if (*reinterpret_cast<const int32_t*>(eff + 0xB4) != 0) {
        g_orig_region_eff(eff_void, parent_scope, arg3, a4);
        return;
    }

    EveryProvPlan* plan = GetOrBuildPlan(eff_void);
    int32_t lim_cnt = *reinterpret_cast<const int32_t*>(eff + 0x4C);
    if (lim_cnt > 0 && (!plan || !plan->usable)) {
        g_orig_region_eff(eff_void, parent_scope, arg3, a4);
        return;
    }

    const uint8_t* dyn_reg = nullptr;
    const int32_t* beg = nullptr;
    size_t cnt = 0;

    const auto* rname = reinterpret_cast<const eu4::MsvcString*>(eff + 0xB8);
    if (!rname || rname->size == 0) {
        // Dynamic current-province region: zero plan mutation, 100% worker-thread safe!
        int32_t spid = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(parent_scope) + 0x28);
        if (spid <= 0 || static_cast<uint32_t>(spid) >= eu4_accel::kMaxProvinces) {
            g_orig_region_eff(eff_void, parent_scope, arg3, a4);
            return;
        }
        uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
        if (!gs) { g_orig_region_eff(eff_void, parent_scope, arg3, a4); return; }
        uintptr_t prov_arr = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
        if (!prov_arr) { g_orig_region_eff(eff_void, parent_scope, arg3, a4); return; }
        const uint8_t* prov = reinterpret_cast<const uint8_t*>(prov_arr + static_cast<int64_t>(spid) * eu4::OFF_Province_Stride);
        const uint8_t* info = *reinterpret_cast<const uint8_t* const*>(prov + 0x28);
        const uint8_t* area = info ? *reinterpret_cast<const uint8_t* const*>(info + 0x40) : nullptr;
        dyn_reg = area ? *reinterpret_cast<const uint8_t* const*>(area + 0x18) : nullptr;
        if (!dyn_reg) { g_orig_region_eff(eff_void, parent_scope, arg3, a4); return; }
    } else if (plan && plan->region_cached && !plan->region_is_dynamic &&
               plan->region_session == eu4_simcache::GetSessionEpoch()) {
        beg = plan->cached_region_pids.data();
        cnt = plan->cached_region_pids.size();
        if (!beg || cnt == 0) return;
    } else {
        const uint8_t* reg = nullptr;
        const uint64_t cur_ses = eu4_simcache::GetSessionEpoch();
        if (!plan || !plan->region_cached || plan->region_session != cur_ses) {
            void* mgr = *reinterpret_cast<void* const*>(g_eu4_base + eu4::RVA_g_ProvGroupMgr);
            if (!mgr) { g_orig_region_eff(eff_void, parent_scope, arg3, a4); return; }
            reg = g_fn_lookup_region(mgr, eff + 0xB8);
            if (plan) {
                if (reg) {
                    plan->cached_region_pids.clear();
                    FlattenRegionPids(reg, plan->cached_region_pids);
                    plan->region_is_dynamic = false;
                    plan->region_session = cur_ses;
                    plan->region_cached = true;
                    beg = plan->cached_region_pids.data();
                    cnt = plan->cached_region_pids.size();
                    if (!beg || cnt == 0) return;
                } else {
                    plan->region_is_dynamic = true;
                    plan->region_session = cur_ses;
                    plan->region_cached = true;
                }
            } else if (reg) {
                dyn_reg = reg;
            }
        }
        if (!beg && !dyn_reg) {
            int32_t spid = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(parent_scope) + 0x28);
            if (spid <= 0 || static_cast<uint32_t>(spid) >= eu4_accel::kMaxProvinces) {
                g_orig_region_eff(eff_void, parent_scope, arg3, a4);
                return;
            }
            uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
            if (!gs) { g_orig_region_eff(eff_void, parent_scope, arg3, a4); return; }
            uintptr_t prov_arr = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
            if (!prov_arr) { g_orig_region_eff(eff_void, parent_scope, arg3, a4); return; }
            const uint8_t* prov = reinterpret_cast<const uint8_t*>(prov_arr + static_cast<int64_t>(spid) * eu4::OFF_Province_Stride);
            const uint8_t* info = *reinterpret_cast<const uint8_t* const*>(prov + 0x28);
            const uint8_t* area = info ? *reinterpret_cast<const uint8_t* const*>(info + 0x40) : nullptr;
            dyn_reg = area ? *reinterpret_cast<const uint8_t* const*>(area + 0x18) : nullptr;
            if (!dyn_reg) { g_orig_region_eff(eff_void, parent_scope, arg3, a4); return; }
        }
    }

    alignas(16) uint8_t child_scope[0x100] = {};
    g_fn_scope_ctor(child_scope, nullptr, parent_scope);

    int32_t resolved_rhs[4] = {};
    eu4_accel::FlatTable* cross_tbl[4] = {};
    void* cross_cv[4] = {};
    bool cross_valid[4] = {};
    bool any_cross = false;

    if (plan && plan->filter_cnt > 0) {
        for (uint32_t f = 0; f < plan->filter_cnt; ++f) {
            const VarFilter& vf = plan->filters[f];
            if (vf.is_cross_scope) {
                if (!ResolveFilterCrossScope(vf, child_scope, cross_tbl[f], cross_cv[f], resolved_rhs[f], cross_valid[f])) {
                    DestroyScopeFast(child_scope);
                    g_orig_region_eff(eff_void, parent_scope, arg3, a4);
                    return;
                }
                any_cross = true;
            } else {
                resolved_rhs[f] = vf.imm_rhs;
            }
        }
    }

    const bool in_worker = eu4_accel::IsInParallelWorker();
    if (!in_worker) ++g_region_eff_fast_calls;
    eu4_accel::CompiledBlock* prep_blk = eu4_accel::PrepareCompoundBlock(eff_void);
    uint8_t par_tier = 4;
    uintptr_t par_blocker = 0;
    uint32_t par_ops = 0;
    if (!in_worker) {
        if (plan) {
            if (plan->par_tier == 0xFFu) {
                plan->par_tier = eu4_accel::ClassifyLoopBlockPurity(eff_void, prep_blk, plan->par_blocker, plan->par_ops);
            }
            par_tier = plan->par_tier;
            par_blocker = plan->par_blocker;
            par_ops = plan->par_ops;
        } else {
            par_tier = eu4_accel::ClassifyLoopBlockPurity(eff_void, prep_blk, par_blocker, par_ops);
        }
    }

    uint64_t l_scan = 0, l_skip_v = 0, l_skip_f = 0, l_exec = 0;
    bool batch_active = eu4_accel::EnterBatchScope();

    if (dyn_reg) {
        auto* abeg = *reinterpret_cast<const uint8_t* const* const*>(dyn_reg + 0x80);
        auto* aend = *reinterpret_cast<const uint8_t* const* const*>(dyn_reg + 0x88);
        if (abeg && aend > abeg) {
            if (lim_cnt == 0) {
                for (auto* ap = abeg; ap < aend; ++ap) {
                    const uint8_t* area = *ap;
                    if (!area) continue;
                    const int32_t* pbeg = *reinterpret_cast<const int32_t* const*>(area + 0x88);
                    const int32_t* pend = *reinterpret_cast<const int32_t* const*>(area + 0x90);
                    for (const int32_t* pp = pbeg; pp < pend; ++pp) {
                        int32_t pid = *pp;
                        if (pid <= 0) continue;
                        ++l_scan;
                        *reinterpret_cast<int32_t*>(child_scope + 0x28) = pid;
                        *reinterpret_cast<uint16_t*>(child_scope + 0x2C) = 0x2D2D;
                        *reinterpret_cast<uint32_t*>(child_scope + 0x2E) = 0x2D;
                        *reinterpret_cast<uint16_t*>(child_scope + 0x32) = 0;
                        ++l_exec;
                        eu4_accel::ExecutePreparedBlock(prep_blk, eff_void, child_scope, arg3);
                    }
                }
            } else {
                for (auto* ap = abeg; ap < aend; ++ap) {
                    const uint8_t* area = *ap;
                    if (!area) continue;
                    const int32_t* pbeg = *reinterpret_cast<const int32_t* const*>(area + 0x88);
                    const int32_t* pend = *reinterpret_cast<const int32_t* const*>(area + 0x90);
                    for (const int32_t* pp = pbeg; pp < pend; ++pp) {
                        int32_t pid = *pp;
                        if (pid <= 0) continue;
                        TestAndRunProvince(eff_void, prep_blk, plan, child_scope, pid, arg3,
                                           resolved_rhs, cross_tbl, cross_cv, cross_valid, any_cross,
                                           true, l_scan, l_skip_v, l_skip_f, l_exec);
                    }
                }
            }
        }
    } else if (lim_cnt == 0) {
        if (par_tier == 0 && prep_blk && cnt >= 128u) {
            thread_local std::vector<int32_t> tl_par_pids;
            tl_par_pids.clear();
            for (size_t i = 0; i < cnt; ++i) {
                if (beg[i] > 0) tl_par_pids.push_back(beg[i]);
            }
            l_scan = tl_par_pids.size();
            l_exec = tl_par_pids.size();
            RunPureProvList(eff_void, prep_blk, par_tier, tl_par_pids.data(),
                            static_cast<uint32_t>(tl_par_pids.size()), child_scope, arg3);
        } else {
            for (size_t i = 0; i < cnt; ++i) {
                int32_t pid = beg[i];
                if (pid <= 0) continue;
                ++l_scan;
                *reinterpret_cast<int32_t*>(child_scope + 0x28) = pid;
                *reinterpret_cast<uint16_t*>(child_scope + 0x2C) = 0x2D2D;
                *reinterpret_cast<uint32_t*>(child_scope + 0x2E) = 0x2D;
                *reinterpret_cast<uint16_t*>(child_scope + 0x32) = 0;
                ++l_exec;
                eu4_accel::ExecutePreparedBlock(prep_blk, eff_void, child_scope, arg3);
            }
        }
    } else {
        for (size_t i = 0; i < cnt; ++i) {
            int32_t pid = beg[i];
            if (pid <= 0) continue;
            TestAndRunProvince(eff_void, prep_blk, plan, child_scope, pid, arg3,
                               resolved_rhs, cross_tbl, cross_cv, cross_valid, any_cross,
                               true, l_scan, l_skip_v, l_skip_f, l_exec);
        }
    }

    eu4_accel::LeaveBatchScope(batch_active);
    DestroyScopeFast(child_scope);
    if (!in_worker) {
        g_provs_scanned += l_scan;
        g_provs_skipped_var += l_skip_v;
        g_provs_skipped_flag += l_skip_f;
        g_provs_body_exec += l_exec;
    }
}

void __fastcall DetourProvList6783E0(void* eff_void, void* parent_scope, uint64_t arg3, uint64_t a4) {
    const bool in_worker = eu4_accel::IsInParallelWorker();
    if (!in_worker) ++g_prov_list_6783e0_calls;
    if (!g_cfg.loop_prefilter || eu4_accel::IsVerifyMode() || !eff_void || !parent_scope ||
        eu4_accel::GetLocalVarDepthFast() > 0) {
        g_orig_prov_list_6783e0(eff_void, parent_scope, arg3, a4);
        return;
    }

    int32_t spid = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(parent_scope) + 0x28);
    if (spid <= 0 || static_cast<uint32_t>(spid) >= eu4_accel::kMaxProvinces) {
        g_orig_prov_list_6783e0(eff_void, parent_scope, arg3, a4);
        return;
    }
    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) { g_orig_prov_list_6783e0(eff_void, parent_scope, arg3, a4); return; }
    uintptr_t prov_arr = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
    if (!prov_arr) { g_orig_prov_list_6783e0(eff_void, parent_scope, arg3, a4); return; }
    const uint8_t* prov = reinterpret_cast<const uint8_t*>(prov_arr + static_cast<int64_t>(spid) * eu4::OFF_Province_Stride);
    const uint8_t* p1 = *reinterpret_cast<const uint8_t* const*>(prov + 0xE8);
    const uint8_t* p2 = p1 ? *reinterpret_cast<const uint8_t* const*>(p1 + 0xA8) : nullptr;
    if (!p2) { g_orig_prov_list_6783e0(eff_void, parent_scope, arg3, a4); return; }
    const int32_t* beg = *reinterpret_cast<const int32_t* const*>(p2 + 0x50);
    const int32_t* end = *reinterpret_cast<const int32_t* const*>(p2 + 0x58);
    if (!beg || end <= beg) return;
    ptrdiff_t cnt = end - beg;

    auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
    int32_t lim_cnt = *reinterpret_cast<const int32_t*>(eff + 0x4C);
    EveryProvPlan* plan = GetOrBuildPlan(eff_void);
    if (lim_cnt > 0 && (!plan || !plan->usable)) {
        g_orig_prov_list_6783e0(eff_void, parent_scope, arg3, a4);
        return;
    }

    alignas(16) uint8_t child_scope[0x100] = {};
    g_fn_scope_ctor(child_scope, nullptr, parent_scope);

    int32_t resolved_rhs[4] = {};
    eu4_accel::FlatTable* cross_tbl[4] = {};
    void* cross_cv[4] = {};
    bool cross_valid[4] = {};
    bool any_cross = false;

    if (plan && plan->filter_cnt > 0) {
        for (uint32_t f = 0; f < plan->filter_cnt; ++f) {
            const VarFilter& vf = plan->filters[f];
            if (vf.is_cross_scope) {
                if (!ResolveFilterCrossScope(vf, child_scope, cross_tbl[f], cross_cv[f], resolved_rhs[f], cross_valid[f])) {
                    DestroyScopeFast(child_scope);
                    g_orig_prov_list_6783e0(eff_void, parent_scope, arg3, a4);
                    return;
                }
                any_cross = true;
            } else {
                resolved_rhs[f] = vf.imm_rhs;
            }
        }
    }

    if (!in_worker) ++g_prov_list_6783e0_fast_calls;
    eu4_accel::CompiledBlock* prep_blk = eu4_accel::PrepareCompoundBlock(eff_void);
    uint64_t l_scan = 0, l_skip_v = 0, l_skip_f = 0, l_exec = 0;
    bool batch_active = eu4_accel::EnterBatchScope();

    if (lim_cnt == 0) {
        // Snapshot list on stack to match 0xCFEF0 snapshot if body could ever mutate p2+0x50 (safe & zero-alloc!)
        int32_t stack_pids[128];
        const int32_t* run_ptr = stack_pids;
        uint32_t run_cnt = 0;
        thread_local std::vector<int32_t> tl_pl_raw;
        if (cnt <= 128) {
            memcpy(stack_pids, beg, static_cast<size_t>(cnt) * sizeof(int32_t));
            run_cnt = static_cast<uint32_t>(cnt);
        } else {
            tl_pl_raw.assign(beg, end);
            run_ptr = tl_pl_raw.data();
            run_cnt = static_cast<uint32_t>(tl_pl_raw.size());
        }
        for (uint32_t i = 0; i < run_cnt; ++i) {
            ++l_scan;
            *reinterpret_cast<int32_t*>(child_scope + 0x28) = run_ptr[i];
            *reinterpret_cast<uint16_t*>(child_scope + 0x2C) = 0x2D2D;
            *reinterpret_cast<uint32_t*>(child_scope + 0x2E) = 0x2D;
            *reinterpret_cast<uint16_t*>(child_scope + 0x32) = 0;
            ++l_exec;
            eu4_accel::ExecutePreparedBlock(prep_blk, eff_void, child_scope, arg3);
        }
    } else {
        // Exact 2-pass semantics matching 0x678910 + 0x6783E0: filter ALL limits first, then run bodies!
        int32_t matched_stack[128];
        uint32_t mcnt = 0;
        thread_local std::vector<int32_t> tl_pl_match;
        bool use_vec = (cnt > 128);
        if (use_vec) tl_pl_match.clear();

        for (ptrdiff_t i = 0; i < cnt; ++i) {
            int32_t pid = beg[i];
            if (TestProvinceFiltersOnly(plan, child_scope, pid, resolved_rhs, true, l_scan, l_skip_v, l_skip_f)) {
                if (!use_vec) matched_stack[mcnt++] = pid;
                else tl_pl_match.push_back(pid);
            }
        }
        const int32_t* run_ptr = use_vec ? tl_pl_match.data() : matched_stack;
        uint32_t run_cnt = use_vec ? static_cast<uint32_t>(tl_pl_match.size()) : mcnt;
        for (uint32_t i = 0; i < run_cnt; ++i) {
            *reinterpret_cast<int32_t*>(child_scope + 0x28) = run_ptr[i];
            *reinterpret_cast<uint16_t*>(child_scope + 0x2C) = 0x2D2D;
            *reinterpret_cast<uint32_t*>(child_scope + 0x2E) = 0x2D;
            *reinterpret_cast<uint16_t*>(child_scope + 0x32) = 0;
            ++l_exec;
            eu4_accel::ExecutePreparedBlock(prep_blk, eff_void, child_scope, arg3);
        }
    }

    eu4_accel::LeaveBatchScope(batch_active);
    DestroyScopeFast(child_scope);
    if (!in_worker) {
        g_provs_scanned += l_scan;
        g_provs_skipped_var += l_skip_v;
        g_provs_skipped_flag += l_skip_f;
        g_provs_body_exec += l_exec;
    }
}

EveryProvPlan* GetOrBuildTrigPlan(void* trig_void) {
    uintptr_t k = reinterpret_cast<uintptr_t>(trig_void) | 1ULL;
    uint32_t idx = static_cast<uint32_t>((k * 0x9e3779b97f4a7c15ULL) >> (64 - 15)) & kPlanCacheMask;
    for (uint32_t probe = 0; probe < 16; ++probe) {
        PlanSlot& slot = g_plan_cache[(idx + probe) & kPlanCacheMask];
        uintptr_t cur = slot.key.load(std::memory_order_acquire);
        if (cur == k) return slot.plan;
        if (cur == 0) {
            auto* tr = reinterpret_cast<const uint8_t*>(trig_void);
            auto* arr = *reinterpret_cast<void* const* const*>(tr + 0x08);
            int32_t cnt = *reinterpret_cast<const int32_t*>(tr + 0x14);
            EveryProvPlan* plan = new EveryProvPlan();
            if (arr && cnt > 0 && cnt <= 32) {
                bool ok = true;
                for (int32_t i = 0; i < cnt; ++i) {
                    if (!ExtractLimitTrigger(arr[i], plan, 0)) { ok = false; break; }
                }
                if (ok && plan->flag_cnt >= 1) {
                    plan->has_filters = true;
                    plan->usable = true;
                }
            }
            uintptr_t expected = 0;
            if (slot.key.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
                slot.plan = plan;
                slot.key.store(k, std::memory_order_release);
                return plan;
            }
            delete plan;
            if (expected == k) return slot.plan;
            if (expected == 1) {
                while (slot.key.load(std::memory_order_acquire) == 1) { _mm_pause(); }
                if (slot.key.load(std::memory_order_acquire) == k) return slot.plan;
            }
        } else if (cur == 1) {
            while (slot.key.load(std::memory_order_acquire) == 1) { _mm_pause(); }
            if (slot.key.load(std::memory_order_acquire) == k) return slot.plan;
        }
    }
    return nullptr;
}

bool EvalAnyProvFlagIndexedImpl(void* trig_void, void* parent_scope, bool& out_res) {
    if (!g_cfg.enabled || !g_cfg.loop_prefilter || !g_eu4_base || !g_plan_cache ||
        eu4_accel::IsVerifyMode() || !trig_void || !parent_scope ||
        eu4_accel::GetLocalVarDepthFast() > 0) {
        return false;
    }
    g_any_prov_calls.fetch_add(1u, std::memory_order_relaxed);

    EveryProvPlan* plan = GetOrBuildTrigPlan(trig_void);
    if (!plan || !plan->usable || plan->flag_cnt == 0) {
        return false;
    }

    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) return false;
    auto* all_provs = *reinterpret_cast<uint8_t* const* const*>(gs + eu4::OFF_GameState_AllProvs);
    int32_t prov_cnt = *reinterpret_cast<const int32_t*>(gs + eu4::OFF_GameState_AllProvCnt);
    if (!all_provs || prov_cnt <= 0 || prov_cnt > static_cast<int32_t>(kMaxAllProvBits)) {
        return false;
    }

    g_any_prov_indexed_calls.fetch_add(1u, std::memory_order_relaxed);
    FlagBitset* bsets[4] = {};
    uint32_t nwords = static_cast<uint32_t>((prov_cnt + 63) >> 6);
    for (uint32_t fi = 0; fi < plan->flag_cnt; ++fi) {
        bsets[fi] = GetOrBuildFlagBitset(plan->flag_ids[fi], all_provs, prov_cnt);
    }

    bool any_bit = false;
    for (uint32_t w = 0; w < nwords; ++w) {
        uint64_t m = bsets[0]->words[w].load(std::memory_order_acquire);
        for (uint32_t fi = 1; fi < plan->flag_cnt; ++fi) m &= bsets[fi]->words[w].load(std::memory_order_acquire);
        if (m) { any_bit = true; break; }
    }
    if (!any_bit) {
        g_provs_avoided_by_index.fetch_add(static_cast<uint64_t>(prov_cnt), std::memory_order_relaxed);
        out_res = false;
        return true;
    }

    alignas(16) uint8_t child_scope[0x100] = {};
    g_fn_scope_ctor(child_scope, nullptr, parent_scope);

    int32_t resolved_rhs[4] = {};
    for (uint32_t f = 0; f < plan->filter_cnt; ++f) {
        const VarFilter& vf = plan->filters[f];
        if (vf.is_cross_scope) {
            eu4_accel::FlatTable* ct = nullptr; void* cc = nullptr; bool cv = false;
            if (!ResolveFilterCrossScope(vf, child_scope, ct, cc, resolved_rhs[f], cv)) {
                g_fn_scope_dtor(child_scope);
                return false;
            }
        } else {
            resolved_rhs[f] = vf.imm_rhs;
        }
    }

    bool found = false;
    uint64_t touched = 0;
    for (uint32_t w = 0; w < nwords && !found; ++w) {
        uint64_t mask = bsets[0]->words[w].load(std::memory_order_acquire);
        for (uint32_t fi = 1; fi < plan->flag_cnt; ++fi) mask &= bsets[fi]->words[w].load(std::memory_order_acquire);
        while (mask) {
            unsigned long bit = 0;
            _BitScanForward64(&bit, mask);
            mask &= (mask - 1);
            int32_t idx = static_cast<int32_t>((w << 6) | static_cast<uint32_t>(bit));
            if (idx >= prov_cnt) break;

            uint8_t* p = all_provs[idx];
            const uint8_t* info = *reinterpret_cast<const uint8_t* const*>(p + 0x28);

            if (!info || (info[0x228] & 8) == 0 || (info[0x229] & 8) != 0) continue;

            ++touched;
            int32_t pid = *reinterpret_cast<const int32_t*>(p + 0x20);
            bool flags_ok = true;
            for (uint32_t fi = 0; fi < plan->flag_cnt; ++fi) {
                if (!eu4_accel::HasProvinceFlagFast(pid, plan->flag_ids[fi])) {
                    bsets[fi]->words[w].fetch_and(~(1ULL << bit), std::memory_order_relaxed);
                    ++g_flag_index_self_heals;
                    flags_ok = false;
                    break;
                }
            }
            if (!flags_ok) continue;

            if (plan->filter_cnt > 0) {
                void* pcv = nullptr;
                eu4_accel::FlatTable* ptbl = eu4_accel::GetProvTable(pid, pcv);
                if (!ptbl || !pcv) continue;
                bool vars_ok = true;
                for (uint32_t f = 0; f < plan->filter_cnt; ++f) {
                    const VarFilter& vf = plan->filters[f];
                    int32_t lhs = eu4_accel::ReadFlatVar(ptbl, pcv, vf.lhs_id);
                    int32_t rhs = (!vf.is_cross_scope && vf.is_local_rhs_var)
                                      ? eu4_accel::ReadFlatVar(ptbl, pcv, vf.rhs_id) : resolved_rhs[f];
                    if (vf.is_eq ? (lhs != rhs) : (lhs < rhs)) { vars_ok = false; break; }
                }
                if (!vars_ok) continue;
            }

            if (plan->rest_cnt > 0) {
                if (plan->rest_needs_batch_flush) eu4_accel::FlushPendingBatchesIfAny();
                *reinterpret_cast<int32_t*>(child_scope + 0x28) = pid;
                *reinterpret_cast<uint16_t*>(child_scope + 0x2C) = 0x2D2D;
                *reinterpret_cast<uint32_t*>(child_scope + 0x2E) = 0x2D;
                *reinterpret_cast<uint16_t*>(child_scope + 0x32) = 0;
                bool rest_ok = true;
                for (uint32_t r = 0; r < plan->rest_cnt; ++r) {
                    void* rt = plan->rest_trigs[r];
                    auto* vt = *reinterpret_cast<void* const* const*>(rt);
                    auto fn = reinterpret_cast<FnTrigEval>(vt[0x30 / 8]);
                    if (!fn(rt, child_scope, 0, 0)) { rest_ok = false; break; }
                }
                if (!rest_ok) continue;
            }

            found = true;
            break;
        }
    }

    g_fn_scope_dtor(child_scope);
    if (!found && static_cast<uint64_t>(prov_cnt) > touched) {
        g_provs_avoided_by_index.fetch_add(static_cast<uint64_t>(prov_cnt) - touched, std::memory_order_relaxed);
    }
    out_res = found;
    return true;
}

bool __fastcall DetourAnyProvTrig(void* trig_void, void* parent_scope, uint64_t a3, uint64_t a4) {
    bool res = false;
    if (EvalAnyProvFlagIndexedImpl(trig_void, parent_scope, res)) return res;
    return g_orig_any_prov_trig(trig_void, parent_scope, a3, a4);
}

void WriteMtCustomStats() {
    if (!g_cfg.log_loop_stats || !g_cfg.stats_path[0]) return;
    FILE* f = nullptr;
    if (fopen_s(&f, g_cfg.stats_path, "wb") != 0 || !f) return;
    uint64_t av = g_provs_avoided_by_index.load(std::memory_order_relaxed);
    uint64_t sc = g_provs_scanned;
    uint64_t skv = g_provs_skipped_var;
    uint64_t skf = g_provs_skipped_flag;
    uint64_t tot_logical = av + sc;
    double pct = tot_logical ? (100.0 * static_cast<double>(av + skv + skf) / static_cast<double>(tot_logical)) : 0.0;
    fprintf(f, "=== Layer 2 (mt_custom v1.0) Inverted Index & Loop Stats ===\n");
    fprintf(f, "every_province calls       : %llu (fast: %llu, O(K) bitset-indexed: %llu)\n",
            static_cast<unsigned long long>(g_every_prov_calls),
            static_cast<unsigned long long>(g_every_prov_fast_calls),
            static_cast<unsigned long long>(g_every_prov_indexed_calls));
    fprintf(f, "province_group calls       : %llu (fast: %llu) | prov_group2(0x1CA31B8): %llu (fast: %llu) | region(0x1CA34B0): %llu (fast: %llu)\n",
            static_cast<unsigned long long>(g_prov_group_calls),
            static_cast<unsigned long long>(g_prov_group_fast_calls),
            static_cast<unsigned long long>(g_prov_group2_calls),
            static_cast<unsigned long long>(g_prov_group2_fast_calls),
            static_cast<unsigned long long>(g_region_eff_calls.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_region_eff_fast_calls));
    fprintf(f, "every_owned_province calls : %llu (fast-filtered: %llu)\n",
            static_cast<unsigned long long>(g_every_owned_calls),
            static_cast<unsigned long long>(g_every_owned_fast_calls));
    fprintf(f, "any_province trig calls    : %llu (O(K) bitset-indexed: %llu)\n",
            static_cast<unsigned long long>(g_any_prov_calls.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_any_prov_indexed_calls.load(std::memory_order_relaxed)));
    fprintf(f, "AND wrappers unwrapped     : %llu\n", static_cast<unsigned long long>(g_and_unwraps.load(std::memory_order_relaxed)));
    fprintf(f, "AVOIDED by O(K) BitsetIdx  : %llu (ZERO province memory touched!)\n",
            static_cast<unsigned long long>(av));
    fprintf(f, "provinces actually touched : %llu\n", static_cast<unsigned long long>(sc));
    fprintf(f, "skipped by FlatVar (~1.5ns): %llu\n", static_cast<unsigned long long>(skv));
    fprintf(f, "skipped by SIMDFlag(~1.5ns): %llu\n", static_cast<unsigned long long>(skf));
    fprintf(f, "total eliminated           : %.2f%%\n", pct);
    fprintf(f, "province bodies executed   : %llu\n", static_cast<unsigned long long>(g_provs_body_exec));
    fprintf(f, "FlagBitset lazy builds     : %llu (self-heals: %llu)\n",
            static_cast<unsigned long long>(g_flag_index_builds),
            static_cast<unsigned long long>(g_flag_index_self_heals.load(std::memory_order_relaxed)));
    fprintf(f, "custom formula plugins reg : %zu (hits: %llu)\n",
            g_formula_cnt, static_cast<unsigned long long>(g_formula_hits));
    fclose(f);
}

}

void NotifyProvFlagSet(int32_t pid, uint16_t flag_id) {
    if (pid <= 0 || pid >= 16384) return;
    FlagBitset* bs = g_flag_bitsets[flag_id].load(std::memory_order_acquire);
    if (!bs) return;
    uint32_t gen = g_flag_idx_gen.load(std::memory_order_acquire);
    if (bs->valid_gen.load(std::memory_order_acquire) != gen) return;
    if (g_pid_map_gen.load(std::memory_order_acquire) != gen) return;
    int16_t idx = g_pid_to_allprov_idx[pid];
    if (idx >= 0 && idx < static_cast<int32_t>(kMaxAllProvBits)) {
        bs->words[static_cast<uint32_t>(idx) >> 6].fetch_or(1ULL << (idx & 63), std::memory_order_release);
    }
}

void NotifyProvFlagClear(int32_t pid, uint16_t flag_id) {
    if (pid <= 0 || pid >= 16384) return;
    FlagBitset* bs = g_flag_bitsets[flag_id].load(std::memory_order_acquire);
    if (!bs) return;
    uint32_t gen = g_flag_idx_gen.load(std::memory_order_acquire);
    if (bs->valid_gen.load(std::memory_order_acquire) != gen) return;
    if (g_pid_map_gen.load(std::memory_order_acquire) != gen) return;
    int16_t idx = g_pid_to_allprov_idx[pid];
    if (idx >= 0 && idx < static_cast<int32_t>(kMaxAllProvBits)) {

        if (!eu4_accel::HasProvinceFlagFast(pid, flag_id)) {
            bs->words[static_cast<uint32_t>(idx) >> 6].fetch_and(~(1ULL << (idx & 63)), std::memory_order_release);
        }
    }
}

void InvalidateFlagIndex() {
    g_flag_idx_gen.fetch_add(1, std::memory_order_acq_rel);
}

bool TryQueryProvFlagBitset(int32_t pid, uint16_t flag_id, bool& out_has_flag) {
    if (!g_cfg.enabled || !g_cfg.loop_prefilter || !g_eu4_base || pid <= 0 || pid >= 16384) return false;
    uint32_t gen = g_flag_idx_gen.load(std::memory_order_acquire);
    FlagBitset* bs = g_flag_bitsets[flag_id].load(std::memory_order_acquire);
    if (!bs || bs->valid_gen.load(std::memory_order_acquire) != gen) {
        // CRITICAL (MP OOS / UAF safety): NEVER lazy-build FlagBitset while ParallelJIT workers
        if (eu4_accel::IsParallelPoolActive()) return false;

        if (g_flag_hot_cnt[flag_id].fetch_add(1, std::memory_order_relaxed) + 1 == 256) {
            uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
            if (gs) {
                auto* all_provs = *reinterpret_cast<uint8_t* const* const*>(gs + eu4::OFF_GameState_AllProvs);
                int32_t prov_cnt = *reinterpret_cast<const int32_t*>(gs + eu4::OFF_GameState_AllProvCnt);
                if (all_provs && prov_cnt > 0 && prov_cnt <= static_cast<int32_t>(kMaxAllProvBits)) {
                    bs = GetOrBuildFlagBitset(flag_id, all_provs, prov_cnt);
                }
            }
        }
        if (!bs || bs->valid_gen.load(std::memory_order_acquire) != gen) return false;
    }
    if (g_pid_map_gen.load(std::memory_order_acquire) != gen) return false;
    int16_t idx = g_pid_to_allprov_idx[pid];
    if (idx < 0 || idx >= static_cast<int32_t>(kMaxAllProvBits)) return false;
    uint64_t bit = 1ULL << (idx & 63);
    bool res = (bs->words[static_cast<uint32_t>(idx) >> 6].load(std::memory_order_relaxed) & bit) != 0;

    if (!eu4_accel::IsParallelPoolActive() && (g_bs_verify_ctr.fetch_add(1, std::memory_order_relaxed) & 4095ULL) == 0) {
        bool real = eu4_accel::HasProvinceFlagFast(pid, flag_id);
        if (real != res) {
            if (real) bs->words[static_cast<uint32_t>(idx) >> 6].fetch_or(bit, std::memory_order_relaxed);
            else      bs->words[static_cast<uint32_t>(idx) >> 6].fetch_and(~bit, std::memory_order_relaxed);
            g_flag_index_self_heals.fetch_add(1u, std::memory_order_relaxed);
            res = real;
        }
    }
    out_has_flag = res;
    return true;
}

bool TryEvalAnyProvFlagIndexed(void* trig_void, void* parent_scope, bool& out_res) {
    return EvalAnyProvFlagIndexedImpl(trig_void, parent_scope, out_res);
}

void RegisterCustomFormula(const FormulaEntry& entry) {
    if (g_formula_cnt < kMaxFormulas && entry.exec_fn && entry.ast_fingerprint != 0) {
        g_formulas[g_formula_cnt++] = entry;
    }
}

uint64_t ComputeEffectFingerprint(void* compound_eff) {
    if (!compound_eff) return 0;
    auto* ce = reinterpret_cast<const uint8_t*>(compound_eff);
    auto* beg = *reinterpret_cast<void* const* const*>(ce + 0x10);
    auto* end = *reinterpret_cast<void* const* const*>(ce + 0x18);
    ptrdiff_t cnt = end - beg;
    if (cnt <= 0 || cnt > 4096) return 0;
    uint64_t h = 0xcbf29ce484222325ULL;
    auto mix = [&](uint64_t v) { h ^= v; h *= 0x100000001b3ULL; };
    mix(static_cast<uint64_t>(cnt));
    for (ptrdiff_t i = 0; i < cnt; ++i) {
        if (!beg[i]) continue;
        uintptr_t vt = *reinterpret_cast<const uintptr_t*>(beg[i]) - g_eu4_base;
        mix(static_cast<uint64_t>(vt));
    }
    return h;
}

bool InitMtCustom(uintptr_t eu4_base, const MtCustomConfig& cfg) {
    g_eu4_base = eu4_base;
    g_cfg = cfg;
    if (!cfg.enabled) return true;

    g_vtbl_chk       = eu4_base + eu4::RVA_Vtbl_CheckVarTrig;
    g_vtbl_iseq      = eu4_base + eu4::RVA_Vtbl_IsEqVarTrig;
    g_vtbl_prov_flag = eu4_base + eu4::RVA_Vtbl_HasProvFlag;

    g_fn_scope_ctor       = reinterpret_cast<FnScopeCtor>(eu4_base + eu4::RVA_CScope_Ctor);
    g_fn_scope_dtor       = reinterpret_cast<FnScopeDtor>(eu4_base + eu4::RVA_CScope_Dtor);
    g_fn_trig_src_prov    = reinterpret_cast<FnGetSrcProv>(eu4_base + eu4::RVA_TrigGetSrcProvId);
    g_fn_trig_src_country = reinterpret_cast<FnGetSrcCountry>(eu4_base + eu4::RVA_TrigGetSrcCountry);
    g_fn_lookup_prov_group = reinterpret_cast<FnLookupProvGroup>(eu4_base + eu4::RVA_LookupProvGroup);
    g_fn_lookup_region     = reinterpret_cast<FnLookupRegion>(eu4_base + eu4::RVA_LookupRegion);
    g_plan_cache          = new PlanSlot[kPlanCacheSize]();
    eu4_simcache::RegisterSessionResetCallback(&InvalidateFlagIndex);

    if (cfg.loop_prefilter) {
        bool ok1 = perf_hook::InstallVTableHook(eu4::kVHookEveryProvEff.name,
                                                eu4_base + eu4::kVHookEveryProvEff.slot_rva,
                                                eu4_base + eu4::kVHookEveryProvEff.fn_rva,
                                                reinterpret_cast<void*>(&DetourEveryProvEff),
                                                reinterpret_cast<void**>(&g_orig_every_prov));
        bool ok2 = perf_hook::InstallVTableHook(eu4::kVHookProvGroupEff.name,
                                                eu4_base + eu4::kVHookProvGroupEff.slot_rva,
                                                eu4_base + eu4::kVHookProvGroupEff.fn_rva,
                                                reinterpret_cast<void*>(&DetourProvGroupEff),
                                                reinterpret_cast<void**>(&g_orig_prov_group));
        bool ok3 = perf_hook::InstallVTableHook(eu4::kVHookEveryOwnedEff.name,
                                                eu4_base + eu4::kVHookEveryOwnedEff.slot_rva,
                                                eu4_base + eu4::kVHookEveryOwnedEff.fn_rva,
                                                reinterpret_cast<void*>(&DetourEveryOwnedProvEff),
                                                reinterpret_cast<void**>(&g_orig_every_owned));
        bool ok4 = perf_hook::InstallVTableHook(eu4::kVHookProvGroup2Eff.name,
                                                eu4_base + eu4::kVHookProvGroup2Eff.slot_rva,
                                                eu4_base + eu4::kVHookProvGroup2Eff.fn_rva,
                                                reinterpret_cast<void*>(&DetourProvGroup2Eff),
                                                reinterpret_cast<void**>(&g_orig_prov_group2));
        bool ok5 = true;
        bool any_prov_chained = false;
        if (eu4::kVHookAnyProvTrig.slot_rva != 0 && eu4::kVHookAnyProvTrig.fn_rva != 0) {
            uintptr_t cur_any_prov_fn = *reinterpret_cast<const uintptr_t*>(eu4_base + eu4::kVHookAnyProvTrig.slot_rva);
            if (cur_any_prov_fn == eu4_base + eu4::kVHookAnyProvTrig.fn_rva) {
                ok5 = perf_hook::InstallVTableHook(eu4::kVHookAnyProvTrig.name,
                                                   eu4_base + eu4::kVHookAnyProvTrig.slot_rva,
                                                   eu4_base + eu4::kVHookAnyProvTrig.fn_rva,
                                                   reinterpret_cast<void*>(&DetourAnyProvTrig),
                                                   reinterpret_cast<void**>(&g_orig_any_prov_trig));
            } else {
                // Already hooked by Layer 1 Universal Semi-Join Pushdown (which chains TryEvalAnyProvFlagIndexed!).
                any_prov_chained = true;
            }
        } else {
            ok5 = false;
        }
        bool ok6 = perf_hook::InstallVTableHook(eu4::kVHookRegionEff.name,
                                                eu4_base + eu4::kVHookRegionEff.slot_rva,
                                                eu4_base + eu4::kVHookRegionEff.fn_rva,
                                                reinterpret_cast<void*>(&DetourRegionEff),
                                                reinterpret_cast<void**>(&g_orig_region_eff));
        bool ok7 = perf_hook::InstallVTableHook(eu4::kVHookProvList6783E0.name,
                                                eu4_base + eu4::kVHookProvList6783E0.slot_rva,
                                                eu4_base + eu4::kVHookProvList6783E0.fn_rva,
                                                reinterpret_cast<void*>(&DetourProvList6783E0),
                                                reinterpret_cast<void**>(&g_orig_prov_list_6783e0));
        char buf[160];
        sprintf_s(buf, "  [mt_custom VTable 0B] CEveryProvEff (O(K) Idx) : %s", ok1 ? "OK" : "MISMATCH");
        eu4_accel::AppendAccelLog(buf);
        sprintf_s(buf, "  [mt_custom VTable 0B] CProvGroupEff            : %s", ok2 ? "OK" : "MISMATCH");
        eu4_accel::AppendAccelLog(buf);
        sprintf_s(buf, "  [mt_custom VTable 0B] CEveryOwnedEff           : %s", ok3 ? "OK" : "MISMATCH");
        eu4_accel::AppendAccelLog(buf);
        sprintf_s(buf, "  [mt_custom VTable 0B] CProvGroup2Eff(0x1CA31B8): %s", ok4 ? "OK" : "MISMATCH");
        eu4_accel::AppendAccelLog(buf);
        sprintf_s(buf, "  [mt_custom VTable 0B] CAnyProvTrig (O(K) Idx)  : %s",
                  any_prov_chained ? "OK (chained via SemiJoin)" : (ok5 ? "OK" : "MISMATCH"));
        eu4_accel::AppendAccelLog(buf);
        sprintf_s(buf, "  [mt_custom VTable 0B] CRegionEffect(0x1CA34B0) : %s", ok6 ? "OK" : "MISMATCH");
        eu4_accel::AppendAccelLog(buf);
        sprintf_s(buf, "  [mt_custom VTable 0B] CProvList6783E0(1C98300) : %s", ok7 ? "OK" : "MISMATCH");
        eu4_accel::AppendAccelLog(buf);
        return ok1 && ok2 && ok3 && ok4 && ok5 && ok6 && ok7;
    }
    return true;
}

void FlushMtCustomStats() {
    WriteMtCustomStats();
}

void ShutdownMtCustom() {
    WriteMtCustomStats();
}

}
