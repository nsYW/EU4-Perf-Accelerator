#pragma once
#include <cstdint>
#include <string>
#include <vector>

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

ModDetectResult DetectActiveModProfile(const char* eu4_exe_dir);

std::wstring ResolveEu4UserDir(const char* eu4_exe_dir);

ModDetectResult InspectSingleModDescriptorForTest(const wchar_t* mod_file_path, const wchar_t* eu4_user_dir);

void ParseDlcLoadJsonForTest(const std::string& json, std::vector<std::string>& out_mods);

bool InspectZipArchiveForTest(const wchar_t* zip_path, uint32_t& out_se_files, uint32_t& out_sys_files, uint64_t& out_se_bytes);

}
