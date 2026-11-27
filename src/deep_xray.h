#pragma once
#include <cstdint>

namespace eu4_xray {

enum SimPhase : uint8_t {
    PHASE_STARTUP = 0,
    PHASE_JAN2    = 1,
    PHASE_FEB1    = 2,
    PHASE_MONTH1  = 3,
    PHASE_MONTH2  = 4,
    PHASE_NORMAL  = 5,
    PHASE_COUNT   = 6
};

enum CalcModKind : uint8_t {
    CMK_OTHER   = 0,
    CMK_ESTATE  = 1, // estates.cpp:1278
    CMK_ADDMOD  = 2, // country.cpp:20214
    CMK_REMMOD  = 3, // country.cpp:20135
    CMK_COUNT   = 4
};

enum FlagSrc : uint8_t {
    FSRC_DETOUR_PROV = 0,
    FSRC_DETOUR_CTRY = 1,
    FSRC_JIT_PROV    = 2,
    FSRC_JIT_CTRY    = 3,
    FSRC_MT_LOOP     = 4,
    FSRC_COUNT       = 5
};

bool InitDeepXRay(uintptr_t eu4_base, const char* report_path, const char* log_path, double qpc_to_ms);
void ShutdownDeepXRay();
void WriteDeepXRayReport();
extern bool g_xray_active;
__forceinline bool IsDeepXRayEnabled() { return g_xray_active; }

// Phase & thread context
void OnDailyUpdateBegin(SimPhase phase, int64_t qpc_now, uint64_t tsc_now);
void OnDailyUpdateEnd(SimPhase phase, int64_t qpc_dt, uint64_t tsc_dt);
void NoteSimThread();
SimPhase GetCurrentPhase();

// JIT & Script exclusive/inclusive timing hooks
void OnBlockEnter();
void OnBlockExit(uint64_t total_tsc, bool is_jit);
void RecordNativeChild(uintptr_t vtbl_rva, uint64_t dt_tsc, uint64_t ensure_tsc);
void RecordNativeTrig(uintptr_t vtbl_rva, uint64_t dt_tsc);
void RecordFallbackChild(uintptr_t vtbl_rva, uint64_t dt_tsc);
void RecordLogicTrig(uint64_t total_tsc, bool is_jit);

// CountryCalcMod & RecalcEstate forensics
void OnCalcModEnter(uintptr_t src_ptr, uint64_t country_ptr, CalcModKind& out_prev);
void OnCalcModExit(CalcModKind prev);
void RecordRecalcEstateRet(uintptr_t ret_rva, bool coalesced);
void RecordEstateFlush(const char* reason, uintptr_t vtbl_rva, uint32_t flushed_cnt, uint64_t dt_tsc);

// Feb 1 flag spike forensics
void RecordFeb1Flag(FlagSrc src, uint16_t flag_id);

} // namespace eu4_xray
