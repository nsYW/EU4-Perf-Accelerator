#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "frame_governor.h"
#include "eu4_rvas.h"
#include "eu4_helpers.h"
#include "eu4_version.h"
#include "async_log.h"

#include <atomic>
#include <cstdio>
#include <cstring>

namespace eu4_frame {

namespace {

using FnAppUpdate       = void(__fastcall*)(void* app, uint8_t unfocused);
using FnYieldRender     = void(__fastcall*)(void* game_state, uint8_t force_flag, void* arg3, int32_t arg4);
using FnInGameRend      = void(__fastcall*)(void* idler);
using FnInGameIdle      = uint64_t(__fastcall*)(void* idler, uint8_t bUpdateSession);
using FnAlertMgrUpdate  = void(__fastcall*)(void* alert_mgr);
using FnTopBarUpdate    = void(__fastcall*)(void* top_bar);
using FnHREStripUpdate  = void(__fastcall*)(void* idler);
using FnUpdateSession   = uint8_t(__fastcall*)(void* app);
using FnGameStateUpdate = void(__fastcall*)(void* game_state, float dt);

FrameGovernorConfig g_cfg{};
uintptr_t           g_eu4_base = 0;

bool g_app_hooked      = false;
bool g_yield_hooked    = false;
bool g_render_hooked   = false;
bool g_idle_hooked     = false;
bool g_alert_hooked    = false;
bool g_topbar_hooked   = false;
bool g_hrestrip_hooked = false;
bool g_session_hooked  = false;

FnAppUpdate      g_orig_app_update      = nullptr;
FnYieldRender    g_orig_yield           = nullptr;
FnInGameRend     g_orig_render          = nullptr;
FnInGameIdle     g_orig_idle            = nullptr;
FnAlertMgrUpdate g_orig_alert_update    = nullptr;
FnTopBarUpdate   g_orig_topbar_update   = nullptr;
FnHREStripUpdate g_orig_hrestrip_update = nullptr;
FnUpdateSession  g_orig_update_session  = nullptr;

double g_qpc_to_ms = 0.0;

std::atomic<uint64_t> g_last_sim_active_ms_bits{0};
std::atomic<uint64_t> g_last_render_ms_bits{0};
std::atomic<uint64_t> g_last_bg_yield_ms_bits{0};
std::atomic<uint64_t> g_last_peek_ms_bits{0};
std::atomic<bool>     g_app_minimized{false};
std::atomic<bool>     g_app_unfocused{false};
DWORD                 g_cur_pid = 0;

std::atomic<uint64_t> g_yield_calls{0};
std::atomic<uint64_t> g_yield_skipped{0};
std::atomic<uint64_t> g_render_calls{0};
std::atomic<uint64_t> g_render_bg_skipped{0};
std::atomic<uint64_t> g_bg_unthrottled_frames{0};

std::atomic<uint64_t> g_fg_render_skipped{0};
std::atomic<uint64_t> g_fg_alert_skipped{0};
std::atomic<uint64_t> g_fg_topbar_skipped{0};
std::atomic<uint64_t> g_fg_hrestrip_skipped{0};
std::atomic<uint64_t> g_fg_outliner_skipped{0};
std::atomic<uint64_t> g_multi_tick_batched{0};

// Main-thread per-frame state for synchronized 4-HUD + Render coalescing
thread_local void*   tl_active_idler   = nullptr;
thread_local int32_t tl_fg_skip_cached = -1; // -1 = uncached, 0 = render, 1 = skip
thread_local bool    tl_in_yield       = false;
thread_local bool    tl_in_multi_tick  = false;

struct ScopedIdleContext {
    void*   prev_idler;
    int32_t prev_skip;
    explicit ScopedIdleContext(void* idler)
        : prev_idler(tl_active_idler), prev_skip(tl_fg_skip_cached) {
        tl_active_idler   = idler;
        tl_fg_skip_cached = -1;
    }
    ~ScopedIdleContext() {
        tl_active_idler   = prev_idler;
        tl_fg_skip_cached = -1;
    }
    ScopedIdleContext(const ScopedIdleContext&) = delete;
    ScopedIdleContext& operator=(const ScopedIdleContext&) = delete;
};

inline double NowMs() {
    LARGE_INTEGER li{};
    QueryPerformanceCounter(&li);
    return static_cast<double>(li.QuadPart) * g_qpc_to_ms;
}

inline uint64_t DoubleToBits(double d) {
    uint64_t u = 0;
    std::memcpy(&u, &d, sizeof(u));
    return u;
}

inline double BitsToDouble(uint64_t u) {
    double d = 0.0;
    std::memcpy(&d, &u, sizeof(d));
    return d;
}

inline bool IsSimRecentlyActive(double now_ms) {
    double last_sim = BitsToDouble(g_last_sim_active_ms_bits.load(std::memory_order_relaxed));
    return (last_sim > 0.0) && ((now_ms - last_sim) < 2000.0);
}

inline bool HasPendingUserInputMessage() {
    // GetQueueStatus is pure and never synchronously dispatches non-queued SendMessage to WndProc mid-tick.
    return (HIWORD(GetQueueStatus(QS_KEY | QS_MOUSE)) & (QS_KEY | QS_MOUSE)) != 0;
}

inline uint32_t GetInputIdleMs() {
    LASTINPUTINFO lii{};
    lii.cbSize = sizeof(lii);
    if (!GetLastInputInfo(&lii)) return 0xFFFFFFFFu;
    return static_cast<uint32_t>(GetTickCount() - lii.dwTime);
}

inline bool IsProcessForeground(bool fallback_val) {
    HWND fg = GetForegroundWindow();
    if (!fg) return fallback_val;
    DWORD fg_pid = 0;
    GetWindowThreadProcessId(fg, &fg_pid);
    return fg_pid == g_cur_pid;
}

inline bool IsUserIdleForGovernor(double now_ms, uint32_t grace_ms, bool instant_queue_check) {
    if (GetInputIdleMs() < grace_ms) {
        return false;
    }

    if (instant_queue_check) {
        return !HasPendingUserInputMessage();
    }

    double last_peek = BitsToDouble(g_last_peek_ms_bits.load(std::memory_order_relaxed));
    if ((now_ms - last_peek) >= 25.0) {
        g_last_peek_ms_bits.store(DoubleToBits(now_ms), std::memory_order_relaxed);
        if (HasPendingUserInputMessage()) {
            return false;
        }
    }
    return true;
}

// Fast invariant check shared by full evaluation and post-CheckAutoSave/post-GameState::Update re-verification.
// Guarantees 0ms wake on input and never skips when D3D9 device is lost, autosaving, paused, or modal/popup/chat/console is open.
inline bool CheckForegroundVisualSafetyInvariants(void* idler) {
    if (!g_cfg.fg_speed5_decouple || !idler || !g_eu4_base) return false;
    if (g_app_minimized.load(std::memory_order_relaxed) ||
        g_app_unfocused.load(std::memory_order_relaxed)) {
        return false;
    }

    const uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) return false;

