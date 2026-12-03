#pragma once
#include <cstdint>

namespace eu4_render {

struct RenderAccelConfig {
    bool enabled             = true;
    bool d3d9_state_dedup    = true;
    bool outliner_throttle   = true;
    bool disable_vsync_stall = false;
    bool gov_mech_guard      = true;
    bool diplo_uaf_guard     = true;
    uint32_t outliner_min_ms = 100u;
    char log_path[512]       = {};
};

struct RenderAccelStats {
    uint64_t scissor_calls    = 0;
    uint64_t scissor_skipped  = 0;
    uint64_t ib_calls         = 0;
    uint64_t ib_skipped       = 0;
    uint64_t vb_calls         = 0;
    uint64_t vb_skipped       = 0;
    uint64_t const_calls      = 0;
    uint64_t const_skipped    = 0;
    uint64_t tex_calls        = 0;
    uint64_t tex_skipped      = 0;
    uint64_t outliner_calls   = 0;
    uint64_t outliner_skipped = 0;
};

bool InitRenderAccel(uintptr_t eu4_base, const RenderAccelConfig& cfg);
void PreUnhookRenderAccel(bool process_terminating = false);
void ShutdownRenderAccel(bool process_terminating = false);
RenderAccelStats GetRenderAccelStats();

}
