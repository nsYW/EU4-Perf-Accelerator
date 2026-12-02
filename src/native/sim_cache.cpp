#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <emmintrin.h>
#include <xmmintrin.h>
#include "sim_cache.h"
#include "eu4_rvas.h"
#include "eu4_helpers.h"
#include "eu4_version.h"
#include "async_log.h"

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>

namespace eu4_simcache {

namespace {

using FnGetRelStrength = int32_t*(__fastcall*)(
    void* this_ctry, int32_t* out_fixed, uint64_t other_tag, uint8_t a4,
    uint8_t s0, uint8_t s1, uint8_t s2, uint8_t s3,
    uint8_t s4, uint8_t s5, uint8_t s6, uint8_t s7);
using FnProvGetDev     = int32_t*(__fastcall*)(void* prov, int32_t* out_fixed, uint8_t include_mods, void* out_tooltip);
using FnProvGetTotDev  = int32_t*(__fastcall*)(void* prov, int32_t* out_fixed, uint8_t base_only, uint8_t include_mods, void* out_tooltip);
using FnDailyTbb1      = void(__fastcall*)(void* ctry);
using FnDailyTbb1Dlc   = bool(__fastcall*)();
using FnDailyProvTbb2  = void(__fastcall*)(void* a1, void* a2, void** prov_pp);
using FnMsvcStrAssign  = void*(__fastcall*)(void* dst_str, const char* src_ptr, size_t src_len);
using FnProvCalcMod    = void(__fastcall*)(void* prov);
using FnProvUpdTradePw = void(__fastcall*)(void* prov);
using FnHasMilAccess   = bool(__fastcall*)(const void* taker, uint64_t giver_tag, uint8_t chk_cond, uint8_t chk_alt, void* desc);
using FnGetMaxGarrison = int32_t*(__fastcall*)(const void* prov, int32_t* out_fixed, void* desc);
using FnClimateWinter  = uint8_t(__fastcall*)(const void* climate, const int32_t* date_ptr);
using FnProvPruneMods  = void(__fastcall*)(void* prov);
using FnTradeRouteClr  = void(__fastcall*)(void* ctry);
using FnUpdateBorder   = void(__fastcall*)(void* ctry, uint8_t flag_dl);
using FnMonthRebelFac  = void(__fastcall*)(void* prov, uint8_t bKeepType, uint8_t bResetFaction);
using FnBorderPreSync  = void(__fastcall*)(void* ctry);
using FnSetBorderDist  = void(__fastcall*)(void* ctry, uint64_t other_tag, uint16_t non_ovs, uint16_t all_dist);
using FnIsOverseas     = uint8_t(__fastcall*)(const void* prov, const void* cap_prov, uint8_t flag);
using FnGetSubjectType = const uint8_t*(__fastcall*)(const void* ctry);
using FnResolveRebel   = const void*(__fastcall*)(const void* handle_ptr);
using FnProvGetUnrest  = int32_t*(__fastcall*)(void* prov, int32_t* out_fixed, const int32_t* param_ptr);
using FnCalcStrMaxFL   = int64_t*(__fastcall*)(void* cached_data, int64_t* out_q15, uint8_t flag);
using FnCalcStrCur     = int64_t*(__fastcall*)(void* cached_data, int64_t* out_q15, uint8_t flag);
using FnVoidPtr1       = void(__fastcall*)(void* obj);
using FnVoidPtr2       = void(__fastcall*)(void* dst, const void* src);
using FnVoidPtr3       = void(__fastcall*)(void* dst, const void* src, const void* arg3);
using FnOpNew          = void*(__fastcall*)(size_t sz);
using FnGetPtr0        = void*(__fastcall*)();
using FnBoolPtr1       = bool(__fastcall*)(void* obj);
using FnGeneric4       = uint64_t(__fastcall*)(uint64_t, uint64_t, uint64_t, uint64_t);
using FnGetLoyaltyEq   = int32_t*(__fastcall*)(void* est, int32_t* out_val, uint64_t country_tag, void* out_tooltip);

SimCacheConfig g_cfg{};
uintptr_t      g_eu4_base = 0;
bool           g_rel_installed    = false;
bool           g_dev_installed    = false;
bool           g_mil_installed    = false;
bool           g_fort_installed   = false;
bool           g_winter_installed = false;
bool           g_prune_installed  = false;
bool           g_trdclr_installed = false;
bool           g_bdist_installed  = false;
bool           g_rebel_installed  = false;
bool           g_loyeq_installed  = false;
bool           g_mon_postloop_installed = false;
bool           g_totdev_installed       = false;
bool           g_unrest_installed       = false;
bool           g_daily_tbb1_installed   = false;
bool           g_daily_prov2_installed  = false;
bool           g_prov_tp_installed      = false;

FnGetRelStrength g_orig_rel_str     = nullptr;
FnProvGetDev     g_orig_get_tax     = nullptr;
FnProvGetDev     g_orig_get_prod    = nullptr;
FnProvGetDev     g_orig_get_manp    = nullptr;
FnProvGetTotDev  g_orig_prov_totdev = nullptr;
FnProvGetUnrest  g_orig_prov_unrest = nullptr;
FnDailyTbb1      g_orig_daily_tbb1  = nullptr;
FnDailyProvTbb2  g_orig_daily_prov2 = nullptr;
FnProvCalcMod    g_orig_prov_cm     = nullptr;
FnProvUpdTradePw g_orig_prov_upd_tp = nullptr;
FnHasMilAccess   g_orig_mil_access  = nullptr;
FnGetMaxGarrison g_orig_max_garr    = nullptr;
FnClimateWinter  g_orig_winter      = nullptr;
FnProvPruneMods  g_orig_prune_mods  = nullptr;
FnTradeRouteClr  g_orig_trd_clr     = nullptr;
FnUpdateBorder   g_orig_border_dist = nullptr;
FnMonthRebelFac  g_orig_rebel_fac   = nullptr;
FnGetLoyaltyEq   g_orig_loy_equil   = nullptr;

thread_local int32_t tl_suppress_prov_cm = 0;

FnBorderPreSync  fn_border_presync  = nullptr; // 0x2D0A00
FnSetBorderDist  fn_set_border_dist = nullptr; // 0x2D2120
FnIsOverseas     fn_is_overseas     = nullptr; // 0x9FABE0
FnGetSubjectType fn_get_subj_type   = nullptr; // 0x3D79F0
FnResolveRebel   fn_resolve_rebel   = nullptr; // 0x14CF730
FnProvGetUnrest  fn_prov_get_unrest = nullptr; // 0xA07320
FnCalcStrMaxFL   fn_calc_str_maxfl  = nullptr; // 0x93CA70
FnCalcStrCur     fn_calc_str_cur    = nullptr; // 0x93C790
FnGetPtr0        fn_dbg_logger_inst = nullptr; // 0x14D4C80
FnGetPtr0        fn_get_static_mods = nullptr; // 0x8ECEC0
FnVoidPtr1       fn_vec_094300      = nullptr; // 0x94300
FnOpNew          fn_op_new          = nullptr; // 0x1A332D4
FnVoidPtr2       fn_copy_static_mod = nullptr; // 0x1EE0F0
FnVoidPtr3       fn_cmod_add_scaled = nullptr; // 0x8EA1E0
FnVoidPtr2       fn_cmod_add_ref    = nullptr; // 0x8EA420
FnVoidPtr2       fn_cmod_add_owned  = nullptr; // 0x8EA610
FnVoidPtr2       fn_cmod_scale      = nullptr; // 0x8EA920
FnVoidPtr3       fn_smallarr_insert = nullptr; // 0x8F6AC0
FnVoidPtr1       fn_vec_str_clear   = nullptr; // 0x215610
using FnVecStrAssign = void(__fastcall*)(void*, const void*, const void*);
FnVecStrAssign   fn_vec_str_assign  = nullptr; // 0x1EEBC0
using FnVecU32Reserve = void(__fastcall*)(void*, size_t);
FnVecU32Reserve  fn_vec_u32_reserve = nullptr; // 0x15BDF0
FnMsvcStrAssign  fn_msvc_str_assign = nullptr; // 0x095110
FnDailyTbb1Dlc   fn_daily_tbb1_dlc  = nullptr; // 0x975110
using FnCopyStaticModAssign = void*(__fastcall*)(void*, const void*);
FnCopyStaticModAssign g_orig_copy_static_mod_assign = nullptr;

FnGeneric4 g_orig_diplo_set      = nullptr;
FnGeneric4 g_orig_diplo_clear    = nullptr;
FnGeneric4 g_orig_rebuild_war    = nullptr;
FnGeneric4 g_orig_update_war     = nullptr;
FnGeneric4 g_orig_set_overlord   = nullptr;
FnGeneric4 g_orig_ctry_init      = nullptr;
FnGeneric4 g_orig_monthly_serial = nullptr;
FnGeneric4 g_orig_init_save      = nullptr;
FnGeneric4 g_orig_set_fort_maint = nullptr;

// Epochs:
// - g_global_epoch: bumped on DailyUpdate/DailySub/MonthlySub/ChangeTags/ProvReset/InitSave
// - g_country_mod_epoch[4096]: bumped ONLY for the specific country in CCountry::CalcModifiers (16 KB L1-resident!)
// - g_mil_mut_depth + g_mil_epoch: nesting-safe wait-free mutation counter & monotonic version
std::atomic<uint32_t> g_global_epoch{1};
std::atomic<uint32_t> g_country_mod_epoch[4096]{};
std::atomic<uint32_t> g_country_mod_global_bump{1};
std::atomic<int32_t>  g_mil_mut_depth{0};
std::atomic<uint32_t> g_mil_epoch{2}; // starts even (quiescent, ep_28 = 1)
std::atomic<uint64_t> g_ai_fm_epoch{1};
std::atomic<uint64_t> g_session_epoch{1};
std::atomic<uint32_t> g_trade_power_epoch{1};

constexpr size_t kMaxSessionResetCbs = 16;
void (*g_session_reset_cbs[kMaxSessionResetCbs])() = {};
std::atomic<size_t> g_session_reset_cnt{0};

std::atomic<uint64_t> g_rel_calls{0};
std::atomic<uint64_t> g_rel_hits{0};
std::atomic<uint64_t> g_rel_mismatches{0};
std::atomic<uint64_t> g_loyeq_calls{0};
std::atomic<uint64_t> g_loyeq_hits{0};
std::atomic<uint64_t> g_loyeq_mismatches{0};
std::atomic<uint64_t> g_mon_postloop_calls{0};
std::atomic<uint64_t> g_mon_postloop_mismatches{0};
std::atomic<uint64_t> g_prov_totdev_calls{0};
std::atomic<uint64_t> g_prov_totdev_hits{0};
std::atomic<uint64_t> g_prov_totdev_mismatches{0};
std::atomic<uint64_t> g_prov_unrest_calls{0};
std::atomic<uint64_t> g_prov_unrest_hits{0};
std::atomic<uint64_t> g_prov_unrest_mismatches{0};
std::atomic<uint64_t> g_daily_tbb1_calls{0};
std::atomic<uint64_t> g_daily_tbb1_mismatches{0};
std::atomic<uint64_t> g_daily_prov2_calls{0};
std::atomic<uint64_t> g_daily_prov2_inland{0};
std::atomic<uint64_t> g_daily_prov2_mismatches{0};
std::atomic<uint64_t> g_prov_tp_calls{0};
std::atomic<uint64_t> g_prov_tp_hits{0};
std::atomic<uint64_t> g_prov_tp_mismatches{0};
std::atomic<uint64_t> g_dev_calls{0};
std::atomic<uint64_t> g_dev_hits{0};
std::atomic<uint64_t> g_dev_mismatches{0};
std::atomic<uint64_t> g_mil_calls{0};
std::atomic<uint64_t> g_mil_hits{0};
std::atomic<uint64_t> g_mil_mismatches{0};
std::atomic<uint64_t> g_fort_calls{0};
std::atomic<uint64_t> g_fort_hits{0};
std::atomic<uint64_t> g_fort_mismatches{0};
std::atomic<uint64_t> g_winter_calls{0};
std::atomic<uint64_t> g_winter_hits{0};
std::atomic<uint64_t> g_prune_calls{0};
std::atomic<uint64_t> g_prune_hits{0};
std::atomic<uint64_t> g_trdclr_calls{0};
std::atomic<uint64_t> g_trdclr_hits{0};
std::atomic<uint64_t> g_bdist_calls{0};
std::atomic<uint64_t> g_bdist_fast{0};
std::atomic<uint64_t> g_bdist_mismatches{0};
std::atomic<uint64_t> g_rebel_calls{0};
std::atomic<uint64_t> g_rebel_hits{0};
std::atomic<uint64_t> g_rel_miss_navy{0};
std::atomic<uint64_t> g_rel_miss_allies{0};
std::atomic<uint64_t> g_rel_miss_war{0};
std::atomic<uint64_t> g_rel_miss_other{0};
std::atomic<uint64_t> g_mon_cser_calls{0};
std::atomic<int64_t>  g_mon_cser_qpc{0};
std::atomic<uint64_t> g_mon_cser_dead_calls{0};
std::atomic<int64_t>  g_mon_cser_dead_qpc{0};
std::atomic<uint64_t> g_prov_cm_calls{0};
std::atomic<int64_t>  g_prov_cm_qpc{0};
std::atomic<int64_t>  g_prov_cm_rst_qpc{0};
std::atomic<int64_t>  g_prov_cm_c36_qpc{0};
std::atomic<uint64_t> g_csm_fast{0};
std::atomic<uint64_t> g_csm_fbk{0};
std::atomic<uint64_t> g_csm_m_dflat{0};
std::atomic<uint64_t> g_csm_m_vec{0};
std::atomic<uint64_t> g_csm_m_c8{0};
std::atomic<uint64_t> g_csm_m_cap{0};
std::atomic<uint64_t> g_csm_m_str{0};
std::atomic<int64_t>  g_mon_rk_qpc{0};
std::atomic<int64_t>  g_mon_cm_qpc{0};
std::atomic<int64_t>  g_mon_rivals_qpc{0};
std::atomic<int64_t>  g_mon_prog_qpc{0};
std::atomic<int64_t>  g_mon_opin_qpc{0};
std::atomic<int64_t>  g_mon_claim_qpc{0};
std::atomic<int64_t>  g_mon_3c52_qpc{0};
std::atomic<int64_t>  g_mon_3c58_qpc{0};
thread_local int      tl_in_mon_cser = 0;
FnGeneric4 g_orig_mon_rivals = nullptr;
FnGeneric4 g_orig_mon_opin   = nullptr;
FnGeneric4 g_orig_mon_claim  = nullptr;
FnGeneric4 g_orig_mon_3c52   = nullptr;
FnGeneric4 g_orig_mon_3c58   = nullptr;
std::atomic<uint64_t> g_pcm_slot_cyc[36]{};
std::atomic<uint64_t> g_updest_calls{0};
std::atomic<int64_t>  g_updest_qpc{0};
std::atomic<uint64_t> g_aifm_calls{0};
std::atomic<int64_t>  g_aifm_qpc{0};
FnGeneric4 g_orig_updest     = nullptr;
FnGeneric4 g_orig_aifm       = nullptr;
double                g_sc_qpc_to_ms = 0.0;
std::atomic<uint32_t> g_mismatch_logged{0};

__declspec(noinline) void LogSimVerifyMismatch(std::atomic<uint64_t>& counter, uint64_t delta, const char* fmt, ...) {
    counter.fetch_add(delta, std::memory_order_relaxed);
    const uint32_t n = g_mismatch_logged.fetch_add(1u, std::memory_order_relaxed) + 1u;
    if (n > 16u || !g_cfg.log_path[0]) return;
    char detail[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(detail, sizeof(detail), fmt, ap);
    va_end(ap);
    char msg[260];
    sprintf_s(msg, "[SimCache VERIFY MISMATCH #%u] %s", n, detail);
    eu4_log::AppendLinePath(g_cfg.log_path, msg);
}

#define SC_HOT_INC(atom_var) do { \
    thread_local uint32_t tl_sc_ = 0; \
    if ((++tl_sc_ & 255u) == 0u) (atom_var).fetch_add(256u, std::memory_order_relaxed); \
} while (0)

__forceinline uint32_t GetCountryModEpoch(int16_t cid) {
    return g_country_mod_epoch[static_cast<uint16_t>(cid) & 0xFFFu].load(std::memory_order_acquire);
}

// 1. CAIStrategy / CanBeRival GetRelativeStrength (0x3AE8F0) Shared
// 131,072-Slot Lock-Free Seqlock Hash Table (4 MB shared across all 24 TBB threads).
// Eliminates 24-way thread-local fragmentation! Zero locks, O(1) epoch clear.
constexpr uint32_t kRelCacheBits = 17; // 131,072 slots * 32B = 4 MB shared in L3
constexpr uint32_t kRelCacheSize = 1u << kRelCacheBits;
constexpr uint32_t kRelCacheMask = kRelCacheSize - 1u;

struct alignas(32) RelCacheSlot {
    std::atomic<uint32_t> seq{0};
    uint32_t epoch    = 0;
    uint64_t key      = 0;
    uint32_t state_fp = 0;
    int32_t  val      = 0;
    uint64_t pad      = 0;
};
static_assert(sizeof(RelCacheSlot) == 32, "RelCacheSlot must be 32 bytes");

RelCacheSlot* g_rel_shared_slots = nullptr;

__forceinline uint32_t ComputeCountryPairFingerprint(const uint8_t* ctry_a, int16_t cid_a, uint64_t other_tag) {
    uint32_t fp = static_cast<uint32_t>(ctry_a[0x289B]); // is_at_war
    uint64_t ov_a = *reinterpret_cast<const uint64_t*>(ctry_a + 0x18F0);
    fp ^= static_cast<uint32_t>(ov_a >> 32) * 0x9E3779B1u;
    fp ^= GetCountryModEpoch(cid_a) * 0x517CC1B7u;
    if ((other_tag >> 56) != 0) {
        int16_t cid_b = static_cast<int16_t>(other_tag >> 32);
        fp ^= GetCountryModEpoch(cid_b) * 0x2545F491u;
        uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
        if (cm) {
            int32_t cnt = *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C);
            if (cid_b >= 0 && cid_b < cnt) {
                const auto* carr = *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array);
                if (carr && carr[cid_b]) {
                    const auto* cb = reinterpret_cast<const uint8_t*>(carr[cid_b]);
                    fp ^= (static_cast<uint32_t>(cb[0x289B]) << 16);
                    uint64_t ov_b = *reinterpret_cast<const uint64_t*>(cb + 0x18F0);
                    fp ^= static_cast<uint32_t>(ov_b >> 32) * 0x85EBCA77u;
                }
            }
        }
    }
    return fp;
}

__forceinline int64_t ReadCountryBaseLandQ15(const uint8_t* c, bool max_fl) {
    int64_t v = *reinterpret_cast<const int64_t*>(c + (max_fl ? 0x96C8u : 0x96C0u));
    if (v < 0) {
        if (max_fl) fn_calc_str_maxfl(const_cast<uint8_t*>(c + 0x28C0u), &v, 0);
        else        fn_calc_str_cur(const_cast<uint8_t*>(c + 0x28C0u), &v, 0);
    }
    return v;
}

bool TryFastGetRelativeStrength(
    const uint8_t* ca, int16_t cid_a, int16_t cid_b, uint8_t val_b,
    uint8_t a4, uint8_t s0, uint8_t s1, uint8_t s2, uint8_t s3,
    uint8_t s4, uint8_t s5, uint8_t s6, uint8_t s7, int32_t& out_val) {
    if (val_b == 0) {
        out_val = s6 ? 1000 : 100000000;
        return true;
    }
    // Exact zero-alloca / zero-memset native C++ fast-path covering BOTH s2==0 AND s2==1
    // (full subjects + allies + guarantors with exact visited[] dedup order, 100% live reads, TBB thread-safe!)
    if (a4 != 0 || s0 != 0 || s5 != 0 || s7 != 0) {
        if (a4 != 0)      SC_HOT_INC(g_rel_miss_navy);
        else if (s0 != 0) SC_HOT_INC(g_rel_miss_allies);
        else              SC_HOT_INC(g_rel_miss_other);
        return false;
    }
    if (cid_a == cid_b && (s1 != 0 || s2 != 0)) { SC_HOT_INC(g_rel_miss_other); return false; }
    if (!fn_calc_str_maxfl || !fn_calc_str_cur || !fn_is_overseas || !fn_get_subj_type) return false;

    uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
    if (!cm) return false;
    int32_t ccnt = *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C);
    if (cid_b < 0 || cid_b >= ccnt) return false;
    const auto* carr = *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array);
    if (!carr || !carr[cid_b]) return false;
    const auto* cb = reinterpret_cast<const uint8_t*>(carr[cid_b]);

    auto in_league = [](const uint8_t* c) -> bool {
        void* lg = *reinterpret_cast<void* const*>(c + 0x1948);
        if (!lg) return false;
        auto* vt = *reinterpret_cast<void* const* const*>(lg);
        auto vfn40 = reinterpret_cast<FnBoolPtr1>(vt[0x40 / 8]);
        return vfn40(lg);
    };

    const int64_t base_q15 = *reinterpret_cast<const int64_t*>(g_eu4_base + eu4::RVA_Const_RelStrBase);
    const int64_t subj_wt  = *reinterpret_cast<const int64_t*>(g_eu4_base + eu4::RVA_Const_RelStrSubjWt);
    const int64_t ally_wt  = *reinterpret_cast<const int64_t*>(g_eu4_base + eu4::RVA_Const_RelStrAllyWt);
    const bool max_fl = (s3 != 0);

    int64_t land_a = base_q15 + ReadCountryBaseLandQ15(ca, max_fl);
    int64_t land_b = base_q15 + ReadCountryBaseLandQ15(cb, max_fl);
    int32_t mp_a = *reinterpret_cast<const int32_t*>(ca + 0xE28) + 1000;
    int32_t mp_b = *reinterpret_cast<const int32_t*>(cb + 0xE28) + 1000;

    int16_t seen[64];
    int nseen = 0;
    auto mark_seen = [&](int16_t id) -> int { // 0=already seen, 1=newly marked, -1=overflow
        if (id == cid_a || id == cid_b) return 0;
        for (int j = 0; j < nseen; ++j) {
            if (seen[j] == id) return 0;
        }
        if (nseen >= 64) return -1;
        seen[nseen++] = id;
        return 1;
    };

    if (s1 != 0) {
        auto add_subjects = [&](const uint8_t* owner, int64_t& land_acc) -> bool {
            const auto* sbeg = *reinterpret_cast<const uint64_t* const*>(owner + 0x1A18);
            const auto* send = *reinterpret_cast<const uint64_t* const*>(owner + 0x1A20);
            if (!sbeg || send <= sbeg) return true;
            const ptrdiff_t nsub = send - sbeg;
            if (nsub > 32) return false;
            void* owner_cap = *reinterpret_cast<void* const*>(owner + 0x14B0);
            if (!owner_cap) return false;
            for (ptrdiff_t i = 0; i < nsub; ++i) {
                int16_t scid = static_cast<int16_t>(sbeg[i] >> 32);
                if (scid < 0 || scid >= ccnt || !carr[scid]) return false;
                const auto* sc = reinterpret_cast<const uint8_t*>(carr[scid]);
                void* scap = *reinterpret_cast<void* const*>(sc + 0x14B0);
                if (!scap) return false;
                if (fn_is_overseas(scap, owner_cap, 1) != 0) continue;
                const uint8_t* stype = fn_get_subj_type(sc);
                if (stype && stype[0x121] == 0) continue;
                int ms = mark_seen(scid);
                if (ms < 0) return false;
                if (ms == 0) continue;
                int64_t sv = ReadCountryBaseLandQ15(sc, max_fl);
                land_acc += (sv * subj_wt) >> 15;
            }
            return true;
        };
        if (!add_subjects(cb, land_b)) { SC_HOT_INC(g_rel_miss_other); return false; }
        if (!add_subjects(ca, land_a)) { SC_HOT_INC(g_rel_miss_other); return false; }
    }

    if (s2 != 0) {
        auto add_ally_one = [&](int16_t acid, int64_t& land_acc, int32_t& mp_acc) -> bool {
            int ms = mark_seen(acid);
            if (ms < 0) return false;
            if (ms > 0) {
                if (acid < 0 || acid >= ccnt || !carr[acid]) return false;
                const auto* ac = reinterpret_cast<const uint8_t*>(carr[acid]);
                int64_t av = ReadCountryBaseLandQ15(ac, max_fl);
                land_acc += (av * ally_wt) >> 15;
                mp_acc += static_cast<int32_t>((static_cast<int64_t>(*reinterpret_cast<const int32_t*>(ac + 0xE28)) * 500LL) / 1000LL);
            }
            return true;
        };
        auto add_ally_list = [&](const void* head, int64_t& land_acc, int32_t& mp_acc) -> bool {
            const uint8_t* node = reinterpret_cast<const uint8_t*>(head);
            int guard = 0;
            while (node) {
                if (++guard > 32) return false;
                uint64_t tag = *reinterpret_cast<const uint64_t*>(node);
                if (!add_ally_one(static_cast<int16_t>(tag >> 32), land_acc, mp_acc)) return false;
                node = *reinterpret_cast<const uint8_t* const*>(node + 0x10);
            }
            return true;
        };
        auto add_league_rev = [&](const uint8_t* c, int64_t& land_acc, int32_t& mp_acc) -> bool {
            if (!in_league(c)) return true;
            const auto* lg = *reinterpret_cast<const uint8_t* const*>(c + 0x1948);
            const auto* beg = *reinterpret_cast<const uint64_t* const*>(lg + 0x20);
            const auto* end = *reinterpret_cast<const uint64_t* const*>(lg + 0x28);
            if (!beg || end <= beg) return true;
            const ptrdiff_t n = end - beg;
            if (n > 64) return false;
            for (ptrdiff_t i = n - 1; i >= 0; --i) {
                if (!add_ally_one(static_cast<int16_t>(beg[i] >> 32), land_acc, mp_acc)) return false;
            }
            return true;
        };
        // Exact dedup order from 0x3AF598..0x3AFA3A: cb allies -> cb league (rev) -> cb overlord -> cb guarantors -> ca allies -> ca league (rev).
        if (!add_ally_list(*reinterpret_cast<void* const*>(cb + 0x19B8), land_b, mp_b)) { SC_HOT_INC(g_rel_miss_war); return false; }
        if (!add_league_rev(cb, land_b, mp_b)) { SC_HOT_INC(g_rel_miss_war); return false; }
        if (cb[0x18F7] != 0) {
            uint64_t ov_tag = *reinterpret_cast<const uint64_t*>(cb + 0x18F0);
            int16_t ov_cid = static_cast<int16_t>(ov_tag >> 32);
            const uint8_t* rel_tbl = *reinterpret_cast<const uint8_t* const*>(cb + 0x1510);
            if (rel_tbl && ov_cid >= 0 && ov_cid < ccnt) {
                const uint8_t* rel_entry = rel_tbl + static_cast<size_t>(ov_cid) * 0x48u;
                const uint8_t* rel_obj = *reinterpret_cast<const uint8_t* const*>(rel_entry + 0x00);
                int16_t target_id = static_cast<int16_t>(*reinterpret_cast<const uint64_t*>(rel_entry + 0x10) >> 32);
                const uint8_t* sub_rel = nullptr;
                if (rel_obj) {
                    const uint8_t* sarr = *reinterpret_cast<const uint8_t* const*>(rel_obj + 0x128);
                    int32_t scnt = *reinterpret_cast<const int32_t*>(rel_obj + 0x134);
                    if (sarr && scnt > 0) {
                        for (int32_t i = 0; i < scnt; ++i) {
                            if (*reinterpret_cast<const int32_t*>(sarr + static_cast<size_t>(i) * 16u) == static_cast<int32_t>(target_id)) {
                                sub_rel = *reinterpret_cast<const uint8_t* const*>(sarr + static_cast<size_t>(i) * 16u + 8u);
                                break;
                            }
                        }
                    }
                }
                const uint8_t* stype = sub_rel ? *reinterpret_cast<const uint8_t* const*>(sub_rel + 0x40) : nullptr;
                int16_t ca_ov_cid = static_cast<int16_t>(*reinterpret_cast<const uint64_t*>(ca + 0x18F0) >> 32);
                if (stype && stype[0x150] != 0 && (ov_tag >> 56) != 0 && ov_cid != ca_ov_cid) {
                    if (!add_ally_one(ov_cid, land_b, mp_b)) { SC_HOT_INC(g_rel_miss_war); return false; }
                }
            }
        }
        if (!add_ally_list(*reinterpret_cast<void* const*>(cb + 0x1A00), land_b, mp_b)) { SC_HOT_INC(g_rel_miss_war); return false; }
        if (s4 == 0) {
            if (!add_ally_list(*reinterpret_cast<void* const*>(ca + 0x19B8), land_a, mp_a)) { SC_HOT_INC(g_rel_miss_war); return false; }
            if (!add_league_rev(ca, land_a, mp_a)) { SC_HOT_INC(g_rel_miss_war); return false; }
        }
    }

    const int64_t denom_l = s6 ? (land_b + land_a) : land_b;
    if (denom_l == 0) return false;
    const int64_t q_l = (land_a << 15) / denom_l;
    const float fl = static_cast<float>(q_l) * (1.0f / 32768.0f);
    const float fl1 = fl * 1000.0f + 0.5f;
    const int32_t edi = (fl < 0.0f) ? static_cast<int32_t>(std::floor(fl1)) : static_cast<int32_t>(fl1);

    const int32_t denom_m = s6 ? (mp_b + mp_a) : mp_b;
    const int32_t mp_r = (denom_m == 0)
        ? -1
        : static_cast<int32_t>((static_cast<int64_t>(mp_a) * 1000LL) / static_cast<int64_t>(denom_m));

    const int32_t sum = edi + mp_r;
    const int32_t res = static_cast<int32_t>((static_cast<int64_t>(sum) * 1000LL) / 2000LL);
    if (res == 0) return false; // rare exact-zero invokes EU4 debug logger at 0x3AFC77
    out_val = res;
    return true;
}

