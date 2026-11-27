#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include "rk_accel.h"
#include "eu4_rvas.h"
#include "hook_util.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <vector>

namespace eu4_rk {

namespace {

constexpr uint32_t kMaxCids = 8192;
constexpr uint32_t kMaxReligGroups = 64;
constexpr uint32_t kMaxHarmReligs = 256;

RkConfig g_cfg{};
uintptr_t g_eu4_base = 0;
bool g_rk_installed = false;
bool g_rk_outer_installed = false;
bool g_truce_installed = false;
bool g_rel_noop_installed = false;
bool g_ai_pv_installed = false;
bool g_harm_stub_installed = false;

using FnRefreshKnowledge = void(__fastcall*)(void* ctry, void* a2, uint64_t a3, uint64_t a4);
using FnGetTopOverlord   = uint64_t*(__fastcall*)(void* ctry, uint64_t* out_tag, uint8_t flag);
using FnSameContOrDist   = bool(__fastcall*)(void* prov, void* cap_prov, uint8_t flag);
using FnGetTordesillas   = void*(__fastcall*)(void* relig_opt);
using FnBoolPtr1         = bool(__fastcall*)(void* obj);
using FnPtr1             = void*(__fastcall*)(void* obj);
using FnCheckDlc         = bool(__fastcall*)(const uint8_t* dlc_byte);
using FnAiCalcProvVal    = void(__fastcall*)(void* ai);
using FnAiCalcOne        = int32_t(__fastcall*)(void* ai, void* prov);
using FnAiCommit         = void(__fastcall*)(void* ai, int32_t idx, int32_t val);

struct PvPair {
    int32_t idx;
    int32_t val;
};
struct PvVec {
    void** beg;
    void** end;
    void** cap;
};
struct PvFunctor {
    void*     ai;
    int32_t** p_counter;
    PvPair**  p_out;
};
using FnAiParFor = void(__fastcall*)(PvVec* vec, PvFunctor* functor);

FnRefreshKnowledge g_orig_rk = nullptr;
FnGetTopOverlord   g_fn_top_overlord = nullptr;
FnSameContOrDist   g_fn_same_cont_dist = nullptr;
FnGetTordesillas   g_fn_get_tordesillas = nullptr;
FnBoolPtr1         g_fn_rk_2c6370 = nullptr;
FnAiCalcProvVal    g_orig_ai_pv = nullptr;
FnAiCalcOne        g_fn_ai_calc_one = nullptr;
FnAiParFor         g_fn_ai_par_for = nullptr;
FnAiCommit         g_fn_ai_commit = nullptr;
FnPtr1             g_fn_get_gov = nullptr;
FnPtr1             g_fn_harm_7b30d0 = nullptr;
FnBoolPtr1         g_fn_ctry_40a790 = nullptr;
FnBoolPtr1         g_fn_ai_099e40 = nullptr;
FnCheckDlc         g_fn_check_dlc = nullptr;

// Telemetry
uint64_t g_rk_calls = 0;
uint64_t g_rk_fast_prepared = 0;
uint64_t g_rk_outer_prepared = 0;
uint64_t g_rk_fallbacks = 0;
uint64_t g_relig_rebuilds = 0;
uint64_t g_verified_pairs = 0;
uint64_t g_verify_mismatches = 0;
uint32_t g_mismatch_logged = 0;
int64_t  g_rk_total_qpc = 0;
int64_t  g_rk_prep_qpc = 0;
double   g_rk_qpc_to_ms = 0.0;

// AI CalcProvinceValue (v11.0 N1) telemetry
uint64_t g_pv_calls = 0;
uint64_t g_pv_early_ctry_skips = 0;
uint64_t g_pv_total_provs = 0;
uint64_t g_pv_after_static = 0;
uint64_t g_pv_after_disc = 0;
uint64_t g_pv_nonzero = 0;
uint64_t g_pv_harm_calls = 0;
uint64_t g_pv_verified = 0;
uint64_t g_pv_mismatches = 0;
uint32_t g_pv_mismatch_logged = 0;
int64_t  g_pv_total_qpc = 0;
int32_t  g_pv_depth = 0;

// Shared state read directly by hand-assembled near stubs at 0x94152D & 0x941DC7!
alignas(64) uint8_t g_rk_bits[kMaxCids]{};
alignas(8) uint8_t* volatile g_rk_bits_ptr = nullptr;
alignas(4) uint32_t volatile g_rk_active_tid = 0;
alignas(1) uint8_t  volatile g_rk_outer_ok = 0;
alignas(8) uintptr_t volatile g_rk_expected_mpdata = 0;
alignas(4) int32_t  volatile g_rk_start_date = 0;
alignas(4) int32_t  volatile g_rk_cur_date = 0;
int32_t g_rk_depth = 0;

// Shared read-only harmonize religion count table (used by 0x188C3B stub during 0x187AD0!)
alignas(1) uint8_t   volatile g_harm_active = 0;
alignas(4) uint32_t  volatile g_harm_n = 0;
alignas(64) uintptr_t g_harm_religs[kMaxHarmReligs]{};
alignas(64) int32_t   g_harm_cnts[kMaxHarmReligs]{}; // stored as count * 1000!

// Cached world-wide religion counts for prov[1..pv_cnt-1] (invalidated on owner/religion change)
bool      g_harm_world_valid = false;
uint32_t  g_harm_world_n = 0;
uintptr_t g_harm_world_religs[kMaxHarmReligs]{};
int32_t   g_harm_world_cnts[kMaxHarmReligs]{};

// Per-call top-overlord memoization (epoch-tagged so zero memset needed!)
uint32_t g_ov_epoch = 1;
uint32_t g_ov_seen_epoch[kMaxCids]{};
int16_t  g_ov_top_cid[kMaxCids]{};

// Compact world religion-group bitmask index (rebuilt only when a province changes owner/religion or daily)
std::atomic<bool> g_relig_dirty{true};
uint64_t g_ctry_relig_mask[kMaxCids]{};
int32_t  g_ctry_owned_cnt[kMaxCids]{};
uintptr_t g_relig_groups[kMaxReligGroups]{};
uint32_t  g_num_relig_groups = 0;
bool      g_relig_overflow = false;
int32_t   g_last_max_cid = 0;

// Static map topology (immutable within a campaign — rebuilt if prov_base or prov_cnt changes!)
bool      g_static_built = false;
uintptr_t g_static_prov_base = 0;
int32_t   g_static_all_prov_cnt = 0;
uintptr_t g_static_pv_beg = 0;
int32_t   g_static_pv_cnt = 0;
int32_t   g_max_pid = 0;
std::vector<uint32_t> g_rev_adj_off;
std::vector<int32_t>  g_rev_adj_dst;

// Valid land provinces for CAIStrategy::CalcProvinceValue (static continent!=0 && (map_data->flags & 8)!=0)
std::vector<int32_t> g_valid_land_idx;
std::vector<void*>   g_valid_land_prov;
std::vector<int32_t> g_pv_filt_idx;
std::vector<void*>   g_pv_filt_prov;
std::vector<PvPair>  g_pv_out_buf;

struct ColonialRegionBucket {
    int32_t cr_idx = -1;
    std::vector<int32_t> pids;
};
std::vector<ColonialRegionBucket> g_col_buckets;
uint32_t g_total_col_provs = 0;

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

uint64_t GetReligGroupBit(uintptr_t rg_ptr) {
    if (!rg_ptr) return 0;
    for (uint32_t i = 0; i < g_num_relig_groups; ++i) {
        if (g_relig_groups[i] == rg_ptr) return 1ULL << i;
    }
    if (g_num_relig_groups < kMaxReligGroups) {
        uint32_t idx = g_num_relig_groups++;
        g_relig_groups[idx] = rg_ptr;
        return 1ULL << idx;
    }
    g_relig_overflow = true;
    return 0;
}

bool EnsureStaticMap(uintptr_t gs) {
    uintptr_t prov_base = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
    uintptr_t all_provs_ptr = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_AllProvs);
    int32_t   all_prov_cnt  = *reinterpret_cast<const int32_t*>(gs + eu4::OFF_GameState_AllProvCnt);
    uintptr_t pv_beg = *reinterpret_cast<const uintptr_t*>(gs + 0x1C90);
    uintptr_t pv_end = *reinterpret_cast<const uintptr_t*>(gs + 0x1C98);
    int32_t   pv_cnt = (pv_beg && pv_end >= pv_beg) ? static_cast<int32_t>((pv_end - pv_beg) / 8ULL) : 0;
    if (!prov_base || !all_provs_ptr || all_prov_cnt <= 0 || all_prov_cnt > 32768 || pv_cnt <= 0 || pv_cnt > 32768) {
        return false;
    }

    if (g_static_built &&
        g_static_prov_base == prov_base &&
        g_static_all_prov_cnt == all_prov_cnt &&
        g_static_pv_beg == pv_beg &&
        g_static_pv_cnt == pv_cnt) {
        return true;
    }

    auto* all_provs = reinterpret_cast<const uintptr_t*>(all_provs_ptr);
    int32_t max_pid = 0;
    for (int32_t i = 0; i < all_prov_cnt; ++i) {
        uintptr_t p = all_provs[i];
        if (!p) continue;
        int32_t pid = *reinterpret_cast<const int32_t*>(p + 0x20);
        if (pid > max_pid && pid < 65536) max_pid = pid;
    }
    if (max_pid <= 0) return false;
    g_max_pid = max_pid + 1;

    // Pass 1: count incoming reverse edges for each nb_pid & collect colonial provinces
    std::vector<uint32_t> deg(static_cast<size_t>(g_max_pid), 0);
    g_col_buckets.clear();
    g_total_col_provs = 0;

    for (int32_t i = 0; i < all_prov_cnt; ++i) {
        uintptr_t p = all_provs[i];
        if (!p) continue;
        int32_t pid = *reinterpret_cast<const int32_t*>(p + 0x20);
        if (pid <= 0 || pid >= g_max_pid) continue;

        uintptr_t map_data = *reinterpret_cast<const uintptr_t*>(p + 0x28);
        if (map_data) {
            uintptr_t beg = *reinterpret_cast<const uintptr_t*>(map_data + 0x168);
            uintptr_t end = *reinterpret_cast<const uintptr_t*>(map_data + 0x170);
            if (beg && end > beg) {
                size_t cnt = (end - beg) / 36ULL;
                for (size_t k = 0; k < cnt; ++k) {
                    uintptr_t rec = beg + k * 36ULL;
                    if (*reinterpret_cast<const int32_t*>(rec + 0x1C) == 3) continue; // exact 0xA1D3B1 skip
                    int32_t nb_pid = *reinterpret_cast<const int32_t*>(rec + 0x00);
                    if (nb_pid > 0 && nb_pid < g_max_pid) {
                        ++deg[static_cast<size_t>(nb_pid)];
                    }
                }
            }
        }

        uintptr_t cr = *reinterpret_cast<const uintptr_t*>(p + 0x8A0);
        if (cr) {
            uintptr_t cr_info = *reinterpret_cast<const uintptr_t*>(cr + 0x10);
            if (cr_info) {
                int32_t cr_idx = *reinterpret_cast<const int32_t*>(cr_info + 0x10);
                if (cr_idx >= 0 && cr_idx < 4096) {
                    ColonialRegionBucket* b = nullptr;
                    for (auto& existing : g_col_buckets) {
                        if (existing.cr_idx == cr_idx) { b = &existing; break; }
                    }
                    if (!b) {
                        g_col_buckets.push_back({cr_idx, {}});
                        b = &g_col_buckets.back();
                    }
                    b->pids.push_back(pid);
                    ++g_total_col_provs;
                }
            }
        }
    }

    g_rev_adj_off.assign(static_cast<size_t>(g_max_pid) + 1, 0);
    for (int32_t id = 0; id < g_max_pid; ++id) {
        g_rev_adj_off[static_cast<size_t>(id) + 1] = g_rev_adj_off[static_cast<size_t>(id)] + deg[static_cast<size_t>(id)];
    }
    g_rev_adj_dst.assign(g_rev_adj_off[static_cast<size_t>(g_max_pid)], 0);
    std::vector<uint32_t> cur = g_rev_adj_off;

