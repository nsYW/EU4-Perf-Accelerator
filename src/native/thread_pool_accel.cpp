#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <immintrin.h>

#include "thread_pool_accel.h"
#include "eu4_rvas.h"
#include "eu4_helpers.h"
#include "eu4_version.h"
#include "os_tune.h"
#include "async_log.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace eu4_parpool {

namespace {

constexpr uint32_t kMaxWorkers = 31u;
constexpr uint32_t kSpinWindowUs = 150u;
constexpr uint32_t kMaxSpinIters = 16384u;

using FnThreadPoolInit   = void(__fastcall*)(void* self, int32_t num_threads);
using FnThreadPoolWorker = uint32_t(__fastcall*)(void* worker_ctx);
using FnParallelFor      = void(__fastcall*)(void* self, int32_t unused_edx, int32_t start, int32_t count, void* fn_body, void* fn_done);
using FnParallelWait2    = void(__fastcall*)(void* self);
using DoCallFn           = void(__fastcall*)(void* impl, const int32_t* idx_ptr, int32_t** cancel_ptr_ptr);

using FnWaitOnAddress    = BOOL(WINAPI*)(volatile VOID* Address, PVOID CompareAddress, SIZE_T AddressSize, DWORD dwMilliseconds);
using FnWakeByAddressAll = VOID(WINAPI*)(PVOID Address);

ThreadPoolAccelConfig g_cfg{};
uintptr_t             g_eu4_base = 0;

FnThreadPoolInit   g_orig_tp_init        = nullptr;
FnThreadPoolWorker g_orig_tp_worker      = nullptr;
FnParallelFor      g_orig_parallel_for   = nullptr;
FnParallelWait2    g_orig_parallel_wait2 = nullptr;

bool              g_tp_init_hooked   = false;
bool              g_tp_worker_hooked = false;
bool              g_parfor_hooked    = false;
bool              g_parwait2_hooked  = false;
bool              g_apprun_fixed     = false;

constexpr uint32_t kGateShutdown = 0x80000000u;
// Bit 31 = SHUTDOWN (1 = closed), bits 0..30 = in-flight Hook_ParallelFor refcount.
std::atomic<uint32_t> g_parfor_gate{kGateShutdown};

FnWaitOnAddress    g_pWaitOnAddress    = nullptr;
FnWakeByAddressAll g_pWakeByAddressAll = nullptr;
bool               g_use_wait_on_addr  = false;
SRWLOCK            g_fallback_srw      = SRWLOCK_INIT;
CONDITION_VARIABLE g_fallback_cv       = CONDITION_VARIABLE_INIT;
int64_t            g_qpc_spin_ticks    = 1;

HANDLE   g_worker_handles[kMaxWorkers]{};
uint32_t g_worker_count = 0;
std::atomic<uint32_t> g_pool_init_state{0}; // 0=uninit, 1=initing, 2=ready
std::atomic<bool>     g_main_steered_once{false};

std::atomic<uint64_t> g_parfor_fast_calls{0};
std::atomic<uint64_t> g_parfor_inline_calls{0};
std::atomic<uint64_t> g_parfor_fallback_calls{0};
std::atomic<uint64_t> g_parfor_total_iters{0};
std::atomic<uint64_t> g_parwait2_fast_skips{0};
std::atomic<uint64_t> g_native_pool_caps{0};
std::atomic<uint64_t> g_lowprio_e_steers{0};

thread_local bool t_in_eu4_parfor = false;

struct ScopedGateGuard {
    ~ScopedGateGuard() noexcept {
        g_parfor_gate.fetch_sub(1u, std::memory_order_release);
    }
    ScopedGateGuard() = default;
    ScopedGateGuard(const ScopedGateGuard&) = delete;
    ScopedGateGuard& operator=(const ScopedGateGuard&) = delete;
};

struct ScopedAtomicOwnerGuard {
    std::atomic<uint32_t>& owner;
    explicit ScopedAtomicOwnerGuard(std::atomic<uint32_t>& o) : owner(o) {}
    ~ScopedAtomicOwnerGuard() { owner.store(0u, std::memory_order_release); }
    ScopedAtomicOwnerGuard(const ScopedAtomicOwnerGuard&) = delete;
    ScopedAtomicOwnerGuard& operator=(const ScopedAtomicOwnerGuard&) = delete;
};

inline bool TryEnterParForGate() noexcept {
    uint32_t cur = g_parfor_gate.load(std::memory_order_acquire);
    for (;;) {
        if ((cur & kGateShutdown) != 0u) return false;
        if (g_parfor_gate.compare_exchange_weak(
                cur, cur + 1u, std::memory_order_acq_rel, std::memory_order_acquire)) {
            return true;
        }
    }
}

inline void RunInlineSerial(void* impl, DoCallFn do_call, int32_t start, int32_t end, int32_t count) {
    eu4::ScopedBoolGuard reent(t_in_eu4_parfor);
    std::atomic<int32_t> local_cancel{0};
    int32_t* cancel_ptr = reinterpret_cast<int32_t*>(&local_cancel);
    for (int32_t i = start; i < end; ++i) {
        if (local_cancel.load(std::memory_order_relaxed) != 0) break;
        int32_t idx_val = i;
        do_call(impl, &idx_val, &cancel_ptr);
    }
    g_parfor_inline_calls.fetch_add(1u, std::memory_order_relaxed);
    g_parfor_total_iters.fetch_add(static_cast<uint64_t>(count), std::memory_order_relaxed);
}

struct ParJob {
    void*    impl      = nullptr;
    DoCallFn do_call   = nullptr;
    int32_t  start     = 0;
    int32_t  end       = 0;
    int32_t  count     = 0;
    int32_t  num_total = 1; // W + 1
};

struct alignas(64) ParPoolState {
    ParJob job{};

