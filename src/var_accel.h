#pragma once
#include <cstdint>
#include "eu4_rvas.h"
#include "micro_ir.h"

namespace eu4_accel {

struct AccelConfig {
    bool verify_mode = false;       // true = dual-track shadow check vs native
    bool log_bench = true;
    // Layer 1: Universal Clausewitz 1.37 Engine Accelerators
    bool fast_variables = true;     // 1A: FlatTable CVariables + core script/flag hooks (set 0 for pure native mode!)
    bool fast_save_load = true;     // 1B: Direct-to-FlatTable CVariables::ReadMember
    bool bytecode_effects = true;   // 1C: CCompoundEffect + CIfEffect Control-Flow Micro-IR
    bool x64_jit = true;            // 1C+: Native x64 machine-code JIT compiler for hot IR blocks
    bool bytecode_triggers = true;  // 1D: CAnd/COr/CNotTrigger lock-free fusion + SSE2 Flag fusion
    bool fast_localvar = true;      // 1E: Zero-allocation stack LocalVar for variable_arithmetic_trigger
    bool simd_flags = true;         // 1F: Direct SSE2 8-flags/cycle scanner on native CFlags
    bool fast_slab_alloc = true;    // v8.0 M1: Microsoft mimalloc v2.1.9 + Cross-DLL Free Shield (0B .text IAT!)
    bool estate_batch = true;       // v7.0 M2: Strict-barrier RecalcEstate coalescing (+ empty/custom_tooltip fix)
    bool prov_mod_opt = true;       // v7.0 M3: remove_province_modifier no-op skip + strict-barrier prov mod batch
    bool country_mod_opt = true;    // v7.0 M4: Atomic post-recalc bundle coalescing for add/remove_country_modifier
    bool fast_while_loop = true;    // v7.0 M5: CWhileEffect native JIT loop execution
    bool fast_mod_triggers = true;  // v7.0 M6: Direct fast-path has_province_modifier & has_country_modifier
    bool fast_event_triggers = true;// v9.0 U1: CEvent::CanTrigger 1-bit DLC cache + direct Trigger JIT dispatch
    bool fast_native_triggers = true;// v9.0 U2: Inline fast-path top native triggers + 0x1D07670/6F0 + has_dlc fold
    bool fast_refresh_knowledge = true; // v10.0 A1 + v11.0 Outer Fast-Skip
    bool fast_truce_check = true;       // v10.0 A2: CRelation::UpdateTruce 40B leaf no-op fast-path
    bool fast_rel_noop = true;          // v11.0 N2: A758C0 + A6BCF0 + 35A470 pure leaf fast-paths
    bool fast_ai_prov_val = true;       // v11.0 N1: CAIStrategy::CalcProvinceValue land+disc prefilter + O(1) harm
    bool verify_rk = false;             // Shadow verifier (0 mismatches proof!)
    bool deep_xray = false;         // v6.2: Read-only full-engine CT X-Ray diagnostic
    double log_min_day_ms = 2.0;
    char log_path[512] = {};
    char verify_log_path[512] = {};
    char summary_path[512] = {};
    char csv_path[512] = {};
    char xray_path[512] = {};
};

bool InitVarAccel(uintptr_t eu4_base, const AccelConfig& cfg);
void ShutdownVarAccel(bool process_terminating = false);

// ============================================================================
// Internal API exported to Layer 2 (mt_custom) — zero overhead, clean separation
// ============================================================================
uintptr_t GetEu4Base();
int32_t GetLocalVarDepthFast();
uint16_t InternAstStr(const eu4::MsvcString* ast_str);
FlatTable* GetProvTable(int32_t pid, void*& out_cv);
FlatTable* GetCountryTable(int16_t cid, void*& out_cv);
int32_t ReadFlatVar(FlatTable* tbl, void* cv, uint16_t var_id);
void WriteFlatVar(FlatTable* tbl, void* cv, uint16_t var_id, int32_t val);
void FlushFlatTable(FlatTable* tbl, void* cv);
bool HasProvinceFlagFast(int32_t pid, uint16_t flag_id);
bool HasCountryFlagFast(int16_t cid, uint16_t flag_id);
void ExecuteCompoundFast(void* compound_eff, void* scope, uint64_t arg3);
void EnterBatchScope();
void LeaveBatchScope();
void FlushPendingBatchesIfAny();
bool IsVerifyMode();
void AppendAccelLog(const char* line);

} // namespace eu4_accel