    // Pass 2: populate reverse adjacency list (nb_pid -> prov_pid)
    for (int32_t i = 0; i < all_prov_cnt; ++i) {
        uintptr_t p = all_provs[i];
        if (!p) continue;
        int32_t pid = *reinterpret_cast<const int32_t*>(p + 0x20);
        if (pid <= 0 || pid >= g_max_pid) continue;
        uintptr_t map_data = *reinterpret_cast<const uintptr_t*>(p + 0x28);
        if (!map_data) continue;
        uintptr_t beg = *reinterpret_cast<const uintptr_t*>(map_data + 0x168);
        uintptr_t end = *reinterpret_cast<const uintptr_t*>(map_data + 0x170);
        if (!beg || end <= beg) continue;
        size_t cnt = (end - beg) / 36ULL;
        for (size_t k = 0; k < cnt; ++k) {
            uintptr_t rec = beg + k * 36ULL;
            if (*reinterpret_cast<const int32_t*>(rec + 0x1C) == 3) continue;
            int32_t nb_pid = *reinterpret_cast<const int32_t*>(rec + 0x00);
            if (nb_pid > 0 && nb_pid < g_max_pid) {
                g_rev_adj_dst[cur[static_cast<size_t>(nb_pid)]++] = pid;
            }
        }
    }

    for (int32_t id = 0; id < g_max_pid; ++id) {
        uint32_t b = g_rev_adj_off[static_cast<size_t>(id)];
        uint32_t e = g_rev_adj_off[static_cast<size_t>(id) + 1];
        if (e - b > 1) {
            std::sort(g_rev_adj_dst.begin() + b, g_rev_adj_dst.begin() + e);
        }
    }

    // Pass 3: Build static valid land province table for CAIStrategy::CalcProvinceValue (0x187AD0)
    // Exact static 0x187C2B (continent != 0); note map_data->flags[+0x228] & 0x08 can flip when colonized so checked LIVE!
    g_valid_land_idx.clear();
    g_valid_land_prov.clear();
    g_valid_land_idx.reserve(static_cast<size_t>(pv_cnt));
    g_valid_land_prov.reserve(static_cast<size_t>(pv_cnt));
    auto* pv_arr = reinterpret_cast<const uintptr_t*>(pv_beg);
    for (int32_t i = 0; i < pv_cnt; ++i) {
        uintptr_t p = pv_arr[i];
        if (!p) continue;
        if (*reinterpret_cast<const uintptr_t*>(p + 0x338) == 0) continue; // sea/lake (immutable static geography)
        g_valid_land_idx.push_back(i);
        g_valid_land_prov.push_back(reinterpret_cast<void*>(p));
    }
    g_pv_filt_idx.reserve(g_valid_land_idx.size());
    g_pv_filt_prov.reserve(g_valid_land_prov.size());
    g_pv_out_buf.resize(g_valid_land_idx.size() + 16);

    g_static_prov_base = prov_base;
    g_static_all_prov_cnt = all_prov_cnt;
    g_static_pv_beg = pv_beg;
    g_static_pv_cnt = pv_cnt;
    g_harm_world_valid = false;
    g_static_built = true;