int32_t* __fastcall Hook_GetRelativeStrength(
    void* this_ctry, int32_t* out_fixed, uint64_t other_tag, uint8_t a4,
    uint8_t s0, uint8_t s1, uint8_t s2, uint8_t s3,
    uint8_t s4, uint8_t s5, uint8_t s6, uint8_t s7) {

    if (!this_ctry || !out_fixed || !g_rel_shared_slots) {
        return g_orig_rel_str(this_ctry, out_fixed, other_tag, a4, s0, s1, s2, s3, s4, s5, s6, s7);
    }

    SC_HOT_INC(g_rel_calls);

    const auto* ca = reinterpret_cast<const uint8_t*>(this_ctry);
    uint64_t tag_a = *reinterpret_cast<const uint64_t*>(ca + 0x20);
    int16_t cid_a  = static_cast<int16_t>(tag_a >> 32);
    int16_t cid_b  = static_cast<int16_t>(other_tag >> 32);
    uint8_t val_b  = static_cast<uint8_t>(other_tag >> 56);

    int32_t fast_val = 0;
    if (TryFastGetRelativeStrength(ca, cid_a, cid_b, val_b, a4, s0, s1, s2, s3, s4, s5, s6, s7, fast_val)) {
        SC_HOT_INC(g_rel_hits);
        if (g_cfg.verify_mode) {
            int32_t orig_v = 0;
            int32_t* ret = g_orig_rel_str(this_ctry, &orig_v, other_tag, a4, s0, s1, s2, s3, s4, s5, s6, s7);
            if (orig_v != fast_val) {
                LogSimVerifyMismatch(g_rel_mismatches, 1u,
                    "RelStrFast cid=%d/%d a4=%u s=%u%u%u%u%u%u%u fast=%d orig=%d",
                    cid_a, cid_b, a4, s0, s1, s2, s3, s5, s6, s7, fast_val, orig_v);
            }
            *out_fixed = orig_v;
            return (ret == &orig_v) ? out_fixed : ret;
        }
        *out_fixed = fast_val;
        return out_fixed;
    }

    uint16_t flags9 =
        static_cast<uint16_t>((a4 ? 1u : 0u) |
        ((s0 ? 1u : 0u) << 1) | ((s1 ? 1u : 0u) << 2) |
        ((s2 ? 1u : 0u) << 3) | ((s3 ? 1u : 0u) << 4) |
        ((s4 ? 1u : 0u) << 5) | ((s5 ? 1u : 0u) << 6) |
        ((s6 ? 1u : 0u) << 7) | ((s7 ? 1u : 0u) << 8));

    if (g_mil_mut_depth.load(std::memory_order_acquire) > 0) {
        return g_orig_rel_str(this_ctry, out_fixed, other_tag, a4, s0, s1, s2, s3, s4, s5, s6, s7);
    }

    uint64_t key = PackRelStrengthKey(cid_a, cid_b, val_b, flags9);
    uint32_t gep = g_global_epoch.load(std::memory_order_acquire);
    uint32_t mep = g_mil_epoch.load(std::memory_order_acquire);
    uint32_t ep  = gep ^ (mep * 0x85EBCA77u);
    uint32_t fp  = ComputeCountryPairFingerprint(ca, cid_a, other_tag);

    uint32_t idx = static_cast<uint32_t>(((key ^ (key >> 23)) * 0x9E3779B97F4A7C15ULL) >> (64 - kRelCacheBits)) & kRelCacheMask;
    RelCacheSlot& slot = g_rel_shared_slots[idx];

    uint32_t sq1 = slot.seq.load(std::memory_order_acquire);
    if ((sq1 & 1u) == 0u) {
        uint32_t c_ep  = slot.epoch;
        uint64_t c_key = slot.key;
        uint32_t c_fp  = slot.state_fp;
        int32_t  c_val = slot.val;
        std::atomic_thread_fence(std::memory_order_acquire);
        uint32_t sq2 = slot.seq.load(std::memory_order_relaxed);
        if (sq1 == sq2 && c_ep == ep && c_key == key && c_fp == fp) {
            SC_HOT_INC(g_rel_hits);
            if (g_cfg.verify_mode) {
                int32_t orig_v = 0;
                int32_t* ret = g_orig_rel_str(this_ctry, &orig_v, other_tag, a4, s0, s1, s2, s3, s4, s5, s6, s7);
                if (orig_v != c_val) {
                    LogSimVerifyMismatch(g_rel_mismatches, 1u,
                        "RelStr cid=%d/%d flags=0x%X cached=%d orig=%d",
                        cid_a, cid_b, flags9, c_val, orig_v);
                }
                *out_fixed = orig_v;
                return (ret == &orig_v) ? out_fixed : ret;
            }
            *out_fixed = c_val;
            return out_fixed;
        }
    }

    int32_t* ret = g_orig_rel_str(this_ctry, out_fixed, other_tag, a4, s0, s1, s2, s3, s4, s5, s6, s7);
    int32_t computed = *out_fixed;

    if (g_mil_mut_depth.load(std::memory_order_acquire) == 0 &&
        g_mil_epoch.load(std::memory_order_acquire) == mep &&
        g_global_epoch.load(std::memory_order_acquire) == gep) {
        uint32_t expected_sq = slot.seq.load(std::memory_order_relaxed);
        if ((expected_sq & 1u) == 0u &&
            slot.seq.compare_exchange_strong(expected_sq, expected_sq + 1u, std::memory_order_acq_rel)) {
            slot.key      = key;
            slot.epoch    = ep;
            slot.state_fp = fp;
            slot.val      = computed;
            slot.seq.store(expected_sq + 2u, std::memory_order_release);
        }
    }
    return ret;
}

// 2. DBSP Province (GetTax / GetProd / GetManp) + GetMaxGarrison (0xA0E860)
constexpr uint32_t kMaxCachedProvs = 8192;

struct alignas(64) ProvDevSlot {
    std::atomic<uint32_t> local_epoch{2}; // even = stable, odd = recalc in progress
    std::atomic<uint32_t> seq{0}; // lock-free seqlock (odd=writing, even=stable)
    uint32_t tag_tax  = 0;        // (global_ep ^ owner_mod_ep)
    uint32_t lep_tax  = 0;
    int32_t  val_tax  = 0;
    uint32_t tag_prod = 0;
    uint32_t lep_prod = 0;
    int32_t  val_prod = 0;
    uint32_t tag_manp = 0;
    uint32_t lep_manp = 0;
    int32_t  val_manp = 0;
    uint32_t own_tax  = 0xFFFFFFFFu;
    uint32_t own_prod = 0xFFFFFFFFu;
    uint32_t own_manp = 0xFFFFFFFFu;
    uint32_t pad_[2]{};
};
static_assert(sizeof(ProvDevSlot) == 64, "ProvDevSlot must fit in 1 cache line");

// Dedicated 32-byte Seqlock slot for GetMaxGarrison (0xA0E860, 2.99M calls, 77.9% repeat)
struct alignas(32) ProvFortSlot {
    std::atomic<uint32_t> local_epoch{2};
    std::atomic<uint32_t> seq{0};
    uint32_t global_ep   = 0;
    uint32_t local_ep    = 0;
    uint32_t ctrl_mod_ep = 0;
    uint32_t ctrl_state  = 0xFFFFFFFFu; // (ctrl_cid << 8) | fort_state_0x8F4
    int32_t  val         = 0;
    uint32_t pad         = 0;
};
static_assert(sizeof(ProvFortSlot) == 32, "ProvFortSlot must be 32 bytes");

struct ProvPruneSlot {
    std::atomic<uint32_t> local_epoch{2};
    uint32_t cached_local  = 0;
    uint32_t cached_global = 0;
    uintptr_t beg   = 0;
    uintptr_t end   = 0;
    uintptr_t first = 0;
    uintptr_t last  = 0;
    int32_t min_expiry = INT32_MIN;
    int32_t last_date  = INT32_MAX;
};

// 64-byte Lock-Free Seqlock Fingerprint Cache for CProvince::UpdateTradePower (0xA21650 / 0xA20630)
// Covers 100% of inputs read by CalcTradePower (0xA20CA0 / 0xA1FC80):
//   prov+0xE8 (CTradeNode*), prov+0x470 (ctrl_cid -> tech[0x79] + ctrl_cmod+0x28D0[0x11]),
//   prov+0x468 (owner_cid), prov+0x958 (TC bit 0x04 + blockade bit 0x40), tc_entry[0x40] (0xB3BE30),
//   prov+0x998 (main CModifier[0x0F, 0x10]), prov+0x2438 (autonomy CModifier[0x10]),
//   plus live dev/autonomy/devastation + monthly ym_key + g_trade_power_epoch + g_session_epoch.
struct alignas(64) ProvTradePowerSlot {
    std::atomic<uint32_t> local_epoch{2};
    std::atomic<uint32_t> seq{0};
    uint64_t  ses_tp_ep   = 0; // (session_epoch << 32) | trade_power_epoch
    uintptr_t tn_ptr      = 0; // *(uintptr_t*)(prov + 0xE8)
    uint64_t  exact_ids   = 0; // ctrl_cid(16) | owner_cid(16) | flags958(8) | tc_dom(8) | tech(8) | own_valid(8)
    uint64_t  dev_aut_fp  = 0; // live raw autonomy + devastation + dev fingerprint
    uint32_t  lep         = 0;
    uint32_t  ctrl_mod_ep = 0;
    int32_t   val         = 0;
    uint32_t  ym_key      = 0; // (year << 4) | month
    uint64_t  pad         = 0;
};
static_assert(sizeof(ProvTradePowerSlot) == 64, "ProvTradePowerSlot must be 64 bytes");

ProvDevSlot*        g_prov_dev_slots   = nullptr;
ProvFortSlot*       g_prov_fort_slots  = nullptr;
ProvPruneSlot*      g_prov_prune_slots = nullptr;
ProvTradePowerSlot* g_prov_tp_slots    = nullptr;

__forceinline int32_t ResolveProvIdFast(const void* prov) {
    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) return -1;
    uintptr_t base = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
    uintptr_t p = reinterpret_cast<uintptr_t>(prov);
    if (!base || p < base) return -1;
    uintptr_t diff = p - base;
    if (diff >= static_cast<uintptr_t>(kMaxCachedProvs) * eu4::OFF_Province_Stride) return -1;
    if ((diff % eu4::OFF_Province_Stride) != 0) return -1;
    return static_cast<int32_t>(diff / eu4::OFF_Province_Stride);
}

__forceinline void BumpProvLocalEpochsByPid(int32_t pid, uint32_t delta) {
    if (pid >= 0 && static_cast<uint32_t>(pid) < kMaxCachedProvs) {
        if (g_prov_dev_slots)   g_prov_dev_slots[pid].local_epoch.fetch_add(delta, std::memory_order_release);
        if (g_prov_fort_slots)  g_prov_fort_slots[pid].local_epoch.fetch_add(delta, std::memory_order_release);
        if (g_prov_prune_slots) g_prov_prune_slots[pid].local_epoch.fetch_add(delta, std::memory_order_release);
        if (g_prov_tp_slots)    g_prov_tp_slots[pid].local_epoch.fetch_add(delta, std::memory_order_release);
    }
}

__forceinline void ResetStdStringInPlace(uint8_t* s) {
    const uint64_t cap = *reinterpret_cast<const uint64_t*>(s + 0x18);
    if (cap >= 0x10ULL) {
        char* buf = *reinterpret_cast<char* const*>(s);
        if (buf) buf[0] = '\0';
    } else {
        s[0] = '\0';
    }
    *reinterpret_cast<uint64_t*>(s + 0x10) = 0;
}

__forceinline void ResetStdVecInPlace(uint8_t* v, FnVoidPtr1 dtor_fn) {
    void* const beg = *reinterpret_cast<void* const*>(v + 0x00);
    void* const end = *reinterpret_cast<void* const*>(v + 0x08);
    if (beg != end) {
        dtor_fn(v);
        *reinterpret_cast<uint64_t*>(v + 0x00) = 0;
        *reinterpret_cast<uint64_t*>(v + 0x08) = 0;
        *reinterpret_cast<uint64_t*>(v + 0x10) = 0;
    }
}

__forceinline void FastAssignStdString(uint8_t* dst_s, const uint8_t* src_s) {
    const uint64_t slen = *reinterpret_cast<const uint64_t*>(src_s + 0x10);
    const uint64_t dcap = *reinterpret_cast<const uint64_t*>(dst_s + 0x18);
    const uint64_t scap = *reinterpret_cast<const uint64_t*>(src_s + 0x18);
    const char* sbuf = (scap >= 0x10ULL) ? *reinterpret_cast<const char* const*>(src_s) : reinterpret_cast<const char*>(src_s);
    if (slen <= dcap) {
        char* dbuf = (dcap >= 0x10ULL) ? *reinterpret_cast<char* const*>(dst_s) : reinterpret_cast<char*>(dst_s);
        if (slen > 0) {
            std::memcpy(dbuf, sbuf, static_cast<size_t>(slen));
        }
        dbuf[slen] = '\0';
        *reinterpret_cast<uint64_t*>(dst_s + 0x10) = slen;
    } else {
        fn_msvc_str_assign(dst_s, sbuf, static_cast<size_t>(slen));
    }
}

__forceinline void FastAssignStrVec(uint8_t* dv, const uint8_t* sv) {
    const uint8_t* sb = *reinterpret_cast<const uint8_t* const*>(sv + 0x00);
    const uint8_t* se = *reinterpret_cast<const uint8_t* const*>(sv + 0x08);
    uint8_t* db       = *reinterpret_cast<uint8_t* const*>(dv + 0x00);
    uint8_t* de       = *reinterpret_cast<uint8_t* const*>(dv + 0x08);
    if (sb == se && db == de) return;
    if (sb == se) {
        fn_vec_str_clear(dv);
        return;
    }
    const size_t sn   = static_cast<size_t>(se - sb) >> 5;
    const size_t dn   = static_cast<size_t>(de - db) >> 5;
    uint8_t* dc       = *reinterpret_cast<uint8_t* const*>(dv + 0x10);
    const size_t dcap = static_cast<size_t>(dc - db) >> 5;
    if (dn == 0 && sn <= dcap) {
        bool all_sso = true;
        for (size_t i = 0; i < sn; ++i) {
            if (*reinterpret_cast<const uint64_t*>(sb + i * 0x20 + 0x10) >= 0x10ULL) {
                all_sso = false;
                break;
            }
        }
        if (all_sso) {
            for (size_t i = 0; i < sn; ++i) {
                uint8_t* ds = db + i * 0x20;
                const uint8_t* ss = sb + i * 0x20;
                const uint64_t slen = *reinterpret_cast<const uint64_t*>(ss + 0x10);
                const uint64_t scap = *reinterpret_cast<const uint64_t*>(ss + 0x18);
                const char* sbuf = (scap >= 0x10ULL) ? *reinterpret_cast<const char* const*>(ss) : reinterpret_cast<const char*>(ss);
                if (slen > 0) std::memcpy(ds, sbuf, static_cast<size_t>(slen));
                ds[slen] = '\0';
                *reinterpret_cast<uint64_t*>(ds + 0x10) = slen;
                *reinterpret_cast<uint64_t*>(ds + 0x18) = 0xFULL;
            }
            *reinterpret_cast<uint8_t**>(dv + 0x08) = db + sn * 0x20;
            return;
        }
    }
    fn_vec_str_assign(dv, sb, se);
}

// Bit-exact zero-alloc fast path for CStaticModifier::operator= (0x329EE0 -> 0x1E5130 -> 0x8EA2D0).
// Handles BOTH sparse & flat (647-slot SSE2 scan) AND non-empty std::vector<std::string> (+0xE0/+0xF8)!
void* __fastcall Hook_CopyStaticModAssign(void* dst_v, const void* src_v) {
    if (!g_cfg.verify_mode && dst_v && src_v && dst_v != src_v && fn_vec_str_clear && fn_vec_str_assign && fn_vec_u32_reserve) {
        auto* d = static_cast<uint8_t*>(dst_v);
        const auto* s = static_cast<const uint8_t*>(src_v);
        if (d[0x10] != 0) {
            SC_HOT_INC(g_csm_m_dflat);
        } else if (*reinterpret_cast<void* const*>(s + 0xA8) != *reinterpret_cast<void* const*>(s + 0xB0) ||
                   *reinterpret_cast<void* const*>(d + 0xA8) != *reinterpret_cast<void* const*>(d + 0xB0)) {
            SC_HOT_INC(g_csm_m_vec);
        } else {
            const uintptr_t sc8_b = *reinterpret_cast<const uintptr_t*>(s + 0xC8);
            const uintptr_t sc8_e = *reinterpret_cast<const uintptr_t*>(s + 0xD0);
            const size_t sc8_bytes = sc8_e - sc8_b;
            uintptr_t dc8_b = *reinterpret_cast<const uintptr_t*>(d + 0xC8);
            uintptr_t dc8_cap = *reinterpret_cast<const uintptr_t*>(d + 0xD8);
            if (sc8_bytes > (dc8_cap - dc8_b)) {
                fn_vec_u32_reserve(d + 0xC8, sc8_bytes >> 2);
                dc8_b   = *reinterpret_cast<const uintptr_t*>(d + 0xC8);
                dc8_cap = *reinterpret_cast<const uintptr_t*>(d + 0xD8);
            }
            if (sc8_bytes > (dc8_cap - dc8_b)) {
                SC_HOT_INC(g_csm_m_c8);
            } else {
                const int32_t s_cnt = *reinterpret_cast<const int32_t*>(s + 0x64);
                const int32_t d_cap = *reinterpret_cast<const int32_t*>(d + 0x60);
                const auto* s_arr = *reinterpret_cast<const int32_t* const*>(s + 0x58);
                auto* d_arr = *reinterpret_cast<int32_t* const*>(d + 0x58);

                int32_t tmp_kv[64 * 2];
                int32_t out_cnt = 0;
                if (s_cnt > 0) {
                    if (!s_arr) {
                        out_cnt = -1;
                    } else if (s[0x10] != 0 && s_cnt >= 4) {
                        const __m128i v286 = _mm_set1_epi32(0x286);
                        int32_t i = 0;
                        const int32_t lim4 = s_cnt & ~3;
                        for (; i < lim4; i += 4) {
                            const __m128i a = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s_arr + i * 2));
                            const __m128i b = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s_arr + i * 2 + 4));
                            const __m128i keys = _mm_castps_si128(
                                _mm_shuffle_ps(_mm_castsi128_ps(a), _mm_castsi128_ps(b), _MM_SHUFFLE(2, 0, 2, 0)));
                            if (_mm_movemask_epi8(_mm_cmpeq_epi32(keys, v286)) != 0xFFFF) {
                                for (int j = 0; j < 4; ++j) {
                                    const int32_t k = s_arr[(i + j) * 2];
                                    if (k != 0x286) {
                                        if (out_cnt >= 64) { out_cnt = -1; break; }
                                        tmp_kv[out_cnt * 2]     = k;
                                        tmp_kv[out_cnt * 2 + 1] = s_arr[(i + j) * 2 + 1];
                                        ++out_cnt;
                                    }
                                }
                                if (out_cnt < 0) break;
                            }
                        }
                        if (out_cnt >= 0) {
                            for (; i < s_cnt; ++i) {
                                const int32_t k = s_arr[i * 2];
                                if (k != 0x286) {
                                    if (out_cnt >= 64) { out_cnt = -1; break; }
                                    tmp_kv[out_cnt * 2]     = k;
                                    tmp_kv[out_cnt * 2 + 1] = s_arr[i * 2 + 1];
                                    ++out_cnt;
                                }
                            }
                        }
                    } else {
                        for (int32_t i = 0; i < s_cnt; ++i) {
                            const int32_t k = s_arr[i * 2];
                            if (k != 0x286) {
                                if (out_cnt >= 64) { out_cnt = -1; break; }
                                tmp_kv[out_cnt * 2]     = k;
                                tmp_kv[out_cnt * 2 + 1] = s_arr[i * 2 + 1];
                                ++out_cnt;
                            }
                        }
                    }
                }

                if (out_cnt < 0 || out_cnt > d_cap || (out_cnt > 0 && d_arr == nullptr)) {
                    SC_HOT_INC(g_csm_m_cap);
                } else {
                    using FnGetNameStr = const uint8_t*(__fastcall*)(const void*);
                    const auto* svt = *reinterpret_cast<void* const* const*>(s);
                    const uint8_t* s_name = reinterpret_cast<FnGetNameStr>(svt[0x40 / 8])(s);
                    if (!s_name || !fn_msvc_str_assign) {
                        SC_HOT_INC(g_csm_m_str);
                    } else {
                        FastAssignStdString(d + 0x18, s_name);
                        if (out_cnt > 0) {
                            std::memcpy(d_arr, tmp_kv, static_cast<size_t>(out_cnt) * 8u);
                        }
                        *reinterpret_cast<int32_t*>(d + 0x64) = out_cnt;
                        d[0xC0] = s[0xC0];
                        if (sc8_bytes > 0) {
                            std::memcpy(reinterpret_cast<void*>(dc8_b), reinterpret_cast<const void*>(sc8_b), sc8_bytes);
                        }
                        *reinterpret_cast<uintptr_t*>(d + 0xD0) = dc8_b + sc8_bytes;
                        FastAssignStrVec(d + 0xE0, s + 0xE0);
                        FastAssignStrVec(d + 0xF8, s + 0xF8);
                        FastAssignStdString(d + 0x110, s + 0x110);
                        FastAssignStdString(d + 0x130, s + 0x130);
                        d[0x150] = s[0x150];
                        d[0x151] = s[0x151];
                        d[0x152] = s[0x152];
                        *reinterpret_cast<int32_t*>(d + 0x154) = *reinterpret_cast<const int32_t*>(s + 0x154);
                        FastAssignStdString(d + 0x158, s + 0x158);
                        SC_HOT_INC(g_csm_fast);
                        return dst_v;
                    }
                }
            }
        }
    }
    SC_HOT_INC(g_csm_fbk);
    return g_orig_copy_static_mod_assign(dst_v, src_v);
}

