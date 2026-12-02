#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "deep_probes.h"
#include "eu4_rvas.h"
#include "eu4_version.h"
#include "hook_util.h"
#include "async_log.h"
#include "os_tune.h"
#include "zip_accel.h"
#include "frame_governor.h"
#include "sim_cache.h"
#include "calcmod_accel.h"
#include "render_accel.h"
#include "parser_accel.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

namespace eu4_probes {

namespace {

struct ProbeCounter {
    const char* name;
    std::atomic<uint64_t> calls{0};
    std::atomic<int64_t>  qpc_sum{0};
    std::atomic<int64_t>  qpc_max{0};
    std::atomic<uint64_t> aux1{0}; // e.g., same-day repeat hits / false rejects
    std::atomic<uint64_t> aux2{0}; // e.g., reachability-only / at-war walk / widget count

    void Record(int64_t dt_qpc) {
        calls.fetch_add(1u, std::memory_order_relaxed);
        qpc_sum.fetch_add(dt_qpc, std::memory_order_relaxed);
        int64_t prev = qpc_max.load(std::memory_order_relaxed);
        while (dt_qpc > prev && !qpc_max.compare_exchange_weak(prev, dt_qpc, std::memory_order_relaxed)) {}
    }
};

// Lightweight lock-free per-thread same-day repeat detector (4096-entry direct-mapped tag set, 32 KB/thread)
struct TlsRepeatSet {
    static constexpr uint32_t kSize = 4096;
    static constexpr uint32_t kMask = kSize - 1u;
    uint32_t epoch = 0;
    uint64_t tags[kSize]{};