    alignas(64) std::atomic<int32_t>  next_idx{0};
    alignas(64) std::atomic<uint32_t> job_gen{0};
    alignas(64) std::atomic<uint32_t> done_cnt{0};
    alignas(64) std::atomic<int32_t>  cancel_flag{0};
    alignas(64) std::atomic<uint32_t> shutdown_flag{0};
    alignas(64) std::atomic<uint32_t> sleeping_cnt{0};
    alignas(64) std::atomic<uint32_t> active_owner{0};
};

static_assert(sizeof(std::atomic<int32_t>) == sizeof(int32_t), "atomic<int32_t> must be 4 bytes for EU4 SAtomic<int> ABI");
static_assert(sizeof(std::atomic<uint32_t>) == sizeof(uint32_t), "atomic<uint32_t> must be 4 bytes for WaitOnAddress");

ParPoolState g_pool{};

void ResolveWaitOnAddress() {
    HMODULE synch = GetModuleHandleW(L"API-MS-Win-Core-Synch-l1-2-0.dll");
    if (!synch) synch = GetModuleHandleW(L"kernelbase.dll");
    if (!synch) synch = LoadLibraryW(L"API-MS-Win-Core-Synch-l1-2-0.dll");
    if (synch) {
        g_pWaitOnAddress    = reinterpret_cast<FnWaitOnAddress>(GetProcAddress(synch, "WaitOnAddress"));
        g_pWakeByAddressAll = reinterpret_cast<FnWakeByAddressAll>(GetProcAddress(synch, "WakeByAddressAll"));
    }
    g_use_wait_on_addr = (g_pWaitOnAddress != nullptr && g_pWakeByAddressAll != nullptr);
}

void WakeAllWorkers() {
    if (g_use_wait_on_addr) {
        g_pWakeByAddressAll(reinterpret_cast<void*>(&g_pool.job_gen));
    } else {
        AcquireSRWLockExclusive(&g_fallback_srw);
        ReleaseSRWLockExclusive(&g_fallback_srw);
        WakeAllConditionVariable(&g_fallback_cv);
    }
}

void ParkWorkerUntilGenChanges(uint32_t last_gen) {
    g_pool.sleeping_cnt.fetch_add(1u, std::memory_order_seq_cst);
    if (g_use_wait_on_addr) {
        uint32_t cur = g_pool.job_gen.load(std::memory_order_seq_cst);
        if (cur == last_gen && g_pool.shutdown_flag.load(std::memory_order_acquire) == 0u) {
            uint32_t expected = last_gen;
            g_pWaitOnAddress(reinterpret_cast<volatile void*>(&g_pool.job_gen),
                             &expected, sizeof(uint32_t), INFINITE);
        }
    } else {
        AcquireSRWLockExclusive(&g_fallback_srw);
        while (g_pool.job_gen.load(std::memory_order_seq_cst) == last_gen &&
               g_pool.shutdown_flag.load(std::memory_order_acquire) == 0u) {
            SleepConditionVariableSRW(&g_fallback_cv, &g_fallback_srw, INFINITE, 0);
        }
        ReleaseSRWLockExclusive(&g_fallback_srw);
    }
    g_pool.sleeping_cnt.fetch_sub(1u, std::memory_order_relaxed);
}

void RunDynamicSlice() {
    const ParJob j = g_pool.job;
    const int32_t start = j.start;
    const int32_t end   = j.end;
    const int32_t count = j.count;
    const int32_t T     = j.num_total;
    void* const impl    = j.impl;
    const DoCallFn do_call = j.do_call;

    const int32_t lpt_head = 2 * T;
    const int32_t denom    = 4 * T;
    int32_t* cancel_ptr    = reinterpret_cast<int32_t*>(&g_pool.cancel_flag);

    int32_t cur = g_pool.next_idx.load(std::memory_order_relaxed);
    for (;;) {
        if (cur >= end) return;
        if (g_pool.cancel_flag.load(std::memory_order_relaxed) != 0) return;

        const int32_t rem = end - cur;
        int32_t chunk = 1;
        if (count < 1024) {
            if ((cur - start) < lpt_head) {
                chunk = 1; // Preserve LPT major-nation ordering at the head of Country/AI loops
            } else {
                chunk = rem / denom;
                if (chunk < 1) chunk = 1;
                else if (chunk > 8) chunk = 8;
            }
        } else {
            chunk = rem / denom;
            if (chunk < 16) chunk = 16;
            else if (chunk > 64) chunk = 64;
        }
        if (chunk > rem) chunk = rem;

        const int32_t next = cur + chunk;
        if (g_pool.next_idx.compare_exchange_weak(
                cur, next, std::memory_order_relaxed, std::memory_order_relaxed)) {
            for (int32_t i = cur; i < next; ++i) {
                if (g_pool.cancel_flag.load(std::memory_order_relaxed) != 0) return;
                int32_t idx_val = i;
                do_call(impl, &idx_val, &cancel_ptr);
            }
            cur = g_pool.next_idx.load(std::memory_order_relaxed);
        } else {
            _mm_pause();
        }
    }
}

DWORD WINAPI WorkerThreadProc(LPVOID /*param*/) {
    // Keep every parallel worker strictly on P-cores / X3D CCD0 (ZERO E-core stragglers!)
    eu4_ostune::SteerSimThreadToPerfCores(g_cfg.hard_pin_perf_cores);

    uint32_t last_gen = 0u;
    for (;;) {
        uint32_t cur_gen = g_pool.job_gen.load(std::memory_order_acquire);
        if (cur_gen == last_gen) {
            if (g_pool.shutdown_flag.load(std::memory_order_acquire) != 0u) {
                break;
            }
            // Hybrid spin-then-park: spin ~150 us for ~0.2 us back-to-back phase wakeups,
            // then park cleanly at 0% idle CPU when paused.
            LARGE_INTEGER t0{};
            QueryPerformanceCounter(&t0);
            const int64_t spin_limit = g_qpc_spin_ticks;
            for (uint32_t iter = 0u; iter < kMaxSpinIters; ++iter) {
                cur_gen = g_pool.job_gen.load(std::memory_order_acquire);
                if (cur_gen != last_gen || g_pool.shutdown_flag.load(std::memory_order_acquire) != 0u) {
                    break;
                }
                _mm_pause();
                if ((iter & 31u) == 31u) {
                    LARGE_INTEGER now{};
                    QueryPerformanceCounter(&now);
                    if ((now.QuadPart - t0.QuadPart) >= spin_limit) {
                        break;
                    }
                }
            }
            if (cur_gen == last_gen) {
                if (g_pool.shutdown_flag.load(std::memory_order_acquire) != 0u) {
                    break;
                }
                ParkWorkerUntilGenChanges(last_gen);
                continue;
            }
        }

        if (g_pool.shutdown_flag.load(std::memory_order_acquire) != 0u) {
            break;
        }

        last_gen = cur_gen;
        {
            eu4::ScopedBoolGuard reent(t_in_eu4_parfor);
            RunDynamicSlice();
        }
        g_pool.done_cnt.fetch_add(1u, std::memory_order_release);
    }
    return 0;
}

uint32_t ComputeTargetWorkerCount() {
    if (g_cfg.single_thread_verify) return 0u;
    if (g_cfg.max_threads > 0) {
        uint32_t total = static_cast<uint32_t>(std::clamp(g_cfg.max_threads, 1, static_cast<int32_t>(kMaxWorkers + 1u)));
        return (total > 1u) ? (total - 1u) : 0u;
    }
    uint32_t rec = eu4_ostune::GetRecommendedParForWorkers();
    return (rec > kMaxWorkers) ? kMaxWorkers : rec;
}

void EnsureWorkersStarted() {
    if (g_pool_init_state.load(std::memory_order_acquire) == 2u) {
        return;
    }
    uint32_t exp = 0u;
    if (!g_pool_init_state.compare_exchange_strong(exp, 1u, std::memory_order_acq_rel)) {
        while (g_pool_init_state.load(std::memory_order_acquire) != 2u) {
            _mm_pause();
        }
        return;
    }

    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    int64_t ticks = (freq.QuadPart * static_cast<int64_t>(kSpinWindowUs)) / 1000000LL;
    g_qpc_spin_ticks = (ticks > 0) ? ticks : 1;

    InitializeSRWLock(&g_fallback_srw);
    InitializeConditionVariable(&g_fallback_cv);
    ResolveWaitOnAddress();

    g_pool.job_gen.store(0u, std::memory_order_relaxed);
    g_pool.done_cnt.store(0u, std::memory_order_relaxed);
    g_pool.cancel_flag.store(0, std::memory_order_relaxed);
    g_pool.shutdown_flag.store(0u, std::memory_order_relaxed);
    g_pool.sleeping_cnt.store(0u, std::memory_order_relaxed);

    const uint32_t target_workers = ComputeTargetWorkerCount();
    if (target_workers > 0u) {
        // Pin our DLL so a rogue FreeLibrary can never unmap WorkerThreadProc while workers exit.
        HMODULE hPin = nullptr;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCSTR>(&WorkerThreadProc), &hPin);
    }
    uint32_t created = 0u;
    for (uint32_t i = 0u; i < target_workers; ++i) {
        HANDLE h = CreateThread(nullptr, 0, WorkerThreadProc, nullptr, 0, nullptr);
        if (!h) break;
        g_worker_handles[created++] = h;
    }
    g_worker_count = created;
    g_pool_init_state.store(2u, std::memory_order_release);
}

