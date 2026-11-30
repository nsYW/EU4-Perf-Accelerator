#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "os_tune.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

namespace eu4_ostune {

namespace {

CpuTopologyInfo g_topo{};
bool            g_inited = false;
std::vector<ULONG> g_perf_sets;
std::vector<ULONG> g_bg_sets;

using FnGetSystemCpuSetInformation = BOOL(WINAPI*)(PSYSTEM_CPU_SET_INFORMATION, ULONG, PULONG, HANDLE, ULONG);
using FnSetThreadSelectedCpuSets   = BOOL(WINAPI*)(HANDLE, const ULONG*, ULONG);

FnGetSystemCpuSetInformation g_pGetCpuSets = nullptr;
FnSetThreadSelectedCpuSets   g_pSetThreadCpuSets = nullptr;

bool DisableEcoQos() {
    // Win10 1709+ / Win11 ProcessPowerThrottling = 4
    struct PowerThrottlingStateLocal {
        ULONG Version;
        ULONG ControlMask;
        ULONG StateMask;
    };
    using FnSetProcessInformation = BOOL(WINAPI*)(HANDLE, PROCESS_INFORMATION_CLASS, LPVOID, DWORD);
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (!k32) return false;
    auto fn = reinterpret_cast<FnSetProcessInformation>(GetProcAddress(k32, "SetProcessInformation"));
    if (!fn) return false;

    PowerThrottlingStateLocal pts{};
    pts.Version     = 1; // PROCESS_POWER_THROTTLING_CURRENT_VERSION
    pts.ControlMask = 0x1; // PROCESS_POWER_THROTTLING_EXECUTION_SPEED
    pts.StateMask   = 0x0; // Disable EcoQoS / execution speed throttling
    return fn(GetCurrentProcess(), static_cast<PROCESS_INFORMATION_CLASS>(4), &pts, sizeof(pts)) != FALSE;
}

struct L3GroupMask {
    WORD      group = 0;
    KAFFINITY mask  = 0;
    uint32_t  size_kb = 0;
};

void DetectL3Caches(std::vector<L3GroupMask>& out_l3) {
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationCache, nullptr, &len);
    if (len == 0) return;
    std::vector<uint8_t> buf(len);
    if (!GetLogicalProcessorInformationEx(RelationCache,
            reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()), &len)) {
        return;
    }
    DWORD off = 0;
    while (off < len) {
        auto* info = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buf.data() + off);
        if (info->Size == 0) break;
        if (info->Relationship == RelationCache && info->Cache.Level == 3) {
            L3GroupMask m{};
            m.group   = info->Cache.GroupMask.Group;
            m.mask    = info->Cache.GroupMask.Mask;
            m.size_kb = static_cast<uint32_t>(info->Cache.CacheSize / 1024u);
            out_l3.push_back(m);
        }
        off += info->Size;
    }
}

uint32_t LookupL3Kb(const std::vector<L3GroupMask>& l3s, WORD group, BYTE lp_idx) {
    KAFFINITY bit = (lp_idx < 64) ? (static_cast<KAFFINITY>(1ULL) << lp_idx) : 0;
    for (const auto& m : l3s) {
        if (m.group == group && (m.mask & bit) != 0) {
            return m.size_kb;
        }
    }
    return 0;
}

} // namespace