__forceinline void ResetCModifierInPlace(uint8_t* m) {
    *reinterpret_cast<int32_t*>(m + 0x08) = 0x165;
    m[0x10] = 0;
    m[0x11] = 0;
    m[0x12] = 0;
    ResetStdStringInPlace(m + 0x18);
    // m + 0x38 is std::vector<const CModifier*> (POD pointers, verified at 0x8EAC0):
    *reinterpret_cast<void**>(m + 0x40) = *reinterpret_cast<void* const*>(m + 0x38);
    // Exact 0x32A1F9 + 0x1B22D0 behavior: set size=0, preserve existing CSmallArray capacity!
    *reinterpret_cast<int32_t*>(m + 0x64) = 0;
    ResetStdVecInPlace(m + 0xA8, fn_vec_094300);
}

__forceinline void ResetCNamedModifierInPlace(uint8_t* nm) {
    ResetCModifierInPlace(nm);
    nm[0xC0] = 0;
    // nm + 0xC8 is std::vector<uint32_t> (verified POD 4B stride at 0x1E518A): vec.clear() preserves capacity!
    *reinterpret_cast<void**>(nm + 0xD0) = *reinterpret_cast<void* const*>(nm + 0xC8);
    // nm + 0xE0 / 0xF8 are std::vector<std::string>: 0x215610 clears elements while preserving vector capacity!
    if (*reinterpret_cast<void* const*>(nm + 0xE0) != *reinterpret_cast<void* const*>(nm + 0xE8)) {
        fn_vec_str_clear(nm + 0xE0);
    }
    if (*reinterpret_cast<void* const*>(nm + 0xF8) != *reinterpret_cast<void* const*>(nm + 0x100)) {
        fn_vec_str_clear(nm + 0xF8);
    }
    ResetStdStringInPlace(nm + 0x110);
    ResetStdStringInPlace(nm + 0x130);
    nm[0x150] = 0;
    nm[0x151] = 0;
    nm[0x152] = 0;
    *reinterpret_cast<int32_t*>(nm + 0x154) = -1;
    ResetStdStringInPlace(nm + 0x158);
}

void ResetProvinceModifierInPlace(uint8_t* pm, void* prov) {
    *reinterpret_cast<int32_t*>(pm + 0x00) = 0;
    *reinterpret_cast<void**>(pm + 0x08)   = prov;
    ResetCModifierInPlace(pm + 0x10);
    *reinterpret_cast<void**>(pm + 0xD0)   = prov;
    ResetCModifierInPlace(pm + 0xD8);
    ResetStdStringInPlace(pm + 0x198);
    for (int i = 0; i < 21; ++i) {
        ResetCNamedModifierInPlace(pm + 0x1B8 + i * 0x178);
    }
    ResetCModifierInPlace(pm + 0x2090);
    ResetCNamedModifierInPlace(pm + 0x2150);
    ResetCNamedModifierInPlace(pm + 0x22C8);
    *reinterpret_cast<uint64_t*>(pm + 0x2440) = 0;
    *reinterpret_cast<uint64_t*>(pm + 0x2448) = 0;
    pm[0x2450] = 0;
    *reinterpret_cast<uint32_t*>(pm + 0x2454) = 0;
    *reinterpret_cast<uint32_t*>(pm + 0x2458) = 0;
    *reinterpret_cast<uint32_t*>(pm + 0x245C) = 0;
    *reinterpret_cast<uint32_t*>(pm + 0x2460) = 0;
}

struct ProvCalcCtx {
    void*   pm;
    void*   owner_c;
    void*   ctrl_c;
    void*   eff_c;
    void*   prov;
    void*   static_mods;
    int32_t out_2460;
    int32_t pad;
};

__forceinline int32_t ClampModValue(void* cmod, uintptr_t mgr_off, int32_t val) {
    const uintptr_t mgr = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_ModHookMgr);
    if (mgr) {
        void* hobj = *reinterpret_cast<void* const*>(mgr + mgr_off);
        if (hobj) {
            using FnModHook = void(__fastcall*)(void*, int32_t*, void*, int32_t*);
            auto* vt = *reinterpret_cast<void* const* const*>(hobj);
            int32_t tmp_in = val, tmp_out = val;
            reinterpret_cast<FnModHook>(vt[0x08 / 8])(hobj, &tmp_out, cmod, &tmp_in);
            val = tmp_out;
        }
    }
    return val;
}

__forceinline int32_t ReadModKey0x66(uint8_t* cmod) {
    int32_t val = 0;
    if (cmod[0x10] != 0) {
        const auto* flat = *reinterpret_cast<const uint8_t* const*>(cmod + 0x58);
        val = *reinterpret_cast<const int32_t*>(flat + 0x334);
    } else {
        const int32_t cnt = *reinterpret_cast<const int32_t*>(cmod + 0x64);
        const auto* arr = *reinterpret_cast<const int32_t* const*>(cmod + 0x58);
        for (int32_t i = 0; i < cnt; ++i) {
            if (arr[i * 2] == 0x66) { val = arr[i * 2 + 1]; break; }
        }
    }
    return ClampModValue(cmod, 0x2680, val);
}

// Zero detour thunk overhead; falls back to native 0x8EA420 on ref growth, flat source, or rare key > 0x286.
__forceinline void FastAddRefToFlat(uint8_t* d, const void* src_v) {
    const auto* s = static_cast<const uint8_t*>(src_v);
    auto* d_arr       = *reinterpret_cast<int32_t* const*>(d + 0x58);
    void** ref_end    = *reinterpret_cast<void** const*>(d + 0x40);
    void** ref_cap    = *reinterpret_cast<void** const*>(d + 0x48);
    const int32_t scnt = *reinterpret_cast<const int32_t*>(s + 0x64);
    if (d[0x10] != 0 && s[0x10] == 0 && d_arr && ref_end < ref_cap) {
        if (scnt <= 0) {
            *ref_end = const_cast<void*>(src_v);
            *reinterpret_cast<void***>(d + 0x40) = ref_end + 1;
            return;
        }
        const auto* s_arr = *reinterpret_cast<const int32_t* const*>(s + 0x58);
        if (s_arr) {
            bool ok = true;
            for (int32_t i = 0; i < scnt; ++i) {
                if (static_cast<uint32_t>(s_arr[i * 2]) > 0x286u) { ok = false; break; }
            }
            if (ok) {
                for (int32_t i = 0; i < scnt; ++i) {
                    const int32_t k = s_arr[i * 2];
                    if (k != 0x286) {
                        d_arr[k * 2]      = k;
                        d_arr[k * 2 + 1] += s_arr[i * 2 + 1];
                    }
                }
                *ref_end = const_cast<void*>(src_v);
                *reinterpret_cast<void***>(d + 0x40) = ref_end + 1;
                return;
            }
        }
    }
    fn_cmod_add_ref(d, src_v);
}

// Prefetched zero-call replacement for ProvCalc36 Slot 1 (0x95F330, 9.6% of ProvCalcMod).
void FastProvSlot01_TempMods(ProvCalcCtx* ctx) {
    auto* pm_cmod = reinterpret_cast<uint8_t*>(ctx->pm) + 0x10;
    const auto* prov = reinterpret_cast<const uint8_t*>(ctx->prov);
    const auto* p    = *reinterpret_cast<const uint8_t* const* const*>(prov + 0x2F0);
    const auto* pend = *reinterpret_cast<const uint8_t* const* const*>(prov + 0x2F8);
    for (; p < pend; ++p) {
        if (p + 2 < pend && p[2]) {
            _mm_prefetch(reinterpret_cast<const char*>(p[2]), _MM_HINT_T0);
        }
        if (!*p) continue;
        const void* mdef = *reinterpret_cast<const void* const*>(*p + 0x30);
        if (!mdef) continue;
        FastAddRefToFlat(pm_cmod, mdef);
    }
}

// Zero-alloc in-place replacement for ProvCalc36 Slot 17 (0x95F390 + 0x9FCAD0, 12.4% of ProvCalcMod).
// Eliminates 730K stack-allocated 0x178-byte CNamedModifier copy-ctors, move-assigns, and 6-dtor heap teardowns!
void FastProvSlot17_DevAndLocal(ProvCalcCtx* ctx) {
    const auto* prov = reinterpret_cast<const uint8_t*>(ctx->prov);
    if ((*reinterpret_cast<const uint64_t*>(prov + 0x468) >> 56) == 0) return;

    auto* pm = reinterpret_cast<uint8_t*>(ctx->pm);
    auto* sm = reinterpret_cast<const uint8_t*>(ctx->static_mods);

    // Part A (0x95F3BF..0x95F428)
    const int32_t ebx = *reinterpret_cast<const int32_t*>(prov + 0x2E8);
    if (*reinterpret_cast<const int32_t*>(prov + 0x590) <= 0 && ebx > 0) {
        void* r14 = *reinterpret_cast<void* const*>(sm + 0x430);
        auto* vt = *reinterpret_cast<void* const* const*>(r14);
        if (reinterpret_cast<FnBoolPtr1>(vt[0x90 / 8])(r14)) {
            uint8_t* dst_a = pm + 0x1648;
            Hook_CopyStaticModAssign(dst_a, r14);
            int32_t scale_a = ebx;
            fn_cmod_scale(dst_a, &scale_a);
            FastAddRefToFlat(pm + 0x10, dst_a);
        }
    }

    // Part B (0x95F428..0x95F584 + 0x9FCAD0): operate directly in-place on pm + 0x14D0!
    uint8_t* dst = pm + 0x14D0;
    const void* src500 = *reinterpret_cast<const void* const*>(sm + 0x500);
    Hook_CopyStaticModAssign(dst, src500);

    if (dst[0x10] != 0) {
        auto* flat = *reinterpret_cast<int32_t* const*>(dst + 0x58);
        flat[0x50 / 4] = 0x0A;
        flat[0x54 / 4] = 1000;
    } else {
        const int32_t cnt = *reinterpret_cast<const int32_t*>(dst + 0x64);
        auto* arr = *reinterpret_cast<int32_t* const*>(dst + 0x58);
        bool found = false;
        for (int32_t i = 0; i < cnt; ++i) {
            if (arr[i * 2] == 0x0A) {
                arr[i * 2 + 1] = 1000;
                found = true;
                break;
            }
        }
        if (!found) {
            int32_t key_a = 0x0A;
            int32_t val_1000 = 1000;
            fn_smallarr_insert(dst + 0x50, &key_a, &val_1000);
        }
    }

    const int32_t pid = *reinterpret_cast<const int32_t*>(prov + 0x20);
    const uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    const auto* arr2640 = *reinterpret_cast<const int32_t* const*>(gs + 0x2640);
    int32_t scale_b = arr2640[pid];
    fn_cmod_scale(dst, &scale_b);

    int32_t out_a = 0;
    if (dst[0x10] != 0) {
        const auto* flat = *reinterpret_cast<const int32_t* const*>(dst + 0x58);
        out_a = flat[0x54 / 4];
    } else {
        const int32_t cnt = *reinterpret_cast<const int32_t*>(dst + 0x64);
        const auto* arr = *reinterpret_cast<const int32_t* const*>(dst + 0x58);
        for (int32_t i = 0; i < cnt; ++i) {
            if (arr[i * 2] == 0x0A) { out_a = arr[i * 2 + 1]; break; }
        }
    }

    ctx->out_2460 = ClampModValue(dst, 0x400, out_a);
    FastAddRefToFlat(pm + 0x10, dst);
}

// Zero-Alloc Replacement for ProvCalc36 Slot 31 (0x95DCC0, 60.6% = 4.01s + 1.7s rst teardown!)
// For the ~99% non-manufactory buildings, passes the immortal static CBuildingModifier directly to
// CModifier::AddRef (0x8EA420), eliminating ~11M new(0x150) + deep-copy + new(0x18) shared_ptr + delete pairs!
void FastProvSlot31_Buildings(ProvCalcCtx* ctx) {
    auto* pm   = reinterpret_cast<uint8_t*>(ctx->pm);
    auto* prov = reinterpret_cast<uint8_t*>(ctx->prov);
    const auto* p    = *reinterpret_cast<const uint8_t* const*>(prov + 0x3B0);
    const auto* pend = *reinterpret_cast<const uint8_t* const*>(prov + 0x3B8);
    const void* trade_good = *reinterpret_cast<const void* const*>(prov + 0x458);
    int32_t ebp = 0;

    for (; p < pend; p += 0x10) {
        auto* bldg = *reinterpret_cast<uint8_t* const*>(p);
        if (!bldg) continue;
        if (*reinterpret_cast<const int32_t*>(bldg + 0x14) == 0) continue;
        if (ctx->ctrl_c != ctx->owner_c && bldg[0x69] != 0) continue;

        if (bldg[0x778] != 0) {
            pm[0x2450] = 1;
            ebp += ReadModKey0x66(bldg + 0x70) / 1000;
        }

        void* src_mod = bldg + 0x70;
        if (bldg[0x6B] != 0) {
            const int32_t gcnt = *reinterpret_cast<const int32_t*>(bldg + 0x75C);
            if (gcnt > 0) {
                const auto* garr = *reinterpret_cast<const void* const* const*>(bldg + 0x750);
                for (int32_t i = 0; i < gcnt; ++i) {
                    if (garr[i] == trade_good) { src_mod = bldg + 0x1E0; break; }
                }
            }
        }

        bool has_mfg = false;
        const int32_t mcnt = *reinterpret_cast<const int32_t*>(bldg + 0x774);
        if (mcnt > 0) {
            const auto* marr = *reinterpret_cast<const void* const* const*>(bldg + 0x768);
            for (int32_t i = 0; i < mcnt; ++i) {
                if (marr[i] == trade_good) { has_mfg = true; break; }
            }
        }

        if (!has_mfg) {
            FastAddRefToFlat(pm + 0x10, src_mod);
        } else {
            void* copy = fn_op_new(0x150);
            fn_copy_static_mod(copy, src_mod);
            int32_t scale1000 = 1000;
            fn_cmod_add_scaled(copy, bldg + 0x350, &scale1000);
            void* owned = copy;
            fn_cmod_add_owned(pm + 0x10, &owned);
            if (owned) {
                auto* vt = *reinterpret_cast<void* const* const*>(owned);
                reinterpret_cast<void(__fastcall*)(void*, int)>(vt[0])(owned, 1);
            }
        }
    }

    const int32_t total_fort = ReadModKey0x66(pm + 0x10) / 1000;
    *reinterpret_cast<int32_t*>(pm + 0x2458) = total_fort;
    *reinterpret_cast<int32_t*>(pm + 0x2454) = total_fort - ebp;

    const auto* owner_c = reinterpret_cast<const uint8_t*>(ctx->owner_c);
    if (owner_c && *reinterpret_cast<const int32_t*>(owner_c + 0x14B8) == *reinterpret_cast<const int32_t*>(prov + 0x20) && ebp < 1) {
        *reinterpret_cast<int32_t*>(pm + 0x2458) = *reinterpret_cast<const int32_t*>(pm + 0x2454);
    }
}

void RunProvCalcMod36Fast(uint8_t* pm, bool sample_slots) {
    *reinterpret_cast<int32_t*>(pm + 0x00) = 1;
    pm[0x20] = 1;
    {
        auto* vt = *reinterpret_cast<void* const* const*>(pm + 0x10);
        auto vfn48 = reinterpret_cast<FnVoidPtr1>(vt[0x48 / 8]);
        vfn48(pm + 0x10);
    }
    auto* prov = *reinterpret_cast<uint8_t* const*>(pm + 0x08);
    uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
    const auto* carr  = cm ? *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array) : nullptr;
    const int32_t ccnt = (cm && carr) ? *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C) : 0;
    const uint64_t own_tag = *reinterpret_cast<const uint64_t*>(prov + 0x468);
    const uint64_t ctl_tag = *reinterpret_cast<const uint64_t*>(prov + 0x470);
    const int16_t own_cid = static_cast<int16_t>(own_tag >> 32);
    const int16_t ctl_cid = static_cast<int16_t>(ctl_tag >> 32);
    void* owner_c = (own_cid >= 0 && static_cast<int32_t>(own_cid) < ccnt) ? reinterpret_cast<void*>(carr[own_cid]) : nullptr;
    void* ctrl_c  = (ctl_cid >= 0 && static_cast<int32_t>(ctl_cid) < ccnt) ? reinterpret_cast<void*>(carr[ctl_cid]) : nullptr;
    void* eff_c   = owner_c;
    if ((ctl_tag >> 56) != 0 && static_cast<uint8_t>(ctl_tag >> 48) != 7) {
        const int32_t reb = *reinterpret_cast<const int32_t*>(g_eu4_base + eu4::RVA_g_TagReb);
        const int32_t pir = *reinterpret_cast<const int32_t*>(g_eu4_base + eu4::RVA_g_TagPir);
        const int32_t nat = *reinterpret_cast<const int32_t*>(g_eu4_base + eu4::RVA_g_TagNat);
        if (ctl_cid != reb && ctl_cid != pir && ctl_cid != nat) eff_c = ctrl_c;
    }

    ProvCalcCtx ctx{ pm, owner_c, ctrl_c, eff_c, prov, fn_get_static_mods(), 0, 0 };
    const auto* tbl = reinterpret_cast<const FnVoidPtr1*>(g_eu4_base + eu4::RVA_Tbl_ProvCalc36);
    if (sample_slots) {
        for (int s = 0; s < 36; ++s) {
            uint64_t t0 = __rdtsc();
            if (s == 1)       FastProvSlot01_TempMods(&ctx);
            else if (s == 17) FastProvSlot17_DevAndLocal(&ctx);
            else if (s == 31) FastProvSlot31_Buildings(&ctx);
            else              tbl[s](&ctx);
            uint64_t t1 = __rdtsc();
            g_pcm_slot_cyc[s].fetch_add(t1 - t0, std::memory_order_relaxed);
        }
    } else {
        tbl[0](&ctx);
        FastProvSlot01_TempMods(&ctx);
        for (int s = 2; s < 17; ++s) tbl[s](&ctx);
        FastProvSlot17_DevAndLocal(&ctx);
        for (int s = 18; s < 31; ++s) tbl[s](&ctx);
        FastProvSlot31_Buildings(&ctx);
        for (int s = 32; s < 36; ++s) tbl[s](&ctx);
    }

    int32_t edi = 0;
    if (pm[0x20] != 0) {
        const auto* flat = *reinterpret_cast<const uint8_t* const*>(pm + 0x68);
        edi = *reinterpret_cast<const int32_t*>(flat + 0x54);
    } else {
        const int32_t cnt = *reinterpret_cast<const int32_t*>(pm + 0x74);
        const auto* arr = *reinterpret_cast<const int32_t* const*>(pm + 0x68);
        for (int32_t i = 0; i < cnt; ++i) {
            if (arr[i * 2] == 0x0A) { edi = arr[i * 2 + 1]; break; }
        }
    }
    *reinterpret_cast<int32_t*>(pm + 0x245C) = ClampModValue(pm + 0x10, 0x400, edi);
    *reinterpret_cast<int32_t*>(pm + 0x2460) = ctx.out_2460;
    *reinterpret_cast<int32_t*>(pm + 0x00)   = 2;
}

void __fastcall Hook_ProvCalcMod(void* prov) {
    if (tl_suppress_prov_cm > 0) {
        return;
    }
    bool sample_qpc = false;
    bool sample_slots = false;
    LARGE_INTEGER q0{}, q1{}, q2{};
    if (g_cfg.log_bench) {
        uint64_t call_n = g_prov_cm_calls.fetch_add(1u, std::memory_order_relaxed);
        sample_qpc   = ((call_n & 15u) == 0u);
        sample_slots = ((call_n & 63u) == 0u);
        if (sample_qpc) QueryPerformanceCounter(&q0);
    }

    // Odd local_epoch signals recalculation in progress; exit restores even parity.
    const int32_t pid = prov ? ResolveProvIdFast(prov) : -1;
    BumpProvLocalEpochsByPid(pid, 1u);
    struct ProvEpochGuard {
        int32_t pid;
        ~ProvEpochGuard() { BumpProvLocalEpochsByPid(pid, 1u); }
    } ep_guard{pid};

    bool use_fast = !g_cfg.verify_mode && prov && fn_dbg_logger_inst && fn_get_static_mods &&
                    fn_vec_094300 && fn_cmod_add_ref && fn_op_new && fn_copy_static_mod &&
                    fn_cmod_add_scaled && fn_cmod_add_owned && fn_cmod_scale &&
                    fn_smallarr_insert && g_orig_copy_static_mod_assign;
    if (use_fast) {
        const auto* dbg = reinterpret_cast<const uint8_t*>(fn_dbg_logger_inst());
        if (dbg && (dbg[0x38] & 1u) != 0) use_fast = false;
    }
    auto* pb = reinterpret_cast<uint8_t*>(prov);
    if (use_fast && *reinterpret_cast<const int32_t*>(pb + 0x988 + 0x18) != 0x165) {
        use_fast = false;
    }

    if (!use_fast) {
        g_orig_prov_cm(prov);
        if (sample_qpc) {
            QueryPerformanceCounter(&q2);
            g_prov_cm_qpc.fetch_add((q2.QuadPart - q0.QuadPart) * 16LL, std::memory_order_relaxed);
        }
        return;
    }

    ResetProvinceModifierInPlace(pb + 0x988, prov);
    if (sample_qpc) QueryPerformanceCounter(&q1);

    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (gs && *reinterpret_cast<const uint8_t*>(gs + 0x7485) == 0 &&
        *reinterpret_cast<const uint8_t*>(gs + 0x2520) != 0 &&
        *reinterpret_cast<const int32_t*>(pb + 0x20) != 0) {
        RunProvCalcMod36Fast(pb + 0x988, sample_slots);
    }

    if (sample_qpc) {
        QueryPerformanceCounter(&q2);
        g_prov_cm_rst_qpc.fetch_add((q1.QuadPart - q0.QuadPart) * 16LL, std::memory_order_relaxed);
        g_prov_cm_c36_qpc.fetch_add((q2.QuadPart - q1.QuadPart) * 16LL, std::memory_order_relaxed);
        g_prov_cm_qpc.fetch_add((q2.QuadPart - q0.QuadPart) * 16LL, std::memory_order_relaxed);
    }
}

uint64_t __fastcall Hook_ProvSetFortMaint(uint64_t prov, uint64_t a2, uint64_t a3, uint64_t a4) {
    const int32_t pid = prov ? ResolveProvIdFast(reinterpret_cast<const void*>(prov)) : -1;
    BumpProvLocalEpochsByPid(pid, 1u);
    uint64_t r = g_orig_set_fort_maint(prov, a2, a3, a4);
    BumpProvLocalEpochsByPid(pid, 1u);
    return r;
}

__forceinline bool ComputeProvCapTag(uint64_t own_raw, int32_t pid, uint32_t& out_cap_tag) {
    out_cap_tag = 0u;
    if ((own_raw >> 56) == 0) return true;
    const uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
    if (!cm) return false;
    const int32_t ccnt = *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C);
    const auto* carr   = *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array);
    const int16_t ocid = static_cast<int16_t>(own_raw >> 32);
    if (!carr || ocid < 0 || static_cast<int32_t>(ocid) >= ccnt || !carr[ocid]) return true;
    const auto* owner_c = reinterpret_cast<const uint8_t*>(carr[ocid]);
    const bool is_cap = (*reinterpret_cast<const int32_t*>(owner_c + 0x14B8) == pid);
    if (!is_cap) return true;
    if (*reinterpret_cast<const void* const*>(owner_c + 0x9A78) != nullptr) return false;
    out_cap_tag = 0x55AA55AAu;
    return true;
}