void __fastcall Hook_ThreadPoolInit(void* self, int32_t num_threads) {
    if (g_cfg.cap_native_pools && num_threads > 0) {
        const auto& topo = eu4_ostune::GetTopologyInfo();
        uint32_t perf_cores = (eu4_ostune::IsAsymmetricTopology() && topo.perf_cpu_set_count > 0)
            ? topo.perf_cpu_set_count
            : topo.logical_cpus;
        int32_t cap = static_cast<int32_t>(perf_cores);
        if (cap < 4) cap = 4;
        if ((g_parfor_gate.load(std::memory_order_relaxed) & kGateShutdown) == 0u) {
            if (cap > 8) cap = 8;
        } else {
            if (cap > 12) cap = 12;
        }
        if (num_threads > cap) {
            num_threads = cap;
            g_native_pool_caps.fetch_add(1u, std::memory_order_relaxed);
        }
    }
    g_orig_tp_init(self, num_threads);
}

uint32_t __fastcall Hook_ThreadPoolWorker(void* worker_ctx) {
    if (worker_ctx && g_eu4_base != 0 && eu4::RVA_g_ThreadPoolLowPrio != 0) {
        const uintptr_t low_prio_addr = g_eu4_base + eu4::RVA_g_ThreadPoolLowPrio;
        const uintptr_t pool_ptr = *reinterpret_cast<const uintptr_t*>(worker_ctx);
        if (pool_ptr == low_prio_addr || reinterpret_cast<uintptr_t>(worker_ctx) == low_prio_addr) {
            eu4_ostune::SteerBackgroundThreadToEfficiencyCores();
            g_lowprio_e_steers.fetch_add(1u, std::memory_order_relaxed);
        }
    }
    return g_orig_tp_worker(worker_ctx);
}

