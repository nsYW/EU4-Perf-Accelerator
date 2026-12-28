#pragma once
#include <cstdint>

namespace eu4_text {

struct TextAccelConfig {
    bool enabled       = true;
    char log_path[512] = {};
};

bool InitTextAccel(uintptr_t eu4_base, const TextAccelConfig& cfg);

}