    bool CheckAndInsert(uint32_t cur_ep, uint64_t key) {
        if (epoch != cur_ep) {
            std::memset(tags, 0, sizeof(tags));
            epoch = cur_ep;
        }
        uint64_t k = key | 1ULL;
        uint32_t idx = static_cast<uint32_t>((k * 0x9E3779B97F4A7C15ULL) >> 52) & kMask;
        if (tags[idx] == k) return true;
        tags[idx] = k;
        return false;
    }
};

DeepProbeConfig g_cfg{};
uintptr_t       g_eu4_base = 0;
bool            g_active = false;
double          g_qpc_to_ms = 0.0;
std::atomic<uint32_t> g_day_epoch{1};
std::atomic<int64_t>  g_last_dump_qpc{0};
std::mutex            g_dump_mtx;

inline int64_t QpcNow() {
    LARGE_INTEGER li{};
    QueryPerformanceCounter(&li);
    return li.QuadPart;
}

ProbeCounter p_calc_path{"CalcPath (0x96C520)"};
ProbeCounter p_can_pass{"CanPass_Full (0x970F60)"};
ProbeCounter p_zoc_access{"CheckZOCAndAccess (0x9713D0)"};
ProbeCounter p_mil_access{"HasMilitaryAccess (0x368560)"};
ProbeCounter p_fort_level{"GetFortLevel (0xA0E860)"};
ProbeCounter p_border_dist{"UpdateBorderDist (0x2D0B30)"};
ProbeCounter p_tbb_ai{"TBB_AI_Dispatch (0x77D8A0)"};

ProbeCounter p_cm_pass2{"CalcMod_Pass2 (0x93D130)"};
ProbeCounter p_cm_slot18{"CalcMod_Slot18_Estates (0x92ECE0)"};
ProbeCounter p_cm_slot28{"CalcMod_Slot28_HighAlloc (0x9309B0)"};
ProbeCounter p_cm_slot31{"CalcMod_Slot31_Triggered (0x931DE0)"};
ProbeCounter p_cm_slot38{"CalcMod_Slot38_OwnedProv (0x932EA0)"};
ProbeCounter p_trade_mon{"TradeMgr_Monthly (0xB4BA90)"};
ProbeCounter p_trade_pwr{"TradeNode_Power (0xB51500)"};
ProbeCounter p_trade_val{"TradeNode_Value (0xB52160)"};
ProbeCounter p_prov_dev{"Prov_GetDevelopment (0xA0D180)"};
ProbeCounter p_prov_unrest{"Prov_GetUnrest (0xA07320)"};

ProbeCounter p_map_3d{"Map_Render3D (0x10A59A0)"};
ProbeCounter p_map_text{"MapText_Render (0x13F9520)"};
ProbeCounter p_render_2d{"Render2D_Pass1 (0x14DD010)"};
ProbeCounter p_outliner{"Outliner_Update (0x128CD30)"};
ProbeCounter p_mapmode_tex{"MapModeTex_Regen (0x10A8C30)"};
ProbeCounter p_dx9_present{"GfxDX9_Present (0x16D4DB0)"};
ProbeCounter p_load_tex{"Startup_LoadTexture (0x16C2980)"};
ProbeCounter p_load_bmp{"Startup_LoadBitmap (0x88FCF0)"};
ProbeCounter p_map_init{"Startup_PdxMapInit (0x12DB850)"};
ProbeCounter p_flag_init{"Startup_FlagTexInit (0x10C7280)"};

ProbeCounter p_map_updtex{"Map3D_UpdateTex (0x10A9BE0)"};
ProbeCounter p_pdxmap_rend{"Map3D_PdxMapRend (0x12DB0C0)"};
ProbeCounter p_pdx_passA{"Map3D_PassA_Terr (0x12E9130)"};
ProbeCounter p_pdx_passB{"Map3D_PassB_Wat  (0x12E6890)"};
ProbeCounter p_pdx_passC{"Map3D_PassC_Riv  (0x12E0E40)"};
ProbeCounter p_pdx_passD{"Map3D_PassD_Brd  (0x12E6FC0)"};
ProbeCounter p_pdx_passE{"Map3D_PassE_FoW  (0x12DF4A0)"};
ProbeCounter p_pdx_passF{"Map3D_PassF_Shd  (0x12DDDA0)"};
ProbeCounter p_map_icons{"Map3D_IconsUnits (0x0FD7880)"};

ProbeCounter p_d_wars{"DailySub_WarsPeace (0x0759640)"};
ProbeCounter p_d_cpar1{"DailySub_CtryPar1  (0x077F340)"};
ProbeCounter p_d_cpar2{"DailySub_CtryPar2  (0x077F7F0)"};
ProbeCounter p_d_cser{"DailySub_CtrySer   (0x075B0D0)"};
ProbeCounter p_d_prov{"DailySub_ProvAll   (0x075B2D0)"};
ProbeCounter p_d_aipar{"DailySub_AI_Par    (0x075B4B0)"};
ProbeCounter p_d_weath{"DailySub_Weather   (0x0ACFAE0)"};
ProbeCounter p_d_umove{"DailySub_UnitMove  (0x01D0E20)"};
ProbeCounter p_m_tgood{"Month_TradeGoods   (0x0D359A0)"};
ProbeCounter p_m_ppar{"Month_ProvPar      (0x0780880)"};
ProbeCounter p_m_pser{"Month_ProvSerial   (0x09F35C0)"};
ProbeCounter p_m_cpar1{"Month_CtryPar1_CB  (0x077E9E0)"};
ProbeCounter p_m_cpar2{"Month_CtryPar2     (0x077EE90)"};
ProbeCounter p_m_par3{"Month_Par3         (0x0780D30)"};
ProbeCounter p_m_314e{"Month_314E70       (0x0314E70)"};
ProbeCounter p_m_a1e5{"Month_A1E5F0       (0x0A1E5F0)"};
ProbeCounter p_m_aiser{"Month_AI_Serial    (0x009C0A0)"};
ProbeCounter p_y_sub{"YearlySub          (0x075E260)"};

ProbeCounter p_cs_trigevt{"CtrySer_TrigEvent  (0x06F4F40)"};
ProbeCounter p_cs_estates{"CtrySer_UpdEstates (0x037C730)"};
ProbeCounter p_cs_rebel{"CtrySer_RebelDaily (0x0A980D0)"};
ProbeCounter p_cs_cached{"CtrySer_CachedData (0x093CA70)"};
ProbeCounter p_cs_naval{"CtrySer_NavalTrade (0x03D00C0)"};
ProbeCounter p_cs_trdclr{"CtrySer_TrdRtClr   (0x02EE070)"};
ProbeCounter p_cs_aibudg{"CtrySer_AiBudget   (0x018E7F0)"};
ProbeCounter p_pr_serial{"ProvAll_DailySer   (0x09F52E0)"};
ProbeCounter p_pr_trdpwr{"ProvAll_TradePower (0x0A21650)"};
ProbeCounter p_mp_inst{"Month_InstSpread   (0x0854740)"};
ProbeCounter p_mp_rebel{"Month_RebelFac     (0x0A255D0)"};
ProbeCounter p_mp_tgood{"Month_TradeGoodSz  (0x0A13FD0)"};
ProbeCounter p_ai_forgn{"AI_ForeignMinister (0x013D4C0)"};
ProbeCounter p_ai_econ{"AI_Econ15d         (0x00BA2B0)"};
ProbeCounter p_ai_mil{"AI_Mil15d          (0x00B3450)"};

// Zone 2D: MonCtrySer (0x2F36C0, 8.36s = 62% of MonthlySub) Sub-Phase MRI
ProbeCounter p_mc_rel{"MonCtry_RelA6BEE0  (0x0A6BEE0)"};
ProbeCounter p_mc_trd{"MonCtry_Trade3E1E  (0x03E1EC0)"};
ProbeCounter p_mc_dip{"MonCtry_DipA675B0  (0x0A675B0)"};
ProbeCounter p_mc_rul{"MonCtry_Ruler3DE5  (0x03DE510)"};
ProbeCounter p_mc_384{"MonCtry_384A60     (0x0384A60)"};
ProbeCounter p_mc_tmd{"MonCtry_TrigMod    (0x02EC1D0)"};
ProbeCounter p_mc_cor{"MonCtry_CoreDecay  (0x0302EE0)"};
ProbeCounter p_mc_pap{"MonCtry_Papal      (0x0361E10)"};
ProbeCounter p_mc_865{"MonCtry_865190     (0x0865190)"};
ProbeCounter p_mc_gld{"MonCtry_GoldInfl   (0x033A620)"};
ProbeCounter p_mc_trb{"MonCtry_Tribute    (0x0B1BEF0)"};
ProbeCounter p_mc_hre{"MonCtry_HRE        (0x0703590)"};
ProbeCounter p_mc_mrc{"MonCtry_Mercs      (0x04109F0)"};
ProbeCounter p_mc_fac{"MonCtry_Factions   (0x037B300)"};
ProbeCounter p_mc_sta{"MonCtry_States     (0x0ABBF00)"};

using FnReg4          = uint64_t(__fastcall*)(void*, void*, void*, void*);
using FnReg8          = uint64_t(__fastcall*)(void*, void*, void*, void*, void*, void*, void*, void*);
using FnCalcPath      = uint64_t(__fastcall*)(void*, void*, void*, void*, void*, void*, void*, void*);
using FnCanPass       = uint64_t(__fastcall*)(void*, void*, void*, void*, void*, void*, void*);
using FnCheckZoc      = uint64_t(__fastcall*)(void*, void*, void*, void*, void*);
using FnHasMilAccess  = uint64_t(__fastcall*)(const void*, uint64_t, uint8_t, uint8_t, void*);
using FnGetFortLevel  = uint64_t(__fastcall*)(const void*, void*, void*);
using FnUpdateBorder  = uint64_t(__fastcall*)(void*, uint8_t);
using FnTbbAi         = uint64_t(__fastcall*)(void*, void*);

using FnVoid1         = uint64_t(__fastcall*)(void*);
using FnProvGetDev    = uint64_t(__fastcall*)(void*, void*, uint8_t, uint8_t, void*);
using FnProvGetUnrest = uint64_t(__fastcall*)(void*, void*, const void*);

using FnMapRender3D   = uint64_t(__fastcall*)(void*, void*, void*, float, uint8_t);
using FnMapText       = uint64_t(__fastcall*)(void*, void*, void*, void*);
using FnMapModeTex    = uint64_t(__fastcall*)(void*, int32_t, int32_t);
using FnDx9Present    = uint64_t(__fastcall*)(void*);
using FnLoadTex       = uint64_t(__fastcall*)(void*, const void*, void*, void*, int32_t);
using FnLoadBmp       = uint64_t(__fastcall*)(void*, const void*, uint8_t);
using FnMapInit       = uint64_t(__fastcall*)(void*, uint8_t, uint8_t);
using FnFlagInit      = uint64_t(__fastcall*)(void*, void*, void*, void*, uint8_t);
using FnMapUpdTex     = uint64_t(__fastcall*)(void*, void*, void*);
using FnPdxMapRend    = uint64_t(__fastcall*)(void*, void*, void*, float, float, float, void*, uint8_t);
using FnPdxPassA      = uint64_t(__fastcall*)(void*, void*, void*, float, uint32_t, void*, uint8_t, uint32_t);
using FnPdxPassB      = uint64_t(__fastcall*)(void*, void*, void*, uint32_t, float, void*, uint8_t, uint32_t);
using FnPdxPassC      = uint64_t(__fastcall*)(void*, void*, void*, float, void*);
using FnPdxPassD      = uint64_t(__fastcall*)(void*, void*, void*, float, void*, uint32_t);
using FnPdxPassE      = uint64_t(__fastcall*)(void*, void*, void*, void*, void*);
using FnPdxPassF      = uint64_t(__fastcall*)(void*, void*, void*, float, void*, uint8_t);
using FnMapIcons      = uint64_t(__fastcall*)(void*, void*, void*, void*, void*, void*, float, float, float, float, void*, void*);

FnCalcPath      o_calc_path = nullptr;
FnCanPass       o_can_pass = nullptr;
FnCheckZoc      o_zoc_access = nullptr;
FnHasMilAccess  o_mil_access = nullptr;
FnGetFortLevel  o_fort_level = nullptr;
FnUpdateBorder  o_border_dist = nullptr;
FnTbbAi         o_tbb_ai = nullptr;

FnVoid1         o_cm_pass2 = nullptr;
FnVoid1         o_cm_slot18 = nullptr;
FnVoid1         o_cm_slot28 = nullptr;
FnVoid1         o_cm_slot31 = nullptr;
FnVoid1         o_cm_slot38 = nullptr;
FnVoid1         o_trade_mon = nullptr;
FnVoid1         o_trade_pwr = nullptr;
FnVoid1         o_trade_val = nullptr;
FnProvGetDev    o_prov_dev = nullptr;
FnProvGetUnrest o_prov_unrest = nullptr;

FnMapRender3D   o_map_3d = nullptr;
FnMapText       o_map_text = nullptr;
FnVoid1         o_render_2d = nullptr;
FnVoid1         o_outliner = nullptr;
FnMapModeTex    o_mapmode_tex = nullptr;
FnDx9Present    o_dx9_present = nullptr;
FnLoadTex       o_load_tex = nullptr;
FnLoadBmp       o_load_bmp = nullptr;
FnMapInit       o_map_init = nullptr;
FnFlagInit      o_flag_init = nullptr;
FnMapUpdTex     o_map_updtex = nullptr;
FnPdxMapRend    o_pdxmap_rend = nullptr;
FnPdxPassA      o_pdx_passA = nullptr;
FnPdxPassB      o_pdx_passB = nullptr;
FnPdxPassC      o_pdx_passC = nullptr;
FnPdxPassD      o_pdx_passD = nullptr;
FnPdxPassE      o_pdx_passE = nullptr;
FnPdxPassF      o_pdx_passF = nullptr;
FnMapIcons      o_map_icons = nullptr;

FnReg4          o_d_wars = nullptr;
FnReg4          o_d_cpar1 = nullptr;
FnReg4          o_d_cpar2 = nullptr;
FnReg4          o_d_cser = nullptr;
FnReg4          o_d_prov = nullptr;
FnReg4          o_d_aipar = nullptr;
FnReg4          o_d_weath = nullptr;
FnReg4          o_d_umove = nullptr;
FnReg4          o_m_tgood = nullptr;
FnReg4          o_m_ppar = nullptr;
FnReg4          o_m_pser = nullptr;
FnReg4          o_m_cpar1 = nullptr;
FnReg4          o_m_cpar2 = nullptr;
FnReg4          o_m_par3 = nullptr;
FnReg4          o_m_314e = nullptr;
FnReg4          o_m_a1e5 = nullptr;
FnReg4          o_m_aiser = nullptr;
FnReg4          o_y_sub = nullptr;

FnReg8          o_cs_trigevt = nullptr;
FnReg8          o_cs_estates = nullptr;
FnReg8          o_cs_rebel = nullptr;
FnReg8          o_cs_cached = nullptr;
FnReg8          o_cs_naval = nullptr;
FnReg8          o_cs_trdclr = nullptr;
FnReg8          o_cs_aibudg = nullptr;
FnReg8          o_pr_serial = nullptr;
FnReg8          o_pr_trdpwr = nullptr;
FnReg8          o_mp_inst = nullptr;
FnReg8          o_mp_rebel = nullptr;
FnReg8          o_mp_tgood = nullptr;
FnReg8          o_ai_forgn = nullptr;
FnReg8          o_ai_econ = nullptr;
FnReg8          o_ai_mil = nullptr;

FnReg8          o_mc_rel = nullptr;
FnReg8          o_mc_trd = nullptr;
FnReg8          o_mc_dip = nullptr;
FnReg8          o_mc_rul = nullptr;
FnReg8          o_mc_384 = nullptr;
FnReg8          o_mc_tmd = nullptr;
FnReg8          o_mc_cor = nullptr;
FnReg8          o_mc_pap = nullptr;
FnReg8          o_mc_865 = nullptr;
FnReg8          o_mc_gld = nullptr;
FnReg8          o_mc_trb = nullptr;
FnReg8          o_mc_hre = nullptr;
FnReg8          o_mc_mrc = nullptr;
FnReg8          o_mc_fac = nullptr;
FnReg8          o_mc_sta = nullptr;

uint64_t __fastcall P_CalcPath(void* self, void* unit, void* start_p, void* end_p,
                               void* out_path, void* cfg, void* unk, void* vis_out) {
    int64_t t0 = QpcNow();
    uint64_t r = o_calc_path(self, unit, start_p, end_p, out_path, cfg, unk, vis_out);
    p_calc_path.Record(QpcNow() - t0);

    if (out_path == nullptr) {
        p_calc_path.aux2.fetch_add(1u, std::memory_order_relaxed);
    }
    if (self && start_p && end_p) {
        uint64_t vt = *reinterpret_cast<const uint64_t*>(self);
        uint32_t sid = *reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(start_p) + 0x20);
        uint32_t eid = *reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(end_p) + 0x20);
        uint64_t own = unit ? (*reinterpret_cast<const uint64_t*>(reinterpret_cast<const uint8_t*>(unit) + 0xD0) >> 32) : 0ULL;
        uint64_t key = (vt & 0xFFFFULL) ^ (own << 16) ^ (static_cast<uint64_t>(sid) << 32) ^ (static_cast<uint64_t>(eid) << 48);
        thread_local TlsRepeatSet tl_cp{};
        if (tl_cp.CheckAndInsert(g_day_epoch.load(std::memory_order_relaxed), key)) {
            p_calc_path.aux1.fetch_add(1u, std::memory_order_relaxed);
        }
    }
    return r;
}

