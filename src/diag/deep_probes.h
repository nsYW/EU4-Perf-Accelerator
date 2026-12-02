#pragma once
#include <cstdint>

namespace eu4_probes {

struct DeepProbeConfig {
    bool enabled = false;
    bool probe_sim_calcmod = true;   // CalcMod Pass2 + top slots (#18/#28/#31/#38) + CTradeManager + RefreshKnowledge
    bool probe_path_zoc    = true;   // CPathFinder + GetZoneOfControl + HasMilitaryAccess + MilitaryAI/Distance
    bool probe_render_ui   = true;   // CInGameIdler::Render sub-passes + Outliner/GUI + Startup Asset Loaders
    char report_path[512]  = {};
    char log_path[512]     = {};
};

bool InitDeepProbes(uintptr_t eu4_base, const DeepProbeConfig& cfg);
void NotifyDeepProbeDayTick();
void DumpDeepProbeReport(const char* reason = "exit");
void ShutdownDeepProbes(bool process_terminating = false);

} // namespace eu4_probes
