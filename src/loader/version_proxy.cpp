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

constexpr size_t kPathBufLen = 4096;

HMODULE g_sys_version = nullptr;
bool g_plugins_loaded = false;

DWORD WINAPI MissingVersionExportStub() {
    SetLastError(ERROR_PROC_NOT_FOUND);
    return 0;
}

FARPROC ResolveOrStub(HMODULE mod, const char* name) {
    FARPROC p = GetProcAddress(mod, name);
    return p ? p : reinterpret_cast<FARPROC>(&MissingVersionExportStub);
}

bool InitSystemVersion() {
    if (g_sys_version) return true;

    wchar_t sys_dir[kPathBufLen] = {};
    UINT len = GetSystemDirectoryW(sys_dir, static_cast<UINT>(kPathBufLen));
    if (len == 0 || len + 16 >= kPathBufLen) return false;

    wchar_t full_path[kPathBufLen] = {};
    if (_snwprintf_s(full_path, kPathBufLen, _TRUNCATE, L"%s\\version.dll", sys_dir) <= 0) return false;
    g_sys_version = LoadLibraryW(full_path);
    if (!g_sys_version) return false;

    g_orig_GetFileVersionInfoA        = ResolveOrStub(g_sys_version, "GetFileVersionInfoA");
    g_orig_GetFileVersionInfoByHandle = ResolveOrStub(g_sys_version, "GetFileVersionInfoByHandle");
    g_orig_GetFileVersionInfoExA      = ResolveOrStub(g_sys_version, "GetFileVersionInfoExA");
    g_orig_GetFileVersionInfoExW      = ResolveOrStub(g_sys_version, "GetFileVersionInfoExW");
    g_orig_GetFileVersionInfoSizeA    = ResolveOrStub(g_sys_version, "GetFileVersionInfoSizeA");
    g_orig_GetFileVersionInfoSizeExA  = ResolveOrStub(g_sys_version, "GetFileVersionInfoSizeExA");
    g_orig_GetFileVersionInfoSizeExW  = ResolveOrStub(g_sys_version, "GetFileVersionInfoSizeExW");
    g_orig_GetFileVersionInfoSizeW    = ResolveOrStub(g_sys_version, "GetFileVersionInfoSizeW");
    g_orig_GetFileVersionInfoW        = ResolveOrStub(g_sys_version, "GetFileVersionInfoW");
    g_orig_VerFindFileA               = ResolveOrStub(g_sys_version, "VerFindFileA");
    g_orig_VerFindFileW               = ResolveOrStub(g_sys_version, "VerFindFileW");
    g_orig_VerInstallFileA            = ResolveOrStub(g_sys_version, "VerInstallFileA");
    g_orig_VerInstallFileW            = ResolveOrStub(g_sys_version, "VerInstallFileW");
    g_orig_VerLanguageNameA           = ResolveOrStub(g_sys_version, "VerLanguageNameA");
    g_orig_VerLanguageNameW           = ResolveOrStub(g_sys_version, "VerLanguageNameW");
    g_orig_VerQueryValueA             = ResolveOrStub(g_sys_version, "VerQueryValueA");
    g_orig_VerQueryValueW             = ResolveOrStub(g_sys_version, "VerQueryValueW");
    return true;
}

bool IsTargetEu4Process(wchar_t* out_exe_dir, size_t out_cap) {
    wchar_t exe_path[kPathBufLen] = {};
    DWORD n = GetModuleFileNameW(nullptr, exe_path, static_cast<DWORD>(kPathBufLen));
    if (n == 0 || n >= kPathBufLen) return false;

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

    wchar_t pattern[kPathBufLen] = {};
    if (_snwprintf_s(pattern, kPathBufLen, _TRUNCATE, L"%splugins\\*.dll", exe_dir) <= 0) return;

    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileW(pattern, &fd);
    if (hFind == INVALID_HANDLE_VALUE) return;

    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
        if (_wcsicmp(fd.cFileName, L"version.dll") == 0) continue;
        if (GetModuleHandleW(fd.cFileName) != nullptr) continue;

        wchar_t dll_path[kPathBufLen] = {};
        if (_snwprintf_s(dll_path, kPathBufLen, _TRUNCATE, L"%splugins\\%s", exe_dir, fd.cFileName) > 0) {
            HMODULE hm = LoadLibraryExW(dll_path, nullptr,
                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
            if (!hm) {
                // Fallback for Win7 without KB2533623
                LoadLibraryW(dll_path);
            }
        }
    } while (FindNextFileW(hFind, &fd));

    FindClose(hFind);
}

} // namespace

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        if (!InitSystemVersion()) return FALSE;

        wchar_t exe_dir[kPathBufLen] = {};
        if (IsTargetEu4Process(exe_dir, kPathBufLen)) {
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