uint64_t __fastcall P_CanPass(void* a1, void* a2, void* a3, void* a4, void* a5, void* a6, void* a7) {
    int64_t t0 = QpcNow();
    uint64_t r = o_can_pass(a1, a2, a3, a4, a5, a6, a7);
    p_can_pass.Record(QpcNow() - t0);
    if ((r & 0xFFu) == 0) p_can_pass.aux1.fetch_add(1u, std::memory_order_relaxed);
    return r;
}

uint64_t __fastcall P_CheckZoc(void* a1, void* a2, void* a3, void* a4, void* a5) {
    int64_t t0 = QpcNow();
    uint64_t r = o_zoc_access(a1, a2, a3, a4, a5);
    p_zoc_access.Record(QpcNow() - t0);
    if ((r & 0xFFu) == 0) p_zoc_access.aux1.fetch_add(1u, std::memory_order_relaxed);
    return r;
}

uint64_t __fastcall P_HasMilAccess(const void* taker, uint64_t giver_tag, uint8_t chk_cond, uint8_t chk_alt, void* desc) {
    int64_t t0 = QpcNow();
    uint64_t r = o_mil_access(taker, giver_tag, chk_cond, chk_alt, desc);
    p_mil_access.Record(QpcNow() - t0);

    if (taker && desc == nullptr) {
        const auto* tb = reinterpret_cast<const uint8_t*>(taker);
        if (tb[0x289B] != 0) p_mil_access.aux2.fetch_add(1u, std::memory_order_relaxed);
        uint16_t tid = *reinterpret_cast<const uint16_t*>(tb + 0x24);
        uint16_t gid = static_cast<uint16_t>(giver_tag >> 32);
        uint64_t key = (static_cast<uint64_t>(tid) << 32) | (static_cast<uint64_t>(gid) << 16) |
                       ((chk_cond ? 1u : 0u) << 1) | (chk_alt ? 1u : 0u);
        thread_local TlsRepeatSet tl_ma{};
        if (tl_ma.CheckAndInsert(g_day_epoch.load(std::memory_order_relaxed), key)) {
            p_mil_access.aux1.fetch_add(1u, std::memory_order_relaxed);
        }
    }
    return r;
}

uint64_t __fastcall P_GetFortLevel(const void* prov, void* out, void* desc) {
    int64_t t0 = QpcNow();
    uint64_t r = o_fort_level(prov, out, desc);
    p_fort_level.Record(QpcNow() - t0);
    if (prov && desc == nullptr) {
        uint64_t key = reinterpret_cast<uintptr_t>(prov);
        thread_local TlsRepeatSet tl_fl{};
        if (tl_fl.CheckAndInsert(g_day_epoch.load(std::memory_order_relaxed), key)) {
            p_fort_level.aux1.fetch_add(1u, std::memory_order_relaxed);
        }
    }
    return r;
}

uint64_t __fastcall P_UpdateBorder(void* ctry, uint8_t force) {
    int64_t t0 = QpcNow();
    uint64_t r = o_border_dist(ctry, force);
    p_border_dist.Record(QpcNow() - t0);
    return r;
}

uint64_t __fastcall P_TbbAi(void* list, void* ctx) {
    int64_t t0 = QpcNow();
    uint64_t r = o_tbb_ai(list, ctx);
    p_tbb_ai.Record(QpcNow() - t0);
    return r;
}

uint64_t __fastcall P_CmPass2(void* x)  { int64_t t0 = QpcNow(); uint64_t r = o_cm_pass2(x);  p_cm_pass2.Record(QpcNow() - t0);  return r; }
uint64_t __fastcall P_CmSlot18(void* x) { int64_t t0 = QpcNow(); uint64_t r = o_cm_slot18(x); p_cm_slot18.Record(QpcNow() - t0); return r; }
uint64_t __fastcall P_CmSlot28(void* x) { int64_t t0 = QpcNow(); uint64_t r = o_cm_slot28(x); p_cm_slot28.Record(QpcNow() - t0); return r; }
uint64_t __fastcall P_CmSlot31(void* x) { int64_t t0 = QpcNow(); uint64_t r = o_cm_slot31(x); p_cm_slot31.Record(QpcNow() - t0); return r; }
uint64_t __fastcall P_CmSlot38(void* x) { int64_t t0 = QpcNow(); uint64_t r = o_cm_slot38(x); p_cm_slot38.Record(QpcNow() - t0); return r; }
uint64_t __fastcall P_TradeMon(void* x) { int64_t t0 = QpcNow(); uint64_t r = o_trade_mon(x); p_trade_mon.Record(QpcNow() - t0); return r; }
uint64_t __fastcall P_TradePwr(void* x) { int64_t t0 = QpcNow(); uint64_t r = o_trade_pwr(x); p_trade_pwr.Record(QpcNow() - t0); return r; }
uint64_t __fastcall P_TradeVal(void* x) { int64_t t0 = QpcNow(); uint64_t r = o_trade_val(x); p_trade_val.Record(QpcNow() - t0); return r; }

