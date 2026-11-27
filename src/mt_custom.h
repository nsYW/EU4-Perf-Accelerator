#pragma once
#include <cstdint>

namespace mt_custom {

struct MtCustomConfig {
    bool enabled = true;
    // 2A: Inverted Flag Bitset Index (O(K)) + Variable/Flag pre-filter on province loops
    bool loop_prefilter = true;
    // 2B: Declarative native C++ formula hook registry for M&T heavy scripted_effects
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

// O(1) Inverted Flag Index maintenance notifications & fast L1 bitset query for Layer 1
void NotifyProvFlagSet(int32_t pid, uint16_t flag_id);
void NotifyProvFlagClear(int32_t pid, uint16_t flag_id);
void InvalidateFlagIndex();
// Returns true if bitset answered in O(1) L1 bit test (sets out_has_flag); false if caller should fallback to SSE2 scan
bool TryQueryProvFlagBitset(int32_t pid, uint16_t flag_id, bool& out_has_flag);

bool InitMtCustom(uintptr_t eu4_base, const MtCustomConfig& cfg);
void FlushMtCustomStats();
void ShutdownMtCustom();

} // namespace mt_custom