void __fastcall Hook_ParallelFor(void* self, int32_t unused_edx, int32_t start, int32_t count, void* fn_body, void* fn_done) {
    const int64_t end64 = static_cast<int64_t>(start) + static_cast<int64_t>(count);
    const bool eligible =
        g_cfg.parallel_for_accel &&
        !t_in_eu4_parfor &&
        self != nullptr &&
        fn_body != nullptr &&
        count > 0 &&
        end64 <= 0x7FFFFFFFLL &&
        (*reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(self) + 0x20) == 2) &&
        (*reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(self) + 0x10) == nullptr) &&
        (*reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(fn_body) + 0x38) != nullptr) &&
        (fn_done == nullptr ||
         *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(fn_done) + 0x38) == nullptr);

    if (!eligible || !TryEnterParForGate()) {
        g_parfor_fallback_calls.fetch_add(1u, std::memory_order_relaxed);
        g_orig_parallel_for(self, unused_edx, start, count, fn_body, fn_done);
        return;
    }

    ScopedGateGuard gate_guard;

    if (g_cfg.fix_main_thread_affinity && !g_main_steered_once.load(std::memory_order_relaxed)) {
        if (!g_main_steered_once.exchange(true, std::memory_order_relaxed)) {
            eu4_ostune::SteerSimThreadToPerfCores(g_cfg.hard_pin_perf_cores);
        }
    }

    void* const impl = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(fn_body) + 0x38);
    void* const* vtbl = *reinterpret_cast<void* const* const*>(impl);
    const DoCallFn do_call = reinterpret_cast<DoCallFn>(vtbl[2]); // _Impl::_Do_call @ vtbl + 0x10
    const int32_t end = static_cast<int32_t>(end64);

    if (g_cfg.single_thread_verify || count <= 16) {
        RunInlineSerial(impl, do_call, start, end, count);
        return;
    }

    EnsureWorkersStarted();

    const uint32_t W = g_worker_count;
    if (W == 0u) {
        RunInlineSerial(impl, do_call, start, end, count);
        return;
    }

    // Acquire exclusive pool ownership (if another thread is simultaneously using g_pool, delegate cleanly)
    if (g_pool.active_owner.exchange(1u, std::memory_order_acquire) != 0u) {
        g_parfor_fallback_calls.fetch_add(1u, std::memory_order_relaxed);
        g_orig_parallel_for(self, unused_edx, start, count, fn_body, fn_done);
        return;
    }

    {
        ScopedAtomicOwnerGuard owner_guard(g_pool.active_owner);
        eu4::ScopedBoolGuard reent_guard(t_in_eu4_parfor);

        g_pool.job.impl      = impl;
        g_pool.job.do_call   = do_call;
        g_pool.job.start     = start;
        g_pool.job.end       = end;
        g_pool.job.count     = count;
        g_pool.job.num_total = static_cast<int32_t>(W + 1u);

        g_pool.next_idx.store(start, std::memory_order_relaxed);
        g_pool.cancel_flag.store(0, std::memory_order_relaxed);
        g_pool.done_cnt.store(0u, std::memory_order_relaxed);

        const uint32_t next_gen = g_pool.job_gen.load(std::memory_order_relaxed) + 1u;
        g_pool.job_gen.store(next_gen, std::memory_order_seq_cst);
        if (g_pool.sleeping_cnt.load(std::memory_order_seq_cst) != 0u) {
            WakeAllWorkers();
        }

        RunDynamicSlice();

        while (g_pool.done_cnt.load(std::memory_order_acquire) < W) {
            _mm_pause();
        }
    }

    g_parfor_fast_calls.fetch_add(1u, std::memory_order_relaxed);
    g_parfor_total_iters.fetch_add(static_cast<uint64_t>(count), std::memory_order_relaxed);
}

