#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include "slab_alloc.h"
#include "mimalloc.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <vector>

namespace eu4_slab {

namespace {

constexpr uintptr_t kRvaCrtHeap        = 0x233D850;
constexpr uintptr_t kIatHeapFreeRva    = 0x1B663D0;
constexpr uintptr_t kIatHeapAllocRva   = 0x1B66570;
constexpr uintptr_t kIatHeapReAllocRva = 0x1B665B8;
constexpr uintptr_t kIatHeapSizeRva    = 0x1B665C8;

constexpr size_t kMaxMimallocBytes = 16ULL * 1024 * 1024;

uintptr_t g_eu4_base = 0;
std::atomic<HANDLE> g_crt_heap{nullptr};
std::atomic<bool> g_accept_new{false};
bool g_initialized = false;

alignas(64) std::atomic<uint64_t> g_passthrough_allocs{0};
alignas(64) std::atomic<uint64_t> g_cross_dll_frees{0};
uint64_t g_shielded_hooks = 0;

using FnHeapAlloc   = LPVOID(WINAPI*)(HANDLE, DWORD, SIZE_T);
using FnHeapFree    = BOOL(WINAPI*)(HANDLE, DWORD, LPVOID);
using FnHeapReAlloc = LPVOID(WINAPI*)(HANDLE, DWORD, LPVOID, SIZE_T);
using FnHeapSize    = SIZE_T(WINAPI*)(HANDLE, DWORD, LPCVOID);

using FnRtlFreeHeap       = BOOLEAN(NTAPI*)(PVOID, ULONG, PVOID);
using FnRtlReAllocateHeap = PVOID(NTAPI*)(PVOID, ULONG, PVOID, SIZE_T);
using FnRtlSizeHeap       = SIZE_T(NTAPI*)(PVOID, ULONG, PVOID);

FnHeapAlloc   g_orig_heap_alloc   = nullptr;
FnHeapFree    g_orig_heap_free    = nullptr;
FnHeapReAlloc g_orig_heap_realloc = nullptr;
FnHeapSize    g_orig_heap_size    = nullptr;

FnRtlFreeHeap       g_orig_rtl_free_heap    = nullptr;
FnRtlReAllocateHeap g_orig_rtl_realloc_heap = nullptr;
FnRtlSizeHeap       g_orig_rtl_size_heap    = nullptr;

uint8_t* g_ntdll_tramp_page = nullptr;
size_t   g_ntdll_tramp_used = 0;

__forceinline HANDLE GetEu4CrtHeap() {
    HANDLE h = g_crt_heap.load(std::memory_order_relaxed);
    if (h) return h;
    if (!g_eu4_base) return nullptr;
    HANDLE cur = *reinterpret_cast<HANDLE const*>(g_eu4_base + kRvaCrtHeap);
    if (cur) g_crt_heap.store(cur, std::memory_order_release);
    return cur;
}

__forceinline size_t AlignReq16(size_t bytes) {
    return (bytes <= 16) ? 16 : ((bytes + 15ULL) & ~15ULL);
}

BOOLEAN NTAPI DetourRtlFreeHeap(PVOID hHeap, ULONG flags, PVOID BaseAddress) {
    if (BaseAddress && mi_is_in_heap_region(BaseAddress)) {
        g_cross_dll_frees.fetch_add(1, std::memory_order_relaxed);
        mi_free(BaseAddress);
        return TRUE;
    }
    return g_orig_rtl_free_heap(hHeap, flags, BaseAddress);
}

PVOID NTAPI DetourRtlReAllocateHeap(PVOID hHeap, ULONG flags, PVOID BaseAddress, SIZE_T Size) {
    if (BaseAddress && mi_is_in_heap_region(BaseAddress)) {
        if (Size > (static_cast<SIZE_T>(-1) - 16ULL)) {
            if (flags & HEAP_GENERATE_EXCEPTIONS) RaiseException(STATUS_NO_MEMORY, 0, 0, nullptr);
            return nullptr;
        }
        bool in_place = (flags & HEAP_REALLOC_IN_PLACE_ONLY) != 0;
        bool zero_mem = (flags & HEAP_ZERO_MEMORY) != 0;
        size_t req = AlignReq16(Size);
        if (in_place) {
            size_t old_sz = mi_usable_size(BaseAddress);
            if (req <= old_sz) return BaseAddress;
            void* p = mi_expand(BaseAddress, req);
            if (!p) {
                if (flags & HEAP_GENERATE_EXCEPTIONS) RaiseException(STATUS_NO_MEMORY, 0, 0, nullptr);
                return nullptr;
            }
            if (zero_mem && req > old_sz) memset(reinterpret_cast<uint8_t*>(p) + old_sz, 0, req - old_sz);
            return p;
        }
        void* p = zero_mem ? mi_rezalloc(BaseAddress, req) : mi_realloc(BaseAddress, req);
        if (!p && (flags & HEAP_GENERATE_EXCEPTIONS)) RaiseException(STATUS_NO_MEMORY, 0, 0, nullptr);
        return p;
    }
    return g_orig_rtl_realloc_heap(hHeap, flags, BaseAddress, Size);
}

SIZE_T NTAPI DetourRtlSizeHeap(PVOID hHeap, ULONG flags, PVOID BaseAddress) {
    if (BaseAddress && mi_is_in_heap_region(BaseAddress)) {
        return mi_usable_size(BaseAddress);
    }
    return g_orig_rtl_size_heap(hHeap, flags, BaseAddress);
}

LPVOID WINAPI DetourHeapAlloc(HANDLE hHeap, DWORD dwFlags, SIZE_T dwBytes) {
    constexpr DWORD kAllowedFlags = HEAP_ZERO_MEMORY | HEAP_NO_SERIALIZE;
    if (g_accept_new.load(std::memory_order_relaxed) &&
        dwBytes <= kMaxMimallocBytes &&
        (dwFlags & ~kAllowedFlags) == 0 &&
        hHeap == GetEu4CrtHeap() && hHeap != nullptr) {
        size_t req = AlignReq16(dwBytes);
        void* p = (dwFlags & HEAP_ZERO_MEMORY) ? mi_zalloc(req) : mi_malloc(req);
        if (p) return p;
    }
    g_passthrough_allocs.fetch_add(1, std::memory_order_relaxed);
    return g_orig_heap_alloc(hHeap, dwFlags, dwBytes);
}

BOOL WINAPI DetourHeapFree(HANDLE hHeap, DWORD dwFlags, LPVOID lpMem) {
    if (lpMem && mi_is_in_heap_region(lpMem)) {
        mi_free(lpMem);
        return TRUE;
    }
    return g_orig_heap_free(hHeap, dwFlags, lpMem);
}

SIZE_T WINAPI DetourHeapSize(HANDLE hHeap, DWORD dwFlags, LPCVOID lpMem) {
    if (lpMem && mi_is_in_heap_region(lpMem)) {
        return mi_usable_size(lpMem);
    }
    return g_orig_heap_size(hHeap, dwFlags, lpMem);
}

LPVOID WINAPI DetourHeapReAlloc(HANDLE hHeap, DWORD dwFlags, LPVOID lpMem, SIZE_T dwBytes) {
    if (lpMem && mi_is_in_heap_region(lpMem)) {
        if (dwBytes > (static_cast<SIZE_T>(-1) - 16ULL)) {
            if (dwFlags & HEAP_GENERATE_EXCEPTIONS) RaiseException(STATUS_NO_MEMORY, 0, 0, nullptr);
            return nullptr;
        }
        bool in_place = (dwFlags & HEAP_REALLOC_IN_PLACE_ONLY) != 0;
        bool zero_mem = (dwFlags & HEAP_ZERO_MEMORY) != 0;
        size_t req = AlignReq16(dwBytes);
        if (in_place) {
            size_t old_sz = mi_usable_size(lpMem);
            if (req <= old_sz) return lpMem;
            void* p = mi_expand(lpMem, req);
            if (!p) {
                if (dwFlags & HEAP_GENERATE_EXCEPTIONS) RaiseException(STATUS_NO_MEMORY, 0, 0, nullptr);
                return nullptr;
            }
            if (zero_mem && req > old_sz) {
                memset(reinterpret_cast<uint8_t*>(p) + old_sz, 0, req - old_sz);
            }
            return p;
        }
        void* p = zero_mem ? mi_rezalloc(lpMem, req) : mi_realloc(lpMem, req);
        if (!p && (dwFlags & HEAP_GENERATE_EXCEPTIONS)) RaiseException(STATUS_NO_MEMORY, 0, 0, nullptr);
        return p;
    }
    return g_orig_heap_realloc(hHeap, dwFlags, lpMem, dwBytes);
}

// Accept only position-independent prologue instructions (no RIP-relative operands or branches).
size_t DecodeSafeX64InsnLen(const uint8_t* p) {
    // Support Intel CET endbr64 (F3 0F 1E FA) and 66 90 / 0F 1F multi-byte NOPs on Win11 24H2+.
    if (p[0] == 0xF3 && p[1] == 0x0F && p[2] == 0x1E && p[3] == 0xFA) return 4;
    if (p[0] == 0x66 && p[1] == 0x90) return 2;
    if (p[0] == 0x0F && p[1] == 0x1F) {
        uint8_t modrm = p[2];
        uint8_t mod = modrm >> 6;
        uint8_t rm  = modrm & 7;
        size_t len = 3;
        if (mod == 3) return len;
        if (mod == 0 && rm == 5) return 0;
        if (rm == 4) {
            uint8_t sib = p[len++];
            if (mod == 0 && (sib & 7) == 5) return len + 4;
        }
        if (mod == 0) return len;
        if (mod == 1) return len + 1;
        if (mod == 2) return len + 4;
    }

    size_t i = 0;

    uint8_t rex = 0;
    if ((p[i] & 0xF0) == 0x40) {
        rex = p[i++];
    }
    uint8_t op = p[i++];

    if ((op & 0xF0) == 0x50) return i;

    if (op == 0x90) return i;

    if (op == 0x83) {
        uint8_t modrm = p[i++];
        if ((modrm & 0xC0) == 0xC0) return i + 1;
        return 0;
    }

    if (op == 0x81) {
        uint8_t modrm = p[i++];
        if ((modrm & 0xC0) == 0xC0) return i + 4;
        return 0;
    }

    if (op == 0x89 || op == 0x8B || op == 0x31 || op == 0x33 || op == 0x85 || op == 0x8D) {
        uint8_t modrm = p[i++];
        uint8_t mod = modrm >> 6;
        uint8_t rm  = modrm & 7;
        if (mod == 3) return i;
        if (mod == 0 && rm == 5) return 0;
        if (rm == 4) {

            uint8_t sib = p[i++];
            uint8_t base = sib & 7;
            if (mod == 0 && base == 5) return i + 4;
        }
        if (mod == 0) return i;
        if (mod == 1) return i + 1;
        if (mod == 2) return i + 4;
    }

    (void)rex;
    return 0;
}

size_t ComputeSafePrologueLen(const uint8_t* fn, size_t min_bytes) {
    size_t total = 0;
    while (total < min_bytes) {
        size_t len = DecodeSafeX64InsnLen(fn + total);
        if (len == 0) return 0;
        total += len;
        if (total > 32) return 0;
    }
    return total;
}

void WriteAbsJmp64(uint8_t* dst, uint64_t target) {
    dst[0] = 0xFF;
    dst[1] = 0x25;
    *reinterpret_cast<uint32_t*>(dst + 2) = 0;
    *reinterpret_cast<uint64_t*>(dst + 6) = target;
}

struct NtdllHookBackup {
    uint8_t* src = nullptr;
    size_t   len = 0;
    uint8_t  orig[32]{};
};

struct SlabSuspendGuard {
    std::vector<HANDLE> handles;
    void SuspendOthers(uintptr_t patch_start, size_t patch_len) {
        DWORD self_tid = GetCurrentThreadId();
        DWORD self_pid = GetCurrentProcessId();
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snap == INVALID_HANDLE_VALUE) return;
        THREADENTRY32 te{};
        te.dwSize = sizeof(te);
        if (Thread32First(snap, &te)) {
            do {
                if (te.th32OwnerProcessID == self_pid && te.th32ThreadID != self_tid) {
                    HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, te.th32ThreadID);
                    if (h) {
                        if (SuspendThread(h) != static_cast<DWORD>(-1)) {
                            for (int retry = 0; retry < 8; ++retry) {
                                CONTEXT ctx{};
                                ctx.ContextFlags = CONTEXT_CONTROL;
                                if (!GetThreadContext(h, &ctx)) break;
                                if (ctx.Rip >= patch_start && ctx.Rip < patch_start + patch_len) {
                                    ResumeThread(h);
                                    Sleep(0);
                                    if (SuspendThread(h) == static_cast<DWORD>(-1)) {
                                        CloseHandle(h);
                                        h = nullptr;
                                        break;
                                    }
                                } else {
                                    break;
                                }
                            }
                            if (h) handles.push_back(h);
                        } else {
                            CloseHandle(h);
                        }
                    }
                }
            } while (Thread32Next(snap, &te));
        }
        CloseHandle(snap);
    }
    ~SlabSuspendGuard() {
        for (HANDLE h : handles) {
            ResumeThread(h);
            CloseHandle(h);
        }
    }
};

