#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include "mod_detect.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace eu4_detect {

namespace {

constexpr uint32_t kMinSysFilesThreshold  = 10;                  // M&T 3.0 has 97 SYS-*.txt files
constexpr uint64_t kMinSeBytesThreshold   = 12ULL * 1024 * 1024; // 12 MB of scripted_effects (M&T=18.4 MB, Anbennar=7.1 MB)

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) {
        n = MultiByteToWideChar(CP_ACP, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
        if (n <= 0) return {};
        std::wstring out(static_cast<size_t>(n), L'\0');
        MultiByteToWideChar(CP_ACP, 0, s.c_str(), static_cast<int>(s.size()), &out[0], n);
        return out;
    }
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &out[0], n);
    return out;
}

std::string ReadSmallFileUtf8(const wchar_t* path, size_t max_bytes = 512 * 1024) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0) {
        CloseHandle(h);
        return {};
    }
    size_t to_read = static_cast<size_t>((static_cast<uint64_t>(sz.QuadPart) > max_bytes) ? max_bytes : sz.QuadPart);
    std::string buf(to_read, '\0');
    DWORD rd = 0;
    ReadFile(h, &buf[0], static_cast<DWORD>(to_read), &rd, nullptr);
    CloseHandle(h);
    buf.resize(rd);
    return buf;
}

std::wstring NormalizeSlashes(std::wstring p) {
    for (auto& ch : p) {
        if (ch == L'/') ch = L'\\';
    }
    while (!p.empty() && (p.back() == L'\\' || p.back() == L' ' || p.back() == L'\r' || p.back() == L'\n')) {
        p.pop_back();
    }
    return p;
}

bool ContainsAsciiICase(const std::string& hay, const char* needle) {
    size_t nlen = strlen(needle);
    if (nlen == 0 || hay.size() < nlen) return false;
    for (size_t i = 0; i + nlen <= hay.size(); ++i) {
        bool ok = true;
        for (size_t j = 0; j < nlen; ++j) {
            if (std::tolower(static_cast<unsigned char>(hay[i + j])) !=
                std::tolower(static_cast<unsigned char>(needle[j]))) {
                ok = false;
                break;
            }
        }
        if (ok) return true;
    }
    return false;
}

bool StartsWithICaseW(const wchar_t* s, const wchar_t* prefix) {
    while (*prefix) {
        wchar_t a = *s++;
        wchar_t b = *prefix++;
        if (a >= L'A' && a <= L'Z') a = static_cast<wchar_t>(a + 32);
        if (b >= L'A' && b <= L'Z') b = static_cast<wchar_t>(b + 32);
        if (a != b) return false;
    }
    return true;
}

std::wstring GetEu4UserDir(const char* eu4_exe_dir) {
    // 1. Respect Paradox userdir.txt next to eu4.exe if present
    if (eu4_exe_dir && eu4_exe_dir[0]) {
        std::wstring ud_file = Utf8ToWide(std::string(eu4_exe_dir) + "userdir.txt");
        std::string txt = ReadSmallFileUtf8(ud_file.c_str(), 4096);
        while (!txt.empty() && (txt.back() == '\r' || txt.back() == '\n' || txt.back() == ' ')) txt.pop_back();
        if (!txt.empty()) {
            return NormalizeSlashes(Utf8ToWide(txt));
        }
    }

    // 2. Standard Windows Documents\Paradox Interactive\Europa Universalis IV
    wchar_t docs[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, docs))) {
        std::wstring res = NormalizeSlashes(docs);
        res += L"\\Paradox Interactive\\Europa Universalis IV";
        return res;
    }
    return {};
}

// Parse `"enabled_mods": [ "mod/xxx.mod", ... ]` from dlc_load.json
void ParseDlcLoadJson(const std::string& json, std::vector<std::string>& out_mods) {
    size_t key = json.find("\"enabled_mods\"");
    if (key == std::string::npos) return;
    size_t lb = json.find('[', key);
    if (lb == std::string::npos) return;
    size_t rb = json.find(']', lb);
    if (rb == std::string::npos) return;

    size_t i = lb + 1;
    while (i < rb) {
        size_t q1 = json.find('"', i);
        if (q1 == std::string::npos || q1 >= rb) break;
        std::string item;
        size_t p = q1 + 1;
        while (p < rb && json[p] != '"') {
            if (json[p] == '\\' && p + 1 < rb) {
                ++p;
            }
            item.push_back(json[p++]);
        }
        if (!item.empty()) out_mods.push_back(item);
        i = (p < rb) ? (p + 1) : rb;
    }
}

