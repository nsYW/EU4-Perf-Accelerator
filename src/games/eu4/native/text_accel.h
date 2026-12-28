#pragma once
#include <cstdint>
#include "hook_util.h"

namespace eu4_text {

inline auto MakeDefinedTextSearchStub(uintptr_t helper) noexcept {
    constexpr uint8_t args[] = {
        0x4C, 0x89, 0xE1, // rcx = r12 (list)
        0x4C, 0x89, 0xF2, // rdx = r14 (name)
        0x45, 0x89, 0xE8, // r8d = r13d (count)
    };
    constexpr uint8_t result[] = {
        0x41, 0x89, 0xC7, // r15d = eax (index)
        0x89, 0xC7,       // edi = eax (index)
    };
    return eng::patch::MakeWin64HelperStub(args, helper, result);
}

struct TextAccelConfig {
    bool enabled       = true;
    char log_path[512] = {};
};

bool InitTextAccel(uintptr_t eu4_base, const TextAccelConfig& cfg);

}
