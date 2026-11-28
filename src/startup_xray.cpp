#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#include "startup_xray.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace eu4_startup_xray {

namespace {

struct FuncRange {
    uint32_t begin_rva;
    uint32_t end_rva;
};

struct ExportSym {
    uint32_t rva;
    std::string name;
};

struct ModEntry {
    uintptr_t base;
    uintptr_t end;
    char      name[48];
    bool      exports_loaded;
    std::vector<ExportSym> exports;
};

struct TrackedThread {
    DWORD    tid = 0;
    HANDLE   handle = nullptr;
    bool     is_main = false;
    uint64_t start_cpu100ns = 0;
    uint64_t last_cpu100ns  = 0;
    uint64_t delta_cpu100ns = 0; // cumulative during Phase 0
    uint64_t total_cpu100ns = 0; // cumulative across all phases (Phase 0 + Phase 1)
    uint64_t last_active_ms = 0;
    uint64_t samples = 0;
    bool     alive = true;
};

struct BucketData {
    uint64_t samples     = 0;
    uint64_t wall_us     = 0;
    uint64_t eu4_self_us = 0;
    uint64_t ext_self_us = 0;
    std::unordered_map<uint32_t, uint64_t> self_eu4_us;
    std::unordered_map<uint32_t, uint64_t> incl_eu4_us;
    std::unordered_map<std::string, uint64_t> self_sym_us;    // "dll!export" -> us
    std::unordered_map<std::string, uint64_t> ext_caller_us;  // "eu4+0x... -> dll!export" -> us
};

uintptr_t g_eu4_base       = 0;
uintptr_t g_eu4_end        = 0;
uintptr_t g_text_beg       = 0;
uintptr_t g_text_end       = 0;
double    g_qpc_to_us      = 0.0;
int64_t   g_init_qpc       = 0;
char      g_report_path[512]{};
char      g_log_path[512]{};

DWORD     g_main_tid       = 0;
DWORD     g_sampler_tid    = 0;
HANDLE    g_sampler_thread = nullptr;
SRWLOCK   g_data_lock      = SRWLOCK_INIT;
std::atomic<bool>     g_active{false};
std::atomic<bool>     g_stop{false};
std::atomic<uint32_t> g_phase{0}; // 0=Startup(->Map#1), 1=Menu+Load(Map#1->Map#2), 2=Done
std::atomic<uint32_t> g_flush_req{0};

std::vector<FuncRange> g_pdata;
std::vector<ModEntry>  g_mods;
std::vector<TrackedThread> g_threads;

// 0 = Startup MainThread, 1 = Startup Worker Threads (LoadingThread/TBB), 2 = SaveLoad All Threads
BucketData g_buckets[3];

void AppendLog(const char* line) {
    if (!g_log_path[0]) return;
    HANDLE h = CreateFileA(g_log_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    WriteFile(h, line, static_cast<DWORD>(strlen(line)), &w, nullptr);
    WriteFile(h, "\r\n", 2, &w, nullptr);
    CloseHandle(h);
}

void ParseEu4PeMetadata(uintptr_t base) {
    g_eu4_base = base;
    g_pdata.clear();
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;

    g_eu4_end = base + nt->OptionalHeader.SizeOfImage;

    const auto* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) {
            g_text_beg = base + sec[i].VirtualAddress;
            g_text_end = g_text_beg + sec[i].Misc.VirtualSize;
            break;
        }
    }

    const auto& exc = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    if (exc.VirtualAddress && exc.Size >= sizeof(RUNTIME_FUNCTION)) {
        const auto* rf = reinterpret_cast<const RUNTIME_FUNCTION*>(base + exc.VirtualAddress);
        size_t n = exc.Size / sizeof(RUNTIME_FUNCTION);
        g_pdata.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            if (rf[i].BeginAddress < rf[i].EndAddress) {
                g_pdata.push_back({rf[i].BeginAddress, rf[i].EndAddress});
            }
        }
        std::sort(g_pdata.begin(), g_pdata.end(), [](const FuncRange& a, const FuncRange& b) {
            return a.begin_rva < b.begin_rva;
        });
    }
}