void RollbackNtdllHook(const NtdllHookBackup& b) {
    if (!b.src || b.len == 0) return;
    SlabSuspendGuard guard;
    guard.SuspendOthers(reinterpret_cast<uintptr_t>(b.src), b.len);
    DWORD old_prot = 0;
    if (VirtualProtect(b.src, b.len, PAGE_EXECUTE_READWRITE, &old_prot)) {
        memcpy(b.src, b.orig, b.len);
        FlushInstructionCache(GetCurrentProcess(), b.src, b.len);
        DWORD tmp = 0;
        VirtualProtect(b.src, b.len, old_prot, &tmp);
    }
}

bool InstallNtdllShieldHook(void* target_fn, void* detour_fn, void** out_orig, NtdllHookBackup& out_bak) {
    if (!target_fn || !detour_fn || !out_orig) return false;
    auto* src = reinterpret_cast<uint8_t*>(target_fn);
    size_t plen = ComputeSafePrologueLen(src, 14);
    if (plen < 14 || plen > sizeof(out_bak.orig)) return false;

    if (!g_ntdll_tramp_page) {
        g_ntdll_tramp_page = reinterpret_cast<uint8_t*>(
            VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!g_ntdll_tramp_page) return false;
        memset(g_ntdll_tramp_page, 0xCC, 4096);
    }
    size_t off = (g_ntdll_tramp_used + 15) & ~size_t(15);
    if (off + plen + 16 > 4096) return false;

    uint8_t* tramp = g_ntdll_tramp_page + off;
    memcpy(tramp, src, plen);
    WriteAbsJmp64(tramp + plen, reinterpret_cast<uint64_t>(src + plen));
    g_ntdll_tramp_used = off + plen + 14;
    FlushInstructionCache(GetCurrentProcess(), tramp, plen + 14);

    *out_orig = tramp;
    MemoryBarrier();

    out_bak.src = src;
    out_bak.len = plen;
    memcpy(out_bak.orig, src, plen);

    SlabSuspendGuard guard;
    guard.SuspendOthers(reinterpret_cast<uintptr_t>(src), plen);

    DWORD old_prot = 0;
    if (!VirtualProtect(src, plen, PAGE_EXECUTE_READWRITE, &old_prot)) {
        out_bak.src = nullptr;
        return false;
    }
    WriteAbsJmp64(src, reinterpret_cast<uint64_t>(detour_fn));
    for (size_t i = 14; i < plen; ++i) src[i] = 0x90;
    FlushInstructionCache(GetCurrentProcess(), src, plen);
    DWORD tmp = 0;
    VirtualProtect(src, plen, old_prot, &tmp);
    return true;
}

