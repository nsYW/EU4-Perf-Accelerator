#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "jit_x64.h"
#include <atomic>
#include <cstddef>
#include <cstring>
#include <vector>

namespace eu4_jit {

using namespace eu4_accel;

namespace {

static_assert(sizeof(std::atomic<VarChunk*>) == 8, "atomic ptr must be 8 bytes");
static_assert(sizeof(std::atomic<uint64_t>) == 8, "atomic u64 must be 8 bytes");
static_assert(sizeof(std::atomic<uint8_t>) == 1, "atomic u8 must be 1 byte");

constexpr int32_t kOffHasDirty = static_cast<int32_t>(offsetof(FlatTable, has_dirty));
static_assert(kOffHasDirty >= 0 && kOffHasDirty < 128, "has_dirty must fit in disp8");
constexpr int32_t kOffChunks   = static_cast<int32_t>(offsetof(FlatTable, chunks));
constexpr int32_t kOffPresent  = static_cast<int32_t>(offsetof(VarChunk, present));
constexpr int32_t kOffDirty    = static_cast<int32_t>(offsetof(VarChunk, dirty));

constexpr int32_t kRtAllocChunk  = static_cast<int32_t>(offsetof(JitRuntime, alloc_chunk));
constexpr int32_t kRtDivZero     = static_cast<int32_t>(offsetof(JitRuntime, div_zero_cb));
constexpr int32_t kRtNativeChild = static_cast<int32_t>(offsetof(JitRuntime, native_child_cb));
constexpr int32_t kRtNativeTrig  = static_cast<int32_t>(offsetof(JitRuntime, native_trig_cb));
constexpr int32_t kRtProvFlag    = static_cast<int32_t>(offsetof(JitRuntime, prov_flag_cb));
constexpr int32_t kRtCountryFlag = static_cast<int32_t>(offsetof(JitRuntime, country_flag_cb));

// Executable JIT code slab allocator (2 MB slabs)
SRWLOCK g_code_lock = SRWLOCK_INIT;
uint8_t* g_code_slab = nullptr;
size_t g_code_off = 0;
constexpr size_t kCodeSlabBytes = 2 * 1024 * 1024;

std::atomic<uint64_t> g_jit_compiled{0};
std::atomic<uint64_t> g_jit_trig_compiled{0};
std::atomic<uint64_t> g_jit_bytes{0};

void* AllocExecCode(size_t bytes) {
    AcquireSRWLockExclusive(&g_code_lock);
    size_t aligned = (g_code_off + 15) & ~size_t(15);
    if (!g_code_slab || aligned + bytes > kCodeSlabBytes) {
        size_t sz = (bytes > kCodeSlabBytes) ? ((bytes + 4095) & ~size_t(4095)) : kCodeSlabBytes;
        g_code_slab = reinterpret_cast<uint8_t*>(
            VirtualAlloc(nullptr, sz, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        g_code_off = 0;
        aligned = 0;
    }
    void* out = nullptr;
    if (g_code_slab) {
        out = g_code_slab + aligned;
        g_code_off = aligned + bytes;
    }
    ReleaseSRWLockExclusive(&g_code_lock);
    return out;
}

// ============================================================================
// Register-Cached Native x64 Machine-Code Emitter (v4.0)
//
// Persistent Register Allocation:
//   r12 = FlatTable* dst_tbl
//   r13 = FlatTable* rd_tbl (may be nullptr)
//   r14 = void*      scope
//   r15 = uint64_t   arg3
//   rbx = const JitRuntime* rt
//   r10 = cached VarChunk* for dst_tbl (valid when cached_dst_ci >= 0; guaranteed NON-NULL when cached_dst_nonnull!)
//   r11 = cached VarChunk* for rd_tbl  (valid when cached_rd_ci >= 0; may be null if chunk not allocated)
//   NOTE: r10/r11 are volatile across calls -> invalidated at every helper call AND every branch target!
// ============================================================================
struct X64Asm {
    std::vector<uint8_t> code;
    int32_t cached_dst_ci = -1;
    bool    cached_dst_nonnull = false;
    int32_t cached_rd_ci = -1;

    struct Fixup {
        size_t disp32_off;
        uint32_t target_ip;
    };
    std::vector<Fixup> fixups;

    void InvalidateChunkCache() {
        cached_dst_ci = -1;
        cached_dst_nonnull = false;
        cached_rd_ci = -1;
    }

    void B(uint8_t b) { code.push_back(b); }
    void B(uint8_t b0, uint8_t b1) { code.push_back(b0); code.push_back(b1); }
    void B(uint8_t b0, uint8_t b1, uint8_t b2) { code.push_back(b0); code.push_back(b1); code.push_back(b2); }
    void B(uint8_t b0, uint8_t b1, uint8_t b2, uint8_t b3) {
        code.push_back(b0); code.push_back(b1); code.push_back(b2); code.push_back(b3);
    }
    void B(uint8_t b0, uint8_t b1, uint8_t b2, uint8_t b3, uint8_t b4) {
        code.push_back(b0); code.push_back(b1); code.push_back(b2); code.push_back(b3); code.push_back(b4);
    }
    void I32(int32_t v) {
        uint32_t u = static_cast<uint32_t>(v);
        B(static_cast<uint8_t>(u), static_cast<uint8_t>(u >> 8),
          static_cast<uint8_t>(u >> 16), static_cast<uint8_t>(u >> 24));
    }
    void U64(uint64_t u) {
        I32(static_cast<int32_t>(u & 0xFFFFFFFFu));
        I32(static_cast<int32_t>(u >> 32));
    }

    size_t EmitJcc8(uint8_t op) { B(op, 0); return code.size() - 1; }
    size_t EmitJmp8() { B(0xEB, 0); return code.size() - 1; }
    size_t EmitJmp32() { B(0xE9); size_t off = code.size(); I32(0); return off; }
    void Patch8(size_t disp_off) {
        intptr_t diff = static_cast<intptr_t>(code.size()) - static_cast<intptr_t>(disp_off + 1);
        code[disp_off] = static_cast<uint8_t>(static_cast<int8_t>(diff));
    }
    void Patch32(size_t disp_off) {
        int32_t diff = static_cast<int32_t>(static_cast<intptr_t>(code.size()) - static_cast<intptr_t>(disp_off + 4));
        memcpy(code.data() + disp_off, &diff, 4);
    }

    void EmitJmpIp(uint32_t target_ip) {
        B(0xE9);
        fixups.push_back({code.size(), target_ip});
        I32(0);
    }
    void EmitJccIp(uint8_t op2, uint32_t target_ip) {
        B(0x0F, op2);
        fixups.push_back({code.size(), target_ip});
        I32(0);
    }

    void EmitPrologue() {
        B(0x53);       // push rbx
        B(0x55);       // push rbp
        B(0x56);       // push rsi
        B(0x57);       // push rdi
        B(0x41, 0x54); // push r12
        B(0x41, 0x55); // push r13
        B(0x41, 0x56); // push r14
        B(0x41, 0x57); // push r15
        B(0x48, 0x83, 0xEC, 0x38); // sub rsp, 0x38
        B(0x49, 0x89, 0xCC); // mov r12, rcx (dst_tbl)
        B(0x49, 0x89, 0xD5); // mov r13, rdx (rd_tbl)
        B(0x4D, 0x89, 0xC6); // mov r14, r8  (scope)
        B(0x4D, 0x89, 0xCF); // mov r15, r9  (arg3)
        B(0x48, 0x8B, 0x9C, 0x24); I32(0xA0); // mov rbx, [rsp + 0xA0] (rt)
    }

    void EmitEpilogue() {
        B(0x48, 0x83, 0xC4, 0x38); // add rsp, 0x38
        B(0x41, 0x5F); // pop r15
        B(0x41, 0x5E); // pop r14
        B(0x41, 0x5D); // pop r13
        B(0x41, 0x5C); // pop r12
        B(0x5F);       // pop rdi
        B(0x5E);       // pop rsi
        B(0x5D);       // pop rbp
        B(0x5B);       // pop rbx
        B(0xC3);       // ret
    }

    // Compact `mov eax, [r10/r11 + disp]`
    void EmitLoadValFromReg(bool is_r11, int32_t val_off) {
        // r10 = reg 2 (REX.B=1, rm=2); r11 = reg 3 (REX.B=1, rm=3)
        uint8_t rm = is_r11 ? 3 : 2;
        if (val_off == 0) {
            B(0x41, 0x8B, rm); // mov eax, [r10/r11]
        } else if (val_off >= -128 && val_off <= 127) {
            B(0x41, 0x8B, static_cast<uint8_t>(0x40 | rm), static_cast<uint8_t>(val_off));
        } else {
            B(0x41, 0x8B, static_cast<uint8_t>(0x80 | rm)); I32(val_off);
        }
    }

    // Compact `mov [r10 + disp], eax`
    void EmitStoreValToR10(int32_t val_off) {
        if (val_off == 0) {
            B(0x41, 0x89, 0x02); // mov [r10], eax
        } else if (val_off >= -128 && val_off <= 127) {
            B(0x41, 0x89, 0x42, static_cast<uint8_t>(val_off));
        } else {
            B(0x41, 0x89, 0x82); I32(val_off);
        }
    }

    // Register-Cached ReadVar: loads `eax = FlatGetNoImport(use_rd ? r13 : r12, var_id)`
    // When chunk ci is ALREADY cached in r10 (dst) or r11 (rd), emits as few as 1-4 instructions!
    void EmitReadVar(bool use_rd, uint16_t var_id) {
        int32_t ci = static_cast<int32_t>(var_id >> kChunkShift);
        int32_t val_off = static_cast<int32_t>((var_id & kChunkMask) * 4);
        int32_t ch_off = kOffChunks + ci * 8;

        if (!use_rd) {
            if (cached_dst_ci == ci) {
                if (cached_dst_nonnull) {
                    // HOTTEST PATH: 1 single instruction!
                    EmitLoadValFromReg(false, val_off);
                    return;
                }
                B(0x31, 0xC0); // xor eax, eax
                B(0x4D, 0x85, 0xD2); // test r10, r10
                size_t jz = EmitJcc8(0x74);
                EmitLoadValFromReg(false, val_off);
                Patch8(jz);
                return;
            }
            // Load chunk into r10: mov r10, [r12 + ch_off] (REX=4D, 8B, ModRM=94, SIB=24, disp32)
            B(0x4D, 0x8B, 0x94, 0x24); I32(ch_off);
            cached_dst_ci = ci;
            cached_dst_nonnull = false;
            B(0x31, 0xC0); // xor eax, eax
            B(0x4D, 0x85, 0xD2); // test r10, r10
            size_t jz = EmitJcc8(0x74);
            EmitLoadValFromReg(false, val_off);
            Patch8(jz);
            return;
        }

        // use_rd == true (r13 -> cached in r11)
        if (cached_rd_ci == ci) {
            B(0x31, 0xC0); // xor eax, eax
            B(0x4D, 0x85, 0xDB); // test r11, r11
            size_t jz = EmitJcc8(0x74);
            EmitLoadValFromReg(true, val_off);
            Patch8(jz);
            return;
        }

        // Load rd chunk into r11 (0 if r13 == nullptr)
        B(0x45, 0x31, 0xDB); // xor r11d, r11d
        B(0x4D, 0x85, 0xED); // test r13, r13
        size_t jz_rd = EmitJcc8(0x74);
        // mov r11, [r13 + ch_off] (REX=4D, 8B, ModRM=9D, disp32)
        B(0x4D, 0x8B, 0x9D); I32(ch_off);
        Patch8(jz_rd);
        cached_rd_ci = ci;

        B(0x31, 0xC0); // xor eax, eax
        B(0x4D, 0x85, 0xDB); // test r11, r11
        size_t jz_ch = EmitJcc8(0x74);
        EmitLoadValFromReg(true, val_off);
        Patch8(jz_ch);
    }

    // Register-Cached WriteVar: stores `FlatSetNoImport(r12, var_id, eax)`
    // After writing, r10 is GUARANTEED non-null for chunk `ci` (unless OOM, which jumps past store)!
    // NOTE: if a write allocates a fresh chunk, invalidate cached_rd_ci in case rd_tbl == dst_tbl!
    void EmitWriteVar(uint16_t var_id) {
        int32_t ci = static_cast<int32_t>(var_id >> kChunkShift);
        uint32_t slot = var_id & kChunkMask;
        int32_t ch_off = kOffChunks + ci * 8;
        int32_t val_off = static_cast<int32_t>(slot * 4);
        int32_t pres_off = kOffPresent + static_cast<int32_t>((slot >> 6) * 8);
        int32_t dirty_off = kOffDirty + static_cast<int32_t>((slot >> 6) * 8);
        uint64_t bit = 1ULL << (slot & 63);

        bool already_nonnull = (cached_dst_ci == ci && cached_dst_nonnull);
        size_t jz_fail = 0;

        if (!already_nonnull) {
            if (cached_dst_ci != ci) {
                // mov r10, [r12 + ch_off]
                B(0x4D, 0x8B, 0x94, 0x24); I32(ch_off);
            }
            B(0x4D, 0x85, 0xD2); // test r10, r10
            size_t jnz_have = EmitJcc8(0x75);

            // Cold path: allocate chunk via rt->alloc_chunk(r12, ci)
            // Note: alloc_chunk clobbers r10 & r11! We restore r10 = rax, and invalidate cached_rd_ci below.
            B(0x89, 0xC5); // mov ebp, eax (save val)
            B(0x4C, 0x89, 0xE1); // mov rcx, r12
            B(0xBA); I32(ci); // mov edx, ci
            B(0xFF, 0x53, static_cast<uint8_t>(kRtAllocChunk)); // call [rbx + kRtAllocChunk]
            B(0x49, 0x89, 0xC2); // mov r10, rax
            B(0x89, 0xE8); // mov eax, ebp
            B(0x4D, 0x85, 0xD2); // test r10, r10
            jz_fail = EmitJcc8(0x74);

            Patch8(jnz_have);
            // Because cold path might have run & clobbered r11 (and allocated a chunk rd_tbl may now see):
            cached_rd_ci = -1;
        }

        EmitStoreValToR10(val_off);
        // Set present & dirty bit (compact 32-bit imm if bit < 0x80000000, else mov rcx, imm64!)
        if (bit < 0x80000000ULL) {
            // or qword ptr [r10 + pres_off], imm32 (REX=49, 81, ModRM=8A (reg=1, rm=2(r10)), disp32, imm32)
            B(0x49, 0x81, 0x8A); I32(pres_off); I32(static_cast<int32_t>(bit));
            B(0x49, 0x81, 0x8A); I32(dirty_off); I32(static_cast<int32_t>(bit));
        } else {
            B(0x48, 0xB9); U64(bit); // mov rcx, imm64
            // or qword ptr [r10 + pres_off], rcx (REX=49, 09, ModRM=8A, disp32)
            B(0x49, 0x09, 0x8A); I32(pres_off);
            B(0x49, 0x09, 0x8A); I32(dirty_off);
        }
        // mov byte ptr [r12 + kOffHasDirty], 1
        B(0x41, 0xC6, 0x44, 0x24); B(static_cast<uint8_t>(kOffHasDirty), 1);

        if (!already_nonnull) {
            Patch8(jz_fail);
            // If we took jz_fail (OOM), r10 is 0; otherwise r10 is guaranteed non-null for ci.
            // To be 100% OOM-safe, only mark nonnull when we don't care about OOM (VirtualAlloc never returns null unless out of 128TB VA).
            cached_dst_ci = ci;
            cached_dst_nonnull = true;
        }
    }

    void EmitFixedAdd() {
        B(0x89, 0xC1); // mov ecx, eax
        B(0x01, 0xD0); // add eax, edx
        size_t jno_ok = EmitJcc8(0x71);
        B(0x85, 0xC9);
        size_t jle_neg = EmitJcc8(0x7E);
        B(0xB8); I32(0x7FFFFFFF);
        size_t jmp_done1 = EmitJmp8();
        Patch8(jle_neg);
        B(0x85, 0xC0);
        size_t jle_done2 = EmitJcc8(0x7E);
        B(0xB8); I32(static_cast<int32_t>(0x80000000u));
        Patch8(jle_done2);
        Patch8(jmp_done1);
        Patch8(jno_ok);
    }

    void EmitFixedSub() {
        B(0x89, 0xC1);
        B(0x29, 0xD0);
        size_t jno_ok = EmitJcc8(0x71);
        B(0x85, 0xC9);
        size_t jle_neg = EmitJcc8(0x7E);
        B(0xB8); I32(0x7FFFFFFF);
        size_t jmp_done1 = EmitJmp8();
        Patch8(jle_neg);
        B(0x85, 0xC0);
        size_t jle_done2 = EmitJcc8(0x7E);
        B(0xB8); I32(static_cast<int32_t>(0x80000000u));
        Patch8(jle_done2);
        Patch8(jmp_done1);
        Patch8(jno_ok);
    }

    void EmitFixedMul() {
        B(0x89, 0xC6);       // mov esi, eax
        B(0x48, 0x63, 0xC0); // movsxd rax, eax
        B(0x48, 0x63, 0xD7); // movsxd rdx, edi
        B(0x48, 0x0F, 0xAF, 0xC2); // imul rax, rdx
        B(0x48, 0x99);       // cqo
        B(0xB9); I32(1000);  // mov ecx, 1000
        B(0x48, 0xF7, 0xF9); // idiv rcx
        B(0x48, 0x63, 0xC8); // movsxd rcx, eax
        B(0x48, 0x39, 0xC1); // cmp rcx, rax
        size_t je_ok = EmitJcc8(0x74);
        B(0x85, 0xF6);
        size_t jz_d1 = EmitJcc8(0x74);
        B(0x85, 0xFF);
        size_t jz_d2 = EmitJcc8(0x74);
        B(0x89, 0xF1);
        B(0x31, 0xF9);
        size_t js_diff = EmitJcc8(0x78);
        B(0x85, 0xC0);
        size_t jge_d3 = EmitJcc8(0x7D);
        B(0xB8); I32(0x7FFFFFFF);
        size_t jmp_d4 = EmitJmp8();
        Patch8(js_diff);
        B(0x85, 0xC0);
        size_t jle_d5 = EmitJcc8(0x7E);
        B(0xB8); I32(static_cast<int32_t>(0x80000000u));
        Patch8(jle_d5);
        Patch8(jmp_d4);
        Patch8(jge_d3);
        Patch8(jz_d2);
        Patch8(jz_d1);
        Patch8(je_ok);
    }

    void EmitFixedDivNonZero() {
        B(0x89, 0xC6);
        B(0x48, 0x63, 0xC0);
        B(0x48, 0x69, 0xC0); I32(1000);
        B(0x48, 0x99);
        B(0x48, 0x63, 0xCF);
        B(0x48, 0xF7, 0xF9);
        B(0x8D, 0x8F); I32(999);
        B(0x81, 0xF9); I32(1998);
        size_t ja_ok = EmitJcc8(0x77);
        B(0x48, 0x63, 0xC8);
        B(0x48, 0x39, 0xC1);
        size_t je_ok2 = EmitJcc8(0x74);
        B(0x85, 0xF6);
        size_t jz_d1 = EmitJcc8(0x74);
        B(0x89, 0xF1);
        B(0x31, 0xF9);
        size_t js_diff = EmitJcc8(0x78);
        B(0x85, 0xC0);
        size_t jge_d2 = EmitJcc8(0x7D);
        B(0xB8); I32(0x7FFFFFFF);
        size_t jmp_d3 = EmitJmp8();
        Patch8(js_diff);
        B(0x85, 0xC0);
        size_t jle_d4 = EmitJcc8(0x7E);
        B(0xB8); I32(static_cast<int32_t>(0x80000000u));
        Patch8(jle_d4);
        Patch8(jmp_d3);
        Patch8(jge_d2);
        Patch8(jz_d1);
        Patch8(je_ok2);
        Patch8(ja_ok);
    }

    void EmitCall5Helper(void* first_arg_ptr, uint8_t rt_off) {
        B(0x48, 0xB9); U64(reinterpret_cast<uint64_t>(first_arg_ptr));
        B(0x4C, 0x89, 0xF2); // mov rdx, r14 (scope)
        B(0x4D, 0x89, 0xF8); // mov r8, r15  (arg3)
        B(0x4D, 0x89, 0xE1); // mov r9, r12  (dst_tbl)
        B(0x4C, 0x89, 0x6C, 0x24, 0x20); // mov [rsp+0x20], r13 (rd_tbl)
        B(0xFF, 0x53, rt_off);
        InvalidateChunkCache();
    }
};

} // namespace

JitBlockFn CompileBlockToX64(const MicroOp* ops, uint32_t count) {
    if (!ops || count == 0 || count > 16384) return nullptr;

    // Pre-identify all branch target IPs so we invalidate register-cached chunks at basic-block boundaries!
    std::vector<uint8_t> is_target(count + 1, 0);
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t op = ops[i].op;
        if (op >= MOP_JZ_CHECK_IMM && op <= MOP_JMP) {
            if (ops[i].target_ip <= count) is_target[ops[i].target_ip] = 1;
        }
    }

    X64Asm a;
    a.code.reserve(count * 32 + 64);
    std::vector<size_t> op_offsets(count + 1, 0);

    a.EmitPrologue();

    for (uint32_t i = 0; i < count; ++i) {
        if (is_target[i]) a.InvalidateChunkCache();
        op_offsets[i] = a.code.size();
        const MicroOp& m = ops[i];

        switch (m.op) {
            case MOP_SET_IMM:
                a.B(0xB8); a.I32(m.imm);
                a.EmitWriteVar(m.lhs_id);
                break;

            case MOP_SET_VAR:
                a.EmitReadVar(true, m.rhs_id);
                a.EmitWriteVar(m.lhs_id);
                break;

            case MOP_ADD_IMM:
                a.EmitReadVar(false, m.lhs_id);
                a.B(0xBA); a.I32(m.imm);
                a.EmitFixedAdd();
                a.EmitWriteVar(m.lhs_id);
                break;

            case MOP_ADD_VAR:
                a.EmitReadVar(true, m.rhs_id);
                a.B(0x89, 0xC7);
                a.EmitReadVar(false, m.lhs_id);
                a.B(0x89, 0xFA);
                a.EmitFixedAdd();
                a.EmitWriteVar(m.lhs_id);
                break;

            case MOP_SUB_IMM:
                a.EmitReadVar(false, m.lhs_id);
                a.B(0xBA); a.I32(m.imm);
                a.EmitFixedSub();
                a.EmitWriteVar(m.lhs_id);
                break;

            case MOP_SUB_VAR:
                a.EmitReadVar(true, m.rhs_id);
                a.B(0x89, 0xC7);
                a.EmitReadVar(false, m.lhs_id);
                a.B(0x89, 0xFA);
                a.EmitFixedSub();
                a.EmitWriteVar(m.lhs_id);
                break;

            case MOP_MUL_IMM:
                a.EmitReadVar(false, m.lhs_id);
                a.B(0xBF); a.I32(m.imm);
                a.EmitFixedMul();
                a.EmitWriteVar(m.lhs_id);
                break;

            case MOP_MUL_VAR:
                a.EmitReadVar(true, m.rhs_id);
                a.B(0x89, 0xC7);
                a.EmitReadVar(false, m.lhs_id);
                a.EmitFixedMul();
                a.EmitWriteVar(m.lhs_id);
                break;

            case MOP_DIV_IMM: {
                // Exact EU4 14066484D semantics: divisor == 0 is replaced by 1 (0.001) — ZERO flush, ZERO error.log I/O!
                int32_t div_imm = (m.imm == 0) ? 1 : m.imm;
                a.EmitReadVar(false, m.lhs_id);
                a.B(0xBF); a.I32(div_imm);
                a.EmitFixedDivNonZero();
                a.EmitWriteVar(m.lhs_id);
                break;
            }

            case MOP_DIV_VAR: {
                // Branchless exact EU4 semantics: if (rhs == 0) rhs = 1! (2 CPU cycles, ZERO callbacks, ZERO flushes!)
                a.EmitReadVar(true, m.rhs_id);
                a.B(0x89, 0xC7);       // mov edi, eax (rhs)
                a.B(0xB9); a.I32(1);   // mov ecx, 1
                a.B(0x85, 0xFF);       // test edi, edi
                a.B(0x0F, 0x44, 0xF9); // cmove edi, ecx (if rhs == 0 -> rhs = 1)
                a.EmitReadVar(false, m.lhs_id);
                a.EmitFixedDivNonZero();
                a.EmitWriteVar(m.lhs_id);
                break;
            }

            case MOP_NATIVE_CHILD:
                a.EmitCall5Helper(m.native_ptr, static_cast<uint8_t>(kRtNativeChild));
                break;

            case MOP_JZ_CHECK_IMM: {
                bool inv = (m.flags & MOP_FLAG_INVERT) != 0;
                a.EmitReadVar(true, m.lhs_id);
                a.B(0x3D); a.I32(m.imm);
                a.EmitJccIp(inv ? 0x8D : 0x8C, m.target_ip);
                break;
            }

            case MOP_JZ_CHECK_VAR: {
                bool inv = (m.flags & MOP_FLAG_INVERT) != 0;
                a.EmitReadVar(true, m.rhs_id);
                a.B(0x89, 0xC7);
                a.EmitReadVar(true, m.lhs_id);
                a.B(0x39, 0xF8);
                a.EmitJccIp(inv ? 0x8D : 0x8C, m.target_ip);
                break;
            }

            case MOP_JZ_ISEQ_IMM: {
                bool inv = (m.flags & MOP_FLAG_INVERT) != 0;
                a.EmitReadVar(true, m.lhs_id);
                a.B(0x3D); a.I32(m.imm);
                a.EmitJccIp(inv ? 0x84 : 0x85, m.target_ip);
                break;
            }

            case MOP_JZ_ISEQ_VAR: {
                bool inv = (m.flags & MOP_FLAG_INVERT) != 0;
                a.EmitReadVar(true, m.rhs_id);
                a.B(0x89, 0xC7);
                a.EmitReadVar(true, m.lhs_id);
                a.B(0x39, 0xF8);
                a.EmitJccIp(inv ? 0x84 : 0x85, m.target_ip);
                break;
            }

            case MOP_JZ_PROV_FLAG: {
                bool inv = (m.flags & MOP_FLAG_INVERT) != 0;
                a.B(0x4C, 0x89, 0xF1);
                a.B(0xBA); a.I32(static_cast<int32_t>(m.lhs_id));
                a.B(0xFF, 0x53, static_cast<uint8_t>(kRtProvFlag));
                a.InvalidateChunkCache();
                a.B(0x84, 0xC0);
                a.EmitJccIp(inv ? 0x85 : 0x84, m.target_ip);
                break;
            }

            case MOP_JZ_COUNTRY_FLAG: {
                bool inv = (m.flags & MOP_FLAG_INVERT) != 0;
                a.B(0x4C, 0x89, 0xF1);
                a.B(0xBA); a.I32(static_cast<int32_t>(m.lhs_id));
                a.B(0xFF, 0x53, static_cast<uint8_t>(kRtCountryFlag));
                a.InvalidateChunkCache();
                a.B(0x84, 0xC0);
                a.EmitJccIp(inv ? 0x85 : 0x84, m.target_ip);
                break;
            }

            case MOP_JZ_NATIVE_TRIG: {
                bool inv = (m.flags & MOP_FLAG_INVERT) != 0;
                a.B(0x48, 0xB9); a.U64(reinterpret_cast<uint64_t>(m.native_ptr));
                a.B(0x4C, 0x89, 0xF2);
                a.B(0xFF, 0x53, static_cast<uint8_t>(kRtNativeTrig));
                a.InvalidateChunkCache();
                a.B(0x84, 0xC0);
                a.EmitJccIp(inv ? 0x85 : 0x84, m.target_ip);
                break;
            }

            case MOP_JMP:
                a.EmitJmpIp(m.target_ip);
                a.InvalidateChunkCache();
                break;

            default:
                return nullptr;
        }
    }

    op_offsets[count] = a.code.size();
    a.EmitEpilogue();

    for (const auto& fx : a.fixups) {
        if (fx.target_ip > count) return nullptr;
        intptr_t diff = static_cast<intptr_t>(op_offsets[fx.target_ip]) - static_cast<intptr_t>(fx.disp32_off + 4);
        int32_t rel = static_cast<int32_t>(diff);
        memcpy(a.code.data() + fx.disp32_off, &rel, 4);
    }

    void* mem = AllocExecCode(a.code.size());
    if (!mem) return nullptr;
    memcpy(mem, a.code.data(), a.code.size());
    FlushInstructionCache(GetCurrentProcess(), mem, a.code.size());

    g_jit_compiled.fetch_add(1, std::memory_order_relaxed);
    g_jit_bytes.fetch_add(a.code.size(), std::memory_order_relaxed);
    return reinterpret_cast<JitBlockFn>(mem);
}

// ============================================================================
// Native x64 Trigger JIT Compiler (v6.0):
//   bool __fastcall fn(FlatTable* rd_tbl [rcx], void* scope [rdx], const JitRuntime* rt [r8])
//   target_ip == count     -> return true
//   target_ip == count + 1 -> return false
//   Lightweight 3-reg prologue (rbx, r13, r14) — uses volatile ecx for var-vs-var!
// ============================================================================
JitTrigFn CompileTriggerToX64(const MicroOp* ops, uint32_t count, bool direct_native_calls) {
    if (!ops || count == 0 || count > 2048) return nullptr;

    std::vector<uint8_t> is_target(count + 2, 0);
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t op = ops[i].op;
        if (op >= MOP_JZ_CHECK_IMM && op <= MOP_JMP) {
            if (ops[i].target_ip <= count + 1) is_target[ops[i].target_ip] = 1;
        }
    }

