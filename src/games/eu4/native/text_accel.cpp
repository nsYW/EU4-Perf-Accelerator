#include "text_accel.h"
#include "defined_text_index.h"
#include "eu4_sigs.h"
#include "eu4_version.h"
#include "async_log.h"
#include "hook_util.h"

#include <cstdio>

namespace eu4_text {

namespace {

DefinedTextLookup g_lookup;

uint32_t __fastcall DefinedTextSearchStart(const DefinedTextList* list, const TextView* name, int32_t count) {
    return g_lookup.Start(list, name, count);
}

bool InstallDefinedTextIndex(uintptr_t eu4_base) {
    eu4_sigs::DefinedTextSearchSpec spec{};
    if (!eu4_sigs::ResolveDefinedTextSearch(eu4_base, true, spec)) return false;
    const auto stub = MakeDefinedTextSearchStub(reinterpret_cast<uintptr_t>(&DefinedTextSearchStart));
    return eng::patch::InstallNearCall8("DefinedTextIndex", eu4_base + spec.rva, spec.before,
                                        stub.data(), stub.size());
}

}

bool InitTextAccel(uintptr_t eu4_base, const TextAccelConfig& cfg) {
    const bool installed = cfg.enabled && InstallDefinedTextIndex(eu4_base);
    if (cfg.log_path[0]) {
        char buf[128];
        sprintf_s(buf, EU4_PERF_LOG_PREFIX " [TextAccel] DefinedTextIndex=%s",
                  installed ? "OK" : (cfg.enabled ? "SKIP" : "OFF"));
        eng::log::AppendLinePath(cfg.log_path, buf);
    }
    return installed;
}

}
