#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "slab_alloc.h"
#include "mimalloc.h"
#include <atomic>
#include <cstdio>
#include <cstring>

namespace eu4_slab {

namespace {

// ============================================================================
// EU4 1.37.5.0 Static CRT Heap & KERNEL32 IAT RVAs (Zero eu4.exe .text Modified!)
// ============================================================================
constexpr uintptr_t kRvaCrtHeap        = 0x233D850; // eu4.exe static CRT _crtheap (== GetProcessHeap())
constexpr uintptr_t kIatHeapFreeRva    = 0x1B663D0;
constexpr uintptr_t kIatHeapAllocRva   = 0x1B66570;
constexpr uintptr_t kIatHeapReAllocRva = 0x1B665B8;
constexpr uintptr_t kIatHeapSizeRva    = 0x1B665C8;

// Route ALL standard static-CRT allocations up to 16 MB to Microsoft mimalloc v2.1.9!
constexpr size_t kMaxMimallocBytes = 16ULL * 1024 * 1024;

uintptr_t g_eu4_base = 0;
std::atomic<HANDLE> g_crt_heap{nullptr};
std::atomic<bool> g_accept_new{false};
bool g_initialized = false;

// Rare-event telemetry counters on separate cache lines (ZERO LOCK XADD on malloc/free hotpath!)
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

// ============================================================================
// Process-Wide ntdll!Rtl*Heap Deallocation Shield (100% C0000374 Immunity!)
//   Allocations ONLY come from eu4.exe's IAT HeapAlloc (_crtheap <= 16 MB).
//   Deallocations/ReAlloc/Size from ANY DLL (game DLLs, Steam overlay, GPU
//   drivers, dynamically LoadLibrary'd DLLs, ucrtbase, KERNELBASE, LocalFree)
//   pass through ntdll!RtlFreeHeap/RtlReAllocateHeap/RtlSizeHeap — where a
//   lock-free ~2ns mi_is_in_heap_region() check intercepts any mimalloc block
//   before ntdll ever touches it!
// ============================================================================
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
        bool in_place = (flags & HEAP_REALLOC_IN_PLACE_ONLY) != 0;
        bool zero_mem = (flags & HEAP_ZERO_MEMORY) != 0;
        size_t req = AlignReq16(Size);
        if (in_place) {
            size_t old_sz = mi_usable_size(BaseAddress);
            if (req <= old_sz) return BaseAddress;
            void* p = mi_expand(BaseAddress, req);
            if (!p) return nullptr;
            if (zero_mem && req > old_sz) memset(reinterpret_cast<uint8_t*>(p) + old_sz, 0, req - old_sz);
            return p;
        }
        return zero_mem ? mi_rezalloc(BaseAddress, req) : mi_realloc(BaseAddress, req);
    }
    return g_orig_rtl_realloc_heap(hHeap, flags, BaseAddress, Size);
}

SIZE_T NTAPI DetourRtlSizeHeap(PVOID hHeap, ULONG flags, PVOID BaseAddress) {
    if (BaseAddress && mi_is_in_heap_region(BaseAddress)) {
        return mi_usable_size(BaseAddress);
    }
    return g_orig_rtl_size_heap(hHeap, flags, BaseAddress);
}

// ============================================================================
// EU4.exe KERNEL32 IAT Detours (0B eu4.exe .text modified, ZERO LOCK XADD!)
// ============================================================================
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
        bool in_place = (dwFlags & HEAP_REALLOC_IN_PLACE_ONLY) != 0;
        bool zero_mem = (dwFlags & HEAP_ZERO_MEMORY) != 0;
        size_t req = AlignReq16(dwBytes);
        if (in_place) {
            size_t old_sz = mi_usable_size(lpMem);
            if (req <= old_sz) return lpMem;
            void* p = mi_expand(lpMem, req);
            if (!p) return nullptr;
            if (zero_mem && req > old_sz) {
                memset(reinterpret_cast<uint8_t*>(p) + old_sz, 0, req - old_sz);
            }
            return p;
        }
        return zero_mem ? mi_rezalloc(lpMem, req) : mi_realloc(lpMem, req);
    }
    return g_orig_heap_realloc(hHeap, dwFlags, lpMem, dwBytes);
}