    char buf[240];
    sprintf_s(buf, "[NativeAlgo v11.0] Static map built: %d provs (%zu valid land, max_pid=%d), %zu rev-edges, %u colonial provs",
              pv_cnt, g_valid_land_idx.size(), g_max_pid - 1, g_rev_adj_dst.size(), g_total_col_provs);
    AppendLog(buf);
    return true;
}

bool EnsureReligIndex(uintptr_t gs, uintptr_t ctry_arr, int32_t ctry_cnt) {
    if (!g_relig_dirty.load(std::memory_order_acquire) && ctry_cnt <= g_last_max_cid) {
        return !g_relig_overflow;
    }

    uintptr_t prov_base = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
    uintptr_t active_ptr = *reinterpret_cast<const uintptr_t*>(gs + 0x1D08);
    int32_t   active_cnt = *reinterpret_cast<const int32_t*>(gs + 0x1D14);
    if (!prov_base || !active_ptr || active_cnt < 0 || ctry_cnt <= 0 || ctry_cnt > static_cast<int32_t>(kMaxCids)) {
        return false;
    }

    memset(g_ctry_relig_mask, 0, static_cast<size_t>(ctry_cnt) * sizeof(uint64_t));
    memset(g_ctry_owned_cnt, 0, static_cast<size_t>(ctry_cnt) * sizeof(int32_t));
    g_relig_overflow = false;
    g_harm_world_valid = false;

    auto* active = reinterpret_cast<const uintptr_t*>(active_ptr);
    for (int32_t i = 0; i < active_cnt; ++i) {
        uintptr_t c = active[i];
        if (!c) continue;
        uint64_t tag = *reinterpret_cast<const uint64_t*>(c + 0x20);
        int16_t cid = static_cast<int16_t>(tag >> 32);
        if (cid < 0 || cid >= ctry_cnt) continue;
        auto* pids = *reinterpret_cast<const int32_t* const*>(c + 0x1338);
        int32_t n = *reinterpret_cast<const int32_t*>(c + 0x1344);
        if (!pids || n <= 0) continue;

        uint64_t mask = 0;
        for (int32_t k = 0; k < n; ++k) {
            int32_t pid = pids[k];
            if (pid <= 0 || pid >= g_max_pid) continue;
            uintptr_t prov = prov_base + static_cast<size_t>(pid) * eu4::OFF_Province_Stride;
            uintptr_t relig = *reinterpret_cast<const uintptr_t*>(prov + 0x440);
            if (!relig) continue;
            uintptr_t rg = *reinterpret_cast<const uintptr_t*>(relig + 0x88);
            mask |= GetReligGroupBit(rg);
        }
        g_ctry_relig_mask[cid] = mask;
        g_ctry_owned_cnt[cid]  = n;
    }
    (void)ctry_arr;

    g_last_max_cid = ctry_cnt;
    g_relig_dirty.store(false, std::memory_order_release);
    ++g_relig_rebuilds;
    return !g_relig_overflow;
}

// Exact 1:1 port of 0xA1D3F5..0xA1D45C in BordersCountryOrSubject (0xA1D330)
inline bool SubjectTypeHasFlag121(uintptr_t subj) {
    uint64_t ov_tag = *reinterpret_cast<const uint64_t*>(subj + 0x18F0);
    int32_t ov_cid = static_cast<int16_t>(ov_tag >> 32);
    uintptr_t rel_arr = *reinterpret_cast<const uintptr_t*>(subj + 0x1510);
    if (!rel_arr || ov_cid < 0) return false;
    uintptr_t rel = rel_arr + static_cast<size_t>(ov_cid) * 72ULL;
    uintptr_t m_pData = *reinterpret_cast<const uintptr_t*>(rel + 0x00);
    uint64_t rel_tag = *reinterpret_cast<const uint64_t*>(rel + 0x10);
    int32_t rel_cid = static_cast<int16_t>(rel_tag >> 32);
    if (!m_pData) return false;
    uintptr_t arr = *reinterpret_cast<const uintptr_t*>(m_pData + 0x128);
    int32_t cnt = *reinterpret_cast<const int32_t*>(m_pData + 0x134);
    for (int32_t i = 0; i < cnt; ++i) {
        uintptr_t entry = arr + static_cast<size_t>(i) * 16ULL;
        if (*reinterpret_cast<const int32_t*>(entry) == rel_cid) {
            uintptr_t subj_obj = *reinterpret_cast<const uintptr_t*>(entry + 0x08);
            if (!subj_obj) return false;
            uintptr_t subj_type = *reinterpret_cast<const uintptr_t*>(subj_obj + 0x40);
            return subj_type && (*reinterpret_cast<const uint8_t*>(subj_type + 0x121) != 0);
        }
    }
    return false;
}

inline int16_t GetTopOverlordCidMemo(uintptr_t other, int16_t ocid) {
    if (g_ov_seen_epoch[ocid] == g_ov_epoch) {
        return g_ov_top_cid[ocid];
    }
    uint64_t out_tag = 0;
    g_fn_top_overlord(reinterpret_cast<void*>(other), &out_tag, 1);
    int16_t tcid = static_cast<int16_t>(out_tag >> 32);
    g_ov_seen_epoch[ocid] = g_ov_epoch;
    g_ov_top_cid[ocid] = tcid;
    return tcid;
}

inline void TryMarkBit6ForProv(uintptr_t prov, int16_t this_cid, void* this_cap,
                               const uintptr_t* countries, int32_t ctry_cnt) {
    uint64_t owner_tag = *reinterpret_cast<const uint64_t*>(prov + 0x468);
    int16_t ocid = static_cast<int16_t>(owner_tag >> 32);
    if (ocid <= 0 || ocid >= ctry_cnt || ocid == this_cid) return;
    if ((g_rk_bits[ocid] & 0x40) != 0) return;

    uintptr_t other = countries[ocid];
    if (!other) return;
    if (*reinterpret_cast<const int32_t*>(other + 0x1344) <= 0) return; // owned_cnt == 0 => all bits 0

    if (GetTopOverlordCidMemo(other, ocid) == this_cid) return;

    uint64_t other_tag = *reinterpret_cast<const uint64_t*>(other + 0x20);
    uint8_t other_type = static_cast<uint8_t>((other_tag >> 48) & 0xFF);
    if (other_type != 1) {
        void* other_cap = *reinterpret_cast<void* const*>(other + 0x14B0);
        if (!other_cap || !g_fn_same_cont_dist(reinterpret_cast<void*>(prov), other_cap, 1)) {
            return;
        }
    }
    if (!this_cap || !g_fn_same_cont_dist(reinterpret_cast<void*>(prov), this_cap, 1)) {
        return;
    }

    g_rk_bits[ocid] |= 0x40;
}

inline void MarkDipArrayBit7(uintptr_t arr_ptr, int32_t cnt, int32_t ctry_cnt) {
    if (!arr_ptr || cnt <= 0 || cnt > 4096) return;
    for (int32_t i = 0; i < cnt; ++i) {
        int32_t cid = *reinterpret_cast<const int32_t*>(arr_ptr + static_cast<size_t>(i) * 16ULL);
        if (cid >= 0 && cid < ctry_cnt) {
            g_rk_bits[cid] |= 0x80;
        }
    }
}

bool PrepareRkBits(uintptr_t self_c) {
    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    uintptr_t cmgr = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
    if (!gs || !cmgr) return false;
    if (*reinterpret_cast<const uint8_t*>(gs + 0x7485) != 0) return false; // history/loading

    uintptr_t ctry_arr_ptr = *reinterpret_cast<const uintptr_t*>(cmgr + eu4::OFF_CountryMgr_Array);
    int32_t   ctry_cnt     = *reinterpret_cast<const int32_t*>(cmgr + eu4::OFF_CountryMgr_Array + 0x0C);
    if (!ctry_arr_ptr || ctry_cnt <= 0 || ctry_cnt > static_cast<int32_t>(kMaxCids)) return false;

    if (!EnsureStaticMap(gs)) return false;
    if (!EnsureReligIndex(gs, ctry_arr_ptr, ctry_cnt)) return false;

    uintptr_t prov_base = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
    uintptr_t active_ptr = *reinterpret_cast<const uintptr_t*>(gs + 0x1D08);
    int32_t   active_cnt = *reinterpret_cast<const int32_t*>(gs + 0x1D14);
    if (!prov_base || !active_ptr || active_cnt <= 0) return false;

    auto* countries = reinterpret_cast<const uintptr_t*>(ctry_arr_ptr);
    auto* active    = reinterpret_cast<const uintptr_t*>(active_ptr);

    uint64_t this_tag = *reinterpret_cast<const uint64_t*>(self_c + 0x20);
    int16_t  this_cid = static_cast<int16_t>(this_tag >> 32);
    if (this_cid < 0 || this_cid >= ctry_cnt) return false;

    uintptr_t this_relig = *reinterpret_cast<const uintptr_t*>(self_c + 0x1228);
    uintptr_t this_rg    = this_relig ? *reinterpret_cast<const uintptr_t*>(this_relig + 0x88) : 0;
    uint64_t  this_rg_bit = GetReligGroupBit(this_rg);
    if (g_relig_overflow) return false;

    // 1. Clear g_rk_bits[0..ctry_cnt) and populate Bit 4 (0x10) + collect qualifying direct subjects
    memset(g_rk_bits, 0, static_cast<size_t>(ctry_cnt));

    uintptr_t src_countries[256];
    uint32_t  src_cnt = 0;
    src_countries[src_cnt++] = self_c;

    for (int32_t i = 0; i < active_cnt; ++i) {
        uintptr_t c = active[i];
        if (!c) continue;
        uint64_t tag = *reinterpret_cast<const uint64_t*>(c + 0x20);
        int16_t cid = static_cast<int16_t>(tag >> 32);
        if (cid >= 0 && cid < ctry_cnt) {
            int32_t owned_n = *reinterpret_cast<const int32_t*>(c + 0x1344);
            if (owned_n != g_ctry_owned_cnt[cid] || (owned_n > 0 && g_ctry_relig_mask[cid] == 0)) {
                uint64_t mask = 0;
                auto* pids = *reinterpret_cast<const int32_t* const*>(c + 0x1338);
                if (pids && owned_n > 0) {
                    for (int32_t k = 0; k < owned_n; ++k) {
                        int32_t pid = pids[k];
                        if (pid <= 0 || pid >= g_max_pid) continue;
                        uintptr_t prov = prov_base + static_cast<size_t>(pid) * eu4::OFF_Province_Stride;
                        uintptr_t relig = *reinterpret_cast<const uintptr_t*>(prov + 0x440);
                        if (!relig) continue;
                        uintptr_t rg = *reinterpret_cast<const uintptr_t*>(relig + 0x88);
                        mask |= GetReligGroupBit(rg);
                    }
                }
                g_ctry_relig_mask[cid] = mask;
                g_ctry_owned_cnt[cid]  = owned_n;
                if (g_relig_overflow) return false;
            }
            if ((g_ctry_relig_mask[cid] & this_rg_bit) != 0) {
                g_rk_bits[cid] = 0x10;
            }
        }
        if (*reinterpret_cast<const uint8_t*>(c + 0x18F7) != 0) {
            uint64_t ov_tag = *reinterpret_cast<const uint64_t*>(c + 0x18F0);
            if (static_cast<int16_t>(ov_tag >> 32) == this_cid && SubjectTypeHasFlag121(c)) {
                if (src_cnt < 256) {
                    src_countries[src_cnt++] = c;
                } else {
                    return false;
                }
            }
        }
    }

    // 2. Bit 3 (0x08, LIVE): Walk self->m_CoreProvinces linked list at [self + 0x1378]
    for (uintptr_t node = *reinterpret_cast<const uintptr_t*>(self_c + 0x1378);
         node != 0;
         node = *reinterpret_cast<const uintptr_t*>(node + 0x10)) {
        int32_t pid = *reinterpret_cast<const int32_t*>(node);
        if (pid <= 0 || pid >= g_max_pid) continue;
        uintptr_t prov = prov_base + static_cast<size_t>(pid) * eu4::OFF_Province_Stride;
        uint64_t owner_tag = *reinterpret_cast<const uint64_t*>(prov + 0x468);
        int16_t ocid = static_cast<int16_t>(owner_tag >> 32);
        if (ocid <= 0 || ocid >= ctry_cnt || ocid == this_cid) continue;
        if ((g_rk_bits[ocid] & 0x08) != 0) continue;
        uintptr_t other = countries[ocid];
        if (!other || *reinterpret_cast<const int32_t*>(other + 0x1344) <= 0) continue;
        auto* cbeg = *reinterpret_cast<const uint64_t* const*>(prov + 0x490);
        auto* cend = *reinterpret_cast<const uint64_t* const*>(prov + 0x498);
        for (auto* p = cbeg; p < cend; ++p) {
            if (static_cast<int16_t>(*p >> 32) == this_cid) {
                g_rk_bits[ocid] |= 0x08;
                break;
            }
        }
    }

    // 3. Bit 2 (0x04, LIVE): Walk self->m_ClaimProvinces linked list at [self + 0x1390]
    for (uintptr_t node = *reinterpret_cast<const uintptr_t*>(self_c + 0x1390);
         node != 0;
         node = *reinterpret_cast<const uintptr_t*>(node + 0x10)) {
        int32_t pid = *reinterpret_cast<const int32_t*>(node);
        if (pid <= 0 || pid >= g_max_pid) continue;
        uintptr_t prov = prov_base + static_cast<size_t>(pid) * eu4::OFF_Province_Stride;
        uint64_t owner_tag = *reinterpret_cast<const uint64_t*>(prov + 0x468);
        int16_t ocid = static_cast<int16_t>(owner_tag >> 32);
        if (ocid <= 0 || ocid >= ctry_cnt || ocid == this_cid) continue;
        if ((g_rk_bits[ocid] & 0x04) != 0) continue;
        uintptr_t other = countries[ocid];
        if (!other || *reinterpret_cast<const int32_t*>(other + 0x1344) <= 0) continue;
        for (uintptr_t cl = *reinterpret_cast<const uintptr_t*>(prov + 0x4C0);
             cl != 0;
             cl = *reinterpret_cast<const uintptr_t*>(cl + 0x10)) {
            if (static_cast<int16_t>((*reinterpret_cast<const uint64_t*>(cl)) >> 32) == this_cid) {
                g_rk_bits[ocid] |= 0x04;
                break;
            }
        }
    }

    // 4. Bit 6 (0x40, LIVE): Reverse-adjacency border scan from {self} U qualifying_direct_subjects + Tordesillas
    if (++g_ov_epoch == 0) {
        memset(g_ov_seen_epoch, 0, sizeof(g_ov_seen_epoch));
        g_ov_epoch = 1;
    }
    void* this_cap = *reinterpret_cast<void* const*>(self_c + 0x14B0);

    for (uint32_t si = 0; si < src_cnt; ++si) {
        uintptr_t sc = src_countries[si];
        auto* pids = *reinterpret_cast<const int32_t* const*>(sc + 0x1338);
        int32_t n = *reinterpret_cast<const int32_t*>(sc + 0x1344);
        if (!pids || n <= 0) continue;

        for (int32_t k = 0; k < n; ++k) {
            int32_t nb_pid = pids[k];
            if (nb_pid <= 0 || nb_pid >= g_max_pid) continue;
            uint32_t rb = g_rev_adj_off[static_cast<size_t>(nb_pid)];
            uint32_t re = g_rev_adj_off[static_cast<size_t>(nb_pid) + 1];
            int32_t prev_p = -1;
            for (uint32_t ei = rb; ei < re; ++ei) {
                int32_t pid = g_rev_adj_dst[ei];
                if (pid == prev_p) continue;
                prev_p = pid;
                uintptr_t prov = prov_base + static_cast<size_t>(pid) * eu4::OFF_Province_Stride;
                TryMarkBit6ForProv(prov, this_cid, this_cap, countries, ctry_cnt);
            }
        }
    }

    // 4b. Tordesillas
    uintptr_t f30 = *reinterpret_cast<const uintptr_t*>(self_c + 0xF30);
    uintptr_t relig_opt = f30 ? *reinterpret_cast<const uintptr_t*>(f30 + 0x578) : 0;
    if (relig_opt && !g_col_buckets.empty()) {
        void* tord_obj = g_fn_get_tordesillas(reinterpret_cast<void*>(relig_opt));
        if (tord_obj) {
            auto* tord_arr = *reinterpret_cast<const uint64_t* const*>(reinterpret_cast<uintptr_t>(tord_obj) + 0x78);
            if (tord_arr) {
                for (const auto& bucket : g_col_buckets) {
                    if (static_cast<int16_t>(tord_arr[bucket.cr_idx] >> 32) == this_cid) {
                        for (int32_t pid : bucket.pids) {
                            uintptr_t prov = prov_base + static_cast<size_t>(pid) * eu4::OFF_Province_Stride;
                            TryMarkBit6ForProv(prov, this_cid, this_cap, countries, ctry_cnt);
                        }
                    }
                }
            }
        }
    }

    // 5. v11.0 Outer-Loop Fast-Skip Prep (Bit 7 = 0x80 marks any country in ANY of self's 12 diplomatic arrays!)
    g_rk_outer_ok = 0;
    if (g_rk_outer_installed && !g_cfg.verify_rk) {
        uintptr_t rel_arr = *reinterpret_cast<const uintptr_t*>(self_c + 0x1510);
        uintptr_t mpdata  = rel_arr ? *reinterpret_cast<const uintptr_t*>(rel_arr) : 0;
        uintptr_t obj1948 = *reinterpret_cast<const uintptr_t*>(self_c + 0x1948);
        bool f_2c6370 = g_fn_rk_2c6370(reinterpret_cast<void*>(self_c));
        bool f_1948 = true;
        if (obj1948) {
            auto* vtbl = *reinterpret_cast<void* const* const*>(obj1948);
            auto vfn40 = reinterpret_cast<FnBoolPtr1>(vtbl[0x40 / 8]);
            f_1948 = vfn40(reinterpret_cast<void*>(obj1948));
        }
        if (mpdata && !f_2c6370 && !f_1948) {
            MarkDipArrayBit7(*reinterpret_cast<const uintptr_t*>(self_c + 0x15C0), *reinterpret_cast<const int32_t*>(self_c + 0x15CC), ctry_cnt);
            MarkDipArrayBit7(*reinterpret_cast<const uintptr_t*>(self_c + 0x1608), *reinterpret_cast<const int32_t*>(self_c + 0x1614), ctry_cnt);
            MarkDipArrayBit7(*reinterpret_cast<const uintptr_t*>(self_c + 0x1590), *reinterpret_cast<const int32_t*>(self_c + 0x159C), ctry_cnt);
            MarkDipArrayBit7(*reinterpret_cast<const uintptr_t*>(self_c + 0x1578), *reinterpret_cast<const int32_t*>(self_c + 0x1584), ctry_cnt);
            MarkDipArrayBit7(*reinterpret_cast<const uintptr_t*>(self_c + 0x17A0), *reinterpret_cast<const int32_t*>(self_c + 0x17AC), ctry_cnt);
            MarkDipArrayBit7(*reinterpret_cast<const uintptr_t*>(self_c + 0x1668), *reinterpret_cast<const int32_t*>(self_c + 0x1674), ctry_cnt);
            MarkDipArrayBit7(*reinterpret_cast<const uintptr_t*>(self_c + 0x1560), *reinterpret_cast<const int32_t*>(self_c + 0x156C), ctry_cnt);
            MarkDipArrayBit7(*reinterpret_cast<const uintptr_t*>(self_c + 0x1728), *reinterpret_cast<const int32_t*>(self_c + 0x1734), ctry_cnt);
            MarkDipArrayBit7(*reinterpret_cast<const uintptr_t*>(self_c + 0x1740), *reinterpret_cast<const int32_t*>(self_c + 0x174C), ctry_cnt);
            MarkDipArrayBit7(*reinterpret_cast<const uintptr_t*>(mpdata + 0x1A0),  *reinterpret_cast<const int32_t*>(mpdata + 0x1AC),  ctry_cnt);
            MarkDipArrayBit7(*reinterpret_cast<const uintptr_t*>(mpdata + 0x1B8),  *reinterpret_cast<const int32_t*>(mpdata + 0x1C4),  ctry_cnt);
            MarkDipArrayBit7(*reinterpret_cast<const uintptr_t*>(mpdata + 0x128),  *reinterpret_cast<const int32_t*>(mpdata + 0x134),  ctry_cnt);
            g_rk_expected_mpdata = mpdata;
            g_rk_start_date = *reinterpret_cast<const int32_t*>(gs + 0x1DD4);
            g_rk_cur_date   = *reinterpret_cast<const int32_t*>(gs + 0x1DD0);
            g_rk_outer_ok = 1;
            ++g_rk_outer_prepared;
        }
    }

    return true;
}

void __fastcall DetourRefreshKnowledge(void* ctry, void* a2, uint64_t a3, uint64_t a4) {
    ++g_rk_calls;
    if (g_rk_depth > 0 || !ctry) {
        uint8_t* prev_ptr = g_rk_bits_ptr;
        uint8_t  prev_out = g_rk_outer_ok;
        g_rk_bits_ptr = nullptr;
        g_rk_outer_ok = 0;
        ++g_rk_depth;
        g_orig_rk(ctry, a2, a3, a4);
        --g_rk_depth;
        g_rk_bits_ptr = prev_ptr;
        g_rk_outer_ok = prev_out;
        return;
    }

    ++g_rk_depth;
    LARGE_INTEGER q0{}, q1{}, q2{};
    QueryPerformanceCounter(&q0);
    bool ready = PrepareRkBits(reinterpret_cast<uintptr_t>(ctry));
    QueryPerformanceCounter(&q1);
    g_rk_prep_qpc += (q1.QuadPart - q0.QuadPart);
    if (ready) {
        ++g_rk_fast_prepared;
        g_rk_active_tid = __readgsdword(0x48);
        g_rk_bits_ptr = g_rk_bits;
    } else {
        ++g_rk_fallbacks;
        g_rk_bits_ptr = nullptr;
        g_rk_outer_ok = 0;
    }

    g_orig_rk(ctry, a2, a3, a4);
    QueryPerformanceCounter(&q2);
    g_rk_total_qpc += (q2.QuadPart - q0.QuadPart);

    g_rk_bits_ptr = nullptr;
    g_rk_outer_ok = 0;
    --g_rk_depth;
}

// Shadow verifier callback invoked from 0x941FD7 when verify_rk == 1!
void __fastcall VerifyRkBitsCb(uintptr_t self_c, int16_t other_cid, uint8_t native_mask) {
    if (!g_rk_bits_ptr || other_cid < 0 || other_cid >= static_cast<int16_t>(kMaxCids)) return;
    ++g_verified_pairs;
    uint8_t pred_mask = g_rk_bits[other_cid] & 0x7F;
    if (pred_mask != native_mask) {
        ++g_verify_mismatches;
        if (g_mismatch_logged < 32) {
            ++g_mismatch_logged;
            int16_t this_cid = self_c ? static_cast<int16_t>((*reinterpret_cast<const uint64_t*>(self_c + 0x20)) >> 32) : -1;
            char buf[220];
            sprintf_s(buf, "[RK_VERIFY MISMATCH #%u] this_cid=%d other_cid=%d pred=0x%02X native=0x%02X (diff=0x%02X: b4=%d/%d b3=%d/%d b2=%d/%d b6=%d/%d)",
                      g_mismatch_logged, static_cast<int>(this_cid), static_cast<int>(other_cid),
                      static_cast<unsigned>(pred_mask), static_cast<unsigned>(native_mask),
                      static_cast<unsigned>(pred_mask ^ native_mask),
                      (pred_mask >> 4) & 1, (native_mask >> 4) & 1,
                      (pred_mask >> 3) & 1, (native_mask >> 3) & 1,
                      (pred_mask >> 2) & 1, (native_mask >> 2) & 1,
                      (pred_mask >> 6) & 1, (native_mask >> 6) & 1);
            AppendLog(buf);
        }
    }
}

// ============================================================================
// v11.0 N1: CAIStrategy::CalcProvinceValue (0x187AD0) Prefilter + O(1) Harmonize
// ============================================================================
bool PrepareHarmTable(uintptr_t gs, uintptr_t this_ctry, int16_t this_cid) {
    uintptr_t prov_base = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
    int32_t pv_cnt = g_static_pv_cnt;
    if (!prov_base || pv_cnt <= 1) return false;

    if (!g_harm_world_valid || g_relig_dirty.load(std::memory_order_acquire)) {
        g_harm_world_n = 0;
        for (int32_t i = 1; i < pv_cnt; ++i) {
            uintptr_t p = prov_base + static_cast<size_t>(i) * eu4::OFF_Province_Stride;
            uintptr_t relig = *reinterpret_cast<const uintptr_t*>(p + 0x440);
            if (!relig) continue;
            uint32_t idx = 0;
            for (; idx < g_harm_world_n; ++idx) {
                if (g_harm_world_religs[idx] == relig) {
                    ++g_harm_world_cnts[idx];
                    break;
                }
            }
            if (idx == g_harm_world_n) {
                if (g_harm_world_n >= kMaxHarmReligs) return false;
                g_harm_world_religs[g_harm_world_n] = relig;
                g_harm_world_cnts[g_harm_world_n] = 1;
                ++g_harm_world_n;
            }
        }
        g_harm_world_valid = true;
    }

    // Copy world counts and subtract provinces [1..pv_cnt) owned by this_cid!
    uint32_t n = g_harm_world_n;
    for (uint32_t i = 0; i < n; ++i) {
        g_harm_religs[i] = g_harm_world_religs[i];
        g_harm_cnts[i] = g_harm_world_cnts[i];
    }
    auto* pids = *reinterpret_cast<const int32_t* const*>(this_ctry + 0x1338);
    int32_t owned_n = *reinterpret_cast<const int32_t*>(this_ctry + 0x1344);
    if (pids && owned_n > 0) {
        for (int32_t k = 0; k < owned_n; ++k) {
            int32_t pid = pids[k];
            if (pid < 1 || pid >= pv_cnt) continue;
            uintptr_t p = prov_base + static_cast<size_t>(pid) * eu4::OFF_Province_Stride;
            // Double-check owner_cid == this_cid (guards against stale owned list mid-transfer)
            if (static_cast<int16_t>((*reinterpret_cast<const uint64_t*>(p + 0x468)) >> 32) != this_cid) continue;
            uintptr_t relig = *reinterpret_cast<const uintptr_t*>(p + 0x440);
            if (!relig) continue;
            for (uint32_t i = 0; i < n; ++i) {
                if (g_harm_religs[i] == relig) {
                    --g_harm_cnts[i];
                    break;
                }
            }
        }
    }
    for (uint32_t i = 0; i < n; ++i) {
        g_harm_cnts[i] *= 1000;
    }
    g_harm_n = n;
    return true;
}

void __fastcall DetourAiCalcProvVal(void* ai_void) {
    ++g_pv_calls;
    if (g_pv_depth > 0 || !ai_void) {
        g_orig_ai_pv(ai_void);
        return;
    }

    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    uintptr_t cmgr = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
    if (!gs || !cmgr || !EnsureStaticMap(gs)) {
        g_orig_ai_pv(ai_void);
        return;
    }

    uintptr_t ctry_arr_ptr = *reinterpret_cast<const uintptr_t*>(cmgr + eu4::OFF_CountryMgr_Array);
    int32_t   ctry_cnt     = *reinterpret_cast<const int32_t*>(cmgr + eu4::OFF_CountryMgr_Array + 0x0C);
    uintptr_t ai = reinterpret_cast<uintptr_t>(ai_void);
    uint64_t this_tag = *reinterpret_cast<const uint64_t*>(ai + 0x1C);
    int16_t  this_cid = static_cast<int16_t>(this_tag >> 32);
    if (!ctry_arr_ptr || this_cid < 0 || this_cid >= ctry_cnt) {
        g_orig_ai_pv(ai_void);
        return;
    }
    auto* countries = reinterpret_cast<const uintptr_t*>(ctry_arr_ptr);
    uintptr_t this_ctry = countries[this_cid];
    if (!this_ctry) {
        g_orig_ai_pv(ai_void);
        return;
    }

    ++g_pv_depth;
    LARGE_INTEGER q0{}, q1{};
    QueryPerformanceCounter(&q0);

    g_pv_total_provs += static_cast<uint64_t>(g_static_pv_cnt);
    g_pv_after_static += static_cast<uint64_t>(g_valid_land_prov.size());

    // 1. Country-level all-zero early exit (exact 0x187CC4..0x187D4B!)
    auto* d_beg = *reinterpret_cast<const int32_t* const*>(gs + 0x1D48);
    auto* d_end = *reinterpret_cast<const int32_t* const*>(gs + 0x1D50);
    int32_t d_cnt = (d_beg && d_end >= d_beg) ? static_cast<int32_t>(d_end - d_beg) : 0;
    bool special_187ce4 = (d_cnt == 0 || (this_cid < d_cnt && d_beg[this_cid] != 0)) &&
                          g_fn_check_dlc(reinterpret_cast<const uint8_t*>(g_eu4_base + eu4::RVA_g_DlcFlag_187CE4));
    bool ctry_all_zero = !special_187ce4 &&
                         g_fn_ctry_40a790(reinterpret_cast<void*>(this_ctry)) &&
                         !g_fn_ai_099e40(ai_void);

    if (ctry_all_zero) {
        ++g_pv_early_ctry_skips;
        if (g_cfg.verify_rk && (g_pv_calls & 15ULL) == 0) {
            auto* all_vec = reinterpret_cast<void* const*>(g_static_pv_beg);
            for (int32_t i = 0; i < g_static_pv_cnt; ++i) {
                ++g_pv_verified;
                int32_t v = g_fn_ai_calc_one(ai_void, all_vec[i]);
                if (v > 0) {
                    ++g_pv_mismatches;
                    if (g_pv_mismatch_logged < 16) {
                        ++g_pv_mismatch_logged;
                        char buf[180];
                        sprintf_s(buf, "[AI_PV_VERIFY MISMATCH #%u] ctry_all_zero failed: cid=%d idx=%d val=%d",
                                  g_pv_mismatch_logged, static_cast<int>(this_cid), i, v);
                        AppendLog(buf);
                    }
                }
            }
        }
        QueryPerformanceCounter(&q1);
        g_pv_total_qpc += (q1.QuadPart - q0.QuadPart);
        --g_pv_depth;
        return;
    }

    // 2. Check if harmonizing country (0x188C05..0x188CA6 O(6661)->O(1))
    bool harm_ready = false;
    void* gov = g_fn_get_gov(reinterpret_cast<void*>(this_ctry));
    void* hobj = gov ? g_fn_harm_7b30d0(gov) : nullptr;
    if (hobj && *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(hobj) + 0x14) != 0) {
        ++g_pv_harm_calls;
        if (g_harm_stub_installed && PrepareHarmTable(gs, this_ctry, this_cid)) {
            if (g_cfg.verify_rk) {
                // Verify O(1) harm table against exact brute-force scan!
                uintptr_t prov_base = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
                for (uint32_t hi = 0; hi < g_harm_n; ++hi) {
                    int32_t expected = 0;
                    for (int32_t pi = 1; pi < g_static_pv_cnt; ++pi) {
                        uintptr_t pp = prov_base + static_cast<size_t>(pi) * eu4::OFF_Province_Stride;
                        if (static_cast<int16_t>((*reinterpret_cast<const uint64_t*>(pp + 0x468)) >> 32) == this_cid) continue;
                        if (*reinterpret_cast<const uintptr_t*>(pp + 0x440) == g_harm_religs[hi]) expected += 1000;
                    }
                    ++g_pv_verified;
                    if (expected != g_harm_cnts[hi]) {
                        ++g_pv_mismatches;
                        if (g_pv_mismatch_logged < 16) {
                            ++g_pv_mismatch_logged;
                            char buf[180];
                            sprintf_s(buf, "[AI_PV_HARM MISMATCH #%u] cid=%d pred=%d native=%d",
                                      g_pv_mismatch_logged, static_cast<int>(this_cid), g_harm_cnts[hi], expected);
                            AppendLog(buf);
                        }
                    }
                }
            }
            harm_ready = true;
        }
    }