    const auto* gs_b = reinterpret_cast<const uint8_t*>(gs);
    if (*reinterpret_cast<const int32_t*>(gs_b + eu4::OFF_GameState_Speed) != 4) return false;
    if (gs_b[0x1ED1] != 0) return false; // m_bPaused
    if (gs_b[0x7484] == 0) return false; // m_bGameStarted

    const auto* idler_b = reinterpret_cast<const uint8_t*>(idler);

    // D3D9 DeviceLost Guard: never skip when m_bDeviceReady == 0 (Render drives GfxDX9_Reset recovery).
    const uint8_t* gfx = *reinterpret_cast<const uint8_t* const*>(idler_b + eu4::OFF_Idler_GfxContext);
    if (!gfx || gfx[eu4::OFF_Gfx_DeviceReady] == 0) return false;

    // Ironman / Autosave 2-frame handshake Guard
    if (idler_b[eu4::OFF_Idler_PendingAutoSave] != 0 ||
        idler_b[eu4::OFF_Idler_PendingSaveSync] != 0) {
        return false;
    }

    // Blocking Popup / Modal / Overlay / Console Guard
    // (Note: OFF_Idler_PopupCount/DialogCount count persistent HUD windows like TopBar/Outliner, NOT modal popups;
    //  EU4's actual modal/blocking popup gate is CMessageHandler at OFF_Idler_PopupMgr, and lobby[0xBB] is the normal
    //  HUD-active flag while lobby[0xBD] is the chat/lobby overlay flag!)
    const uint8_t* popup_mgr = *reinterpret_cast<const uint8_t* const*>(idler_b + eu4::OFF_Idler_PopupMgr);
    if (popup_mgr && (popup_mgr[0x48] != 0 ||
                      *reinterpret_cast<void* const*>(popup_mgr) != *reinterpret_cast<void* const*>(popup_mgr + 8))) {
        return false;
    }

