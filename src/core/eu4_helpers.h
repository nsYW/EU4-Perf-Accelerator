#pragma once
#include "eu4_rvas.h"
#include "hook_util.h"
#include <atomic>
#include <cstdint>
#include <cstring>
#include <excpt.h>
#include <immintrin.h>
#include <type_traits>

namespace eu4 {

template <typename Fn>
inline bool InstallNear5Typed(uintptr_t eu4_base, const HookSpec& spec, Fn detour, Fn* orig_out) {
    if (!eu4_base || spec.rva == 0 || spec.near_len < 5) return false;
    return perf_hook::InstallHookNear5(
        spec.name, eu4_base + spec.rva, spec.prologue, spec.len, spec.near_len,
        reinterpret_cast<void*>(detour), reinterpret_cast<void**>(orig_out));
}

template <typename Fn>
inline bool InstallVTableTyped(uintptr_t eu4_base, const VTableHookSpec& spec, Fn detour, Fn* orig_out) {
    if (!eu4_base || spec.slot_rva == 0 || spec.fn_rva == 0) return false;
    return perf_hook::InstallVTableHook(
        spec.name, eu4_base + spec.slot_rva, eu4_base + spec.fn_rva,
        reinterpret_cast<void*>(detour), reinterpret_cast<void**>(orig_out));
}

template <typename T>
inline bool SafeReadPod(uintptr_t addr, T& out) noexcept {
    static_assert(std::is_trivially_copyable_v<T>, "SafeReadPod requires trivially copyable T");
    if (!addr) return false;
    __try {
        std::memcpy(&out, reinterpret_cast<const void*>(addr), sizeof(T));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct ScopedBoolGuard {
    bool& ref;
    bool  prev;
    explicit ScopedBoolGuard(bool& r, bool val = true) noexcept : ref(r), prev(r) { ref = val; }
    ~ScopedBoolGuard() noexcept { ref = prev; }
    ScopedBoolGuard(const ScopedBoolGuard&) = delete;
    ScopedBoolGuard& operator=(const ScopedBoolGuard&) = delete;
};

// Wait-free read, single-initializer lock-free pointer cache (key: 0=empty, 1=building, else ptr).
template <typename ValueT, uint32_t kSize>
struct LockFreePtrCache {
    static_assert((kSize & (kSize - 1u)) == 0u, "kSize must be a power of two");
    struct Slot {
        std::atomic<uintptr_t> key{0};
        ValueT val{};
    };
    Slot slots[kSize]{};

    template <typename BuildFn>
    ValueT* GetOrBuild(uintptr_t key, BuildFn&& build_fn) {
        if (key <= 1u) return nullptr;
        const uint32_t base = static_cast<uint32_t>((key >> 4) * 0x9E3779B1u) & (kSize - 1u);
        for (uint32_t probe = 0; probe < 16u; ++probe) {
            Slot& sl = slots[(base + probe) & (kSize - 1u)];
            uintptr_t cur = sl.key.load(std::memory_order_acquire);
            if (cur == key) return &sl.val;
            if (cur == 0u) {
                uintptr_t exp = 0u;
                if (sl.key.compare_exchange_strong(exp, 1u, std::memory_order_acq_rel)) {
                    build_fn(sl.val);
                    sl.key.store(key, std::memory_order_release);
                    return &sl.val;
                }
                cur = sl.key.load(std::memory_order_acquire);
            }
            if (cur == 1u) {
                while (sl.key.load(std::memory_order_acquire) == 1u) { _mm_pause(); }
                if (sl.key.load(std::memory_order_acquire) == key) return &sl.val;
            }
        }
        return nullptr;
    }
};

} // namespace eu4