    // 3. Filter g_valid_land_prov[] by exact 0x187C39 (owner != this) + 0x187C78..0x187CB2 (discovered!)
    bool check_disc = (((this_tag >> 56) & 0xFF) != 0) && (((this_tag >> 48) & 0xFF) != 7);
    uint32_t disc_word = static_cast<uint32_t>(static_cast<int32_t>(this_cid)) >> 5;
    uint32_t disc_mask = 1u << (static_cast<uint32_t>(static_cast<int32_t>(this_cid)) & 31u);

    g_pv_filt_idx.clear();
    g_pv_filt_prov.clear();
    const size_t V = g_valid_land_prov.size();
    const int32_t* v_idx = g_valid_land_idx.data();
    void* const* v_prov = g_valid_land_prov.data();

    for (size_t k = 0; k < V; ++k) {
        uintptr_t p = reinterpret_cast<uintptr_t>(v_prov[k]);
        if (static_cast<int16_t>((*reinterpret_cast<const uint64_t*>(p + 0x468)) >> 32) == this_cid) {
            continue;
        }
        if (check_disc && ((*reinterpret_cast<const uint8_t*>(p + 0x959)) & 0x10) != 0) {
            auto* bits = *reinterpret_cast<const uint32_t* const*>(p + 0x5E0);
            if (!bits || (bits[disc_word] & disc_mask) == 0) {
                continue;
            }
        }
        // LIVE 0x187C5F check (bit 0x08 flips dynamically when a province is colonized/settled!)
        uintptr_t md = *reinterpret_cast<const uintptr_t*>(p + 0x28);
        if (!md || ((*reinterpret_cast<const uint8_t*>(md + 0x228)) & 0x08) == 0) {
            continue;
        }
        g_pv_filt_idx.push_back(v_idx[k]);
        g_pv_filt_prov.push_back(v_prov[k]);
    }

