#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cwchar>

extern "C" {
FARPROC g_orig_GetFileVersionInfoA        = nullptr;
FARPROC g_orig_GetFileVersionInfoByHandle = nullptr;
FARPROC g_orig_GetFileVersionInfoExA      = nullptr;
FARPROC g_orig_GetFileVersionInfoExW      = nullptr;
FARPROC g_orig_GetFileVersionInfoSizeA    = nullptr;
FARPROC g_orig_GetFileVersionInfoSizeExA  = nullptr;
FARPROC g_orig_GetFileVersionInfoSizeExW  = nullptr;
FARPROC g_orig_GetFileVersionInfoSizeW    = nullptr;
FARPROC g_orig_GetFileVersionInfoW        = nullptr;
FARPROC g_orig_VerFindFileA               = nullptr;
FARPROC g_orig_VerFindFileW               = nullptr;
FARPROC g_orig_VerInstallFileA            = nullptr;
FARPROC g_orig_VerInstallFileW            = nullptr;
FARPROC g_orig_VerLanguageNameA           = nullptr;
FARPROC g_orig_VerLanguageNameW           = nullptr;
FARPROC g_orig_VerQueryValueA             = nullptr;
FARPROC g_orig_VerQueryValueW             = nullptr;
}

namespace {

HMODULE g_sys_version = nullptr;
bool g_plugins_loaded = false;

bool InitSystemVersion() {
    if (g_sys_version) return true;

    wchar_t sys_dir[MAX_PATH] = {};
    UINT len = GetSystemDirectoryW(sys_dir, MAX_PATH);
    if (len == 0 || len + 16 >= MAX_PATH) return false;

    wchar_t full_path[MAX_PATH] = {};
    swprintf_s(full_path, L"%s\\version.dll", sys_dir);
    g_sys_version = LoadLibraryW(full_path);
    if (!g_sys_version) return false;

    g_orig_GetFileVersionInfoA        = GetProcAddress(g_sys_version, "GetFileVersionInfoA");
    g_orig_GetFileVersionInfoByHandle = GetProcAddress(g_sys_version, "GetFileVersionInfoByHandle");
    g_orig_GetFileVersionInfoExA      = GetProcAddress(g_sys_version, "GetFileVersionInfoExA");
    g_orig_GetFileVersionInfoExW      = GetProcAddress(g_sys_version, "GetFileVersionInfoExW");
    g_orig_GetFileVersionInfoSizeA    = GetProcAddress(g_sys_version, "GetFileVersionInfoSizeA");
    g_orig_GetFileVersionInfoSizeExA  = GetProcAddress(g_sys_version, "GetFileVersionInfoSizeExA");
    g_orig_GetFileVersionInfoSizeExW  = GetProcAddress(g_sys_version, "GetFileVersionInfoSizeExW");
    g_orig_GetFileVersionInfoSizeW    = GetProcAddress(g_sys_version, "GetFileVersionInfoSizeW");
    g_orig_GetFileVersionInfoW        = GetProcAddress(g_sys_version, "GetFileVersionInfoW");
    g_orig_VerFindFileA               = GetProcAddress(g_sys_version, "VerFindFileA");
    g_orig_VerFindFileW               = GetProcAddress(g_sys_version, "VerFindFileW");
    g_orig_VerInstallFileA            = GetProcAddress(g_sys_version, "VerInstallFileA");
    g_orig_VerInstallFileW            = GetProcAddress(g_sys_version, "VerInstallFileW");
    g_orig_VerLanguageNameA           = GetProcAddress(g_sys_version, "VerLanguageNameA");
    g_orig_VerLanguageNameW           = GetProcAddress(g_sys_version, "VerLanguageNameW");
    g_orig_VerQueryValueA             = GetProcAddress(g_sys_version, "VerQueryValueA");
    g_orig_VerQueryValueW             = GetProcAddress(g_sys_version, "VerQueryValueW");
    return true;
}

bool IsTargetEu4Process(wchar_t* out_exe_dir, size_t out_cap) {
    wchar_t exe_path[MAX_PATH] = {};
    DWORD n = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return false;

    const wchar_t* slash = wcsrchr(exe_path, L'\\');
    const wchar_t* base = slash ? (slash + 1) : exe_path;
    if (_wcsicmp(base, L"eu4.exe") != 0) return false;

    if (slash) {
        size_t dir_len = static_cast<size_t>(slash - exe_path + 1);
        if (dir_len >= out_cap) return false;
        wmemcpy(out_exe_dir, exe_path, dir_len);
        out_exe_dir[dir_len] = L'\0';
    } else {
        out_exe_dir[0] = L'\0';
    }
    return true;
}

void LoadPluginsFromDir(const wchar_t* exe_dir) {
    if (g_plugins_loaded) return;
    g_plugins_loaded = true;

    wchar_t pattern[MAX_PATH] = {};
    if (swprintf_s(pattern, L"%splugins\\*.dll", exe_dir) <= 0) return;

    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileW(pattern, &fd);
    if (hFind == INVALID_HANDLE_VALUE) return;

    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
        if (_wcsicmp(fd.cFileName, L"version.dll") == 0) continue;
        if (GetModuleHandleW(fd.cFileName) != nullptr) continue;

        wchar_t dll_path[MAX_PATH] = {};
        if (swprintf_s(dll_path, L"%splugins\\%s", exe_dir, fd.cFileName) > 0) {
            LoadLibraryW(dll_path);
        }
    } while (FindNextFileW(hFind, &fd));

    FindClose(hFind);
}

}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        if (!InitSystemVersion()) return FALSE;

        // Only load plugins when hosted inside eu4.exe; pass-through for any other executable.
        wchar_t exe_dir[MAX_PATH] = {};
        if (IsTargetEu4Process(exe_dir, MAX_PATH)) {
            LoadPluginsFromDir(exe_dir);
        }
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        if (lpvReserved == nullptr && g_sys_version) {
            FreeLibrary(g_sys_version);
            g_sys_version = nullptr;
        }
    }
    return TRUE;
}
