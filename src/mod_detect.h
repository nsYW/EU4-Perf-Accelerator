#pragma once
#include <cstdint>

namespace eu4_detect {

struct ModDetectResult {
    bool     is_heavy_script = false;
    uint32_t enabled_mod_count = 0;
    uint32_t matched_se_files = 0;
    uint32_t matched_sys_files = 0;
    uint64_t max_se_bytes = 0;
    char     matched_mod_name[128] = {};
    char     reason[192] = {};
};

// Inspect enabled mods (from CLI -mod= and <EU4_UserDir>\dlc_load.json) in <2 ms.
// Returns is_heavy_script=true for M&T 2.x/3.0 or any massive script-variable overhaul.
ModDetectResult DetectActiveModProfile(const char* eu4_exe_dir);

// Standalone helper for unit testing a single .mod descriptor path
ModDetectResult InspectSingleModDescriptorForTest(const wchar_t* mod_file_path, const wchar_t* eu4_user_dir);

} // namespace eu4_detect