    const uint32_t M = static_cast<uint32_t>(g_pv_filt_prov.size());
    g_pv_after_disc += M;

    // Shadow verification of skipped provinces when verify_rk == 1 (sampled 1-in-16 calls!)
    if (g_cfg.verify_rk && (g_pv_calls & 15ULL) == 0) {
        std::vector<uint8_t> kept(static_cast<size_t>(g_static_pv_cnt), 0);
        for (uint32_t j = 0; j < M; ++j) kept[static_cast<size_t>(g_pv_filt_idx[j])] = 1;
        auto* all_vec = reinterpret_cast<void* const*>(g_static_pv_beg);
        for (int32_t i = 0; i < g_static_pv_cnt; ++i) {
            if (kept[static_cast<size_t>(i)]) continue;
            ++g_pv_verified;
            int32_t v = g_fn_ai_calc_one(ai_void, all_vec[i]);
            if (v > 0) {
                ++g_pv_mismatches;
                if (g_pv_mismatch_logged < 16) {
                    ++g_pv_mismatch_logged;
                    char buf[180];
                    sprintf_s(buf, "[AI_PV_VERIFY MISMATCH #%u] skipped prov returned >0: cid=%d idx=%d val=%d",
                              g_pv_mismatch_logged, static_cast<int>(this_cid), i, v);
                    AppendLog(buf);
                }
            }
        }
    }

    if (harm_ready) g_harm_active = 1;

    if (M > 0) {
        if (M < 128) {
            // Tiny candidate set: direct tight single-threaded loop (already sorted by idx, 0 TBB overhead!)
            for (uint32_t j = 0; j < M; ++j) {
                int32_t val = g_fn_ai_calc_one(ai_void, g_pv_filt_prov[j]);
                if (val > 0) {
                    ++g_pv_nonzero;
                    g_fn_ai_commit(ai_void, g_pv_filt_idx[j], val);
                }
            }
        } else {
            // Larger candidate set: feed ONLY the M filtered provinces into Paradox's own 0x191F30!
            int32_t counter = 0;
            int32_t* p_counter = &counter;
            PvPair* out_ptr = g_pv_out_buf.data();
            PvVec fvec{g_pv_filt_prov.data(), g_pv_filt_prov.data() + M, g_pv_filt_prov.data() + M};
            PvFunctor func{ai_void, &p_counter, &out_ptr};
            g_fn_ai_par_for(&fvec, &func);
            if (counter > 0) {
                for (int32_t j = 0; j < counter; ++j) {
                    out_ptr[j].idx = g_pv_filt_idx[static_cast<size_t>(out_ptr[j].idx)];
                }
                if (counter > 1) {
                    std::sort(out_ptr, out_ptr + counter, [](const PvPair& a, const PvPair& b) {
                        return a.idx < b.idx;
                    });
                }
                g_pv_nonzero += static_cast<uint64_t>(counter);
                for (int32_t j = 0; j < counter; ++j) {
                    g_fn_ai_commit(ai_void, out_ptr[j].idx, out_ptr[j].val);
                }
            }
        }
    }

    g_harm_active = 0;
    QueryPerformanceCounter(&q1);
    g_pv_total_qpc += (q1.QuadPart - q0.QuadPart);
    --g_pv_depth;
}

// ============================================================================
// Hand-Assembled Near-Pool Stubs (Zero stack/call overhead on hot paths!)
// ============================================================================
struct StubEmit {
    unsigned char* p;
    size_t n = 0;

    void b(uint8_t v) { p[n++] = v; }
    void u32(uint32_t v) { memcpy(p + n, &v, 4); n += 4; }
    void i32(int32_t v) { memcpy(p + n, &v, 4); n += 4; }
    void u64(uint64_t v) { memcpy(p + n, &v, 8); n += 8; }
    uintptr_t pc() const { return reinterpret_cast<uintptr_t>(p + n); }

    void jmp_rel32(uintptr_t dst) {
        int64_t d = static_cast<int64_t>(dst) - static_cast<int64_t>(pc() + 5);
        b(0xE9);
        i32(static_cast<int32_t>(d));
    }

    size_t jcc_rel32_placeholder(uint8_t op2) {
        b(0x0F); b(op2);
        size_t pos = n;
        i32(0);
        return pos;
    }

    void patch_rel32(size_t disp_pos, size_t target_off) {
        int32_t d = static_cast<int32_t>(target_off) - static_cast<int32_t>(disp_pos + 4);
        memcpy(p + disp_pos, &d, 4);
    }
};

// Zero-ABI-risk tail-jump dirty-flag stub: preserves ALL registers, XMMs, RFLAGS, and stack args!
void* EmitDirtyFlagTailStub(uintptr_t target_addr, const unsigned char* orig_bytes, size_t near_len) {
    static_assert(sizeof(g_relig_dirty) == 1, "g_relig_dirty must be 1 byte");
    auto* buf = reinterpret_cast<unsigned char*>(perf_hook::AllocNearStub(48));
    if (!buf) return nullptr;
    StubEmit e{buf, 0};

    e.b(0x50);                                                      // push rax
    e.b(0x48); e.b(0xB8); e.u64(reinterpret_cast<uint64_t>(&g_relig_dirty)); // mov rax, &g_relig_dirty
    e.b(0xC6); e.b(0x00); e.b(0x01);                                // mov byte ptr [rax], 1
    e.b(0x58);                                                      // pop rax
    for (size_t i = 0; i < near_len; ++i) e.b(orig_bytes[i]);       // original prologue bytes
    e.jmp_rel32(target_addr + near_len);

    FlushInstructionCache(GetCurrentProcess(), buf, e.n);
    return buf;
}

bool InstallDirtyMutatorHook(uintptr_t eu4_base, const eu4::HookSpec& spec) {
    void* stub = EmitDirtyFlagTailStub(eu4_base + spec.rva, spec.prologue, spec.near_len);
    if (!stub) return false;
    return perf_hook::InstallRawNear5Jump(spec.name, eu4_base + spec.rva, spec.prologue, spec.near_len, stub);
}

// Stub A1 (inner accel mode): Mid-function fast lookup at 0x941DC7 -> jumps straight to 0x941FD7!
void* EmitRkFastMidStub(uintptr_t eu4_base) {
    auto* buf = reinterpret_cast<unsigned char*>(perf_hook::AllocNearStub(128));
    if (!buf) return nullptr;
    StubEmit e{buf, 0};

    e.b(0x65); e.b(0x8B); e.b(0x04); e.b(0x25); e.u32(0x48);         // mov eax, gs:[0x48]
    e.b(0x48); e.b(0xBA); e.u64(reinterpret_cast<uint64_t>(&g_rk_active_tid));
    e.b(0x3B); e.b(0x02);                                            // cmp eax, [rdx]
    size_t jne_pos = e.n; e.b(0x75); e.b(0x00);

    e.b(0x48); e.b(0xBA); e.u64(reinterpret_cast<uint64_t>(&g_rk_bits_ptr));
    e.b(0x48); e.b(0x8B); e.b(0x02);                                 // mov rax, [rdx]
    e.b(0x48); e.b(0x85); e.b(0xC0);                                 // test rax, rax
    size_t jz_pos = e.n; e.b(0x74); e.b(0x00);

    e.b(0x48); e.b(0x0F); e.b(0xBF); e.b(0x54); e.b(0x24); e.b(0x34);// movsx rdx, word [rsp+0x34]
    e.b(0x0F); e.b(0xB6); e.b(0x04); e.b(0x10);                      // movzx eax, byte [rax+rdx]

    // Unpack bits 4, 3, 2, 6 into r15d, ecx, r9d, r8d
    e.b(0x41); e.b(0x89); e.b(0xC7); e.b(0x41); e.b(0xC1); e.b(0xEF); e.b(0x04); e.b(0x41); e.b(0x83); e.b(0xE7); e.b(0x01);
    e.b(0x89); e.b(0xC1);            e.b(0xC1); e.b(0xE9); e.b(0x03);            e.b(0x83); e.b(0xE1); e.b(0x01);
    e.b(0x41); e.b(0x89); e.b(0xC1); e.b(0x41); e.b(0xC1); e.b(0xE9); e.b(0x02); e.b(0x41); e.b(0x83); e.b(0xE1); e.b(0x01);
    e.b(0x41); e.b(0x89); e.b(0xC0); e.b(0x41); e.b(0xC1); e.b(0xE8); e.b(0x06); e.b(0x41); e.b(0x83); e.b(0xE0); e.b(0x01);

    e.jmp_rel32(eu4_base + eu4::RVA_RK_InnerLoopEnd);

    size_t fb_off = e.n;
    buf[jne_pos + 1] = static_cast<uint8_t>(fb_off - (jne_pos + 2));
    buf[jz_pos + 1]  = static_cast<uint8_t>(fb_off - (jz_pos + 2));

    e.b(0x45); e.b(0x32); e.b(0xFF);                                 // xor r15b, r15b
    e.b(0x32); e.b(0xC9);                                            // xor cl, cl
    e.jmp_rel32(eu4_base + eu4::RVA_RK_InnerLoopResume);

    FlushInstructionCache(GetCurrentProcess(), buf, e.n);
    return buf;
}

