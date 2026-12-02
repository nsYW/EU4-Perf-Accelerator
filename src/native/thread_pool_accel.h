#pragma once
#include <cstdint>

namespace eu4_parpool {

struct ThreadPoolAccelConfig {
    bool enabled = true;
    bool fix_main_thread_affinity = true;
    bool hard_pin_perf_cores = true;
    bool parallel_for_accel = true;
    bool cap_native_pools = true;
    int32_t max_threads = 0; // 0 = auto (P-core / CCD0 count capped at 12)
    bool single_thread_verify = false; // forces 0 workers -> exact serial 0..N-1 for A/B OOS check
    bool log_bench = false;
    char log_path[260] = {};
};

struct ThreadPoolAccelStats {
    uint64_t parfor_fast_calls     = 0;
    uint64_t parfor_inline_calls   = 0;
    uint64_t parfor_fallback_calls = 0;
    uint64_t parfor_total_iters    = 0;
    uint64_t parwait2_fast_skips   = 0;
    uint64_t native_pool_caps      = 0;
    uint64_t lowprio_e_steers      = 0;
    uint32_t active_workers        = 0;
    bool     apprun_affinity_fixed = false;
    bool     using_wait_on_address = false;
};

bool InitThreadPoolAccel(uintptr_t eu4_base, const ThreadPoolAccelConfig& cfg);
void ShutdownThreadPoolAccel(bool process_terminating = false);
ThreadPoolAccelStats GetThreadPoolAccelStats();

} // namespace eu4_parpool
