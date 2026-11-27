#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include "hook_util.h"
#include <cstring>
#include <vector>

namespace perf_hook {

namespace {

constexpr size_t kPoolSize = 64 * 1024;
constexpr size_t kMaxHooks = 128;

unsigned char* g_pool = nullptr;
size_t g_pool_used = 0;
bool g_pool_is_near = false;
HookRecord g_hooks[kMaxHooks] = {};
size_t g_hook_count = 0;

// Allocate executable relay/trampoline memory within ±1.8 GB of anchor_addr so 5-byte E9 rel32 reaches!
unsigned char* AllocNearExecutablePool(uintptr_t anchor_addr) {
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    const uintptr_t max_dist = 0x70000000ULL; // 1.75 GB safety margin (< 2 GB rel32 limit)

    uintptr_t min_addr = (anchor_addr > max_dist) ? (anchor_addr - max_dist) : gran;
    if (min_addr < reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress))
        min_addr = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    uintptr_t max_addr = anchor_addr + max_dist;
    if (max_addr > reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress))
        max_addr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);

    // First search upward from anchor_addr + 64MB, then downward from anchor_addr - 64MB
    for (int dir = 0; dir < 2; ++dir) {
        uintptr_t cur = (dir == 0) ? ((anchor_addr + 0x04000000ULL) & ~(gran - 1))
                                   : ((anchor_addr > 0x04000000ULL) ? ((anchor_addr - 0x04000000ULL) & ~(gran - 1)) : min_addr);
        for (int tries = 0; tries < 4096; ++tries) {
            if (cur < min_addr || cur > max_addr) break;
            MEMORY_BASIC_INFORMATION mbi{};
            if (!VirtualQuery(reinterpret_cast<void*>(cur), &mbi, sizeof(mbi))) break;
            if (mbi.State == MEM_FREE && mbi.RegionSize >= kPoolSize) {
                uintptr_t cand = (reinterpret_cast<uintptr_t>(mbi.BaseAddress) + gran - 1) & ~(gran - 1);
                if (cand >= min_addr && cand + kPoolSize <= max_addr) {
                    void* p = VirtualAlloc(reinterpret_cast<void*>(cand), kPoolSize,
                                           MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
                    if (p) {
                        memset(p, 0xCC, kPoolSize);
                        return reinterpret_cast<unsigned char*>(p);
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
    return nullptr;
}

void* AllocCode(size_t bytes) {
    if (!g_pool) {
        g_pool = reinterpret_cast<unsigned char*>(
            VirtualAlloc(nullptr, kPoolSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!g_pool) return nullptr;
        memset(g_pool, 0xCC, kPoolSize);
        g_pool_is_near = false;
    }
    size_t aligned = (g_pool_used + 15) & ~size_t(15);
    if (aligned + bytes > kPoolSize) return nullptr;
    void* p = g_pool + aligned;
    g_pool_used = aligned + bytes;
    return p;
}

bool FitsRel32(uintptr_t src_after_jmp, uintptr_t dst) {
    int64_t diff = static_cast<int64_t>(dst) - static_cast<int64_t>(src_after_jmp);
    return diff >= INT32_MIN && diff <= INT32_MAX;
}

void WriteRel32Jmp(unsigned char* dst, uintptr_t target) {
    int64_t diff = static_cast<int64_t>(target) - static_cast<int64_t>(reinterpret_cast<uintptr_t>(dst) + 5);
    dst[0] = 0xE9;
    *reinterpret_cast<int32_t*>(dst + 1) = static_cast<int32_t>(diff);
}

void WriteAbsJmp64(unsigned char* dst, uint64_t target) {
    dst[0] = 0xFF;
    dst[1] = 0x25;
    *reinterpret_cast<uint32_t*>(dst + 2) = 0;
    *reinterpret_cast<uint64_t*>(dst + 6) = target;
}

// ============================================================================
// Thread-Suspended Atomic Code Patching (Microsoft Detours / SafetyHook grade!)
// ============================================================================
struct SuspendedThreads {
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
                            // Verify thread RIP is not sitting inside [patch_start, patch_start + patch_len)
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

    ~SuspendedThreads() {
        for (HANDLE h : handles) {
            ResumeThread(h);
            CloseHandle(h);
        }
    }
};

} // namespace

bool InitNearPool(uintptr_t anchor_addr) {
    if (g_pool && g_pool_is_near) return true;
    unsigned char* p = AllocNearExecutablePool(anchor_addr);
    if (p) {
        g_pool = p;
        g_pool_used = 0;
        g_pool_is_near = true;
        return true;
    }
    return false;
}

void* AllocNearStub(size_t bytes) {
    return AllocCode(bytes);
}

bool InstallRawNear5Jump(const char* name,
                         uintptr_t target_addr,
                         const unsigned char* expected,
                         size_t len,
                         void* stub_target) {
    if (!target_addr || !expected || len < 5 || len > 24 || !stub_target) return false;
    if (g_hook_count >= kMaxHooks) return false;

    auto* target = reinterpret_cast<unsigned char*>(target_addr);
    if (memcmp(target, expected, len) != 0) return false;
    if (!FitsRel32(target_addr + 5, reinterpret_cast<uintptr_t>(stub_target))) return false;

    SuspendedThreads guard;
    guard.SuspendOthers(target_addr, len);

    DWORD old_prot = 0;
    if (!VirtualProtect(target, len, PAGE_EXECUTE_READWRITE, &old_prot)) return false;

    WriteRel32Jmp(target, reinterpret_cast<uintptr_t>(stub_target));
    for (size_t i = 5; i < len; ++i) target[i] = 0x90;

    DWORD tmp = 0;
    VirtualProtect(target, len, old_prot, &tmp);
    FlushInstructionCache(GetCurrentProcess(), target, len);

    HookRecord& rec = g_hooks[g_hook_count++];
    rec.name = name;
    rec.kind = HookKind::InlineNear5;
    rec.target_addr = target_addr;
    rec.trampoline = stub_target;
    rec.patch_len = len;
    memcpy(rec.orig_bytes, expected, len);
    rec.active = true;
    return true;
}

bool CheckPrologue(uintptr_t target_addr, const unsigned char* expected, size_t len) {
    if (!target_addr || !expected || len == 0) return false;
    return memcmp(reinterpret_cast<const void*>(target_addr), expected, len) == 0;
}

bool CheckVTableSlot(uintptr_t slot_addr, uintptr_t expected_fn) {
    if (!slot_addr || !expected_fn) return false;
    return *reinterpret_cast<const uintptr_t*>(slot_addr) == expected_fn;
}

bool InstallVTableHook(const char* name,
                       uintptr_t slot_addr,
                       uintptr_t expected_fn,
                       void* detour_fn,
                       void** out_orig) {
    if (!slot_addr || !detour_fn || !out_orig) return false;
    if (g_hook_count >= kMaxHooks) return false;

    auto* slot = reinterpret_cast<void* volatile*>(slot_addr);
    void* cur = *slot;
    if (expected_fn != 0 && reinterpret_cast<uintptr_t>(cur) != expected_fn) {
        return false;
    }

    // Expose original BEFORE swapping so concurrent readers immediately have valid orig ptr!
    *out_orig = cur;

    DWORD old_prot = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(slot_addr), sizeof(void*), PAGE_READWRITE, &old_prot)) {
        *out_orig = nullptr;
        return false;
    }

    // Single 8-byte hardware-atomic pointer swap! ZERO .text bytes touched!
    void* prev = InterlockedExchangePointer(slot, detour_fn);

    DWORD tmp = 0;
    VirtualProtect(reinterpret_cast<void*>(slot_addr), sizeof(void*), old_prot, &tmp);

    HookRecord& rec = g_hooks[g_hook_count++];
    rec.name = name;
    rec.kind = HookKind::VTableAtomic;
    rec.target_addr = slot_addr;
    rec.trampoline = prev;
    rec.patch_len = 0;
    rec.active = true;
    return true;
}

bool InstallVTableHookMulti(const char* name,
                            const uintptr_t* slot_addrs,
                            size_t slot_count,
                            uintptr_t expected_fn,
                            void* detour_fn,
                            void** out_orig) {
    if (!slot_addrs || slot_count == 0 || !detour_fn || !out_orig) return false;
    for (size_t i = 0; i < slot_count; ++i) {
        if (!CheckVTableSlot(slot_addrs[i], expected_fn)) return false;
    }
    for (size_t i = 0; i < slot_count; ++i) {
        void* tmp_orig = nullptr;
        if (!InstallVTableHook(name, slot_addrs[i], expected_fn, detour_fn, &tmp_orig)) {
            return false;
        }
        if (i == 0) *out_orig = tmp_orig;
    }
    return true;
}

bool InstallHookNear5(const char* name,
                      uintptr_t target_addr,
                      const unsigned char* expected_full,
                      size_t verify_len,
                      size_t near_len,
                      void* detour_fn,
                      void** out_orig) {
    if (!target_addr || !expected_full || !detour_fn || !out_orig) return false;
    if (near_len < 5 || near_len > 24 || verify_len < near_len || verify_len > 32) return false;
    if (g_hook_count >= kMaxHooks) return false;

    auto* target = reinterpret_cast<unsigned char*>(target_addr);
    if (memcmp(target, expected_full, verify_len) != 0) return false;

    // Ensure near pool is initialized if possible
    if (!g_pool) InitNearPool(target_addr);

    // Check if our near pool can be reached with a 5-byte E9 rel32!
    // Layout in near pool: [14B relay jmp to detour_fn] [near_len copied prologue + 14B jmp back to target+near_len]
    auto* relay = reinterpret_cast<unsigned char*>(AllocCode(16 + near_len + 16));
    if (!relay) return false;

    bool use_near5 = FitsRel32(target_addr + 5, reinterpret_cast<uintptr_t>(relay));
    size_t actual_patch_len = use_near5 ? near_len : verify_len;
    if (!use_near5 && actual_patch_len < 14) return false;

    auto* tramp = relay + 16;
    WriteAbsJmp64(relay, reinterpret_cast<uint64_t>(detour_fn));
    memcpy(tramp, target, actual_patch_len);
    WriteAbsJmp64(tramp + actual_patch_len, static_cast<uint64_t>(target_addr + actual_patch_len));
    FlushInstructionCache(GetCurrentProcess(), relay, 16 + actual_patch_len + 14);

    *out_orig = tramp;

    SuspendedThreads guard;
    guard.SuspendOthers(target_addr, actual_patch_len);

    DWORD old_prot = 0;
    if (!VirtualProtect(target, actual_patch_len, PAGE_EXECUTE_READWRITE, &old_prot)) {
        *out_orig = nullptr;
        return false;
    }

    if (use_near5) {
        WriteRel32Jmp(target, reinterpret_cast<uintptr_t>(relay));
        for (size_t i = 5; i < actual_patch_len; ++i) target[i] = 0x90;
    } else {
        WriteAbsJmp64(target, reinterpret_cast<uint64_t>(detour_fn));
        for (size_t i = 14; i < actual_patch_len; ++i) target[i] = 0x90;
    }

    DWORD tmp = 0;
    VirtualProtect(target, actual_patch_len, old_prot, &tmp);
    FlushInstructionCache(GetCurrentProcess(), target, actual_patch_len);

    HookRecord& rec = g_hooks[g_hook_count++];
    rec.name = name;
    rec.kind = use_near5 ? HookKind::InlineNear5 : HookKind::InlineAbs14;
    rec.target_addr = target_addr;
    rec.trampoline = tramp;
    rec.patch_len = actual_patch_len;
    memcpy(rec.orig_bytes, expected_full, actual_patch_len);
    rec.active = true;
    return true;
}

bool InstallHook(const char* name,
                 uintptr_t target_addr,
                 const unsigned char* expected,
                 size_t patch_len,
                 void* detour_fn,
                 void** out_orig) {
    if (patch_len >= 14) {
        return InstallHookNear5(name, target_addr, expected, patch_len, patch_len, detour_fn, out_orig);
    }
    return InstallHookNear5(name, target_addr, expected, patch_len, patch_len, detour_fn, out_orig);
}

void UninstallAllHooks() {
    for (size_t i = g_hook_count; i > 0; --i) {
        HookRecord& rec = g_hooks[i - 1];
        if (!rec.active) continue;
        if (rec.kind == HookKind::VTableAtomic) {
            DWORD old_prot = 0;
            if (VirtualProtect(reinterpret_cast<void*>(rec.target_addr), sizeof(void*), PAGE_READWRITE, &old_prot)) {
                InterlockedExchangePointer(reinterpret_cast<void* volatile*>(rec.target_addr), rec.trampoline);
                DWORD tmp = 0;
                VirtualProtect(reinterpret_cast<void*>(rec.target_addr), sizeof(void*), old_prot, &tmp);
            }
        } else {
            auto* target = reinterpret_cast<unsigned char*>(rec.target_addr);
            SuspendedThreads guard;
            guard.SuspendOthers(rec.target_addr, rec.patch_len);
            DWORD old_prot = 0;
            if (VirtualProtect(target, rec.patch_len, PAGE_EXECUTE_READWRITE, &old_prot)) {
                memcpy(target, rec.orig_bytes, rec.patch_len);
                DWORD tmp = 0;
                VirtualProtect(target, rec.patch_len, old_prot, &tmp);
                FlushInstructionCache(GetCurrentProcess(), target, rec.patch_len);
            }
        }
        rec.active = false;
    }
}

HookStats GetHookStats() {
    HookStats st{};
    for (size_t i = 0; i < g_hook_count; ++i) {
        if (!g_hooks[i].active) continue;
        if (g_hooks[i].kind == HookKind::VTableAtomic) {
            st.vtable_hooks++;
        } else if (g_hooks[i].kind == HookKind::InlineNear5) {
            st.inline_near5_hooks++;
            st.total_text_bytes_patched += g_hooks[i].patch_len;
        } else {
            st.inline_abs14_hooks++;
            st.total_text_bytes_patched += g_hooks[i].patch_len;
        }
    }
    return st;
}

} // namespace perf_hook