void InitOsTune() {
    if (g_inited) return;
    g_inited = true;

    g_topo.eco_qos_disabled = DisableEcoQos();

    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (k32) {
        g_pGetCpuSets       = reinterpret_cast<FnGetSystemCpuSetInformation>(GetProcAddress(k32, "GetSystemCpuSetInformation"));
        g_pSetThreadCpuSets = reinterpret_cast<FnSetThreadSelectedCpuSets>(GetProcAddress(k32, "SetThreadSelectedCpuSets"));
    }

    std::vector<L3GroupMask> l3_groups;
    DetectL3Caches(l3_groups);
    uint32_t max_l3 = 0, min_l3 = 0xFFFFFFFFu;
    for (const auto& m : l3_groups) {
        if (m.size_kb > max_l3) max_l3 = m.size_kb;
        if (m.size_kb > 0 && m.size_kb < min_l3) min_l3 = m.size_kb;
    }
    if (min_l3 == 0xFFFFFFFFu) min_l3 = max_l3;
    g_topo.max_l3_kb = max_l3;
    g_topo.min_l3_kb = min_l3;
    // AMD X3D dual-CCD: e.g., 98304 KB (96MB) vs 32768 KB (32MB)
    g_topo.is_asymmetric_l3 = (max_l3 > 0 && min_l3 > 0 && max_l3 >= min_l3 + (min_l3 / 2u));

    if (g_pGetCpuSets) {
        ULONG req = 0;
        g_pGetCpuSets(nullptr, 0, &req, GetCurrentProcess(), 0);
        if (req > 0) {
            std::vector<uint8_t> buf(req);
            if (g_pGetCpuSets(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data()), req, &req, GetCurrentProcess(), 0)) {
                struct CpuRow { ULONG id; WORD group; BYTE lp; BYTE eff; uint32_t l3_kb; };
                std::vector<CpuRow> rows;
                BYTE max_eff = 0, min_eff = 255;

                ULONG off = 0;
                while (off < req) {
                    auto* cs = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION*>(buf.data() + off);
                    if (cs->Size == 0) break;
                    if (cs->Type == CpuSetInformation) {
                        CpuRow r{};
                        r.id    = cs->CpuSet.Id;
                        r.group = cs->CpuSet.Group;
                        r.lp    = cs->CpuSet.LogicalProcessorIndex;
                        r.eff   = cs->CpuSet.EfficiencyClass;
                        r.l3_kb = LookupL3Kb(l3_groups, r.group, r.lp);
                        if (r.eff > max_eff) max_eff = r.eff;
                        if (r.eff < min_eff) min_eff = r.eff;
                        rows.push_back(r);
                    }
                    off += cs->Size;
                }

                g_topo.logical_cpus  = static_cast<uint32_t>(rows.size());
                g_topo.is_hybrid_p_e = (max_eff > min_eff);

                if (g_topo.is_asymmetric_l3 || g_topo.is_hybrid_p_e) {
                    for (const auto& r : rows) {
                        bool is_perf = true;
                        if (g_topo.is_asymmetric_l3 && r.l3_kb != max_l3) is_perf = false;
                        if (g_topo.is_hybrid_p_e && r.eff != max_eff)     is_perf = false;
                        if (is_perf) g_perf_sets.push_back(r.id);
                        else         g_bg_sets.push_back(r.id);
                    }
                }
                g_topo.perf_cpu_set_count = static_cast<uint32_t>(g_perf_sets.size());
                g_topo.bg_cpu_set_count   = static_cast<uint32_t>(g_bg_sets.size());
            }
        }
    }

    sprintf_s(g_topo.summary,
              "CPUs=%u, L3=%u/%u KB, X3D=%d, HybridPE=%d, PerfSets=%u, BgSets=%u, EcoQoS_Off=%d",
              g_topo.logical_cpus, g_topo.min_l3_kb, g_topo.max_l3_kb,
              g_topo.is_asymmetric_l3 ? 1 : 0, g_topo.is_hybrid_p_e ? 1 : 0,
              g_topo.perf_cpu_set_count, g_topo.bg_cpu_set_count,
              g_topo.eco_qos_disabled ? 1 : 0);
}

void SteerSimThreadToPerfCores() {
    if (!g_pSetThreadCpuSets || g_perf_sets.empty()) return;
    g_pSetThreadCpuSets(GetCurrentThread(), g_perf_sets.data(), static_cast<ULONG>(g_perf_sets.size()));
}

void SteerBackgroundThreadToEfficiencyCores() {
    if (!g_pSetThreadCpuSets || g_bg_sets.empty()) return;
    g_pSetThreadCpuSets(GetCurrentThread(), g_bg_sets.data(), static_cast<ULONG>(g_bg_sets.size()));
}

const CpuTopologyInfo& GetTopologyInfo() {
    return g_topo;
}

} // namespace eu4_ostune