bool ReadExportDirSafe(uintptr_t base, size_t img_size, DWORD& out_num_names, DWORD& out_num_funcs,
                       uint32_t& out_exp_va, uint32_t& out_exp_sz,
                       const uint32_t*& out_funcs, const uint32_t*& out_names, const uint16_t*& out_ords) {
    __try {
        if (img_size < sizeof(IMAGE_DOS_HEADER)) return false;
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        if (dos->e_lfanew < 0 || static_cast<size_t>(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS64) > img_size) return false;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
        const auto& exp_dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
        if (!exp_dir.VirtualAddress || exp_dir.Size < sizeof(IMAGE_EXPORT_DIRECTORY)) return false;
        if (static_cast<size_t>(exp_dir.VirtualAddress) + sizeof(IMAGE_EXPORT_DIRECTORY) > img_size) return false;
        const auto* ed = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(base + exp_dir.VirtualAddress);
        DWORD nn = ed->NumberOfNames;
        DWORD nf = ed->NumberOfFunctions;
        if (nn == 0 || nf == 0 || nn > 65536u || nf > 65536u) return false;
        if (static_cast<size_t>(ed->AddressOfFunctions) + static_cast<size_t>(nf) * 4u > img_size) return false;
        if (static_cast<size_t>(ed->AddressOfNames) + static_cast<size_t>(nn) * 4u > img_size) return false;
        if (static_cast<size_t>(ed->AddressOfNameOrdinals) + static_cast<size_t>(nn) * 2u > img_size) return false;
        out_num_names = nn;
        out_num_funcs = nf;
        out_exp_va    = exp_dir.VirtualAddress;
        out_exp_sz    = exp_dir.Size;
        out_funcs     = reinterpret_cast<const uint32_t*>(base + ed->AddressOfFunctions);
        out_names     = reinterpret_cast<const uint32_t*>(base + ed->AddressOfNames);
        out_ords      = reinterpret_cast<const uint16_t*>(base + ed->AddressOfNameOrdinals);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadExportEntrySafe(uintptr_t base, size_t img_size, DWORD num_funcs, uint32_t exp_va, uint32_t exp_sz,
                         const uint32_t* funcs, const uint32_t* names, const uint16_t* ords, DWORD i,
                         uint32_t& out_rva, char* out_name, size_t out_name_cap) {
    __try {
        uint16_t ord = ords[i];
        if (ord >= num_funcs) return false;
        uint32_t rva = funcs[ord];
        if (rva >= exp_va && rva < exp_va + exp_sz) return false; // forwarder
        uint32_t name_rva = names[i];
        if (name_rva == 0 || static_cast<size_t>(name_rva) >= img_size) return false;
        const char* nm = reinterpret_cast<const char*>(base + name_rva);
        size_t max_len = img_size - static_cast<size_t>(name_rva);
        if (max_len > out_name_cap - 1) max_len = out_name_cap - 1;
        size_t len = 0;
        while (len < max_len && nm[len] != '\0') {
            out_name[len] = nm[len];
            ++len;
        }
        if (len == 0) return false;
        out_name[len] = '\0';
        out_rva = rva;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void LoadModuleExports(ModEntry& me) {
    if (me.exports_loaded || me.base == 0 || me.end <= me.base) return;
    me.exports_loaded = true;
    size_t img_size = static_cast<size_t>(me.end - me.base);
    DWORD num_names = 0, num_funcs = 0;
    uint32_t exp_va = 0, exp_sz = 0;
    const uint32_t* funcs = nullptr;
    const uint32_t* names = nullptr;
    const uint16_t* ords  = nullptr;
    if (!ReadExportDirSafe(me.base, img_size, num_names, num_funcs, exp_va, exp_sz, funcs, names, ords)) return;
    me.exports.reserve(num_names);
    char name_buf[128];
    for (DWORD i = 0; i < num_names; ++i) {
        uint32_t rva = 0;
        if (ReadExportEntrySafe(me.base, img_size, num_funcs, exp_va, exp_sz,
                                funcs, names, ords, i, rva, name_buf, sizeof(name_buf))) {
            me.exports.push_back({rva, name_buf});
        }
    }
    std::sort(me.exports.begin(), me.exports.end(), [](const ExportSym& a, const ExportSym& b) {
        return a.rva < b.rva;
    });
}

uint32_t LookupEu4FuncRva(uint32_t rva) {
    if (g_pdata.empty()) return rva;
    size_t lo = 0, hi = g_pdata.size();
    while (lo < hi) {
        size_t mid = lo + ((hi - lo) >> 1);
        if (g_pdata[mid].begin_rva <= rva) lo = mid + 1;
        else hi = mid;
    }
    if (lo > 0) {
        const auto& fr = g_pdata[lo - 1];
        if (rva >= fr.begin_rva && rva < fr.end_rva) return fr.begin_rva;
    }
    return rva;
}

bool IsLikelyCallReturn(uintptr_t addr) {
    if (addr < g_text_beg + 8 || addr >= g_text_end) return false;
    const auto* p = reinterpret_cast<const uint8_t*>(addr);
    if (p[-5] == 0xE8) return true;
    if (p[-2] == 0xFF && ((p[-1] >> 3) & 7u) == 2u) return true;
    if (p[-3] == 0xFF && ((p[-2] >> 3) & 7u) == 2u) return true;
    if (p[-4] == 0xFF && ((p[-3] >> 3) & 7u) == 2u) return true;
    if (p[-6] == 0xFF && ((p[-5] >> 3) & 7u) == 2u) return true;
    if (p[-7] == 0xFF && ((p[-6] >> 3) & 7u) == 2u) return true;
    return false;
}

std::string ResolveExternalSymbol(uintptr_t addr) {
    int midx = -1;
    for (int i = 0; i < static_cast<int>(g_mods.size()); ++i) {
        if (addr >= g_mods[i].base && addr < g_mods[i].end) { midx = i; break; }
    }
    if (midx < 0) {
        HMODULE hm = nullptr;
        // Increment refcount while inspecting PE headers/exports so the DLL cannot unmap mid-scan.
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                               reinterpret_cast<LPCSTR>(addr), &hm) && hm) {
            MODULEINFO mi{};
            if (GetModuleInformation(GetCurrentProcess(), hm, &mi, sizeof(mi))) {
                ModEntry me{};
                me.base = reinterpret_cast<uintptr_t>(mi.lpBaseOfDll);
                me.end  = me.base + mi.SizeOfImage;
                me.exports_loaded = false;
                char full[MAX_PATH]{};
                GetModuleFileNameA(hm, full, MAX_PATH);
                const char* slash = strrchr(full, '\\');
                strncpy_s(me.name, slash ? (slash + 1) : full, _TRUNCATE);
                LoadModuleExports(me);
                g_mods.push_back(std::move(me));
                midx = static_cast<int>(g_mods.size()) - 1;
            }
            FreeLibrary(hm);
        }
    }
    if (midx < 0) return "<unknown/JIT>";

    const ModEntry& me = g_mods[midx];
    uint32_t rva = static_cast<uint32_t>(addr - me.base);
    if (!me.exports.empty()) {
        size_t lo = 0, hi = me.exports.size();
        while (lo < hi) {
            size_t mid = lo + ((hi - lo) >> 1);
            if (me.exports[mid].rva <= rva) lo = mid + 1;
            else hi = mid;
        }
        if (lo > 0 && (rva - me.exports[lo - 1].rva) < 0x4000u) {
            return std::string(me.name) + "!" + me.exports[lo - 1].name;
        }
    }
    return std::string(me.name);
}

bool CopyStackSafe(uintptr_t rsp, uint64_t* out_buf, size_t max_qwords, size_t& out_count) {
    out_count = 0;
    if (rsp < 0x10000 || (rsp & 7u) != 0) return false;
    // Clamp strictly to the committed readable stack region via VirtualQuery (kernel syscall,
    // no user-mode Loader Lock) so we NEVER fault into SEH while the target thread is suspended.
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(rsp), &mbi, sizeof(mbi)) == 0) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if ((mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    constexpr DWORD kReadable = PAGE_READONLY | PAGE_READWRITE | PAGE_EXECUTE_READ |
                                PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_WRITECOPY;
    if ((mbi.Protect & kReadable) == 0) return false;
    uintptr_t region_end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    if (region_end <= rsp) return false;
    size_t avail_qwords = static_cast<size_t>(region_end - rsp) >> 3;
    if (avail_qwords == 0) return false;
    size_t to_copy = (avail_qwords < max_qwords) ? avail_qwords : max_qwords;
    __try {
        memcpy(out_buf, reinterpret_cast<const void*>(rsp), to_copy * sizeof(uint64_t));
        out_count = to_copy;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uint64_t FileTimeToU64(const FILETIME& ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | static_cast<uint64_t>(ft.dwLowDateTime);
}

uint64_t ReadThreadCpu100ns(HANDLE h) {
    FILETIME fc{}, fe{}, fk{}, fu{};
    if (!GetThreadTimes(h, &fc, &fe, &fk, &fu)) return 0;
    return FileTimeToU64(fk) + FileTimeToU64(fu);
}

void RefreshThreadList(uint64_t now_ms) {
    DWORD pid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;

    for (auto& t : g_threads) t.alive = false;

    THREADENTRY32 te{};
    te.dwSize = sizeof(te);
    if (Thread32First(snap, &te)) {
        do {
            if (te.th32OwnerProcessID != pid) continue;
            DWORD tid = te.th32ThreadID;
            if (tid == g_sampler_tid) continue;

            bool found = false;
            for (auto& t : g_threads) {
                if (t.tid == tid) { t.alive = true; found = true; break; }
            }
            if (!found) {
                HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
                if (h) {
                    TrackedThread nt{};
                    nt.tid = tid;
                    nt.handle = h;
                    nt.is_main = (tid == g_main_tid);
                    uint64_t c = ReadThreadCpu100ns(h);
                    nt.start_cpu100ns = c;
                    nt.last_cpu100ns  = c;
                    nt.last_active_ms = now_ms;
                    nt.alive = true;
                    g_threads.push_back(nt);
                }
            }
        } while (Thread32Next(snap, &te));
    }
    CloseHandle(snap);

    for (auto& t : g_threads) {
        if (!t.alive && t.handle) {
            CloseHandle(t.handle);
            t.handle = nullptr;
        }
    }
}

void DumpBucket(FILE* f, const char* title, const BucketData& bd) {
    double wall_s = static_cast<double>(bd.wall_us) * 1e-6;
    double wall_nz = (wall_s > 0.001) ? wall_s : 1.0;
    fprintf(f, "====================================================================================================\n");
    fprintf(f, "  %s\n", title);
    fprintf(f, "====================================================================================================\n");
    fprintf(f, "  Samples    : %llu | Sampled Thread-Time: %.2f s\n",
            static_cast<unsigned long long>(bd.samples), wall_s);
    fprintf(f, "  Self Split : eu4.exe = %.2f s (%.1f%%) | External DLLs / Kernel = %.2f s (%.1f%%)\n",
            static_cast<double>(bd.eu4_self_us) * 1e-6, 100.0 * (static_cast<double>(bd.eu4_self_us) * 1e-6) / wall_nz,
            static_cast<double>(bd.ext_self_us) * 1e-6, 100.0 * (static_cast<double>(bd.ext_self_us) * 1e-6) / wall_nz);

    // [A] External Symbols (Self)
    std::vector<std::pair<std::string, uint64_t>> syms(bd.self_sym_us.begin(), bd.self_sym_us.end());
    std::sort(syms.begin(), syms.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    if (!syms.empty()) {
        fprintf(f, "\n  [A] Top-20 External Symbols (Self Time):\n");
        size_t lim = (syms.size() < 20) ? syms.size() : 20;
        for (size_t i = 0; i < lim; ++i) {
            double s = static_cast<double>(syms[i].second) * 1e-6;
            fprintf(f, "    #%-2zu %-44s : %7.2f s (%5.1f%%)\n", i + 1, syms[i].first.c_str(), s, 100.0 * s / wall_nz);
        }
    }

    // [B] Top-30 Self Functions in eu4.exe
    std::vector<std::pair<uint32_t, uint64_t>> self_fns(bd.self_eu4_us.begin(), bd.self_eu4_us.end());
    std::sort(self_fns.begin(), self_fns.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    fprintf(f, "\n  [B] Top-30 Self Functions in eu4.exe (Exclusive Time):\n");
    size_t slim = (self_fns.size() < 30) ? self_fns.size() : 30;
    for (size_t i = 0; i < slim; ++i) {
        double s = static_cast<double>(self_fns[i].second) * 1e-6;
        fprintf(f, "    #%-2zu eu4+0x%07X : %7.2f s (%5.1f%%)\n", i + 1, self_fns[i].first, s, 100.0 * s / wall_nz);
    }

    // [C] Top-40 Inclusive Functions in eu4.exe
    std::vector<std::pair<uint32_t, uint64_t>> incl_fns(bd.incl_eu4_us.begin(), bd.incl_eu4_us.end());
    std::sort(incl_fns.begin(), incl_fns.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    fprintf(f, "\n  [C] Top-40 Inclusive Functions in eu4.exe (On Call Stack):\n");
    size_t ilim = (incl_fns.size() < 40) ? incl_fns.size() : 40;
    for (size_t i = 0; i < ilim; ++i) {
        double s = static_cast<double>(incl_fns[i].second) * 1e-6;
        double self_s = 0.0;
        auto it = bd.self_eu4_us.find(incl_fns[i].first);
        if (it != bd.self_eu4_us.end()) self_s = static_cast<double>(it->second) * 1e-6;
        fprintf(f, "    #%-2zu eu4+0x%07X : %7.2f s (%5.1f%%)  [self: %6.2f s]\n",
                i + 1, incl_fns[i].first, s, 100.0 * s / wall_nz, self_s);
    }

    // [D] Top-25 External Callers
    std::vector<std::pair<std::string, uint64_t>> callers(bd.ext_caller_us.begin(), bd.ext_caller_us.end());
    std::sort(callers.begin(), callers.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    if (!callers.empty()) {
        fprintf(f, "\n  [D] Top-25 eu4.exe Callers Spending Time in External DLLs / Kernel:\n");
        size_t elim = (callers.size() < 25) ? callers.size() : 25;
        for (size_t i = 0; i < elim; ++i) {
            double s = static_cast<double>(callers[i].second) * 1e-6;
            fprintf(f, "    #%-2zu %-56s : %7.2f s (%5.1f%%)\n", i + 1, callers[i].first.c_str(), s, 100.0 * s / wall_nz);
        }
    }
    fprintf(f, "\n");
}

void WriteReportLocked() {
    if (!g_report_path[0]) return;
    FILE* f = nullptr;
    if (fopen_s(&f, g_report_path, "wb") != 0 || !f) return;

    fprintf(f, "====================================================================================================\n");
    fprintf(f, "  EU4 1.37.5.0 ALL-THREAD STARTUP & SAVE-LOAD X-RAY PROFILER (~500 Hz + PE Export Symbol Resolver)\n");
    fprintf(f, "====================================================================================================\n");
    fprintf(f, "  PE .pdata functions indexed : %zu | Tracked threads: %zu\n\n", g_pdata.size(), g_threads.size());

    // Thread CPU breakdown table
    std::vector<TrackedThread> tsnap = g_threads;
    std::sort(tsnap.begin(), tsnap.end(), [](const auto& a, const auto& b) {
        return a.delta_cpu100ns > b.delta_cpu100ns;
    });
    fprintf(f, "=== THREAD CPU SUMMARY (Phase 0 Startup) ===\n");
    size_t tlim = (tsnap.size() < 20) ? tsnap.size() : 20;
    for (size_t i = 0; i < tlim; ++i) {
        double cpu_s = static_cast<double>(tsnap[i].delta_cpu100ns) * 1e-7;
        fprintf(f, "  #%-2zu TID=%-6lu %-10s : CPU=%7.2f s | Samples=%llu\n",
                i + 1, static_cast<unsigned long>(tsnap[i].tid),
                tsnap[i].is_main ? "[MAIN]" : "[WORKER]",
                cpu_s, static_cast<unsigned long long>(tsnap[i].samples));
    }
    fprintf(f, "\n");

    DumpBucket(f, "PHASE 0B: WORKER THREADS (LoadingThread + TBB) DURING STARTUP  <-- THE 52s TARGET!", g_buckets[1]);
    DumpBucket(f, "PHASE 0A: MAIN THREAD DURING STARTUP", g_buckets[0]);
    DumpBucket(f, "PHASE 1: MAIN MENU + SAVE LOAD (All Active Threads)", g_buckets[2]);
    fclose(f);
}

void SampleOneThread(TrackedThread& tt, uint64_t dt_us, BucketData& bd,
                     uint64_t* stack_buf, uint32_t* seen_fns) {
    if (!tt.handle) return;
    CONTEXT ctx{};
    ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    size_t stack_qwords = 0;
    bool got_ctx = false;

    DWORD sc = SuspendThread(tt.handle);
    if (sc != static_cast<DWORD>(-1)) {
        if (GetThreadContext(tt.handle, &ctx)) {
            got_ctx = true;
            CopyStackSafe(ctx.Rsp, stack_buf, 512, stack_qwords);
        }
        ResumeThread(tt.handle);
    }
    if (!got_ctx) return;

    ++tt.samples;

    uintptr_t rip = ctx.Rip;
    bool in_eu4 = (rip >= g_eu4_base && rip < g_eu4_end);
    uint32_t self_rva = in_eu4 ? LookupEu4FuncRva(static_cast<uint32_t>(rip - g_eu4_base)) : 0u;
    std::string ext_sym = in_eu4 ? std::string() : ResolveExternalSymbol(rip);

    uint32_t seen_n = 0;
    uint32_t first_eu4_caller = 0u;
    if (in_eu4) {
        seen_fns[seen_n++] = self_rva;
    }
    for (size_t i = 0; i < stack_qwords && seen_n < 64u; ++i) {
        uintptr_t cand = stack_buf[i];
        if (!IsLikelyCallReturn(cand)) continue;
        uint32_t fn = LookupEu4FuncRva(static_cast<uint32_t>((cand - 1u) - g_eu4_base));
        if (first_eu4_caller == 0u) first_eu4_caller = fn;
        bool dup = false;
        for (uint32_t j = 0; j < seen_n; ++j) {
            if (seen_fns[j] == fn) { dup = true; break; }
        }
        if (!dup) seen_fns[seen_n++] = fn;
    }

    AcquireSRWLockExclusive(&g_data_lock);
    ++bd.samples;
    bd.wall_us += dt_us;
    if (in_eu4) {
        bd.eu4_self_us += dt_us;
        bd.self_eu4_us[self_rva] += dt_us;
    } else {
        bd.ext_self_us += dt_us;
        bd.self_sym_us[ext_sym] += dt_us;
        char cbuf[256];
        _snprintf_s(cbuf, sizeof(cbuf), _TRUNCATE, "eu4+0x%07X -> %s", first_eu4_caller, ext_sym.c_str());
        bd.ext_caller_us[cbuf] += dt_us;
    }
    for (uint32_t j = 0; j < seen_n; ++j) {
        bd.incl_eu4_us[seen_fns[j]] += dt_us;
    }
    ReleaseSRWLockExclusive(&g_data_lock);
}

DWORD WINAPI SamplerThreadProc(LPVOID) {
    g_sampler_tid = GetCurrentThreadId();
    Sleep(100);

    HANDLE hTimer = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002u, TIMER_ALL_ACCESS);
    LARGE_INTEGER due{};
    due.QuadPart = -25000LL; // 2.5 ms (~400 Hz)

    LARGE_INTEGER prev_qpc{};
    QueryPerformanceCounter(&prev_qpc);
    uint64_t last_enum_ms = 0;
    uint64_t last_auto_flush_ms = 0;

    uint64_t stack_buf[512]{};
    uint32_t seen_fns[64]{};

    while (!g_stop.load(std::memory_order_acquire)) {
        if (hTimer) {
            SetWaitableTimer(hTimer, &due, 0, nullptr, nullptr, FALSE);
            WaitForSingleObject(hTimer, 10);
        } else {
            Sleep(2);
        }

        if (g_flush_req.exchange(0, std::memory_order_acq_rel) != 0) {
            AcquireSRWLockExclusive(&g_data_lock);
            WriteReportLocked();
            ReleaseSRWLockExclusive(&g_data_lock);
        }

        uint32_t ph = g_phase.load(std::memory_order_acquire);
        if (ph >= 2u) {
            Sleep(100);
            continue;
        }

        LARGE_INTEGER now_qpc{};
        QueryPerformanceCounter(&now_qpc);
        uint64_t dt_us = static_cast<uint64_t>(static_cast<double>(now_qpc.QuadPart - prev_qpc.QuadPart) * g_qpc_to_us);
        uint64_t now_ms = static_cast<uint64_t>(static_cast<double>(now_qpc.QuadPart - g_init_qpc) * g_qpc_to_us * 0.001);
        prev_qpc = now_qpc;
        if (dt_us == 0 || dt_us > 500000ULL) continue;

        if (now_ms >= last_auto_flush_ms + 5000ULL) {
            AcquireSRWLockExclusive(&g_data_lock);
            WriteReportLocked();
            ReleaseSRWLockExclusive(&g_data_lock);
            last_auto_flush_ms = now_ms;
        }

        if (now_ms >= last_enum_ms + 250ULL || g_threads.empty()) {
            RefreshThreadList(now_ms);
            last_enum_ms = now_ms;
        }

        // Update CPU counters and find the #1 worker thread (e.g., LoadingThread)
        int top_worker_idx = -1;
        uint64_t top_worker_cpu = 0;
        for (int i = 0; i < static_cast<int>(g_threads.size()); ++i) {
            auto& tt = g_threads[i];
            if (!tt.handle) continue;
            uint64_t cur = ReadThreadCpu100ns(tt.handle);
            if (cur > tt.last_cpu100ns) {
                uint64_t d = cur - tt.last_cpu100ns;
                tt.total_cpu100ns += d;
                if (ph == 0u) tt.delta_cpu100ns += d;
                tt.last_cpu100ns = cur;
                tt.last_active_ms = now_ms;
            }
            if (!tt.is_main && tt.total_cpu100ns > top_worker_cpu) {
                top_worker_cpu = tt.total_cpu100ns;
                top_worker_idx = i;
            }
        }

        for (int i = 0; i < static_cast<int>(g_threads.size()); ++i) {
            auto& tt = g_threads[i];
            if (!tt.handle) continue;
            bool should_sample = false;
            if (tt.is_main) {
                should_sample = true;
            } else if (i == top_worker_idx && top_worker_cpu >= 200000ULL) {
                // Always sample the top worker thread (>=20ms CPU), even while blocked on disk I/O!
                should_sample = true;
            } else if (now_ms <= tt.last_active_ms + 300ULL && tt.total_cpu100ns >= 100000ULL) {
                // Also sample any other recently CPU-active worker thread (e.g., TBB parallel workers)
                should_sample = true;
            }
            if (!should_sample) continue;

            BucketData& bd = (ph == 0u) ? (tt.is_main ? g_buckets[0] : g_buckets[1]) : g_buckets[2];
            SampleOneThread(tt, dt_us, bd, stack_buf, seen_fns);
        }
    }

    AcquireSRWLockExclusive(&g_data_lock);
    WriteReportLocked();
    ReleaseSRWLockExclusive(&g_data_lock);

    for (auto& t : g_threads) {
        if (t.handle) { CloseHandle(t.handle); t.handle = nullptr; }
    }
    if (hTimer) CloseHandle(hTimer);
    return 0;
}

} // namespace

bool InitStartupXRay(uintptr_t eu4_base, const char* report_path, const char* log_path) {
    if (g_active.load(std::memory_order_acquire)) return true;
    if (report_path) strncpy_s(g_report_path, report_path, _TRUNCATE);
    if (log_path)    strncpy_s(g_log_path, log_path, _TRUNCATE);

    // Pin our own DLL while the diagnostic sampler thread is alive so FreeLibrary cannot unmap code under it.
    HMODULE self_mod = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                       reinterpret_cast<LPCSTR>(&InitStartupXRay), &self_mod);

    LARGE_INTEGER freq{}, q0{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&q0);
    g_qpc_to_us = freq.QuadPart ? (1000000.0 / static_cast<double>(freq.QuadPart)) : 0.0;
    g_init_qpc  = q0.QuadPart;
    g_main_tid  = GetCurrentThreadId();

    ParseEu4PeMetadata(eu4_base);

    g_stop.store(false, std::memory_order_release);
    g_phase.store(0u, std::memory_order_release);
    g_active.store(true, std::memory_order_release);

    g_sampler_thread = CreateThread(nullptr, 0, &SamplerThreadProc, nullptr, 0, nullptr);
    if (!g_sampler_thread) {
        g_active.store(false, std::memory_order_release);
        return false;
    }

    char buf[700];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE,
                "  [StartupXRay] Active (All-Thread ~400Hz + PE Export Resolver, %zu fns) -> %s",
                g_pdata.size(), g_report_path);
    AppendLog(buf);
    return true;
}

void OnStaticMapBuilt() {
    if (!g_active.load(std::memory_order_acquire)) return;
    uint32_t prev = g_phase.fetch_add(1u, std::memory_order_acq_rel);
    if (prev <= 1u) {
        g_flush_req.store(1u, std::memory_order_release);
    }
}

void ShutdownStartupXRay(bool /*process_terminating*/) {
    // Called from DllMain(DLL_PROCESS_DETACH) under OS Loader Lock:
    // NEVER WaitForSingleObject or run STL/fopen_s here (would deadlock).
    // The sampler thread flushes on every phase transition, every 5s, and on g_stop exit.
    if (!g_active.exchange(false, std::memory_order_acq_rel)) return;
    g_stop.store(true, std::memory_order_release);
}

} // namespace eu4_startup_xray
