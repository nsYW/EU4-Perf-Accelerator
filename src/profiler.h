#pragma once
#include <cstdint>

namespace eu4_prof {

struct ProfilerConfig {
    bool enabled = true;
    int profile_detail = 1;       // 0 = Daily/Monthly/Yearly only (zero overhead); 1 = full 18-hook breakdown
    double log_min_day_ms = 2.0;  // Log days >= this ms (Jan 1..15 and Feb 1..5 always logged)
    char csv_path[260] = {};
    char summary_path[260] = {};
    char log_path[260] = {};
};

bool InitProfiler(uintptr_t eu4_base, const ProfilerConfig& cfg);
void ShutdownProfiler(bool process_terminating = false);

} // namespace eu4_prof
