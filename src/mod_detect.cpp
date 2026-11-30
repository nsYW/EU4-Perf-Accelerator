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

constexpr uint32_t kMinSysFilesThreshold  = 10;
constexpr uint64_t kMinSeBytesThreshold   = 12ULL * 1024 * 1024;

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) {
        n = MultiByteToWideChar(CP_ACP, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
        if (n <= 0) return {};
        std::wstring out(static_cast<size_t>(n), L'\0');
        MultiByteToWideChar(CP_ACP, 0, s.c_str(), static_cast<int>(s.size()), &out[0], n);
        return out;
    }
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), static_cast<int>(s.size()), &out[0], n);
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
    while (!p.empty() && (p.back() == L'\\' || p.back() == L' ' || p.back() == L'\t' || p.back() == L'\r' || p.back() == L'\n')) {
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

bool StartsWithICaseAscii(const char* s, size_t slen, const char* prefix) {
    size_t plen = strlen(prefix);
    if (slen < plen) return false;
    for (size_t i = 0; i < plen; ++i) {
        if (std::tolower(static_cast<unsigned char>(s[i])) !=
            std::tolower(static_cast<unsigned char>(prefix[i]))) {
            return false;
        }
    }
    return true;
}

bool EndsWithICaseAscii(const char* s, size_t slen, const char* suffix) {
    size_t suflen = strlen(suffix);
    if (slen < suflen) return false;
    const char* p = s + (slen - suflen);
    for (size_t i = 0; i < suflen; ++i) {
        if (std::tolower(static_cast<unsigned char>(p[i])) !=
            std::tolower(static_cast<unsigned char>(suffix[i]))) {
            return false;
        }
    }
    return true;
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

bool IsAbsolutePathW(const std::wstring& p) {
    return (p.size() >= 2 && p[1] == L':') || (p.size() >= 2 && p[0] == L'\\' && p[1] == L'\\');
}

// Proper quote-aware JSON string array parser for "enabled_mods": [ ... ].
// Handles ']' inside mod paths/names and JSON escape sequences (\", \\, \/, etc.).
void ParseDlcLoadJson(const std::string& json, std::vector<std::string>& out_mods) {
    size_t key = json.find("\"enabled_mods\"");
    if (key == std::string::npos) return;
    size_t lb = json.find('[', key + 14);
    if (lb == std::string::npos) return;

    size_t i = lb + 1;
    const size_t n = json.size();
    while (i < n) {
        // Skip whitespace / commas
        while (i < n && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n' || json[i] == ',')) {
            ++i;
        }
        if (i >= n || json[i] == ']') break;
        if (json[i] != '"') {
            // Skip unexpected token until next comma, quote, or closing bracket
            ++i;
            continue;
        }
        ++i; // past opening '"'
        std::string item;
        while (i < n && json[i] != '"') {
            if (json[i] == '\\' && i + 1 < n) {
                ++i;
                char esc = json[i++];
                switch (esc) {
                    case '"':  item.push_back('"');  break;
                    case '\\': item.push_back('\\'); break;
                    case '/':  item.push_back('/');  break;
                    case 'b':  item.push_back('\b'); break;
                    case 'f':  item.push_back('\f'); break;
                    case 'n':  item.push_back('\n'); break;
                    case 'r':  item.push_back('\r'); break;
                    case 't':  item.push_back('\t'); break;
                    default:   item.push_back(esc);  break;
                }
            } else {
                item.push_back(json[i++]);
            }
        }
        if (i < n && json[i] == '"') ++i;
        if (!item.empty()) out_mods.push_back(std::move(item));
    }
}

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

// Line-start key matching prevents replace_path= from matching path=.
ModDescriptorInfo ParseModDescriptor(const std::string& content) {
    ModDescriptorInfo info{};
    size_t pos = 0;
    while (pos < content.size()) {
        size_t nl = content.find('\n', pos);
        if (nl == std::string::npos) nl = content.size();
        std::string line = content.substr(pos, nl - pos);
        pos = (nl < content.size()) ? (nl + 1) : nl;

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

uint16_t ReadLe16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t ReadLe32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

// Zero-dependency ZIP End-Of-Central-Directory (EOCD) + Central Directory reader.
// Reads only the EOCD tail (<=65.5 KB) and the Central Directory (no decompression!).
// Accurately inspects common/scripted_effects/*.txt even for Chinese/non-MEIOU ZIP mods.
bool InspectZipArchive(const wchar_t* zip_path, uint32_t& out_se_files, uint32_t& out_sys_files, uint64_t& out_se_bytes) {
    out_se_files = 0;
    out_sys_files = 0;
    out_se_bytes = 0;

    HANDLE h = CreateFileW(zip_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER fsz{};
    if (!GetFileSizeEx(h, &fsz) || fsz.QuadPart < 22) {
        CloseHandle(h);
        return false;
    }

    const uint64_t file_size = static_cast<uint64_t>(fsz.QuadPart);
    const uint32_t tail_len  = static_cast<uint32_t>((file_size > 65557ULL) ? 65557ULL : file_size);
    LARGE_INTEGER seek_pos{};
    seek_pos.QuadPart = static_cast<LONGLONG>(file_size - tail_len);
    if (!SetFilePointerEx(h, seek_pos, nullptr, FILE_BEGIN)) {
        CloseHandle(h);
        return false;
    }

    std::vector<uint8_t> tail(tail_len);
    DWORD rd = 0;
    if (!ReadFile(h, tail.data(), tail_len, &rd, nullptr) || rd < 22) {
        CloseHandle(h);
        return false;
    }

    // Locate EOCD signature 0x06054B50 from the end backwards
    int64_t eocd_off = -1;
    for (int64_t i = static_cast<int64_t>(rd) - 22; i >= 0; --i) {
        if (tail[i] == 0x50 && tail[i + 1] == 0x4B && tail[i + 2] == 0x05 && tail[i + 3] == 0x06) {
            uint16_t comment_len = ReadLe16(tail.data() + i + 20);
            if (static_cast<uint32_t>(i) + 22u + comment_len <= rd) {
                eocd_off = i;
                break;
            }
        }
    }
    if (eocd_off < 0) {
        CloseHandle(h);
        return false;
    }

    uint32_t cd_size   = ReadLe32(tail.data() + eocd_off + 12);
    uint32_t cd_offset = ReadLe32(tail.data() + eocd_off + 16);
    if (cd_size == 0 || cd_size > 32u * 1024u * 1024u || static_cast<uint64_t>(cd_offset) + cd_size > file_size) {
        CloseHandle(h);
        return false;
    }

    seek_pos.QuadPart = static_cast<LONGLONG>(cd_offset);
    if (!SetFilePointerEx(h, seek_pos, nullptr, FILE_BEGIN)) {
        CloseHandle(h);
        return false;
    }

    std::vector<uint8_t> cd(cd_size);
    DWORD cd_rd = 0;
    if (!ReadFile(h, cd.data(), cd_size, &cd_rd, nullptr) || cd_rd < cd_size) {
        CloseHandle(h);
        return false;
    }
    CloseHandle(h);

    size_t pos = 0;
    while (pos + 46 <= cd.size()) {
        if (ReadLe32(cd.data() + pos) != 0x02014B50u) break;
        uint32_t uncomp_sz = ReadLe32(cd.data() + pos + 24);
        uint16_t name_len  = ReadLe16(cd.data() + pos + 28);
        uint16_t extra_len = ReadLe16(cd.data() + pos + 30);
        uint16_t comm_len  = ReadLe16(cd.data() + pos + 32);
        size_t next_pos = pos + 46u + name_len + extra_len + comm_len;
        if (next_pos > cd.size()) break;

        const char* ename = reinterpret_cast<const char*>(cd.data() + pos + 46);
        // Normalize check: look for "common/scripted_effects/" prefix (with / or \) and ".txt" suffix
        constexpr const char* kSePrefix = "common/scripted_effects/";
        constexpr size_t kSePrefixLen   = 24;
        if (name_len > kSePrefixLen + 4 && EndsWithICaseAscii(ename, name_len, ".txt")) {
            bool match_dir = true;
            for (size_t k = 0; k < kSePrefixLen; ++k) {
                char c = ename[k];
                if (c == '\\') c = '/';
                if (std::tolower(static_cast<unsigned char>(c)) != kSePrefix[k]) {
                    match_dir = false;
                    break;
                }
            }
            if (match_dir) {
                const char* fname = ename + kSePrefixLen;
                size_t flen = name_len - kSePrefixLen;
                // Only direct children inside common/scripted_effects/
                bool has_slash = false;
                for (size_t k = 0; k < flen; ++k) {
                    if (fname[k] == '/' || fname[k] == '\\') { has_slash = true; break; }
                }
                if (!has_slash) {
                    ++out_se_files;
                    out_se_bytes += uncomp_sz;
                    if (StartsWithICaseAscii(fname, flen, "SYS-") || StartsWithICaseAscii(fname, flen, "00_MEIOU")) {
                        ++out_sys_files;
                    }
                }
            }
        }
        pos = next_pos;
    }
    return true;
}

void InspectSingleMod(const wchar_t* mod_file_path, const wchar_t* eu4_user_dir, ModDetectResult& out) {
    std::string raw = ReadSmallFileUtf8(mod_file_path, 256 * 1024);
    if (raw.empty()) return;

    ModDescriptorInfo desc = ParseModDescriptor(raw);

    if (!desc.path.empty()) {
        std::wstring mod_dir = NormalizeSlashes(Utf8ToWide(desc.path));
        if (!IsAbsolutePathW(mod_dir) && eu4_user_dir && eu4_user_dir[0]) {
            mod_dir = std::wstring(eu4_user_dir) + L"\\" + mod_dir;
        }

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

    if (!desc.archive.empty()) {
        std::wstring zip_path = NormalizeSlashes(Utf8ToWide(desc.archive));
        if (!IsAbsolutePathW(zip_path) && eu4_user_dir && eu4_user_dir[0]) {
            zip_path = std::wstring(eu4_user_dir) + L"\\" + zip_path;
        }
        uint32_t z_se_files = 0, z_sys_files = 0;
        uint64_t z_se_bytes = 0;
        if (InspectZipArchive(zip_path.c_str(), z_se_files, z_sys_files, z_se_bytes)) {
            if (z_se_bytes > out.max_se_bytes) out.max_se_bytes = z_se_bytes;
            if (z_sys_files > out.matched_sys_files) out.matched_sys_files = z_sys_files;
            if (!out.is_heavy_script && (z_sys_files >= kMinSysFilesThreshold || z_se_bytes >= kMinSeBytesThreshold)) {
                out.is_heavy_script = true;
                out.matched_se_files = z_se_files;
                out.matched_sys_files = z_sys_files;
                strncpy_s(out.matched_mod_name, desc.name.empty() ? "(unnamed zip mod)" : desc.name.c_str(), _TRUNCATE);
                sprintf_s(out.reason, "zip scripted_effects=%u files (%.1f MB), SYS-*=%u",
                          z_se_files, static_cast<double>(z_se_bytes) / (1024.0 * 1024.0), z_sys_files);
                return;
            }
        } else if (!out.is_heavy_script && desc.replaces_scripted_effects &&
                   (ContainsAsciiICase(desc.name, "MEIOU") || ContainsAsciiICase(desc.name, "M&T"))) {
            out.is_heavy_script = true;
            strncpy_s(out.matched_mod_name, desc.name.c_str(), _TRUNCATE);
            strncpy_s(out.reason, "zip archive with MEIOU signature + scripted_effects overhaul", _TRUNCATE);
        }
    }
}

} // namespace

std::wstring ResolveEu4UserDir(const char* eu4_exe_dir) {
    if (eu4_exe_dir && eu4_exe_dir[0]) {
        std::wstring exe_w = NormalizeSlashes(Utf8ToWide(eu4_exe_dir));
        std::wstring ud_file = exe_w + L"\\userdir.txt";
        std::string txt = ReadSmallFileUtf8(ud_file.c_str(), 4096);
        if (txt.size() >= 3 && static_cast<unsigned char>(txt[0]) == 0xEF &&
            static_cast<unsigned char>(txt[1]) == 0xBB && static_cast<unsigned char>(txt[2]) == 0xBF) {
            txt.erase(0, 3);
        }
        // Take first non-empty line
        size_t nl = txt.find_first_of("\r\n");
        if (nl != std::string::npos) txt.resize(nl);
        while (!txt.empty() && (txt.front() == ' ' || txt.front() == '\t' || txt.front() == '"')) txt.erase(0, 1);
        while (!txt.empty() && (txt.back() == ' ' || txt.back() == '\t' || txt.back() == '"')) txt.pop_back();
        if (!txt.empty()) {
            std::wstring p = NormalizeSlashes(Utf8ToWide(txt));
            if (!IsAbsolutePathW(p)) {
                p = exe_w + L"\\" + p;
            }
            return p;
        }
    }

    wchar_t docs[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, docs))) {
        std::wstring res = NormalizeSlashes(docs);
        res += L"\\Paradox Interactive\\Europa Universalis IV";
        return res;
    }
    return {};
}

ModDetectResult DetectActiveModProfile(const char* eu4_exe_dir) {
    ModDetectResult res{};
    std::wstring user_dir  = ResolveEu4UserDir(eu4_exe_dir);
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

void ParseDlcLoadJsonForTest(const std::string& json, std::vector<std::string>& out_mods) {
    ParseDlcLoadJson(json, out_mods);
}

bool InspectZipArchiveForTest(const wchar_t* zip_path, uint32_t& out_se_files, uint32_t& out_sys_files, uint64_t& out_se_bytes) {
    return InspectZipArchive(zip_path, out_se_files, out_sys_files, out_se_bytes);
}

}