void __fastcall Hook_ParallelWait2(void* self) {
    if (!self || *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(self) + 0x10) == nullptr) {
        g_parwait2_fast_skips.fetch_add(1u, std::memory_order_relaxed);
        return;
    }
    g_orig_parallel_wait2(self);
}

void LogSummaryStats() {
    if (!g_cfg.log_path[0]) return;
    char buf[448];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE,
        EU4_PERF_LOG_PREFIX " [ThreadPoolAccel] Summary: fast=%llu inline=%llu fallback=%llu iters=%llu wait2_skips=%llu native_caps=%llu lowprio_e=%llu workers=%u wait_api=%s",
        static_cast<unsigned long long>(g_parfor_fast_calls.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_parfor_inline_calls.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_parfor_fallback_calls.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_parfor_total_iters.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_parwait2_fast_skips.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_native_pool_caps.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_lowprio_e_steers.load(std::memory_order_relaxed)),
        g_worker_count,
        g_use_wait_on_addr ? "WaitOnAddress" : "SRW+CV");
    eu4_log::AppendLinePath(g_cfg.log_path, buf);
}

} // namespace

bool InitThreadPoolAccel(uintptr_t eu4_base, const ThreadPoolAccelConfig& cfg) {
    g_cfg = cfg;
    g_eu4_base = eu4_base;
    g_parfor_gate.store(kGateShutdown, std::memory_order_relaxed);
    g_main_steered_once.store(false, std::memory_order_relaxed);

    if (!cfg.enabled || eu4_base == 0) {
        return false;
    }

    eu4_ostune::InitOsTune();

    if (cfg.fix_main_thread_affinity) {
        g_apprun_fixed = eu4_ostune::PatchAppRunAffinityCall(eu4_base);
        eu4_ostune::SteerSimThreadToPerfCores(cfg.hard_pin_perf_cores);
    }

    if (cfg.cap_native_pools) {
        g_tp_init_hooked = eu4::InstallNear5Typed(
            eu4_base, eu4::kHookThreadPoolInit, &Hook_ThreadPoolInit, &g_orig_tp_init);
        g_tp_worker_hooked = eu4::InstallNear5Typed(
            eu4_base, eu4::kHookThreadPoolWorker, &Hook_ThreadPoolWorker, &g_orig_tp_worker);
    }

    if (cfg.parallel_for_accel) {
        g_parwait2_hooked = eu4::InstallNear5Typed(
            eu4_base, eu4::kHookParallelWait2, &Hook_ParallelWait2, &g_orig_parallel_wait2);
        if (g_parwait2_hooked) {
            g_parfor_hooked = eu4::InstallNear5Typed(
                eu4_base, eu4::kHookParallelFor, &Hook_ParallelFor, &g_orig_parallel_for);
        }
        if (g_parfor_hooked && g_parwait2_hooked) {
            g_parfor_gate.store(0u, std::memory_order_release);
        }
    }

    const bool parfor_active = ((g_parfor_gate.load(std::memory_order_relaxed) & kGateShutdown) == 0u);
    if (g_cfg.log_path[0]) {
        const uint32_t target_w = ComputeTargetWorkerCount();
        char buf[448];
        _snprintf_s(buf, sizeof(buf), _TRUNCATE,
            EU4_PERF_LOG_PREFIX " [ThreadPoolAccel] AppRunFix=%s (HardPin=%d PerfMask=0x%llX) | ParFor=%s (Wait2=%s, TargetThreads=%u, VerifySerial=%d) | NativeCap=%s (WorkerE=%s)",
            g_apprun_fixed ? "OK" : (cfg.fix_main_thread_affinity ? "SKIP" : "OFF"),
            cfg.hard_pin_perf_cores ? 1 : 0,
            static_cast<unsigned long long>(eu4_ostune::GetPerfAffinityMask()),
            parfor_active ? "OK" : "OFF",
            g_parwait2_hooked ? "OK" : "OFF",
            target_w + 1u,
            cfg.single_thread_verify ? 1 : 0,
            g_tp_init_hooked ? "OK" : "OFF",
            g_tp_worker_hooked ? "OK" : "OFF");
        eu4_log::AppendLinePath(g_cfg.log_path, buf);
    }

    return g_apprun_fixed || g_tp_init_hooked || g_tp_worker_hooked || parfor_active;
}

