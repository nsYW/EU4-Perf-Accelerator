#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#include "compat_shield.h"
#include "eu4_rvas.h"
#include <cstdio>
#include <cstring>

namespace eu4_compat {

std::atomic<uint32_t> g_dll_load_epoch{1};
std::atomic<bool>     g_foreign_lexer_hooked{false};
std::atomic<bool>     g_foreign_qstr_hooked{false};
std::atomic<bool>     g_foreign_loc_hooked{false};
std::atomic<bool>     g_foreign_heap_hooked{false};

namespace {

uintptr_t g_eu4_base  = 0;
uintptr_t g_eu4_end   = 0;
uintptr_t g_self_base = 0;
uintptr_t g_self_end  = 0;

constexpr uint32_t kMaxSelfRanges = 8;
struct CodeRange { uintptr_t beg; uintptr_t end; };
CodeRange             g_self_ranges[kMaxSelfRanges]{};
std::atomic<uint32_t> g_self_range_cnt{0};

char  g_foreign_summary[256] = "none";
void* g_ldr_cookie           = nullptr;

// Undocumented-but-stable WinVista+ ntdll DLL notification types
struct UnicodeStringLocal {
    USHORT Length;
    USHORT MaximumLength;
    PWSTR  Buffer;
};
struct LdrDllLoadedData {
    ULONG                     Flags;
    const UnicodeStringLocal* FullDllName;
    const UnicodeStringLocal* BaseDllName;
    PVOID                     DllBase;
    ULONG                     SizeOfImage;
};
union LdrDllNotificationData {
    LdrDllLoadedData Loaded;
    LdrDllLoadedData Unloaded;
};
using FnLdrCallback = VOID(CALLBACK*)(ULONG NotificationReason, const LdrDllNotificationData* NotificationData, PVOID Context);
using FnLdrRegister = LONG(NTAPI*)(ULONG Flags, FnLdrCallback NotificationFunction, PVOID Context, PVOID* Cookie);
using FnLdrUnregister = LONG(NTAPI*)(PVOID Cookie);

void CALLBACK OnLdrDllNotification(ULONG reason, const LdrDllNotificationData*, PVOID) {
    if (reason == 1 /* LDR_DLL_NOTIFICATION_REASON_LOADED */) {
        g_dll_load_epoch.fetch_add(1, std::memory_order_release);
    }
}

bool GetImageBounds(uintptr_t base, uintptr_t& out_end, uint32_t* out_ts = nullptr) {
    if (!base) return false;
    __try {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
        out_end = base + nt->OptionalHeader.SizeOfImage;
        if (out_ts) *out_ts = nt->FileHeader.TimeDateStamp;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool IsSelfAddress(uintptr_t addr) {
    if (g_self_base && addr >= g_self_base && addr < g_self_end) return true;
    uint32_t n = g_self_range_cnt.load(std::memory_order_acquire);
    for (uint32_t i = 0; i < n && i < kMaxSelfRanges; ++i) {
        if (addr >= g_self_ranges[i].beg && addr < g_self_ranges[i].end) return true;
    }
    return false;
}

bool SafeReadBytes(uintptr_t addr, uint8_t* dst, size_t n) {
    __try {
        memcpy(dst, reinterpret_cast<const void*>(addr), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadU64(uintptr_t addr, uint64_t& out) {
    __try {
        out = *reinterpret_cast<const uint64_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void ExtractBaseName(const char* full_path, char* out, size_t cap) {
    const char* slash = strrchr(full_path, '\\');
    const char* base  = slash ? (slash + 1) : full_path;
    strncpy_s(out, cap, base, _TRUNCATE);
}

bool ContainsAsciiICase(const char* hay, const char* needle) {
    if (!hay || !needle || !needle[0]) return false;
    size_t nlen = strlen(needle);
    for (const char* p = hay; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i]) {
            char a = p[i];
            char b = needle[i];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a + 32);
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b + 32);
            if (a != b) break;
            ++i;
        }
        if (i == nlen) return true;
    }
    return false;
}

void ScanLoadedModules() {
    HMODULE mods[512]{};
    DWORD needed = 0;
    if (!EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &needed)) return;
    DWORD count = needed / sizeof(HMODULE);
    if (count > 512) count = 512;

    static const char* kNotablePatterns[] = {
        "unicode", "chinese", "cn_patch", "52", "han", "translation",
        "reshade", "specialk", "rtss", "d3d9", "dinput8", "dxgi", "imgui", "hook"
    };

    g_foreign_summary[0] = '\0';
    size_t pos = 0;
    for (DWORD i = 0; i < count; ++i) {
        uintptr_t mb = reinterpret_cast<uintptr_t>(mods[i]);
        if (mb == g_eu4_base || mb == g_self_base) continue;
        char full[MAX_PATH] = {};
        if (!GetModuleFileNameA(mods[i], full, MAX_PATH)) continue;
        // Skip Windows system directory DLLs
        if (ContainsAsciiICase(full, "\\windows\\system32\\") ||
            ContainsAsciiICase(full, "\\windows\\winsxs\\")) {
            continue;
        }
        char base[128] = {};
        ExtractBaseName(full, base, sizeof(base));
        bool notable = false;
        for (const char* pat : kNotablePatterns) {
            if (ContainsAsciiICase(base, pat)) { notable = true; break; }
        }
        if (notable) {
            if (pos > 0 && pos + 2 < sizeof(g_foreign_summary)) {
                g_foreign_summary[pos++] = ',';
                g_foreign_summary[pos++] = ' ';
            }
            size_t blen = strlen(base);
            if (pos + blen + 1 < sizeof(g_foreign_summary)) {
                memcpy(g_foreign_summary + pos, base, blen);
                pos += blen;
                g_foreign_summary[pos] = '\0';
            }
        }
    }
    if (pos == 0) {
        strncpy_s(g_foreign_summary, "none", _TRUNCATE);
    }
}

} // namespace

SRWLOCK g_self_range_lock = SRWLOCK_INIT;

void RegisterSelfCodeRange(uintptr_t base, size_t size) {
    if (!base || size == 0) return;
    AcquireSRWLockExclusive(&g_self_range_lock);
    uint32_t idx = g_self_range_cnt.load(std::memory_order_relaxed);
    if (idx < kMaxSelfRanges) {
        g_self_ranges[idx].beg = base;
        g_self_ranges[idx].end = base + size;
        g_self_range_cnt.store(idx + 1, std::memory_order_release);
    }
    ReleaseSRWLockExclusive(&g_self_range_lock);
}

TargetInspection InspectTargetOwnership(uintptr_t target_addr, uintptr_t eu4_base) {
    TargetInspection res{};
    uint8_t b[16]{};
    if (!target_addr || !SafeReadBytes(target_addr, b, sizeof(b))) {
        res.kind = OwnerKind::Unreadable;
        return res;
    }
    res.opcode = b[0];

    uintptr_t dst = 0;
    bool is_jump = false;

    if (b[0] == 0xE9) {
        int32_t rel = 0;
        memcpy(&rel, b + 1, 4);
        dst = static_cast<uintptr_t>(static_cast<intptr_t>(target_addr + 5) + rel);
        is_jump = true;
    } else if (b[0] == 0xEB) {
        int8_t rel = static_cast<int8_t>(b[1]);
        dst = static_cast<uintptr_t>(static_cast<intptr_t>(target_addr + 2) + rel);
        is_jump = true;
    } else if (b[0] == 0xFF && b[1] == 0x25) {
        int32_t disp = 0;
        memcpy(&disp, b + 2, 4);
        uintptr_t ptr_addr = static_cast<uintptr_t>(static_cast<intptr_t>(target_addr + 6) + disp);
        uint64_t val = 0;
        if (SafeReadU64(ptr_addr, val)) {
            dst = static_cast<uintptr_t>(val);
            is_jump = true;
        }
    } else if (b[0] == 0x48 && b[1] == 0xB8 && b[10] == 0xFF && b[11] == 0xE0) {
        uint64_t val = 0;
        memcpy(&val, b + 2, 8);
        dst = static_cast<uintptr_t>(val);
        is_jump = true;
    } else if (b[0] == 0x49 && b[1] == 0xBB && b[10] == 0x41 && b[11] == 0xFF && b[12] == 0xE3) {
        uint64_t val = 0;
        memcpy(&val, b + 2, 8);
        dst = static_cast<uintptr_t>(val);
        is_jump = true;
    } else if (b[0] == 0x68 && b[5] == 0xC7 && b[6] == 0x44 && b[7] == 0x24 && b[8] == 0x04 && b[13] == 0xC3) {
        uint32_t lo = 0, hi = 0;
        memcpy(&lo, b + 1, 4);
        memcpy(&hi, b + 9, 4);
        dst = (static_cast<uintptr_t>(hi) << 32) | lo;
        is_jump = true;
    }

    if (!is_jump) {
        res.kind = OwnerKind::Clean;
        return res;
    }

    res.jump_target = dst;

    if (IsSelfAddress(dst)) {
        res.kind = OwnerKind::SelfHook;
        strncpy_s(res.owner_mod, "eu4_perf_accel.dll", _TRUNCATE);
        return res;
    }

    // Follow 1-hop relay thunk (e.g., MinHook/Detours relay inside a ±2GB near page -> actual DLL)
    uintptr_t final_dst = dst;
    uint8_t b2[16]{};
    if (SafeReadBytes(dst, b2, sizeof(b2))) {
        if (b2[0] == 0xFF && b2[1] == 0x25) {
            int32_t disp = 0;
            memcpy(&disp, b2 + 2, 4);
            uint64_t val = 0;
            if (SafeReadU64(static_cast<uintptr_t>(static_cast<intptr_t>(dst + 6) + disp), val)) {
                final_dst = static_cast<uintptr_t>(val);
            }
        } else if (b2[0] == 0xE9) {
            int32_t rel = 0;
            memcpy(&rel, b2 + 1, 4);
            final_dst = static_cast<uintptr_t>(static_cast<intptr_t>(dst + 5) + rel);
        } else if (b2[0] == 0x48 && b2[1] == 0xB8 && b2[10] == 0xFF && b2[11] == 0xE0) {
            uint64_t val = 0;
            memcpy(&val, b2 + 2, 8);
            final_dst = static_cast<uintptr_t>(val);
        }
    }

    if (IsSelfAddress(final_dst)) {
        res.kind = OwnerKind::SelfHook;
        strncpy_s(res.owner_mod, "eu4_perf_accel.dll", _TRUNCATE);
        return res;
    }

    // If jump stays strictly inside eu4.exe itself, treat as clean internal branch
    uintptr_t eu4_end = g_eu4_end;
    if (eu4_base && eu4_end > eu4_base && final_dst >= eu4_base && final_dst < eu4_end) {
        res.kind = OwnerKind::Clean;
        return res;
    }

    HMODULE hOwner = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(final_dst), &hOwner) && hOwner) {
        char full[MAX_PATH] = {};
        if (GetModuleFileNameA(hOwner, full, MAX_PATH)) {
            ExtractBaseName(full, res.owner_mod, sizeof(res.owner_mod));
        } else {
            strncpy_s(res.owner_mod, "<unknown_module>", _TRUNCATE);
        }
        res.kind = OwnerKind::ForeignModule;
        res.jump_target = final_dst;
        return res;
    }