template <int Kind>
int32_t* __fastcall Hook_ProvGetDev(void* prov, int32_t* out_fixed, uint8_t include_mods, void* out_tooltip) {
    FnProvGetDev orig_fn = (Kind == 0) ? g_orig_get_tax : ((Kind == 1) ? g_orig_get_prod : g_orig_get_manp);
    if (!prov || !out_fixed || include_mods == 0 || out_tooltip != nullptr || !g_prov_dev_slots) {
        return orig_fn(prov, out_fixed, include_mods, out_tooltip);
    }

    int32_t pid = ResolveProvIdFast(prov);
    if (pid < 0 || static_cast<uint32_t>(pid) >= kMaxCachedProvs) {
        return orig_fn(prov, out_fixed, include_mods, out_tooltip);
    }

    SC_HOT_INC(g_dev_calls);

    ProvDevSlot& s = g_prov_dev_slots[pid];
    const uint32_t lep = s.local_epoch.load(std::memory_order_acquire);
    if ((lep & 1u) != 0u) {
        return orig_fn(prov, out_fixed, include_mods, out_tooltip);
    }

    const auto* pb = reinterpret_cast<const uint8_t*>(prov);
    const uint64_t own_raw = *reinterpret_cast<const uint64_t*>(pb + 0x468);
    uint32_t cap_tag = 0u;
    if (!ComputeProvCapTag(own_raw, pid, cap_tag)) {
        return orig_fn(prov, out_fixed, include_mods, out_tooltip);
    }

    const uint32_t gep = g_global_epoch.load(std::memory_order_acquire);
    const uint32_t own_cid = static_cast<uint32_t>(own_raw >> 32);
    const uint32_t cme = ((own_raw >> 56) != 0) ? GetCountryModEpoch(static_cast<int16_t>(own_cid)) : 0u;
    // Hash live raw development + autonomy (offsets verified in calcmod_accel Slot38) so mid-day dev/autonomy writes never hit stale cache!
    const uint32_t raw_dev = static_cast<uint32_t>(*reinterpret_cast<const int32_t*>(
        pb + ((Kind == 0) ? 0x3E4 : ((Kind == 1) ? 0x3E8 : 0x3E0))));
    const uint32_t raw_aut = static_cast<uint32_t>(*reinterpret_cast<const int32_t*>(pb + 0x428));
    const uint32_t tag = (gep * 0x9E3779B1u) ^ (cme * 0x85EBCA77u) ^ (raw_dev * 0xC2B2AE35u) ^
                         (raw_aut * 0x27D4EB2Fu) ^ cap_tag ^ 1u;

    uint32_t sq1 = s.seq.load(std::memory_order_acquire);
    if ((sq1 & 1u) == 0u) {
        uint32_t c_tag = (Kind == 0) ? s.tag_tax  : ((Kind == 1) ? s.tag_prod  : s.tag_manp);
        uint32_t c_lep = (Kind == 0) ? s.lep_tax  : ((Kind == 1) ? s.lep_prod  : s.lep_manp);
        int32_t  c_val = (Kind == 0) ? s.val_tax  : ((Kind == 1) ? s.val_prod  : s.val_manp);
        uint32_t c_own = (Kind == 0) ? s.own_tax  : ((Kind == 1) ? s.own_prod  : s.own_manp);
        std::atomic_thread_fence(std::memory_order_acquire);
        uint32_t sq2 = s.seq.load(std::memory_order_relaxed);
        if (sq1 == sq2 && c_tag == tag && c_lep == lep && c_own == own_cid) {
            SC_HOT_INC(g_dev_hits);
            if (g_cfg.verify_mode) {
                int32_t orig_v = 0;
                int32_t* ret = orig_fn(prov, &orig_v, include_mods, out_tooltip);
                if (orig_v != c_val) {
                    LogSimVerifyMismatch(g_dev_mismatches, 1u,
                        "ProvDev(kind=%d) pid=%d cached=%d orig=%d", Kind, pid, c_val, orig_v);
                }
                *out_fixed = orig_v;
                return (ret == &orig_v) ? out_fixed : ret;
            }
            *out_fixed = c_val;
            return out_fixed;
        }
    }

    int32_t* ret = orig_fn(prov, out_fixed, include_mods, out_tooltip);
    int32_t computed = *out_fixed;

    const uint32_t post_cme = ((own_raw >> 56) != 0) ? GetCountryModEpoch(static_cast<int16_t>(own_cid)) : 0u;
    if (s.local_epoch.load(std::memory_order_acquire) == lep &&
        g_global_epoch.load(std::memory_order_acquire) == gep &&
        post_cme == cme) {
        uint32_t expected_sq = s.seq.load(std::memory_order_relaxed);
        if ((expected_sq & 1u) == 0u &&
            s.seq.compare_exchange_strong(expected_sq, expected_sq + 1u, std::memory_order_acq_rel)) {
            if (Kind == 0) {
                s.val_tax = computed; s.own_tax = own_cid; s.lep_tax = lep; s.tag_tax = tag;
            } else if (Kind == 1) {
                s.val_prod = computed; s.own_prod = own_cid; s.lep_prod = lep; s.tag_prod = tag;
            } else {
                s.val_manp = computed; s.own_manp = own_cid; s.lep_manp = lep; s.tag_manp = tag;
            }
            s.seq.store(expected_sq + 2u, std::memory_order_release);
        }
    }
    return ret;
}

// CProvince::GetDevelopment (0xA0D180) Fused ProvDevSlot + Seqlock Cache
struct alignas(32) ProvTotDevSlot {
    std::atomic<uint32_t> seq{0};
    uint32_t tag   = 0;
    uint32_t lep   = 0;
    uint32_t own   = 0xFFFFFFFFu;
    int32_t  val   = 0;
    uint32_t flags = 0;
    uint64_t pad   = 0;
};
static_assert(sizeof(ProvTotDevSlot) == 32, "ProvTotDevSlot must be 32 bytes");
ProvTotDevSlot* g_prov_totdev_slots = nullptr;

int32_t* __fastcall Hook_ProvGetTotalDev(void* prov, int32_t* out_fixed, uint8_t base_only, uint8_t include_mods, void* out_tooltip) {
    if (!prov || !out_fixed || out_tooltip != nullptr || !g_prov_dev_slots || !g_prov_totdev_slots) {
        return g_orig_prov_totdev(prov, out_fixed, base_only, include_mods, out_tooltip);
    }
    const int32_t pid = ResolveProvIdFast(prov);
    if (pid < 0 || static_cast<uint32_t>(pid) >= kMaxCachedProvs) {
        return g_orig_prov_totdev(prov, out_fixed, base_only, include_mods, out_tooltip);
    }

    SC_HOT_INC(g_prov_totdev_calls);

    ProvDevSlot& s = g_prov_dev_slots[pid];
    const uint32_t lep = s.local_epoch.load(std::memory_order_acquire);
    if ((lep & 1u) != 0u) {
        return g_orig_prov_totdev(prov, out_fixed, base_only, include_mods, nullptr);
    }

    const auto* pb = reinterpret_cast<const uint8_t*>(prov);
    const uint64_t own_raw = *reinterpret_cast<const uint64_t*>(pb + 0x468);
    uint32_t cap_tag = 0u;
    if (!ComputeProvCapTag(own_raw, pid, cap_tag)) {
        return g_orig_prov_totdev(prov, out_fixed, base_only, include_mods, nullptr);
    }

    if (base_only != 0) {
        const uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
        if (gs) {
            const auto* gs_b = reinterpret_cast<const uint8_t*>(gs);
            if (gs_b[0x7484] == 0 && gs_b[0x7480] == 0) {
                return g_orig_prov_totdev(prov, out_fixed, base_only, include_mods, nullptr);
            }
        }
    }

    const uint32_t gep = g_global_epoch.load(std::memory_order_acquire);
    const uint32_t own_cid = static_cast<uint32_t>(own_raw >> 32);
    const uint32_t cme = ((own_raw >> 56) != 0) ? GetCountryModEpoch(static_cast<int16_t>(own_cid)) : 0u;
    const uint32_t raw_manp = static_cast<uint32_t>(*reinterpret_cast<const int32_t*>(pb + 0x3E0));
    const uint32_t raw_tax  = static_cast<uint32_t>(*reinterpret_cast<const int32_t*>(pb + 0x3E4));
    const uint32_t raw_prod = static_cast<uint32_t>(*reinterpret_cast<const int32_t*>(pb + 0x3E8));
    const uint32_t raw_aut  = static_cast<uint32_t>(*reinterpret_cast<const int32_t*>(pb + 0x428));

    if (base_only == 0 && include_mods != 0) {
        const uint32_t base_h = (gep * 0x9E3779B1u) ^ (cme * 0x85EBCA77u) ^ (raw_aut * 0x27D4EB2Fu) ^ cap_tag ^ 1u;
        const uint32_t tag_t  = base_h ^ (raw_tax  * 0xC2B2AE35u);
        const uint32_t tag_p  = base_h ^ (raw_prod * 0xC2B2AE35u);
        const uint32_t tag_m  = base_h ^ (raw_manp * 0xC2B2AE35u);

        const uint32_t sq1 = s.seq.load(std::memory_order_acquire);
        if ((sq1 & 1u) == 0u) {
            const uint32_t ct = s.tag_tax,  clt = s.lep_tax,  cot = s.own_tax;
            const uint32_t cp = s.tag_prod, clp = s.lep_prod, cop = s.own_prod;
            const uint32_t cm = s.tag_manp, clm = s.lep_manp, com = s.own_manp;
            const int32_t  vt = s.val_tax,  vp  = s.val_prod, vm  = s.val_manp;
            std::atomic_thread_fence(std::memory_order_acquire);
            const uint32_t sq2 = s.seq.load(std::memory_order_relaxed);
            if (sq1 == sq2 &&
                ct == tag_t && clt == lep && cot == own_cid &&
                cp == tag_p && clp == lep && cop == own_cid &&
                cm == tag_m && clm == lep && com == own_cid) {
                const int32_t sum = vt + vp + vm;
                SC_HOT_INC(g_prov_totdev_hits);
                if (g_cfg.verify_mode) {
                    int32_t orig_v = 0;
                    int32_t* ret = g_orig_prov_totdev(prov, &orig_v, base_only, include_mods, nullptr);
                    if (orig_v != sum) {
                        LogSimVerifyMismatch(g_prov_totdev_mismatches, 1u,
                            "ProvTotDev(fused) pid=%d cached=%d orig=%d", pid, sum, orig_v);
                    }
                    *out_fixed = orig_v;
                    return (ret == &orig_v) ? out_fixed : ret;
                }
                *out_fixed = sum;
                return out_fixed;
            }
        }

        // Populate all 3 individual ProvDevSlot lanes cleanly via our hooked GetTax/GetProd/GetManp
        int32_t vt = 0, vp = 0, vm = 0;
        Hook_ProvGetDev<0>(prov, &vt, 1, nullptr);
        Hook_ProvGetDev<1>(prov, &vp, 1, nullptr);
        Hook_ProvGetDev<2>(prov, &vm, 1, nullptr);
        const int32_t sum = vt + vp + vm;
        if (g_cfg.verify_mode) {
            int32_t orig_v = 0;
            int32_t* ret = g_orig_prov_totdev(prov, &orig_v, base_only, include_mods, nullptr);
            if (orig_v != sum) {
                LogSimVerifyMismatch(g_prov_totdev_mismatches, 1u,
                    "ProvTotDev(pop) pid=%d fast=%d orig=%d", pid, sum, orig_v);
            }
            *out_fixed = orig_v;
            return (ret == &orig_v) ? out_fixed : ret;
        }
        *out_fixed = sum;
        return out_fixed;
    }

    // base_only != 0 || include_mods == 0: serve from dedicated 32B seqlock cache
    const uint32_t raw_3ec = static_cast<uint32_t>(*reinterpret_cast<const int32_t*>(pb + 0x3EC));
    const uint32_t raw_3f0 = static_cast<uint32_t>(*reinterpret_cast<const int32_t*>(pb + 0x3F0));
    const uint32_t flg = (base_only ? 2u : 0u) | (include_mods ? 1u : 0u);
    const uint32_t tag = (gep * 0x9E3779B1u) ^ (cme * 0x85EBCA77u) ^
                         (raw_tax * 0xC2B2AE35u) ^ (raw_prod * 0x27D4EB2Fu) ^
                         (raw_manp * 0x165667B1u) ^ (raw_aut * 0xD3A2646Cu) ^
                         (raw_3ec * 0xFD7046C5u) ^ (raw_3f0 * 0xB55A4F09u) ^ cap_tag ^ 1u;

    ProvTotDevSlot& ts = g_prov_totdev_slots[pid];
    const uint32_t sq1 = ts.seq.load(std::memory_order_acquire);
    if ((sq1 & 1u) == 0u) {
        const uint32_t c_tag = ts.tag, c_lep = ts.lep, c_own = ts.own, c_flg = ts.flags;
        const int32_t  c_val = ts.val;
        std::atomic_thread_fence(std::memory_order_acquire);
        const uint32_t sq2 = ts.seq.load(std::memory_order_relaxed);
        if (sq1 == sq2 && c_tag == tag && c_lep == lep && c_own == own_cid && c_flg == flg) {
            SC_HOT_INC(g_prov_totdev_hits);
            if (g_cfg.verify_mode) {
                int32_t orig_v = 0;
                int32_t* ret = g_orig_prov_totdev(prov, &orig_v, base_only, include_mods, nullptr);
                if (orig_v != c_val) {
                    LogSimVerifyMismatch(g_prov_totdev_mismatches, 1u,
                        "ProvTotDev(base=%u,mod=%u) pid=%d cached=%d orig=%d",
                        base_only, include_mods, pid, c_val, orig_v);
                }
                *out_fixed = orig_v;
                return (ret == &orig_v) ? out_fixed : ret;
            }
            *out_fixed = c_val;
            return out_fixed;
        }
    }

    int32_t* ret = g_orig_prov_totdev(prov, out_fixed, base_only, include_mods, nullptr);
    const int32_t computed = *out_fixed;
    const uint32_t post_cme = ((own_raw >> 56) != 0) ? GetCountryModEpoch(static_cast<int16_t>(own_cid)) : 0u;
    if (s.local_epoch.load(std::memory_order_acquire) == lep &&
        g_global_epoch.load(std::memory_order_acquire) == gep &&
        post_cme == cme) {
        uint32_t expected_sq = ts.seq.load(std::memory_order_relaxed);
        if ((expected_sq & 1u) == 0u &&
            ts.seq.compare_exchange_strong(expected_sq, expected_sq + 1u, std::memory_order_acq_rel)) {
            ts.val   = computed;
            ts.own   = own_cid;
            ts.lep   = lep;
            ts.flags = flg;
            ts.tag   = tag;
            ts.seq.store(expected_sq + 2u, std::memory_order_release);
        }
    }
    return ret;
}

// CProvince::GetUnrest (0xA07320) Country-Hoisted Owner Unrest Cache
// Verified on Steam 0xA07320 & GOG 0xA06300:
//   owner_contrib = owner->GetMod()->flat[0x645C] + (has_578 ? ModHook(key 0x189) : 0)
//   result = *in_base + live_local_unrest + owner_contrib
struct alignas(32) OwnerUnrestSlot {
    std::atomic<uint32_t> seq{0};
    uint32_t global_ep = 0;
    uint32_t mod_ep    = 0;
    int32_t  contrib   = 0;
    uint64_t pad[2]{};
};
static_assert(sizeof(OwnerUnrestSlot) == 32, "OwnerUnrestSlot must be 32 bytes");
constexpr uint32_t kOwnerUnrestSlots = 8192; // 4096 countries * 2 (has_578 = 0/1)
OwnerUnrestSlot* g_owner_unrest_slots = nullptr;

int32_t* __fastcall Hook_ProvGetUnrest(void* prov, int32_t* out_fixed, const int32_t* in_base) {
    if (!prov || !out_fixed || !in_base || !g_owner_unrest_slots) {
        return g_orig_prov_unrest(prov, out_fixed, in_base);
    }
    SC_HOT_INC(g_prov_unrest_calls);

    const auto* pb = reinterpret_cast<const uint8_t*>(prov);
    // Exact early-out 1 (0xA0733B): unowned province -> 0
    if (pb[0x46F] == 0) {
        SC_HOT_INC(g_prov_unrest_hits);
        if (g_cfg.verify_mode) {
            int32_t orig_v = 0;
            int32_t* ret = g_orig_prov_unrest(prov, &orig_v, in_base);
            if (orig_v != 0) g_prov_unrest_mismatches.fetch_add(1u, std::memory_order_relaxed);
            *out_fixed = orig_v;
            return (ret == &orig_v) ? out_fixed : ret;
        }
        *out_fixed = 0;
        return out_fixed;
    }

    const uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
    if (!cm) return g_orig_prov_unrest(prov, out_fixed, in_base);
    const int32_t ccnt = *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C);
    const auto* carr   = *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array);
    const int16_t owner_cid = static_cast<int16_t>((*reinterpret_cast<const uint64_t*>(pb + 0x468)) >> 32);
    if (!carr || owner_cid < 0 || static_cast<int32_t>(owner_cid) >= ccnt || owner_cid >= 4096) {
        return g_orig_prov_unrest(prov, out_fixed, in_base);
    }
    const auto* owner = reinterpret_cast<const uint8_t*>(carr[owner_cid]);
    if (!owner) return g_orig_prov_unrest(prov, out_fixed, in_base);

    // Exact early-out 2 & 3 (0xA0736E..0xA07387): owner[0x2883] != 0 || (colony > 0 && !(flags & 0x10)) -> 0
    if (owner[0x2883] != 0 ||
        (*reinterpret_cast<const int32_t*>(pb + 0x3F8) > 0 && (pb[0x958] & 0x10u) == 0)) {
        SC_HOT_INC(g_prov_unrest_hits);
        if (g_cfg.verify_mode) {
            int32_t orig_v = 0;
            int32_t* ret = g_orig_prov_unrest(prov, &orig_v, in_base);
            if (orig_v != 0) g_prov_unrest_mismatches.fetch_add(1u, std::memory_order_relaxed);
            *out_fixed = orig_v;
            return (ret == &orig_v) ? out_fixed : ret;
        }
        *out_fixed = 0;
        return out_fixed;
    }

    // Require finalized country modifier state (== 2) before reading or caching owner unrest contribution.
    if (*reinterpret_cast<const int32_t*>(owner + 0x28C8) != 2) {
        return g_orig_prov_unrest(prov, out_fixed, in_base);
    }

    // Live exact local unrest sum (0xA07389..0xA073BA)
    int32_t local_u = *reinterpret_cast<const int32_t*>(pb + 0x408);
    const int32_t u_cnt = *reinterpret_cast<const int32_t*>(pb + 0x424);
    if (u_cnt > 0) {
        const auto* u_arr = *reinterpret_cast<const uint8_t* const*>(pb + 0x418);
        if (!u_arr) return g_orig_prov_unrest(prov, out_fixed, in_base);
        for (int32_t i = 0; i < u_cnt; ++i) {
            local_u += *reinterpret_cast<const int32_t*>(u_arr + static_cast<size_t>(i) * 0x28u + 0x20u);
        }
    }

    const auto* p448 = *reinterpret_cast<const uint8_t* const*>(pb + 0x448);
    if (!p448) return g_orig_prov_unrest(prov, out_fixed, in_base);
    const uint32_t has_578 = (*reinterpret_cast<void* const*>(p448 + 0x578) != nullptr) ? 1u : 0u;

    const uint32_t gep = g_global_epoch.load(std::memory_order_acquire);
    const uint32_t cme = GetCountryModEpoch(owner_cid);
    OwnerUnrestSlot& sl = g_owner_unrest_slots[(static_cast<uint32_t>(owner_cid) << 1) | has_578];

    const uint32_t sq1 = sl.seq.load(std::memory_order_acquire);
    if ((sq1 & 1u) == 0u) {
        const uint32_t cg = sl.global_ep;
        const uint32_t cm_e = sl.mod_ep;
        const int32_t  cc = sl.contrib;
        std::atomic_thread_fence(std::memory_order_acquire);
        const uint32_t sq2 = sl.seq.load(std::memory_order_relaxed);
        if (sq1 == sq2 && cg == gep && cm_e == cme) {
            const int32_t fast_val = *in_base + local_u + cc;
            SC_HOT_INC(g_prov_unrest_hits);
            if (g_cfg.verify_mode) {
                int32_t orig_v = 0;
                int32_t* ret = g_orig_prov_unrest(prov, &orig_v, in_base);
                if (orig_v != fast_val) {
                    LogSimVerifyMismatch(g_prov_unrest_mismatches, 1u,
                        "ProvUnrest cid=%d has578=%u cached=%d orig=%d",
                        static_cast<int>(owner_cid), has_578, fast_val, orig_v);
                }
                *out_fixed = orig_v;
                return (ret == &orig_v) ? out_fixed : ret;
            }
            *out_fixed = fast_val;
            return out_fixed;
        }
    }

    const int32_t base_snap = *in_base;
    int32_t* ret = g_orig_prov_unrest(prov, out_fixed, in_base);
    const int32_t computed = *out_fixed;
    if (*reinterpret_cast<const int32_t*>(owner + 0x28C8) == 2 &&
        GetCountryModEpoch(owner_cid) == cme &&
        g_global_epoch.load(std::memory_order_acquire) == gep) {
        const int32_t contrib = computed - base_snap - local_u;
        uint32_t expected_sq = sl.seq.load(std::memory_order_relaxed);
        if ((expected_sq & 1u) == 0u &&
            sl.seq.compare_exchange_strong(expected_sq, expected_sq + 1u, std::memory_order_acq_rel)) {
            sl.contrib   = contrib;
            sl.mod_ep    = cme;
            sl.global_ep = gep;
            sl.seq.store(expected_sq + 2u, std::memory_order_release);
        }
    }
    return ret;
}

// MonthlySub PostLoop O(N_ALL^2) -> O(N_ALL) Bitset + Contiguous Scan
// Replaces Steam 0x75DD80..0x75DE0F / GOG 0x75CF40..0x75CFCF
void __fastcall MonSubPostLoopFast(void* gs_void) {
    if (!gs_void) return;
    g_mon_postloop_calls.fetch_add(1u, std::memory_order_relaxed);

    const auto* gsb = reinterpret_cast<const uint8_t*>(gs_void);
    const auto* beg = *reinterpret_cast<const uint8_t* const* const*>(gsb + 0x1CE8);
    const auto* end = *reinterpret_cast<const uint8_t* const* const*>(gsb + 0x1CF0);
    if (!beg || beg >= end) return;

    // Step 1: O(N_ALL) pass to build valid_cid bitset (covers 0..4095 on stack, dynamic fallback if larger)
    uint64_t stack_bits[64]{};
    std::vector<uint64_t> dyn_bits;
    int32_t max_cid = -1;
    for (const uint8_t* const* p = beg; p < end; ++p) {
        const uint8_t* c = *p;
        if (!c) continue;
        const int32_t cid = static_cast<int32_t>(static_cast<int16_t>((*reinterpret_cast<const uint64_t*>(c + 0x20)) >> 32));
        if (cid < 0) continue;
        if (cid > max_cid) max_cid = cid;
        if (cid < 4096) {
            stack_bits[static_cast<uint32_t>(cid) >> 6] |= (1ULL << (static_cast<uint32_t>(cid) & 63u));
        } else {
            const size_t w = static_cast<size_t>(cid) >> 6;
            if (dyn_bits.size() <= w) dyn_bits.resize(w + 1, 0ULL);
            dyn_bits[w] |= (1ULL << (static_cast<uint32_t>(cid) & 63u));
        }
    }
    if (max_cid < 0) return;

    const int32_t lim_cid = max_cid + 1;
    const bool has_dyn = !dyn_bits.empty();

    // Step 2: Linear scan of each country's contiguous arr_1800 (24B stride, skip ~99% cnt==0!)
    for (const uint8_t* const* p = beg; p < end; ++p) {
        const uint8_t* r10 = *p;
        if (!r10) continue;
        int32_t cnt_180c = *reinterpret_cast<const int32_t*>(r10 + 0x180C);
        if (cnt_180c <= 0) continue;
        const auto* arr_1800 = *reinterpret_cast<const uint8_t* const*>(r10 + 0x1800);
        if (!arr_1800) continue;
        if (cnt_180c > lim_cid) cnt_180c = lim_cid;

        const uint8_t* slot = arr_1800;
        for (int32_t cid = 0; cid < cnt_180c; ++cid, slot += 24) {
            const int32_t scnt = *reinterpret_cast<const int32_t*>(slot + 0x14);
            if (scnt == 0) continue;
            const bool valid = (cid < 4096)
                ? (((stack_bits[static_cast<uint32_t>(cid) >> 6] >> (static_cast<uint32_t>(cid) & 63u)) & 1ULL) != 0ULL)
                : (has_dyn && (static_cast<size_t>(cid) >> 6) < dyn_bits.size() &&
                   (((dyn_bits[static_cast<size_t>(cid) >> 6] >> (static_cast<uint32_t>(cid) & 63u)) & 1ULL) != 0ULL));
            if (!valid) continue;
            auto* const* obj_arr = *reinterpret_cast<uint8_t* const* const*>(slot + 0x08);
            if (!obj_arr) continue;
            for (int32_t k = 0; k < scnt; ++k) {
                uint8_t* obj = obj_arr[k];
                const uint8_t v = obj[0x24];
                if (obj[0x25] != v) obj[0x25] = v;
            }
        }
    }

    // Differential verification against exact vanilla double-loop: zero bytes may differ!
    if (g_cfg.verify_mode) {
        uint64_t missed = 0;
        for (const uint8_t* const* p = beg; p < end; ++p) {
            const uint8_t* r10 = *p;
            if (!r10) continue;
            const int32_t cnt_180c = *reinterpret_cast<const int32_t*>(r10 + 0x180C);
            const auto* arr_1800 = *reinterpret_cast<const uint8_t* const*>(r10 + 0x1800);
            if (cnt_180c <= 0 || !arr_1800) continue;
            for (const uint8_t* const* q = beg; q < end; ++q) {
                const uint8_t* r9 = *q;
                if (!r9) continue;
                const int32_t cid = static_cast<int32_t>(static_cast<int16_t>((*reinterpret_cast<const uint64_t*>(r9 + 0x20)) >> 32));
                if (cid < 0 || cid >= cnt_180c) continue;
                const uint8_t* slot = arr_1800 + static_cast<size_t>(cid) * 24u;
                const int32_t scnt = *reinterpret_cast<const int32_t*>(slot + 0x14);
                if (scnt == 0) continue;
                auto* const* obj_arr = *reinterpret_cast<uint8_t* const* const*>(slot + 0x08);
                if (!obj_arr) continue;
                for (int32_t k = 0; k < scnt; ++k) {
                    uint8_t* obj = obj_arr[k];
                    if (obj[0x25] != obj[0x24]) {
                        obj[0x25] = obj[0x24];
                        ++missed;
                    }
                }
            }
        }
        if (missed > 0) {
            LogSimVerifyMismatch(g_mon_postloop_mismatches, missed,
                "MonSubPostLoop missed=%llu", static_cast<unsigned long long>(missed));
        }
    }
}

// DailyTbb1 (0x2F99E0 Steam / 0x2F9990 GOG) Spy/Favors O(N_ACTIVE^2) Optimization
// - Single DLC check at entry (RVA_Fn_DailyTbb1Dlc)
// - Immutable heap-allocated snapshot published via single release atomic pointer
// - O(1) thread_local epoch marking of arr_1548 & list_2248
// - Prefetch 8-ahead + write-if-changed (eliminates cross-core dirty writebacks)
struct DailyTbb1Entry {
    uintptr_t ctry;
    uintptr_t rel_base;
    int32_t   ocid;
    int32_t   pad;
};

struct DailyTbb1Snap {
    uint32_t  epoch  = 0;
    uintptr_t gs_arr = 0;
    int32_t   gs_cnt = 0;
    std::vector<DailyTbb1Entry> entries;
};

constexpr size_t                    kMaxRetiredSnaps = 64;
SRWLOCK                             g_tbb1_build_lock = SRWLOCK_INIT;
std::atomic<const DailyTbb1Snap*>   g_tbb1_pub_snap{nullptr};
std::vector<DailyTbb1Snap*>         g_tbb1_retired;