bool VerifyIatPointsToKernelOrNtdll(uintptr_t slot_addr, HMODULE hK32, HMODULE hNt,
                                    const char* k32_name, const char* nt_name) {
    void* cur = *reinterpret_cast<void* const*>(slot_addr);
    if (!cur) return false;
    void* exp1 = hK32 ? reinterpret_cast<void*>(GetProcAddress(hK32, k32_name)) : nullptr;
    void* exp2 = hNt  ? reinterpret_cast<void*>(GetProcAddress(hNt,  nt_name))  : nullptr;
    return (cur == exp1 || cur == exp2);
}

bool SwapIatSlot(uintptr_t slot_addr, void* new_fn, void** out_orig) {
    auto* slot = reinterpret_cast<PVOID volatile*>(slot_addr);
    void* cur = *slot;
    if (!cur) return false;
    // Publish original function pointer before swapping IAT so concurrent threads never see nullptr.
    if (out_orig) *out_orig = cur;
    MemoryBarrier();
    DWORD old_prot = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(slot_addr), sizeof(void*), PAGE_READWRITE, &old_prot)) {
        if (out_orig) *out_orig = nullptr;
        return false;
    }
    void* prev = InterlockedExchangePointer(slot, new_fn);
    if (out_orig && prev != cur) *out_orig = prev;
    DWORD tmp = 0;
    VirtualProtect(reinterpret_cast<void*>(slot_addr), sizeof(void*), old_prot, &tmp);
    return prev != nullptr;
}