// Stub A1-Outer (v11.0): Full 0x94152D..0x941FD7 stranger fast-skip!
// Skips ALL 12 linear scans + 9 function calls + TLS + CDate::GetYear + UpdateTruce + inner loop in 1 shot!
void* EmitRkOuterFastStub(uintptr_t eu4_base) {
    auto* buf = reinterpret_cast<unsigned char*>(perf_hook::AllocNearStub(384));
    if (!buf) return nullptr;
    StubEmit e{buf, 0};
    std::vector<size_t> fb_patches;

    // 1. test byte ptr [r13 + 0x46], 2 ; jnz fallback
    e.b(0x41); e.b(0xF6); e.b(0x45); e.b(0x46); e.b(0x02);
    fb_patches.push_back(e.jcc_rel32_placeholder(0x85));

    // 2. cur_tid == g_rk_active_tid
    e.b(0x65); e.b(0x8B); e.b(0x04); e.b(0x25); e.u32(0x48);
    e.b(0x48); e.b(0xBA); e.u64(reinterpret_cast<uint64_t>(&g_rk_active_tid));
    e.b(0x3B); e.b(0x02);
    fb_patches.push_back(e.jcc_rel32_placeholder(0x85));

    // 3. g_rk_outer_ok != 0
    e.b(0x48); e.b(0xBA); e.u64(reinterpret_cast<uint64_t>(&g_rk_outer_ok));
    e.b(0x80); e.b(0x3A); e.b(0x00);
    fb_patches.push_back(e.jcc_rel32_placeholder(0x84));

    // 4. [r13 + 0] == g_rk_expected_mpdata
    e.b(0x48); e.b(0xBA); e.u64(reinterpret_cast<uint64_t>(&g_rk_expected_mpdata));
    e.b(0x48); e.b(0x8B); e.b(0x02);
    e.b(0x49); e.b(0x39); e.b(0x45); e.b(0x00);                      // cmp qword ptr [r13+0], rax
    fb_patches.push_back(e.jcc_rel32_placeholder(0x85));

    // 5. Load g_rk_bits[other_cid] into eax; check bit 7 (0x80) == 0
    e.b(0x48); e.b(0xBA); e.u64(reinterpret_cast<uint64_t>(&g_rk_bits_ptr));
    e.b(0x48); e.b(0x8B); e.b(0x02);
    e.b(0x48); e.b(0x85); e.b(0xC0);
    fb_patches.push_back(e.jcc_rel32_placeholder(0x84));
    e.b(0x48); e.b(0x0F); e.b(0xBF); e.b(0x54); e.b(0x24); e.b(0x34);// movsx rdx, word [rsp+0x34]
    e.b(0x0F); e.b(0xB6); e.b(0x04); e.b(0x10);                      // movzx eax, byte [rax+rdx]
    e.b(0xA8); e.b(0x80);                                            // test al, 0x80
    fb_patches.push_back(e.jcc_rel32_placeholder(0x85));

    // 6. word [r13 + 0x18] < 100 (signed)
    e.b(0x66); e.b(0x41); e.b(0x83); e.b(0x7D); e.b(0x18); e.b(0x64);// cmp word [r13+0x18], 100
    fb_patches.push_back(e.jcc_rel32_placeholder(0x8D));             // jge fallback

    // 7. lea rdx, [r15 + rsi*8]; word [rdx + 0x18] < 100; (byte [rdx + 0x46] & 2) == 0
    e.b(0x49); e.b(0x8D); e.b(0x14); e.b(0xF7);                      // lea rdx, [r15 + rsi*8]
    e.b(0x66); e.b(0x83); e.b(0x7A); e.b(0x18); e.b(0x64);           // cmp word [rdx+0x18], 100
    fb_patches.push_back(e.jcc_rel32_placeholder(0x8D));
    e.b(0xF6); e.b(0x42); e.b(0x46); e.b(0x02);                      // test byte [rdx+0x46], 2
    fb_patches.push_back(e.jcc_rel32_placeholder(0x85));

    // 8. dword [r13 + 0x38] < 43817520 (exact CDate::GetYear <= 1)
    e.b(0x41); e.b(0x81); e.b(0x7D); e.b(0x38); e.i32(43817520);     // cmp dword [r13+0x38], 43817520
    fb_patches.push_back(e.jcc_rel32_placeholder(0x8D));

    // 9. dword [r12 + 0x17AC] == 0
    e.b(0x41); e.b(0x83); e.b(0xBC); e.b(0x24); e.u32(0x17AC); e.b(0x00); // cmp dword [r12+0x17AC], 0
    fb_patches.push_back(e.jcc_rel32_placeholder(0x85));

    // 10. byte [r13 + 0x25] == 0 (0xA758C0 == false)
    e.b(0x41); e.b(0x80); e.b(0x7D); e.b(0x25); e.b(0x00);           // cmp byte [r13+0x25], 0
    fb_patches.push_back(e.jcc_rel32_placeholder(0x85));

    // 11. UpdateTruce no-op check: (r13[0x45] & 1) == 0 && (truce <= start_date || truce > cur_date)
    e.b(0x41); e.b(0xF6); e.b(0x45); e.b(0x45); e.b(0x01);           // test byte [r13+0x45], 1
    fb_patches.push_back(e.jcc_rel32_placeholder(0x85));
    e.b(0x41); e.b(0x8B); e.b(0x4D); e.b(0x34);                      // mov ecx, dword [r13+0x34]
    e.b(0x48); e.b(0xBA); e.u64(reinterpret_cast<uint64_t>(&g_rk_start_date));
    e.b(0x3B); e.b(0x0A);                                            // cmp ecx, dword [rdx]
    size_t jle_commit = e.n; e.b(0x7E); e.b(0x00);                   // jle fast_commit
    e.b(0x48); e.b(0xBA); e.u64(reinterpret_cast<uint64_t>(&g_rk_cur_date));
    e.b(0x3B); e.b(0x0A);                                            // cmp ecx, dword [rdx]
    fb_patches.push_back(e.jcc_rel32_placeholder(0x8E));             // jle fallback

    // fast_commit:
    size_t commit_off = e.n;
    buf[jle_commit + 1] = static_cast<uint8_t>(commit_off - (jle_commit + 2));

    // Exact 2 writes from 0x941830 & 0x941DBA:
    e.b(0x66); e.b(0x41); e.b(0xC7); e.b(0x45); e.b(0x1C); e.b(0x00); e.b(0x00); // mov word [r13+0x1C], 0
    e.b(0x41); e.b(0x80); e.b(0x65); e.b(0x45); e.b(0x5F);                       // and byte [r13+0x45], 0x5F

    // Unpack bits 4, 3, 2, 6 from eax into r15d, ecx, r9d, r8d!
    e.b(0x41); e.b(0x89); e.b(0xC7); e.b(0x41); e.b(0xC1); e.b(0xEF); e.b(0x04); e.b(0x41); e.b(0x83); e.b(0xE7); e.b(0x01);
    e.b(0x89); e.b(0xC1);            e.b(0xC1); e.b(0xE9); e.b(0x03);            e.b(0x83); e.b(0xE1); e.b(0x01);
    e.b(0x41); e.b(0x89); e.b(0xC1); e.b(0x41); e.b(0xC1); e.b(0xE9); e.b(0x02); e.b(0x41); e.b(0x83); e.b(0xE1); e.b(0x01);
    e.b(0x41); e.b(0x89); e.b(0xC0); e.b(0x41); e.b(0xC1); e.b(0xE8); e.b(0x06); e.b(0x41); e.b(0x83); e.b(0xE0); e.b(0x01);

    e.jmp_rel32(eu4_base + eu4::RVA_RK_InnerLoopEnd);

    // fallback:
    size_t fb_off = e.n;
    for (size_t pos : fb_patches) e.patch_rel32(pos, fb_off);

    // Re-execute original 5B test byte ptr [r13 + 0x46], 2 (sets ZF cleanly for 0x941532 je!)
    e.b(0x41); e.b(0xF6); e.b(0x45); e.b(0x46); e.b(0x02);
    e.jmp_rel32(eu4_base + eu4::RVA_RK_OuterFallback);

    FlushInstructionCache(GetCurrentProcess(), buf, e.n);
    return buf;
}

// Stub A1-Verify (verify_rk == 1): Shadow hook at 0x941FD7
void* EmitRkVerifyMidStub(uintptr_t eu4_base) {
    auto* buf = reinterpret_cast<unsigned char*>(perf_hook::AllocNearStub(192));
    if (!buf) return nullptr;
    StubEmit e{buf, 0};

    e.b(0x41); e.b(0x0F); e.b(0xB6); e.b(0xC7); e.b(0x83); e.b(0xE0); e.b(0x01); e.b(0xC1); e.b(0xE0); e.b(0x04);
    e.b(0x0F); e.b(0xB6); e.b(0xD1); e.b(0x83); e.b(0xE2); e.b(0x01); e.b(0xC1); e.b(0xE2); e.b(0x03); e.b(0x09); e.b(0xD0);
    e.b(0x41); e.b(0x0F); e.b(0xB6); e.b(0xD1); e.b(0x83); e.b(0xE2); e.b(0x01); e.b(0xC1); e.b(0xE2); e.b(0x02); e.b(0x09); e.b(0xD0);
    e.b(0x41); e.b(0x0F); e.b(0xB6); e.b(0xD0); e.b(0x83); e.b(0xE2); e.b(0x01); e.b(0xC1); e.b(0xE2); e.b(0x06); e.b(0x09); e.b(0xD0);
    e.b(0x0F); e.b(0xBF); e.b(0x54); e.b(0x24); e.b(0x34);

    e.b(0x51); e.b(0x41); e.b(0x50); e.b(0x41); e.b(0x51); e.b(0x41); e.b(0x52); e.b(0x41); e.b(0x53); e.b(0x41); e.b(0x57);
    e.b(0x48); e.b(0x83); e.b(0xEC); e.b(0x30);

    e.b(0x48); e.b(0x89); e.b(0xF9);
    e.b(0x41); e.b(0x89); e.b(0xC0);
    e.b(0x48); e.b(0xB8); e.u64(reinterpret_cast<uint64_t>(&VerifyRkBitsCb));
    e.b(0xFF); e.b(0xD0);

    e.b(0x48); e.b(0x83); e.b(0xC4); e.b(0x30);
    e.b(0x41); e.b(0x5F); e.b(0x41); e.b(0x5B); e.b(0x41); e.b(0x5A); e.b(0x41); e.b(0x59); e.b(0x41); e.b(0x58); e.b(0x59);

    e.b(0x41); e.b(0xF6); e.b(0xDF);
    e.b(0x1A); e.b(0xD2);
    e.jmp_rel32(eu4_base + eu4::RVA_RK_InnerLoopEndNext);

    FlushInstructionCache(GetCurrentProcess(), buf, e.n);
    return buf;
}

// Stub A2: 40-byte pure leaf fast-path for CRelation::UpdateTruce (0xA675B0)
void* EmitFastUpdateTruceStub(uintptr_t eu4_base) {
    auto* buf = reinterpret_cast<unsigned char*>(perf_hook::AllocNearStub(96));
    if (!buf) return nullptr;
    StubEmit e{buf, 0};

    e.b(0xF6); e.b(0x41); e.b(0x45); e.b(0x01);
    size_t jnz_pos = e.n; e.b(0x75); e.b(0x00);

    e.b(0x48); e.b(0xBA); e.u64(eu4_base + eu4::RVA_g_GameState);
    e.b(0x48); e.b(0x8B); e.b(0x12);
    e.b(0x48); e.b(0x85); e.b(0xD2);
    size_t jz_pos = e.n; e.b(0x74); e.b(0x00);

    e.b(0x8B); e.b(0x41); e.b(0x34);
    e.b(0x3B); e.b(0x82); e.u32(0x1DD4);
    size_t jle_pos = e.n; e.b(0x7E); e.b(0x00);
    e.b(0x3B); e.b(0x82); e.u32(0x1DD0);
    size_t jg_pos = e.n; e.b(0x7F); e.b(0x00);

    size_t slow_off = e.n;
    buf[jnz_pos + 1] = static_cast<uint8_t>(slow_off - (jnz_pos + 2));
    buf[jz_pos + 1]  = static_cast<uint8_t>(slow_off - (jz_pos + 2));

    e.b(0x48); e.b(0x89); e.b(0x5C); e.b(0x24); e.b(0x18);
    e.jmp_rel32(eu4_base + eu4::kHookUpdateTruce.rva + 5);

    size_t ret_off = e.n;
    buf[jle_pos + 1] = static_cast<uint8_t>(ret_off - (jle_pos + 2));
    buf[jg_pos + 1]  = static_cast<uint8_t>(ret_off - (jg_pos + 2));
    e.b(0xC3);

    FlushInstructionCache(GetCurrentProcess(), buf, e.n);
    return buf;
}

// Stub N2a (v11.0): 15-byte pure leaf fast-path for 0xA758C0 (50M+ calls!)
// Mathematically proven: 0xA758C0 ALWAYS returns 0 if byte ptr [rcx + 0x25] == 0!
void* EmitFastA758C0Stub(uintptr_t eu4_base) {
    auto* buf = reinterpret_cast<unsigned char*>(perf_hook::AllocNearStub(48));
    if (!buf) return nullptr;
    StubEmit e{buf, 0};

    e.b(0x80); e.b(0x79); e.b(0x25); e.b(0x00);                      // cmp byte ptr [rcx + 0x25], 0
    e.b(0x75); e.b(0x03);                                            // jne +3 (slow)
    e.b(0x30); e.b(0xC0);                                            // xor al, al
    e.b(0xC3);                                                       // ret
    // slow: original 6 bytes (push rdi; sub rsp, 0x20)
    e.b(0x40); e.b(0x57);
    e.b(0x48); e.b(0x83); e.b(0xEC); e.b(0x20);
    e.jmp_rel32(eu4_base + eu4::kHookRelCheckA758C0.rva + 6);

    FlushInstructionCache(GetCurrentProcess(), buf, e.n);
    return buf;
}