void __fastcall Hook_DailyTbb1(void* ctry_void) {
    if (!ctry_void || !fn_daily_tbb1_dlc) {
        if (g_orig_daily_tbb1) g_orig_daily_tbb1(ctry_void);
        return;
    }
    if (!fn_daily_tbb1_dlc()) return;

    const auto* self = reinterpret_cast<const uint8_t*>(ctry_void);
    if (self[0x27] == 0 || self[0x26] == 7) return;
    const int32_t self_cid = static_cast<int32_t>(*reinterpret_cast<const int16_t*>(self + 0x24));
    const int32_t excl0 = *reinterpret_cast<const int32_t*>(g_eu4_base + eu4::RVA_g_TagExcl0);
    const int32_t excl1 = *reinterpret_cast<const int32_t*>(g_eu4_base + eu4::RVA_g_TagExcl1);
    const int32_t excl2 = *reinterpret_cast<const int32_t*>(g_eu4_base + eu4::RVA_g_TagExcl2);
    if (self_cid == excl0 || self_cid == excl1 || self_cid == excl2) return;
    if (*reinterpret_cast<const int32_t*>(self + 0x1344) == 0) return;

    const uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) return;
    const uintptr_t gs_arr = *reinterpret_cast<const uintptr_t*>(gs + 0x1D08);
    const int32_t   gs_cnt = *reinterpret_cast<const int32_t*>(gs + 0x1D14);
    if (!gs_arr || gs_cnt <= 0) return;

    const auto* arr_9980 = *reinterpret_cast<const int32_t* const*>(self + 0x9980);
    if (!arr_9980 || self_cid < 0) {
        g_orig_daily_tbb1(ctry_void);
        return;
    }

    SC_HOT_INC(g_daily_tbb1_calls);

    // Wait-free acquire of immutable per-day compact alive-country snapshot
    const uint32_t gep = g_global_epoch.load(std::memory_order_acquire);
    const DailyTbb1Snap* snap = g_tbb1_pub_snap.load(std::memory_order_acquire);
    if (!snap || snap->epoch != gep || snap->gs_arr != gs_arr || snap->gs_cnt != gs_cnt) {
        AcquireSRWLockExclusive(&g_tbb1_build_lock);
        snap = g_tbb1_pub_snap.load(std::memory_order_relaxed);
        if (!snap || snap->epoch != gep || snap->gs_arr != gs_arr || snap->gs_cnt != gs_cnt) {
            auto* fresh = new DailyTbb1Snap();
            fresh->epoch  = gep;
            fresh->gs_arr = gs_arr;
            fresh->gs_cnt = gs_cnt;
            fresh->entries.reserve(static_cast<size_t>(gs_cnt));
            const auto* raw_arr = reinterpret_cast<const uintptr_t*>(gs_arr);
            for (int32_t i = 0; i < gs_cnt; ++i) {
                const uintptr_t o = raw_arr[i];
                if (!o) continue;
                const uint64_t otag = *reinterpret_cast<const uint64_t*>(o + 0x20);
                if ((otag >> 56) == 0) continue;
                if (((otag >> 48) & 0xFFu) == 7u) continue;
                const int32_t ocid = static_cast<int32_t>(static_cast<int16_t>(otag >> 32));
                if (ocid < 0) continue;
                if (ocid == excl0 || ocid == excl1 || ocid == excl2) continue;
                if (*reinterpret_cast<const int32_t*>(o + 0x1344) == 0) continue;
                const uintptr_t rb = *reinterpret_cast<const uintptr_t*>(o + 0x1510);
                if (!rb) continue;
                fresh->entries.push_back({o, rb, ocid, 0});
            }
            const DailyTbb1Snap* prev = g_tbb1_pub_snap.exchange(fresh, std::memory_order_release);
            if (prev) {
                g_tbb1_retired.push_back(const_cast<DailyTbb1Snap*>(prev));
                if (g_tbb1_retired.size() > kMaxRetiredSnaps) {
                    delete g_tbb1_retired.front();
                    g_tbb1_retired.erase(g_tbb1_retired.begin());
                }
            }
            snap = fresh;
        }
        ReleaseSRWLockExclusive(&g_tbb1_build_lock);
    }

    const DailyTbb1Entry* ents = snap ? snap->entries.data() : nullptr;
    const size_t ent_cnt = snap ? snap->entries.size() : 0u;
    if (ent_cnt == 0 || !ents) return;

    const size_t self_off = static_cast<size_t>(self_cid) * 72ULL + 0x20ULL;
    const uintptr_t self_u = reinterpret_cast<uintptr_t>(ctry_void);

    // Optional snapshot for verify_rk differential check
    std::vector<int32_t> snap_before;
    std::vector<int32_t> snap_fast;
    if (g_cfg.verify_mode) {
        snap_before.resize(ent_cnt);
        for (size_t i = 0; i < ent_cnt; ++i) {
            snap_before[i] = *reinterpret_cast<const int32_t*>(ents[i].rel_base + self_off);
        }
    }

    // Mark arr_1548 & list_2248 in O(1) thread_local epoch table (covers ocid 0..4095)
    constexpr size_t kMarkSz = 4096;
    thread_local uint32_t tl_mark[kMarkSz]{};
    thread_local uint32_t tl_gen = 0;
    if (++tl_gen == 0) {
        std::memset(tl_mark, 0, sizeof(tl_mark));
        tl_gen = 1;
    }
    const uint32_t gen = tl_gen;
    bool overflow_mark = false;

    const auto* arr_1548 = *reinterpret_cast<const uint8_t* const*>(self + 0x1548);
    const int32_t cnt_1554 = *reinterpret_cast<const int32_t*>(self + 0x1554);
    if (arr_1548 && cnt_1554 > 0) {
        for (int32_t i = 0; i < cnt_1554; ++i) {
            const int32_t c = *reinterpret_cast<const int32_t*>(arr_1548 + static_cast<size_t>(i) * 16u);
            if (c == self_cid) continue; // 0x2F9B09: arr_1548 skipped when ocid == self_cid
            if (c >= 0 && static_cast<size_t>(c) < kMarkSz) tl_mark[c] = gen;
            else overflow_mark = true;
        }
    }
    const auto* node = *reinterpret_cast<const uint8_t* const*>(self + 0x2248);
    while (node) {
        const int32_t c = static_cast<int32_t>(static_cast<int16_t>((*reinterpret_cast<const uint64_t*>(node + 0x10)) >> 32));
        if (c >= 0 && static_cast<size_t>(c) < kMarkSz) tl_mark[c] = gen;
        else overflow_mark = true;
        node = *reinterpret_cast<const uint8_t* const*>(node + 0x28);
    }

    if (overflow_mark) {
        g_orig_daily_tbb1(ctry_void);
        return;
    }

    constexpr size_t kPf = 8;
    for (size_t i = 0; i < ent_cnt; ++i) {
        if (i + kPf < ent_cnt) {
            _mm_prefetch(reinterpret_cast<const char*>(ents[i + kPf].rel_base + self_off), _MM_HINT_T0);
        }
        const DailyTbb1Entry& e = ents[i];
        int32_t* p = reinterpret_cast<int32_t*>(e.rel_base + self_off);
        const bool is_zero = (e.ctry == self_u) ||
                             (e.ocid >= 0 && static_cast<size_t>(e.ocid) < kMarkSz && tl_mark[e.ocid] == gen);
        if (is_zero) {
            if (*p != 0) *p = 0;
        } else {
            const int32_t old_v = *p;
            int32_t nv = old_v + arr_9980[e.ocid];
            if (nv < 0) nv = 0;
            else if (nv > 100000) nv = 100000;
            if (old_v != nv) *p = nv;
        }
    }

    if (g_cfg.verify_mode) {
        snap_fast.resize(ent_cnt);
        for (size_t i = 0; i < ent_cnt; ++i) {
            int32_t* p = reinterpret_cast<int32_t*>(ents[i].rel_base + self_off);
            snap_fast[i] = *p;
            *p = snap_before[i];
        }
        g_orig_daily_tbb1(ctry_void);
        uint64_t bad = 0;
        for (size_t i = 0; i < ent_cnt; ++i) {
            const int32_t orig_v = *reinterpret_cast<const int32_t*>(ents[i].rel_base + self_off);
            if (orig_v != snap_fast[i]) ++bad;
        }
        if (bad > 0) {
            LogSimVerifyMismatch(g_daily_tbb1_mismatches, bad,
                "DailyTbb1 cid=%d diffs=%llu", self_cid, static_cast<unsigned long long>(bad));
        }
    }
}

// DailyProvTbb2 (0x780770 Steam / 0x77F9B0 GOG) Coastal/Fleet Distance Optimization
// - Extracts global fleet vec + map ptr dynamically from verified RIP-rel ops
// - Immutable heap-allocated snapshot published via single release atomic pointer
// - O(1) bit-exact fast path for p_idx < 0 (inland provinces)
// - Hoisted dist_row once outside loop for coastal/sea provinces (p_idx >= 0)
struct DailyProv2Fleet {
    int32_t  f_idx;
    int32_t  range;
    uint64_t unit_tag;
};

struct DailyProv2Snap {
    uint32_t  epoch = 0;
    uintptr_t f_beg = 0;
    uintptr_t f_end = 0;
    std::vector<DailyProv2Fleet> fleets;
    std::vector<uint64_t>        pos_range_tags;
};

const uintptr_t* g_prov2_map_ptr_addr   = nullptr;
const uintptr_t* g_prov2_fleet_beg_addr = nullptr;
const uintptr_t* g_prov2_fleet_end_addr = nullptr;

SRWLOCK                            g_prov2_build_lock = SRWLOCK_INIT;
std::atomic<const DailyProv2Snap*> g_prov2_pub_snap{nullptr};
std::vector<DailyProv2Snap*>       g_prov2_retired;

void __fastcall Hook_DailyProvTbb2(void* a1, void* a2, void** prov_pp) {
    if (!prov_pp || !*prov_pp || !g_prov2_map_ptr_addr || !g_prov2_fleet_beg_addr || !g_prov2_fleet_end_addr) {
        g_orig_daily_prov2(a1, a2, prov_pp);
        return;
    }

    auto* prov = reinterpret_cast<uint8_t*>(*prov_pp);
    const auto* tmpl = *reinterpret_cast<const uint8_t* const*>(prov + 0x28);
    if (!tmpl) {
        g_orig_daily_prov2(a1, a2, prov_pp);
        return;
    }
    if ((tmpl[0x228] & 8u) != 0u) return; // exact 0x78077D early-out!

    SC_HOT_INC(g_daily_prov2_calls);

    const uintptr_t map_ptr = *g_prov2_map_ptr_addr;
    const uintptr_t f_beg   = *g_prov2_fleet_beg_addr;
    const uintptr_t f_end   = *g_prov2_fleet_end_addr;
    if (!map_ptr) {
        g_orig_daily_prov2(a1, a2, prov_pp);
        return;
    }

    // Clear prov->vec_118 (exact 0x7807A2)
    uint64_t* const v_beg = *reinterpret_cast<uint64_t* const*>(prov + 0x118);
    uint64_t* const v_cap = *reinterpret_cast<uint64_t* const*>(prov + 0x128);
    if (f_beg == f_end) {
        *reinterpret_cast<uint64_t**>(prov + 0x120) = v_beg;
        return;
    }

    const uintptr_t prov_tmpl_arr = *reinterpret_cast<const uintptr_t*>(map_ptr + 0x6C0);
    const int32_t   dist_stride   = *reinterpret_cast<const int32_t*>(map_ptr + 0x17C0);
    const auto*     dist_mat      = *reinterpret_cast<const int32_t* const*>(map_ptr + 0x17C8);
    if (!prov_tmpl_arr) {
        g_orig_daily_prov2(a1, a2, prov_pp);
        return;
    }

    const uint32_t gep = g_global_epoch.load(std::memory_order_acquire);
    const DailyProv2Snap* snap = g_prov2_pub_snap.load(std::memory_order_acquire);
    if (!snap || snap->epoch != gep || snap->f_beg != f_beg || snap->f_end != f_end) {
        AcquireSRWLockExclusive(&g_prov2_build_lock);
        snap = g_prov2_pub_snap.load(std::memory_order_relaxed);
        if (!snap || snap->epoch != gep || snap->f_beg != f_beg || snap->f_end != f_end) {
            auto* fresh = new DailyProv2Snap();
            fresh->epoch = gep;
            fresh->f_beg = f_beg;
            fresh->f_end = f_end;
            const size_t n = (f_end > f_beg) ? ((f_end - f_beg) >> 4) : 0;
            fresh->fleets.reserve(n);
            for (uintptr_t p = f_beg; p < f_end; p += 16) {
                const uint32_t f_pid = *reinterpret_cast<const uint32_t*>(p);
                const int32_t  range = *reinterpret_cast<const int32_t*>(p + 4);
                const uint64_t utag  = *reinterpret_cast<const uint64_t*>(p + 8);
                const int32_t  f_idx = *reinterpret_cast<const int32_t*>(
                    prov_tmpl_arr + static_cast<size_t>(f_pid) * 0x230u + 0x1B0u);
                fresh->fleets.push_back({f_idx, range, utag});
                if (range > 0) fresh->pos_range_tags.push_back(utag);
            }
            const DailyProv2Snap* prev = g_prov2_pub_snap.exchange(fresh, std::memory_order_release);
            if (prev) {
                g_prov2_retired.push_back(const_cast<DailyProv2Snap*>(prev));
                if (g_prov2_retired.size() > kMaxRetiredSnaps) {
                    delete g_prov2_retired.front();
                    g_prov2_retired.erase(g_prov2_retired.begin());
                }
            }
            snap = fresh;
        }
        ReleaseSRWLockExclusive(&g_prov2_build_lock);
    }

    if (!snap) {
        g_orig_daily_prov2(a1, a2, prov_pp);
        return;
    }

    const uint32_t pid = *reinterpret_cast<const uint32_t*>(prov + 0x20);
    const int32_t p_idx = *reinterpret_cast<const int32_t*>(
        prov_tmpl_arr + static_cast<size_t>(pid) * 0x230u + 0x1B0u);
    const size_t cap_n = (v_cap >= v_beg) ? static_cast<size_t>(v_cap - v_beg) : 0;

    uint64_t* out_cur = v_beg;
    if (p_idx < 0) {
        SC_HOT_INC(g_daily_prov2_inland);
        const size_t pn = snap->pos_range_tags.size();
        if (pn == 0) {
            *reinterpret_cast<uint64_t**>(prov + 0x120) = v_beg;
        } else if (pn <= cap_n) {
            std::memcpy(v_beg, snap->pos_range_tags.data(), pn * sizeof(uint64_t));
            out_cur = v_beg + pn;
            *reinterpret_cast<uint64_t**>(prov + 0x120) = out_cur;
        } else {
            g_orig_daily_prov2(a1, a2, prov_pp);
            return;
        }
    } else {
        if (!dist_mat) {
            g_orig_daily_prov2(a1, a2, prov_pp);
            return;
        }
        const int32_t* const dist_row = dist_mat + static_cast<int64_t>(p_idx) * static_cast<int64_t>(dist_stride);
        const DailyProv2Fleet* fl = snap->fleets.data();
        const size_t fn = snap->fleets.size();
        for (size_t i = 0; i < fn; ++i) {
            const DailyProv2Fleet& f = fl[i];
            const int32_t dist = (f.f_idx >= 0) ? dist_row[f.f_idx] : 0;
            if (dist < f.range) {
                if (out_cur == v_cap) {
                    // Rare capacity grow: delegate cleanly to vanilla (uses EU4's exact allocator)
                    g_orig_daily_prov2(a1, a2, prov_pp);
                    return;
                }
                *out_cur++ = f.unit_tag;
            }
        }
        *reinterpret_cast<uint64_t**>(prov + 0x120) = out_cur;
    }

    if (g_cfg.verify_mode) {
        const size_t fast_n = static_cast<size_t>(out_cur - v_beg);
        std::vector<uint64_t> fast_copy(v_beg, v_beg + fast_n);
        g_orig_daily_prov2(a1, a2, prov_pp);
        const uint64_t* ob = *reinterpret_cast<const uint64_t* const*>(prov + 0x118);
        const uint64_t* oe = *reinterpret_cast<const uint64_t* const*>(prov + 0x120);
        const size_t orig_n = (oe >= ob) ? static_cast<size_t>(oe - ob) : 0;
        bool match = (orig_n == fast_n);
        if (match && fast_n > 0) {
            match = (std::memcmp(ob, fast_copy.data(), fast_n * sizeof(uint64_t)) == 0);
        }
        if (!match) {
            LogSimVerifyMismatch(g_daily_prov2_mismatches, 1u,
                "DailyProvTbb2 pid=%u p_idx=%d fast_n=%zu orig_n=%zu", pid, p_idx, fast_n, orig_n);
        }
    }
}

// Validates live (ctrl_tag + fort_state_0x8F4 + ctrl_mod_ep + local_ep + global_ep).
int32_t* __fastcall Hook_GetMaxGarrison(const void* prov, int32_t* out_fixed, void* desc) {
    if (!prov || !out_fixed || desc != nullptr || !g_prov_fort_slots) {
        return g_orig_max_garr(prov, out_fixed, desc);
    }

    int32_t pid = ResolveProvIdFast(prov);
    if (pid < 0 || static_cast<uint32_t>(pid) >= kMaxCachedProvs) {
        return g_orig_max_garr(prov, out_fixed, desc);
    }

    SC_HOT_INC(g_fort_calls);

    ProvFortSlot& s = g_prov_fort_slots[pid];
    const uint32_t lep = s.local_epoch.load(std::memory_order_acquire);
    if ((lep & 1u) != 0u) {
        return g_orig_max_garr(prov, out_fixed, nullptr);
    }

    const auto* pb = reinterpret_cast<const uint8_t*>(prov);
    uint64_t ctrl_raw = *reinterpret_cast<const uint64_t*>(pb + 0x470);
    uint8_t  ctrl_val = static_cast<uint8_t>(ctrl_raw >> 56);
    int16_t  ctrl_cid = ctrl_val ? static_cast<int16_t>(ctrl_raw >> 32) : static_cast<int16_t>(-1);
    uint8_t  fstate   = pb[0x8F4];
    uint32_t cstate   = (static_cast<uint32_t>(static_cast<uint16_t>(ctrl_cid)) << 8) | static_cast<uint32_t>(fstate);
    uint32_t cme      = ctrl_val ? GetCountryModEpoch(ctrl_cid) : 0u;
    uint32_t gep      = g_global_epoch.load(std::memory_order_acquire);

    uint32_t sq1 = s.seq.load(std::memory_order_acquire);
    if ((sq1 & 1u) == 0u) {
        uint32_t cg = s.global_ep;
        uint32_t cl = s.local_ep;
        uint32_t cm = s.ctrl_mod_ep;
        uint32_t cs = s.ctrl_state;
        int32_t  cv = s.val;
        std::atomic_thread_fence(std::memory_order_acquire);
        uint32_t sq2 = s.seq.load(std::memory_order_relaxed);
        if (sq1 == sq2 && cg == gep && cl == lep && cm == cme && cs == cstate) {
            SC_HOT_INC(g_fort_hits);
            if (g_cfg.verify_mode) {
                int32_t orig_v = 0;
                int32_t* ret = g_orig_max_garr(prov, &orig_v, nullptr);
                if (orig_v != cv) {
                    LogSimVerifyMismatch(g_fort_mismatches, 1u,
                        "FortLevel pid=%d cached=%d orig=%d", pid, cv, orig_v);
                }
                *out_fixed = orig_v;
                return (ret == &orig_v) ? out_fixed : ret;
            }
            *out_fixed = cv;
            return out_fixed;
        }
    }

    int32_t* ret = g_orig_max_garr(prov, out_fixed, nullptr);
    int32_t computed = *out_fixed;

    const uint32_t post_cme = ctrl_val ? GetCountryModEpoch(ctrl_cid) : 0u;
    if (s.local_epoch.load(std::memory_order_acquire) == lep &&
        g_global_epoch.load(std::memory_order_acquire) == gep &&
        post_cme == cme) {
        uint32_t expected_sq = s.seq.load(std::memory_order_relaxed);
        if ((expected_sq & 1u) == 0u &&
            s.seq.compare_exchange_strong(expected_sq, expected_sq + 1u, std::memory_order_acq_rel)) {
            s.val         = computed;
            s.ctrl_state  = cstate;
            s.ctrl_mod_ep = cme;
            s.local_ep    = lep;
            s.global_ep   = gep;
            s.seq.store(expected_sq + 2u, std::memory_order_release);
        }
    }
    return ret;
}

// 4. Wait-Free HasMilitaryAccess (0x368560) 64-Bit Atomic Epoch Table
// 512 KB shared across all 24 TBB threads, 0 locks, 0 CAS!
// Slot layout: [ep_28 : 28 | key_35 : 35 | result : 1]
constexpr uint32_t kMilTableBits = 16; // 65,536 * 8B = 512 KB
constexpr uint32_t kMilTableSize = 1u << kMilTableBits;
constexpr uint32_t kMilTableMask = kMilTableSize - 1u;

std::atomic<uint64_t>* g_mil_table = nullptr;

template <FnGeneric4* OrigPtr>
uint64_t __fastcall Hook_MilMutatorWrap(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    BeginMilAccessMutation();
    uint64_t r = (*OrigPtr)(a1, a2, a3, a4);
    g_trade_power_epoch.fetch_add(1u, std::memory_order_release);
    EndMilAccessMutation();
    return r;
}

template <FnGeneric4* OrigPtr, std::atomic<int64_t>* QpcPtr>
uint64_t __fastcall Hook_MonSubTimed(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (tl_in_mon_cser <= 0) return (*OrigPtr)(a1, a2, a3, a4);
    LARGE_INTEGER q0{}, q1{};
    QueryPerformanceCounter(&q0);
    uint64_t r = (*OrigPtr)(a1, a2, a3, a4);
    QueryPerformanceCounter(&q1);
    QpcPtr->fetch_add(q1.QuadPart - q0.QuadPart, std::memory_order_relaxed);
    return r;
}

uint64_t __fastcall Hook_CtryUpdEstatesTimed(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    thread_local uint32_t tl_ue_n = 0;
    const bool sample = ((++tl_ue_n & 15u) == 0u);
    if (!sample) {
        SC_HOT_INC(g_updest_calls);
        return g_orig_updest(a1, a2, a3, a4);
    }
    LARGE_INTEGER q0{}, q1{};
    QueryPerformanceCounter(&q0);
    uint64_t r = g_orig_updest(a1, a2, a3, a4);
    QueryPerformanceCounter(&q1);
    SC_HOT_INC(g_updest_calls);
    g_updest_qpc.fetch_add((q1.QuadPart - q0.QuadPart) << 4, std::memory_order_relaxed);
    return r;
}

thread_local int tl_in_ai_fm = 0;

uint64_t __fastcall Hook_AiForeignMinTimed(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    g_ai_fm_epoch.fetch_add(1u, std::memory_order_acq_rel);
    ++tl_in_ai_fm;
    if (!g_cfg.log_bench) {
        uint64_t r = g_orig_aifm(a1, a2, a3, a4);
        --tl_in_ai_fm;
        return r;
    }
    LARGE_INTEGER q0{}, q1{};
    QueryPerformanceCounter(&q0);
    uint64_t r = g_orig_aifm(a1, a2, a3, a4);
    --tl_in_ai_fm;
    QueryPerformanceCounter(&q1);
    g_aifm_calls.fetch_add(1u, std::memory_order_relaxed);
    g_aifm_qpc.fetch_add(q1.QuadPart - q0.QuadPart, std::memory_order_relaxed);
    return r;
}

uint64_t __fastcall Hook_CtryMonthlySerialTimed(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    g_trade_power_epoch.fetch_add(1u, std::memory_order_release);
    if (!g_cfg.log_bench) {
        BeginMilAccessMutation();
        uint64_t r = g_orig_monthly_serial(a1, a2, a3, a4);
        EndMilAccessMutation();
        return r;
    }
    const bool is_dead = (a1 != 0) && (*reinterpret_cast<const int32_t*>(a1 + 0x1344) == 0);
    LARGE_INTEGER q0{}, q1{};
    QueryPerformanceCounter(&q0);
    ++tl_in_mon_cser;
    BeginMilAccessMutation();
    uint64_t r = g_orig_monthly_serial(a1, a2, a3, a4);
    EndMilAccessMutation();
    --tl_in_mon_cser;
    QueryPerformanceCounter(&q1);
    const int64_t dt = q1.QuadPart - q0.QuadPart;
    g_mon_cser_calls.fetch_add(1u, std::memory_order_relaxed);
    g_mon_cser_qpc.fetch_add(dt, std::memory_order_relaxed);
    if (is_dead) {
        g_mon_cser_dead_calls.fetch_add(1u, std::memory_order_relaxed);
        g_mon_cser_dead_qpc.fetch_add(dt, std::memory_order_relaxed);
    }
    return r;
}

uint64_t __fastcall Hook_InitSavegame(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    BeginMilAccessMutation();
    uint64_t r = g_orig_init_save(a1, a2, a3, a4);
    EndMilAccessMutation();
    InvalidateSimCachesGlobal();
    NotifySessionReset();
    return r;
}