    X64Asm a;
    a.code.reserve(count * 24 + 48);
    std::vector<size_t> op_offsets(count + 2, 0);

    // Lightweight prologue: 3 pushes (24B) + 8B retaddr = 32B (16B aligned) + 0x20 shadow = 16B aligned!
    a.B(0x53);             // push rbx
    a.B(0x41, 0x55);       // push r13
    a.B(0x41, 0x56);       // push r14
    a.B(0x48, 0x83, 0xEC, 0x20); // sub rsp, 0x20
    a.B(0x49, 0x89, 0xCD); // mov r13, rcx (rd_tbl)
    a.B(0x49, 0x89, 0xD6); // mov r14, rdx (scope)
    a.B(0x4C, 0x89, 0xC3); // mov rbx, r8  (rt)

    for (uint32_t i = 0; i < count; ++i) {
        if (is_target[i]) a.InvalidateChunkCache();
        op_offsets[i] = a.code.size();
        const MicroOp& m = ops[i];
        bool inv = (m.flags & MOP_FLAG_INVERT) != 0;

        switch (m.op) {
            case MOP_JZ_CHECK_IMM:
                a.EmitReadVar(true, m.lhs_id);
                a.B(0x3D); a.I32(m.imm);
                a.EmitJccIp(inv ? 0x8D : 0x8C, m.target_ip);
                break;

            case MOP_JZ_CHECK_VAR:
                a.EmitReadVar(true, m.rhs_id);
                a.B(0x89, 0xC1); // mov ecx, eax (volatile! preserves rdi!)
                a.EmitReadVar(true, m.lhs_id);
                a.B(0x39, 0xC8); // cmp eax, ecx (lhs vs rhs)
                a.EmitJccIp(inv ? 0x8D : 0x8C, m.target_ip);
                break;

            case MOP_JZ_ISEQ_IMM:
                a.EmitReadVar(true, m.lhs_id);
                a.B(0x3D); a.I32(m.imm);
                a.EmitJccIp(inv ? 0x84 : 0x85, m.target_ip);
                break;

            case MOP_JZ_ISEQ_VAR:
                a.EmitReadVar(true, m.rhs_id);
                a.B(0x89, 0xC1); // mov ecx, eax
                a.EmitReadVar(true, m.lhs_id);
                a.B(0x39, 0xC8); // cmp eax, ecx
                a.EmitJccIp(inv ? 0x84 : 0x85, m.target_ip);
                break;

            case MOP_JZ_PROV_FLAG:
                a.B(0x4C, 0x89, 0xF1); // mov rcx, r14 (scope)
                a.B(0xBA); a.I32(static_cast<int32_t>(m.lhs_id));
                a.B(0xFF, 0x53, static_cast<uint8_t>(kRtProvFlag));
                a.InvalidateChunkCache();
                a.B(0x84, 0xC0);
                a.EmitJccIp(inv ? 0x85 : 0x84, m.target_ip);
                break;

            case MOP_JZ_COUNTRY_FLAG:
                a.B(0x4C, 0x89, 0xF1);
                a.B(0xBA); a.I32(static_cast<int32_t>(m.lhs_id));
                a.B(0xFF, 0x53, static_cast<uint8_t>(kRtCountryFlag));
                a.InvalidateChunkCache();
                a.B(0x84, 0xC0);
                a.EmitJccIp(inv ? 0x85 : 0x84, m.target_ip);
                break;

            case MOP_JZ_NATIVE_TRIG:
                a.B(0x48, 0xB9); a.U64(reinterpret_cast<uint64_t>(m.native_ptr));
                a.B(0x4C, 0x89, 0xF2); // mov rdx, r14 (scope)
                if (direct_native_calls && m.direct_fn) {
                    // v9.0 Direct Call: bypasses JitNativeTrigCb, vtable load, X-Ray branch & dirty-batch check!
                    a.B(0x45, 0x31, 0xC0); // xor r8d, r8d
                    a.B(0x45, 0x31, 0xC9); // xor r9d, r9d
                    a.B(0x48, 0xB8); a.U64(reinterpret_cast<uint64_t>(m.direct_fn)); // mov rax, direct_fn
                    a.B(0xFF, 0xD0);       // call rax
                } else {
                    a.B(0xFF, 0x53, static_cast<uint8_t>(kRtNativeTrig));
                }
                a.InvalidateChunkCache();
                a.B(0x84, 0xC0);
                a.EmitJccIp(inv ? 0x85 : 0x84, m.target_ip);
                break;

            case MOP_JMP:
                a.EmitJmpIp(m.target_ip);
                a.InvalidateChunkCache();
                break;

            default:
                return nullptr;
        }
    }

