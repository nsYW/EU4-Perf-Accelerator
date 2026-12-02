#pragma once
#include <cstdint>
#include "eu4_rvas.h"
#include "micro_ir.h"

namespace eu4_accel {

struct AccelConfig {
    bool verify_mode = false;
    bool log_bench = true;

    bool fast_variables = true;
    bool fast_save_load = true;
    bool bytecode_effects = true;
    bool x64_jit = true;
    bool bytecode_triggers = true;
    bool fast_localvar = true;
    bool simd_flags = true;
    bool fast_slab_alloc = true;
    bool estate_batch = true;
    bool prov_mod_opt = true;
    bool country_mod_opt = true;
    bool fast_while_loop = true;
    bool fast_mod_triggers = true;
    bool fast_event_triggers = true;
    bool fast_native_triggers = true;
    bool fast_refresh_knowledge = true;
    bool fast_truce_check = true;
    bool fast_rel_noop = true;
    bool fast_ai_prov_val = true;
    bool fast_parser = true;
    bool allow_mt_custom_hooks = true;
    bool allow_v4_daily_monthly = true;
    bool verify_rk = false;
    bool deep_xray = false;
    bool startup_xray = false;
    double log_min_day_ms = 2.0;
    char log_path[512] = {};
    char verify_log_path[512] = {};
    char summary_path[512] = {};
    char csv_path[512] = {};
    char xray_path[512] = {};
    char startup_xray_path[512] = {};
};

bool InitVarAccel(uintptr_t eu4_base, const AccelConfig& cfg);
void ShutdownVarAccel(bool process_terminating = false);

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
CompiledBlock* PrepareCompoundBlock(void* compound_eff);
void ExecutePreparedBlock(CompiledBlock* blk, void* compound_eff, void* scope, uint64_t arg3);
struct OuterRegionInfo {
    bool      has_region      = false;
    uint8_t   tier            = 2; // 0=R1_PURE, 1=R2_DEFERRED, 2=R3_IMPURE
    uint8_t   blocker_cnt     = 0;
    uintptr_t blocker_keys[4] = {}; // low32=vtbl_rva, bits32..62=sub_code(flags/tok), bit63=is_trig
};

uint8_t ClassifyLoopBlockPurity(void* eff_void, CompiledBlock* blk, uintptr_t& out_blocker_vtbl, uint32_t& out_pure_ops);
void RecordLoopParallelCensus(uint8_t tier, uint64_t iters, uint64_t ops, int64_t qpc, uintptr_t blocker_vtbl);
void AnalyzeOuterRegionLoop(void* eff_void, OuterRegionInfo& out);
void RecordOuterRegionAudit(const OuterRegionInfo& info, uint64_t outer_iters, bool disjoint, int64_t qpc);
bool TryExecuteParallelPureProvLoop(CompiledBlock* blk, const int32_t* pids, uint32_t cnt,
                                    const uint8_t* template_child_scope, uint64_t arg3);
bool TryExecuteParallelDisjointRegions(void* eff_void, CompiledBlock* prep_blk, const int32_t* outer_pids, uint32_t cnt,
                                       const uint8_t* template_child_scope, uint64_t arg3, bool& out_was_disjoint);
bool EnterBatchScope();
void LeaveBatchScope(bool active);
void FlushPendingBatchesIfAny();
bool IsVerifyMode();
bool IsInParallelWorker();
bool IsParallelPoolActive();
bool IsLogBenchEnabled();
void* ResolveFastTrigFn(void* trig);
bool IsBatchSafeTrigger(void* trig);
void AppendAccelLog(const char* line);

}
