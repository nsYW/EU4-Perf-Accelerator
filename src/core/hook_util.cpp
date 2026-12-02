#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include "hook_util.h"
#include "compat_shield.h"
#include <cstring>
#include <vector>

namespace perf_hook {

namespace {

constexpr size_t kPoolSize = 64 * 1024;
constexpr size_t kMaxHooks = 256;

unsigned char* g_pool = nullptr;
size_t g_pool_used = 0;
bool g_pool_is_near = false;
bool g_pool_is_rx = false;
HookRecord g_hooks[kMaxHooks] = {};
size_t g_hook_count = 0;

struct SuspendedThreads {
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

    bool EnsureRipNotInRange(uintptr_t patch_start, size_t patch_len) {
        if (patch_start == 0 || patch_len == 0) return true;
        for (size_t i = 0; i < count; ++i) {
            HANDLE h = handles[i];
            if (!h) continue;
            bool clear = false;
            for (int retry = 0; retry < 16; ++retry) {
                CONTEXT ctx{};
                ctx.ContextFlags = CONTEXT_CONTROL;
                if (!GetThreadContext(h, &ctx)) {
                    clear = true;
                    break;
                }
                if (ctx.Rip >= patch_start && ctx.Rip < patch_start + patch_len) {
                    ResumeThread(h);
                    Sleep(0);
                    if (SuspendThread(h) == static_cast<DWORD>(-1)) {
                        CloseHandle(h);
                        handles[i] = nullptr;
                        clear = true;
                        break;
                    }
                } else {
                    clear = true;
                    break;
                }
            }
            if (!clear) return false;
        }
        return true;
    }

    void ResumeAll() {
        for (size_t i = 0; i < count; ++i) {
            HANDLE h = handles[i];
            if (h) {
                ResumeThread(h);
                CloseHandle(h);
                handles[i] = nullptr;
            }
        }
        count = 0;
    }

    ~SuspendedThreads() {
        ResumeAll();
    }
};

bool             g_in_batch = false;
SuspendedThreads g_batch_guard;

unsigned char* TryVirtualAlloc2Near(uintptr_t min_addr, uintptr_t max_addr, size_t size) {
    using FnVirtualAlloc2 = PVOID(WINAPI*)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
    HMODULE kb = GetModuleHandleW(L"kernelbase.dll");
    if (!kb) return nullptr;
    auto fn = reinterpret_cast<FnVirtualAlloc2>(GetProcAddress(kb, "VirtualAlloc2"));
    if (!fn) return nullptr;

    MEM_ADDRESS_REQUIREMENTS req{};
    req.LowestStartingAddress = reinterpret_cast<PVOID>(min_addr);
    req.HighestEndingAddress  = reinterpret_cast<PVOID>(max_addr);
    req.Alignment             = 0;

    MEM_EXTENDED_PARAMETER param{};
    param.Type    = MemExtendedParameterAddressRequirements;
    param.Pointer = &req;

    // Allocate strictly PAGE_READWRITE (W^X: never allocate permanent RWX!)
    void* p = fn(GetCurrentProcess(), nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE, &param, 1);
    return reinterpret_cast<unsigned char*>(p);
}

unsigned char* AllocNearRwPool(uintptr_t anchor_addr) {
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    const uintptr_t max_dist = 0x70000000ULL;

    uintptr_t min_addr = (anchor_addr > max_dist) ? (anchor_addr - max_dist) : gran;
    if (min_addr < reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress))
        min_addr = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    uintptr_t max_addr = anchor_addr + max_dist;
    if (max_addr > reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress))
        max_addr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);

    // Align bounds cleanly to allocation granularity for VirtualAlloc2
    min_addr = (min_addr + gran - 1) & ~(gran - 1);
    max_addr = (max_addr & ~(gran - 1)) - 1;

    if (min_addr + kPoolSize <= max_addr) {
        if (unsigned char* p2 = TryVirtualAlloc2Near(min_addr, max_addr, kPoolSize)) {
            memset(p2, 0xCC, kPoolSize);
            return p2;
        }
    }

    // Fallback for older OS builds: VirtualQuery probe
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
                                           MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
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

bool EnsurePoolWritable(bool threads_suspended) {
    if (!g_pool) return false;
    if (!g_pool_is_rx) return true;
    // Never strip EXECUTE from g_pool if live hooks already exist and other threads are running!
    DWORD prot = (threads_suspended || g_hook_count == 0) ? PAGE_READWRITE : PAGE_EXECUTE_READWRITE;
    DWORD old_prot = 0;
    if (!VirtualProtect(g_pool, kPoolSize, prot, &old_prot)) return false;
    g_pool_is_rx = false;
    return true;
}

