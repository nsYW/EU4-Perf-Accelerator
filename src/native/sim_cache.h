#pragma once
#include <cstdint>

namespace eu4_simcache {

struct SimCacheConfig {
    bool enabled             = true;
    bool rel_strength_cache  = true;
    bool prov_dev_dbsp_cache = true;
    bool mil_access_cache    = true; // Wait-free HasMilitaryAccess (0x368560) cache
    bool fort_level_cache    = true; // Lock-free GetMaxGarrison/FortLevel (0xA0E860) cache
    bool winter_cache        = true; // Pure (CClimate*, CDate) winter interval cache (0xA5AB80)
    bool prov_prune_cache    = true; // O(1) min-expiry skip for CProvince::PruneExpiredModifiers (0x9F6FD0)
    bool trade_route_clear   = true; // 8x-unrolled prefetched branchless scan for UpdateTradeRouteClear (0x2EE070)
    bool border_dist_fast    = true; // Zero-alloc hoisted-IsOverseas integer-d2 UpdateBorderDist (0x2D0B30)
    bool rebel_fac_hoist     = true; // Exact early-out hoist for Month_RebelFac (0xA255D0)
    bool trade_power_cache   = true; // Fingerprint epoch cache for CProvince::UpdateTradePower (0xA21650)
    bool v4_daily_monthly    = true; // Gate MonSub_PostLoopN2, DailyTbb1, DailyProvTbb2
    bool verify_mode         = false; // Shadow-verify cache hits against native EU4 functions
    bool log_bench           = false; // Only install dev-probe QPC/RDTSC hooks when enabled
    char log_path[512]       = {};
};

struct SimCacheStats {
    uint64_t rel_calls       = 0;
    uint64_t rel_hits        = 0;
    uint64_t rel_mismatches  = 0;
    uint64_t dev_calls       = 0;
    uint64_t dev_hits        = 0;
    uint64_t dev_mismatches  = 0;
    uint64_t mil_calls       = 0;
    uint64_t mil_hits        = 0;
    uint64_t mil_mismatches  = 0;
    uint64_t fort_calls      = 0;
    uint64_t fort_hits       = 0;
    uint64_t fort_mismatches = 0;
    uint64_t winter_calls    = 0;
    uint64_t winter_hits     = 0;
    uint64_t prune_calls     = 0;
    uint64_t prune_hits      = 0;
    uint64_t trdclr_calls    = 0;
    uint64_t trdclr_hits     = 0;
    uint64_t bdist_calls     = 0;
    uint64_t bdist_fast      = 0;
    uint64_t bdist_mismatches = 0;
    uint64_t rebel_calls     = 0;
    uint64_t rebel_hits      = 0;
    uint64_t rel_miss_navy   = 0;
    uint64_t rel_miss_allies = 0;
    uint64_t rel_miss_war    = 0;
    uint64_t rel_miss_other  = 0;
    uint64_t mon_cser_calls  = 0;
    double   mon_cser_ms     = 0.0;
    uint64_t mon_cser_dead_calls = 0;
    double   mon_cser_dead_ms    = 0.0;
    uint64_t prov_cm_calls   = 0;
    double   prov_cm_ms      = 0.0;
    double   prov_cm_rst_ms  = 0.0;
    double   prov_cm_c36_ms  = 0.0;
    uint64_t csm_fast        = 0;
    uint64_t csm_fbk         = 0;
    uint64_t csm_m_dflat     = 0;
    uint64_t csm_m_vec       = 0;
    uint64_t csm_m_c8        = 0;
    uint64_t csm_m_cap       = 0;
    uint64_t csm_m_str       = 0;
    double   mon_rk_ms       = 0.0;
    double   mon_cm_ms       = 0.0;
    double   mon_rivals_ms   = 0.0;
    double   mon_prog_ms     = 0.0;
    double   mon_opin_ms     = 0.0;
    double   mon_claim_ms    = 0.0;
    double   mon_3c52_ms     = 0.0;
    double   mon_3c58_ms     = 0.0;
    uint64_t pcm_slot_cyc[36]{};
    uint64_t updest_calls    = 0;
    double   updest_ms       = 0.0;
    uint64_t aifm_calls      = 0;
    double   aifm_ms         = 0.0;
    uint64_t loyeq_calls     = 0;
    uint64_t loyeq_hits      = 0;
    uint64_t loyeq_mismatches = 0;
    uint64_t mon_postloop_calls      = 0;
    uint64_t mon_postloop_mismatches = 0;
    uint64_t prov_totdev_calls       = 0;
    uint64_t prov_totdev_hits        = 0;
    uint64_t prov_totdev_mismatches  = 0;
    uint64_t prov_unrest_calls       = 0;
    uint64_t prov_unrest_hits        = 0;
    uint64_t prov_unrest_mismatches  = 0;
    uint64_t daily_tbb1_calls        = 0;
    uint64_t daily_tbb1_mismatches   = 0;
    uint64_t daily_prov_tbb2_calls      = 0;
    uint64_t daily_prov_tbb2_inland     = 0;
    uint64_t daily_prov_tbb2_mismatches = 0;
    uint64_t prov_tp_calls              = 0;
    uint64_t prov_tp_hits               = 0;
    uint64_t prov_tp_mismatches         = 0;
};

void PushSuppressProvCalcMod();
void PopSuppressProvCalcMod();

bool IsInMonCtrySer();
bool IsInAiForeignMinister();
uint64_t GetAiFmEpoch();
uint64_t GetSessionEpoch();
uint32_t GetGlobalEpoch();
uint32_t GetCountryModGlobalBump();
void BumpDiploMemoEpoch();
void NotifySessionReset();
void RegisterSessionResetCallback(void (*cb)());
void RecordMonCtryRkQpc(int64_t dt_qpc);
void RecordMonCtryCmQpc(int64_t dt_qpc);
void RecordMonCtryProgQpc(int64_t dt_qpc);
void RecordUpdEstatesQpc(int64_t dt_qpc, bool sampled);

// O(1) atomic epoch invalidation called from DailyUpdate / DailySub / MonthlySub / ChangeTags / ProvReset.
void InvalidateSimCachesGlobal();
// Fine-grained per-country modifier invalidation called from CCountry::CalcModifiers (0x327DC0).
void InvalidateCountryModCache(const void* country);
void InvalidateProvDevCache(int32_t pid);

// Odd/even wait-free military-access epoch guards for hooks hosted in other modules (e.g. RefreshKnowledge).
void BeginMilAccessMutation();
void EndMilAccessMutation();

// Pure offline-testable epoch hash cache helpers
uint64_t PackRelStrengthKey(int16_t cid_a, int16_t cid_b, uint8_t valid_b, uint16_t flags9);
uint64_t PackMilAccessKey(int16_t taker_idx, int16_t giver_idx, uint8_t chk_cond, uint8_t chk_alt, uint8_t giver_valid);

bool InitSimCache(uintptr_t eu4_base, const SimCacheConfig& cfg);
void ShutdownSimCache(bool process_terminating = false);
SimCacheStats GetSimCacheStats();

} // namespace eu4_simcache
