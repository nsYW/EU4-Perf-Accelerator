#pragma once
#include <cstdint>

namespace eu4_frame {

struct FrameGovernorConfig {
    bool     enabled = true;
    bool     speed5_governor = true;
    bool     unthrottle_background = true;
    double   speed5_yield_ms = 25.0;         // Legacy mid-tick yield target when fg_speed5_decouple=false (active input=16ms)
    double   bg_render_interval_ms = 350.0;  // Background mid-tick yield interval (ms)
    uint32_t idle_input_grace_ms = 1200u;    // Legacy 60 FPS grace window after mouse/wheel/keyboard input (ms)
    char     log_path[512] = {};

    // Foreground Speed-5 adaptive render & 4-HUD coalescing (default ON, SP/MP/Ironman safe)
    bool     fg_speed5_decouple = true;
    double   fg_speed5_render_ms = 66.0;     // Foreground idle Speed-5 render interval (~15 FPS; clamped [33.0, 125.0])
    uint32_t fg_idle_grace_ms = 400u;        // Input grace window before foreground decouple re-engages (ms)

    // SP-only multi-tick batching (default OFF, opt-in)
    bool     speed5_multi_tick = false;
    int32_t  speed5_max_batch = 3;           // Max extra ticks per frame when enabled (clamped [1, 4])
};

struct FrameGovernorStats {
    uint64_t yield_calls = 0;
    uint64_t yield_skipped = 0;
    uint64_t render_calls = 0;
    uint64_t render_coalesced = 0;
    uint64_t render_bg_skipped = 0;
    uint64_t bg_unthrottled_frames = 0;
    uint64_t fg_render_skipped = 0;
    uint64_t fg_alert_skipped = 0;
    uint64_t fg_topbar_skipped = 0;
    uint64_t fg_hrestrip_skipped = 0;
    uint64_t fg_outliner_skipped = 0;
    uint64_t multi_tick_batched = 0;
};

void NotifySimulationActive();
bool IsSkippingForegroundVisuals();
void NotifyFgOutlinerSkipped();
void DumpFrameGovernorStats();

bool InitFrameGovernor(uintptr_t eu4_base, const FrameGovernorConfig& cfg);
void ShutdownFrameGovernor(bool process_terminating = false);
FrameGovernorStats GetFrameGovernorStats();

} // namespace eu4_frame
