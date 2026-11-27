#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include "profiler.h"
#include "eu4_rvas.h"
#include "hook_util.h"
#include <cstdio>
#include <cstring>

namespace eu4_prof {

namespace {

enum Bucket : int {
    B_DAILY_SUB = 0,
    B_MONTHLY_SUB,
    B_YEARLY_SUB,
    // Top-level variable effects & triggers (non-overlapping with each other)
    B_SET_VAR_EFF,
    B_CHANGE_VAR_EFF,
    B_SUB_VAR_EFF,
    B_MUL_VAR_EFF,
    B_DIV_VAR_EFF,
    B_EXPORT_VAR_EFF,
    B_CHECK_VAR_TRIG,
    B_ISEQ_VAR_TRIG,
    // Low-level CVariables helpers (called inside Effects/Triggers AND directly by engine/UI)
    B_GET_FROM_SCOPE,
    B_GET_TARGET_VARS,
    B_GET_VARIABLE,
    B_SET_VARIABLE,
    // Modifiers
    B_COUNTRY_CALC_MOD,
    B_ADD_TEMP_MOD_EFF,
    // Special composite bucket: union (non-double-counted) of all Variable Effect/Trigger/CVariables time
    B_VAR_UNION,
    B_COUNT
};

const char* kBucketNames[B_COUNT] = {
    "DailySub",
    "MonthlySub",
    "YearlySub",
    "SetVarEff",
    "ChangeVarEff",
    "SubVarEff",
    "MulVarEff",
    "DivVarEff",
    "ExportVarEff",
    "CheckVarTrig",
    "IsEqVarTrig",
    "GetFromScope",
    "GetTargetVars",
    "GetVariable",
    "SetVariable",
    "CountryCalcMod",
    "AddTempModEff",
    "ALL_VAR_UNION",
};

struct DayStats {
    uint64_t calls[B_COUNT] = {};
    uint64_t tsc[B_COUNT] = {};
};

struct CumulativeStats {
    uint64_t days = 0;
    double total_day_ms = 0.0;
    double total_jan1_ms = 0.0;
    uint64_t jan1_count = 0;
    double total_feb1_ms = 0.0;
    uint64_t feb1_count = 0;
    double total_month1_ms = 0.0;
    uint64_t month1_count = 0;
    double total_other_ms = 0.0;
    uint64_t other_count = 0;