void AppendLog(const char* path, const char* line) {
    if (!path || !path[0]) return;
    HANDLE h = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    WriteFile(h, line, static_cast<DWORD>(strlen(line)), &w, nullptr);
    WriteFile(h, "\r\n", 2, &w, nullptr);
    CloseHandle(h);
}

void ConfigureMimalloc() {
    mi_process_init();

    mi_option_set(mi_option_purge_delay, 2000);
    mi_option_set(mi_option_show_errors, 0);
    mi_option_set(mi_option_show_stats, 0);
    mi_option_set(mi_option_verbose, 0);
    mi_option_set(mi_option_destroy_on_exit, 0);
}

}

bool InitSlabAllocator(uintptr_t eu4_base, const char* log_path) {
    if (g_initialized) return true;
    g_eu4_base = eu4_base;

    ConfigureMimalloc();

    HMODULE hNtdll = GetModuleHandleA("ntdll.dll");
    if (!hNtdll) {
        AppendLog(log_path, "[mimalloc] ntdll.dll not found — fallback to native heap");
        return false;
    }
    void* pRtlFree    = reinterpret_cast<void*>(GetProcAddress(hNtdll, "RtlFreeHeap"));
    void* pRtlReAlloc = reinterpret_cast<void*>(GetProcAddress(hNtdll, "RtlReAllocateHeap"));
    void* pRtlSize    = reinterpret_cast<void*>(GetProcAddress(hNtdll, "RtlSizeHeap"));

    HMODULE hK32 = GetModuleHandleA("kernel32.dll");
    bool iat_match =
        VerifyIatPointsToKernelOrNtdll(eu4_base + kIatHeapAllocRva,   hK32, hNtdll, "HeapAlloc",   "RtlAllocateHeap") &&
        VerifyIatPointsToKernelOrNtdll(eu4_base + kIatHeapFreeRva,    hK32, hNtdll, "HeapFree",    "RtlFreeHeap") &&
        VerifyIatPointsToKernelOrNtdll(eu4_base + kIatHeapReAllocRva, hK32, hNtdll, "HeapReAlloc", "RtlReAllocateHeap") &&
        VerifyIatPointsToKernelOrNtdll(eu4_base + kIatHeapSizeRva,    hK32, hNtdll, "HeapSize",    "RtlSizeHeap");
    if (!iat_match) {
        AppendLog(log_path, "[mimalloc] eu4.exe IAT slot signature mismatch — safe fallback to native heap");
        return false;
    }

    // Install ntdll Rtl*Heap free/realloc/size shields before swapping eu4.exe Heap IAT.
    NtdllHookBackup bak[3]{};
    bool rtl_ok = true;
    rtl_ok &= InstallNtdllShieldHook(pRtlFree,    reinterpret_cast<void*>(&DetourRtlFreeHeap),       reinterpret_cast<void**>(&g_orig_rtl_free_heap),    bak[0]);
    rtl_ok &= InstallNtdllShieldHook(pRtlReAlloc, reinterpret_cast<void*>(&DetourRtlReAllocateHeap), reinterpret_cast<void**>(&g_orig_rtl_realloc_heap), bak[1]);
    rtl_ok &= InstallNtdllShieldHook(pRtlSize,    reinterpret_cast<void*>(&DetourRtlSizeHeap),       reinterpret_cast<void**>(&g_orig_rtl_size_heap),    bak[2]);
    if (!rtl_ok) {
        for (int i = 2; i >= 0; --i) RollbackNtdllHook(bak[i]);
        AppendLog(log_path, "[mimalloc] ntdll Rtl*Heap prologue check failed — safe fallback to native heap");
        return false;
    }
    g_shielded_hooks = 3;

    bool ok = true;
    ok &= SwapIatSlot(eu4_base + kIatHeapFreeRva,    reinterpret_cast<void*>(&DetourHeapFree),    reinterpret_cast<void**>(&g_orig_heap_free));
    ok &= SwapIatSlot(eu4_base + kIatHeapSizeRva,    reinterpret_cast<void*>(&DetourHeapSize),    reinterpret_cast<void**>(&g_orig_heap_size));
    ok &= SwapIatSlot(eu4_base + kIatHeapReAllocRva, reinterpret_cast<void*>(&DetourHeapReAlloc), reinterpret_cast<void**>(&g_orig_heap_realloc));
    ok &= SwapIatSlot(eu4_base + kIatHeapAllocRva,   reinterpret_cast<void*>(&DetourHeapAlloc),   reinterpret_cast<void**>(&g_orig_heap_alloc));

    if (!ok) {
        AppendLog(log_path, "[mimalloc] eu4.exe IAT hook failed — fallback to native heap");
        return false;
    }

    g_accept_new.store(true, std::memory_order_release);
    g_initialized = true;
    AppendLog(log_path, "  [IAT+RtlShield]  Microsoft mimalloc v2.1.9 (_crtheap <=16MB, process-wide ntdll Rtl*Heap shield) : OK");
    return true;
}

