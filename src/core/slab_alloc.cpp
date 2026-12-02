#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include "slab_alloc.h"
#include "async_log.h"
#include "compat_shield.h"
#include "cpu_features.h"
#include "eu4_rvas.h"
#include "eu4_version.h"
#include "mimalloc.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <vector>

namespace eu4_slab {

namespace {

constexpr size_t kMaxMimallocBytes = 16ULL * 1024 * 1024;
constexpr uint32_t kStatFlushMask  = 63u;

uintptr_t g_eu4_base = 0;
alignas(128) std::atomic<HANDLE> g_crt_heap{nullptr};
alignas(128) std::atomic<bool>   g_accept_new{false};
bool g_initialized = false;

alignas(128) std::atomic<uint64_t> g_passthrough_allocs{0};
alignas(128) std::atomic<uint64_t> g_cross_dll_frees{0};
uint64_t g_shielded_hooks = 0;

thread_local uint32_t t_passthrough_batch = 0;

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
bool     g_ntdll_tramp_near = false;

__forceinline HANDLE GetEu4CrtHeap() {
    HANDLE h = g_crt_heap.load(std::memory_order_relaxed);
    if (h) return h;
    if (!g_eu4_base) return nullptr;
    HANDLE cur = *reinterpret_cast<HANDLE const*>(g_eu4_base + eu4::RVA_g_CrtHeap);
    if (cur) g_crt_heap.store(cur, std::memory_order_release);
    return cur;
}

__forceinline size_t AlignReq16(size_t bytes) {
    return (bytes <= 16) ? 16 : ((bytes + 15ULL) & ~15ULL);
}

BOOLEAN NTAPI DetourRtlFreeHeap(PVOID hHeap, ULONG flags, PVOID BaseAddress) {
    if (BaseAddress && mi_is_in_heap_region(BaseAddress)) {
        // Avoid thread_local access inside ntdll!RtlFreeHeap (unsafe during early thread startup/teardown).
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
    if ((++t_passthrough_batch & kStatFlushMask) == 0u) {
        g_passthrough_allocs.fetch_add(64, std::memory_order_relaxed);
        t_passthrough_batch = 0;
    }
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

size_t DecodeSafeX64InsnLen(const uint8_t* p) {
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

    if ((op & 0xF0) == 0x50) return i; // push / pop r64
    if (op == 0x90) return i;          // nop

    if (op >= 0xB8 && op <= 0xBF) {
        return i + ((rex & 0x08) ? 8 : 4);
    }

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

    if (op == 0xC7) {
        uint8_t modrm = p[i++];
        if ((modrm & 0xC0) == 0xC0) return i + 4;
        return 0;
    }

    if (op == 0x88 || op == 0x89 || op == 0x8A || op == 0x8B ||
        op == 0x30 || op == 0x31 || op == 0x32 || op == 0x33 ||
        op == 0x84 || op == 0x85 || op == 0x8D || op == 0x63) {
        uint8_t modrm = p[i++];
        uint8_t mod = modrm >> 6;
        uint8_t rm  = modrm & 7;
        if (mod == 3) return i;
        if (mod == 0 && rm == 5) return 0; // RIP-relative
        if (rm == 4) {
            uint8_t sib = p[i++];
            uint8_t base = sib & 7;
            if (mod == 0 && base == 5) return i + 4;
        }
        if (mod == 0) return i;
        if (mod == 1) return i + 1;
        if (mod == 2) return i + 4;
    }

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

bool FitsRel32(uintptr_t src_after_jmp, uintptr_t dst) {
    int64_t diff = static_cast<int64_t>(dst) - static_cast<int64_t>(src_after_jmp);
    return diff >= INT32_MIN && diff <= INT32_MAX;
}

void WriteRel32Jmp(uint8_t* dst, uintptr_t target) {
    int64_t diff = static_cast<int64_t>(target) - static_cast<int64_t>(reinterpret_cast<uintptr_t>(dst) + 5);
    dst[0] = 0xE9;
    *reinterpret_cast<int32_t*>(dst + 1) = static_cast<int32_t>(diff);
}

void WriteAbsJmp64(uint8_t* dst, uint64_t target) {
    dst[0] = 0xFF;
    dst[1] = 0x25;
    *reinterpret_cast<uint32_t*>(dst + 2) = 0;
    *reinterpret_cast<uint64_t*>(dst + 6) = target;
}

uint8_t* AllocNearNtdllTrampPage(uintptr_t anchor_addr, bool& out_is_near) {
    out_is_near = false;
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    const uintptr_t max_dist = 0x6C000000ULL; // ±1.75 GB safe rel32 margin

    uintptr_t min_addr = (anchor_addr > max_dist) ? (anchor_addr - max_dist) : gran;
    if (min_addr < reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress))
        min_addr = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    uintptr_t max_addr = anchor_addr + max_dist;
    if (max_addr > reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress))
        max_addr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);

    min_addr = (min_addr + gran - 1) & ~(gran - 1);
    max_addr = (max_addr & ~(gran - 1)) - 1;

    using FnVirtualAlloc2 = PVOID(WINAPI*)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
    HMODULE kb = GetModuleHandleW(L"kernelbase.dll");
    auto fn = kb ? reinterpret_cast<FnVirtualAlloc2>(GetProcAddress(kb, "VirtualAlloc2")) : nullptr;

    if (fn && min_addr + 4096 <= max_addr) {
        MEM_ADDRESS_REQUIREMENTS req{};
        req.LowestStartingAddress = reinterpret_cast<PVOID>(min_addr);
        req.HighestEndingAddress  = reinterpret_cast<PVOID>(max_addr);
        MEM_EXTENDED_PARAMETER param{};
        param.Type    = MemExtendedParameterAddressRequirements;
        param.Pointer = &req;

        // Allocate strictly PAGE_READWRITE (W^X: flipped to PAGE_EXECUTE_READ before patching ntdll!)
        void* p = fn(GetCurrentProcess(), nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE, &param, 1);
        if (p) {
            memset(p, 0xCC, 4096);
            out_is_near = true;
            return reinterpret_cast<uint8_t*>(p);
        }
    }

    // Fallback: VirtualQuery scan near ntdll
    for (int dir = 0; dir < 2; ++dir) {
        uintptr_t cur = (dir == 0) ? ((anchor_addr + 0x02000000ULL) & ~(gran - 1))
                                   : ((anchor_addr > 0x02000000ULL) ? ((anchor_addr - 0x02000000ULL) & ~(gran - 1)) : min_addr);
        for (int tries = 0; tries < 2048; ++tries) {
            if (cur < min_addr || cur > max_addr) break;
            MEMORY_BASIC_INFORMATION mbi{};
            if (!VirtualQuery(reinterpret_cast<void*>(cur), &mbi, sizeof(mbi))) break;
            if (mbi.State == MEM_FREE && mbi.RegionSize >= 4096) {
                uintptr_t cand = (reinterpret_cast<uintptr_t>(mbi.BaseAddress) + gran - 1) & ~(gran - 1);
                if (cand >= min_addr && cand + 4096 <= max_addr) {
                    void* p = VirtualAlloc(reinterpret_cast<void*>(cand), 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
                    if (p) {
                        memset(p, 0xCC, 4096);
                        out_is_near = true;
                        return reinterpret_cast<uint8_t*>(p);
                    }
                }
            }
            if (dir == 0) {
                uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
                if (next <= cur) break;
                cur = (next + gran - 1) & ~(gran - 1);
            } else {
                uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
                if (base <= min_addr + gran) break;
                cur = (base - gran) & ~(gran - 1);
            }
        }
    }

    void* p = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (p) memset(p, 0xCC, 4096);
    return reinterpret_cast<uint8_t*>(p);
}

struct NtdllHookBackup {
    uint8_t* src = nullptr;
    size_t   len = 0;
    uint8_t  orig[32]{};
    uint8_t* relay = nullptr;
    bool     use_near5 = false;
};

struct SlabSuspendGuard {
    static constexpr size_t kMaxSuspended = 256;
    HANDLE handles[kMaxSuspended]{};
    size_t count = 0;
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
                    if (count >= kMaxSuspended) break;
                    HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, te.th32ThreadID);
                    if (h) {
                        if (SuspendThread(h) != static_cast<DWORD>(-1)) {
                            if (patch_start != 0 && patch_len > 0) {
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
                            }
                            if (h) handles[count++] = h;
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
        for (size_t i = 0; i < count; ++i) {
            if (handles[i]) {
                ResumeThread(handles[i]);
                CloseHandle(handles[i]);
            }
        }
    }
};

void WriteNtdllPatchedBytes(uint8_t* target, const uint8_t* patch, size_t len) {
    uintptr_t addr = reinterpret_cast<uintptr_t>(target);
    if (len <= 8 && ((addr & 0x3Fu) + 8u) <= 64u) {
        uint64_t val = *reinterpret_cast<const uint64_t*>(target);
        memcpy(&val, patch, len);
        InterlockedExchange64(reinterpret_cast<volatile LONG64*>(target), static_cast<LONG64>(val));
    } else {
        memcpy(target, patch, len);
    }
}

void RollbackNtdllHook(const NtdllHookBackup& b) {
    if (!b.src || b.len == 0) return;
    SlabSuspendGuard guard;
    guard.SuspendOthers(reinterpret_cast<uintptr_t>(b.src), b.len);
    DWORD old_prot = 0;
    if (VirtualProtect(b.src, b.len, PAGE_EXECUTE_READWRITE, &old_prot)) {
        WriteNtdllPatchedBytes(b.src, b.orig, b.len);
        FlushInstructionCache(GetCurrentProcess(), b.src, b.len);
        DWORD tmp = 0;
        VirtualProtect(b.src, b.len, old_prot, &tmp);
    }
}

bool PrepareNtdllShieldHook(void* target_fn, void* detour_fn, void** out_orig, NtdllHookBackup& out_bak) {
    if (!target_fn || !detour_fn || !out_orig || !g_ntdll_tramp_page) return false;
    auto* src = reinterpret_cast<uint8_t*>(target_fn);

    size_t off = (g_ntdll_tramp_used + 15) & ~size_t(15);
    if (off + 80 > 4096) return false;
    uint8_t* relay = g_ntdll_tramp_page + off;

    bool can_near5 = g_ntdll_tramp_near && FitsRel32(reinterpret_cast<uintptr_t>(src) + 5, reinterpret_cast<uintptr_t>(relay));
    size_t min_bytes = can_near5 ? 5 : 14;
    size_t plen = ComputeSafePrologueLen(src, min_bytes);
    if (plen < min_bytes || plen > sizeof(out_bak.orig)) return false;

    uint8_t* tramp = nullptr;
    if (can_near5) {
        WriteAbsJmp64(relay, reinterpret_cast<uint64_t>(detour_fn));
        tramp = relay + 16;
        memcpy(tramp, src, plen);
        WriteAbsJmp64(tramp + plen, reinterpret_cast<uint64_t>(src + plen));
        g_ntdll_tramp_used = off + 16 + plen + 14;
    } else {
        tramp = relay;
        memcpy(tramp, src, plen);
        WriteAbsJmp64(tramp + plen, reinterpret_cast<uint64_t>(src + plen));
        g_ntdll_tramp_used = off + plen + 14;
    }

    *out_orig = tramp;
    out_bak.src       = src;
    out_bak.len       = plen;
    out_bak.relay     = relay;
    out_bak.use_near5 = can_near5;
    memcpy(out_bak.orig, src, plen);
    return true;
}

bool CommitNtdllShieldHook(const NtdllHookBackup& b, void* detour_fn) {
    if (!b.src || b.len == 0) return false;
    SlabSuspendGuard guard;
    guard.SuspendOthers(reinterpret_cast<uintptr_t>(b.src), b.len);

    DWORD old_prot = 0;
    if (!VirtualProtect(b.src, b.len, PAGE_EXECUTE_READWRITE, &old_prot)) {
        return false;
    }
    uint8_t patch[32]{};
    if (b.use_near5) {
        int64_t diff = static_cast<int64_t>(reinterpret_cast<uintptr_t>(b.relay)) -
                       static_cast<int64_t>(reinterpret_cast<uintptr_t>(b.src) + 5);
        patch[0] = 0xE9;
        *reinterpret_cast<int32_t*>(patch + 1) = static_cast<int32_t>(diff);
        for (size_t i = 5; i < b.len; ++i) patch[i] = 0x90;
    } else {
        WriteAbsJmp64(patch, reinterpret_cast<uint64_t>(detour_fn));
        for (size_t i = 14; i < b.len; ++i) patch[i] = 0x90;
    }
    WriteNtdllPatchedBytes(b.src, patch, b.len);
    FlushInstructionCache(GetCurrentProcess(), b.src, b.len);
    DWORD tmp = 0;
    VirtualProtect(b.src, b.len, old_prot, &tmp);
    return true;
}

static bool SafeReadVoidPtr(uintptr_t addr, void*& out) {
    if (!addr) return false;
    __try {
        out = *reinterpret_cast<void* const*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool VerifyIatPointsToKernelOrNtdll(uintptr_t slot_addr, HMODULE hK32, HMODULE hNt,
                                    const char* k32_name, const char* nt_name) {
    void* cur = nullptr;
    if (!SafeReadVoidPtr(slot_addr, cur) || !cur) return false;
    void* exp1 = hK32 ? reinterpret_cast<void*>(GetProcAddress(hK32, k32_name)) : nullptr;
    void* exp2 = hNt  ? reinterpret_cast<void*>(GetProcAddress(hNt,  nt_name))  : nullptr;
    return (cur == exp1 || cur == exp2);
}

bool SwapIatSlot(uintptr_t slot_addr, void* new_fn, void** out_orig) {
    auto* slot = reinterpret_cast<PVOID volatile*>(slot_addr);
    void* cur = *slot;
    if (!cur) return false;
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
    eu4_log::AppendLinePath(path, line);
}

void ConfigureMimalloc() {
    mi_process_init();

    // Old-PC / <= 8GB RAM conservation: avoid eager committing large segments and purge promptly.
    const bool low_ram = eu4_cpu::IsLowRamMachine();
    mi_option_set(mi_option_eager_commit, low_ram ? 0 : 1);
    mi_option_set(mi_option_purge_delay, low_ram ? 10 : 2000);
    mi_option_set(mi_option_show_errors, 0);
    mi_option_set(mi_option_show_stats, 0);
    mi_option_set(mi_option_verbose, 0);
    mi_option_set(mi_option_destroy_on_exit, 0);
}

} // namespace

bool InitSlabAllocator(uintptr_t eu4_base, const char* log_path) {
    if (g_initialized) return true;
    g_eu4_base = eu4_base;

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
        VerifyIatPointsToKernelOrNtdll(eu4_base + eu4::RVA_Iat_HeapAlloc,   hK32, hNtdll, "HeapAlloc",   "RtlAllocateHeap") &&
        VerifyIatPointsToKernelOrNtdll(eu4_base + eu4::RVA_Iat_HeapFree,    hK32, hNtdll, "HeapFree",    "RtlFreeHeap") &&
        VerifyIatPointsToKernelOrNtdll(eu4_base + eu4::RVA_Iat_HeapReAlloc, hK32, hNtdll, "HeapReAlloc", "RtlReAllocateHeap") &&
        VerifyIatPointsToKernelOrNtdll(eu4_base + eu4::RVA_Iat_HeapSize,    hK32, hNtdll, "HeapSize",    "RtlSizeHeap");
    if (!iat_match) {
        eu4_compat::g_foreign_heap_hooked.store(true, std::memory_order_release);
        AppendLog(log_path, "[mimalloc] eu4.exe IAT slot signature mismatch (possible foreign heap hook) — safe fallback to native heap");
        return false;
    }

    GetEu4CrtHeap();
    ConfigureMimalloc();

    if (!g_ntdll_tramp_page) {
        g_ntdll_tramp_page = AllocNearNtdllTrampPage(reinterpret_cast<uintptr_t>(pRtlFree), g_ntdll_tramp_near);
        if (!g_ntdll_tramp_page) {
            AppendLog(log_path, "[mimalloc] trampoline page allocation failed — fallback to native heap");
            return false;
        }
        g_ntdll_tramp_used = 0;
        eu4_compat::RegisterSelfCodeRange(reinterpret_cast<uintptr_t>(g_ntdll_tramp_page), 4096);
    }

    NtdllHookBackup bak[3]{};
    bool prep_ok = true;
    prep_ok &= PrepareNtdllShieldHook(pRtlFree,    reinterpret_cast<void*>(&DetourRtlFreeHeap),       reinterpret_cast<void**>(&g_orig_rtl_free_heap),    bak[0]);
    prep_ok &= PrepareNtdllShieldHook(pRtlReAlloc, reinterpret_cast<void*>(&DetourRtlReAllocateHeap), reinterpret_cast<void**>(&g_orig_rtl_realloc_heap), bak[1]);
    prep_ok &= PrepareNtdllShieldHook(pRtlSize,    reinterpret_cast<void*>(&DetourRtlSizeHeap),       reinterpret_cast<void**>(&g_orig_rtl_size_heap),    bak[2]);
    if (!prep_ok) {
        AppendLog(log_path, "[mimalloc] ntdll Rtl*Heap prologue check failed — safe fallback to native heap");
        return false;
    }

    // W^X seal: flip trampoline page to PAGE_EXECUTE_READ BEFORE patching ntdll!
    DWORD old_tramp_prot = 0;
    if (!VirtualProtect(g_ntdll_tramp_page, 4096, PAGE_EXECUTE_READ, &old_tramp_prot)) {
        AppendLog(log_path, "[mimalloc] W^X seal on ntdll trampoline failed — fallback to native heap");
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), g_ntdll_tramp_page, 4096);
    MemoryBarrier();

    // Pin DLL in memory permanently once ntdll Rtl*Heap shields are installed so FreeLibrary can never unmap them.
    HMODULE hPin = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                       reinterpret_cast<LPCSTR>(&DetourRtlFreeHeap), &hPin);

    void* detours[3] = {
        reinterpret_cast<void*>(&DetourRtlFreeHeap),
        reinterpret_cast<void*>(&DetourRtlReAllocateHeap),
        reinterpret_cast<void*>(&DetourRtlSizeHeap)
    };
    int committed = 0;
    for (int i = 0; i < 3; ++i) {
        if (!CommitNtdllShieldHook(bak[i], detours[i])) {
            for (int r = committed - 1; r >= 0; --r) RollbackNtdllHook(bak[r]);
            AppendLog(log_path, "[mimalloc] ntdll Rtl*Heap commit failed — rolled back cleanly");
            return false;
        }
        ++committed;
    }
    g_shielded_hooks = 3;

    bool ok0 = SwapIatSlot(eu4_base + eu4::RVA_Iat_HeapFree,    reinterpret_cast<void*>(&DetourHeapFree),    reinterpret_cast<void**>(&g_orig_heap_free));
    bool ok1 = ok0 && SwapIatSlot(eu4_base + eu4::RVA_Iat_HeapSize,    reinterpret_cast<void*>(&DetourHeapSize),    reinterpret_cast<void**>(&g_orig_heap_size));
    bool ok2 = ok1 && SwapIatSlot(eu4_base + eu4::RVA_Iat_HeapReAlloc, reinterpret_cast<void*>(&DetourHeapReAlloc), reinterpret_cast<void**>(&g_orig_heap_realloc));
    bool ok3 = ok2 && SwapIatSlot(eu4_base + eu4::RVA_Iat_HeapAlloc,   reinterpret_cast<void*>(&DetourHeapAlloc),   reinterpret_cast<void**>(&g_orig_heap_alloc));

    if (!ok3) {
        if (ok2 && g_orig_heap_realloc) SwapIatSlot(eu4_base + eu4::RVA_Iat_HeapReAlloc, reinterpret_cast<void*>(g_orig_heap_realloc), nullptr);
        if (ok1 && g_orig_heap_size)    SwapIatSlot(eu4_base + eu4::RVA_Iat_HeapSize,    reinterpret_cast<void*>(g_orig_heap_size),    nullptr);
        if (ok0 && g_orig_heap_free)    SwapIatSlot(eu4_base + eu4::RVA_Iat_HeapFree,    reinterpret_cast<void*>(g_orig_heap_free),    nullptr);
        for (int r = 2; r >= 0; --r) RollbackNtdllHook(bak[r]);
        g_shielded_hooks = 0;
        AppendLog(log_path, "[mimalloc] eu4.exe IAT hook failed — rolled back cleanly to native heap");
        return false;
    }

    g_accept_new.store(true, std::memory_order_release);
    g_initialized = true;
    char msg[240];
    sprintf_s(msg, "  [IAT+RtlShield " EU4_PERF_VERSION_TAG "] Microsoft mimalloc v2.1.9 (eager_commit=%d, purge=%dms, W^X RX tramp, %s ntdll shield) : OK",
              eu4_cpu::IsLowRamMachine() ? 0 : 1,
              eu4_cpu::IsLowRamMachine() ? 10 : 2000,
              g_ntdll_tramp_near ? "5B-near" : "14B-abs");
    AppendLog(log_path, msg);
    return true;
}

void ShutdownSlabAllocator() {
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
    void* p0 = reinterpret_cast<void*>(GetProcAddress(hNtdll, names[0]));
    if (!p0) return false;

    // Verify 5-byte near-jump allocation near ntdll + W^X transition works cleanly
    bool is_near = false;
    uint8_t* test_page = AllocNearNtdllTrampPage(reinterpret_cast<uintptr_t>(p0), is_near);
    if (!test_page) {
        printf("[FAIL] AllocNearNtdllTrampPage failed\n");
        return false;
    }
    DWORD old_p = 0;
    bool wx_ok = VirtualProtect(test_page, 4096, PAGE_EXECUTE_READ, &old_p) != FALSE;
    VirtualFree(test_page, 0, MEM_RELEASE);
    if (!wx_ok) {
        printf("[FAIL] W^X PAGE_EXECUTE_READ transition failed\n");
        return false;
    }

    size_t min_bytes = is_near ? 5 : 14;
    for (int i = 0; i < 3; ++i) {
        auto* p = reinterpret_cast<const uint8_t*>(GetProcAddress(hNtdll, names[i]));
        if (!p) return false;
        size_t len = ComputeSafePrologueLen(p, min_bytes);
        if (len < min_bytes) {
            printf("[FAIL] ntdll!%s safe prologue decode failed (len=%zu, need=%zu)\n", names[i], len, min_bytes);
            return false;
        }
    }
    return true;
}

} // namespace eu4_slab