    uint64_t calls[B_COUNT] = {};
    double ms[B_COUNT] = {};
    double jan1_ms[B_COUNT] = {};
    double feb1_ms[B_COUNT] = {};
    uint64_t jan1_calls[B_COUNT] = {};
    uint64_t feb1_calls[B_COUNT] = {};
};

ProfilerConfig g_cfg{};
uintptr_t g_eu4_base = 0;
double g_qpc_to_ms = 0.0;
double g_tsc_to_ms = 0.0;
bool g_csv_header_written = false;
bool g_in_daily_update = false;

DayStats g_day{};
CumulativeStats g_cum{};

// Nesting depth to track exact non-overlapping union of all variable-engine time
thread_local int t_var_depth = 0;
thread_local uint64_t t_var_enter_tsc = 0;

using Fn4 = uint64_t(__fastcall*)(uint64_t, uint64_t, uint64_t, uint64_t);

Fn4 g_orig_daily_update = nullptr;
Fn4 g_orig_daily_sub = nullptr;
Fn4 g_orig_monthly_sub = nullptr;
Fn4 g_orig_yearly_sub = nullptr;
Fn4 g_orig_set_var_eff = nullptr;
Fn4 g_orig_change_var_eff = nullptr;
Fn4 g_orig_sub_var_eff = nullptr;
Fn4 g_orig_mul_var_eff = nullptr;
Fn4 g_orig_div_var_eff = nullptr;
Fn4 g_orig_export_var_eff = nullptr;
Fn4 g_orig_check_var_trig = nullptr;
Fn4 g_orig_iseq_var_trig = nullptr;
Fn4 g_orig_get_from_scope = nullptr;
Fn4 g_orig_get_target_vars = nullptr;
Fn4 g_orig_get_variable = nullptr;
Fn4 g_orig_set_variable = nullptr;
Fn4 g_orig_country_calc_mod = nullptr;
Fn4 g_orig_add_temp_mod_eff = nullptr;

void LogLine(const char* path, const char* line) {
    if (!path || !path[0]) return;
    HANDLE h = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    WriteFile(h, line, static_cast<DWORD>(strlen(line)), &w, nullptr);
    WriteFile(h, "\r\n", 2, &w, nullptr);
    CloseHandle(h);
}

void WriteSummaryFile() {
    if (!g_cfg.summary_path[0] || g_cum.days == 0) return;
    FILE* f = nullptr;
    if (fopen_s(&f, g_cfg.summary_path, "wb") != 0 || !f) return;

    fprintf(f, "================================================================================\n");
    fprintf(f, "  EU4 1.37.5.0 Phase 0 Performance Profile Summary (Read-Only)\n");
    fprintf(f, "================================================================================\n");
    fprintf(f, "Total Days Profiled : %llu\n", static_cast<unsigned long long>(g_cum.days));
    fprintf(f, "Total DailyUpdate   : %.2f ms (avg %.2f ms/day)\n",
            g_cum.total_day_ms, g_cum.total_day_ms / static_cast<double>(g_cum.days));
    if (g_cum.jan1_count > 0) {
        fprintf(f, "  Jan 1 (%llu days)  : total %.2f ms (avg %.2f ms/day)\n",
                static_cast<unsigned long long>(g_cum.jan1_count),
                g_cum.total_jan1_ms, g_cum.total_jan1_ms / static_cast<double>(g_cum.jan1_count));
    }
    if (g_cum.feb1_count > 0) {
        fprintf(f, "  Feb 1 (%llu days)  : total %.2f ms (avg %.2f ms/day)\n",
                static_cast<unsigned long long>(g_cum.feb1_count),
                g_cum.total_feb1_ms, g_cum.total_feb1_ms / static_cast<double>(g_cum.feb1_count));
    }
    if (g_cum.month1_count > 0) {
        fprintf(f, "  Other 1st (%llu)   : total %.2f ms (avg %.2f ms/day)\n",
                static_cast<unsigned long long>(g_cum.month1_count),
                g_cum.total_month1_ms, g_cum.total_month1_ms / static_cast<double>(g_cum.month1_count));
    }
    if (g_cum.other_count > 0) {
        fprintf(f, "  Normal (%llu days) : total %.2f ms (avg %.2f ms/day)\n",
                static_cast<unsigned long long>(g_cum.other_count),
                g_cum.total_other_ms, g_cum.total_other_ms / static_cast<double>(g_cum.other_count));
    }
    fprintf(f, "Calibrated TSC      : %.3f MHz\n\n", (g_tsc_to_ms > 0.0) ? (1.0 / (g_tsc_to_ms * 1000.0)) : 0.0);

    fprintf(f, "%-16s | %12s | %10s | %6s | %10s | %10s\n",
            "Subsystem", "TotalCalls", "Total(ms)", "%Day", "Jan1(ms)", "Feb1(ms)");
    fprintf(f, "-----------------+--------------+------------+--------+------------+------------\n");
    for (int i = 0; i < B_COUNT; ++i) {
        double pct = (g_cum.total_day_ms > 0.0) ? (100.0 * g_cum.ms[i] / g_cum.total_day_ms) : 0.0;
        fprintf(f, "%-16s | %12llu | %10.2f | %5.1f%% | %10.2f | %10.2f\n",
                kBucketNames[i],
                static_cast<unsigned long long>(g_cum.calls[i]),
                g_cum.ms[i], pct,
                g_cum.jan1_ms[i], g_cum.feb1_ms[i]);
    }
    fprintf(f, "\nNote:\n");
    fprintf(f, " - ALL_VAR_UNION is the exact non-overlapping union of ALL variable Effects,\n");
    fprintf(f, "   Triggers, and low-level CVariables calls.\n");
    fprintf(f, " - Individual sub-buckets (e.g. GetFromScope, SetVariable) are inclusive times\n");
    fprintf(f, "   so you can see how much of ChangeVarEff/CheckVarTrig is spent inside them.\n");
    fclose(f);
}

bool SafeReadCurrentDate(uintptr_t gs_ptr, eu4::DecodedDate& out) {
    __try {
        if (!gs_ptr) return false;
        int32_t raw = *reinterpret_cast<const int32_t*>(gs_ptr + eu4::OFF_GameState_Date);
        out = eu4::DecodeEu4Date(raw);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void CalibrateTsc() {
    LARGE_INTEGER freq{}, q0{}, q1{};
    QueryPerformanceFrequency(&freq);
    g_qpc_to_ms = 1000.0 / static_cast<double>(freq.QuadPart);

    QueryPerformanceCounter(&q0);
    uint64_t t0 = __rdtsc();
    Sleep(25);
    uint64_t t1 = __rdtsc();
    QueryPerformanceCounter(&q1);
    double elapsed_ms = static_cast<double>(q1.QuadPart - q0.QuadPart) * g_qpc_to_ms;
    if (t1 > t0 && elapsed_ms > 1.0) {
        g_tsc_to_ms = elapsed_ms / static_cast<double>(t1 - t0);
    } else {
        g_tsc_to_ms = 1.0 / 3000000.0; // fallback 3 GHz
    }
}

// Generic wrapper for non-var buckets
template <int B, Fn4* OrigPtr>
uint64_t __fastcall HookSimple(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (!g_in_daily_update) {
        return (*OrigPtr)(a1, a2, a3, a4);
    }
    uint64_t t0 = __rdtsc();
    uint64_t ret = (*OrigPtr)(a1, a2, a3, a4);
    uint64_t dt = __rdtsc() - t0;
    g_day.calls[B]++;
    g_day.tsc[B] += dt;
    return ret;
}

// Generic wrapper for variable-engine buckets (also updates non-overlapping B_VAR_UNION)
template <int B, Fn4* OrigPtr>
uint64_t __fastcall HookVar(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (!g_in_daily_update) {
        return (*OrigPtr)(a1, a2, a3, a4);
    }
    uint64_t t0 = __rdtsc();
    if (t_var_depth++ == 0) {
        t_var_enter_tsc = t0;
    }
    uint64_t ret = (*OrigPtr)(a1, a2, a3, a4);
    uint64_t t1 = __rdtsc();
    g_day.calls[B]++;
    g_day.tsc[B] += (t1 - t0);
    if (--t_var_depth == 0) {
        g_day.calls[B_VAR_UNION]++;
        g_day.tsc[B_VAR_UNION] += (t1 - t_var_enter_tsc);
    }
    return ret;
}

uint64_t __fastcall HookDailyUpdate(uint64_t gs, uint64_t a2, uint64_t a3, uint64_t a4) {
    memset(&g_day, 0, sizeof(g_day));
    t_var_depth = 0;
    g_in_daily_update = true;

    LARGE_INTEGER q0{}, q1{};
    QueryPerformanceCounter(&q0);
    uint64_t tsc0 = __rdtsc();

    uint64_t ret = g_orig_daily_update(gs, a2, a3, a4);

    uint64_t tsc1 = __rdtsc();
    QueryPerformanceCounter(&q1);
    g_in_daily_update = false;

    double day_ms = static_cast<double>(q1.QuadPart - q0.QuadPart) * g_qpc_to_ms;
    // Refine tsc_to_ms continuously on heavy days (>= 20ms) for drift-free accuracy
    if (day_ms >= 20.0 && tsc1 > tsc0) {
        double instant = day_ms / static_cast<double>(tsc1 - tsc0);
        g_tsc_to_ms = g_tsc_to_ms * 0.7 + instant * 0.3;
    }

    eu4::DecodedDate dt{0, 0, 0};
    SafeReadCurrentDate(gs, dt);

    g_cum.days++;
    g_cum.total_day_ms += day_ms;
    bool is_jan1 = (dt.month == 1 && dt.day == 1);
    bool is_feb1 = (dt.month == 2 && dt.day == 1);
    bool is_m1 = (dt.day == 1 && !is_jan1 && !is_feb1);
    if (is_jan1) { g_cum.total_jan1_ms += day_ms; g_cum.jan1_count++; }
    else if (is_feb1) { g_cum.total_feb1_ms += day_ms; g_cum.feb1_count++; }
    else if (is_m1) { g_cum.total_month1_ms += day_ms; g_cum.month1_count++; }
    else { g_cum.total_other_ms += day_ms; g_cum.other_count++; }

    double day_b_ms[B_COUNT];
    for (int i = 0; i < B_COUNT; ++i) {
        day_b_ms[i] = static_cast<double>(g_day.tsc[i]) * g_tsc_to_ms;
        g_cum.calls[i] += g_day.calls[i];
        g_cum.ms[i] += day_b_ms[i];
        if (is_jan1) {
            g_cum.jan1_ms[i] += day_b_ms[i];
            g_cum.jan1_calls[i] += g_day.calls[i];
        } else if (is_feb1) {
            g_cum.feb1_ms[i] += day_b_ms[i];
            g_cum.feb1_calls[i] += g_day.calls[i];
        }
    }

    bool force_log = (dt.month == 1 && dt.day <= 15) || (dt.month == 2 && dt.day <= 5) || (dt.day == 1);
    if (force_log || day_ms >= g_cfg.log_min_day_ms) {
        if (!g_csv_header_written) {
            g_csv_header_written = true;
            LogLine(g_cfg.csv_path,
                    "Date,DayTotalMs,DailySubMs,MonthlySubMs,YearlySubMs,"
                    "AllVarUnionMs,AllVarUnionPct,"
                    "SetVarMs,ChangeVarMs,SubVarMs,MulVarMs,DivVarMs,ExportVarMs,"
                    "CheckTrigMs,IsEqTrigMs,"
                    "GetFromScopeMs,GetTargetVarsMs,GetVarMs,SetVarLowMs,"
                    "CountryCalcModMs,AddTempModMs,"
                    "GetFromScopeCalls,SetVarLowCalls,CheckTrigCalls,ChangeVarCalls");
        }
        double var_pct = (day_ms > 0.0) ? (100.0 * day_b_ms[B_VAR_UNION] / day_ms) : 0.0;
        char line[1024];
        sprintf_s(line,
                  "%04d-%02d-%02d,%.2f,%.2f,%.2f,%.2f,"
                  "%.2f,%.1f,"
                  "%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,"
                  "%.2f,%.2f,"
                  "%.2f,%.2f,%.2f,%.2f,"
                  "%.2f,%.2f,"
                  "%llu,%llu,%llu,%llu",
                  dt.year, dt.month, dt.day,
                  day_ms, day_b_ms[B_DAILY_SUB], day_b_ms[B_MONTHLY_SUB], day_b_ms[B_YEARLY_SUB],
                  day_b_ms[B_VAR_UNION], var_pct,
                  day_b_ms[B_SET_VAR_EFF], day_b_ms[B_CHANGE_VAR_EFF], day_b_ms[B_SUB_VAR_EFF],
                  day_b_ms[B_MUL_VAR_EFF], day_b_ms[B_DIV_VAR_EFF], day_b_ms[B_EXPORT_VAR_EFF],
                  day_b_ms[B_CHECK_VAR_TRIG], day_b_ms[B_ISEQ_VAR_TRIG],
                  day_b_ms[B_GET_FROM_SCOPE], day_b_ms[B_GET_TARGET_VARS],
                  day_b_ms[B_GET_VARIABLE], day_b_ms[B_SET_VARIABLE],
                  day_b_ms[B_COUNTRY_CALC_MOD], day_b_ms[B_ADD_TEMP_MOD_EFF],
                  static_cast<unsigned long long>(g_day.calls[B_GET_FROM_SCOPE]),
                  static_cast<unsigned long long>(g_day.calls[B_SET_VARIABLE]),
                  static_cast<unsigned long long>(g_day.calls[B_CHECK_VAR_TRIG]),
                  static_cast<unsigned long long>(g_day.calls[B_CHANGE_VAR_EFF]));
        LogLine(g_cfg.csv_path, line);
    }

    // Flush summary on every 1st of month and every 30 days
    if (dt.day == 1 || (g_cum.days % 30) == 0) {
        WriteSummaryFile();
    }

    return ret;
}

bool InstallOne(const eu4::HookSpec& spec, void* detour, Fn4* out_orig) {
    bool ok = perf_hook::InstallHookNear5(spec.name, g_eu4_base + spec.rva, spec.prologue, spec.len,
                                          spec.near_len, detour, reinterpret_cast<void**>(out_orig));
    char buf[160];
    sprintf_s(buf, "  hook %-16s @ +0x%06llX : %s",
              spec.name, static_cast<unsigned long long>(spec.rva), ok ? "OK" : "MISMATCH");
    LogLine(g_cfg.log_path, buf);
    return ok;
}

} // namespace

bool InitProfiler(uintptr_t eu4_base, const ProfilerConfig& cfg) {
    g_eu4_base = eu4_base;
    g_cfg = cfg;
    perf_hook::InitNearPool(eu4_base);
    CalibrateTsc();

    char hdr[256];
    sprintf_s(hdr, "=== eu4_perf_accel Phase 0 Profiler init (base=0x%llX, detail=%d, tsc=%.3f MHz) ===",
              static_cast<unsigned long long>(eu4_base), cfg.profile_detail,
              (g_tsc_to_ms > 0.0) ? (1.0 / (g_tsc_to_ms * 1000.0)) : 0.0);
    LogLine(g_cfg.log_path, hdr);

    bool ok = true;
    ok &= InstallOne(eu4::kHookDailyUpdate, &HookDailyUpdate, &g_orig_daily_update);
    ok &= InstallOne(eu4::kHookDailySub, &HookSimple<B_DAILY_SUB, &g_orig_daily_sub>, &g_orig_daily_sub);
    ok &= InstallOne(eu4::kHookMonthlySub, &HookSimple<B_MONTHLY_SUB, &g_orig_monthly_sub>, &g_orig_monthly_sub);
    ok &= InstallOne(eu4::kHookYearlySub, &HookSimple<B_YEARLY_SUB, &g_orig_yearly_sub>, &g_orig_yearly_sub);

    if (cfg.profile_detail >= 1) {
        ok &= InstallOne(eu4::kHookSetVarEff, &HookVar<B_SET_VAR_EFF, &g_orig_set_var_eff>, &g_orig_set_var_eff);
        ok &= InstallOne(eu4::kHookChangeVarEff, &HookVar<B_CHANGE_VAR_EFF, &g_orig_change_var_eff>, &g_orig_change_var_eff);
        ok &= InstallOne(eu4::kHookSubVarEff, &HookVar<B_SUB_VAR_EFF, &g_orig_sub_var_eff>, &g_orig_sub_var_eff);
        ok &= InstallOne(eu4::kHookMulVarEff, &HookVar<B_MUL_VAR_EFF, &g_orig_mul_var_eff>, &g_orig_mul_var_eff);
        ok &= InstallOne(eu4::kHookDivVarEff, &HookVar<B_DIV_VAR_EFF, &g_orig_div_var_eff>, &g_orig_div_var_eff);
        ok &= InstallOne(eu4::kHookExportVarEff, &HookVar<B_EXPORT_VAR_EFF, &g_orig_export_var_eff>, &g_orig_export_var_eff);
        ok &= InstallOne(eu4::kHookCheckVarTrig, &HookVar<B_CHECK_VAR_TRIG, &g_orig_check_var_trig>, &g_orig_check_var_trig);
        ok &= InstallOne(eu4::kHookIsEqVarTrig, &HookVar<B_ISEQ_VAR_TRIG, &g_orig_iseq_var_trig>, &g_orig_iseq_var_trig);
        ok &= InstallOne(eu4::kHookGetFromScope, &HookVar<B_GET_FROM_SCOPE, &g_orig_get_from_scope>, &g_orig_get_from_scope);
        ok &= InstallOne(eu4::kHookGetTargetVars, &HookVar<B_GET_TARGET_VARS, &g_orig_get_target_vars>, &g_orig_get_target_vars);
        ok &= InstallOne(eu4::kHookGetVariable, &HookVar<B_GET_VARIABLE, &g_orig_get_variable>, &g_orig_get_variable);
        ok &= InstallOne(eu4::kHookSetVariable, &HookVar<B_SET_VARIABLE, &g_orig_set_variable>, &g_orig_set_variable);
        ok &= InstallOne(eu4::kHookCountryCalcMod, &HookSimple<B_COUNTRY_CALC_MOD, &g_orig_country_calc_mod>, &g_orig_country_calc_mod);
        ok &= InstallOne(eu4::kHookAddTempModEff, &HookSimple<B_ADD_TEMP_MOD_EFF, &g_orig_add_temp_mod_eff>, &g_orig_add_temp_mod_eff);
    }

    LogLine(g_cfg.log_path, ok ? "All Phase 0 hooks installed successfully!" : "Some hooks had MISMATCH (safe skip).");
    return ok;
}

void ShutdownProfiler(bool process_terminating) {
    WriteSummaryFile();
    if (!process_terminating) {
        perf_hook::UninstallAllHooks();
    }
}

} // namespace eu4_prof