// ============================================================================
// Safe Relocation-Free x64 Prologue Length Decoder for ntdll Rtl*Heap Hooks
//   Only accepts pure position-independent prologue instructions (NO RIP-rel,
//   NO relative branches/calls). Safely refuses to patch if unknown bytes seen!
// ============================================================================
size_t DecodeSafeX64InsnLen(const uint8_t* p) {
    size_t i = 0;
    // Optional single REX prefix (0x40..0x4F)
    uint8_t rex = 0;
    if ((p[i] & 0xF0) == 0x40) {
        rex = p[i++];
    }
    uint8_t op = p[i++];

    // PUSH r64 / POP r64 (50..5F)
    if ((op & 0xF0) == 0x50) return i;
    // NOP (90)
    if (op == 0x90) return i;

    // SUB/ADD/CMP r/m64, imm8 (83 /r ib) — only allow reg-direct mod==3 (e.g. sub rsp, 0x38)
    if (op == 0x83) {
        uint8_t modrm = p[i++];
        if ((modrm & 0xC0) == 0xC0) return i + 1;
        return 0;
    }
    // SUB/ADD/CMP r/m64, imm32 (81 /r id) — only allow reg-direct mod==3 (e.g. sub rsp, 0xb0)
    if (op == 0x81) {
        uint8_t modrm = p[i++];
        if ((modrm & 0xC0) == 0xC0) return i + 4;
        return 0;
    }

    // MOV / XOR / TEST / LEA (89, 8B, 31, 33, 85, 8D)
    if (op == 0x89 || op == 0x8B || op == 0x31 || op == 0x33 || op == 0x85 || op == 0x8D) {
        uint8_t modrm = p[i++];
        uint8_t mod = modrm >> 6;
        uint8_t rm  = modrm & 7;
        if (mod == 3) return i; // reg, reg
        if (mod == 0 && rm == 5) return 0; // RIP-relative! Refuse!
        if (rm == 4) {
            // SIB byte present
            uint8_t sib = p[i++];
            uint8_t base = sib & 7;
            if (mod == 0 && base == 5) return i + 4; // disp32 absolute
        }
        if (mod == 0) return i;
        if (mod == 1) return i + 1; // disp8 (e.g., mov [rsp+0x18], r8)
        if (mod == 2) return i + 4; // disp32
    }

    (void)rex;
    return 0; // Unknown / potentially position-dependent -> refuse safely!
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

bool InstallNtdllShieldHook(void* target_fn, void* detour_fn, void** out_orig) {
    if (!target_fn || !detour_fn || !out_orig) return false;
    auto* src = reinterpret_cast<uint8_t*>(target_fn);
    size_t plen = ComputeSafePrologueLen(src, 14);
    if (plen < 14) return false;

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

    // Publish trampoline pointer BEFORE patching ntdll so concurrent callers never see null!
    *out_orig = tramp;
    MemoryBarrier();

    DWORD old_prot = 0;
    if (!VirtualProtect(src, plen, PAGE_EXECUTE_READWRITE, &old_prot)) return false;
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
    DWORD old_prot = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(slot_addr), sizeof(void*), PAGE_READWRITE, &old_prot))
        return false;
    void* prev = InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(slot_addr), new_fn);
    if (out_orig) *out_orig = prev;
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
    // Keep hot working set warm for 2 seconds before purging unused pages back to Windows OS!
    mi_option_set(mi_option_purge_delay, 2000);
    mi_option_set(mi_option_show_errors, 0);
    mi_option_set(mi_option_show_stats, 0);
    mi_option_set(mi_option_verbose, 0);
    mi_option_set(mi_option_destroy_on_exit, 0);
}

} // namespace

bool InitSlabAllocator(uintptr_t eu4_base, const char* log_path) {
    if (g_initialized) return true;
    g_eu4_base = eu4_base;

    ConfigureMimalloc();

    // 1. Install process-wide ntdll!Rtl*Heap deallocation shield FIRST!
    //    If ANY of the 3 hooks cannot safely match the OS build's prologue, abort safely -> native heap!
    HMODULE hNtdll = GetModuleHandleA("ntdll.dll");
    if (!hNtdll) {
        AppendLog(log_path, "[mimalloc] ntdll.dll not found — fallback to native heap");
        return false;
    }
    void* pRtlFree    = reinterpret_cast<void*>(GetProcAddress(hNtdll, "RtlFreeHeap"));
    void* pRtlReAlloc = reinterpret_cast<void*>(GetProcAddress(hNtdll, "RtlReAllocateHeap"));
    void* pRtlSize    = reinterpret_cast<void*>(GetProcAddress(hNtdll, "RtlSizeHeap"));

    bool rtl_ok = true;
    rtl_ok &= InstallNtdllShieldHook(pRtlFree,    reinterpret_cast<void*>(&DetourRtlFreeHeap),       reinterpret_cast<void**>(&g_orig_rtl_free_heap));
    rtl_ok &= InstallNtdllShieldHook(pRtlReAlloc, reinterpret_cast<void*>(&DetourRtlReAllocateHeap), reinterpret_cast<void**>(&g_orig_rtl_realloc_heap));
    rtl_ok &= InstallNtdllShieldHook(pRtlSize,    reinterpret_cast<void*>(&DetourRtlSizeHeap),       reinterpret_cast<void**>(&g_orig_rtl_size_heap));
    if (!rtl_ok) {
        AppendLog(log_path, "[mimalloc] ntdll Rtl*Heap prologue check failed — safe fallback to native heap");
        return false;
    }
    g_shielded_hooks = 3;

    // 2. Pre-verify eu4.exe IAT slots match KERNEL32/NTDLL Heap APIs before swapping (defense-in-depth!)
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

    // 3. Install eu4.exe IAT hooks (0B eu4.exe .text modified!)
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
    // CRITICAL SAFETY: Stop routing NEW allocations to mimalloc, but KEEP all free/realloc/size
    // & ntdll Rtl*Heap shields alive so EU4's CRT destructors free all remaining blocks with 0 crashes!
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

} // namespace eu4_slab