bool __fastcall Hook_HasMilAccess(const void* taker, uint64_t giver_tag, uint8_t chk_cond, uint8_t chk_alt, void* desc) {
    if (!taker || desc != nullptr || !g_mil_table) {
        return g_orig_mil_access(taker, giver_tag, chk_cond, chk_alt, desc);
    }

    SC_HOT_INC(g_mil_calls);

    int16_t taker_idx = *reinterpret_cast<const int16_t*>(reinterpret_cast<const uint8_t*>(taker) + 0x24);
    int16_t giver_idx = static_cast<int16_t>(giver_tag >> 32);
    if (taker_idx == giver_idx) {
        SC_HOT_INC(g_mil_hits);
        return true;
    }

    if (g_mil_mut_depth.load(std::memory_order_acquire) > 0) {
        return g_orig_mil_access(taker, giver_tag, chk_cond, chk_alt, nullptr);
    }
    uint32_t ep = g_mil_epoch.load(std::memory_order_acquire);
    if ((ep & 1u) != 0u || g_mil_mut_depth.load(std::memory_order_acquire) > 0) {
        return g_orig_mil_access(taker, giver_tag, chk_cond, chk_alt, nullptr);
    }

    uint64_t key35 = PackMilAccessKey(taker_idx, giver_idx, chk_cond, chk_alt, static_cast<uint8_t>(giver_tag >> 56));
    uint64_t ep28  = static_cast<uint64_t>((ep >> 1) & 0x0FFFFFFFu);
    uint64_t tag63 = (ep28 << 35) | key35;

    uint32_t idx = static_cast<uint32_t>(((key35 ^ (key35 >> 17)) * 0x9E3779B97F4A7C15ULL) >> (64 - kMilTableBits)) & kMilTableMask;
    uint64_t entry = g_mil_table[idx].load(std::memory_order_relaxed);
    if ((entry >> 1) == tag63 && g_mil_mut_depth.load(std::memory_order_acquire) == 0 &&
        g_mil_epoch.load(std::memory_order_acquire) == ep) {
        bool cached_res = (entry & 1ULL) != 0ULL;
        SC_HOT_INC(g_mil_hits);
        if (g_cfg.verify_mode) {
            bool orig_res = g_orig_mil_access(taker, giver_tag, chk_cond, chk_alt, nullptr);
            if (orig_res != cached_res) {
                LogSimVerifyMismatch(g_mil_mismatches, 1u,
                    "MilAccess taker=%d giver=%d cond=%u alt=%u cached=%d orig=%d",
                    taker_idx, giver_idx, chk_cond, chk_alt, cached_res ? 1 : 0, orig_res ? 1 : 0);
            }
            return orig_res;
        }
        return cached_res;
    }

    bool res = g_orig_mil_access(taker, giver_tag, chk_cond, chk_alt, nullptr);
    if (g_mil_mut_depth.load(std::memory_order_acquire) == 0 &&
        g_mil_epoch.load(std::memory_order_acquire) == ep) {
        g_mil_table[idx].store((tag63 << 1) | (res ? 1ULL : 0ULL), std::memory_order_relaxed);
    }
    return res;
}

// 5. Pure (CClimate*, CDate) Winter Cache (0xA5AB80) — 5,658 calls/day!
struct WinterCacheSlot {
    const void* climate = nullptr;
    uint64_t    ses_ep  = 0;
    int32_t     date    = INT32_MIN;
    uint8_t     val     = 0;
    uint8_t     valid   = 0;
};
constexpr uint32_t kWinterCacheSize = 64;
constexpr uint32_t kWinterCacheMask = kWinterCacheSize - 1u;

uint8_t __fastcall Hook_ClimateWinter(const void* climate, const int32_t* date_ptr) {
    SC_HOT_INC(g_winter_calls);
    if (!climate || !date_ptr) {
        return g_orig_winter(climate, date_ptr);
    }
    const int32_t dt = *date_ptr;
    const uint64_t ses = g_session_epoch.load(std::memory_order_acquire);
    uintptr_t h = reinterpret_cast<uintptr_t>(climate) * 0x9E3779B97F4A7C15ULL;
    uint32_t idx = static_cast<uint32_t>(h >> 58) & kWinterCacheMask;

    thread_local WinterCacheSlot tl_wc[kWinterCacheSize]{};
    WinterCacheSlot& sl = tl_wc[idx];
    if (sl.valid && sl.ses_ep == ses && sl.climate == climate && sl.date == dt) {
        SC_HOT_INC(g_winter_hits);
        return sl.val;
    }

    uint8_t res = g_orig_winter(climate, date_ptr);
    sl.climate = climate;
    sl.ses_ep  = ses;
    sl.date    = dt;
    sl.val     = res;
    sl.valid   = 1;
    return res;
}

// 6. O(1) Min-Expiry Skip for CProvince::PruneExpiredModifiers (0x9F6FD0)
// Validates vector bounds (beg, end, first_ptr, last_ptr) + per-province local_epoch.
void __fastcall Hook_ProvPruneMods(void* prov) {
    SC_HOT_INC(g_prune_calls);
    if (!prov || !g_eu4_base) {
        g_orig_prune_mods(prov);
        return;
    }

    const auto* pb = reinterpret_cast<const uint8_t*>(prov);
    const uintptr_t beg = *reinterpret_cast<const uintptr_t*>(pb + 0x2F0);
    const uintptr_t end = *reinterpret_cast<const uintptr_t*>(pb + 0x2F8);
    const intptr_t  cnt = static_cast<intptr_t>(end - beg) >> 3;
    if (cnt <= 0) {
        SC_HOT_INC(g_prune_hits);
        return; // Empty modifier vector (sea/wasteland/uncolonized) -> zero work!
    }

    const uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    const int32_t pid  = *reinterpret_cast<const int32_t*>(pb + 0x20);
    if (!gs || !g_prov_prune_slots || pid < 0 || static_cast<uint32_t>(pid) >= kMaxCachedProvs) {
        g_orig_prune_mods(prov);
        return;
    }

    const int32_t cur_date = *reinterpret_cast<const int32_t*>(gs + 0x1DD0);
    const auto* arr = reinterpret_cast<const uintptr_t*>(beg);
    const uintptr_t first = arr[0];
    const uintptr_t last  = arr[cnt - 1];

    ProvPruneSlot& sl = g_prov_prune_slots[pid];
    const uint32_t lep = sl.local_epoch.load(std::memory_order_acquire);
    const uint32_t ses = static_cast<uint32_t>(g_session_epoch.load(std::memory_order_acquire));
    if ((lep & 1u) == 0u &&
        sl.cached_local == lep &&
        sl.cached_global == ses &&
        sl.beg == beg && sl.end == end &&
        sl.first == first && sl.last == last &&
        cur_date >= sl.last_date &&
        cur_date <= sl.min_expiry) {
        sl.last_date = cur_date;
        SC_HOT_INC(g_prune_hits);
        return;
    }

    g_orig_prune_mods(prov);

    const uintptr_t nbeg = *reinterpret_cast<const uintptr_t*>(pb + 0x2F0);
    const uintptr_t nend = *reinterpret_cast<const uintptr_t*>(pb + 0x2F8);
    const intptr_t  ncnt = static_cast<intptr_t>(nend - nbeg) >> 3;
    const uint32_t post_lep = sl.local_epoch.load(std::memory_order_acquire);
    if (ncnt > 0 && nbeg && (post_lep & 1u) == 0u) {
        const auto* narr = reinterpret_cast<const uint8_t* const*>(nbeg);
        int32_t min_exp = INT32_MAX;
        for (intptr_t i = 0; i < ncnt; ++i) {
            if (narr[i]) {
                int32_t exp = *reinterpret_cast<const int32_t*>(narr[i] + 0x44);
                if (exp > cur_date && exp < min_exp) {
                    min_exp = exp;
                }
            }
        }
        sl.beg           = nbeg;
        sl.end           = nend;
        sl.first         = reinterpret_cast<uintptr_t>(narr[0]);
        sl.last          = reinterpret_cast<uintptr_t>(narr[ncnt - 1]);
        sl.min_expiry    = min_exp;
        sl.last_date     = cur_date;
        sl.cached_global = static_cast<uint32_t>(g_session_epoch.load(std::memory_order_acquire));
        sl.cached_local  = post_lep;
    } else {
        sl.cached_local = 0;
    }
}

// 7. 8x-Unrolled Prefetched Branchless Scan for UpdateTradeRouteClear (0x2EE070)
// Scans CCountry relation array (stride 0x48) to test (byte[+0x46] & 4), which is 0 for >99.9% of calls.
void __fastcall Hook_UpdateTradeRouteClear(void* ctry) {
    SC_HOT_INC(g_trdclr_calls);
    if (!ctry) {
        g_orig_trd_clr(ctry);
        return;
    }
    const auto* cb = reinterpret_cast<const uint8_t*>(ctry);
    const uint8_t* beg = *reinterpret_cast<const uint8_t* const*>(cb + 0x1510);
    const uint8_t* end = *reinterpret_cast<const uint8_t* const*>(cb + 0x1518);
    if (!beg || end <= beg) {
        SC_HOT_INC(g_trdclr_hits);
        return;
    }
    const intptr_t cnt = (end - beg) / 0x48;
    if (cnt <= 0) {
        SC_HOT_INC(g_trdclr_hits);
        return;
    }
    uint8_t acc = 0;
    const uint8_t* p = beg + 0x46;
    intptr_t i = 0;
    for (; i + 8 <= cnt; i += 8, p += 0x48 * 8) {
        _mm_prefetch(reinterpret_cast<const char*>(p + 0x48 * 12), _MM_HINT_T0);
        acc |= p[0 * 0x48] | p[1 * 0x48] | p[2 * 0x48] | p[3 * 0x48]
             | p[4 * 0x48] | p[5 * 0x48] | p[6 * 0x48] | p[7 * 0x48];
    }
    for (; i < cnt; ++i, p += 0x48) {
        acc |= *p;
    }
    if ((acc & 4u) == 0u) {
        SC_HOT_INC(g_trdclr_hits);
        return;
    }
    g_orig_trd_clr(ctry);
}

// 8. Zero-Alloc Hoisted-IsOverseas Integer-d2 UpdateBorderDist (0x2D0B30)
// Hoists IsOverseas (0x9FABE0) out of O(|A|*|B|) inner loop (1,000x fewer calls).
struct BorderProvInfo {
    int32_t        pid;
    int16_t        x;
    int16_t        y;
    uint8_t        overseas;
    const int32_t* adj_tbl;
    int32_t        adj_cap;
};

__forceinline bool IsBorderProvAdjacent(const int32_t* tbl, int32_t cap, int32_t target_pid) {
    if (cap <= 0 || !tbl) return false;
    int32_t idx = (target_pid + target_pid) % cap;
    if (idx < 0) idx += cap;
    int32_t v = tbl[idx];
    if (v == target_pid) return true;
    if (v == 0) return false;
    for (;;) {
        ++idx;
        if (idx >= cap) idx = 0;
        v = tbl[idx];
        if (v == target_pid) return true;
        if (v == 0) return false;
    }
}

__forceinline uint16_t D2ToBorderDistExact(int32_t d2) {
    if (d2 <= 0) return 0u;
    __m128d vd = _mm_cvtepi32_pd(_mm_cvtsi32_si128(d2));
    __m128d vs = _mm_sqrt_pd(vd);
    float f = _mm_cvtss_f32(_mm_cvtsd_ss(_mm_setzero_ps(), vs));
    int32_t fixed = static_cast<int32_t>(f * 1000.0f + 0.5f);
    int32_t d = fixed / 1000;
    return (d >= 0xFA00) ? static_cast<uint16_t>(0xFA00) : static_cast<uint16_t>(d);
}

__forceinline bool AppendBorderProv(
    int32_t pid, const void* cap_prov,
    const uint8_t* prov_base, int64_t prov_cnt,
    const uint8_t* map_prov_data,
    std::vector<BorderProvInfo>& out) {
    if (pid < 0 || static_cast<int64_t>(pid) >= prov_cnt) return false;
    const uint8_t* p = prov_base + static_cast<size_t>(pid) * eu4::OFF_Province_Stride;
    int32_t p_id = *reinterpret_cast<const int32_t*>(p + 0x20);
    uint8_t ovs  = cap_prov ? fn_is_overseas(p, cap_prov, 1u) : 0u;
    const uint8_t* pstatic = *reinterpret_cast<const uint8_t* const*>(p + 0x28);
    const int32_t* adj_beg = pstatic ? *reinterpret_cast<const int32_t* const*>(pstatic + 0x180) : nullptr;
    const int32_t* adj_end = pstatic ? *reinterpret_cast<const int32_t* const*>(pstatic + 0x188) : nullptr;
    int32_t adj_cap = (adj_beg && adj_end > adj_beg) ? static_cast<int32_t>(adj_end - adj_beg) : 0;
    int32_t xy = *reinterpret_cast<const int32_t*>(
        map_prov_data + static_cast<int64_t>(static_cast<int16_t>(p_id)) * 0x230 + 0x7C);
    BorderProvInfo info{};
    info.pid      = p_id;
    info.x        = static_cast<int16_t>(xy & 0xFFFF);
    info.y        = static_cast<int16_t>((xy >> 16) & 0xFFFF);
    info.overseas = ovs;
    info.adj_tbl  = adj_beg;
    info.adj_cap  = adj_cap;
    out.push_back(info);
    return true;
}

void __fastcall Hook_UpdateBorderDist(void* this_ctry, uint8_t flag_dl) {
    SC_HOT_INC(g_bdist_calls);
    if (!this_ctry || !g_eu4_base || !fn_border_presync || !fn_set_border_dist ||
        !fn_is_overseas || !fn_get_subj_type) {
        g_orig_border_dist(this_ctry, flag_dl);
        return;
    }

    const uintptr_t gs   = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    const uintptr_t cm   = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
    const uintptr_t gmap = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GlobalMap);
    if (!gs || !cm || !gmap) {
        g_orig_border_dist(this_ctry, flag_dl);
        return;
    }
    if (*reinterpret_cast<const uint8_t*>(gs + 0x7485) != 0) {
        SC_HOT_INC(g_bdist_fast);
        return;
    }
    // Flat-wrap Euclidean map check (g_Map+0x31 == 0); fall back on spherical maps
    if (*reinterpret_cast<const uint8_t*>(gmap + 0x31) != 0) {
        g_orig_border_dist(this_ctry, flag_dl);
        return;
    }

    auto* my_cb = reinterpret_cast<uint8_t*>(this_ctry);
    const uintptr_t bd1_beg = *reinterpret_cast<const uintptr_t*>(my_cb + 0x2398);
    const uintptr_t bd1_end = *reinterpret_cast<const uintptr_t*>(my_cb + 0x23A0);
    const uintptr_t bd2_beg = *reinterpret_cast<const uintptr_t*>(my_cb + 0x23B0);
    const uintptr_t bd2_end = *reinterpret_cast<const uintptr_t*>(my_cb + 0x23B8);
    if ((bd1_end - bd1_beg) < 2 || (bd2_end - bd2_beg) < 2) {
        g_orig_border_dist(this_ctry, flag_dl);
        return;
    }

    const uint8_t* prov_base = *reinterpret_cast<const uint8_t* const*>(gmap + 0x6F0);
    const uint8_t* prov_end  = *reinterpret_cast<const uint8_t* const*>(gmap + 0x6F8);
    const uint8_t* map_pdata = *reinterpret_cast<const uint8_t* const*>(gmap + 0x6C0);
    const int32_t  map_w     = *reinterpret_cast<const int32_t*>(gmap + 0x28);
    const int32_t  half_w    = map_w / 2;
    if (!prov_base || prov_end <= prov_base || !map_pdata || map_w <= 0) {
        g_orig_border_dist(this_ctry, flag_dl);
        return;
    }
    const int64_t prov_cnt = static_cast<int64_t>((prov_end - prov_base) / eu4::OFF_Province_Stride);

    // Pre-sync matching 0x2D0B79..0x2D0B9F
    if (*reinterpret_cast<const uint64_t*>(gs + 0x74C8) == 0 &&
        *reinterpret_cast<const uint8_t*>(gs + 0x2521) == 0) {
        fn_border_presync(this_ctry);
    }
    my_cb[0x2888] = 0;

    const auto* const* carr = *reinterpret_cast<const uint8_t* const* const*>(cm + eu4::OFF_CountryMgr_Array);
    const int32_t carr_cnt_i = carr ? *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C) : 0;
    const size_t carr_cnt    = (carr_cnt_i > 0) ? static_cast<size_t>(carr_cnt_i) : 0u;
    if (!carr || carr_cnt == 0) {
        g_orig_border_dist(this_ctry, flag_dl);
        return;
    }
    const uint64_t my_tag = *reinterpret_cast<const uint64_t*>(my_cb + 0x20);
    const int16_t  my_cid = static_cast<int16_t>(my_tag >> 32);
    const void*    my_cap = *reinterpret_cast<const void* const*>(my_cb + 0x14B0);

    thread_local std::vector<BorderProvInfo> tl_my_provs;
    thread_local std::vector<BorderProvInfo> tl_other_provs;
    tl_my_provs.clear();

    // Collect my_provs: owned (+0x2338 vector) + colony (+0x9A78->+0x30/3C) + qualifying subjects (+0x1A18)
    {
        const auto* pbeg = *reinterpret_cast<const int32_t* const*>(my_cb + 0x2338);
        const auto* pend = *reinterpret_cast<const int32_t* const*>(my_cb + 0x2340);
        for (const int32_t* it = pbeg; it < pend; ++it) {
            if (!AppendBorderProv(*it, my_cap, prov_base, prov_cnt, map_pdata, tl_my_provs)) {
                g_orig_border_dist(this_ctry, flag_dl);
                return;
            }
        }
        const uint8_t* col = *reinterpret_cast<const uint8_t* const*>(my_cb + 0x9A78);
        if (col) {
            const auto* cbeg = *reinterpret_cast<const int32_t* const*>(col + 0x30);
            int32_t ccnt     = *reinterpret_cast<const int32_t*>(col + 0x3C);
            for (int32_t k = 0; k < ccnt; ++k) {
                if (!AppendBorderProv(cbeg[k], my_cap, prov_base, prov_cnt, map_pdata, tl_my_provs)) {
                    g_orig_border_dist(this_ctry, flag_dl);
                    return;
                }
            }
        }
        const auto* sbeg = *reinterpret_cast<const uint64_t* const*>(my_cb + 0x1A18);
        const auto* send = *reinterpret_cast<const uint64_t* const*>(my_cb + 0x1A20);
        for (const uint64_t* sit = sbeg; sit < send; ++sit) {
            int16_t scid = static_cast<int16_t>((*sit) >> 32);
            if (scid < 0 || static_cast<size_t>(scid) >= carr_cnt) continue;
            const uint8_t* subj = carr[scid];
            if (!subj || subj[0x18F7] == 0) continue;
            const uint8_t* st = fn_get_subj_type(subj);
            if (!st || st[0x151] == 0) continue;
            const auto* sp = *reinterpret_cast<const int32_t* const*>(subj + 0x1338);
            int32_t scnt   = *reinterpret_cast<const int32_t*>(subj + 0x1344);
            for (int32_t k = 0; k < scnt; ++k) {
                if (!AppendBorderProv(sp[k], my_cap, prov_base, prov_cnt, map_pdata, tl_my_provs)) {
                    g_orig_border_dist(this_ctry, flag_dl);
                    return;
                }
            }
            const uint8_t* scol = *reinterpret_cast<const uint8_t* const*>(subj + 0x9A78);
            if (scol) {
                const auto* scbeg = *reinterpret_cast<const int32_t* const*>(scol + 0x30);
                int32_t sccnt     = *reinterpret_cast<const int32_t*>(scol + 0x3C);
                for (int32_t k = 0; k < sccnt; ++k) {
                    if (!AppendBorderProv(scbeg[k], my_cap, prov_base, prov_cnt, map_pdata, tl_my_provs)) {
                        g_orig_border_dist(this_ctry, flag_dl);
                        return;
                    }
                }
            }
        }
    }

    const auto* gs_cbeg = *reinterpret_cast<uint8_t* const* const*>(gs + 0x1CE8);
    const auto* gs_cend = *reinterpret_cast<uint8_t* const* const*>(gs + 0x1CF0);
    const intptr_t n_ctries = (gs_cbeg && gs_cend > gs_cbeg) ? (gs_cend - gs_cbeg) : 0;

    const BorderProvInfo* my_data = tl_my_provs.data();
    const size_t my_cnt = tl_my_provs.size();

    for (intptr_t ci = 1; ci < n_ctries; ++ci) {
        uint8_t* other = gs_cbeg[ci];
        if (!other) continue;
        const uint64_t o_tag = *reinterpret_cast<const uint64_t*>(other + 0x20);
        const int16_t  o_cid = static_cast<int16_t>(o_tag >> 32);
        if (o_cid == my_cid) continue;

        uint16_t min_non_ovs = 0xFA00u;
        uint16_t min_all     = 0xFA00u;

        const uint8_t* o_obj = (o_cid >= 0 && static_cast<size_t>(o_cid) < carr_cnt) ? carr[o_cid] : nullptr;
        const bool o_exists = o_obj && (*reinterpret_cast<const int32_t*>(o_obj + 0x1344) != 0 || o_obj[0x26] == 7u);
        if (o_exists && my_cnt > 0) {
            tl_other_provs.clear();
            const void* o_cap = *reinterpret_cast<const void* const*>(o_obj + 0x14B0);

            const auto* opbeg = *reinterpret_cast<const int32_t* const*>(o_obj + 0x2338);
            const auto* opend = *reinterpret_cast<const int32_t* const*>(o_obj + 0x2340);
            for (const int32_t* it = opbeg; it < opend; ++it) {
                AppendBorderProv(*it, o_cap, prov_base, prov_cnt, map_pdata, tl_other_provs);
            }
            const uint8_t* ocol = *reinterpret_cast<const uint8_t* const*>(o_obj + 0x9A78);
            if (ocol) {
                const auto* ocbeg = *reinterpret_cast<const int32_t* const*>(ocol + 0x30);
                int32_t occnt     = *reinterpret_cast<const int32_t*>(ocol + 0x3C);
                for (int32_t k = 0; k < occnt; ++k) {
                    AppendBorderProv(ocbeg[k], o_cap, prov_base, prov_cnt, map_pdata, tl_other_provs);
                }
            }
            const auto* osbeg = *reinterpret_cast<const uint64_t* const*>(o_obj + 0x1A18);
            const auto* osend = *reinterpret_cast<const uint64_t* const*>(o_obj + 0x1A20);
            for (const uint64_t* sit = osbeg; sit < osend; ++sit) {
                int16_t scid = static_cast<int16_t>((*sit) >> 32);
                if (scid < 0 || static_cast<size_t>(scid) >= carr_cnt) continue;
                const uint8_t* subj = carr[scid];
                if (!subj) continue;
                const uint8_t* st = fn_get_subj_type(subj);
                if (!st || st[0x151] == 0) continue;
                const auto* sp = *reinterpret_cast<const int32_t* const*>(subj + 0x1338);
                int32_t scnt   = *reinterpret_cast<const int32_t*>(subj + 0x1344);
                for (int32_t k = 0; k < scnt; ++k) {
                    AppendBorderProv(sp[k], o_cap, prov_base, prov_cnt, map_pdata, tl_other_provs);
                }
            }

            const BorderProvInfo* o_data = tl_other_provs.data();
            const size_t o_cnt = tl_other_provs.size();
            if (o_cnt > 0) {
                int32_t best_d2_non_ovs = INT32_MAX;
                int32_t best_d2_all     = INT32_MAX;
                bool    adj_non_ovs     = false;
                bool    adj_all         = false;

                for (size_t mi = 0; mi < my_cnt; ++mi) {
                    const BorderProvInfo& mp = my_data[mi];
                    const int32_t m_pid = mp.pid;
                    const int16_t mx    = mp.x;
                    const int16_t my    = mp.y;
                    const uint8_t m_ovs = mp.overseas;

                    for (size_t oi = 0; oi < o_cnt; ++oi) {
                        const BorderProvInfo& op = o_data[oi];
                        const bool pair_ovs = (m_ovs != 0u) || (op.overseas != 0u);
                        if (pair_ovs && adj_all) continue;

                        if (m_pid == op.pid || IsBorderProvAdjacent(op.adj_tbl, op.adj_cap, m_pid)) {
                            adj_all     = true;
                            best_d2_all = 0;
                            if (!pair_ovs) {
                                adj_non_ovs     = true;
                                best_d2_non_ovs = 0;
                                goto pair_done;
                            }
                            continue;
                        }

                        int16_t raw_dx = static_cast<int16_t>(mx - op.x);
                        int16_t raw_dy = static_cast<int16_t>(my - op.y);
                        int16_t abs_dx = (raw_dx < 0) ? static_cast<int16_t>(-raw_dx) : raw_dx;
                        int32_t dx = (static_cast<int32_t>(abs_dx) > half_w)
                                         ? static_cast<int32_t>(static_cast<int16_t>(map_w - abs_dx))
                                         : static_cast<int32_t>(raw_dx);
                        int32_t dy = static_cast<int32_t>(raw_dy);
                        int32_t d2 = dx * dx + dy * dy;

                        if (d2 < best_d2_all) best_d2_all = d2;
                        if (!pair_ovs && d2 < best_d2_non_ovs) best_d2_non_ovs = d2;
                    }
                }
            pair_done:
                if (adj_non_ovs) {
                    min_non_ovs = 0u;
                } else if (best_d2_non_ovs != INT32_MAX) {
                    min_non_ovs = D2ToBorderDistExact(best_d2_non_ovs);
                }
                if (adj_all) {
                    min_all = 0u;
                } else if (best_d2_all != INT32_MAX) {
                    min_all = D2ToBorderDistExact(best_d2_all);
                }
            }
        }

        fn_set_border_dist(this_ctry, o_tag, min_non_ovs, min_all);
        fn_set_border_dist(other, my_tag, min_non_ovs, min_all);
    }

    SC_HOT_INC(g_bdist_fast);

    if (g_cfg.verify_mode) {
        const auto* a1 = *reinterpret_cast<const uint16_t* const*>(my_cb + 0x2398);
        const auto* a2 = *reinterpret_cast<const uint16_t* const*>(my_cb + 0x23B0);
        size_t n1 = (*reinterpret_cast<const uintptr_t*>(my_cb + 0x23A0) - reinterpret_cast<uintptr_t>(a1)) >> 1;
        size_t n2 = (*reinterpret_cast<const uintptr_t*>(my_cb + 0x23B8) - reinterpret_cast<uintptr_t>(a2)) >> 1;
        std::vector<uint16_t> fast1(a1, a1 + n1);
        std::vector<uint16_t> fast2(a2, a2 + n2);
        g_orig_border_dist(this_ctry, flag_dl);
        const auto* o1 = *reinterpret_cast<const uint16_t* const*>(my_cb + 0x2398);
        const auto* o2 = *reinterpret_cast<const uint16_t* const*>(my_cb + 0x23B0);
        for (size_t i = 0; i < n1 && i < n2; ++i) {
            if (fast1[i] != o1[i] || fast2[i] != o2[i]) {
                LogSimVerifyMismatch(g_bdist_mismatches, 1u,
                    "BorderDist my=%d other=%zu fast=(%u,%u) orig=(%u,%u)",
                    my_cid, i, fast1[i], fast2[i], o1[i], o2[i]);
                break;
            }
        }
    }
}