uint64_t __fastcall P_ProvGetDev(void* prov, void* out, uint8_t bBase, uint8_t bMod, void* tip) {
    int64_t t0 = QpcNow();
    uint64_t r = o_prov_dev(prov, out, bBase, bMod, tip);
    p_prov_dev.Record(QpcNow() - t0);
    if (tip == nullptr && bBase == 0 && bMod != 0) {
        p_prov_dev.aux1.fetch_add(1u, std::memory_order_relaxed);
    }
    return r;
}

uint64_t __fastcall P_ProvGetUnrest(void* prov, void* out, const void* pVal) {
    int64_t t0 = QpcNow();
    uint64_t r = o_prov_unrest(prov, out, pVal);
    p_prov_unrest.Record(QpcNow() - t0);
    thread_local void* tl_last_prov = nullptr;
    thread_local const void* tl_last_pval = nullptr;
    if (prov && prov == tl_last_prov && pVal == tl_last_pval) {
        p_prov_unrest.aux1.fetch_add(1u, std::memory_order_relaxed);
    }
    tl_last_prov = prov;
    tl_last_pval = pVal;
    return r;
}

uint64_t __fastcall P_Map3D(void* a1, void* a2, void* a3, float dt, uint8_t f) {
    int64_t t0 = QpcNow();
    uint64_t r = o_map_3d(a1, a2, a3, dt, f);
    p_map_3d.Record(QpcNow() - t0);
    return r;
}
uint64_t __fastcall P_MapText(void* a1, void* a2, void* a3, void* a4) {
    int64_t t0 = QpcNow();
    uint64_t r = o_map_text(a1, a2, a3, a4);
    p_map_text.Record(QpcNow() - t0);
    return r;
}
uint64_t __fastcall P_Render2D(void* gfx) {
    int64_t t0 = QpcNow();
    uint64_t r = o_render_2d(gfx);
    p_render_2d.Record(QpcNow() - t0);
    if (g_eu4_base) {
        uint32_t wcnt = *reinterpret_cast<const uint32_t*>(g_eu4_base + eu4::RVA_g_2dWidgetDrawCount);
        p_render_2d.aux2.fetch_add(wcnt, std::memory_order_relaxed);
    }
    return r;
}
uint64_t __fastcall P_Outliner(void* x) {
    int64_t t0 = QpcNow();
    uint64_t r = o_outliner(x);
    p_outliner.Record(QpcNow() - t0);
    return r;
}
uint64_t __fastcall P_MapModeTex(void* m, int32_t mode, int32_t sub) {
    int64_t t0 = QpcNow();
    uint64_t r = o_mapmode_tex(m, mode, sub);
    p_mapmode_tex.Record(QpcNow() - t0);
    return r;
}
uint64_t __fastcall P_Dx9Present(void* dev) {
    int64_t t0 = QpcNow();
    uint64_t r = o_dx9_present(dev);
    int64_t t1 = QpcNow();
    p_dx9_present.Record(t1 - t0);

    // Periodic 30-second live snapshot so Alt+F4 never loses probe data!
    int64_t prev = g_last_dump_qpc.load(std::memory_order_relaxed);
    if (prev == 0 || static_cast<double>(t1 - prev) * g_qpc_to_ms >= 30000.0) {
        if (g_last_dump_qpc.compare_exchange_strong(prev, t1, std::memory_order_acq_rel)) {
            DumpDeepProbeReport("periodic_30s");
        }
    }
    return r;
}
uint64_t __fastcall P_LoadTex(void* a1, const void* a2, void* a3, void* a4, int32_t flags) {
    int64_t t0 = QpcNow();
    uint64_t r = o_load_tex(a1, a2, a3, a4, flags);
    p_load_tex.Record(QpcNow() - t0);
    return r;
}
uint64_t __fastcall P_LoadBmp(void* a1, const void* a2, uint8_t f) {
    int64_t t0 = QpcNow();
    uint64_t r = o_load_bmp(a1, a2, f);
    p_load_bmp.Record(QpcNow() - t0);
    return r;
}
uint64_t __fastcall P_MapInit(void* a1, uint8_t a2, uint8_t a3) {
    int64_t t0 = QpcNow();
    uint64_t r = o_map_init(a1, a2, a3);
    p_map_init.Record(QpcNow() - t0);
    return r;
}
uint64_t __fastcall P_FlagInit(void* a1, void* a2, void* a3, void* a4, uint8_t a5) {
    int64_t t0 = QpcNow();
    uint64_t r = o_flag_init(a1, a2, a3, a4, a5);
    p_flag_init.Record(QpcNow() - t0);
    return r;
}
uint64_t __fastcall P_MapUpdTex(void* a1, void* a2, void* a3) {
    int64_t t0 = QpcNow(); uint64_t r = o_map_updtex(a1, a2, a3); p_map_updtex.Record(QpcNow() - t0); return r;
}
uint64_t __fastcall P_PdxMapRend(void* a1, void* a2, void* a3, float a4, float a5, float a6, void* a7, uint8_t a8) {
    int64_t t0 = QpcNow(); uint64_t r = o_pdxmap_rend(a1, a2, a3, a4, a5, a6, a7, a8); p_pdxmap_rend.Record(QpcNow() - t0); return r;
}
uint64_t __fastcall P_PdxPassA(void* a1, void* a2, void* a3, float a4, uint32_t a5, void* a6, uint8_t a7, uint32_t a8) {
    int64_t t0 = QpcNow(); uint64_t r = o_pdx_passA(a1, a2, a3, a4, a5, a6, a7, a8); p_pdx_passA.Record(QpcNow() - t0); return r;
}
uint64_t __fastcall P_PdxPassB(void* a1, void* a2, void* a3, uint32_t a4, float a5, void* a6, uint8_t a7, uint32_t a8) {
    int64_t t0 = QpcNow(); uint64_t r = o_pdx_passB(a1, a2, a3, a4, a5, a6, a7, a8); p_pdx_passB.Record(QpcNow() - t0); return r;
}
uint64_t __fastcall P_PdxPassC(void* a1, void* a2, void* a3, float a4, void* a5) {
    int64_t t0 = QpcNow(); uint64_t r = o_pdx_passC(a1, a2, a3, a4, a5); p_pdx_passC.Record(QpcNow() - t0); return r;
}
uint64_t __fastcall P_PdxPassD(void* a1, void* a2, void* a3, float a4, void* a5, uint32_t a6) {
    int64_t t0 = QpcNow(); uint64_t r = o_pdx_passD(a1, a2, a3, a4, a5, a6); p_pdx_passD.Record(QpcNow() - t0); return r;
}
uint64_t __fastcall P_PdxPassE(void* a1, void* a2, void* a3, void* a4, void* a5) {
    int64_t t0 = QpcNow(); uint64_t r = o_pdx_passE(a1, a2, a3, a4, a5); p_pdx_passE.Record(QpcNow() - t0); return r;
}
uint64_t __fastcall P_PdxPassF(void* a1, void* a2, void* a3, float a4, void* a5, uint8_t a6) {
    int64_t t0 = QpcNow(); uint64_t r = o_pdx_passF(a1, a2, a3, a4, a5, a6); p_pdx_passF.Record(QpcNow() - t0); return r;
}
uint64_t __fastcall P_MapIcons(void* a1, void* a2, void* a3, void* a4, void* a5, void* a6,
                               float a7, float a8, float a9, float a10, void* a11, void* a12) {
    int64_t t0 = QpcNow(); uint64_t r = o_map_icons(a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12); p_map_icons.Record(QpcNow() - t0); return r;
}

template <ProbeCounter* Counter, FnReg4* Orig>
uint64_t __fastcall P_Phase4(void* a1, void* a2, void* a3, void* a4) {
    int64_t t0 = QpcNow();
    uint64_t r = (*Orig)(a1, a2, a3, a4);
    Counter->Record(QpcNow() - t0);
    return r;
}

template <ProbeCounter* Counter, FnReg8* Orig>
uint64_t __fastcall P_Phase8(void* a1, void* a2, void* a3, void* a4,
                             void* a5, void* a6, void* a7, void* a8) {
    int64_t t0 = QpcNow();
    uint64_t r = (*Orig)(a1, a2, a3, a4, a5, a6, a7, a8);
    Counter->Record(QpcNow() - t0);
    return r;
}