// Stub N2b (v11.0): 28-byte pure leaf fast-path for 0xA6BCF0 (26.9M calls / 794 ms!)
// Mathematically proven: 0xA6BCF0 calls 0x28CAE0 on m_pData + 0x338 unordered_map; if _Mysize (+0x340) == 0 => ret!
void* EmitFastA6BCF0Stub(uintptr_t eu4_base) {
    auto* buf = reinterpret_cast<unsigned char*>(perf_hook::AllocNearStub(48));
    if (!buf) return nullptr;
    StubEmit e{buf, 0};

    e.b(0x48); e.b(0x8B); e.b(0x01);                                 // mov rax, qword ptr [rcx]
    e.b(0x48); e.b(0x85); e.b(0xC0);                                 // test rax, rax
    size_t jz_slow = e.n; e.b(0x74); e.b(0x00);                      // jz slow
    e.b(0x48); e.b(0x83); e.b(0xB8); e.u32(0x340); e.b(0x00);        // cmp qword ptr [rax + 0x340], 0
    size_t jne_slow = e.n; e.b(0x75); e.b(0x00);                     // jne slow
    e.b(0xC3);                                                       // ret
    // slow: original 6 bytes (push rbx; sub rsp, 0x40)
    size_t slow_off = e.n;
    buf[jz_slow  + 1] = static_cast<uint8_t>(slow_off - (jz_slow  + 2));
    buf[jne_slow + 1] = static_cast<uint8_t>(slow_off - (jne_slow + 2));
    e.b(0x40); e.b(0x53);
    e.b(0x48); e.b(0x83); e.b(0xEC); e.b(0x40);
    e.jmp_rel32(eu4_base + eu4::kHookRelUndA6BCF0.rva + 6);

    FlushInstructionCache(GetCurrentProcess(), buf, e.n);
    return buf;
}

// Stub N2c (v11.0): Pure leaf fast-path for 0x35A470 (47.4M calls at 0x942066!)
// Returns 0 immediately when: self_cid != other_tag_cid && self[0x289B] == 0 && other[0x18F7] == 0 &&
// (other[0x27] == 0 || self->relations[other_cid].m_pData->m_Subjects.size == 0)
void* EmitFast35A470Stub(uintptr_t eu4_base) {
    auto* buf = reinterpret_cast<unsigned char*>(perf_hook::AllocNearStub(128));
    if (!buf) return nullptr;
    StubEmit e{buf, 0};

    e.b(0x0F); e.b(0xB7); e.b(0x41); e.b(0x24);                      // movzx eax, word ptr [rcx + 0x24]
    e.b(0x4D); e.b(0x89); e.b(0xC2);                                 // mov r10, r8
    e.b(0x49); e.b(0xC1); e.b(0xEA); e.b(0x20);                      // shr r10, 0x20
    e.b(0x66); e.b(0x44); e.b(0x39); e.b(0xD0);                      // cmp ax, r10w
    size_t p_eq = e.n; e.b(0x74); e.b(0x00);                         // je slow

    e.b(0x80); e.b(0xB9); e.u32(0x289B); e.b(0x00);                  // cmp byte ptr [rcx + 0x289B], 0
    size_t p_289b = e.n; e.b(0x75); e.b(0x00);                       // jne slow

    e.b(0x80); e.b(0xBA); e.u32(0x18F7); e.b(0x00);                  // cmp byte ptr [rdx + 0x18F7], 0
    size_t p_ov = e.n; e.b(0x75); e.b(0x00);                         // jne slow

    e.b(0x80); e.b(0x7A); e.b(0x27); e.b(0x00);                      // cmp byte ptr [rdx + 0x27], 0
    size_t p_inv = e.n; e.b(0x74); e.b(0x00);                        // je ret_zero

    e.b(0x48); e.b(0x0F); e.b(0xBF); e.b(0x42); e.b(0x24);           // movsx rax, word ptr [rdx + 0x24]
    e.b(0x48); e.b(0x8D); e.b(0x04); e.b(0xC0);                      // lea rax, [rax + rax*8]
    e.b(0x4C); e.b(0x8B); e.b(0x91); e.u32(0x1510);                  // mov r10, qword ptr [rcx + 0x1510]
    e.b(0x4D); e.b(0x8B); e.b(0x14); e.b(0xC2);                      // mov r10, qword ptr [r10 + rax*8]
    e.b(0x41); e.b(0x83); e.b(0xBA); e.u32(0x134); e.b(0x00);        // cmp dword ptr [r10 + 0x134], 0
    size_t p_subj = e.n; e.b(0x75); e.b(0x00);                       // jne slow

    size_t ret0_off = e.n;
    buf[p_inv + 1] = static_cast<uint8_t>(ret0_off - (p_inv + 2));
    e.b(0x30); e.b(0xC0);                                            // xor al, al
    e.b(0xC3);                                                       // ret

    size_t slow_off = e.n;
    buf[p_eq   + 1] = static_cast<uint8_t>(slow_off - (p_eq   + 2));
    buf[p_289b + 1] = static_cast<uint8_t>(slow_off - (p_289b + 2));
    buf[p_ov   + 1] = static_cast<uint8_t>(slow_off - (p_ov   + 2));
    buf[p_subj + 1] = static_cast<uint8_t>(slow_off - (p_subj + 2));

    // Original 5 bytes at 0x35A470: mov qword ptr [rsp + 8], rbx
    e.b(0x48); e.b(0x89); e.b(0x5C); e.b(0x24); e.b(0x08);
    e.jmp_rel32(eu4_base + eu4::kHookCtryCheck35A470.rva + 5);

    FlushInstructionCache(GetCurrentProcess(), buf, e.n);
    return buf;
}

// Stub N1-Harm (v11.0): Replaces O(6,661) world religion scan at 0x188C3B inside 0x187C00 with O(1) lookup!
// Inputs: rbx = prov->religion, rdi = g_GameState; Output at 0x188CA8: ecx = count * 1000 (scratch: eax, rdx, r8, r9)
void* EmitHarmReligStub(uintptr_t eu4_base) {
    auto* buf = reinterpret_cast<unsigned char*>(perf_hook::AllocNearStub(128));
    if (!buf) return nullptr;
    StubEmit e{buf, 0};

    // Check g_harm_active != 0
    e.b(0x48); e.b(0xBA); e.u64(reinterpret_cast<uint64_t>(&g_harm_active));
    e.b(0x80); e.b(0x3A); e.b(0x00);                                 // cmp byte ptr [rdx], 0
    size_t jz_fb = e.n; e.b(0x74); e.b(0x00);                        // je fallback

    // r8d = g_harm_n, r9 = g_harm_religs, rdx = 0, ecx = 0
    e.b(0x48); e.b(0xB8); e.u64(reinterpret_cast<uint64_t>(&g_harm_n));
    e.b(0x44); e.b(0x8B); e.b(0x00);                                 // mov r8d, dword ptr [rax]
    e.b(0x49); e.b(0xB9); e.u64(reinterpret_cast<uint64_t>(g_harm_religs)); // mov r9, g_harm_religs
    e.b(0x31); e.b(0xC9);                                            // xor ecx, ecx
    e.b(0x31); e.b(0xD2);                                            // xor edx, edx
    e.b(0x45); e.b(0x85); e.b(0xC0);                                 // test r8d, r8d
    size_t jz_done = e.n; e.b(0x74); e.b(0x00);                      // jz done

    // loop:
    size_t loop_off = e.n;
    e.b(0x49); e.b(0x39); e.b(0x1C); e.b(0xD1);                      // cmp qword ptr [r9 + rdx*8], rbx
    size_t je_hit = e.n; e.b(0x74); e.b(0x00);                       // je hit
    e.b(0xFF); e.b(0xC2);                                            // inc edx
    e.b(0x44); e.b(0x39); e.b(0xC2);                                 // cmp edx, r8d
    e.b(0x72); e.b(static_cast<uint8_t>(static_cast<int8_t>(loop_off) - static_cast<int8_t>(e.n + 1))); // jb loop
    size_t jmp_done = e.n; e.b(0xEB); e.b(0x00);                     // jmp done

    // hit:
    size_t hit_off = e.n;
    buf[je_hit + 1] = static_cast<uint8_t>(hit_off - (je_hit + 2));
    e.b(0x48); e.b(0xB8); e.u64(reinterpret_cast<uint64_t>(g_harm_cnts)); // mov rax, g_harm_cnts
    e.b(0x8B); e.b(0x0C); e.b(0x90);                                 // mov ecx, dword ptr [rax + rdx*4]

    // done:
    size_t done_off = e.n;
    buf[jz_done  + 1] = static_cast<uint8_t>(done_off - (jz_done  + 2));
    buf[jmp_done + 1] = static_cast<uint8_t>(done_off - (jmp_done + 2));
    e.jmp_rel32(eu4_base + eu4::RVA_AI_HarmLoopEnd);

    // fallback: original 11 bytes at 0x188C3B
    size_t fb_off = e.n;
    buf[jz_fb + 1] = static_cast<uint8_t>(fb_off - (jz_fb + 2));
    static const unsigned char kOrig11[11] = {0x33,0xC0,0x8B,0xC8,0x4C,0x8B,0x87,0x98,0x1C,0x00,0x00};
    for (int i = 0; i < 11; ++i) e.b(kOrig11[i]);
    e.jmp_rel32(eu4_base + eu4::RVA_AI_HarmLoopStart + 11);

    FlushInstructionCache(GetCurrentProcess(), buf, e.n);
    return buf;
}

} // namespace

