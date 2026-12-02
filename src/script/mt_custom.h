#pragma once
#include <cstdint>

namespace mt_custom {

struct MtCustomConfig {
    bool enabled = true;

    bool loop_prefilter = true;

    bool formula_hooks = true;
    bool verify_formula = false;
    bool log_loop_stats = true;
    char stats_path[512] = {};
};

using FormulaExecFn = bool(*)(void* eff_void, void* scope, uint64_t arg3);

struct FormulaEntry {
    const char*   name;
    uint64_t      ast_fingerprint;
    FormulaExecFn exec_fn;
};

void RegisterCustomFormula(const FormulaEntry& entry);
uint64_t ComputeEffectFingerprint(void* compound_eff);

void NotifyProvFlagSet(int32_t pid, uint16_t flag_id);
void NotifyProvFlagClear(int32_t pid, uint16_t flag_id);
void InvalidateFlagIndex();

bool TryQueryProvFlagBitset(int32_t pid, uint16_t flag_id, bool& out_has_flag);
bool TryEvalAnyProvFlagIndexed(void* trig_void, void* parent_scope, bool& out_res);

bool InitMtCustom(uintptr_t eu4_base, const MtCustomConfig& cfg);
void FlushMtCustomStats();
void ShutdownMtCustom();

}
