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
    char     summary[192]   = {};
};

// Monotonic counter bumped whenever LdrRegisterDllNotification observes a new DLL load.
extern std::atomic<uint32_t> g_dll_load_epoch;

// Non-fatal per-subsystem coexistence flags (automatically set when foreign hooks are detected).
extern std::atomic<bool> g_foreign_lexer_hooked;
extern std::atomic<bool> g_foreign_qstr_hooked;
extern std::atomic<bool> g_foreign_loc_hooked;
extern std::atomic<bool> g_foreign_heap_hooked;

// Initialize CompatShield: records self/eu4 image bounds, checks PE identity,
// registers LdrRegisterDllNotification, and scans currently loaded modules.
PeIdentity InitCompatShield(uintptr_t eu4_base, uintptr_t self_base);

// Unregisters LdrRegisterDllNotification (skip when process_terminating == true).
void ShutdownCompatShield(bool process_terminating);

// Register our near-trampoline pool range so InspectTargetOwnership recognizes our own hooks.
void RegisterSelfCodeRange(uintptr_t base, size_t size);

// Inspect a target function address to see if it starts with a jump/detour and who owns the destination.
TargetInspection InspectTargetOwnership(uintptr_t target_addr, uintptr_t eu4_base);

// Probes EU4 parser/lexer entrypoints (0x170E700, 0x170DF00) for foreign .text detours.
// Returns true if a foreign hook is currently installed on CLexer::GetNextToken or GetQuotedString.
bool ProbeForeignLexerHooks(uintptr_t eu4_base);

// Returns a short comma-separated list of detected notable third-party/coexistence DLLs (if any).
const char* GetDetectedForeignModsSummary();

} // namespace eu4_compat
