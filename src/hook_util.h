#pragma once
#include <cstddef>
#include <cstdint>

namespace perf_hook {

enum class HookKind : uint8_t {
    VTableAtomic = 0, // 0 bytes touched in .text! Single 8-byte atomic pointer swap in .rdata
    InlineNear5  = 1, // Only 5..6 bytes touched in .text! E9 rel32 -> ±2GB near relay
    InlineAbs14  = 2  // Fallback 14-byte FF 25 absolute jmp (only if ±2GB allocation unavailable)
};

struct HookRecord {
    const char* name;
    HookKind kind;
    uintptr_t target_addr;    // .text fn address OR .rdata vtable slot address
    void* trampoline;         // executable trampoline (inline) OR original fn ptr (vtable)
    size_t patch_len;         // 0 for VTable, 5..6 for Near5, 14+ for Abs14
    unsigned char orig_bytes[32];
    bool active;
};

struct HookStats {
    size_t vtable_hooks;
    size_t inline_near5_hooks;
    size_t inline_abs14_hooks;
    size_t total_text_bytes_patched;
};

// Initialize near-memory relay pool within ±2GB of anchor_addr (e.g. eu4.exe ImageBase).
bool InitNearPool(uintptr_t anchor_addr);

// Allocate executable bytes inside the ±2GB near pool (for custom leaf/mid-function stubs).
void* AllocNearStub(size_t bytes);

// Install a raw 5-byte E9 near-jump from target_addr to stub_target (verifying expected[0..len),
// patching len bytes with E9 rel32 + NOPs, and recording original bytes for clean UninstallAllHooks).
bool InstallRawNear5Jump(const char* name,
                         uintptr_t target_addr,
                         const unsigned char* expected,
                         size_t len,
                         void* stub_target);

// Verify prologue bytes match before patching (read-only check).
bool CheckPrologue(uintptr_t target_addr, const unsigned char* expected, size_t len);

// Verify vtable slot pointer matches expected_fn before patching (read-only check).
bool CheckVTableSlot(uintptr_t slot_addr, uintptr_t expected_fn);

// Preferred: Pure Atomic VTable Hook (ZERO .text bytes modified, chainable, hardware-atomic!).
bool InstallVTableHook(const char* name,
                       uintptr_t slot_addr,
                       uintptr_t expected_fn,
                       void* detour_fn,
                       void** out_orig);

// Batch VTable Hook for inherited methods shared across N vtable slots (ZERO .text bytes modified!).
bool InstallVTableHookMulti(const char* name,
                            const uintptr_t* slot_addrs,
                            size_t slot_count,
                            uintptr_t expected_fn,
                            void* detour_fn,
                            void** out_orig);

// Minimal-footprint 5-byte Near-Jump Inline Hook (E9 rel32 via ±2GB relay, thread-safe!).
// Verifies full `verify_len` prologue, patches ONLY `near_len` bytes (typically 5!).
bool InstallHookNear5(const char* name,
                      uintptr_t target_addr,
                      const unsigned char* expected_full,
                      size_t verify_len,
                      size_t near_len,
                      void* detour_fn,
                      void** out_orig);

// Legacy compatibility wrapper (uses Near5 if possible, else Abs14).
bool InstallHook(const char* name,
                 uintptr_t target_addr,
                 const unsigned char* expected,
                 size_t patch_len,
                 void* detour_fn,
                 void** out_orig);

// Thread-safe atomic uninstall of all VTable & Inline hooks in reverse order.
void UninstallAllHooks();

HookStats GetHookStats();

} // namespace perf_hook
