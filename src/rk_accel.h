#pragma once
#include <cstdint>

namespace eu4_rk {

struct RkConfig {
    bool fast_refresh_knowledge = true; // v10.0 A1 + v11.0 Outer Fast-Skip: RefreshKnowledge O(N*P) -> O(P_own)
    bool fast_truce_check       = true; // v10.0 A2: CRelation::UpdateTruce 40B leaf no-op fast-path
    bool fast_rel_noop          = true; // v11.0 N2: A758C0 + A6BCF0 + 35A470 pure leaf fast-paths (124M+ calls!)
    bool fast_ai_prov_val       = true; // v11.0 N1: CAIStrategy::CalcProvinceValue (0x187AD0) land+disc prefilter + O(1) harm
    bool verify_rk              = false;// Dual-track shadow verifier (proves 0 mismatches!)
    char log_path[512]          = {};
};

struct RkStats {
    bool     rk_active;
    bool     rk_outer_active;
    bool     truce_active;
    bool     rel_noop_active;
    bool     ai_pv_active;
    bool     verify_mode;
    uint64_t rk_calls;
    uint64_t rk_fast_prepared;
    uint64_t rk_outer_prepared;
    uint64_t rk_fallbacks;
    uint64_t relig_rebuilds;
    uint64_t verified_pairs;
    uint64_t verify_mismatches;
    uint32_t static_provs;
    uint32_t static_valid_land;
    uint32_t static_rev_edges;
    uint32_t static_col_provs;
    double   rk_total_ms;
    double   rk_prep_ms;
    // v11.0 AI CalcProvinceValue stats
    uint64_t pv_calls;
    uint64_t pv_early_ctry_skips;
    uint64_t pv_total_provs;
    uint64_t pv_after_static;
    uint64_t pv_after_disc;
    uint64_t pv_nonzero;
    uint64_t pv_harm_calls;
    uint64_t pv_verified;
    uint64_t pv_mismatches;
    double   pv_total_ms;
};

bool InitRkAccel(uintptr_t eu4_base, const RkConfig& cfg);
void ShutdownRkAccel();

// Mark religion-group ownership index dirty (called from DailySub / MonthlySub / ProvReset)
void MarkWorldReligDirty();

// Reset static map topology on campaign reload / ProvReset
void InvalidateStaticMap();

RkStats GetRkStats();

} // namespace eu4_rk
