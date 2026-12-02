#pragma once
#include <cstdint>

namespace eu4_calcmod {

struct CalcModAccelConfig {
    bool enabled         = true;
    bool fast_slot4_ai   = true;  // Zero-alloc AI patriarch authority modifier direct accumulate
    bool fast_slot7_ai   = true;  // Zero-alloc AI timed country modifiers direct accumulate
    bool fast_slot17     = true;  // Cached 22-DLC bitmask + prefetched country modifier list
    bool fast_slot18_ai  = true;  // Zero-alloc/zero-tooltip AI estates & privileges direct accumulate
    bool fast_slot28_ai  = true;  // Zero-alloc AI tech ahead-of-time & idea groups direct accumulate
    bool fast_slot38     = true;  // Software-prefetched empty-skipping owned province loop (peace + at-war)
    bool fast_slot48_ai  = true;  // Power projection zero early-skip + direct scale for AI
    bool fast_slot80     = true;  // Inverted trading-in trade goods scan (skip zero entries first)
    bool fast_slot82_ai  = true;  // Army professionalism zero-alloc/zero-scope fast path for AI (all triggerless tiers)
    bool fast_slot111      = true;  // Empty-subjects 3-insn early-skip (AI + Human)
    bool v4_daily_monthly  = true;  // Gate ProvCalc36 S12, S15, S21, S22 hooks
    bool profile_120       = false; // Live __rdtsc() profiling across all 120 CalcMod_Pass2 slots
    bool verify_mode     = false; // Shadow-verify fast slots against vanilla bit-for-bit
    char log_path[512]   = {};
};

struct CalcModSlotStat {
    uint32_t slot_idx;
    uintptr_t rva;
    uint64_t rdtsc_sum;
};

struct CalcModAccelStats {
    uint64_t pass2_calls           = 0;
    uint64_t slot4_fast_calls      = 0;
    uint64_t slot7_fast_calls      = 0;
    uint64_t slot17_fast_calls     = 0;
    uint64_t slot18_fast_calls     = 0;
    uint64_t slot28_fast_calls     = 0;
    uint64_t slot38_fast_calls     = 0;
    uint64_t slot38_atwar_calls    = 0;
    uint64_t slot48_fast_calls     = 0;
    uint64_t slot80_fast_calls     = 0;
    uint64_t slot82_fast_calls     = 0;
    uint64_t slot111_fast_calls    = 0;
    uint64_t slot18_hidden_hits    = 0;
    uint64_t verify_mismatches     = 0;
    bool     profile_120_active    = false;
};

bool InitCalcModAccel(uintptr_t eu4_base, const CalcModAccelConfig& cfg);
void ShutdownCalcModAccel(bool process_terminating = false);
void NotifyCalcModDayTick();
CalcModAccelStats GetCalcModAccelStats();

uint32_t GetTopCalcModSlots(CalcModSlotStat* out_top, uint32_t max_entries);

} // namespace eu4_calcmod