void ShutdownThreadPoolAccel(bool process_terminating) {
    // Atomically close gate bit 31 so no new Hook_ParallelFor can enter.
    g_parfor_gate.fetch_or(kGateShutdown, std::memory_order_acq_rel);

    if (g_cfg.log_bench &&
        (g_parfor_fast_calls.load(std::memory_order_relaxed) > 0 ||
         g_parfor_inline_calls.load(std::memory_order_relaxed) > 0 ||
         g_native_pool_caps.load(std::memory_order_relaxed) > 0)) {
        LogSummaryStats();
    }

    if (process_terminating) {
        g_pool.shutdown_flag.store(1u, std::memory_order_relaxed);
        return;
    }

    // Drain any in-flight Hook_ParallelFor calls (bounded wait) before tearing down workers.
    for (uint32_t ms = 0u; ms < 2000u && (g_parfor_gate.load(std::memory_order_acquire) & ~kGateShutdown) != 0u; ++ms) {
        Sleep(1);
    }

    if (g_pool_init_state.load(std::memory_order_acquire) == 2u) {
        g_pool.shutdown_flag.store(1u, std::memory_order_seq_cst);
        g_pool.job_gen.fetch_add(1u, std::memory_order_seq_cst);
        WakeAllWorkers();

        // Never call WaitForMultipleObjects inside DllMain(DLL_PROCESS_DETACH) — would deadlock on OS Loader Lock.
        // DLL is pinned on worker creation, so closing handles cleanly lets workers exit safely.
        for (uint32_t i = 0u; i < g_worker_count; ++i) {
            if (g_worker_handles[i]) {
                CloseHandle(g_worker_handles[i]);
                g_worker_handles[i] = nullptr;
            }
        }
        g_worker_count = 0u;
        g_pool_init_state.store(0u, std::memory_order_release);
    }

    if (g_apprun_fixed) {
        eu4_ostune::RestoreAppRunAffinityCall();
        g_apprun_fixed = false;
    }

    g_tp_init_hooked   = false;
    g_tp_worker_hooked = false;
    g_parfor_hooked    = false;
    g_parwait2_hooked  = false;
}

ThreadPoolAccelStats GetThreadPoolAccelStats() {
    ThreadPoolAccelStats s{};
    s.parfor_fast_calls     = g_parfor_fast_calls.load(std::memory_order_relaxed);
    s.parfor_inline_calls   = g_parfor_inline_calls.load(std::memory_order_relaxed);
    s.parfor_fallback_calls = g_parfor_fallback_calls.load(std::memory_order_relaxed);
    s.parfor_total_iters    = g_parfor_total_iters.load(std::memory_order_relaxed);
    s.parwait2_fast_skips   = g_parwait2_fast_skips.load(std::memory_order_relaxed);
    s.native_pool_caps      = g_native_pool_caps.load(std::memory_order_relaxed);
    s.lowprio_e_steers      = g_lowprio_e_steers.load(std::memory_order_relaxed);
    s.active_workers        = g_worker_count;
    s.apprun_affinity_fixed = g_apprun_fixed;
    s.using_wait_on_address = g_use_wait_on_addr;
    return s;
}

} // namespace eu4_parpool
