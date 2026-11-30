#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "profiler.h"
#include "var_accel.h"
#include "mt_custom.h"
#include "mod_detect.h"
#include "async_log.h"
#include "compat_shield.h"
#include "os_tune.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

enum class RunMode { Disabled, Profile, Verify, Accel };
RunMode g_run_mode = RunMode::Disabled;
bool g_initialized = false;

void GetDllDirectory(HMODULE hMod, char* out, size_t out_sz) {
    char path[MAX_PATH] = {};
    GetModuleFileNameA(hMod, path, MAX_PATH);
    char* slash = strrchr(path, '\\');
    if (slash) *(slash + 1) = '\0';
    else path[0] = '\0';
    strncpy_s(out, out_sz, path, _TRUNCATE);
}

void InitPlugin(HMODULE hMod) {
    if (g_initialized) return;
    g_initialized = true;

    char dir[MAX_PATH] = {};
    GetDllDirectory(hMod, dir, sizeof(dir));

    char ini[MAX_PATH] = {};
    sprintf_s(ini, "%seu4_perf_accel.ini", dir);

    int enabled = GetPrivateProfileIntA("general", "enabled", 1, ini);
    if (!enabled) return;

    char mode_str[32] = {};
    GetPrivateProfileStringA("general", "mode", "accel", mode_str, sizeof(mode_str), ini);

    uintptr_t eu4_base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    if (!eu4_base) return;

    eu4_log::InitAsyncLogger();
    eu4_ostune::InitOsTune();
    auto pe_id = eu4_compat::InitCompatShield(eu4_base, reinterpret_cast<uintptr_t>(hMod));

    if (_stricmp(mode_str, "profile") == 0) {
        g_run_mode = RunMode::Profile;
        eu4_prof::ProfilerConfig cfg{};
        cfg.enabled = true;
        cfg.profile_detail = GetPrivateProfileIntA("profile", "detail", 1, ini);
        char min_ms_buf[32] = {};
        GetPrivateProfileStringA("profile", "log_min_day_ms", "2.0", min_ms_buf, sizeof(min_ms_buf), ini);
        cfg.log_min_day_ms = atof(min_ms_buf);
        sprintf_s(cfg.log_path, "%seu4_perf_accel.log", dir);
        sprintf_s(cfg.csv_path, "%seu4_perf_profile.csv", dir);
        sprintf_s(cfg.summary_path, "%seu4_perf_summary.txt", dir);
        eu4_prof::InitProfiler(eu4_base, cfg);
        return;
    }

    if (_stricmp(mode_str, "verify") == 0 || _stricmp(mode_str, "accel") == 0) {
        bool is_verify = (_stricmp(mode_str, "verify") == 0);
        g_run_mode = is_verify ? RunMode::Verify : RunMode::Accel;

        char profile_str[32] = {};
        GetPrivateProfileStringA("general", "profile", "auto", profile_str, sizeof(profile_str), ini);

        char exe_dir[MAX_PATH] = {};
        GetDllDirectory(GetModuleHandleA(nullptr), exe_dir, sizeof(exe_dir));

        bool use_custom = (_stricmp(profile_str, "custom") == 0);
        bool enable_heavy_script = false;
        eu4_detect::ModDetectResult det{};
        const char* chosen_label = "CUSTOM";

        if (!use_custom) {
            if (_stricmp(profile_str, "mt30") == 0 || _stricmp(profile_str, "mt") == 0 || _stricmp(profile_str, "full") == 0) {
                enable_heavy_script = true;
                chosen_label = "MT30 (forced)";
            } else if (_stricmp(profile_str, "universal") == 0 || _stricmp(profile_str, "native") == 0) {
                enable_heavy_script = false;
                chosen_label = "UNIVERSAL_NATIVE (forced)";
            } else {

                det = eu4_detect::DetectActiveModProfile(exe_dir);
                enable_heavy_script = det.is_heavy_script;
                chosen_label = enable_heavy_script ? "MT30 (auto-detected)" : "UNIVERSAL_NATIVE (auto-detected)";
            }
        }

        eu4_accel::AccelConfig acfg{};
        acfg.verify_mode = is_verify;
        acfg.log_bench    = (GetPrivateProfileIntA("accel", "log_bench", 0, ini) != 0);
        acfg.deep_xray    = (GetPrivateProfileIntA("accel", "deep_xray", 0, ini) != 0);
        acfg.startup_xray = (GetPrivateProfileIntA("accel", "startup_xray", 0, ini) != 0);

        if (use_custom || is_verify) {
            acfg.fast_variables       = (GetPrivateProfileIntA("universal", "fast_variables", 1, ini) != 0);
            acfg.fast_save_load       = (GetPrivateProfileIntA("universal", "fast_save_load", 1, ini) != 0);
            acfg.bytecode_effects     = (GetPrivateProfileIntA("universal", "bytecode_effects", 1, ini) != 0);
            acfg.x64_jit              = (GetPrivateProfileIntA("universal", "x64_jit", 1, ini) != 0);
            acfg.bytecode_triggers    = (GetPrivateProfileIntA("universal", "bytecode_triggers", 1, ini) != 0);
            acfg.fast_localvar        = (GetPrivateProfileIntA("universal", "fast_localvar", 1, ini) != 0);
            acfg.simd_flags           = (GetPrivateProfileIntA("universal", "simd_flags", 1, ini) != 0);
            acfg.fast_slab_alloc      = (GetPrivateProfileIntA("universal", "fast_slab_alloc", 1, ini) != 0);
            acfg.estate_batch         = (GetPrivateProfileIntA("universal", "estate_batch", 1, ini) != 0);
            acfg.prov_mod_opt         = (GetPrivateProfileIntA("universal", "prov_mod_opt", 1, ini) != 0);
            acfg.country_mod_opt      = (GetPrivateProfileIntA("universal", "country_mod_opt", 1, ini) != 0);
            acfg.fast_while_loop      = (GetPrivateProfileIntA("universal", "fast_while_loop", 1, ini) != 0);
            acfg.fast_mod_triggers    = (GetPrivateProfileIntA("universal", "fast_mod_triggers", 1, ini) != 0);
            acfg.fast_event_triggers  = (GetPrivateProfileIntA("universal", "fast_event_triggers", 1, ini) != 0);
            acfg.fast_native_triggers = (GetPrivateProfileIntA("universal", "fast_native_triggers", 1, ini) != 0);
        } else {
            // Layer 1B (Heavy Script / FlatTable / Mod-Batch / Trigger-JIT / mimalloc) — MT30 / heavy scripted_effects mods only.
            // Proven via live same-bookmark A/B across 3 major mods:
            //   - FY2000 1568: Trigger-JIT without FlatTable adds 4.89MB I-cache bloat (+12.3% slower).
            //   - Anbennar 1444: Tier-0 Event/Flag/Mod VTable detours (262M calls on tiny 2-8 flag arrays) add +1.70 ms/day (+2.9% slower).
            //   - WFJM 1405 / FY2000 1568 / Anbennar 1444: mimalloc yields 0.0% net gain vs Windows LFH on standard mods.
            // So UNIVERSAL_NATIVE stays strictly pure native C++ algorithm fixes + zero-frame assembly leaf stubs (0 VTable, 0 ntdll, 0 JIT)!
            acfg.fast_variables       = enable_heavy_script;
            acfg.fast_save_load       = enable_heavy_script;
            acfg.bytecode_effects     = enable_heavy_script;
            acfg.x64_jit              = enable_heavy_script;
            acfg.bytecode_triggers    = enable_heavy_script;
            acfg.fast_localvar        = enable_heavy_script;
            acfg.simd_flags           = enable_heavy_script;
            acfg.fast_slab_alloc      = enable_heavy_script;
            acfg.estate_batch         = enable_heavy_script;
            acfg.prov_mod_opt         = enable_heavy_script;
            acfg.country_mod_opt      = enable_heavy_script;
            acfg.fast_while_loop      = enable_heavy_script;
            acfg.fast_mod_triggers    = enable_heavy_script;
            acfg.fast_event_triggers  = enable_heavy_script;
            acfg.fast_native_triggers = enable_heavy_script;
        }

        acfg.fast_refresh_knowledge = (GetPrivateProfileIntA("universal", "fast_refresh_knowledge", 1, ini) != 0);
        acfg.fast_truce_check       = (GetPrivateProfileIntA("universal", "fast_truce_check", 1, ini) != 0);
        acfg.fast_rel_noop          = (GetPrivateProfileIntA("universal", "fast_rel_noop", 1, ini) != 0);
        acfg.fast_ai_prov_val       = (GetPrivateProfileIntA("universal", "fast_ai_prov_val", 1, ini) != 0);
        acfg.fast_parser            = (GetPrivateProfileIntA("universal", "fast_parser", 1, ini) != 0);
        acfg.verify_rk              = (GetPrivateProfileIntA("universal", "verify_rk", 0, ini) != 0);

        char min_ms_buf[32] = {};
        GetPrivateProfileStringA("profile", "log_min_day_ms", "2.0", min_ms_buf, sizeof(min_ms_buf), ini);
        acfg.log_min_day_ms = atof(min_ms_buf);

        sprintf_s(acfg.log_path, "%seu4_perf_accel.log", dir);
        sprintf_s(acfg.verify_log_path, "%seu4_perf_verify.log", dir);
        sprintf_s(acfg.summary_path, "%seu4_perf_accel_summary.txt", dir);
        sprintf_s(acfg.csv_path, "%seu4_perf_accel_days.csv", dir);
        sprintf_s(acfg.xray_path, "%seu4_perf_xray_v62.txt", dir);
        sprintf_s(acfg.startup_xray_path, "%seu4_perf_startup_xray.txt", dir);

        {
            char pbuf[512];
            sprintf_s(pbuf, "[v2.0] [OSTune] %s", eu4_ostune::GetTopologyInfo().summary);
            eu4_log::AppendLinePath(acfg.log_path, pbuf);
            sprintf_s(pbuf, "[v2.0] [CompatShield] %s", pe_id.summary);
            eu4_log::AppendLinePath(acfg.log_path, pbuf);
            if (det.matched_mod_name[0]) {
                sprintf_s(pbuf, "[Profile] %s | matched=\"%s\" (%s)", chosen_label, det.matched_mod_name, det.reason);
            } else if (det.reason[0]) {
                sprintf_s(pbuf, "[Profile] %s | %s", chosen_label, det.reason);
            } else {
                sprintf_s(pbuf, "[Profile] %s", chosen_label);
            }
            eu4_log::AppendLinePath(acfg.log_path, pbuf);
        }

        if (eu4_accel::InitVarAccel(eu4_base, acfg) && !is_verify) {
            mt_custom::MtCustomConfig mcfg{};
            if (use_custom) {
                // mt_custom depends on FlatTable AST cache + CFlags mutator hooks (both gated on fast_variables).
                mcfg.enabled        = acfg.fast_variables && (GetPrivateProfileIntA("mt_custom", "enabled", 1, ini) != 0);
                mcfg.loop_prefilter = (GetPrivateProfileIntA("mt_custom", "loop_prefilter", 1, ini) != 0);
                mcfg.formula_hooks  = (GetPrivateProfileIntA("mt_custom", "formula_hooks", 1, ini) != 0);
                mcfg.verify_formula = (GetPrivateProfileIntA("mt_custom", "verify_formula", 0, ini) != 0);
                mcfg.log_loop_stats = (GetPrivateProfileIntA("mt_custom", "log_loop_stats", 0, ini) != 0);
            } else {
                mcfg.enabled        = enable_heavy_script;
                mcfg.loop_prefilter = enable_heavy_script;
                mcfg.formula_hooks  = enable_heavy_script;
                mcfg.verify_formula = false;
                mcfg.log_loop_stats = acfg.log_bench && enable_heavy_script;
            }
            sprintf_s(mcfg.stats_path, "%seu4_perf_mt_custom.txt", dir);
            mt_custom::InitMtCustom(eu4_base, mcfg);
        }
        eu4_log::FlushAll();
    }
}

void ShutdownPlugin(bool process_terminating) {
    if (!g_initialized) return;
    if (g_run_mode == RunMode::Profile) {
        eu4_prof::ShutdownProfiler(process_terminating);
    } else if (g_run_mode == RunMode::Verify || g_run_mode == RunMode::Accel) {
        if (g_run_mode == RunMode::Accel) mt_custom::ShutdownMtCustom();
        eu4_accel::ShutdownVarAccel(process_terminating);
    }
    eu4_compat::ShutdownCompatShield(process_terminating);
    eu4_log::ShutdownAsyncLogger(process_terminating);
    g_initialized = false;
}

}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        InitPlugin(hinstDLL);
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        // When lpvReserved != nullptr, the process is terminating; flush logs only without suspending threads.
        ShutdownPlugin(lpvReserved != nullptr);
    }
    return TRUE;
}