// Parse `-mod=mod/xxx.mod` arguments from GetCommandLineW()
void ParseCommandLineMods(std::vector<std::string>& out_mods) {
    const wchar_t* cmd = GetCommandLineW();
    if (!cmd) return;
    std::wstring wcmd(cmd);
    size_t pos = 0;
    while ((pos = wcmd.find(L"-mod=", pos)) != std::wstring::npos) {
        pos += 5;
        bool quoted = (pos < wcmd.size() && wcmd[pos] == L'"');
        if (quoted) ++pos;
        size_t end = pos;
        while (end < wcmd.size()) {
            if (quoted ? (wcmd[end] == L'"') : (wcmd[end] == L' ' || wcmd[end] == L'\t')) break;
            ++end;
        }
        if (end > pos) {
            std::wstring wval = wcmd.substr(pos, end - pos);
            int n = WideCharToMultiByte(CP_UTF8, 0, wval.c_str(), static_cast<int>(wval.size()),
                                        nullptr, 0, nullptr, nullptr);
            if (n > 0) {
                std::string s(static_cast<size_t>(n), '\0');
                WideCharToMultiByte(CP_UTF8, 0, wval.c_str(), static_cast<int>(wval.size()),
                                    &s[0], n, nullptr, nullptr);
                out_mods.push_back(s);
            }
        }
        pos = end;
    }
}

struct ModDescriptorInfo {
    std::string name;
    std::string path;
    std::string archive;
    bool replaces_scripted_effects = false;
};

// Line-oriented parser for .mod descriptor (exact line-start match prevents `replace_path=` matching `path=`!)
ModDescriptorInfo ParseModDescriptor(const std::string& content) {
    ModDescriptorInfo info{};
    size_t pos = 0;
    while (pos < content.size()) {
        size_t nl = content.find('\n', pos);
        if (nl == std::string::npos) nl = content.size();
        std::string line = content.substr(pos, nl - pos);
        pos = (nl < content.size()) ? (nl + 1) : nl;

        // Strip UTF-8 BOM & leading whitespace
        if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF &&
            static_cast<unsigned char>(line[1]) == 0xBB && static_cast<unsigned char>(line[2]) == 0xBF) {
            line.erase(0, 3);
        }
        size_t s = 0;
        while (s < line.size() && (line[s] == ' ' || line[s] == '\t')) ++s;
        if (s >= line.size() || line[s] == '#') continue;

        auto extract_quoted = [&](size_t eq_pos) -> std::string {
            size_t q1 = line.find('"', eq_pos);
            if (q1 == std::string::npos) return {};
            size_t q2 = line.find('"', q1 + 1);
            if (q2 == std::string::npos) return {};
            return line.substr(q1 + 1, q2 - q1 - 1);
        };

        if (line.compare(s, 5, "name=") == 0 || line.compare(s, 6, "name =") == 0) {
            size_t eq = line.find('=', s);
            if (eq != std::string::npos && info.name.empty()) info.name = extract_quoted(eq);
        } else if (line.compare(s, 5, "path=") == 0 || line.compare(s, 6, "path =") == 0) {
            size_t eq = line.find('=', s);
            if (eq != std::string::npos && info.path.empty()) info.path = extract_quoted(eq);
        } else if (line.compare(s, 8, "archive=") == 0 || line.compare(s, 9, "archive =") == 0) {
            size_t eq = line.find('=', s);
            if (eq != std::string::npos && info.archive.empty()) info.archive = extract_quoted(eq);
        } else if (line.compare(s, 13, "replace_path=") == 0 || line.compare(s, 14, "replace_path =") == 0) {
            size_t eq = line.find('=', s);
            if (eq != std::string::npos) {
                std::string rp = extract_quoted(eq);
                if (ContainsAsciiICase(rp, "common/scripted_effects")) {
                    info.replaces_scripted_effects = true;
                }
            }
        }
    }
    return info;
}

bool IsAbsolutePathW(const std::wstring& p) {
    return (p.size() >= 2 && p[1] == L':') || (p.size() >= 2 && p[0] == L'\\' && p[1] == L'\\');
}

