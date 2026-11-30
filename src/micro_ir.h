#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace eu4_accel {

constexpr uint32_t kMaxProvinces     = 16384;
constexpr uint32_t kMaxCountries     = 4096;
// v2.0: 128-slot chunks (544 B vs 2176 B in v1.0) -> 4x smaller L2/L3 footprint & 4x faster clear/flush!
constexpr uint32_t kChunkShift       = 7;
constexpr uint32_t kChunkSize        = 1u << kChunkShift;   // 128
constexpr uint32_t kChunkMask        = kChunkSize - 1;      // 127
constexpr uint32_t kChunkWords       = kChunkSize / 64;     // 2
constexpr uint32_t kMaxChunks        = 256;
constexpr uint32_t kMaxVarIds        = kMaxChunks * kChunkSize; // 32768

// Single-writer (sim thread) present/dirty bitmaps: ZERO LOCK OR overhead on variable writes!
// Non-sim UI localization reads (DetourLocResolve) sync values under flush_lock without clearing dirty[].
struct alignas(64) VarChunk {
    int32_t  val[kChunkSize];
    uint64_t present[kChunkWords];
    uint64_t dirty[kChunkWords];
};

struct FlatTable {
    std::atomic<uintptr_t> bound_cv{0};
    std::atomic<uint64_t>  bound_head{0};
    std::atomic<uint8_t>   state{0};
    std::atomic<uint8_t>   has_dirty{0};
    std::atomic<uint16_t>  max_chunk{0};
    SRWLOCK                flush_lock = SRWLOCK_INIT;
    std::atomic<VarChunk*> chunks[kMaxChunks]{};
};

enum MicroOpCode : uint8_t {
    MOP_SET_IMM = 0,
    MOP_SET_VAR,
    MOP_ADD_IMM,
    MOP_ADD_VAR,
    MOP_SUB_IMM,
    MOP_SUB_VAR,
    MOP_MUL_IMM,
    MOP_MUL_VAR,
    MOP_DIV_IMM,
    MOP_DIV_VAR,
    MOP_NATIVE_CHILD,

    MOP_JZ_CHECK_IMM,
    MOP_JZ_CHECK_VAR,
    MOP_JZ_ISEQ_IMM,
    MOP_JZ_ISEQ_VAR,
    MOP_JZ_PROV_FLAG,
    MOP_JZ_COUNTRY_FLAG,
    MOP_JZ_NATIVE_TRIG,
    MOP_JMP,

    // v2.0 additions
    MOP_ROUND_IMM,
    MOP_MOD_IMM,
    MOP_MOD_VAR,
};

constexpr uint8_t MOP_FLAG_INVERT = 1u;

struct MicroOp {
    uint8_t  op;
    uint8_t  flags;
    uint16_t lhs_id;
    uint16_t rhs_id;
    uint16_t target_ip;
    union {
        int32_t imm;
        void*   native_ptr;
    };
    union {
        void* div_fallback_eff;
        void* direct_fn;
    };
};

struct JitRuntime;
using JitBlockFn = void(__fastcall*)(FlatTable* dst_tbl, FlatTable* rd_tbl,
                                     void* scope, uint64_t arg3, const JitRuntime* rt);
using JitTrigFn  = bool(__fastcall*)(FlatTable* rd_tbl, void* scope, const JitRuntime* rt);

struct JitRuntime {
    VarChunk*(__fastcall* alloc_chunk)(FlatTable* tbl, uint32_t ci);
    void(__fastcall* div_zero_cb)(void* eff, void* scope, uint64_t arg3, FlatTable* dst_tbl, FlatTable* rd_tbl);
    void(__fastcall* native_child_cb)(void* child, void* scope, uint64_t arg3, FlatTable* dst_tbl, FlatTable* rd_tbl);
    bool(__fastcall* native_trig_cb)(void* trig, void* scope);
    bool(__fastcall* prov_flag_cb)(void* scope, uint16_t flag_id);
    bool(__fastcall* country_flag_cb)(void* scope, uint16_t flag_id);
};

struct CompiledBlock {
    uint32_t               count;
    uint32_t               pure_var_ops;
    uint32_t               if_branches;
    std::atomic<uint32_t>  exec_count{0};
    std::atomic<uint8_t>   jit_state{0};
    std::atomic<JitBlockFn> jit_fn{nullptr};
    MicroOp                ops[1];
};

struct CompiledTrigger {
    uint32_t               count;
    uint32_t               fused_ops;
    uint8_t                uses_vars;
    uint8_t                has_native_trig;
    uint8_t                const_result;
    uint8_t                pad_;
    std::atomic<uint32_t>  exec_count{0};
    std::atomic<uint8_t>   jit_state{0};
    std::atomic<JitTrigFn> jit_fn{nullptr};
    MicroOp                ops[1];
};

} // namespace eu4_accel
