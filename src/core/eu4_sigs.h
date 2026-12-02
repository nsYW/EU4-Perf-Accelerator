#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace eu4_sigs {

// Granular subsystem capability flags computed from resolved symbols & struct offsets.
// If any symbol for an optional subsystem fails to resolve on a future EU4 build,
// ONLY that subsystem disables itself cleanly while all other subsystems stay active!
struct SubsystemCaps {
    bool core_engine       = false; // g_GameState, g_CountryMgr, DailyUpdate/DailySub/MonthlySub/YearlySub
    bool var_accel         = false; // Set/Change/Sub/Mul/Div/Check/IsEq/VarArith/LocalVar + variable map hooks
    bool flag_accel        = false; // CFlags_Set/Clear/ClearAll + HasProvFlag/HasCountryFlag/HasGlobalFlag/HadProvFlag
    bool bytecode_effects  = false; // IfEff, EveryProv/Owned/Country, ProvGroup, Region, While, ExportVar, Scope/TrigSwitch, CompoundEff
    bool bytecode_triggers = false; // AndTrig, OrTrig, NotTrig, AnyProv/Country/KnownCountry, ScopeSwitchTrig, AndBoolWrap, trigger vtables
    bool parser_accel      = false; // TextLexer_Gnt, ReadFixedPoint, LexerQuotedStr, TokenMap, Physfs_*, CalcChecksum, MetaCond/Param
    bool slab_alloc        = false; // g_CrtHeap + IAT HeapAlloc/HeapFree/HeapReAlloc/HeapSize
    bool zip_accel         = false; // Zip_DeflateStream, Zip_ExtractFile
    bool frame_governor    = false; // App_UpdateOneFrame, YieldToRender, InGameRender, g_GfxContext
    bool speed5_decouple   = false; // InGameIdle, GameStateUpdate, HasBlockingPop, AlertMgr/TopBar/HREStrip/UpdateSession + all 11 OFF_Idler_*
    bool sim_cache         = false; // GetRelativeStrength, ProvGetTax/Prod/Manp, ProvCalcMod, ClimateWinter, ProvPruneMods, Diplo/Ctry/Prov caches
    bool calcmod_accel     = false; // CalcMod_SlotTable120, CalcMod_LoopSite, CalcMod_Clear1/2, CountryCalcMod, ProvModCalc36, Tbl_ProvCalc36
    bool render_accel      = false; // GfxDX9_* slots+fns, OutlinerUpdate, g_2dWidgetDrawCount, DiploAddActive
    bool rk_accel          = false; // RefreshKnowledge, RK_OuterLoop*, RK_InnerLoop*, AI_HarmLoop*, RelLoop1/2*, WarRepLoop*, LoopC2C6F*
    bool mt_custom         = false; // Estate/GovReform/UpdateGovName/DiploAction/NewDiplo/Disaster/Mercenary/TriggeredMod hooks
    bool v4_daily_monthly  = false; // DailyTbb1, DailyProvTbb1/2, ProvCalcS12/15/21/22, ProvUpdTradePow, MonSub_PostLoopN2/End
    bool v4_parallel_pool  = false; // AppRun_SetAffinityCall, g_ThreadPoolMain/LowPrio, ThreadPoolInit/Worker, ParallelFor, ParallelWait2
    bool gov_mech_guard    = false; // GovMechUI_Guard + RVA_Str_GovMechBg
    bool deep_probes       = false; // Telemetry Probe_* hooks
    bool all_resolved      = false; // True iff 100% of symbols AND struct offsets resolved cleanly
};

struct SigResolveReport {
    bool     valid_pe           = false;
    bool     from_cache         = false;
    uint32_t pe_timestamp       = 0;
    uint32_t pe_size_of_image   = 0;
    uint32_t total_symbols      = 0;
    uint32_t resolved_symbols   = 0;
    uint32_t unresolved_symbols = 0;
    uint32_t total_offsets      = 0;
    uint32_t resolved_offsets   = 0;
    uint32_t total_hooks        = 0;
    uint32_t safe_near_hooks    = 0;
    uint32_t tier0_count        = 0;
    uint32_t tier1_count        = 0;
    uint32_t tier2_count        = 0;
    uint32_t tier3_count        = 0;
    uint32_t lazy_fallback_used = 0;
    double   elapsed_ms         = 0.0;
    double   t0_ms              = 0.0;
    double   t1_ctfi_ms         = 0.0;
    double   t2_aob_ms          = 0.0;
    double   t3_graph_ms        = 0.0;
    SubsystemCaps caps          = {};
    std::vector<const char*> missing_names;
    char     summary[384]       = {};
};

// Dynamically resolve ALL EU4 RVAs, HookSpecs (including AutoComputeNearLen + prologue refresh),
// VTableHookSpecs, kCompoundEff*, kGovNameLoopBytes, and OFF_Idler_* offsets in-place!
// Pass cache_dir = nullptr to disable on-disk caching.
// Pass is_live_relocated = true for live in-process eu4.exe (default), false for offline raw mapped PE buffers.
bool ResolveAllEu4Symbols(uintptr_t module_base,
                          const wchar_t* cache_dir,
                          SigResolveReport& out,
                          bool is_live_relocated = true);

// Fault-injection entry point for offline unit tests: forces specified symbol names to be treated
// as unresolved AFTER scanning (never touching disk cache) to verify granular SubsystemCaps degradation.
bool ResolveAllEu4SymbolsWithFaults(uintptr_t module_base,
                                    SigResolveReport& out,
                                    bool is_live_relocated,
                                    const char* const* fail_sym_names,
                                    size_t fail_sym_count);

// Last resolved capabilities snapshot (valid after ResolveAllEu4Symbols returns).
const SubsystemCaps& GetActiveCaps();

} // namespace eu4_sigs