    res.kind = OwnerKind::ForeignAnonymous;
    strncpy_s(res.owner_mod, "<anonymous_hook>", _TRUNCATE);
    res.jump_target = final_dst;
    return res;
}

bool ProbeForeignLexerHooks(uintptr_t eu4_base) {
    if (!eu4_base) return false;
    // CLexer::GetNextToken @ +0x170E700
    constexpr uintptr_t kRvaLexerGetNextToken = 0x170E700;
    auto ti_gnt = InspectTargetOwnership(eu4_base + kRvaLexerGetNextToken, eu4_base);
    bool gnt_foreign = (ti_gnt.kind == OwnerKind::ForeignModule || ti_gnt.kind == OwnerKind::ForeignAnonymous);
    if (gnt_foreign) {
        g_foreign_lexer_hooked.store(true, std::memory_order_release);
    }

    // CLexer::GetQuotedString @ +0x170DF00 (eu4::RVA_Fn_LexerQuotedStr; target of EU4-Unicode-Patch / 52cn)
    constexpr uintptr_t kRvaLexerGetQuotedString = 0x170DF00;
    auto ti_qstr = InspectTargetOwnership(eu4_base + kRvaLexerGetQuotedString, eu4_base);
    bool qstr_foreign = (ti_qstr.kind == OwnerKind::ForeignModule || ti_qstr.kind == OwnerKind::ForeignAnonymous);
    if (qstr_foreign) {
        g_foreign_qstr_hooked.store(true, std::memory_order_release);
    }

    return gnt_foreign || qstr_foreign;
}

PeIdentity InitCompatShield(uintptr_t eu4_base, uintptr_t self_base) {
    g_eu4_base  = eu4_base;
    g_self_base = self_base;

    PeIdentity id{};
    if (GetImageBounds(eu4_base, g_eu4_end, &id.timestamp)) {
        id.valid_pe      = true;
        id.size_of_image = static_cast<uint32_t>(g_eu4_end - eu4_base);
    }
    GetImageBounds(self_base, g_self_end, nullptr);

    // Dual-anchor sanity check (DailyUpdate + SetVariable prologues; tolerant if hooked)
    if (id.valid_pe && id.size_of_image > 0x2000000u) {
        uint8_t b1[8]{}, b2[8]{};
        bool r1 = SafeReadBytes(eu4_base + eu4::kHookDailyUpdate.rva, b1, 8);
        bool r2 = SafeReadBytes(eu4_base + eu4::kHookSetVariable.rva, b2, 8);
        bool m1 = r1 && (memcmp(b1, eu4::kHookDailyUpdate.prologue, 5) == 0 || b1[0] == 0xE9);
        bool m2 = r2 && (memcmp(b2, eu4::kHookSetVariable.prologue, 5) == 0 || b2[0] == 0xE9);
        id.anchors_ok = m1 && m2;
    }

    // Register LdrRegisterDllNotification for dynamic late-loaded DLL detection
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll && !g_ldr_cookie) {
        auto reg = reinterpret_cast<FnLdrRegister>(GetProcAddress(ntdll, "LdrRegisterDllNotification"));
        if (reg) {
            reg(0, &OnLdrDllNotification, nullptr, &g_ldr_cookie);
        }
    }

    ScanLoadedModules();
    ProbeForeignLexerHooks(eu4_base);

    sprintf_s(id.summary,
              "PE(img=0x%X, ts=0x%08X, anchors=%d) | foreign_dlls=[%s] | lexer_hooked=%d, qstr_hooked=%d",
              id.size_of_image, id.timestamp, id.anchors_ok ? 1 : 0,
              g_foreign_summary,
              g_foreign_lexer_hooked.load(std::memory_order_relaxed) ? 1 : 0,
              g_foreign_qstr_hooked.load(std::memory_order_relaxed) ? 1 : 0);
    return id;
}

void ShutdownCompatShield(bool process_terminating) {
    if (process_terminating) return;
    if (g_ldr_cookie) {
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (ntdll) {
            auto unreg = reinterpret_cast<FnLdrUnregister>(GetProcAddress(ntdll, "LdrUnregisterDllNotification"));
            if (unreg) {
                unreg(g_ldr_cookie);
            }
        }
        g_ldr_cookie = nullptr;
    }
}

const char* GetDetectedForeignModsSummary() {
    return g_foreign_summary;
}

} // namespace eu4_compat
