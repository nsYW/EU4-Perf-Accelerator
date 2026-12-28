#include "text_accel.h"
#include "defined_text_index.h"
#include "eu4_sigs.h"
#include "eu4_version.h"
#include "async_log.h"
#include "hook_util.h"

#include <cstdio>
#include <cstring>

namespace eu4_text {

namespace {

DefinedTextLookup g_lookup;

uint32_t __fastcall DefinedTextSearchStart(const DefinedTextList* list, const TextView* name, int32_t count) {
    return g_lookup.Start(list, name, count);
}

bool InstallDefinedTextIndex(uintptr_t eu4_base) {
    eu4_sigs::DefinedTextSearchSpec spec{};
    if (!eu4_sigs::ResolveDefinedTextSearch(eu4_base, true, spec)) return false;
    const uintptr_t site = eu4_base + spec.rva;

    bool is_near = false;
    auto* stub = static_cast<uint8_t*>(eng::patch::AllocNearStubForAnchor(site, kSearchStubSize, &is_near));
    if (stub && is_near) WriteSearchStub(stub, reinterpret_cast<uintptr_t>(&DefinedTextSearchStart));
    const bool sealed = eng::patch::SealNearPool();
    if (!stub || !is_near || !sealed) return false;

    const int64_t distance = static_cast<int64_t>(reinterpret_cast<uintptr_t>(stub)) - static_cast<int64_t>(site + 5u);
    if (distance < INT32_MIN || distance > INT32_MAX) return false;
    const auto rel = static_cast<int32_t>(distance);
    uint8_t call[sizeof(spec.before)] = {0xE8, 0, 0, 0, 0, 0x0F, 0x1F, 0x00};
    std::memcpy(call + 1, &rel, sizeof(rel));
    return eng::patch::InstallCodeBytesPatch("DefinedTextIndex", site, spec.before, call, sizeof(call));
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