    const uint8_t* lobby = *reinterpret_cast<const uint8_t* const*>(idler_b + eu4::OFF_Idler_LobbyChat);
    if (lobby && lobby[0xBD] != 0) return false;

    const uint8_t* console = *reinterpret_cast<const uint8_t* const*>(idler_b + eu4::OFF_Idler_MenuConsole);
    if (console && console[0xF5] != 0) return false;

    if (HasPendingUserInputMessage()) return false;

    return true;
}

bool ShouldSkipForegroundVisuals(void* idler, double now_ms) {
    if (!CheckForegroundVisualSafetyInvariants(idler)) {
        return false;
    }
    if (GetInputIdleMs() < g_cfg.fg_idle_grace_ms) {
        return false;
    }

    const double last_r = BitsToDouble(g_last_render_ms_bits.load(std::memory_order_relaxed));
    if (last_r <= 0.0 || (now_ms - last_r) >= g_cfg.fg_speed5_render_ms) {
        return false;
    }

    return true;
}

// Evaluates per-frame foreground skip decision once post-tick, and always cheaply re-verifies
// volatile post-CheckAutoSave / post-GameState::Update / input flags before skipping.
bool EvalFgSkipCached() {
    if (tl_in_yield || !g_cfg.fg_speed5_decouple || !tl_active_idler) {
        return false;
    }
    if (tl_fg_skip_cached == 0) {
        return false;
    }
    if (tl_fg_skip_cached == 1) {
        if (!CheckForegroundVisualSafetyInvariants(tl_active_idler)) {
            tl_fg_skip_cached = 0;
            return false;
        }
        return true;
    }
    const bool skip = ShouldSkipForegroundVisuals(tl_active_idler, NowMs());
    tl_fg_skip_cached = skip ? 1 : 0;
    return skip;
}

// SEH-guarded verification that no newly fired player event is waiting to be shown by CInGameIdler::Idle.
bool HasNoUnshownPlayerEvents(uintptr_t gs, void* idler) {
    if (!gs || !idler || !g_eu4_base) return false;

    uint8_t obs_flag1 = 0;
    uint8_t obs_flag2 = 0;
    if (!eu4::SafeReadPod(gs + 0x1E66u, obs_flag1) || !eu4::SafeReadPod(gs + 0x1E6Fu, obs_flag2)) {
        return false;
    }
    uint64_t tag = 0;
    const uintptr_t tag_addr = (obs_flag1 == 7u && obs_flag2 != 0u) ? (gs + 0x1E68u) : (gs + 0x1E60u);
    if (!eu4::SafeReadPod(tag_addr, tag)) return false;

    uintptr_t beg = 0;
    uintptr_t end = 0;
    const uintptr_t ib = reinterpret_cast<uintptr_t>(idler);
    if (!eu4::SafeReadPod(ib + eu4::OFF_Idler_ShownEventsBeg, beg) ||
        !eu4::SafeReadPod(ib + eu4::OFF_Idler_ShownEventsBeg + 8u, end)) {
        return false;
    }
    if (end < beg || ((end - beg) & 7u) != 0u) return false;
    const size_t shown_cnt = static_cast<size_t>((end - beg) >> 3);

    const int16_t cid = static_cast<int16_t>(tag >> 32);
    uintptr_t cm = 0;
    uintptr_t c_arr = 0;
    int32_t c_cnt = 0;
    if (!eu4::SafeReadPod(g_eu4_base + eu4::RVA_g_CountryMgr, cm) || !cm) return false;
    if (!eu4::SafeReadPod(cm + eu4::OFF_CountryMgr_Array, c_arr) || !c_arr) return false;
    if (!eu4::SafeReadPod(cm + eu4::OFF_CountryMgr_Array + 0x0Cu, c_cnt)) return false;

    if (cid < 0 || cid >= c_cnt) {
        return shown_cnt == 0u;
    }

    uintptr_t player_ctry = 0;
    if (!eu4::SafeReadPod(c_arr + static_cast<size_t>(cid) * 8u, player_ctry) || !player_ctry) {
        return false;
    }

    uintptr_t node = 0;
    if (!eu4::SafeReadPod(player_ctry + 0x18D8u, node)) return false;
    if (!node) {
        return shown_cnt == 0u;
    }

    size_t pending_cnt = 0u;
    while (node) {
        if (pending_cnt >= 256u) return false;
        uintptr_t ev_ptr = 0;
        if (!eu4::SafeReadPod(node, ev_ptr)) return false;
        bool found = false;
        for (size_t i = 0; i < shown_cnt; ++i) {
            uintptr_t shown_ptr = 0;
            if (!eu4::SafeReadPod(beg + i * 8u, shown_ptr)) return false;
            if (shown_ptr == ev_ptr) {
                found = true;
                break;
            }
        }
        if (!found) return false;
        ++pending_cnt;
        uintptr_t next_node = 0;
        if (!eu4::SafeReadPod(node + 0x10u, next_node)) return false;
        node = next_node;
    }
    return pending_cnt == shown_cnt;
}

bool IsStrictSinglePlayerSession(const uint8_t* session, uintptr_t gs) {
    if (!session || !gs) return false;
    const uintptr_t s = reinterpret_cast<uintptr_t>(session);
    int32_t s48 = 0, s4c = 0;
    uint8_t s55 = 0, s7d4 = 0, s841 = 0;
    if (!eu4::SafeReadPod(s + 0x48u, s48) || s48 != 6) return false;
    if (!eu4::SafeReadPod(s + 0x4Cu, s4c) || s4c != 2) return false;
    if (!eu4::SafeReadPod(s + 0x55u, s55) || s55 != 1u) return false;
    if (!eu4::SafeReadPod(s + 0x7D4u, s7d4) || s7d4 != 0u) return false;
    if (!eu4::SafeReadPod(s + 0x841u, s841) || s841 != 0u) return false;

    int32_t human_cnt = 0, speed = 0;
    uint8_t blocked = 0, paused = 0;
    if (!eu4::SafeReadPod(gs + 0xA60u, human_cnt) || human_cnt > 1) return false;
    if (!eu4::SafeReadPod(gs + 0x1E10u, blocked) || blocked != 0u) return false;
    if (!eu4::SafeReadPod(gs + 0x1ED1u, paused) || paused != 0u) return false;
    if (!eu4::SafeReadPod(gs + eu4::OFF_GameState_Speed, speed) || speed != 4) return false;
    return true;
}

void __fastcall Hook_AppUpdateOneFrame(void* app, uint8_t unfocused) {
    if (!app) {
        g_orig_app_update(app, unfocused);
        return;
    }

    auto* app_bytes = reinterpret_cast<uint8_t*>(app);
    const bool minimized = (app_bytes[eu4::OFF_App_Minimized] != 0);
    const bool prev_min = g_app_minimized.exchange(minimized, std::memory_order_relaxed);
    const bool bg_unfocused = !IsProcessForeground(!g_app_unfocused.load(std::memory_order_relaxed));
    const bool prev_unf = g_app_unfocused.exchange(bg_unfocused, std::memory_order_relaxed);
    if ((prev_min && !minimized) || (prev_unf && !bg_unfocused)) {
        g_last_render_ms_bits.store(0u, std::memory_order_relaxed);
        g_last_bg_yield_ms_bits.store(0u, std::memory_order_relaxed);
    }

    uint8_t saved_bg = app_bytes[eu4::OFF_App_RunInBackground];
    bool forced_bg = false;

    // Only unthrottle background when actively simulating so paused/menu stays low-power
    // and foreground DeviceLost recovery is never interfered with.
    if (g_cfg.unthrottle_background && saved_bg == 0 && (minimized || bg_unfocused)) {
        double now = NowMs();
        if (IsSimRecentlyActive(now)) {
            app_bytes[eu4::OFF_App_RunInBackground] = 1;
            forced_bg = true;
            g_bg_unthrottled_frames.fetch_add(1u, std::memory_order_relaxed);
        }
    }

    g_orig_app_update(app, unfocused);

    if (forced_bg && app_bytes[eu4::OFF_App_RunInBackground] == 1) {
        app_bytes[eu4::OFF_App_RunInBackground] = saved_bg;
    }
}

void __fastcall Hook_YieldToRender(void* game_state, uint8_t force_flag, void* arg3, int32_t arg4) {
    g_yield_calls.fetch_add(1u, std::memory_order_relaxed);
    double now = NowMs();
    g_last_sim_active_ms_bits.store(DoubleToBits(now), std::memory_order_relaxed);

    if (tl_in_yield) {
        g_orig_yield(game_state, force_flag, arg3, arg4);
        return;
    }

    // Background mid-tick skip: respects force_flag == 0 and periodically yields to keep Win32 responsive.
    if (g_cfg.unthrottle_background && force_flag == 0 &&
        (g_app_minimized.load(std::memory_order_relaxed) || g_app_unfocused.load(std::memory_order_relaxed))) {
        const double bg_ms = (g_cfg.bg_render_interval_ms > 0.0) ? g_cfg.bg_render_interval_ms : 350.0;
        const double last_r = BitsToDouble(g_last_render_ms_bits.load(std::memory_order_relaxed));
        const double last_by = BitsToDouble(g_last_bg_yield_ms_bits.load(std::memory_order_relaxed));
        const double last_bg = (last_by > last_r) ? last_by : last_r;
        if (last_bg > 0.0 && (now - last_bg) < bg_ms) {
            g_yield_skipped.fetch_add(1u, std::memory_order_relaxed);
            return;
        }
        if (IsProcessForeground(false)) {
            g_app_unfocused.store(false, std::memory_order_relaxed);
            g_last_render_ms_bits.store(0u, std::memory_order_relaxed);
            g_last_bg_yield_ms_bits.store(0u, std::memory_order_relaxed);
        } else {
            g_last_bg_yield_ms_bits.store(DoubleToBits(now), std::memory_order_relaxed);
        }
    }

    if ((g_cfg.speed5_governor || g_cfg.fg_speed5_decouple) && game_state) {
        auto* gs = reinterpret_cast<uint8_t*>(game_state);
        const void* has_render = *reinterpret_cast<void* const*>(gs + eu4::OFF_GameState_HasRender);
        const int32_t speed = *reinterpret_cast<const int32_t*>(gs + eu4::OFF_GameState_Speed);

        if (speed == 4 && has_render != nullptr) {
            const uint32_t grace_ms = g_cfg.fg_speed5_decouple ? g_cfg.fg_idle_grace_ms : g_cfg.idle_input_grace_ms;
            const bool idle = IsUserIdleForGovernor(now, grace_ms, g_cfg.fg_speed5_decouple);
            const double idle_ms = g_cfg.fg_speed5_decouple
                ? g_cfg.fg_speed5_render_ms
                : ((g_cfg.speed5_yield_ms > 0.0) ? g_cfg.speed5_yield_ms : 25.0);
            const double target_ms = idle ? idle_ms : 16.0;
            double last_r = BitsToDouble(g_last_render_ms_bits.load(std::memory_order_relaxed));

            if (last_r > 0.0) {
                double dt = now - last_r;
                if (dt < target_ms && force_flag == 0) {
                    g_yield_skipped.fetch_add(1u, std::memory_order_relaxed);
                    return;
                }
                if (dt >= target_ms && target_ms < 50.0) {
                    auto* p_last = reinterpret_cast<double*>(gs + eu4::OFF_GameState_LastRender);
                    if (*p_last > 1.0) {
                        *p_last -= 1.0;
                    }
                }
            }
        }
    }

    eu4::ScopedBoolGuard yield_guard(tl_in_yield);
    g_orig_yield(game_state, force_flag, arg3, arg4);
}

uint64_t __fastcall Hook_InGameIdle(void* idler, uint8_t bUpdateSession) {
    ScopedIdleContext ctx(idler);
    return g_orig_idle(idler, bUpdateSession);
}

template <auto& OrigFn, auto& SkipStat>
void __fastcall Hook_ThrottledUiUpdate(void* obj) {
    if (EvalFgSkipCached()) {
        SkipStat.fetch_add(1u, std::memory_order_relaxed);
        return;
    }
    OrigFn(obj);
}

void __fastcall Hook_InGameRender(void* idler) {
    g_render_calls.fetch_add(1u, std::memory_order_relaxed);

    // Never skip based on !IsGfxDeviceReady(): in Exclusive Fullscreen, Alt-Tab sets DeviceReady = 0,
    // and InGameIdler_Render is the call path that invokes GfxDX9_Reset to restore DeviceReady = 1.
    if (g_cfg.unthrottle_background && g_app_minimized.load(std::memory_order_relaxed)) {
        if (IsSimRecentlyActive(NowMs())) {
            g_render_bg_skipped.fetch_add(1u, std::memory_order_relaxed);
            return;
        }
    }

    if (!tl_in_yield && EvalFgSkipCached()) {
        g_fg_render_skipped.fetch_add(1u, std::memory_order_relaxed);
        return;
    }

    g_orig_render(idler);
    g_last_render_ms_bits.store(DoubleToBits(NowMs()), std::memory_order_relaxed);
    if (tl_active_idler != nullptr) {
        tl_fg_skip_cached = 0;
    }
}

uint8_t __fastcall Hook_UpdateSession(void* app) {
    uint8_t ret = g_orig_update_session(app);

    if (tl_in_multi_tick || !app || !g_eu4_base || !g_cfg.speed5_multi_tick || !g_cfg.fg_speed5_decouple) {
        return ret;
    }

    const uintptr_t app_u = reinterpret_cast<uintptr_t>(app);
    uintptr_t session_u = 0;
    uintptr_t idler_u = 0;
    if (!eu4::SafeReadPod(app_u + 0x370u, session_u) || !eu4::SafeReadPod(app_u + 0x40u, idler_u)) {
        return ret;
    }
    auto* session = reinterpret_cast<const uint8_t*>(session_u);
    auto* idler = reinterpret_cast<void*>(idler_u);
    if (!session || !idler || (g_idle_hooked && idler != tl_active_idler)) {
        return ret;
    }

    uintptr_t gs = 0;
    if (!eu4::SafeReadPod(g_eu4_base + eu4::RVA_g_GameState, gs) || !gs) {
        return ret;
    }
    if (!IsStrictSinglePlayerSession(session, gs)) {
        return ret;
    }

    const auto fn_gs_update = reinterpret_cast<FnGameStateUpdate>(g_eu4_base + eu4::RVA_Fn_GameStateUpdate);
    const double batch_t0 = NowMs();
    const int32_t max_extra = g_cfg.speed5_max_batch; // clamped [1, 4]

    eu4::ScopedBoolGuard multi_guard(tl_in_multi_tick);
    for (int32_t extra = 0; extra < max_extra; ++extra) {
        const double now = NowMs();
        if ((now - batch_t0) >= 40.0) break;
        if (HasPendingUserInputMessage()) break;

        if (!eu4::SafeReadPod(app_u + 0x370u, session_u) || !eu4::SafeReadPod(app_u + 0x40u, idler_u)) break;
        session = reinterpret_cast<const uint8_t*>(session_u);
        idler = reinterpret_cast<void*>(idler_u);
        if (!session || !idler || (g_idle_hooked && idler != tl_active_idler)) break;

        if (!eu4::SafeReadPod(g_eu4_base + eu4::RVA_g_GameState, gs) || !gs) break;
        if (!IsStrictSinglePlayerSession(session, gs)) break;
        if (!ShouldSkipForegroundVisuals(idler, now)) break;

        int32_t raw_date = 0;
        if (!eu4::SafeReadPod(gs + eu4::OFF_GameState_Date, raw_date)) break;
        const eu4::DecodedDate cur_d  = eu4::DecodeEu4Date(raw_date);
        const eu4::DecodedDate next_d = eu4::DecodeEu4Date(raw_date + 24);
        if (cur_d.day == 1 || next_d.day == 1) break;

        if (!HasNoUnshownPlayerEvents(gs, idler)) break;

        fn_gs_update(reinterpret_cast<void*>(gs), 0.0f);
        ret = g_orig_update_session(app);
        g_multi_tick_batched.fetch_add(1u, std::memory_order_relaxed);

        int32_t after_date = 0;
        if (!eu4::SafeReadPod(gs + eu4::OFF_GameState_Date, after_date) || after_date == raw_date) {
            break;
        }
    }
    tl_fg_skip_cached = -1;
    return ret;
}

} // namespace