bool InitRkAccel(uintptr_t eu4_base, const RkConfig& cfg) {
    g_eu4_base = eu4_base;
    g_cfg = cfg;
    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    g_rk_qpc_to_ms = freq.QuadPart ? (1000.0 / static_cast<double>(freq.QuadPart)) : 0.0;
    perf_hook::InitNearPool(eu4_base);

    g_fn_top_overlord    = reinterpret_cast<FnGetTopOverlord>(eu4_base + eu4::RVA_Fn_GetTopOverlord);
    g_fn_same_cont_dist  = reinterpret_cast<FnSameContOrDist>(eu4_base + eu4::RVA_Fn_SameContOrDist);
    g_fn_get_tordesillas = reinterpret_cast<FnGetTordesillas>(eu4_base + eu4::RVA_Fn_GetTordesillas);
    g_fn_rk_2c6370       = reinterpret_cast<FnBoolPtr1>(eu4_base + eu4::RVA_Fn_RkCheck2C6370);
    g_fn_ai_calc_one     = reinterpret_cast<FnAiCalcOne>(eu4_base + eu4::RVA_Fn_AiCalcProvValOne);
    g_fn_ai_par_for      = reinterpret_cast<FnAiParFor>(eu4_base + eu4::RVA_Fn_AiParFor191F30);
    g_fn_ai_commit       = reinterpret_cast<FnAiCommit>(eu4_base + eu4::RVA_Fn_AiCommitProvVal);
    g_fn_get_gov         = reinterpret_cast<FnPtr1>(eu4_base + eu4::RVA_GetCountryGov);
    g_fn_harm_7b30d0     = reinterpret_cast<FnPtr1>(eu4_base + eu4::RVA_Fn_GovHarmCheck7B30D0);
    g_fn_ctry_40a790     = reinterpret_cast<FnBoolPtr1>(eu4_base + eu4::RVA_Fn_CtryCheck40A790);
    g_fn_ai_099e40       = reinterpret_cast<FnBoolPtr1>(eu4_base + eu4::RVA_Fn_AiCheck099E40);
    g_fn_check_dlc       = reinterpret_cast<FnCheckDlc>(eu4_base + eu4::RVA_CheckDlcFlag);

    bool ok = true;
    bool need_dirty_hooks = (cfg.fast_refresh_knowledge || cfg.fast_ai_prov_val);
    bool dirty_hooks_ok = true;

    if (need_dirty_hooks) {
        bool dpre = perf_hook::CheckPrologue(eu4_base + eu4::kHookProvSetOwner.rva,
                                             eu4::kHookProvSetOwner.prologue, eu4::kHookProvSetOwner.len) &&
                    perf_hook::CheckPrologue(eu4_base + eu4::kHookProvSetOwner3.rva,
                                             eu4::kHookProvSetOwner3.prologue, eu4::kHookProvSetOwner3.len) &&
                    perf_hook::CheckPrologue(eu4_base + eu4::kHookProvSetReligion.rva,
                                             eu4::kHookProvSetReligion.prologue, eu4::kHookProvSetReligion.len);
        if (dpre) {
            dirty_hooks_ok = InstallDirtyMutatorHook(eu4_base, eu4::kHookProvSetOwner) &&
                             InstallDirtyMutatorHook(eu4_base, eu4::kHookProvSetOwner3) &&
                             InstallDirtyMutatorHook(eu4_base, eu4::kHookProvSetReligion);
        } else {
            dirty_hooks_ok = false;
        }
    }

    if (cfg.fast_refresh_knowledge) {
        static const unsigned char kOuterBytes[5]    = {0x41, 0xF6, 0x45, 0x46, 0x02};
        static const unsigned char kMidStartBytes[8] = {0x45, 0x32, 0xFF, 0x32, 0xC9, 0x45, 0x32, 0xC0};
        static const unsigned char kMidEndBytes[8]   = {0x41, 0xF6, 0xDF, 0x1A, 0xD2, 0x80, 0xE2, 0x10};

        bool pre_ok = dirty_hooks_ok &&
                      perf_hook::CheckPrologue(eu4_base + eu4::kHookRefreshKnowledge.rva,
                                               eu4::kHookRefreshKnowledge.prologue, eu4::kHookRefreshKnowledge.len) &&
                      perf_hook::CheckPrologue(eu4_base + eu4::RVA_RK_OuterFastSite, kOuterBytes, 5) &&
                      perf_hook::CheckPrologue(eu4_base + eu4::RVA_RK_InnerLoopStart, kMidStartBytes, 8) &&
                      perf_hook::CheckPrologue(eu4_base + eu4::RVA_RK_InnerLoopEnd, kMidEndBytes, 8);

        if (pre_ok) {
            void* mid_stub = cfg.verify_rk ? EmitRkVerifyMidStub(eu4_base) : EmitRkFastMidStub(eu4_base);
            bool h1 = perf_hook::InstallHookNear5(eu4::kHookRefreshKnowledge.name,
                                                  eu4_base + eu4::kHookRefreshKnowledge.rva,
                                                  eu4::kHookRefreshKnowledge.prologue,
                                                  eu4::kHookRefreshKnowledge.len,
                                                  eu4::kHookRefreshKnowledge.near_len,
                                                  reinterpret_cast<void*>(&DetourRefreshKnowledge),
                                                  reinterpret_cast<void**>(&g_orig_rk));
            bool h4 = false;
            if (h1 && mid_stub) {
                if (cfg.verify_rk) {
                    h4 = perf_hook::InstallRawNear5Jump("RK_VerifyEnd",
                                                        eu4_base + eu4::RVA_RK_InnerLoopEnd,
                                                        kMidEndBytes, 5, mid_stub);
                } else {
                    h4 = perf_hook::InstallRawNear5Jump("RK_FastMid",
                                                        eu4_base + eu4::RVA_RK_InnerLoopStart,
                                                        kMidStartBytes, 5, mid_stub);
                    void* outer_stub = EmitRkOuterFastStub(eu4_base);
                    if (h4 && outer_stub) {
                        g_rk_outer_installed = perf_hook::InstallRawNear5Jump("RK_OuterFast",
                                                                              eu4_base + eu4::RVA_RK_OuterFastSite,
                                                                              kOuterBytes, 5, outer_stub);
                    }
                }
            }
            g_rk_installed = (h1 && h4);
            ok &= g_rk_installed;
            char buf[220];
            sprintf_s(buf, "  [v11.0 A1] RefreshKnowledge O(P_own) (%s, outer_skip=%d): %s",
                      cfg.verify_rk ? "SHADOW_VERIFY" : "FAST_ACCEL", g_rk_outer_installed ? 1 : 0,
                      g_rk_installed ? "OK" : "FAILED");
            AppendLog(buf);
        } else {
            AppendLog("  [v11.0 A1] RefreshKnowledge prologue/mid-site mismatch — skipped!");
            ok = false;
        }
    }

    if (cfg.fast_truce_check) {
        bool pre_ok = perf_hook::CheckPrologue(eu4_base + eu4::kHookUpdateTruce.rva,
                                               eu4::kHookUpdateTruce.prologue, eu4::kHookUpdateTruce.len);
        if (pre_ok) {
            void* stub = EmitFastUpdateTruceStub(eu4_base);
            if (stub) {
                g_truce_installed = perf_hook::InstallRawNear5Jump(eu4::kHookUpdateTruce.name,
                                                                   eu4_base + eu4::kHookUpdateTruce.rva,
                                                                   eu4::kHookUpdateTruce.prologue, 5, stub);
            }
            ok &= g_truce_installed;
            char buf[180];
            sprintf_s(buf, "  [v10.0 A2] CRelation::UpdateTruce 40B Leaf Fast-Path: %s",
                      g_truce_installed ? "OK" : "FAILED");
            AppendLog(buf);
        } else {
            AppendLog("  [v10.0 A2] CRelation::UpdateTruce prologue mismatch — skipped!");
            ok = false;
        }
    }

    if (cfg.fast_rel_noop) {
        bool p1 = perf_hook::CheckPrologue(eu4_base + eu4::kHookRelCheckA758C0.rva,
                                           eu4::kHookRelCheckA758C0.prologue, eu4::kHookRelCheckA758C0.len);
        bool p2 = perf_hook::CheckPrologue(eu4_base + eu4::kHookRelUndA6BCF0.rva,
                                           eu4::kHookRelUndA6BCF0.prologue, eu4::kHookRelUndA6BCF0.len);
        bool p3 = perf_hook::CheckPrologue(eu4_base + eu4::kHookCtryCheck35A470.rva,
                                           eu4::kHookCtryCheck35A470.prologue, eu4::kHookCtryCheck35A470.len);
        bool ok1 = false, ok2 = false, ok3 = false;
        if (p1) {
            void* s = EmitFastA758C0Stub(eu4_base);
            if (s) ok1 = perf_hook::InstallRawNear5Jump(eu4::kHookRelCheckA758C0.name,
                                                        eu4_base + eu4::kHookRelCheckA758C0.rva,
                                                        eu4::kHookRelCheckA758C0.prologue, 6, s);
        }
        if (p2) {
            void* s = EmitFastA6BCF0Stub(eu4_base);
            if (s) ok2 = perf_hook::InstallRawNear5Jump(eu4::kHookRelUndA6BCF0.name,
                                                        eu4_base + eu4::kHookRelUndA6BCF0.rva,
                                                        eu4::kHookRelUndA6BCF0.prologue, 6, s);
        }
        if (p3) {
            void* s = EmitFast35A470Stub(eu4_base);
            if (s) ok3 = perf_hook::InstallRawNear5Jump(eu4::kHookCtryCheck35A470.name,
                                                        eu4_base + eu4::kHookCtryCheck35A470.rva,
                                                        eu4::kHookCtryCheck35A470.prologue, 5, s);
        }
        g_rel_noop_installed = (ok1 && ok2 && ok3);
        ok &= g_rel_noop_installed;
        char buf[220];
        sprintf_s(buf, "  [v11.0 N2] Pure Leaf No-Op Fast-Paths (A758C0=%d A6BCF0=%d 35A470=%d): %s",
                  ok1 ? 1 : 0, ok2 ? 1 : 0, ok3 ? 1 : 0, g_rel_noop_installed ? "OK" : "FAILED");
        AppendLog(buf);
    }

    if (cfg.fast_ai_prov_val) {
        static const unsigned char kHarmBytes[11] = {0x33,0xC0,0x8B,0xC8,0x4C,0x8B,0x87,0x98,0x1C,0x00,0x00};
        bool pre_ok = dirty_hooks_ok &&
                      perf_hook::CheckPrologue(eu4_base + eu4::kHookAiCalcProvVal.rva,
                                               eu4::kHookAiCalcProvVal.prologue, eu4::kHookAiCalcProvVal.len) &&
                      perf_hook::CheckPrologue(eu4_base + eu4::RVA_AI_HarmLoopStart, kHarmBytes, 11);
        if (pre_ok) {
            bool hpv = perf_hook::InstallHookNear5(eu4::kHookAiCalcProvVal.name,
                                                   eu4_base + eu4::kHookAiCalcProvVal.rva,
                                                   eu4::kHookAiCalcProvVal.prologue,
                                                   eu4::kHookAiCalcProvVal.len,
                                                   eu4::kHookAiCalcProvVal.near_len,
                                                   reinterpret_cast<void*>(&DetourAiCalcProvVal),
                                                   reinterpret_cast<void**>(&g_orig_ai_pv));
            void* hstub = EmitHarmReligStub(eu4_base);
            if (hpv && hstub) {
                g_harm_stub_installed = perf_hook::InstallRawNear5Jump("AI_HarmO1",
                                                                       eu4_base + eu4::RVA_AI_HarmLoopStart,
                                                                       kHarmBytes, 11, hstub);
            }
            g_ai_pv_installed = (hpv && g_harm_stub_installed);
            ok &= g_ai_pv_installed;
            char buf[220];
            sprintf_s(buf, "  [v11.0 N1] AI CalcProvinceValue Prefilter + O(1) Harmonize (%s): %s",
                      cfg.verify_rk ? "SHADOW_VERIFY" : "FAST_ACCEL", g_ai_pv_installed ? "OK" : "FAILED");
            AppendLog(buf);
        } else {
            AppendLog("  [v11.0 N1] AI CalcProvinceValue prologue/harm-site mismatch — skipped!");
            ok = false;
        }
    }

    return ok;
}

void ShutdownRkAccel() {
    g_rk_bits_ptr = nullptr;
    g_rk_outer_ok = 0;
    g_harm_active = 0;
    g_rk_installed = false;
    g_rk_outer_installed = false;
    g_truce_installed = false;
    g_rel_noop_installed = false;
    g_ai_pv_installed = false;
    g_harm_stub_installed = false;
}

void MarkWorldReligDirty() {
    g_relig_dirty.store(true, std::memory_order_release);
}

void InvalidateStaticMap() {
    g_static_built = false;
    g_harm_world_valid = false;
    g_relig_dirty.store(true, std::memory_order_release);
}

RkStats GetRkStats() {
    RkStats s{};
    s.rk_active = g_rk_installed;
    s.rk_outer_active = g_rk_outer_installed;
    s.truce_active = g_truce_installed;
    s.rel_noop_active = g_rel_noop_installed;
    s.ai_pv_active = g_ai_pv_installed;
    s.verify_mode = g_cfg.verify_rk;
    s.rk_calls = g_rk_calls;
    s.rk_fast_prepared = g_rk_fast_prepared;
    s.rk_outer_prepared = g_rk_outer_prepared;
    s.rk_fallbacks = g_rk_fallbacks;
    s.relig_rebuilds = g_relig_rebuilds;
    s.verified_pairs = g_verified_pairs;
    s.verify_mismatches = g_verify_mismatches;
    s.static_provs = static_cast<uint32_t>(g_static_pv_cnt);
    s.static_valid_land = static_cast<uint32_t>(g_valid_land_prov.size());
    s.static_rev_edges = static_cast<uint32_t>(g_rev_adj_dst.size());
    s.static_col_provs = g_total_col_provs;
    s.rk_total_ms = static_cast<double>(g_rk_total_qpc) * g_rk_qpc_to_ms;
    s.rk_prep_ms  = static_cast<double>(g_rk_prep_qpc)  * g_rk_qpc_to_ms;
    s.pv_calls = g_pv_calls;
    s.pv_early_ctry_skips = g_pv_early_ctry_skips;
    s.pv_total_provs = g_pv_total_provs;
    s.pv_after_static = g_pv_after_static;
    s.pv_after_disc = g_pv_after_disc;
    s.pv_nonzero = g_pv_nonzero;
    s.pv_harm_calls = g_pv_harm_calls;
    s.pv_verified = g_pv_verified;
    s.pv_mismatches = g_pv_mismatches;
    s.pv_total_ms = static_cast<double>(g_pv_total_qpc) * g_rk_qpc_to_ms;
    return s;
}

} // namespace eu4_rk
