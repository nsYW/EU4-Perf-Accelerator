#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "profiler.h"
#include "eu4_rvas.h"
#include "eu4_version.h"
#include "cpu_features.h"
#include "hook_util.h"
#include "var_accel.h"
#include "mt_custom.h"
#include "mod_detect.h"
#include "async_log.h"
#include "compat_shield.h"
#include "eu4_sigs.h"
#include "os_tune.h"
#include "zip_accel.h"
#include "frame_governor.h"
#include "thread_pool_accel.h"
#include "sim_cache.h"
#include "calcmod_accel.h"
#include "render_accel.h"
#include "deep_probes.h"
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
    _snprintf_s(ini, sizeof(ini), _TRUNCATE, "%seu4_perf_accel.ini", dir);

    int enabled = GetPrivateProfileIntA("general", "enabled", 1, ini);
    if (!enabled) return;

    char mode_str[32] = {};
    GetPrivateProfileStringA("general", "mode", "accel", mode_str, sizeof(mode_str), ini);

    uintptr_t eu4_base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    if (!eu4_base) return;

    eu4_log::InitAsyncLogger();
    eu4_ostune::InitOsTune();
    auto pe_id = eu4_compat::InitCompatShield(eu4_base, reinterpret_cast<uintptr_t>(hMod));
    const bool force_dyn = (GetPrivateProfileIntA("general", "force_dynamic_sigs", 0, ini) != 0);
    bool used_dyn_sigs = false;
    eu4_sigs::SigResolveReport sig_rep{};
    if (pe_id.valid_pe && (force_dyn || eu4::g_active_storefront == eu4::Storefront::Unknown || !pe_id.anchors_ok)) {
        wchar_t wdir[MAX_PATH] = {};
        if (MultiByteToWideChar(CP_ACP, 0, dir, -1, wdir, MAX_PATH) > 0) {
            used_dyn_sigs = true;
            if (eu4_sigs::ResolveAllEu4Symbols(eu4_base, wdir, sig_rep, true) && sig_rep.caps.core_engine) {
                eu4::g_active_storefront = eu4::Storefront::DynamicResolved;
                pe_id.anchors_ok = true;
            }
        }
    }
    if (!pe_id.valid_pe || eu4::g_active_storefront == eu4::Storefront::Unknown || !pe_id.anchors_ok) {
        char log_path[MAX_PATH] = {};
        _snprintf_s(log_path, sizeof(log_path), _TRUNCATE, "%seu4_perf_accel.log", dir);
        char msg[512];
        _snprintf_s(msg, sizeof(msg), _TRUNCATE,
                    EU4_PERF_LOG_PREFIX " [ABORT] Unsupported EU4 binary (%s | sig=%s) — safe 0-patch no-op!",
                    pe_id.summary, used_dyn_sigs ? sig_rep.summary : "not_run");
        eu4_log::AppendLinePath(log_path, msg);
        return;
    }

    if (_stricmp(mode_str, "profile") == 0) {
        g_run_mode = RunMode::Profile;
        eu4_prof::ProfilerConfig cfg{};
        cfg.enabled = true;
        cfg.profile_detail = GetPrivateProfileIntA("profile", "detail", 1, ini);
        char min_ms_buf[32] = {};
        GetPrivateProfileStringA("profile", "log_min_day_ms", "2.0", min_ms_buf, sizeof(min_ms_buf), ini);
        cfg.log_min_day_ms = atof(min_ms_buf);
        _snprintf_s(cfg.log_path, sizeof(cfg.log_path), _TRUNCATE, "%seu4_perf_accel.log", dir);
        _snprintf_s(cfg.csv_path, sizeof(cfg.csv_path), _TRUNCATE, "%seu4_perf_profile.csv", dir);
        _snprintf_s(cfg.summary_path, sizeof(cfg.summary_path), _TRUNCATE, "%seu4_perf_summary.txt", dir);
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
        acfg.allow_mt_custom_hooks  = (!used_dyn_sigs || sig_rep.caps.mt_custom);
        acfg.allow_v4_daily_monthly = (!used_dyn_sigs || sig_rep.caps.v4_daily_monthly);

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
            acfg.fast_event_triggers  = (GetPrivateProfileIntA("universal", "fast_event_triggers", 1, ini) != 0);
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

        _snprintf_s(acfg.log_path, sizeof(acfg.log_path), _TRUNCATE, "%seu4_perf_accel.log", dir);
        _snprintf_s(acfg.verify_log_path, sizeof(acfg.verify_log_path), _TRUNCATE, "%seu4_perf_verify.log", dir);
        _snprintf_s(acfg.summary_path, sizeof(acfg.summary_path), _TRUNCATE, "%seu4_perf_accel_summary.txt", dir);
        _snprintf_s(acfg.csv_path, sizeof(acfg.csv_path), _TRUNCATE, "%seu4_perf_accel_days.csv", dir);
        _snprintf_s(acfg.xray_path, sizeof(acfg.xray_path), _TRUNCATE, "%seu4_perf_xray_v62.txt", dir);
        _snprintf_s(acfg.startup_xray_path, sizeof(acfg.startup_xray_path), _TRUNCATE, "%seu4_perf_startup_xray.txt", dir);

        {
            char pbuf[512];
            const auto& cf = eu4_cpu::GetCpuFeatures();
            _snprintf_s(pbuf, sizeof(pbuf), _TRUNCATE, EU4_PERF_LOG_PREFIX " [CPU] Logical=%u, RAM=%lluMB (low_ram=%d), AVX2+BMI2+POPCNT=%d, SSSE3=%d",
                cf.logical_cpus, static_cast<unsigned long long>(cf.total_phys_mb),
                eu4_cpu::IsLowRamMachine() ? 1 : 0, cf.has_avx2_full ? 1 : 0, cf.has_ssse3 ? 1 : 0);
            eu4_log::AppendLinePath(acfg.log_path, pbuf);
            _snprintf_s(pbuf, sizeof(pbuf), _TRUNCATE, EU4_PERF_LOG_PREFIX " [OSTune] %s", eu4_ostune::GetTopologyInfo().summary);
            eu4_log::AppendLinePath(acfg.log_path, pbuf);
            _snprintf_s(pbuf, sizeof(pbuf), _TRUNCATE, EU4_PERF_LOG_PREFIX " [CompatShield] %s", pe_id.summary);
            eu4_log::AppendLinePath(acfg.log_path, pbuf);
            if (used_dyn_sigs) {
                _snprintf_s(pbuf, sizeof(pbuf), _TRUNCATE, EU4_PERF_LOG_PREFIX " [SigEngine] %s", sig_rep.summary);
                eu4_log::AppendLinePath(acfg.log_path, pbuf);
                const auto& scaps = sig_rep.caps;
                if (!scaps.var_accel) { acfg.fast_variables = false; acfg.fast_save_load = false; acfg.fast_localvar = false; }
                if (!scaps.flag_accel) { acfg.simd_flags = false; }
                if (!scaps.bytecode_effects) { acfg.bytecode_effects = false; acfg.x64_jit = false; acfg.fast_while_loop = false; }
                if (!scaps.bytecode_triggers) { acfg.bytecode_triggers = false; acfg.fast_mod_triggers = false; acfg.fast_event_triggers = false; acfg.fast_native_triggers = false; }
                if (!scaps.parser_accel) { acfg.fast_parser = false; }
                if (!scaps.slab_alloc) { acfg.fast_slab_alloc = false; }
                if (!scaps.rk_accel) { acfg.fast_refresh_knowledge = false; acfg.fast_truce_check = false; acfg.fast_rel_noop = false; acfg.fast_ai_prov_val = false; }
                if (!scaps.mt_custom) { acfg.estate_batch = false; acfg.prov_mod_opt = false; acfg.country_mod_opt = false; }
            }
            if (det.matched_mod_name[0]) {
                _snprintf_s(pbuf, sizeof(pbuf), _TRUNCATE, "[Profile] %s | matched=\"%s\" (%s)", chosen_label, det.matched_mod_name, det.reason);
            } else if (det.reason[0]) {
                _snprintf_s(pbuf, sizeof(pbuf), _TRUNCATE, "[Profile] %s | %s", chosen_label, det.reason);
            } else {
                _snprintf_s(pbuf, sizeof(pbuf), _TRUNCATE, "[Profile] %s", chosen_label);
            }
            eu4_log::AppendLinePath(acfg.log_path, pbuf);
        }

        if (eu4_accel::InitVarAccel(eu4_base, acfg) && !is_verify) {
            perf_hook::BeginHookBatch();

            // Universal Compressed Save Parallel Deflate + libdeflate Fast Inflate
            eu4_zip::ZipAccelConfig zcfg{};
            zcfg.enabled          = (GetPrivateProfileIntA("universal", "fast_zip_save", 1, ini) != 0) &&
                                    (!used_dyn_sigs || sig_rep.caps.zip_accel);
            zcfg.parallel_deflate = zcfg.enabled;
            zcfg.fast_inflate     = zcfg.enabled;
            zcfg.max_threads      = GetPrivateProfileIntA("universal", "zip_max_threads", 8, ini);
            strncpy_s(zcfg.log_path, acfg.log_path, _TRUNCATE);
            eu4_zip::InitZipAccel(eu4_base, zcfg);

            // Universal Speed-5 Adaptive Frame Governor, Foreground Decoupling & Safe Background Unthrottle
            eu4_frame::FrameGovernorConfig fcfg{};
            const bool fg_ok           = (!used_dyn_sigs || sig_rep.caps.frame_governor);
            const bool dec_ok          = fg_ok && (!used_dyn_sigs || sig_rep.caps.speed5_decouple);
            fcfg.speed5_governor       = fg_ok && (GetPrivateProfileIntA("universal", "speed5_frame_governor", 1, ini) != 0);
            fcfg.unthrottle_background = fg_ok && (GetPrivateProfileIntA("universal", "unthrottle_background", 1, ini) != 0);
            fcfg.fg_speed5_decouple    = dec_ok && (GetPrivateProfileIntA("universal", "fg_speed5_decouple", 1, ini) != 0);
            fcfg.fg_speed5_render_ms   = static_cast<double>(GetPrivateProfileIntA("universal", "fg_speed5_render_ms", 66, ini));
            fcfg.fg_idle_grace_ms      = static_cast<uint32_t>(GetPrivateProfileIntA("universal", "fg_idle_grace_ms", 400, ini));
            fcfg.speed5_multi_tick     = dec_ok && (GetPrivateProfileIntA("universal", "speed5_multi_tick", 0, ini) != 0);
            fcfg.speed5_max_batch      = GetPrivateProfileIntA("universal", "speed5_max_batch", 3, ini);
            fcfg.enabled               = fcfg.speed5_governor || fcfg.unthrottle_background ||
                                         fcfg.fg_speed5_decouple || fcfg.speed5_multi_tick;
            fcfg.speed5_yield_ms       = static_cast<double>(GetPrivateProfileIntA("universal", "speed5_yield_ms", 25, ini));
            strncpy_s(fcfg.log_path, acfg.log_path, _TRUNCATE);
            eu4_frame::InitFrameGovernor(eu4_base, fcfg);

            // v3.0.0 Main-Thread E-Core Affinity Fix + Deterministic P-Core/X3D Lock-Free ParallelFor
            eu4_parpool::ThreadPoolAccelConfig tpcfg{};
            const bool tp_ok               = (!used_dyn_sigs || sig_rep.caps.v4_parallel_pool);
            tpcfg.fix_main_thread_affinity = tp_ok && (GetPrivateProfileIntA("universal", "fix_main_thread_affinity", 1, ini) != 0);
            tpcfg.hard_pin_perf_cores      = (GetPrivateProfileIntA("universal", "hard_pin_perf_cores", 1, ini) != 0);
            tpcfg.parallel_for_accel       = tp_ok && (GetPrivateProfileIntA("universal", "fast_thread_pool", 1, ini) != 0);
            tpcfg.cap_native_pools         = tp_ok && (GetPrivateProfileIntA("universal", "cap_native_pools", 1, ini) != 0);
            tpcfg.max_threads              = GetPrivateProfileIntA("universal", "parfor_max_threads", 0, ini);
            tpcfg.single_thread_verify     = (GetPrivateProfileIntA("universal", "parfor_single_thread_verify", 0, ini) != 0);
            tpcfg.enabled                  = tpcfg.fix_main_thread_affinity || tpcfg.parallel_for_accel || tpcfg.cap_native_pools;
            tpcfg.log_bench                = acfg.log_bench;
            strncpy_s(tpcfg.log_path, acfg.log_path, _TRUNCATE);
            eu4_parpool::InitThreadPoolAccel(eu4_base, tpcfg);

            eu4_simcache::SimCacheConfig scfg{};
            const bool sc_ok = (!used_dyn_sigs || sig_rep.caps.sim_cache);
            const bool v4_dm_ok = (!used_dyn_sigs || sig_rep.caps.v4_daily_monthly);
            scfg.v4_daily_monthly    = v4_dm_ok;
            scfg.rel_strength_cache  = sc_ok && (GetPrivateProfileIntA("universal", "fast_rel_strength_cache", 1, ini) != 0);
            scfg.prov_dev_dbsp_cache = sc_ok && (GetPrivateProfileIntA("universal", "fast_prov_dev_cache", 1, ini) != 0);
            scfg.mil_access_cache    = sc_ok && (GetPrivateProfileIntA("universal", "fast_mil_access_cache", 1, ini) != 0);
            scfg.fort_level_cache    = sc_ok && (GetPrivateProfileIntA("universal", "fast_fort_level_cache", 1, ini) != 0);
            scfg.winter_cache        = sc_ok && (GetPrivateProfileIntA("universal", "fast_winter_cache", 1, ini) != 0);
            scfg.prov_prune_cache    = sc_ok && (GetPrivateProfileIntA("universal", "fast_prov_prune_cache", 1, ini) != 0);
            scfg.trade_route_clear   = sc_ok && (GetPrivateProfileIntA("universal", "fast_trade_route_clear", 1, ini) != 0);
            scfg.border_dist_fast    = sc_ok && (GetPrivateProfileIntA("universal", "fast_border_dist", 1, ini) != 0);
            scfg.rebel_fac_hoist     = sc_ok && (GetPrivateProfileIntA("universal", "fast_rebel_fac_hoist", 1, ini) != 0);
            scfg.trade_power_cache   = sc_ok && v4_dm_ok &&
                                       (GetPrivateProfileIntA("universal", "fast_trade_power_cache", 1, ini) != 0);
            scfg.enabled             = scfg.rel_strength_cache || scfg.prov_dev_dbsp_cache || scfg.mil_access_cache ||
                                       scfg.fort_level_cache || scfg.winter_cache || scfg.prov_prune_cache ||
                                       scfg.trade_route_clear || scfg.border_dist_fast || scfg.rebel_fac_hoist ||
                                       scfg.trade_power_cache;
            scfg.verify_mode         = acfg.verify_rk;
            scfg.log_bench           = acfg.log_bench;
            strncpy_s(scfg.log_path, acfg.log_path, _TRUNCATE);
            eu4_simcache::InitSimCache(eu4_base, scfg);

            const bool want_deep_probes = (GetPrivateProfileIntA("accel", "deep_probes", 0, ini) != 0) &&
                                          (!used_dyn_sigs || sig_rep.caps.deep_probes);
            eu4_calcmod::CalcModAccelConfig cmcfg{};
            const bool fast_cm_slots = (GetPrivateProfileIntA("universal", "fast_calcmod_slots", 1, ini) != 0) &&
                                       (!used_dyn_sigs || sig_rep.caps.calcmod_accel);
            cmcfg.v4_daily_monthly = v4_dm_ok;
            cmcfg.fast_slot4_ai  = fast_cm_slots;
            cmcfg.fast_slot7_ai  = fast_cm_slots;
            cmcfg.fast_slot17    = fast_cm_slots;
            cmcfg.fast_slot18_ai = fast_cm_slots;
            cmcfg.fast_slot28_ai = fast_cm_slots;
            cmcfg.fast_slot38    = fast_cm_slots;
            cmcfg.fast_slot48_ai = fast_cm_slots;
            cmcfg.fast_slot80    = fast_cm_slots;
            cmcfg.fast_slot82_ai = fast_cm_slots;
            cmcfg.fast_slot111   = fast_cm_slots;
            cmcfg.profile_120    = want_deep_probes;
            cmcfg.enabled        = fast_cm_slots || cmcfg.profile_120;
            cmcfg.verify_mode    = acfg.verify_rk;
            strncpy_s(cmcfg.log_path, acfg.log_path, _TRUNCATE);
            eu4_calcmod::InitCalcModAccel(eu4_base, cmcfg);

            eu4_render::RenderAccelConfig rcfg{};
            const bool ren_ok        = (!used_dyn_sigs || sig_rep.caps.render_accel);
            rcfg.d3d9_state_dedup    = ren_ok && (GetPrivateProfileIntA("universal", "fast_d3d9_state_dedup", 1, ini) != 0);
            rcfg.outliner_throttle   = ren_ok && (GetPrivateProfileIntA("universal", "fast_outliner_throttle", 1, ini) != 0);
            rcfg.disable_vsync_stall = ren_ok && (GetPrivateProfileIntA("universal", "disable_vsync_stall", 0, ini) != 0);
            rcfg.gov_mech_guard      = (!used_dyn_sigs || sig_rep.caps.gov_mech_guard);
            rcfg.diplo_uaf_guard     = ren_ok;
            rcfg.enabled             = rcfg.d3d9_state_dedup || rcfg.outliner_throttle || rcfg.disable_vsync_stall ||
                                       rcfg.gov_mech_guard || rcfg.diplo_uaf_guard;
            strncpy_s(rcfg.log_path, acfg.log_path, _TRUNCATE);
            eu4_render::InitRenderAccel(eu4_base, rcfg);

            if (want_deep_probes) {
                eu4_probes::DeepProbeConfig pcfg{};
                pcfg.enabled           = true;
                pcfg.probe_path_zoc    = (GetPrivateProfileIntA("accel", "probe_path_zoc", 1, ini) != 0);
                pcfg.probe_sim_calcmod = (GetPrivateProfileIntA("accel", "probe_sim_calcmod", 1, ini) != 0);
                pcfg.probe_render_ui   = (GetPrivateProfileIntA("accel", "probe_render_ui", 1, ini) != 0);
                _snprintf_s(pcfg.report_path, sizeof(pcfg.report_path), _TRUNCATE, "%seu4_perf_deep_probes.txt", dir);
                strncpy_s(pcfg.log_path, acfg.log_path, _TRUNCATE);
                eu4_probes::InitDeepProbes(eu4_base, pcfg);
            }

            {
                char sbuf[320];
                bool has_d3d9   = (GetModuleHandleA("d3d9.dll") != nullptr);
                bool has_dxgi   = (GetModuleHandleA("dxgi.dll") != nullptr);
                bool has_dinput = (GetModuleHandleA("dinput8.dll") != nullptr);
                _snprintf_s(sbuf, sizeof(sbuf), _TRUNCATE, EU4_PERF_LOG_PREFIX " [SelfCheck] Coexist: d3d9=%d dxgi=%d dinput8=%d | EventKSWI=%d SimCache(Rel=%d,Dev=%d,Mil=%d,Fort=%d) CalcMod=%d Render=%d Zip=%d FrameGov=%d",
                    has_d3d9 ? 1 : 0, has_dxgi ? 1 : 0, has_dinput ? 1 : 0,
                    acfg.fast_event_triggers ? 1 : 0,
                    scfg.rel_strength_cache ? 1 : 0, scfg.prov_dev_dbsp_cache ? 1 : 0,
                    scfg.mil_access_cache ? 1 : 0, scfg.fort_level_cache ? 1 : 0,
                    cmcfg.enabled ? 1 : 0, rcfg.enabled ? 1 : 0,
                    zcfg.enabled ? 1 : 0, fcfg.enabled ? 1 : 0);
                eu4_log::AppendLinePath(acfg.log_path, sbuf);
            }

            mt_custom::MtCustomConfig mcfg{};
            const bool mt_cap_ok = (!used_dyn_sigs || (sig_rep.caps.mt_custom && sig_rep.caps.bytecode_effects));
            if (use_custom) {
                mcfg.enabled        = mt_cap_ok && acfg.fast_variables && (GetPrivateProfileIntA("mt_custom", "enabled", 1, ini) != 0);
                mcfg.loop_prefilter = (GetPrivateProfileIntA("mt_custom", "loop_prefilter", 1, ini) != 0);
                mcfg.formula_hooks  = (GetPrivateProfileIntA("mt_custom", "formula_hooks", 1, ini) != 0);
                mcfg.verify_formula = (GetPrivateProfileIntA("mt_custom", "verify_formula", 0, ini) != 0);
                mcfg.log_loop_stats = (GetPrivateProfileIntA("mt_custom", "log_loop_stats", 0, ini) != 0);
            } else {
                mcfg.enabled        = mt_cap_ok && enable_heavy_script;
                mcfg.loop_prefilter = enable_heavy_script;
                mcfg.formula_hooks  = enable_heavy_script;
                mcfg.verify_formula = false;
                mcfg.log_loop_stats = acfg.log_bench && enable_heavy_script;
            }
            _snprintf_s(mcfg.stats_path, sizeof(mcfg.stats_path), _TRUNCATE, "%seu4_perf_mt_custom.txt", dir);
            mt_custom::InitMtCustom(eu4_base, mcfg);

            perf_hook::EndHookBatch();
        }
        eu4_log::FlushAll();
    }
}

void ShutdownPlugin(bool process_terminating) {
    if (!g_initialized) return;
    if (process_terminating) {
        eu4_log::NotifyProcessTerminating();
    } else {
        // Restore all inline & VTable hooks BEFORE tearing down any subsystem/pool/allocator.
        perf_hook::UninstallAllHooks();
    }
    if (g_run_mode == RunMode::Profile) {
        eu4_prof::ShutdownProfiler(process_terminating);
    } else if (g_run_mode == RunMode::Verify || g_run_mode == RunMode::Accel) {
        if (g_run_mode == RunMode::Accel) {
            eu4_probes::ShutdownDeepProbes(process_terminating);
            mt_custom::ShutdownMtCustom();
            eu4_render::ShutdownRenderAccel(process_terminating);
            eu4_calcmod::ShutdownCalcModAccel(process_terminating);
            eu4_simcache::ShutdownSimCache(process_terminating);
            eu4_parpool::ShutdownThreadPoolAccel(process_terminating);
            eu4_frame::ShutdownFrameGovernor(process_terminating);
            eu4_zip::ShutdownZipAccel(process_terminating);
        }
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
        ShutdownPlugin(lpvReserved != nullptr);
    }
    return TRUE;
}