template <typename FnPtr>
bool InstallProbe(const eu4::HookSpec& sp, FnPtr detour, FnPtr* out_orig,
                  int& attempted, int& installed, int& skipped_active) {
    ++attempted;
    if (!g_eu4_base || sp.rva == 0 || sp.near_len < 5) return false;
    if (!perf_hook::CheckPrologue(g_eu4_base + sp.rva, sp.prologue, sp.len)) {
        ++skipped_active;
        return false;
    }
    if (perf_hook::InstallHookNear5(
            sp.name, g_eu4_base + sp.rva, sp.prologue, sp.len, sp.near_len,
            reinterpret_cast<void*>(detour), reinterpret_cast<void**>(out_orig))) {
        ++installed;
        return true;
    }
    return false;
}

void PrintCounter(FILE* f, const ProbeCounter& c, const char* aux_desc = nullptr) {
    uint64_t n = c.calls.load(std::memory_order_relaxed);
    double sum_ms = static_cast<double>(c.qpc_sum.load(std::memory_order_relaxed)) * g_qpc_to_ms;
    double max_ms = static_cast<double>(c.qpc_max.load(std::memory_order_relaxed)) * g_qpc_to_ms;
    double avg_us = (n > 0) ? (sum_ms * 1000.0 / static_cast<double>(n)) : 0.0;
    uint64_t a1 = c.aux1.load(std::memory_order_relaxed);
    uint64_t a2 = c.aux2.load(std::memory_order_relaxed);
    fprintf(f, "  %-34s | calls=%9llu | sum=%9.2f ms | avg=%8.2f us | max=%7.2f ms",
            c.name, static_cast<unsigned long long>(n), sum_ms, avg_us, max_ms);
    if (aux_desc && n > 0) {
        fprintf(f, " | %s: a1=%llu (%.1f%%), a2=%llu (%.1f%%)",
                aux_desc,
                static_cast<unsigned long long>(a1), 100.0 * static_cast<double>(a1) / static_cast<double>(n),
                static_cast<unsigned long long>(a2), 100.0 * static_cast<double>(a2) / static_cast<double>(n));
    }
    fprintf(f, "\n");
}

} // namespace

void NotifyDeepProbeDayTick() {
    g_day_epoch.fetch_add(1u, std::memory_order_relaxed);
    if (g_active && g_qpc_to_ms > 0.0) {
        int64_t now = QpcNow();
        int64_t prev = g_last_dump_qpc.load(std::memory_order_relaxed);
        if (prev == 0 || static_cast<double>(now - prev) * g_qpc_to_ms >= 30000.0) {
            if (g_last_dump_qpc.compare_exchange_strong(prev, now, std::memory_order_acq_rel)) {
                DumpDeepProbeReport("periodic_30s");
            }
        }
    }
}