void NotifySimulationActive() {
    if (g_qpc_to_ms > 0.0) {
        g_last_sim_active_ms_bits.store(DoubleToBits(NowMs()), std::memory_order_relaxed);
    }
    tl_fg_skip_cached = -1;
}

bool IsSkippingForegroundVisuals() {
    return EvalFgSkipCached();
}

void NotifyFgOutlinerSkipped() {
    g_fg_outliner_skipped.fetch_add(1u, std::memory_order_relaxed);
}

void DumpFrameGovernorStats() {
    if (!g_cfg.log_path[0]) return;
    const FrameGovernorStats s = GetFrameGovernorStats();
    char buf[384];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE,
        EU4_PERF_LOG_PREFIX " [FrameGovernor] Stats: yield=%llu (skip=%llu) | render=%llu (fgSkip=%llu, bgSkip=%llu) | fgHudSkip(Alert=%llu, TopBar=%llu, HRE=%llu, Outliner=%llu) | multiTick=%llu | bgUnthrottled=%llu",
        static_cast<unsigned long long>(s.yield_calls),
        static_cast<unsigned long long>(s.yield_skipped),
        static_cast<unsigned long long>(s.render_calls),
        static_cast<unsigned long long>(s.fg_render_skipped),
        static_cast<unsigned long long>(s.render_bg_skipped),
        static_cast<unsigned long long>(s.fg_alert_skipped),
        static_cast<unsigned long long>(s.fg_topbar_skipped),
        static_cast<unsigned long long>(s.fg_hrestrip_skipped),
        static_cast<unsigned long long>(s.fg_outliner_skipped),
        static_cast<unsigned long long>(s.multi_tick_batched),
        static_cast<unsigned long long>(s.bg_unthrottled_frames));
    eu4_log::AppendLinePath(g_cfg.log_path, buf);
}