void InspectSingleMod(const wchar_t* mod_file_path, const wchar_t* eu4_user_dir, ModDetectResult& out) {
    std::string raw = ReadSmallFileUtf8(mod_file_path, 256 * 1024);
    if (raw.empty()) return;

    ModDescriptorInfo desc = ParseModDescriptor(raw);

    // Resolve mod content directory if unpacked (`path=`)
    if (!desc.path.empty()) {
        std::wstring mod_dir = NormalizeSlashes(Utf8ToWide(desc.path));
        if (!IsAbsolutePathW(mod_dir) && eu4_user_dir && eu4_user_dir[0]) {
            mod_dir = std::wstring(eu4_user_dir) + L"\\" + mod_dir;
        }

        // Fast metadata-only scan of <mod_dir>\common\scripted_effects\*.txt (no file opens, ~0.3 ms!)
        std::wstring pattern = mod_dir + L"\\common\\scripted_effects\\*.txt";
        WIN32_FIND_DATAW fd{};
        HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
        uint32_t se_files = 0;
        uint32_t sys_files = 0;
        uint64_t se_bytes = 0;
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
                ++se_files;
                uint64_t fsz = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
                se_bytes += fsz;
                if (StartsWithICaseW(fd.cFileName, L"SYS-") || StartsWithICaseW(fd.cFileName, L"00_MEIOU")) {
                    ++sys_files;
                }
            } while (FindNextFileW(hFind, &fd));
            FindClose(hFind);
        }

        if (se_bytes > out.max_se_bytes) out.max_se_bytes = se_bytes;
        if (sys_files > out.matched_sys_files) out.matched_sys_files = sys_files;

        if (!out.is_heavy_script && (sys_files >= kMinSysFilesThreshold || se_bytes >= kMinSeBytesThreshold)) {
            out.is_heavy_script = true;
            out.matched_se_files = se_files;
            out.matched_sys_files = sys_files;
            strncpy_s(out.matched_mod_name, desc.name.empty() ? "(unnamed mod)" : desc.name.c_str(), _TRUNCATE);
            sprintf_s(out.reason, "scripted_effects=%u files (%.1f MB), SYS-*=%u",
                      se_files, static_cast<double>(se_bytes) / (1024.0 * 1024.0), sys_files);
            return;
        }
    }

    // Fallback for .zip-packed M&T archives (requires BOTH MEIOU name AND replace_path="common/scripted_effects"
    // so tiny graphics/localization submods without M&T core do NOT trigger false positives!)
    if (!out.is_heavy_script && !desc.archive.empty() && desc.replaces_scripted_effects &&
        (ContainsAsciiICase(desc.name, "MEIOU") || ContainsAsciiICase(desc.name, "M&T"))) {
        out.is_heavy_script = true;
        strncpy_s(out.matched_mod_name, desc.name.c_str(), _TRUNCATE);
        strncpy_s(out.reason, "zip archive with MEIOU signature + scripted_effects overhaul", _TRUNCATE);
    }
}

} // namespace

ModDetectResult DetectActiveModProfile(const char* eu4_exe_dir) {
    ModDetectResult res{};
    std::wstring user_dir = GetEu4UserDir(eu4_exe_dir);
    std::wstring exe_dir_w = eu4_exe_dir ? NormalizeSlashes(Utf8ToWide(eu4_exe_dir)) : std::wstring();

    std::vector<std::string> mod_entries;
    ParseCommandLineMods(mod_entries);

    if (!user_dir.empty()) {
        std::wstring dlc_json_path = user_dir + L"\\dlc_load.json";
        std::string json = ReadSmallFileUtf8(dlc_json_path.c_str(), 256 * 1024);
        if (!json.empty()) {
            ParseDlcLoadJson(json, mod_entries);
        }
    }

    // Deduplicate enabled mod entries
    std::sort(mod_entries.begin(), mod_entries.end());
    mod_entries.erase(std::unique(mod_entries.begin(), mod_entries.end()), mod_entries.end());
    res.enabled_mod_count = static_cast<uint32_t>(mod_entries.size());

    for (const auto& entry : mod_entries) {
        std::wstring rel = NormalizeSlashes(Utf8ToWide(entry));
        std::wstring full = rel;
        if (!IsAbsolutePathW(rel)) {
            if (!user_dir.empty()) {
                std::wstring cand = user_dir + L"\\" + rel;
                if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES) {
                    full = cand;
                } else if (!exe_dir_w.empty()) {
                    full = exe_dir_w + L"\\" + rel;
                }
            } else if (!exe_dir_w.empty()) {
                full = exe_dir_w + L"\\" + rel;
            }
        }
        InspectSingleMod(full.c_str(), user_dir.c_str(), res);
        if (res.is_heavy_script) break;
    }

    if (!res.is_heavy_script) {
        sprintf_s(res.reason, "enabled_mods=%u, max_scripted_effects=%.1f MB, SYS-*=%u",
                  res.enabled_mod_count, static_cast<double>(res.max_se_bytes) / (1024.0 * 1024.0),
                  res.matched_sys_files);
    }
    return res;
}

ModDetectResult InspectSingleModDescriptorForTest(const wchar_t* mod_file_path, const wchar_t* eu4_user_dir) {
    ModDetectResult res{};
    res.enabled_mod_count = 1;
    InspectSingleMod(mod_file_path, eu4_user_dir, res);
    return res;
}

} // namespace eu4_detect
