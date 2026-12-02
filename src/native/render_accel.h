#pragma once
#include <cstdint>

namespace eu4_render {

struct RenderAccelConfig {
    bool enabled             = true;
    bool d3d9_state_dedup    = true;  // Zero-.text-patch GfxDX9 .data table state deduplicator
    bool outliner_throttle   = true;  // Dirty throttle for pure-visual COutliner::Update
    bool disable_vsync_stall = false; // Optional: force D3DPRESENT_INTERVAL_IMMEDIATE to remove VSync main-thread stall
    bool gov_mech_guard      = true;  // Observer save-load null-widget crash guard
    bool diplo_uaf_guard     = true;  // CDiplomacyManager::AddActive duplicate-relation UAF guard
    uint32_t outliner_min_ms = 100u;  // Max outliner refresh interval when same-day & idle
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
void ShutdownRenderAccel(bool process_terminating = false);
RenderAccelStats GetRenderAccelStats();

} // namespace eu4_render