bool InitFrameGovernor(uintptr_t eu4_base, const FrameGovernorConfig& cfg) {
    g_cfg = cfg;
    g_eu4_base = eu4_base;
    if (!cfg.enabled || !eu4_base) return false;

    if (!(g_cfg.fg_speed5_render_ms > 0.0)) {
        g_cfg.fg_speed5_render_ms = 66.0;
    } else if (g_cfg.fg_speed5_render_ms < 33.0) {
        g_cfg.fg_speed5_render_ms = 33.0;
    } else if (g_cfg.fg_speed5_render_ms > 125.0) {
        g_cfg.fg_speed5_render_ms = 125.0;
    }

    if (g_cfg.speed5_max_batch < 1) {
        g_cfg.speed5_max_batch = 1;
    } else if (g_cfg.speed5_max_batch > 4) {
        g_cfg.speed5_max_batch = 4;
    }

    if (!(g_cfg.bg_render_interval_ms > 0.0)) {
        g_cfg.bg_render_interval_ms = 350.0;
    }

    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    g_qpc_to_ms = (freq.QuadPart > 0) ? (1000.0 / static_cast<double>(freq.QuadPart)) : 0.0;
    g_cur_pid = GetCurrentProcessId();

    if (g_cfg.unthrottle_background || g_cfg.fg_speed5_decouple) {
        g_app_hooked = eu4::InstallNear5Typed(
            eu4_base, eu4::kHookAppUpdateOneFrame, &Hook_AppUpdateOneFrame, &g_orig_app_update);
    }

    if (g_cfg.speed5_governor || g_cfg.unthrottle_background || g_cfg.fg_speed5_decouple) {
        g_yield_hooked = eu4::InstallNear5Typed(
            eu4_base, eu4::kHookYieldToRender, &Hook_YieldToRender, &g_orig_yield);
        g_render_hooked = eu4::InstallNear5Typed(
            eu4_base, eu4::kHookInGameRender, &Hook_InGameRender, &g_orig_render);
    }

    if (g_cfg.fg_speed5_decouple) {
        g_idle_hooked = eu4::InstallNear5Typed(
            eu4_base, eu4::kHookInGameIdle, &Hook_InGameIdle, &g_orig_idle);
        if (g_idle_hooked) {
            g_alert_hooked = eu4::InstallNear5Typed(
                eu4_base, eu4::kHookAlertMgrUpdate,
                &Hook_ThrottledUiUpdate<g_orig_alert_update, g_fg_alert_skipped>, &g_orig_alert_update);
            g_topbar_hooked = eu4::InstallNear5Typed(
                eu4_base, eu4::kHookTopBarUpdate,
                &Hook_ThrottledUiUpdate<g_orig_topbar_update, g_fg_topbar_skipped>, &g_orig_topbar_update);
            g_hrestrip_hooked = eu4::InstallNear5Typed(
                eu4_base, eu4::kHookHREStripUpdate,
                &Hook_ThrottledUiUpdate<g_orig_hrestrip_update, g_fg_hrestrip_skipped>, &g_orig_hrestrip_update);
        }
    }

    if (g_cfg.speed5_multi_tick && g_cfg.fg_speed5_decouple && g_idle_hooked) {
        g_session_hooked = eu4::InstallNear5Typed(
            eu4_base, eu4::kHookUpdateSession, &Hook_UpdateSession, &g_orig_update_session);
    }

    if (g_cfg.log_path[0]) {
        char buf[448];
        _snprintf_s(buf, sizeof(buf), _TRUNCATE,
            EU4_PERF_LOG_PREFIX " [FrameGovernor] Speed5=%s (yield=%.0fms), FgDecouple=%s (%.0fms, grace=%ums | Idle=%s Alert=%s TopBar=%s HRE=%s), MultiTick=%s (max=%d, Sess=%s), BgUnthrottle=%s (App=%s Yield=%s Render=%s)",
            g_cfg.speed5_governor ? "ON" : "OFF",
            g_cfg.speed5_yield_ms,
            g_cfg.fg_speed5_decouple ? "ON" : "OFF",
            g_cfg.fg_speed5_render_ms,
            g_cfg.fg_idle_grace_ms,
            g_idle_hooked ? "OK" : "OFF",
            g_alert_hooked ? "OK" : "OFF",
            g_topbar_hooked ? "OK" : "OFF",
            g_hrestrip_hooked ? "OK" : "OFF",
            g_cfg.speed5_multi_tick ? "ON" : "OFF",
            g_cfg.speed5_max_batch,
            g_session_hooked ? "OK" : "OFF",
            g_cfg.unthrottle_background ? "ON" : "OFF",
            g_app_hooked ? "OK" : "OFF",
            g_yield_hooked ? "OK" : "OFF",
            g_render_hooked ? "OK" : "OFF");
        eu4_log::AppendLinePath(g_cfg.log_path, buf);
    }

    return g_app_hooked || g_yield_hooked || g_render_hooked ||
           g_idle_hooked || g_alert_hooked || g_topbar_hooked ||
           g_hrestrip_hooked || g_session_hooked;
}

