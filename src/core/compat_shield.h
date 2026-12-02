#pragma once
#include <cstdint>
#include <atomic>

namespace eu4_compat {

enum class OwnerKind : uint8_t {
    Clean = 0,          // Original unhooked EU4 bytes (or unrecognized non-jump bytes)
    SelfHook,           // Jump targets our own DLL or our near trampoline pool
    ForeignModule,      // Jump targets another loaded DLL (e.g., EU4-Unicode-Patch / 52cn / d3d9)
    ForeignAnonymous,   // Jump targets dynamically allocated memory outside any known module
    Unreadable,         // Target address could not be safely read
};

struct TargetInspection {
    OwnerKind kind         = OwnerKind::Clean;
    uintptr_t jump_target  = 0;
    uint8_t   opcode       = 0;
    char      owner_mod[128] = {};
};

struct PeIdentity {
    bool     valid_pe       = false;
    uint32_t size_of_image  = 0;
    uint32_t timestamp      = 0;
    bool     anchors_ok     = false;
    char     summary[256]   = {};
};

// Monotonic counter bumped whenever LdrRegisterDllNotification observes a new DLL load.
extern std::atomic<uint32_t> g_dll_load_epoch;

extern std::atomic<bool> g_foreign_lexer_hooked;
extern std::atomic<bool> g_foreign_qstr_hooked;
extern std::atomic<bool> g_foreign_loc_hooked;
extern std::atomic<bool> g_foreign_heap_hooked;

// Initialize CompatShield: records self/eu4 image bounds, checks PE identity,
PeIdentity InitCompatShield(uintptr_t eu4_base, uintptr_t self_base);

void ShutdownCompatShield(bool process_terminating);

void RegisterSelfCodeRange(uintptr_t base, size_t size);

TargetInspection InspectTargetOwnership(uintptr_t target_addr, uintptr_t eu4_base);

// Probes EU4 parser/lexer entrypoints (0x170E700, 0x170DF00) for foreign .text detours.
bool ProbeForeignLexerHooks(uintptr_t eu4_base);

const char* GetDetectedForeignModsSummary();

} // namespace eu4_compat
