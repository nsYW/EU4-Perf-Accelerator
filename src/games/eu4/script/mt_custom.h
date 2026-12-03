#pragma once
#include <cstdint>

namespace mt_custom {

struct MtCustomConfig {
    bool enabled = true;
    bool loop_prefilter = true;
    bool log_loop_stats = true;
    char stats_path[512] = {};
};

bool TryEvalAnyProvFlagIndexed(void* trig_void, void* parent_scope, bool& out_res);

bool InitMtCustom(uintptr_t eu4_base, const MtCustomConfig& cfg);
void FlushMtCustomStats();
void ShutdownMtCustom();

}
