#pragma once
#include <cstdint>

namespace eu4_startup_xray {

bool InitStartupXRay(uintptr_t eu4_base, const char* report_path, const char* log_path);
void OnStaticMapBuilt();
void ShutdownStartupXRay(bool process_terminating);

} // namespace eu4_startup_xray
