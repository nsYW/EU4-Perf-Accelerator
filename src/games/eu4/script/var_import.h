#pragma once
#include "micro_ir.h"
#include <cstring>

namespace eu4_accel::detail {

template <typename ResolveProvince>
__forceinline ckit::ir::FlatTable* ResolveEffectRead(
    const void* raw, ckit::ir::FlatTable* dst, void* dst_cv, void*& read_cv,
    ResolveProvince province) {
    auto* sc = static_cast<const uint8_t*>(raw);
    int32_t pid;
    std::memcpy(&pid, sc + 0x28, sizeof(pid));
    const bool tagged = sc[0x4B] != 0 || sc[0x33] != 0;
    read_cv = nullptr;
    if (tagged && pid > 0) return province(pid, read_cv);
    if (!tagged && pid <= 0) return nullptr;
    read_cv = dst_cv;
    return dst;
}

using ckit::ir::MatchesImportedTable;

template <auto ImportSlow>
__forceinline void EnsureTableImported(ckit::ir::FlatTable* tbl, void* cv) {
    const uintptr_t cv_addr = reinterpret_cast<uintptr_t>(cv);
    const uint64_t native_head = *reinterpret_cast<const uint64_t*>(cv_addr + 0x18);
    ckit::ir::EnsureImportedSnapshot<ImportSlow>(tbl, cv_addr, native_head);
}

}
