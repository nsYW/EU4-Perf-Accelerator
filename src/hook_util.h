#pragma once
#include <cstddef>
#include <cstdint>

namespace perf_hook {

enum class HookKind : uint8_t {
    VTableAtomic = 0,
    InlineNear5  = 1,
    InlineAbs14  = 2
};

struct HookRecord {
    const char* name;
    HookKind kind;
    uintptr_t target_addr;
    void* trampoline;
    size_t patch_len;
    unsigned char orig_bytes[32];
    bool active;
};

struct HookStats {
    size_t vtable_hooks;
    size_t inline_near5_hooks;
    size_t inline_abs14_hooks;
    size_t total_text_bytes_patched;
    bool   pool_is_wx_sealed;
};

bool InitNearPool(uintptr_t anchor_addr);

// Allocates space in the ±2 GB near pool (temporarily ensures RW protection so caller can write stub bytes).
// Caller MUST call SealNearPool() (or InstallRawNear5Jump, which seals automatically) before executing the stub.
void* AllocNearStub(size_t bytes);

// Enforces W^X: seals the near trampoline/stub pool to PAGE_EXECUTE_READ + FlushInstructionCache.
bool SealNearPool();

// Optional single-freeze transaction for batching multiple inline hooks.
void BeginHookBatch();
void EndHookBatch();

bool InstallRawNear5Jump(const char* name,
                         uintptr_t target_addr,
                         const unsigned char* expected,
                         size_t len,
                         void* stub_target);

bool CheckPrologue(uintptr_t target_addr, const unsigned char* expected, size_t len);

bool CheckVTableSlot(uintptr_t slot_addr, uintptr_t expected_fn);

bool InstallVTableHook(const char* name,
                       uintptr_t slot_addr,
                       uintptr_t expected_fn,
                       void* detour_fn,
                       void** out_orig);

bool InstallVTableHookMulti(const char* name,
                            const uintptr_t* slot_addrs,
                            size_t slot_count,
                            uintptr_t expected_fn,
                            void* detour_fn,
                            void** out_orig);

bool InstallHookNear5(const char* name,
                      uintptr_t target_addr,
                      const unsigned char* expected_full,
                      size_t verify_len,
                      size_t near_len,
                      void* detour_fn,
                      void** out_orig);

bool InstallHook(const char* name,
                 uintptr_t target_addr,
                 const unsigned char* expected,
                 size_t patch_len,
                 void* detour_fn,
                 void** out_orig);

void UninstallAllHooks();

HookStats GetHookStats();

// Test helper: queries current Win32 page protection of the near pool (expects PAGE_EXECUTE_READ after seal).
uint32_t GetNearPoolProtectionForTest();

}