void ShutdownSlabAllocator() {
    // Stop routing new allocations to mimalloc, but keep free/realloc/size shields active for CRT exit.
    g_accept_new.store(false, std::memory_order_release);
}

SlabStats GetSlabStats() {
    SlabStats s{};
    s.active = g_initialized;
    s.passthrough_allocs = g_passthrough_allocs.load(std::memory_order_relaxed);
    s.cross_dll_frees = g_cross_dll_frees.load(std::memory_order_relaxed);
    s.shielded_dlls = g_shielded_hooks;
    size_t elapsed = 0, user_ms = 0, sys_ms = 0, cur_rss = 0, peak_rss = 0, cur_commit = 0, peak_commit = 0, pf = 0;
    mi_process_info(&elapsed, &user_ms, &sys_ms, &cur_rss, &peak_rss, &cur_commit, &peak_commit, &pf);
    s.current_commit_mb = cur_commit / (1024ULL * 1024ULL);
    s.peak_commit_mb = peak_commit / (1024ULL * 1024ULL);
    return s;
}

bool InitSlabArenaForTest() {
    ConfigureMimalloc();
    g_accept_new.store(true, std::memory_order_release);
    return true;
}

void* TestSlabAlloc(size_t bytes, bool zero_mem) {
    size_t req = AlignReq16(bytes);
    return zero_mem ? mi_zalloc(req) : mi_malloc(req);
}