bool InitDeepProbes(uintptr_t eu4_base, const DeepProbeConfig& cfg) {
    g_cfg = cfg;
    g_eu4_base = eu4_base;
    if (!cfg.enabled || !eu4_base) return false;

    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    g_qpc_to_ms = (freq.QuadPart > 0) ? (1000.0 / static_cast<double>(freq.QuadPart)) : 0.0;

    int attempted = 0;
    int installed = 0;
    int skipped_active = 0;
    auto add_probe = [&](const eu4::HookSpec& sp, auto detour, auto* out_orig) {
        InstallProbe(sp, detour, out_orig, attempted, installed, skipped_active);
    };

    if (cfg.probe_path_zoc) {
        add_probe(eu4::kProbeCalcPath,         &P_CalcPath,     &o_calc_path);
        add_probe(eu4::kProbeCanPassFull,      &P_CanPass,      &o_can_pass);
        add_probe(eu4::kProbeCheckZocAccess,   &P_CheckZoc,     &o_zoc_access);
        add_probe(eu4::kProbeHasMilAccess,     &P_HasMilAccess, &o_mil_access);
        add_probe(eu4::kProbeGetFortLevel,     &P_GetFortLevel, &o_fort_level);
        add_probe(eu4::kProbeUpdateBorderDist, &P_UpdateBorder, &o_border_dist);
        add_probe(eu4::kProbeTbbAiDispatch,    &P_TbbAi,        &o_tbb_ai);
    }
    if (cfg.probe_sim_calcmod) {
        add_probe(eu4::kProbeCalcModPass2,  &P_CmPass2,       &o_cm_pass2);
        add_probe(eu4::kProbeCalcModSlot18, &P_CmSlot18,      &o_cm_slot18);
        add_probe(eu4::kProbeCalcModSlot28, &P_CmSlot28,      &o_cm_slot28);
        add_probe(eu4::kProbeCalcModSlot31, &P_CmSlot31,      &o_cm_slot31);
        add_probe(eu4::kProbeCalcModSlot38, &P_CmSlot38,      &o_cm_slot38);
        add_probe(eu4::kProbeTradeMonthly,  &P_TradeMon,      &o_trade_mon);
        add_probe(eu4::kProbeTradePower,    &P_TradePwr,      &o_trade_pwr);
        add_probe(eu4::kProbeTradeValue,    &P_TradeVal,      &o_trade_val);
        add_probe(eu4::kProbeProvGetDev,    &P_ProvGetDev,    &o_prov_dev);
        add_probe(eu4::kProbeProvGetUnrest, &P_ProvGetUnrest, &o_prov_unrest);
        add_probe(eu4::kProbeDailyWarsPeace,  &P_Phase4<&p_d_wars,  &o_d_wars>,  &o_d_wars);
        add_probe(eu4::kProbeDailyCtryPar1,   &P_Phase4<&p_d_cpar1, &o_d_cpar1>, &o_d_cpar1);
        add_probe(eu4::kProbeDailyCtryPar2,   &P_Phase4<&p_d_cpar2, &o_d_cpar2>, &o_d_cpar2);
        add_probe(eu4::kProbeDailyCtrySerial, &P_Phase4<&p_d_cser,  &o_d_cser>,  &o_d_cser);
        add_probe(eu4::kProbeDailyProvAll,    &P_Phase4<&p_d_prov,  &o_d_prov>,  &o_d_prov);
        add_probe(eu4::kProbeDailyAiPar,      &P_Phase4<&p_d_aipar, &o_d_aipar>, &o_d_aipar);
        add_probe(eu4::kProbeDailyWeather,    &P_Phase4<&p_d_weath, &o_d_weath>, &o_d_weath);
        add_probe(eu4::kProbeDailyUnitMove,   &P_Phase4<&p_d_umove, &o_d_umove>, &o_d_umove);
        add_probe(eu4::kProbeMonthTradeGoods, &P_Phase4<&p_m_tgood, &o_m_tgood>, &o_m_tgood);
        add_probe(eu4::kProbeMonthProvPar,    &P_Phase4<&p_m_ppar,  &o_m_ppar>,  &o_m_ppar);
        add_probe(eu4::kProbeMonthProvSerial, &P_Phase4<&p_m_pser,  &o_m_pser>,  &o_m_pser);
        add_probe(eu4::kProbeMonthCtryPar1,   &P_Phase4<&p_m_cpar1, &o_m_cpar1>, &o_m_cpar1);
        add_probe(eu4::kProbeMonthCtryPar2,   &P_Phase4<&p_m_cpar2, &o_m_cpar2>, &o_m_cpar2);
        add_probe(eu4::kProbeMonthPar3,       &P_Phase4<&p_m_par3,  &o_m_par3>,  &o_m_par3);
        add_probe(eu4::kProbeMonth314E70,     &P_Phase4<&p_m_314e,  &o_m_314e>,  &o_m_314e);
        add_probe(eu4::kProbeMonthA1E5F0,     &P_Phase4<&p_m_a1e5,  &o_m_a1e5>,  &o_m_a1e5);
        add_probe(eu4::kProbeMonthAiSerial,   &P_Phase4<&p_m_aiser, &o_m_aiser>, &o_m_aiser);
        add_probe(eu4::kHookYearlySub,        &P_Phase4<&p_y_sub,   &o_y_sub>,   &o_y_sub);
        add_probe(eu4::kProbeCtryTrigEvent,   &P_Phase8<&p_cs_trigevt, &o_cs_trigevt>, &o_cs_trigevt);
        add_probe(eu4::kProbeCtryUpdEstates,  &P_Phase8<&p_cs_estates, &o_cs_estates>, &o_cs_estates);
        add_probe(eu4::kProbeCtryRebelDaily,  &P_Phase8<&p_cs_rebel,   &o_cs_rebel>,   &o_cs_rebel);
        add_probe(eu4::kProbeCtryCachedData,  &P_Phase8<&p_cs_cached,  &o_cs_cached>,  &o_cs_cached);
        add_probe(eu4::kProbeCtryNavalTrade,  &P_Phase8<&p_cs_naval,   &o_cs_naval>,   &o_cs_naval);
        add_probe(eu4::kProbeCtryTrdRouteClr, &P_Phase8<&p_cs_trdclr,  &o_cs_trdclr>,  &o_cs_trdclr);
        add_probe(eu4::kProbeCtryAiBudget,    &P_Phase8<&p_cs_aibudg,  &o_cs_aibudg>,  &o_cs_aibudg);
        add_probe(eu4::kProbeMonthInstSpread, &P_Phase8<&p_mp_inst,    &o_mp_inst>,    &o_mp_inst);
        add_probe(eu4::kProbeMonthRebelFac,   &P_Phase8<&p_mp_rebel,   &o_mp_rebel>,   &o_mp_rebel);
        add_probe(eu4::kProbeAiForeignMin,    &P_Phase8<&p_ai_forgn,   &o_ai_forgn>,   &o_ai_forgn);
        add_probe(eu4::kProbeAiEcon15d,       &P_Phase8<&p_ai_econ,    &o_ai_econ>,    &o_ai_econ);
        add_probe(eu4::kProbeAiMil15d,        &P_Phase8<&p_ai_mil,     &o_ai_mil>,     &o_ai_mil);
        add_probe(eu4::kProbeMonRelA6BEE0,    &P_Phase8<&p_mc_rel,     &o_mc_rel>,     &o_mc_rel);
        add_probe(eu4::kProbeMonTrade3E1EC0,  &P_Phase8<&p_mc_trd,     &o_mc_trd>,     &o_mc_trd);
        add_probe(eu4::kProbeMonDipA675B0,    &P_Phase8<&p_mc_dip,     &o_mc_dip>,     &o_mc_dip);
        add_probe(eu4::kProbeMonRuler3DE510,  &P_Phase8<&p_mc_rul,     &o_mc_rul>,     &o_mc_rul);
        add_probe(eu4::kProbeMon384A60,       &P_Phase8<&p_mc_384,     &o_mc_384>,     &o_mc_384);
        add_probe(eu4::kProbeMonTrigMod,      &P_Phase8<&p_mc_tmd,     &o_mc_tmd>,     &o_mc_tmd);
        add_probe(eu4::kProbeMonCoreDecay,    &P_Phase8<&p_mc_cor,     &o_mc_cor>,     &o_mc_cor);
        add_probe(eu4::kProbeMonPapal,        &P_Phase8<&p_mc_pap,     &o_mc_pap>,     &o_mc_pap);
        add_probe(eu4::kProbeMon865190,       &P_Phase8<&p_mc_865,     &o_mc_865>,     &o_mc_865);
        add_probe(eu4::kProbeMonGoldInfl,     &P_Phase8<&p_mc_gld,     &o_mc_gld>,     &o_mc_gld);
        add_probe(eu4::kProbeMonTribute,      &P_Phase8<&p_mc_trb,     &o_mc_trb>,     &o_mc_trb);
        add_probe(eu4::kProbeMonHRE,          &P_Phase8<&p_mc_hre,     &o_mc_hre>,     &o_mc_hre);
        add_probe(eu4::kProbeMonMercs,        &P_Phase8<&p_mc_mrc,     &o_mc_mrc>,     &o_mc_mrc);
        add_probe(eu4::kProbeMonFactions,     &P_Phase8<&p_mc_fac,     &o_mc_fac>,     &o_mc_fac);
        add_probe(eu4::kProbeMonStates,       &P_Phase8<&p_mc_sta,     &o_mc_sta>,     &o_mc_sta);
    }
    if (cfg.probe_render_ui) {
        add_probe(eu4::kProbeMapRender3D,    &P_Map3D,      &o_map_3d);
        add_probe(eu4::kProbeMapTextRender,  &P_MapText,    &o_map_text);
        add_probe(eu4::kProbeRender2DPass1,  &P_Render2D,   &o_render_2d);
        add_probe(eu4::kProbeOutlinerUpdate, &P_Outliner,   &o_outliner);
        add_probe(eu4::kProbeMapModeTex,     &P_MapModeTex, &o_mapmode_tex);
        add_probe(eu4::kProbeDx9Present,     &P_Dx9Present, &o_dx9_present);
        add_probe(eu4::kProbeLoadTexture,    &P_LoadTex,    &o_load_tex);
        add_probe(eu4::kProbeLoadBitmap,     &P_LoadBmp,    &o_load_bmp);
        add_probe(eu4::kProbePdxMapInit,     &P_MapInit,    &o_map_init);
        add_probe(eu4::kProbeFlagTexInit,    &P_FlagInit,   &o_flag_init);
        add_probe(eu4::kProbeMapUpdateTex,   &P_MapUpdTex,  &o_map_updtex);
        add_probe(eu4::kProbePdxMapRender,   &P_PdxMapRend, &o_pdxmap_rend);
        add_probe(eu4::kProbePdxMapPassA,    &P_PdxPassA,   &o_pdx_passA);
        add_probe(eu4::kProbePdxMapPassB,    &P_PdxPassB,   &o_pdx_passB);
        add_probe(eu4::kProbePdxMapPassC,    &P_PdxPassC,   &o_pdx_passC);
        add_probe(eu4::kProbePdxMapPassD,    &P_PdxPassD,   &o_pdx_passD);
        add_probe(eu4::kProbePdxMapPassE,    &P_PdxPassE,   &o_pdx_passE);
        add_probe(eu4::kProbePdxMapPassF,    &P_PdxPassF,   &o_pdx_passF);
        add_probe(eu4::kProbeMapIcons,       &P_MapIcons,   &o_map_icons);
    }

    g_active = (installed > 0);
    if (cfg.log_path[0]) {
        char buf[320];
        _snprintf_s(buf, sizeof(buf), _TRUNCATE,
                    EU4_PERF_LOG_PREFIX " [DeepProbes] Installed %d/%d read-only telemetry probes (%d skipped due to active accel) -> %s",
                    installed, attempted, skipped_active, cfg.report_path);
        eu4_log::AppendLinePath(cfg.log_path, buf);
    }
    return g_active;
}

bool HasExistingMultiDayReport(const char* path) {
    FILE* f = nullptr;
    if (fopen_s(&f, path, "r") != 0 || !f) return false;
    char line[256] = {};
    bool multi = false;
    for (int i = 0; i < 4 && fgets(line, sizeof(line), f); ++i) {
        const char* p = std::strstr(line, "days=");
        if (p) {
            unsigned long d = std::strtoul(p + 5, nullptr, 10);
            if (d > 2) multi = true;
            break;
        }
    }
    fclose(f);
    return multi;
}