// 9. Exact Early-Out Hoist for CProvince::CalculateRevoltRebelFaction (0xA255D0)
// Vanilla calls PickBestRebelType (0xA93950) before checking whether the current faction is kept.
void __fastcall Hook_MonthRebelFac(void* prov, uint8_t bKeepType, uint8_t bResetFaction) {
    SC_HOT_INC(g_rebel_calls);
    // Monthly ProvSerial (0x9F4AF5) calls with bKeepType=1, bResetFaction=0; when existing
    // faction progress > 20% and unrest >= 0, vanilla returns immediately after PickBestRebelType.
    if (prov && bResetFaction == 0u && fn_resolve_rebel && fn_prov_get_unrest) {
        const uintptr_t g_rebel_cfg = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_RebelCfg);
        if (g_rebel_cfg && *reinterpret_cast<const uint8_t*>(g_rebel_cfg + 0x40) != 0) {
            SC_HOT_INC(g_rebel_hits);
            return;
        }
        const auto* pb = reinterpret_cast<const uint8_t*>(prov);
        if (pb[0x46F] != 0u) {
            const auto* cur_fac = reinterpret_cast<const uint8_t*>(fn_resolve_rebel(pb + 0x81C));
            if (cur_fac && *reinterpret_cast<const int32_t*>(cur_fac + 0x148) > 20000) {
                int32_t unrest = 0;
                int32_t param  = *reinterpret_cast<const int32_t*>(pb + 0x2DE4);
                fn_prov_get_unrest(prov, &unrest, &param);
                if (unrest >= 0) {
                    SC_HOT_INC(g_rebel_hits);
                    return;
                }
            }
        }
    }
    g_orig_rebel_fac(prov, bKeepType, bResetFaction);
}

struct LoyEquilMemo {
    const void* est = nullptr;
    uint64_t tag = 0;
    uint64_t ses_ep = 0;
    uint64_t est_fp = 0;
    uint32_t glob_ep = 0;
    uint32_t cmod_ep = 0;
    int32_t val = 0;
};
thread_local LoyEquilMemo tl_loyeq_memo{};

// 0x719280 (GetLoyaltyEquilibrium): UpdateEstates calls 0x7191A0 (which calls 0x719280) then immediately repeats 0x719280.
int32_t* __fastcall Hook_GetLoyaltyEquil(void* est, int32_t* out_val, uint64_t country_tag, void* out_tooltip) {
    SC_HOT_INC(g_loyeq_calls);
    if (!est || !out_val || out_tooltip != nullptr) {
        return g_orig_loy_equil(est, out_val, country_tag, out_tooltip);
    }
    const auto* eb = reinterpret_cast<const uint8_t*>(est);
    const int16_t cid = static_cast<int16_t>(country_tag >> 32);
    const uint32_t cmod_ep = (cid >= 0 && cid < 4096) ? g_country_mod_epoch[cid].load(std::memory_order_acquire) : 0u;
    const uint32_t glob_ep = g_global_epoch.load(std::memory_order_acquire);
    const uint64_t ses_ep  = g_session_epoch.load(std::memory_order_acquire);
    const uint64_t est_fp  =
        static_cast<uint64_t>(*reinterpret_cast<const uint32_t*>(eb + 0x18)) ^
        (static_cast<uint64_t>(*reinterpret_cast<const uint32_t*>(eb + 0x20)) << 32) ^
        (*reinterpret_cast<const uint64_t*>(eb + 0x98) * 0x9E3779B97F4A7C15ULL);

    LoyEquilMemo& m = tl_loyeq_memo;
    if (m.est == est && m.tag == country_tag && m.est_fp == est_fp && m.glob_ep == glob_ep &&
        m.cmod_ep == cmod_ep && m.ses_ep == ses_ep) {
        if (g_cfg.verify_mode) {
            int32_t orig = 0;
            g_orig_loy_equil(est, &orig, country_tag, nullptr);
            if (orig != m.val) g_loyeq_mismatches.fetch_add(1u, std::memory_order_relaxed);
            *out_val = orig;
            return out_val;
        }
        SC_HOT_INC(g_loyeq_hits);
        *out_val = m.val;
        return out_val;
    }
    int32_t* ret = g_orig_loy_equil(est, out_val, country_tag, nullptr);
    m.est = est; m.tag = country_tag; m.est_fp = est_fp; m.glob_ep = glob_ep; m.cmod_ep = cmod_ep; m.ses_ep = ses_ep;
    m.val = *out_val;
    return ret;
}

// CProvince::UpdateTradePower (0xA21650 Steam / 0xA20630 GOG)
// Lock-Free Seqlock Fingerprint Epoch Cache covering 100% of CalcTradePower (0xA20CA0 / 0xA1FC80) inputs.
__forceinline uint32_t GetTradePowerYmKey(uintptr_t gs) {
    const int32_t raw_date = *reinterpret_cast<const int32_t*>(gs + eu4::OFF_GameState_Date);
    thread_local int32_t  tl_tp_date = INT32_MIN;
    thread_local uint32_t tl_tp_ym   = 0u;
    if (raw_date != tl_tp_date) {
        const eu4::DecodedDate d = eu4::DecodeEu4Date(raw_date);
        tl_tp_date = raw_date;
        tl_tp_ym   = (static_cast<uint32_t>(d.year) << 4) | (static_cast<uint32_t>(d.month) & 0xFu);
    }
    return tl_tp_ym;
}

__forceinline void StoreOrVerifyProvTradePowerZero(void* prov, uint8_t* pb, const char* kind_lbl, int32_t pid, int32_t ctrl_cid) {
    SC_HOT_INC(g_prov_tp_hits);
    if (g_cfg.verify_mode) {
        g_orig_prov_upd_tp(prov);
        const int32_t orig_v = *reinterpret_cast<const int32_t*>(pb + 0x890);
        if (orig_v != 0) {
            LogSimVerifyMismatch(g_prov_tp_mismatches, 1u,
                "ProvTradePow(%s) pid=%d ctrl=%d orig=%d", kind_lbl, pid, ctrl_cid, orig_v);
        }
        return;
    }
    if (*reinterpret_cast<const int32_t*>(pb + 0x890) != 0) {
        *reinterpret_cast<int32_t*>(pb + 0x890) = 0;
    }
}

void __fastcall Hook_ProvUpdTradePow(void* prov) {
    if (!prov || !g_prov_tp_slots) {
        g_orig_prov_upd_tp(prov);
        return;
    }

    SC_HOT_INC(g_prov_tp_calls);

    auto* pb = reinterpret_cast<uint8_t*>(prov);

    // Exact early-out #1 (0xA20CE6): prov->m_pTradeNode == nullptr -> trade power is 0
    const uintptr_t tn = *reinterpret_cast<const uintptr_t*>(pb + 0xE8);
    if (tn == 0) {
        StoreOrVerifyProvTradePowerZero(prov, pb, "nullTN", *reinterpret_cast<const int32_t*>(pb + 0x20), -1);
        return;
    }

    const int32_t pid = ResolveProvIdFast(prov);
    if (pid < 0 || static_cast<uint32_t>(pid) >= kMaxCachedProvs) {
        g_orig_prov_upd_tp(prov);
        return;
    }

    const uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    const uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
    if (!gs || !cm) {
        g_orig_prov_upd_tp(prov);
        return;
    }
    const int32_t ccnt = *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C);
    const auto* carr   = *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array);
    const uint64_t ctrl_raw = *reinterpret_cast<const uint64_t*>(pb + 0x470);
    const int16_t  ctrl_cid = static_cast<int16_t>(ctrl_raw >> 32);
    if (!carr || ctrl_cid < 0 || static_cast<int32_t>(ctrl_cid) >= ccnt || !carr[ctrl_cid]) {
        g_orig_prov_upd_tp(prov);
        return;
    }

    const auto* ctrl_c = reinterpret_cast<const uint8_t*>(carr[ctrl_cid]);
    const auto* tech   = *reinterpret_cast<const uint8_t* const*>(ctrl_c + 0x2440);
    if (!tech) {
        g_orig_prov_upd_tp(prov);
        return;
    }

    // Exact early-out #2 (0xA20D25): controller tech[0x79] == 0 -> trade power is 0
    const uint8_t tech_flag = tech[0x79];
    if (tech_flag == 0u) {
        StoreOrVerifyProvTradePowerZero(prov, pb, "tech0", pid, static_cast<int32_t>(ctrl_cid));
        return;
    }

    // Guard: both province modifier and controller modifier must be finalized (state == 2)
    if (*reinterpret_cast<const int32_t*>(pb + 0x988) != 2 ||
        *reinterpret_cast<const int32_t*>(ctrl_c + 0x28C8) != 2) {
        g_orig_prov_upd_tp(prov);
        return;
    }

    ProvTradePowerSlot& s = g_prov_tp_slots[pid];
    const uint32_t lep    = s.local_epoch.load(std::memory_order_acquire);
    if ((lep & 1u) != 0u) {
        g_orig_prov_upd_tp(prov);
        return;
    }

    const uint64_t own_raw   = *reinterpret_cast<const uint64_t*>(pb + 0x468);
    const uint16_t own_cid_u = static_cast<uint16_t>(own_raw >> 32);
    const uint8_t  flags_958 = pb[0x958];

    // Live Trade Company dominant-merchant bit (exact 0xB3BE30 scan when flags_958 & 4)
    uint8_t tc_dom = 0u;
    if ((flags_958 & 4u) != 0u) {
        const auto* tcr = *reinterpret_cast<const uint8_t* const*>(pb + 0x8A8);
        if (tcr) {
            const auto* beg = *reinterpret_cast<const uint8_t* const* const*>(tcr + 0x28);
            const auto* end = *reinterpret_cast<const uint8_t* const* const*>(tcr + 0x30);
            if (beg && end > beg) {
                for (const uint8_t* const* it = beg; it < end; ++it) {
                    const uint8_t* tc = *it;
                    if (tc && static_cast<uint16_t>((*reinterpret_cast<const uint64_t*>(tc + 0x1C0)) >> 32) == own_cid_u) {
                        tc_dom = tc[0x40];
                        break;
                    }
                }
            }
        }
    }

    const uint32_t raw_devast = *reinterpret_cast<const uint32_t*>(pb + 0x2E8);
    const uint32_t raw_manp   = *reinterpret_cast<const uint32_t*>(pb + 0x3E0);
    const uint32_t raw_tax    = *reinterpret_cast<const uint32_t*>(pb + 0x3E4);
    const uint32_t raw_prod   = *reinterpret_cast<const uint32_t*>(pb + 0x3E8);
    const uint32_t raw_aut    = *reinterpret_cast<const uint32_t*>(pb + 0x428);
    const uint32_t ym_key     = GetTradePowerYmKey(gs);

    const uint64_t ses_ep = g_session_epoch.load(std::memory_order_acquire);
    const uint32_t tp_ep  = g_trade_power_epoch.load(std::memory_order_acquire);
    const uint64_t ses_tp = (ses_ep << 32) | static_cast<uint64_t>(tp_ep);
    const uint32_t cme    = GetCountryModEpoch(ctrl_cid);

    const uint64_t exact_ids =
        static_cast<uint64_t>(static_cast<uint16_t>(ctrl_cid)) |
        (static_cast<uint64_t>(own_cid_u) << 16) |
        (static_cast<uint64_t>(flags_958) << 32) |
        (static_cast<uint64_t>(tc_dom) << 40) |
        (static_cast<uint64_t>(tech_flag) << 48) |
        (static_cast<uint64_t>(pb[0x46F] != 0u ? 1u : 0u) << 56);
    const uint64_t dev_aut_fp =
        (static_cast<uint64_t>(raw_aut) << 32) ^
        static_cast<uint64_t>(raw_devast) ^
        (static_cast<uint64_t>(raw_tax)  * 0x9E3779B97F4A7C15ULL) ^
        (static_cast<uint64_t>(raw_prod) * 0xBF58476D1CE4E5B9ULL) ^
        (static_cast<uint64_t>(raw_manp) * 0x94D049BB133111EBULL);

    const uint32_t sq1 = s.seq.load(std::memory_order_acquire);
    if ((sq1 & 1u) == 0u) {
        const uint64_t  c_ses_tp = s.ses_tp_ep;
        const uintptr_t c_tn     = s.tn_ptr;
        const uint64_t  c_ids    = s.exact_ids;
        const uint64_t  c_da     = s.dev_aut_fp;
        const uint32_t  c_lep    = s.lep;
        const uint32_t  c_cme    = s.ctrl_mod_ep;
        const int32_t   c_val    = s.val;
        const uint32_t  c_ym     = s.ym_key;
        std::atomic_thread_fence(std::memory_order_acquire);
        const uint32_t sq2 = s.seq.load(std::memory_order_relaxed);
        if (sq1 == sq2 && c_ses_tp == ses_tp && c_tn == tn && c_ids == exact_ids &&
            c_da == dev_aut_fp && c_lep == lep && c_cme == cme && c_ym == ym_key) {
            SC_HOT_INC(g_prov_tp_hits);
            if (g_cfg.verify_mode) {
                g_orig_prov_upd_tp(prov);
                const int32_t orig_v = *reinterpret_cast<const int32_t*>(pb + 0x890);
                if (orig_v != c_val) {
                    LogSimVerifyMismatch(g_prov_tp_mismatches, 1u,
                        "ProvTradePow pid=%d ctrl=%d own=%u f958=0x%02X tc=%u cached=%d orig=%d",
                        pid, static_cast<int>(ctrl_cid), static_cast<unsigned>(own_cid_u),
                        static_cast<unsigned>(flags_958), static_cast<unsigned>(tc_dom), c_val, orig_v);
                }
                return;
            }
            if (*reinterpret_cast<const int32_t*>(pb + 0x890) != c_val) {
                *reinterpret_cast<int32_t*>(pb + 0x890) = c_val;
            }
            return;
        }
    }

    g_orig_prov_upd_tp(prov);
    const int32_t computed = *reinterpret_cast<const int32_t*>(pb + 0x890);

    if (*reinterpret_cast<const int32_t*>(pb + 0x988) == 2 &&
        *reinterpret_cast<const int32_t*>(ctrl_c + 0x28C8) == 2 &&
        s.local_epoch.load(std::memory_order_acquire) == lep &&
        GetCountryModEpoch(ctrl_cid) == cme &&
        g_trade_power_epoch.load(std::memory_order_acquire) == tp_ep &&
        g_session_epoch.load(std::memory_order_acquire) == ses_ep) {
        uint32_t expected_sq = s.seq.load(std::memory_order_relaxed);
        if ((expected_sq & 1u) == 0u &&
            s.seq.compare_exchange_strong(expected_sq, expected_sq + 1u, std::memory_order_acq_rel)) {
            s.ses_tp_ep   = ses_tp;
            s.tn_ptr      = tn;
            s.exact_ids   = exact_ids;
            s.dev_aut_fp  = dev_aut_fp;
            s.lep         = lep;
            s.ctrl_mod_ep = cme;
            s.val         = computed;
            s.ym_key      = ym_key;
            s.seq.store(expected_sq + 2u, std::memory_order_release);
        }
    }
}

__forceinline void AdvanceMilAccessEpoch(uint32_t delta) {
    const uint32_t next = g_mil_epoch.fetch_add(delta, std::memory_order_acq_rel) + delta;
    // Wrap guard for 28-bit epoch (after 268M mutations)
    if (((next >> 1) & 0x0FFFFFFFu) == 0u && g_mil_table) {
        for (uint32_t i = 0; i < kMilTableSize; ++i) {
            g_mil_table[i].store(0ULL, std::memory_order_relaxed);
        }
    }
}

template <typename FnPtr>
bool InstallHookSpec(const eu4::HookSpec& sp, FnPtr detour, FnPtr* out_orig) {
    return eu4::InstallNear5Typed(g_eu4_base, sp, detour, out_orig);
}

} // namespace

void PushSuppressProvCalcMod() { ++tl_suppress_prov_cm; }
void PopSuppressProvCalcMod()  { --tl_suppress_prov_cm; }

uint64_t PackRelStrengthKey(int16_t cid_a, int16_t cid_b, uint8_t valid_b, uint16_t flags9) {
    return (static_cast<uint64_t>(static_cast<uint16_t>(cid_a)) << 48) |
           (static_cast<uint64_t>(static_cast<uint16_t>(cid_b)) << 32) |
           (static_cast<uint64_t>(valid_b) << 24) |
           static_cast<uint64_t>(flags9 & 0x1FFu);
}

uint64_t PackMilAccessKey(int16_t taker_idx, int16_t giver_idx, uint8_t chk_cond, uint8_t chk_alt, uint8_t giver_valid) {
    return static_cast<uint64_t>(static_cast<uint16_t>(taker_idx)) |
           (static_cast<uint64_t>(static_cast<uint16_t>(giver_idx)) << 16) |
           (static_cast<uint64_t>(chk_cond != 0 ? 1u : 0u) << 32) |
           (static_cast<uint64_t>(chk_alt != 0 ? 1u : 0u) << 33) |
           (static_cast<uint64_t>(giver_valid != 0 ? 1u : 0u) << 34);
}

uint64_t GetAiFmEpoch() {
    return g_ai_fm_epoch.load(std::memory_order_acquire);
}

uint64_t GetSessionEpoch() {
    return g_session_epoch.load(std::memory_order_acquire);
}

uint32_t GetGlobalEpoch() {
    return g_global_epoch.load(std::memory_order_acquire);
}

uint32_t GetCountryModGlobalBump() {
    return g_country_mod_global_bump.load(std::memory_order_acquire);
}

void BumpDiploMemoEpoch() {
    g_ai_fm_epoch.fetch_add(1u, std::memory_order_acq_rel);
}

void RegisterSessionResetCallback(void (*cb)()) {
    if (!cb) return;
    size_t idx = g_session_reset_cnt.fetch_add(1u, std::memory_order_acq_rel);
    if (idx < kMaxSessionResetCbs) {
        g_session_reset_cbs[idx] = cb;
    }
}

void NotifySessionReset() {
    g_session_epoch.fetch_add(1u, std::memory_order_acq_rel);
    g_trade_power_epoch.fetch_add(1u, std::memory_order_acq_rel);
    g_ai_fm_epoch.fetch_add(1u, std::memory_order_acq_rel);
    size_t n = g_session_reset_cnt.load(std::memory_order_acquire);
    if (n > kMaxSessionResetCbs) n = kMaxSessionResetCbs;
    for (size_t i = 0; i < n; ++i) {
        if (g_session_reset_cbs[i]) g_session_reset_cbs[i]();
    }
}

void BeginMilAccessMutation() {
    if (g_mil_mut_depth.fetch_add(1, std::memory_order_acq_rel) == 0) {
        g_mil_epoch.fetch_add(1u, std::memory_order_acq_rel);
    }
}

void EndMilAccessMutation() {
    g_ai_fm_epoch.fetch_add(1u, std::memory_order_relaxed);
    if (g_mil_mut_depth.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        AdvanceMilAccessEpoch(1u);
    }
}

void InvalidateSimCachesGlobal() {
    g_global_epoch.fetch_add(1u, std::memory_order_acq_rel);
    g_country_mod_global_bump.fetch_add(1u, std::memory_order_release);
    g_ai_fm_epoch.fetch_add(1u, std::memory_order_acq_rel);
    // Bump mil_epoch by 2 (keeps even parity while advancing ep_28 by 1)
    AdvanceMilAccessEpoch(2u);
}

void InvalidateCountryModCache(const void* country) {
    if (!country) return;
    int16_t cid = *reinterpret_cast<const int16_t*>(reinterpret_cast<const uint8_t*>(country) + 0x24);
    g_country_mod_epoch[static_cast<uint16_t>(cid) & 0xFFFu].fetch_add(1u, std::memory_order_release);
    g_country_mod_global_bump.fetch_add(1u, std::memory_order_release);
}

void InvalidateProvDevCache(int32_t pid) {
    // Advance by 2 to preserve even/stable parity on local_epoch.
    BumpProvLocalEpochsByPid(pid, 2u);
}