void TestSlabFree(void* ptr) {
    if (ptr && mi_is_in_heap_region(ptr)) mi_free(ptr);
}

void* TestSlabReAlloc(void* ptr, size_t new_bytes, bool zero_mem, bool in_place_only) {
    if (!ptr || !mi_is_in_heap_region(ptr)) return nullptr;
    size_t req = AlignReq16(new_bytes);
    if (in_place_only) {
        size_t old_sz = mi_usable_size(ptr);
        if (req <= old_sz) return ptr;
        void* p = mi_expand(ptr, req);
        if (!p) return nullptr;
        if (zero_mem && req > old_sz) memset(reinterpret_cast<uint8_t*>(p) + old_sz, 0, req - old_sz);
        return p;
    }
    return zero_mem ? mi_rezalloc(ptr, req) : mi_realloc(ptr, req);
}

size_t TestSlabSize(void* ptr) {
    if (!ptr || !mi_is_in_heap_region(ptr)) return 0;
    return mi_usable_size(ptr);
}

bool TestIsInSlabArena(const void* ptr) {
    return ptr != nullptr && mi_is_in_heap_region(ptr);
}

bool TestVerifyNtdllPrologues() {
    HMODULE hNtdll = GetModuleHandleA("ntdll.dll");
    if (!hNtdll) return false;
    const char* names[3] = { "RtlFreeHeap", "RtlReAllocateHeap", "RtlSizeHeap" };
    for (int i = 0; i < 3; ++i) {
        auto* p = reinterpret_cast<const uint8_t*>(GetProcAddress(hNtdll, names[i]));
        if (!p) return false;
        size_t len = ComputeSafePrologueLen(p, 14);
        if (len < 14) {
            printf("[FAIL] ntdll!%s safe prologue decode failed (len=%zu)\n", names[i], len);
            return false;
        }
    }
    return true;
}

}