void DumpDeepProbeReport(const char* reason) {
    if (!g_active || !g_cfg.report_path[0]) return;
    std::lock_guard<std::mutex> lk(g_dump_mtx);

    uint32_t cur_days = g_day_epoch.load(std::memory_order_relaxed);
    std::string out_path = g_cfg.report_path;
    if (cur_days <= 2 && HasExistingMultiDayReport(g_cfg.report_path)) {
        out_path += ".0day.txt";
    }

    FILE* f = nullptr;
    if (fopen_s(&f, out_path.c_str(), "w") != 0 || !f) return;

    fprintf(f, "====================================================================================================\n");
    fprintf(f, "  EU4-Perf-Accelerator v3.0 Deep-Water Clausewitz Telemetry Report (snapshot=%s, days=%u)\n",
            reason ? reason : "manual", g_day_epoch.load(std::memory_order_relaxed));
    fprintf(f, "  OSTune: %s\n", eu4_ostune::GetTopologyInfo().summary);
    fprintf(f, "====================================================================================================\n\n");

    fprintf(f, "[ZONE 1] Military AI / Pathfinding / ZOC / Military Access / Border Distance\n");
    PrintCounter(f, p_calc_path,   "a1=sameDayRepeat, a2=reachOnly");
    PrintCounter(f, p_can_pass,    "a1=rejectedFalse, a2=unused");
    PrintCounter(f, p_zoc_access,  "a1=rejectedFalse, a2=unused");
    PrintCounter(f, p_mil_access,  "a1=sameDayRepeat, a2=atWarWalk");
    PrintCounter(f, p_fort_level,  "a1=sameDayRepeat, a2=unused");
    PrintCounter(f, p_border_dist);
    PrintCounter(f, p_tbb_ai);

    fprintf(f, "\n[ZONE 2] CalcMod 120-Source Pipeline / CTradeManager / RefreshKnowledge Sub-Hotspots\n");
    PrintCounter(f, p_cm_pass2);
    PrintCounter(f, p_cm_slot18);
    PrintCounter(f, p_cm_slot28);
    PrintCounter(f, p_cm_slot31);
    PrintCounter(f, p_cm_slot38);
    PrintCounter(f, p_trade_mon);
    PrintCounter(f, p_trade_pwr);
    PrintCounter(f, p_trade_val);
    PrintCounter(f, p_prov_dev,    "a1=modOnlyNoTip, a2=unused");
    PrintCounter(f, p_prov_unrest, "a1=backToBackDup, a2=unused");

    fprintf(f, "\n[ZONE 2B] DailySub / MonthlySub / YearlySub Tick Phase Breakdown\n");
    PrintCounter(f, p_d_wars);
    PrintCounter(f, p_d_cpar1);
    PrintCounter(f, p_d_cpar2);
    PrintCounter(f, p_d_cser);
    PrintCounter(f, p_d_prov);
    PrintCounter(f, p_d_aipar);
    PrintCounter(f, p_d_weath);
    PrintCounter(f, p_d_umove);
    PrintCounter(f, p_m_tgood);
    PrintCounter(f, p_m_ppar);
    PrintCounter(f, p_m_pser);
    PrintCounter(f, p_m_cpar1);
    PrintCounter(f, p_m_cpar2);
    PrintCounter(f, p_m_par3);
    PrintCounter(f, p_m_314e);
    PrintCounter(f, p_m_a1e5);
    PrintCounter(f, p_m_aiser);
    PrintCounter(f, p_y_sub);

    fprintf(f, "\n[ZONE 2C] Deep CtrySer (39.6s) / ProvAll (4.88s) / MonthProv (3.04s) / AI_Par (6.48s) Sub-Hotspots\n");
    PrintCounter(f, p_cs_trigevt);
    PrintCounter(f, p_cs_estates);
    PrintCounter(f, p_cs_rebel);
    PrintCounter(f, p_cs_cached);
    PrintCounter(f, p_cs_naval);
    PrintCounter(f, p_cs_trdclr);
    PrintCounter(f, p_cs_aibudg);
    PrintCounter(f, p_pr_serial);
    PrintCounter(f, p_pr_trdpwr);
    PrintCounter(f, p_mp_inst);
    PrintCounter(f, p_mp_rebel);
    PrintCounter(f, p_mp_tgood);
    PrintCounter(f, p_ai_forgn);
    PrintCounter(f, p_ai_econ);
    PrintCounter(f, p_ai_mil);

    fprintf(f, "\n[ZONE 2D] MonCtrySer (0x2F36C0) Sub-Phase Breakdown\n");
    PrintCounter(f, p_mc_rel);
    PrintCounter(f, p_mc_trd);
    PrintCounter(f, p_mc_dip);
    PrintCounter(f, p_mc_rul);
    PrintCounter(f, p_mc_384);
    PrintCounter(f, p_mc_tmd);
    PrintCounter(f, p_mc_cor);
    PrintCounter(f, p_mc_pap);
    PrintCounter(f, p_mc_865);
    PrintCounter(f, p_mc_gld);
    PrintCounter(f, p_mc_trb);
    PrintCounter(f, p_mc_hre);
    PrintCounter(f, p_mc_mrc);
    PrintCounter(f, p_mc_fac);
    PrintCounter(f, p_mc_sta);

    fprintf(f, "\n[ZONE 3] D3D9 Render Pipeline / Outliner 2D GUI / Cold-Startup Non-Script Asset Loaders\n");
    PrintCounter(f, p_map_3d);
    PrintCounter(f, p_map_text);
    PrintCounter(f, p_render_2d,   "a1=unused, a2=total2dWidgets");
    PrintCounter(f, p_outliner);
    PrintCounter(f, p_mapmode_tex);
    PrintCounter(f, p_dx9_present);
    PrintCounter(f, p_load_tex);
    PrintCounter(f, p_load_bmp);
    PrintCounter(f, p_map_init);
    PrintCounter(f, p_flag_init);
    fprintf(f, "\n[ZONE 3B] Map_Render3D Sub-Pass Breakdown (Isolating 6.17ms/frame Zoomed-Out 3D Map)\n");
    PrintCounter(f, p_map_updtex);
    PrintCounter(f, p_pdxmap_rend);
    PrintCounter(f, p_pdx_passA);
    PrintCounter(f, p_pdx_passB);
    PrintCounter(f, p_pdx_passC);
    PrintCounter(f, p_pdx_passD);
    PrintCounter(f, p_pdx_passE);
    PrintCounter(f, p_pdx_passF);
    PrintCounter(f, p_map_icons);

    fprintf(f, "\n[ZONE 4] Live v2.1 + v2.2 + v3.0 Accelerator Effectiveness Dashboard\n");
    auto zs = eu4_zip::GetZipAccelStats();
    fprintf(f, "  ZipAccel Deflate : calls=%llu (parallel=%llu) | %.2f MB -> %.2f MB | total=%.1f ms\n",
            static_cast<unsigned long long>(zs.deflate_calls),
            static_cast<unsigned long long>(zs.deflate_parallel_calls),
            static_cast<double>(zs.deflate_bytes_in) / (1024.0 * 1024.0),
            static_cast<double>(zs.deflate_bytes_out) / (1024.0 * 1024.0),
            zs.deflate_total_ms);
    fprintf(f, "  ZipAccel Inflate : calls=%llu (fast=%llu)     | %.2f MB -> %.2f MB | total=%.1f ms\n",
            static_cast<unsigned long long>(zs.inflate_calls),
            static_cast<unsigned long long>(zs.inflate_fast_calls),
            static_cast<double>(zs.inflate_bytes_in) / (1024.0 * 1024.0),
            static_cast<double>(zs.inflate_bytes_out) / (1024.0 * 1024.0),
            zs.inflate_total_ms);
    auto fg = eu4_frame::GetFrameGovernorStats();
    fprintf(f, "  FrameGovernor    : yieldCalls=%llu (skipped=%llu) | renderCalls=%llu (coalesced=%llu, bgSkipped=%llu) | bgFrames=%llu\n",
            static_cast<unsigned long long>(fg.yield_calls),
            static_cast<unsigned long long>(fg.yield_skipped),
            static_cast<unsigned long long>(fg.render_calls),
            static_cast<unsigned long long>(fg.render_coalesced),
            static_cast<unsigned long long>(fg.render_bg_skipped),
            static_cast<unsigned long long>(fg.bg_unthrottled_frames));
    auto sc = eu4_simcache::GetSimCacheStats();
    double rel_hr  = (sc.rel_calls  > 0) ? (100.0 * static_cast<double>(sc.rel_hits)  / static_cast<double>(sc.rel_calls))  : 0.0;
    double dev_hr  = (sc.dev_calls  > 0) ? (100.0 * static_cast<double>(sc.dev_hits)  / static_cast<double>(sc.dev_calls))  : 0.0;
    double mil_hr  = (sc.mil_calls  > 0) ? (100.0 * static_cast<double>(sc.mil_hits)  / static_cast<double>(sc.mil_calls))  : 0.0;
    double fort_hr = (sc.fort_calls > 0) ? (100.0 * static_cast<double>(sc.fort_hits) / static_cast<double>(sc.fort_calls)) : 0.0;
    fprintf(f, "  SimCache RelStr  : calls=%llu | hits=%llu (%.1f%%) | verifyMismatches=%llu\n",
            static_cast<unsigned long long>(sc.rel_calls),
            static_cast<unsigned long long>(sc.rel_hits), rel_hr,
            static_cast<unsigned long long>(sc.rel_mismatches));
    fprintf(f, "  SimCache ProvDev : calls=%llu | hits=%llu (%.1f%%) | verifyMismatches=%llu\n",
            static_cast<unsigned long long>(sc.dev_calls),
            static_cast<unsigned long long>(sc.dev_hits), dev_hr,
            static_cast<unsigned long long>(sc.dev_mismatches));
    fprintf(f, "  SimCache MilAcc  : calls=%llu | hits=%llu (%.1f%%) | verifyMismatches=%llu\n",
            static_cast<unsigned long long>(sc.mil_calls),
            static_cast<unsigned long long>(sc.mil_hits), mil_hr,
            static_cast<unsigned long long>(sc.mil_mismatches));
    fprintf(f, "  SimCache FortLvl : calls=%llu | hits=%llu (%.1f%%) | verifyMismatches=%llu\n",
            static_cast<unsigned long long>(sc.fort_calls),
            static_cast<unsigned long long>(sc.fort_hits), fort_hr,
            static_cast<unsigned long long>(sc.fort_mismatches));
    double win_hr = (sc.winter_calls > 0) ? (100.0 * static_cast<double>(sc.winter_hits) / static_cast<double>(sc.winter_calls)) : 0.0;
    double prn_hr = (sc.prune_calls  > 0) ? (100.0 * static_cast<double>(sc.prune_hits)  / static_cast<double>(sc.prune_calls))  : 0.0;
    double trd_hr = (sc.trdclr_calls > 0) ? (100.0 * static_cast<double>(sc.trdclr_hits) / static_cast<double>(sc.trdclr_calls)) : 0.0;
    double reb_hr = (sc.rebel_calls  > 0) ? (100.0 * static_cast<double>(sc.rebel_hits)  / static_cast<double>(sc.rebel_calls))  : 0.0;
    fprintf(f, "  SimCache Winter  : calls=%llu | hits=%llu (%.1f%%) | PruneMods: calls=%llu | hits=%llu (%.1f%%)\n",
            static_cast<unsigned long long>(sc.winter_calls),
            static_cast<unsigned long long>(sc.winter_hits), win_hr,
            static_cast<unsigned long long>(sc.prune_calls),
            static_cast<unsigned long long>(sc.prune_hits), prn_hr);
    fprintf(f, "  SimCache v3.8    : TrdClr=%llu/%llu (%.1f%%) | BorderDist=%llu/%llu (mis=%llu) | RebelHoist=%llu/%llu (%.1f%%)\n",
            static_cast<unsigned long long>(sc.trdclr_hits),  static_cast<unsigned long long>(sc.trdclr_calls), trd_hr,
            static_cast<unsigned long long>(sc.bdist_fast),   static_cast<unsigned long long>(sc.bdist_calls),
            static_cast<unsigned long long>(sc.bdist_mismatches),
            static_cast<unsigned long long>(sc.rebel_hits),   static_cast<unsigned long long>(sc.rebel_calls), reb_hr);

    auto cm = eu4_calcmod::GetCalcModAccelStats();
    fprintf(f, "  CalcModAccel v3.8: pass2=%llu | S4=%llu S7=%llu S17=%llu S18=%llu S28=%llu S38=%llu(war=%llu) S48=%llu S80=%llu S82=%llu S111=%llu | mis=%llu\n",
            static_cast<unsigned long long>(cm.pass2_calls),
            static_cast<unsigned long long>(cm.slot4_fast_calls),
            static_cast<unsigned long long>(cm.slot7_fast_calls),
            static_cast<unsigned long long>(cm.slot17_fast_calls),
            static_cast<unsigned long long>(cm.slot18_fast_calls),
            static_cast<unsigned long long>(cm.slot28_fast_calls),
            static_cast<unsigned long long>(cm.slot38_fast_calls),
            static_cast<unsigned long long>(cm.slot38_atwar_calls),
            static_cast<unsigned long long>(cm.slot48_fast_calls),
            static_cast<unsigned long long>(cm.slot80_fast_calls),
            static_cast<unsigned long long>(cm.slot82_fast_calls),
            static_cast<unsigned long long>(cm.slot111_fast_calls),
            static_cast<unsigned long long>(cm.verify_mismatches));

    auto rs = eu4_render::GetRenderAccelStats();
    auto pct = [](uint64_t s, uint64_t c) { return (c > 0) ? (100.0 * static_cast<double>(s) / static_cast<double>(c)) : 0.0; };
    fprintf(f, "  RenderAccel v3.5 : Scissor=%llu/%llu (%.1f%%) | IB=%llu/%llu (%.1f%%) | VB=%llu/%llu (%.1f%%) | Const=%llu/%llu (%.1f%%) | Tex=%llu/%llu (%.1f%%) | Outliner=%llu/%llu (%.1f%%)\n",
            static_cast<unsigned long long>(rs.scissor_skipped),  static_cast<unsigned long long>(rs.scissor_calls),  pct(rs.scissor_skipped,  rs.scissor_calls),
            static_cast<unsigned long long>(rs.ib_skipped),       static_cast<unsigned long long>(rs.ib_calls),       pct(rs.ib_skipped,       rs.ib_calls),
            static_cast<unsigned long long>(rs.vb_skipped),       static_cast<unsigned long long>(rs.vb_calls),       pct(rs.vb_skipped,       rs.vb_calls),
            static_cast<unsigned long long>(rs.const_skipped),    static_cast<unsigned long long>(rs.const_calls),    pct(rs.const_skipped,    rs.const_calls),
            static_cast<unsigned long long>(rs.tex_skipped),      static_cast<unsigned long long>(rs.tex_calls),      pct(rs.tex_skipped,      rs.tex_calls),
            static_cast<unsigned long long>(rs.outliner_skipped), static_cast<unsigned long long>(rs.outliner_calls), pct(rs.outliner_skipped, rs.outliner_calls));

    auto ps = eu4_parser::GetParserStats();
    fprintf(f, "  Parser/VFS P1-P5 : lexerCalls=%llu (fast=%llu) | vfsCalls=%llu (fast=%llu, neg=%llu, dirs=%u) | metaCalls=%llu (fast=%llu)\n",
            static_cast<unsigned long long>(ps.lexer_calls),
            static_cast<unsigned long long>(ps.lexer_fast_hits),
            static_cast<unsigned long long>(ps.vfs_calls),
            static_cast<unsigned long long>(ps.vfs_fast_hits),
            static_cast<unsigned long long>(ps.vfs_neg_hits),
            ps.vfs_dirs_cached,
            static_cast<unsigned long long>(ps.meta_calls),
            static_cast<unsigned long long>(ps.meta_fast_hits));

    if (cm.profile_120_active) {
        eu4_calcmod::CalcModSlotStat top[20]{};
        uint32_t ntop = eu4_calcmod::GetTopCalcModSlots(top, 20);
        uint64_t total_tsc = 0;
        eu4_calcmod::CalcModSlotStat all120[120]{};
        uint32_t nall = eu4_calcmod::GetTopCalcModSlots(all120, 120);
        for (uint32_t i = 0; i < nall; ++i) total_tsc += all120[i].rdtsc_sum;
        fprintf(f, "\n[ZONE 5] CalcMod_Pass2 120-Slot Live __rdtsc() Top-20 Breakdown (pass2=%llu, total_Mcycles=%.1f)\n",
                static_cast<unsigned long long>(cm.pass2_calls),
                static_cast<double>(total_tsc) / 1e6);
        for (uint32_t i = 0; i < ntop; ++i) {
            double share = (total_tsc > 0) ? (100.0 * static_cast<double>(top[i].rdtsc_sum) / static_cast<double>(total_tsc)) : 0.0;
            fprintf(f, "  #%02u  Slot %3u (0x%07llX) | Mcycles=%9.2f | share=%5.1f%%\n",
                    i + 1u, top[i].slot_idx,
                    static_cast<unsigned long long>(top[i].rva),
                    static_cast<double>(top[i].rdtsc_sum) / 1e6, share);
        }
    }

    fclose(f);
}

void ShutdownDeepProbes(bool process_terminating) {
    (void)process_terminating;
    if (g_active) {
        DumpDeepProbeReport("exit");
        g_active = false;
    }
}

} // namespace eu4_probes