void* AllocCode(size_t bytes, bool threads_suspended) {
    if (!g_pool) {
        g_pool = reinterpret_cast<unsigned char*>(
            VirtualAlloc(nullptr, kPoolSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!g_pool) return nullptr;
        memset(g_pool, 0xCC, kPoolSize);
        g_pool_is_near = false;
        g_pool_is_rx   = false;
        eu4_compat::RegisterSelfCodeRange(reinterpret_cast<uintptr_t>(g_pool), kPoolSize);
    }
    if (!EnsurePoolWritable(threads_suspended)) return nullptr;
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

void WriteRel32Jmp(unsigned char* dst_buf, uintptr_t src_addr, uintptr_t target) {
    int64_t diff = static_cast<int64_t>(target) - static_cast<int64_t>(src_addr + 5);
    dst_buf[0] = 0xE9;
    *reinterpret_cast<int32_t*>(dst_buf + 1) = static_cast<int32_t>(diff);
}

void WriteAbsJmp64(unsigned char* dst, uint64_t target) {
    dst[0] = 0xFF;
    dst[1] = 0x25;
    *reinterpret_cast<uint32_t*>(dst + 2) = 0;
    *reinterpret_cast<uint64_t*>(dst + 6) = target;
}

// Writes up to `len` patched bytes into `target`. Uses atomic 64-bit exchange if <=8B within one cacheline.
void WritePatchedBytes(unsigned char* target, const unsigned char* patch, size_t len) {
    uintptr_t addr = reinterpret_cast<uintptr_t>(target);
    if (len <= 8 && ((addr & 0x3Fu) + 8u) <= 64u) {
        uint64_t val = *reinterpret_cast<const uint64_t*>(target);
        memcpy(&val, patch, len);
        InterlockedExchange64(reinterpret_cast<volatile LONG64*>(target), static_cast<LONG64>(val));
    } else {
        memcpy(target, patch, len);
    }
}

} // namespace

bool InitNearPool(uintptr_t anchor_addr) {
    if (g_pool && g_pool_is_near) return true;
    unsigned char* p = AllocNearRwPool(anchor_addr);
    if (p) {
        g_pool = p;
        g_pool_used = 0;
        g_pool_is_near = true;
        g_pool_is_rx   = false;
        eu4_compat::RegisterSelfCodeRange(reinterpret_cast<uintptr_t>(g_pool), kPoolSize);
        return true;
    }
    return false;
}

void* AllocNearStub(size_t bytes) {
    return AllocCode(bytes, g_in_batch);
}

bool SealNearPool() {
    if (!g_pool) return true;
    if (g_pool_is_rx) return true;
    DWORD old_prot = 0;
    if (!VirtualProtect(g_pool, kPoolSize, PAGE_EXECUTE_READ, &old_prot)) return false;
    FlushInstructionCache(GetCurrentProcess(), g_pool, g_pool_used ? g_pool_used : kPoolSize);
    g_pool_is_rx = true;
    return true;
}

void BeginHookBatch() {
    if (g_in_batch) return;
    g_batch_guard.SuspendOthers(0, 0);
    g_in_batch = true;
}

void EndHookBatch() {
    if (!g_in_batch) return;
    SealNearPool();
    g_batch_guard.ResumeAll();
    g_in_batch = false;
}

static bool SafeReadMem(uintptr_t addr, void* out, size_t len) {
    if (!addr || !out || len == 0) return false;
    __try {
        memcpy(out, reinterpret_cast<const void*>(addr), len);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool InstallRawNear5Jump(const char* name,
                         uintptr_t target_addr,
                         const unsigned char* expected,
                         size_t len,
                         void* stub_target) {
    if (!target_addr || !expected || len < 5 || len > 24 || !stub_target) return false;
    if (g_hook_count >= kMaxHooks) return false;

    unsigned char cur_bytes[32]{};
    if (!SafeReadMem(target_addr, cur_bytes, len) || memcmp(cur_bytes, expected, len) != 0) return false;
    auto* target = reinterpret_cast<unsigned char*>(target_addr);
    if (!FitsRel32(target_addr + 5, reinterpret_cast<uintptr_t>(stub_target))) return false;

    if (!SealNearPool()) return false;

    SuspendedThreads local_guard;
    if (g_in_batch) {
        if (!g_batch_guard.EnsureRipNotInRange(target_addr, len)) return false;
    } else {
        local_guard.SuspendOthers(target_addr, len);
        if (!local_guard.EnsureRipNotInRange(target_addr, len)) return false;
    }

    DWORD old_prot = 0;
    if (!VirtualProtect(target, len, PAGE_EXECUTE_READWRITE, &old_prot)) return false;

    unsigned char patch[32]{};
    WriteRel32Jmp(patch, target_addr, reinterpret_cast<uintptr_t>(stub_target));
    for (size_t i = 5; i < len; ++i) patch[i] = 0x90;
    WritePatchedBytes(target, patch, len);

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
    if (!target_addr || !expected || len == 0 || len > 64) return false;
    unsigned char buf[64]{};
    return SafeReadMem(target_addr, buf, len) && memcmp(buf, expected, len) == 0;
}

bool CheckVTableSlot(uintptr_t slot_addr, uintptr_t expected_fn) {
    if (!slot_addr || !expected_fn) return false;
    uintptr_t cur = 0;
    return SafeReadMem(slot_addr, &cur, sizeof(cur)) && cur == expected_fn;
}

bool InstallVTableHook(const char* name,
                       uintptr_t slot_addr,
                       uintptr_t expected_fn,
                       void* detour_fn,
                       void** out_orig) {
    if (!slot_addr || !detour_fn || !out_orig) return false;
    if (g_hook_count >= kMaxHooks) return false;

    void* cur = nullptr;
    if (!SafeReadMem(slot_addr, &cur, sizeof(cur))) return false;
    auto* slot = reinterpret_cast<void* volatile*>(slot_addr);
    if (expected_fn != 0 && reinterpret_cast<uintptr_t>(cur) != expected_fn) {
        return false;
    }

    // Publish original pointer with release barrier before atomic swap so concurrent readers never observe null.
    *out_orig = cur;
    MemoryBarrier();

    DWORD old_prot = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(slot_addr), sizeof(void*), PAGE_READWRITE, &old_prot)) {
        *out_orig = nullptr;
        return false;
    }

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
    *out_orig = reinterpret_cast<void*>(expected_fn);
    MemoryBarrier();

    size_t installed = 0;
    for (size_t i = 0; i < slot_count; ++i) {
        void* tmp_orig = nullptr;
        if (!InstallVTableHook(name, slot_addrs[i], expected_fn, detour_fn, &tmp_orig)) {
            for (size_t r = 0; r < installed; ++r) {
                HookRecord& rec = g_hooks[g_hook_count - 1 - r];
                DWORD old_prot = 0;
                if (VirtualProtect(reinterpret_cast<void*>(rec.target_addr), sizeof(void*), PAGE_READWRITE, &old_prot)) {
                    InterlockedExchangePointer(reinterpret_cast<void* volatile*>(rec.target_addr), rec.trampoline);
                    DWORD tmp = 0;
                    VirtualProtect(reinterpret_cast<void*>(rec.target_addr), sizeof(void*), old_prot, &tmp);
                }
                rec.active = false;
            }
            g_hook_count -= installed;
            *out_orig = nullptr;
            return false;
        }
        ++installed;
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

    unsigned char cur_bytes[32]{};
    if (!SafeReadMem(target_addr, cur_bytes, verify_len) || memcmp(cur_bytes, expected_full, verify_len) != 0) return false;
    auto* target = reinterpret_cast<unsigned char*>(target_addr);

    if (!g_pool) InitNearPool(target_addr);

    // W^X / DEP safety: ensure g_pool is executable (RX) BEFORE EnsureRipNotInRange
    if (g_pool && !g_pool_is_rx) {
        if (!SealNearPool()) return false;
    }

    SuspendedThreads local_guard;
    if (g_in_batch) {
        if (!g_batch_guard.EnsureRipNotInRange(target_addr, near_len)) return false;
    } else {
        local_guard.SuspendOthers(target_addr, near_len);
        if (!local_guard.EnsureRipNotInRange(target_addr, near_len)) return false;
    }

    auto* relay = reinterpret_cast<unsigned char*>(AllocCode(16 + near_len + 16, true));
    if (!relay) {
        SealNearPool();
        return false;
    }

    if (!FitsRel32(target_addr + 5, reinterpret_cast<uintptr_t>(relay))) {
        SealNearPool();
        return false;
    }
    const size_t actual_patch_len = near_len;

    auto* tramp = relay + 16;
    WriteAbsJmp64(relay, reinterpret_cast<uint64_t>(detour_fn));
    memcpy(tramp, target, actual_patch_len);
    WriteAbsJmp64(tramp + actual_patch_len, static_cast<uint64_t>(target_addr + actual_patch_len));

    // W^X: ALWAYS seal near pool back to RX before patching .text (even in batch mode)
    if (!SealNearPool()) return false;

    *out_orig = tramp;
    MemoryBarrier();

    DWORD old_prot = 0;
    if (!VirtualProtect(target, actual_patch_len, PAGE_EXECUTE_READWRITE, &old_prot)) {
        *out_orig = nullptr;
        return false;
    }

    unsigned char patch[32]{};
    WriteRel32Jmp(patch, target_addr, reinterpret_cast<uintptr_t>(relay));
    for (size_t i = 5; i < actual_patch_len; ++i) patch[i] = 0x90;
    WritePatchedBytes(target, patch, actual_patch_len);

    DWORD tmp = 0;
    VirtualProtect(target, actual_patch_len, old_prot, &tmp);
    FlushInstructionCache(GetCurrentProcess(), target, actual_patch_len);

    HookRecord& rec = g_hooks[g_hook_count++];
    rec.name = name;
    rec.kind = HookKind::InlineNear5;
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
                WritePatchedBytes(target, rec.orig_bytes, rec.patch_len);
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
    st.pool_is_wx_sealed = g_pool_is_rx;
    return st;
}

uint32_t GetNearPoolProtectionForTest() {
    if (!g_pool) return 0;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(g_pool, &mbi, sizeof(mbi))) return 0;
    return static_cast<uint32_t>(mbi.Protect);
}

} // namespace perf_hook