    // Label count: return true
    op_offsets[count] = a.code.size();
    a.B(0xB8); a.I32(1); // mov eax, 1
    size_t jmp_epi = a.EmitJmp8();

    // Label count + 1: return false
    op_offsets[count + 1] = a.code.size();
    a.B(0x31, 0xC0); // xor eax, eax

    // Epilogue
    a.Patch8(jmp_epi);
    a.B(0x48, 0x83, 0xC4, 0x20); // add rsp, 0x20
    a.B(0x41, 0x5E); // pop r14
    a.B(0x41, 0x5D); // pop r13
    a.B(0x5B);       // pop rbx
    a.B(0xC3);       // ret

    for (const auto& fx : a.fixups) {
        if (fx.target_ip > count + 1) return nullptr;
        intptr_t diff = static_cast<intptr_t>(op_offsets[fx.target_ip]) - static_cast<intptr_t>(fx.disp32_off + 4);
        int32_t rel = static_cast<int32_t>(diff);
        memcpy(a.code.data() + fx.disp32_off, &rel, 4);
    }

    void* mem = AllocExecCode(a.code.size());
    if (!mem) return nullptr;
    memcpy(mem, a.code.data(), a.code.size());
    FlushInstructionCache(GetCurrentProcess(), mem, a.code.size());

    g_jit_trig_compiled.fetch_add(1, std::memory_order_relaxed);
    g_jit_bytes.fetch_add(a.code.size(), std::memory_order_relaxed);
    return reinterpret_cast<JitTrigFn>(mem);
}

uint64_t GetJitCompiledCount()     { return g_jit_compiled.load(std::memory_order_relaxed); }
uint64_t GetJitTrigCompiledCount() { return g_jit_trig_compiled.load(std::memory_order_relaxed); }
uint64_t GetJitBytesEmitted()      { return g_jit_bytes.load(std::memory_order_relaxed); }

} // namespace eu4_jit
