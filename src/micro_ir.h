#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace eu4_accel {

constexpr uint32_t kMaxProvinces     = 16384;
constexpr uint32_t kMaxCountries     = 4096;
constexpr uint32_t kChunkShift       = 9; // 512 vars per chunk
constexpr uint32_t kChunkSize        = 1u << kChunkShift;
constexpr uint32_t kChunkMask        = kChunkSize - 1;
constexpr uint32_t kMaxChunks        = 64; // Up to 32,768 distinct variables
constexpr uint32_t kMaxVarIds        = kMaxChunks * kChunkSize;

struct VarChunk {
    int32_t val[kChunkSize];
    std::atomic<uint64_t> present[kChunkSize / 64];
    std::atomic<uint64_t> dirty[kChunkSize / 64];
};

struct FlatTable {
    std::atomic<uintptr_t> bound_cv{0};
    std::atomic<uint64_t>  bound_head{0};
    std::atomic<uint8_t>   state{0};     // 0=unimported, 1=importing, 2=ready
    std::atomic<uint8_t>   has_dirty{0};
    std::atomic<uint16_t>  max_chunk{0};
    SRWLOCK                flush_lock = SRWLOCK_INIT;
    std::atomic<VarChunk*> chunks[kMaxChunks]{};
};

// Control-flow + Pure-Math Micro-IR (shared by C++ VM and Native x64 JIT!)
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
    // Control-flow ops (compiled from CIfEffect / else_if / else chains!)
    MOP_JZ_CHECK_IMM,     // if (!(rd[lhs] >= imm)) goto target_ip
    MOP_JZ_CHECK_VAR,     // if (!(rd[lhs] >= rd[rhs])) goto target_ip
    MOP_JZ_ISEQ_IMM,      // if (!(rd[lhs] == imm)) goto target_ip
    MOP_JZ_ISEQ_VAR,      // if (!(rd[lhs] == rd[rhs])) goto target_ip
    MOP_JZ_PROV_FLAG,     // if (!HasProvFlag(scope, flag_id)) goto target_ip
    MOP_JZ_COUNTRY_FLAG,  // if (!HasCountryFlag(scope, flag_id)) goto target_ip
    MOP_JZ_NATIVE_TRIG,   // if (!native_ptr->Evaluate(scope)) goto target_ip
    MOP_JMP,              // goto target_ip
};

constexpr uint8_t MOP_FLAG_INVERT = 1u; // For MOP_JZ_*: jump if condition is TRUE instead of FALSE (De Morgan!)

struct MicroOp {
    uint8_t  op;
    uint8_t  flags;           // bit 0 = MOP_FLAG_INVERT
    uint16_t lhs_id;          // variable id OR flag_id (for MOP_JZ_*_FLAG)
    uint16_t rhs_id;          // variable id
    uint16_t target_ip;       // branch target instruction index (for MOP_JZ_* / MOP_JMP)
    union {
        int32_t imm;
        void*   native_ptr;   // child CEffect* OR CTrigger*
    };
    union {
        void* div_fallback_eff;   // CEffect* for MOP_DIV_* on div-by-zero
        void* direct_fn;          // v9.0: pre-resolved direct native/fast fn for MOP_JZ_NATIVE_TRIG!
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
    std::atomic<uint32_t>  exec_count{0}; // Tiered JIT hotness counter (Tier 0 VM -> Tier 1 x64 JIT at >= 16!)
    std::atomic<uint8_t>   jit_state{0};  // 0=uncompiled, 1=compiling, 2=compiled
    std::atomic<JitBlockFn> jit_fn{nullptr};
    MicroOp                ops[1];        // flexible trailing array
};

struct CompiledTrigger {
    uint32_t               count;
    uint32_t               fused_ops;
    uint8_t                uses_vars;       // v9.0: 0 => skip ResolveReadScope + EnsureImported completely!
    uint8_t                has_native_trig; // v9.0: 1 => flush dirty estate/mod batches ONCE before JIT entry!
    uint8_t                const_result;    // v9.0: 0=dynamic, 1=always_false, 2=always_true (constant-folded!)
    uint8_t                pad_;
    std::atomic<uint32_t>  exec_count{0};   // Tiered Trigger JIT hotness counter (Tier 1 x64 JIT at >= 8!)
    std::atomic<uint8_t>   jit_state{0};
    std::atomic<JitTrigFn> jit_fn{nullptr};
    MicroOp                ops[1];          // target_ip == count => TRUE, count + 1 => FALSE
};

} // namespace eu4_accel