bool InitSimCache(uintptr_t eu4_base, const SimCacheConfig& cfg) {
    g_cfg = cfg;
    g_eu4_base = eu4_base;
    if (!cfg.enabled || !eu4_base) return false;
    LARGE_INTEGER fq{};
    QueryPerformanceFrequency(&fq);
    g_sc_qpc_to_ms = (fq.QuadPart > 0) ? (1000.0 / static_cast<double>(fq.QuadPart)) : 0.0;

    for (uint32_t i = 0; i < 4096; ++i) {
        g_country_mod_epoch[i].store(1u, std::memory_order_relaxed);
    }

    if (cfg.rel_strength_cache) {
        fn_is_overseas     = reinterpret_cast<FnIsOverseas>(eu4_base + eu4::RVA_Fn_IsOverseas);
        fn_get_subj_type   = reinterpret_cast<FnGetSubjectType>(eu4_base + eu4::RVA_Fn_GetSubjectType);
        fn_calc_str_maxfl  = reinterpret_cast<FnCalcStrMaxFL>(eu4_base + eu4::RVA_Fn_CalcStrMaxFL);
        fn_calc_str_cur    = reinterpret_cast<FnCalcStrCur>(eu4_base + eu4::RVA_Fn_CalcStrCur);
        g_rel_shared_slots = new RelCacheSlot[kRelCacheSize]();
        g_rel_installed = InstallHookSpec(eu4::kHookGetRelativeStrength, &Hook_GetRelativeStrength, &g_orig_rel_str);
    }

    bool need_prov_cm = cfg.prov_dev_dbsp_cache || cfg.fort_level_cache || cfg.prov_prune_cache || cfg.trade_power_cache;
    bool prov_cm_ok = false;
    if (need_prov_cm) {
        fn_dbg_logger_inst = reinterpret_cast<FnGetPtr0>(eu4_base + eu4::RVA_Fn_DbgLoggerInst);
        fn_get_static_mods = reinterpret_cast<FnGetPtr0>(eu4_base + eu4::RVA_Fn_GetStaticMods);
        fn_vec_094300      = reinterpret_cast<FnVoidPtr1>(eu4_base + eu4::RVA_Fn_VecDtor094300);
        fn_op_new          = reinterpret_cast<FnOpNew>(eu4_base + eu4::RVA_Fn_OpNew);
        fn_copy_static_mod = reinterpret_cast<FnVoidPtr2>(eu4_base + eu4::RVA_Fn_CopyStaticMod);
        fn_cmod_add_scaled = reinterpret_cast<FnVoidPtr3>(eu4_base + eu4::RVA_Fn_CModAddScaled);
        fn_cmod_add_ref    = reinterpret_cast<FnVoidPtr2>(eu4_base + eu4::RVA_Fn_CModAddRef);
        fn_cmod_add_owned  = reinterpret_cast<FnVoidPtr2>(eu4_base + eu4::RVA_Fn_CModAddOwned);
        fn_cmod_scale      = reinterpret_cast<FnVoidPtr2>(eu4_base + eu4::RVA_Fn_CModScale);
        fn_smallarr_insert = reinterpret_cast<FnVoidPtr3>(eu4_base + eu4::RVA_Fn_SmallArrInsert);
        fn_vec_str_clear   = reinterpret_cast<FnVoidPtr1>(eu4_base + eu4::RVA_Fn_VecStrClear);
        fn_vec_str_assign  = reinterpret_cast<FnVecStrAssign>(eu4_base + eu4::RVA_Fn_VecStrAssign);
        fn_vec_u32_reserve = reinterpret_cast<FnVecU32Reserve>(eu4_base + eu4::RVA_Fn_VecU32Reserve);
        fn_msvc_str_assign = reinterpret_cast<FnMsvcStrAssign>(eu4_base + eu4::RVA_Fn_MsvcStrAssign);
        prov_cm_ok = InstallHookSpec(eu4::kHookProvCalcModInvalid, &Hook_ProvCalcMod, &g_orig_prov_cm);
        InstallHookSpec(eu4::kHookCopyStaticModAssign, &Hook_CopyStaticModAssign, &g_orig_copy_static_mod_assign);
        if (cfg.log_bench &&
            perf_hook::CheckPrologue(eu4_base + eu4::kProbeCtryUpdEstates.rva,
                                     eu4::kProbeCtryUpdEstates.prologue, eu4::kProbeCtryUpdEstates.len)) {
            InstallHookSpec(eu4::kProbeCtryUpdEstates, &Hook_CtryUpdEstatesTimed, &g_orig_updest);
        }
        // Always install Hook_AiForeignMinTimed (maintains tl_in_ai_fm + g_ai_fm_epoch; QPC gated on log_bench!)
        InstallHookSpec(eu4::kProbeAiForeignMin, &Hook_AiForeignMinTimed, &g_orig_aifm);
    }

    if (cfg.prov_dev_dbsp_cache && prov_cm_ok) {
        if (perf_hook::CheckPrologue(eu4_base + eu4::kHookProvGetTax.rva, eu4::kHookProvGetTax.prologue, eu4::kHookProvGetTax.len) &&
            perf_hook::CheckPrologue(eu4_base + eu4::kHookProvGetProd.rva, eu4::kHookProvGetProd.prologue, eu4::kHookProvGetProd.len) &&
            perf_hook::CheckPrologue(eu4_base + eu4::kHookProvGetManp.rva, eu4::kHookProvGetManp.prologue, eu4::kHookProvGetManp.len)) {
            g_prov_dev_slots = new ProvDevSlot[kMaxCachedProvs]();
            bool ok = true;
            ok &= InstallHookSpec(eu4::kHookProvGetTax,  &Hook_ProvGetDev<0>, &g_orig_get_tax);
            ok &= InstallHookSpec(eu4::kHookProvGetProd, &Hook_ProvGetDev<1>, &g_orig_get_prod);
            ok &= InstallHookSpec(eu4::kHookProvGetManp, &Hook_ProvGetDev<2>, &g_orig_get_manp);
            g_dev_installed = ok;
            if (ok && perf_hook::CheckPrologue(eu4_base + eu4::kProbeProvGetDev.rva,
                                               eu4::kProbeProvGetDev.prologue, eu4::kProbeProvGetDev.len)) {
                g_prov_totdev_slots = new ProvTotDevSlot[kMaxCachedProvs]();
                g_totdev_installed = InstallHookSpec(eu4::kProbeProvGetDev, &Hook_ProvGetTotalDev, &g_orig_prov_totdev);
            }
        }
        if (perf_hook::CheckPrologue(eu4_base + eu4::kProbeProvGetUnrest.rva,
                                     eu4::kProbeProvGetUnrest.prologue, eu4::kProbeProvGetUnrest.len)) {
            g_owner_unrest_slots = new OwnerUnrestSlot[kOwnerUnrestSlots]();
            g_unrest_installed = InstallHookSpec(eu4::kProbeProvGetUnrest, &Hook_ProvGetUnrest, &g_orig_prov_unrest);
        }
    }

    if (cfg.fort_level_cache && prov_cm_ok) {
        if (InstallHookSpec(eu4::kHookProvSetFortMaint, &Hook_ProvSetFortMaint, &g_orig_set_fort_maint)) {
            g_prov_fort_slots = new ProvFortSlot[kMaxCachedProvs]();
            g_fort_installed = InstallHookSpec(eu4::kProbeGetFortLevel, &Hook_GetMaxGarrison, &g_orig_max_garr);
        }
    }

    // Always hook CGameState::InitSavegame whenever SimCache is enabled so NotifySessionReset()
    // fires reliably across save/lobby reloads even if fast_mil_access_cache = 0!
    InstallHookSpec(eu4::kHookGSInitSavegame, &Hook_InitSavegame, &g_orig_init_save);

    bool mut_ok = false;
    if (cfg.mil_access_cache || cfg.trade_power_cache) {
        mut_ok = true;
        mut_ok &= InstallHookSpec(eu4::kHookDiploSetRelEntry,   &Hook_MilMutatorWrap<&g_orig_diplo_set>,      &g_orig_diplo_set);
        mut_ok &= InstallHookSpec(eu4::kHookDiploClear,         &Hook_MilMutatorWrap<&g_orig_diplo_clear>,    &g_orig_diplo_clear);
        mut_ok &= InstallHookSpec(eu4::kHookCtryRebuildAtWar,   &Hook_MilMutatorWrap<&g_orig_rebuild_war>,    &g_orig_rebuild_war);
        mut_ok &= InstallHookSpec(eu4::kHookCtryUpdateWarLists, &Hook_MilMutatorWrap<&g_orig_update_war>,     &g_orig_update_war);
        mut_ok &= InstallHookSpec(eu4::kHookCtrySetOverlord,    &Hook_MilMutatorWrap<&g_orig_set_overlord>,   &g_orig_set_overlord);
        mut_ok &= InstallHookSpec(eu4::kHookCtryInit,           &Hook_MilMutatorWrap<&g_orig_ctry_init>,      &g_orig_ctry_init);
        mut_ok &= InstallHookSpec(eu4::kHookCtryMonthlySerial,  &Hook_CtryMonthlySerialTimed,                 &g_orig_monthly_serial);
        if (cfg.log_bench) {
            InstallHookSpec(eu4::kHookMonRivals2F1D20, &Hook_MonSubTimed<&g_orig_mon_rivals, &g_mon_rivals_qpc>, &g_orig_mon_rivals);
            InstallHookSpec(eu4::kHookMonOpin2F2BD0,   &Hook_MonSubTimed<&g_orig_mon_opin,   &g_mon_opin_qpc>,   &g_orig_mon_opin);
            InstallHookSpec(eu4::kHookMonClaim303B40,  &Hook_MonSubTimed<&g_orig_mon_claim,  &g_mon_claim_qpc>,  &g_orig_mon_claim);
            InstallHookSpec(eu4::kHookMonWar3C5200,    &Hook_MonSubTimed<&g_orig_mon_3c52,   &g_mon_3c52_qpc>,   &g_orig_mon_3c52);
            InstallHookSpec(eu4::kHookMon3C5820,       &Hook_MonSubTimed<&g_orig_mon_3c58,   &g_mon_3c58_qpc>,   &g_orig_mon_3c58);
        }
        if (cfg.mil_access_cache && mut_ok) {
            g_mil_table = new std::atomic<uint64_t>[kMilTableSize]();
            g_mil_installed = InstallHookSpec(eu4::kProbeHasMilAccess, &Hook_HasMilAccess, &g_orig_mil_access);
        }
    }

    if (cfg.trade_power_cache && prov_cm_ok && mut_ok) {
        if (perf_hook::CheckPrologue(eu4_base + eu4::kHookProvUpdTradePow.rva,
                                     eu4::kHookProvUpdTradePow.prologue, eu4::kHookProvUpdTradePow.len)) {
            g_prov_tp_slots = new ProvTradePowerSlot[kMaxCachedProvs]();
            g_prov_tp_installed = InstallHookSpec(eu4::kHookProvUpdTradePow, &Hook_ProvUpdTradePow, &g_orig_prov_upd_tp);
        }
    }

    if (cfg.winter_cache) {
        g_winter_installed = InstallHookSpec(eu4::kHookClimateWinter, &Hook_ClimateWinter, &g_orig_winter);
    }
    if (cfg.prov_prune_cache && prov_cm_ok) {
        g_prov_prune_slots = new ProvPruneSlot[kMaxCachedProvs]();
        g_prune_installed = InstallHookSpec(eu4::kHookProvPruneMods, &Hook_ProvPruneMods, &g_orig_prune_mods);
    }
    if (cfg.trade_route_clear) {
        g_trdclr_installed = InstallHookSpec(eu4::kProbeCtryTrdRouteClr, &Hook_UpdateTradeRouteClear, &g_orig_trd_clr);
    }
    if (cfg.border_dist_fast) {
        fn_border_presync  = reinterpret_cast<FnBorderPreSync>(eu4_base + eu4::RVA_Fn_BorderPreSync);
        fn_set_border_dist = reinterpret_cast<FnSetBorderDist>(eu4_base + eu4::RVA_Fn_SetBorderDist);
        fn_is_overseas     = reinterpret_cast<FnIsOverseas>(eu4_base + eu4::RVA_Fn_IsOverseas);
        fn_get_subj_type   = reinterpret_cast<FnGetSubjectType>(eu4_base + eu4::RVA_Fn_GetSubjectType);
        g_bdist_installed  = InstallHookSpec(eu4::kProbeUpdateBorderDist, &Hook_UpdateBorderDist, &g_orig_border_dist);
    }
    if (cfg.rebel_fac_hoist) {
        fn_resolve_rebel   = reinterpret_cast<FnResolveRebel>(eu4_base + eu4::RVA_Fn_ResolveRebel);
        fn_prov_get_unrest = reinterpret_cast<FnProvGetUnrest>(eu4_base + eu4::RVA_Fn_ProvGetUnrest);
        g_rebel_installed  = InstallHookSpec(eu4::kProbeMonthRebelFac, &Hook_MonthRebelFac, &g_orig_rebel_fac);
    }
    if (cfg.rel_strength_cache) {
        g_loyeq_installed = InstallHookSpec(eu4::kHookGetLoyaltyEquil, &Hook_GetLoyaltyEquil, &g_orig_loy_equil);
    }

    if (cfg.v4_daily_monthly) {
        // MonthlySub PostLoop O(N_ALL^2) -> O(N_ALL) mid-function relay (Steam + GOG verified)
        {
            static constexpr uint8_t kMonPostStartBytes[7] = {0x49, 0x8B, 0x9F, 0xE8, 0x1C, 0x00, 0x00};
            static constexpr uint8_t kMonPostExitBytes[7]  = {0x49, 0x63, 0x9F, 0x14, 0x1D, 0x00, 0x00};
            const uintptr_t start_va = eu4_base + eu4::RVA_MonSub_PostLoopN2;
            uintptr_t exit_va = 0;
            if (perf_hook::CheckPrologue(eu4_base + eu4::RVA_MonSub_PostLoopEnd, kMonPostExitBytes, 7)) {
                exit_va = eu4_base + eu4::RVA_MonSub_PostLoopEnd;
            } else if (perf_hook::CheckPrologue(start_va + 0x8Fu, kMonPostExitBytes, 7)) {
                exit_va = start_va + 0x8Fu;
            }
            if (exit_va != 0 && perf_hook::CheckPrologue(start_va, kMonPostStartBytes, 7)) {
                uint8_t relay_code[48]{};
                // +00: sub rsp, 0x20
                relay_code[0x00] = 0x48; relay_code[0x01] = 0x83; relay_code[0x02] = 0xEC; relay_code[0x03] = 0x20;
                // +04: mov rcx, r15
                relay_code[0x04] = 0x4C; relay_code[0x05] = 0x89; relay_code[0x06] = 0xF9;
                // +07: call qword ptr [rip + 0x13] (-> +0x20)
                relay_code[0x07] = 0xFF; relay_code[0x08] = 0x15;
                relay_code[0x09] = 0x13; relay_code[0x0A] = 0x00; relay_code[0x0B] = 0x00; relay_code[0x0C] = 0x00;
                // +0D: add rsp, 0x20
                relay_code[0x0D] = 0x48; relay_code[0x0E] = 0x83; relay_code[0x0F] = 0xC4; relay_code[0x10] = 0x20;
                // +11: mov rdi, r15 (vanilla exit invariant)
                relay_code[0x11] = 0x4C; relay_code[0x12] = 0x89; relay_code[0x13] = 0xFF;
                // +14: mov rbx, r14 (vanilla exit invariant)
                relay_code[0x14] = 0x4C; relay_code[0x15] = 0x89; relay_code[0x16] = 0xF3;
                // +17: jmp qword ptr [rip + 0x0B] (-> +0x28)
                relay_code[0x17] = 0xFF; relay_code[0x18] = 0x25;
                relay_code[0x19] = 0x0B; relay_code[0x1A] = 0x00; relay_code[0x1B] = 0x00; relay_code[0x1C] = 0x00;
                relay_code[0x1D] = 0xCC; relay_code[0x1E] = 0xCC; relay_code[0x1F] = 0xCC;
                const uintptr_t fn_ptr = reinterpret_cast<uintptr_t>(&MonSubPostLoopFast);
                std::memcpy(relay_code + 0x20, &fn_ptr, 8);
                std::memcpy(relay_code + 0x28, &exit_va, 8);
                void* relay = perf_hook::AllocNearStub(sizeof(relay_code));
                if (relay) {
                    std::memcpy(relay, relay_code, sizeof(relay_code));
                    g_mon_postloop_installed = perf_hook::InstallRawNear5Jump(
                        "MonSub_PostLoopN2", start_va, kMonPostStartBytes, 7, relay);
                }
            }
        }

        // DailyTbb1 (0x2F99E0 Steam / 0x2F9990 GOG) Spy/Favors O(N_ACTIVE^2) Optimization
        if (eu4::RVA_Fn_DailyTbb1Dlc != 0) {
            fn_daily_tbb1_dlc = reinterpret_cast<FnDailyTbb1Dlc>(eu4_base + eu4::RVA_Fn_DailyTbb1Dlc);
            if (perf_hook::CheckPrologue(eu4_base + eu4::kHookDailyTbb1.rva,
                                         eu4::kHookDailyTbb1.prologue, eu4::kHookDailyTbb1.len)) {
                g_daily_tbb1_installed = InstallHookSpec(eu4::kHookDailyTbb1, &Hook_DailyTbb1, &g_orig_daily_tbb1);
            }
        }

        // DailyProvTbb2 (0x780770 Steam / 0x77F9B0 GOG) Coastal/Fleet Distance Optimization
        {
            const uintptr_t fn_va = eu4_base + eu4::kHookDailyProvTbb2.rva;
            if (perf_hook::CheckPrologue(fn_va, eu4::kHookDailyProvTbb2.prologue, eu4::kHookDailyProvTbb2.len)) {
                const auto* code = reinterpret_cast<const uint8_t*>(fn_va);
                // Verify identical RIP-relative loads on Steam (0x780770) & GOG (0x77F9B0):
                // +0x2B: 48 8B 2D <disp32> (g_GlobalMap)
                // +0x39: 48 8B 1D <disp32> (g_fleet_beg)
                // +0x4A: 4C 8B 35 <disp32> (g_fleet_end)
                if (code[0x2B] == 0x48 && code[0x2C] == 0x8B && code[0x2D] == 0x2D &&
                    code[0x39] == 0x48 && code[0x3A] == 0x8B && code[0x3B] == 0x1D &&
                    code[0x4A] == 0x4C && code[0x4B] == 0x8B && code[0x4C] == 0x35) {
                    int32_t d_map = 0, d_fbeg = 0, d_fend = 0;
                    std::memcpy(&d_map,  code + 0x2E, 4);
                    std::memcpy(&d_fbeg, code + 0x3C, 4);
                    std::memcpy(&d_fend, code + 0x4D, 4);
                    g_prov2_map_ptr_addr   = reinterpret_cast<const uintptr_t*>(fn_va + 0x2Bu + 7u + static_cast<intptr_t>(d_map));
                    g_prov2_fleet_beg_addr = reinterpret_cast<const uintptr_t*>(fn_va + 0x39u + 7u + static_cast<intptr_t>(d_fbeg));
                    g_prov2_fleet_end_addr = reinterpret_cast<const uintptr_t*>(fn_va + 0x4Au + 7u + static_cast<intptr_t>(d_fend));
                    g_daily_prov2_installed = InstallHookSpec(eu4::kHookDailyProvTbb2, &Hook_DailyProvTbb2, &g_orig_daily_prov2);
                }
            }
        }
    }

    if (cfg.log_path[0]) {
        char buf[560];
        sprintf_s(buf, EU4_PERF_LOG_PREFIX " [SimCache] RelStr=%s(131K), ProvDev=%s(Tot=%s,Unr=%s), TradePow=%s, MilAcc=%s, FortLvl=%s, Winter=%s, Prune=%s, TrdClr=%s, BorderDist=%s, RebelHoist=%s, MonPost=%s, Tbb1=%s, ProvTbb2=%s (ver=%d, bench=%d)",
            g_rel_installed          ? "OK" : "OFF",
            g_dev_installed          ? "OK" : "OFF",
            g_totdev_installed       ? "OK" : "OFF",
            g_unrest_installed       ? "OK" : "OFF",
            g_prov_tp_installed      ? "OK" : "OFF",
            g_mil_installed          ? "OK" : "OFF",
            g_fort_installed         ? "OK" : "OFF",
            g_winter_installed       ? "OK" : "OFF",
            g_prune_installed        ? "OK" : "OFF",
            g_trdclr_installed       ? "OK" : "OFF",
            g_bdist_installed        ? "OK" : "OFF",
            g_rebel_installed        ? "OK" : "OFF",
            g_mon_postloop_installed ? "OK" : "OFF",
            g_daily_tbb1_installed   ? "OK" : "OFF",
            g_daily_prov2_installed  ? "OK" : "OFF",
            cfg.verify_mode          ? 1 : 0,
            cfg.log_bench            ? 1 : 0);
        eu4_log::AppendLinePath(cfg.log_path, buf);
    }

    return g_rel_installed || g_dev_installed || g_prov_tp_installed || g_mil_installed || g_fort_installed ||
           g_winter_installed || g_prune_installed || g_trdclr_installed ||
           g_bdist_installed || g_rebel_installed || g_mon_postloop_installed ||
           g_daily_tbb1_installed || g_daily_prov2_installed;
}

void ShutdownSimCache(bool process_terminating) {
    g_rel_installed          = false;
    g_dev_installed          = false;
    g_prov_tp_installed      = false;
    g_mil_installed          = false;
    g_fort_installed         = false;
    g_winter_installed       = false;
    g_prune_installed        = false;
    g_trdclr_installed       = false;
    g_bdist_installed        = false;
    g_rebel_installed        = false;
    g_loyeq_installed        = false;
    g_mon_postloop_installed = false;
    g_totdev_installed       = false;
    g_unrest_installed       = false;
    g_daily_tbb1_installed   = false;
    g_daily_prov2_installed  = false;
    if (!process_terminating) {
        AcquireSRWLockExclusive(&g_tbb1_build_lock);
        const DailyTbb1Snap* t1 = g_tbb1_pub_snap.exchange(nullptr, std::memory_order_acq_rel);
        delete t1;
        for (DailyTbb1Snap* p : g_tbb1_retired) delete p;
        g_tbb1_retired.clear();
        ReleaseSRWLockExclusive(&g_tbb1_build_lock);

        AcquireSRWLockExclusive(&g_prov2_build_lock);
        const DailyProv2Snap* p2 = g_prov2_pub_snap.exchange(nullptr, std::memory_order_acq_rel);
        delete p2;
        for (DailyProv2Snap* p : g_prov2_retired) delete p;
        g_prov2_retired.clear();
        ReleaseSRWLockExclusive(&g_prov2_build_lock);
    }
}

SimCacheStats GetSimCacheStats() {
    SimCacheStats s{};
    s.rel_calls        = g_rel_calls.load(std::memory_order_relaxed);
    s.rel_hits         = g_rel_hits.load(std::memory_order_relaxed);
    s.rel_mismatches   = g_rel_mismatches.load(std::memory_order_relaxed);
    s.dev_calls        = g_dev_calls.load(std::memory_order_relaxed);
    s.dev_hits         = g_dev_hits.load(std::memory_order_relaxed);
    s.dev_mismatches   = g_dev_mismatches.load(std::memory_order_relaxed);
    s.mil_calls        = g_mil_calls.load(std::memory_order_relaxed);
    s.mil_hits         = g_mil_hits.load(std::memory_order_relaxed);
    s.mil_mismatches   = g_mil_mismatches.load(std::memory_order_relaxed);
    s.fort_calls       = g_fort_calls.load(std::memory_order_relaxed);
    s.fort_hits        = g_fort_hits.load(std::memory_order_relaxed);
    s.fort_mismatches  = g_fort_mismatches.load(std::memory_order_relaxed);
    s.winter_calls     = g_winter_calls.load(std::memory_order_relaxed);
    s.winter_hits      = g_winter_hits.load(std::memory_order_relaxed);
    s.prune_calls      = g_prune_calls.load(std::memory_order_relaxed);
    s.prune_hits       = g_prune_hits.load(std::memory_order_relaxed);
    s.trdclr_calls     = g_trdclr_calls.load(std::memory_order_relaxed);
    s.trdclr_hits      = g_trdclr_hits.load(std::memory_order_relaxed);
    s.bdist_calls      = g_bdist_calls.load(std::memory_order_relaxed);
    s.bdist_fast       = g_bdist_fast.load(std::memory_order_relaxed);
    s.bdist_mismatches = g_bdist_mismatches.load(std::memory_order_relaxed);
    s.rebel_calls      = g_rebel_calls.load(std::memory_order_relaxed);
    s.rebel_hits       = g_rebel_hits.load(std::memory_order_relaxed);
    s.rel_miss_navy    = g_rel_miss_navy.load(std::memory_order_relaxed);
    s.rel_miss_allies  = g_rel_miss_allies.load(std::memory_order_relaxed);
    s.rel_miss_war     = g_rel_miss_war.load(std::memory_order_relaxed);
    s.rel_miss_other   = g_rel_miss_other.load(std::memory_order_relaxed);
    s.mon_cser_calls      = g_mon_cser_calls.load(std::memory_order_relaxed);
    s.mon_cser_ms         = static_cast<double>(g_mon_cser_qpc.load(std::memory_order_relaxed)) * g_sc_qpc_to_ms;
    s.mon_cser_dead_calls = g_mon_cser_dead_calls.load(std::memory_order_relaxed);
    s.mon_cser_dead_ms    = static_cast<double>(g_mon_cser_dead_qpc.load(std::memory_order_relaxed)) * g_sc_qpc_to_ms;
    s.prov_cm_calls       = g_prov_cm_calls.load(std::memory_order_relaxed);
    s.prov_cm_ms          = static_cast<double>(g_prov_cm_qpc.load(std::memory_order_relaxed)) * g_sc_qpc_to_ms;
    s.prov_cm_rst_ms      = static_cast<double>(g_prov_cm_rst_qpc.load(std::memory_order_relaxed)) * g_sc_qpc_to_ms;
    s.prov_cm_c36_ms      = static_cast<double>(g_prov_cm_c36_qpc.load(std::memory_order_relaxed)) * g_sc_qpc_to_ms;
    s.csm_fast            = g_csm_fast.load(std::memory_order_relaxed);
    s.csm_fbk             = g_csm_fbk.load(std::memory_order_relaxed);
    s.csm_m_dflat         = g_csm_m_dflat.load(std::memory_order_relaxed);
    s.csm_m_vec           = g_csm_m_vec.load(std::memory_order_relaxed);
    s.csm_m_c8            = g_csm_m_c8.load(std::memory_order_relaxed);
    s.csm_m_cap           = g_csm_m_cap.load(std::memory_order_relaxed);
    s.csm_m_str           = g_csm_m_str.load(std::memory_order_relaxed);
    s.mon_rk_ms           = static_cast<double>(g_mon_rk_qpc.load(std::memory_order_relaxed)) * g_sc_qpc_to_ms;
    s.mon_cm_ms           = static_cast<double>(g_mon_cm_qpc.load(std::memory_order_relaxed)) * g_sc_qpc_to_ms;
    s.mon_rivals_ms       = static_cast<double>(g_mon_rivals_qpc.load(std::memory_order_relaxed)) * g_sc_qpc_to_ms;
    s.mon_prog_ms         = static_cast<double>(g_mon_prog_qpc.load(std::memory_order_relaxed)) * g_sc_qpc_to_ms;
    s.mon_opin_ms         = static_cast<double>(g_mon_opin_qpc.load(std::memory_order_relaxed)) * g_sc_qpc_to_ms;
    s.mon_claim_ms        = static_cast<double>(g_mon_claim_qpc.load(std::memory_order_relaxed)) * g_sc_qpc_to_ms;
    s.mon_3c52_ms         = static_cast<double>(g_mon_3c52_qpc.load(std::memory_order_relaxed)) * g_sc_qpc_to_ms;
    s.mon_3c58_ms         = static_cast<double>(g_mon_3c58_qpc.load(std::memory_order_relaxed)) * g_sc_qpc_to_ms;
    for (int i = 0; i < 36; ++i) s.pcm_slot_cyc[i] = g_pcm_slot_cyc[i].load(std::memory_order_relaxed);
    s.updest_calls = g_updest_calls.load(std::memory_order_relaxed);
    s.updest_ms    = static_cast<double>(g_updest_qpc.load(std::memory_order_relaxed)) * g_sc_qpc_to_ms;
    s.aifm_calls   = g_aifm_calls.load(std::memory_order_relaxed);
    s.aifm_ms      = static_cast<double>(g_aifm_qpc.load(std::memory_order_relaxed)) * g_sc_qpc_to_ms;
    s.loyeq_calls      = g_loyeq_calls.load(std::memory_order_relaxed);
    s.loyeq_hits       = g_loyeq_hits.load(std::memory_order_relaxed);
    s.loyeq_mismatches = g_loyeq_mismatches.load(std::memory_order_relaxed);
    s.mon_postloop_calls         = g_mon_postloop_calls.load(std::memory_order_relaxed);
    s.mon_postloop_mismatches    = g_mon_postloop_mismatches.load(std::memory_order_relaxed);
    s.prov_totdev_calls          = g_prov_totdev_calls.load(std::memory_order_relaxed);
    s.prov_totdev_hits           = g_prov_totdev_hits.load(std::memory_order_relaxed);
    s.prov_totdev_mismatches     = g_prov_totdev_mismatches.load(std::memory_order_relaxed);
    s.prov_unrest_calls          = g_prov_unrest_calls.load(std::memory_order_relaxed);
    s.prov_unrest_hits           = g_prov_unrest_hits.load(std::memory_order_relaxed);
    s.prov_unrest_mismatches     = g_prov_unrest_mismatches.load(std::memory_order_relaxed);
    s.daily_tbb1_calls           = g_daily_tbb1_calls.load(std::memory_order_relaxed);
    s.daily_tbb1_mismatches      = g_daily_tbb1_mismatches.load(std::memory_order_relaxed);
    s.daily_prov_tbb2_calls      = g_daily_prov2_calls.load(std::memory_order_relaxed);
    s.daily_prov_tbb2_inland     = g_daily_prov2_inland.load(std::memory_order_relaxed);
    s.daily_prov_tbb2_mismatches = g_daily_prov2_mismatches.load(std::memory_order_relaxed);
    s.prov_tp_calls              = g_prov_tp_calls.load(std::memory_order_relaxed);
    s.prov_tp_hits               = g_prov_tp_hits.load(std::memory_order_relaxed);
    s.prov_tp_mismatches         = g_prov_tp_mismatches.load(std::memory_order_relaxed);
    return s;
}

bool IsInMonCtrySer() { return tl_in_mon_cser > 0; }
bool IsInAiForeignMinister() { return tl_in_ai_fm > 0; }
void RecordMonCtryRkQpc(int64_t dt_qpc) { g_mon_rk_qpc.fetch_add(dt_qpc, std::memory_order_relaxed); }
void RecordMonCtryCmQpc(int64_t dt_qpc) { g_mon_cm_qpc.fetch_add(dt_qpc, std::memory_order_relaxed); }
void RecordMonCtryProgQpc(int64_t dt_qpc) { g_mon_prog_qpc.fetch_add(dt_qpc, std::memory_order_relaxed); }
void RecordUpdEstatesQpc(int64_t dt_qpc, bool sampled) {
    SC_HOT_INC(g_updest_calls);
    if (sampled) g_updest_qpc.fetch_add(dt_qpc << 4, std::memory_order_relaxed);
}

} // namespace eu4_simcache