void ShutdownFrameGovernor(bool process_terminating) {
    (void)process_terminating;
    if (g_render_calls.load(std::memory_order_relaxed) > 0 ||
        g_yield_calls.load(std::memory_order_relaxed) > 0) {
        DumpFrameGovernorStats();
    }
    g_app_hooked      = false;
    g_yield_hooked    = false;
    g_render_hooked   = false;
    g_idle_hooked     = false;
    g_alert_hooked    = false;
    g_topbar_hooked   = false;
    g_hrestrip_hooked = false;
    g_session_hooked  = false;
}

FrameGovernorStats GetFrameGovernorStats() {
    FrameGovernorStats s{};
    s.yield_calls           = g_yield_calls.load(std::memory_order_relaxed);
    s.yield_skipped         = g_yield_skipped.load(std::memory_order_relaxed);
    s.render_calls          = g_render_calls.load(std::memory_order_relaxed);
    s.fg_render_skipped     = g_fg_render_skipped.load(std::memory_order_relaxed);
    s.render_coalesced      = s.fg_render_skipped;
    s.render_bg_skipped     = g_render_bg_skipped.load(std::memory_order_relaxed);
    s.bg_unthrottled_frames = g_bg_unthrottled_frames.load(std::memory_order_relaxed);
    s.fg_alert_skipped      = g_fg_alert_skipped.load(std::memory_order_relaxed);
    s.fg_topbar_skipped     = g_fg_topbar_skipped.load(std::memory_order_relaxed);
    s.fg_hrestrip_skipped   = g_fg_hrestrip_skipped.load(std::memory_order_relaxed);
    s.fg_outliner_skipped   = g_fg_outliner_skipped.load(std::memory_order_relaxed);
    s.multi_tick_batched    = g_multi_tick_batched.load(std::memory_order_relaxed);
    return s;
}

} // namespace eu4_frame
