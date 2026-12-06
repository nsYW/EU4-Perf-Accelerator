#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "eu4_rvas.h"
#include "hook_util.h"
#include "micro_ir.h"
#include "jit_x64.h"
#include "slab_alloc.h"
#include "mod_detect.h"
#include "eu4_helpers.h"
#include "parser_accel.h"
#include "parser_simd_avx2.h"
#include "zip_accel.h"
#include "mp_transfer_accel.h"
#include "sim_cache.h"
#include "var_simd_avx2.h"
#include "async_log.h"
#include "compat_shield.h"
#include "eu4_sigs.h"
#include "os_tune.h"
#include <thread>
#include <atomic>

static bool RvaToFileOffset(const std::vector<unsigned char>& pe, uintptr_t rva, size_t& out_off) {
    if (pe.size() < sizeof(IMAGE_DOS_HEADER)) return false;
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(pe.data());
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(pe.data() + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    auto* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        uintptr_t va = sec[i].VirtualAddress;
        size_t vsz = sec[i].Misc.VirtualSize;
        if (rva >= va && rva < va + vsz) {
            out_off = sec[i].PointerToRawData + (rva - va);
            return out_off < pe.size();
        }
    }
    return false;
}

static int g_dummy_calls = 0;
using DummyFn = uint64_t(__fastcall*)(uint64_t, uint64_t, uint64_t, uint64_t);
static DummyFn g_orig_dummy = nullptr;

static uint64_t __fastcall DummyDetour(uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    ++g_dummy_calls;
    return g_orig_dummy(a, b, c, d) + 1;
}

static uint64_t __fastcall BaseVFunc(uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    return a * 10 + b + c + d;
}
static DummyFn g_orig_vfunc = nullptr;
static uint64_t __fastcall DetourVFunc(uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    return g_orig_vfunc(a, b, c, d) + 1000;
}

static int g_div0_hits = 0;
static int g_native_child_hits = 0;
static bool g_flag_ret = true;

static ckit::ir::VarChunk* __fastcall TestAllocChunk(ckit::ir::FlatTable* tbl, uint32_t ci) {
    auto* c = new ckit::ir::VarChunk();
    memset(c, 0, sizeof(*c));
    tbl->chunks[ci].store(c, std::memory_order_release);
    return c;
}
static void __fastcall TestDivZero(void*, void*, uint64_t, ckit::ir::FlatTable*, ckit::ir::FlatTable*) {
    ++g_div0_hits;
}
static void __fastcall TestNativeChild(void*, void*, uint64_t, ckit::ir::FlatTable*, ckit::ir::FlatTable*) {
    ++g_native_child_hits;
}
static bool __fastcall TestNativeTrig(void*, void*, void*) { return true; }
static bool __fastcall TestFlagCb(void*, uint16_t) { return g_flag_ret; }

static bool RunJitUnitTests() {
    using namespace ckit::ir;
    JitRuntime rt = {&TestAllocChunk, &TestDivZero, &TestNativeChild, &TestNativeTrig, &TestFlagCb, &TestFlagCb};

    std::vector<MicroOp> ops(23);
    memset(ops.data(), 0, ops.size() * sizeof(MicroOp));
    ops[0].op = MOP_SET_IMM; ops[0].lhs_id = 1; ops[0].imm = 1500;
    ops[1].op = MOP_SET_IMM; ops[1].lhs_id = 2; ops[1].imm = 2000;
    ops[2].op = MOP_ADD_VAR; ops[2].lhs_id = 1; ops[2].rhs_id = 2;
    ops[3].op = MOP_SUB_IMM; ops[3].lhs_id = 1; ops[3].imm = 500;
    ops[4].op = MOP_MUL_VAR; ops[4].lhs_id = 1; ops[4].rhs_id = 2;
    ops[5].op = MOP_DIV_IMM; ops[5].lhs_id = 1; ops[5].imm = 1500;
    ops[6].op = MOP_SET_IMM; ops[6].lhs_id = 3; ops[6].imm = 0x7FFFFFF0;
    ops[7].op = MOP_ADD_IMM; ops[7].lhs_id = 3; ops[7].imm = 100;
    ops[8].op = MOP_SET_IMM; ops[8].lhs_id = 4; ops[8].imm = -1000000000;
    ops[9].op = MOP_DIV_IMM; ops[9].lhs_id = 4; ops[9].imm = 1;
    ops[10].op = MOP_SET_IMM; ops[10].lhs_id = 5; ops[10].imm = 0;
    ops[11].op = MOP_DIV_VAR; ops[11].lhs_id = 1; ops[11].rhs_id = 5;
    ops[12].op = MOP_JZ_CHECK_IMM; ops[12].lhs_id = 1; ops[12].imm = 4000000; ops[12].target_ip = 15;
    ops[13].op = MOP_SET_IMM; ops[13].lhs_id = 10; ops[13].imm = 777;
    ops[14].op = MOP_JMP; ops[14].target_ip = 16;
    ops[15].op = MOP_SET_IMM; ops[15].lhs_id = 10; ops[15].imm = 999;
    ops[16].op = MOP_JZ_ISEQ_IMM; ops[16].lhs_id = 1; ops[16].imm = 1234; ops[16].target_ip = 19;
    ops[17].op = MOP_SET_IMM; ops[17].lhs_id = 11; ops[17].imm = 111;
    ops[18].op = MOP_JMP; ops[18].target_ip = 20;
    ops[19].op = MOP_SET_IMM; ops[19].lhs_id = 11; ops[19].imm = 222;
    ops[20].op = MOP_JZ_PROV_FLAG; ops[20].lhs_id = 42; ops[20].target_ip = 22;
    ops[21].op = MOP_SET_IMM; ops[21].lhs_id = 600; ops[21].imm = 555;
    ops[22].op = MOP_NATIVE_CHILD;

    JitBlockFn fn = ckit::jit::CompileBlockToX64(ops.data(), static_cast<uint32_t>(ops.size()));
    if (!fn) { printf("[FAIL] JIT compilation returned null!\n"); return false; }

    FlatTable tbl{};
    g_div0_hits = 0; g_native_child_hits = 0; g_flag_ret = true;
    fn(&tbl, &tbl, nullptr, 0, &rt);

    auto getv = [&](uint16_t id) -> int32_t {
        VarChunk* c = tbl.chunks[id >> kChunkShift].load();
        return c ? c->val[id & kChunkMask] : 0;
    };

    if (getv(1) != 4000000 ||
        getv(3) != 0x7FFFFFFF ||
        getv(4) != static_cast<int32_t>(0x80000000u) ||
        getv(10) != 777 ||
        getv(11) != 222 ||
        getv(600) != 555 ||
        g_div0_hits != 0 ||
        g_native_child_hits != 1 ||
        tbl.has_dirty.load() != 1) {
        printf("[FAIL] JIT result mismatch: v1=%d v3=%d v4=%d v10=%d v11=%d v600=%d div0=%d nat=%d dirty=%u\n",
               getv(1), getv(3), getv(4), getv(10), getv(11), getv(600),
               g_div0_hits, g_native_child_hits, tbl.has_dirty.load());
        return false;
    }

    {

        std::vector<MicroOp> tops(4);
        memset(tops.data(), 0, tops.size() * sizeof(MicroOp));
        tops[0].op = MOP_JZ_CHECK_IMM; tops[0].flags = 0; tops[0].lhs_id = 1; tops[0].imm = 1000; tops[0].target_ip = 4;
        tops[1].op = MOP_JZ_ISEQ_IMM;  tops[1].flags = 0; tops[1].lhs_id = 2; tops[1].imm = 500;  tops[1].target_ip = 5;
        tops[2].op = MOP_JZ_PROV_FLAG; tops[2].flags = 0; tops[2].lhs_id = 42;                    tops[2].target_ip = 5;
        tops[3].op = MOP_JMP;                                                                      tops[3].target_ip = 4;
        JitTrigFn tfn = ckit::jit::CompileTriggerToX64(tops.data(), static_cast<uint32_t>(tops.size()));
        if (!tfn) { printf("[FAIL] CompileTriggerToX64 returned null!\n"); return false; }

        FlatTable tt{};
        VarChunk* tc = TestAllocChunk(&tt, 0);
        tc->val[1] = 500; tc->val[2] = 0; g_flag_ret = false;
        if (!tfn(&tt, nullptr, &rt)) { printf("[FAIL] TrigJIT case 1 failed!\n"); return false; }
        tc->val[1] = 1500; tc->val[2] = 500; g_flag_ret = true;
        if (!tfn(&tt, nullptr, &rt)) { printf("[FAIL] TrigJIT case 2 failed!\n"); return false; }
        tc->val[1] = 1500; tc->val[2] = 500; g_flag_ret = false;
        if (tfn(&tt, nullptr, &rt)) { printf("[FAIL] TrigJIT case 3 failed!\n"); return false; }

        if (!tfn(nullptr, nullptr, &rt)) { printf("[FAIL] TrigJIT null rd_tbl failed!\n"); return false; }

        std::vector<MicroOp> tops2(1);
        memset(tops2.data(), 0, sizeof(MicroOp));
        tops2[0].op = MOP_JZ_CHECK_VAR; tops2[0].flags = MOP_FLAG_INVERT; tops2[0].lhs_id = 1; tops2[0].rhs_id = 2; tops2[0].target_ip = 2;
        JitTrigFn tfn2 = ckit::jit::CompileTriggerToX64(tops2.data(), 1);
        if (!tfn2) { printf("[FAIL] CompileTriggerToX64 inverted var-vs-var returned null!\n"); return false; }
        tc->val[1] = 100; tc->val[2] = 200;
        if (!tfn2(&tt, nullptr, &rt)) { printf("[FAIL] TrigJIT inv var-vs-var (100 < 200) failed!\n"); return false; }
        tc->val[1] = 200; tc->val[2] = 200;
        if (tfn2(&tt, nullptr, &rt)) { printf("[FAIL] TrigJIT inv var-vs-var (200 < 200) failed!\n"); return false; }

        struct DirectTrigArg { int expected; };
        auto direct_cb = [](void* trig, void* scope, uint64_t a3, uint64_t a4) -> bool {
            if (a3 != 0 || a4 != 0) return false;
            auto* d = reinterpret_cast<DirectTrigArg*>(trig);
            return d->expected == static_cast<int>(reinterpret_cast<uintptr_t>(scope));
        };
        using Fn4B = bool(__fastcall*)(void*, void*, uint64_t, uint64_t);
        Fn4B fn_dir = direct_cb;
        DirectTrigArg darg{77};
        std::vector<MicroOp> tops3(1);
        memset(tops3.data(), 0, sizeof(MicroOp));
        tops3[0].op = MOP_JZ_NATIVE_TRIG;
        tops3[0].flags = 0;
        tops3[0].native_ptr = &darg;
        tops3[0].direct_fn = reinterpret_cast<void*>(fn_dir);
        tops3[0].target_ip = 2;
        JitTrigFn tfn3 = ckit::jit::CompileTriggerToX64(tops3.data(), 1, true);
        if (!tfn3) { printf("[FAIL] CompileTriggerToX64 direct_native_calls returned null!\n"); return false; }
        if (!tfn3(nullptr, reinterpret_cast<void*>(uintptr_t(77)), &rt)) {
            printf("[FAIL] TrigJIT direct_native_calls (true case) failed!\n"); return false;
        }
        if (tfn3(nullptr, reinterpret_cast<void*>(uintptr_t(88)), &rt)) {
            printf("[FAIL] TrigJIT direct_native_calls (false case) failed!\n"); return false;
        }
        delete tc;
    }

    srand(0x13561444);
    const int32_t edge_vals[] = {0, 1, -1, 999, -999, 1000, -1000, 12345, -67890,
                                 0x7FFFFFFF, static_cast<int32_t>(0x80000000u), 0x7FFFFF00, -1000000000, 1000000000};
    constexpr int kNumEdges = sizeof(edge_vals) / sizeof(edge_vals[0]);
    for (int trial = 0; trial < 200; ++trial) {
        int32_t a = (trial < 100) ? edge_vals[trial % kNumEdges] : ((rand() << 16) ^ rand());
        int32_t b = (trial < 100) ? edge_vals[(trial / kNumEdges) % kNumEdges] : ((rand() << 16) ^ rand());
        if (b == 0) b = 7;

        std::vector<MicroOp> t_ops(8);
        memset(t_ops.data(), 0, t_ops.size() * sizeof(MicroOp));
        t_ops[0].op = MOP_SET_IMM; t_ops[0].lhs_id = 1; t_ops[0].imm = a;
        t_ops[1].op = MOP_SET_IMM; t_ops[1].lhs_id = 2; t_ops[1].imm = b;
        t_ops[2].op = MOP_ADD_VAR; t_ops[2].lhs_id = 1; t_ops[2].rhs_id = 2;
        t_ops[3].op = MOP_SET_IMM; t_ops[3].lhs_id = 3; t_ops[3].imm = a;
        t_ops[4].op = MOP_SUB_VAR; t_ops[4].lhs_id = 3; t_ops[4].rhs_id = 2;
        t_ops[5].op = MOP_SET_IMM; t_ops[5].lhs_id = 4; t_ops[5].imm = a;
        t_ops[6].op = MOP_MUL_VAR; t_ops[6].lhs_id = 4; t_ops[6].rhs_id = 2;
        t_ops[7].op = MOP_DIV_IMM; t_ops[7].lhs_id = 4; t_ops[7].imm = b;

        JitBlockFn tfn = ckit::jit::CompileBlockToX64(t_ops.data(), static_cast<uint32_t>(t_ops.size()));
        FlatTable ttbl{};
        tfn(&ttbl, &ttbl, nullptr, 0, &rt);
        VarChunk* c0 = ttbl.chunks[0].load();
        int32_t exp_add = eu4::FixedAdd(a, b);
        int32_t exp_sub = eu4::FixedSub(a, b);
        int32_t exp_mul_div = eu4::FixedDiv(eu4::FixedMul(a, b), b);
        if (c0->val[1] != exp_add || c0->val[3] != exp_sub || c0->val[4] != exp_mul_div) {
            printf("[FAIL] JIT bit-exactness mismatch at trial %d (a=%d, b=%d): add=%d/%d sub=%d/%d md=%d/%d\n",
                   trial, a, b, c0->val[1], exp_add, c0->val[3], exp_sub, c0->val[4], exp_mul_div);
            return false;
        }
        delete c0;
    }

    printf("[PASS] Native x64 JIT Compiler verified BIT-EXACT (arithmetic + saturation + div0 + if/else + 200 edge-case trials)!\n");
    return true;
}

static bool RunJitV2FuzzAndWxTests() {
    using namespace ckit::ir;
    JitRuntime rt = {&TestAllocChunk, &TestDivZero, &TestNativeChild, &TestNativeTrig, &TestFlagCb, &TestFlagCb};

    std::vector<MicroOp> check_ops(1);
    memset(check_ops.data(), 0, sizeof(MicroOp));
    check_ops[0].op = MOP_SET_IMM; check_ops[0].lhs_id = 1; check_ops[0].imm = 42000;
    JitBlockFn wx_fn = ckit::jit::CompileBlockToX64(check_ops.data(), 1);
    if (!wx_fn) { printf("[FAIL] JIT v2 W^X compile failed!\n"); return false; }
    uint32_t prot = ckit::jit::GetJitCodeProtectionForTest(reinterpret_cast<const void*>(wx_fn));
    if (!ckit::jit::IsJitWxDualMapped() || prot != PAGE_EXECUTE_READ) {
        printf("[FAIL] JIT W^X check failed: dual=%d prot=0x%X (expected PAGE_EXECUTE_READ=0x20)\n",
               ckit::jit::IsJitWxDualMapped() ? 1 : 0, prot);
        return false;
    }

    static const int32_t kDivisors[] = {
        1, -1, 2, -2, 3, -3, 4, -4, 5, -5, 7, -7, 8, -8, 9, -9, 10, -10,
        12, -12, 16, -16, 25, -25, 32, -32, 64, -64, 100, -100, 125, -125,
        250, -250, 365, -365, 500, -500, 999, -999, 1000, -1000, 1001, -1001,
        2000, -2000, 3000, -3000, 12000, -12000, 365000, -365000,
        0x7FFFFFFF, static_cast<int32_t>(0x80000000u)
    };
    static const int32_t kEdgeA[] = {
        0, 1, -1, 499, -499, 500, -500, 501, -501, 999, -999, 1000, -1000,
        1001, -1001, 1499, -1499, 1500, -1500, 123456, -123456,
        1000000000, -1000000000, 0x7FFFFF00, static_cast<int32_t>(0x80000100u),
        0x7FFFFFFF, static_cast<int32_t>(0x80000000u)
    };

    uint64_t total_checks = 0;
    for (int32_t d : kDivisors) {
        std::vector<MicroOp> ops(7);
        memset(ops.data(), 0, ops.size() * sizeof(MicroOp));
        ops[0].op = MOP_SET_VAR;   ops[0].lhs_id = 3; ops[0].rhs_id = 1;
        ops[1].op = MOP_DIV_IMM;   ops[1].lhs_id = 3; ops[1].imm    = d;
        ops[2].op = MOP_SET_VAR;   ops[2].lhs_id = 4; ops[2].rhs_id = 1;
        ops[3].op = MOP_MUL_IMM;   ops[3].lhs_id = 4; ops[3].imm    = d;
        ops[4].op = MOP_SET_VAR;   ops[4].lhs_id = 5; ops[4].rhs_id = 1;
        ops[5].op = MOP_MOD_IMM;   ops[5].lhs_id = 5; ops[5].imm    = d;
        ops[6].op = MOP_ROUND_IMM; ops[6].lhs_id = 1; ops[6].imm    = (d > 0) ? 1 : ((d < 0) ? -1 : 0);

        JitBlockFn fn = ckit::jit::CompileBlockToX64(ops.data(), static_cast<uint32_t>(ops.size()));
        if (!fn) { printf("[FAIL] JIT v2 compile failed for d=%d\n", d); return false; }

        FlatTable tbl{};
        VarChunk* c0 = TestAllocChunk(&tbl, 0);
        uint32_t rng = 0xCAFEBABEu ^ static_cast<uint32_t>(d * 2654435761u);
        for (int t = 0; t < 500; ++t) {
            int32_t a;
            if (t < static_cast<int>(sizeof(kEdgeA) / sizeof(kEdgeA[0]))) {
                a = kEdgeA[t];
            } else {
                rng = rng * 1664525u + 1013904223u;
                a = static_cast<int32_t>(rng);
            }
            c0->val[1] = a;
            fn(&tbl, &tbl, nullptr, 0, &rt);

            int32_t exp_div = eu4::FixedDiv(a, d);
            int32_t exp_mul = eu4::FixedMul(a, d);
            int32_t exp_mod = eu4::FixedMod(a, d);
            int32_t rmode   = (d > 0) ? 1 : ((d < 0) ? -1 : 0);
            int32_t exp_rnd = eu4::FixedRound(a, rmode);

            if (c0->val[3] != exp_div || c0->val[4] != exp_mul ||
                c0->val[5] != exp_mod || c0->val[1] != exp_rnd) {
                printf("[FAIL] JIT v2 magic-div/mul/mod/round mismatch (a=%d, d=%d): div=%d/%d mul=%d/%d mod=%d/%d rnd=%d/%d\n",
                       a, d, c0->val[3], exp_div, c0->val[4], exp_mul, c0->val[5], exp_mod, c0->val[1], exp_rnd);
                delete c0;
                return false;
            }
            total_checks += 4;
        }
        delete c0;
    }

    {
        std::vector<MicroOp> rops(2);
        memset(rops.data(), 0, rops.size() * sizeof(MicroOp));
        rops[0].op = MOP_SET_VAR;   rops[0].lhs_id = 2; rops[0].rhs_id = 1;
        rops[1].op = MOP_ROUND_IMM; rops[1].lhs_id = 2; rops[1].imm = 0;
        JitBlockFn rfn = ckit::jit::CompileBlockToX64(rops.data(), 2);
        FlatTable tbl{};
        VarChunk* c0 = TestAllocChunk(&tbl, 0);
        for (int32_t a : kEdgeA) {
            c0->val[1] = a;
            rfn(&tbl, &tbl, nullptr, 0, &rt);
            if (c0->val[2] != eu4::FixedRound(a, 0)) {
                printf("[FAIL] JIT v2 MOP_ROUND_IMM(0) mismatch for a=%d: got=%d exp=%d\n",
                       a, c0->val[2], eu4::FixedRound(a, 0));
                delete c0;
                return false;
            }
            ++total_checks;
        }
        delete c0;
    }

    {
        std::vector<MicroOp> qops(2);
        memset(qops.data(), 0, qops.size() * sizeof(MicroOp));
        qops[0].op = MOP_ADD_VAR; qops[0].lhs_id = 1; qops[0].rhs_id = 2;
        qops[1].op = MOP_SUB_VAR; qops[1].lhs_id = 3; qops[1].rhs_id = 4;
        JitBlockFn qfn = ckit::jit::CompileBlockToX64(qops.data(), 2);
        FlatTable tbl{};
        VarChunk* c0 = TestAllocChunk(&tbl, 0);
        c0->val[1] = static_cast<int32_t>(0x80000000u);
        c0->val[2] = static_cast<int32_t>(0x80000000u);
        c0->val[3] = static_cast<int32_t>(0x80000000u);
        c0->val[4] = 1;
        qfn(&tbl, &tbl, nullptr, 0, &rt);
        if (c0->val[1] != eu4::FixedAdd(static_cast<int32_t>(0x80000000u), static_cast<int32_t>(0x80000000u)) ||
            c0->val[3] != eu4::FixedSub(static_cast<int32_t>(0x80000000u), 1)) {
            printf("[FAIL] JIT v2 cold overflow quirk mismatch!\n");
            delete c0;
            return false;
        }
        delete c0;
    }

    // Must flush pending dirty bits BEFORE op_offsets[count], so skipped branches never execute FlushPendingDirtyBits!
    {
        std::vector<MicroOp> bops(3);
        const uint16_t vid = static_cast<uint16_t>((12u << kChunkShift) | 73u);
        bops[0].op = MOP_JZ_CHECK_IMM; bops[0].lhs_id = vid; bops[0].imm = 10;    bops[0].target_ip = 3;
        bops[1].op = MOP_JZ_CHECK_IMM; bops[1].lhs_id = vid; bops[1].imm = 50000; bops[1].target_ip = 3;
        bops[2].op = MOP_SET_IMM;      bops[2].lhs_id = vid; bops[2].imm = 50000;
        JitBlockFn bfn = ckit::jit::CompileBlockToX64(bops.data(), 3);
        if (!bfn) { printf("[FAIL] JIT v2 branch-to-epilogue compile failed\n"); return false; }

        // Case A: chunk 12 is null (v == 0 < 10) -> MUST skip without crashing or allocating or marking dirty!
        FlatTable tbl_skip{};
        bfn(&tbl_skip, &tbl_skip, nullptr, 0, &rt);
        if (tbl_skip.chunks[12] != nullptr || tbl_skip.has_dirty != 0) {
            printf("[FAIL] JIT v2 branch-to-epilogue leaked dirty write on skipped branch!\n");
            return false;
        }
        // Case B: v == 60000 >= 50000 -> MUST execute write and mark present/dirty!
        FlatTable tbl_hit{};
        VarChunk* c12 = TestAllocChunk(&tbl_hit, 12);
        c12->val[73] = 60000;
        bfn(&tbl_hit, &tbl_hit, nullptr, 0, &rt);
        const uint64_t bit = 1ULL << (73u & 63u);
        if (c12->val[73] != 50000 || (c12->present[1] & bit) == 0 || (c12->dirty[1] & bit) == 0 || tbl_hit.has_dirty == 0) {
            printf("[FAIL] JIT v2 branch-to-epilogue missed dirty write on taken branch!\n");
            delete c12;
            return false;
        }
        delete c12;
        ++total_checks;
    }

    printf("[PASS] JIT v2.0 W^X Dual-Mapping (PAGE_EXECUTE_READ) + Magic-Div/Mul/Round/Mod verified BIT-EXACT (%llu checks)!\n",
           static_cast<unsigned long long>(total_checks));
    return true;
}

static bool RunSimdParserGuardPageFuzzTests() {
    auto level = algo::text_simd::DetectSimdLevel();
    const bool has_avx2 = (level == algo::text_simd::SimdLevel::Avx2);

    auto* pages = reinterpret_cast<uint8_t*>(VirtualAlloc(nullptr, 8192, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!pages) { printf("[FAIL] Guard-page VirtualAlloc failed\n"); return false; }
    DWORD old_p = 0;
    if (!VirtualProtect(pages + 4096, 4096, PAGE_NOACCESS, &old_p)) {
        VirtualFree(pages, 0, MEM_RELEASE);
        printf("[FAIL] Guard-page PAGE_NOACCESS failed\n");
        return false;
    }

    static const char kAlpha[] = " \t\r\n\v\f!\"#(),;<=>{}abcXYZ_0123456789.-\\\x00\x7F\x80\xE4\xB8\xAD";
    uint32_t rng = 0x14441821u;
    uint64_t tok_compared = 0;

    if (has_avx2) {
        for (int iter = 0; iter < 3000; ++iter) {
            rng = rng * 1664525u + 1013904223u;
            int32_t len = static_cast<int32_t>(rng % 513u);
            uint8_t* buf = pages + 4096 - len;
            for (int32_t i = 0; i < len; ++i) {
                rng = rng * 1664525u + 1013904223u;
                buf[i] = static_cast<uint8_t>(kAlpha[(rng >> 16) % (sizeof(kAlpha) - 1)]);
            }

            int32_t nl_avx = 0, nl_sca = 0;
            int32_t p_avx = algo::text_simd::SkipWhitespaceAvx2(buf, 0, len, nl_avx);
            p_avx = algo::text_simd::SkipWhitespaceScalar(buf, p_avx, len, nl_avx);
            int32_t p_sca = algo::text_simd::SkipWhitespaceScalar(buf, 0, len, nl_sca);
            if (p_avx != p_sca || nl_avx != nl_sca) {
                printf("[FAIL] SkipWhitespace AVX2 != Scalar at iter=%d len=%d: pos=%d/%d nl=%d/%d\n",
                       iter, len, p_avx, p_sca, nl_avx, nl_sca);
                VirtualFree(pages, 0, MEM_RELEASE);
                return false;
            }

            for (int rna = 0; rna < 2; ++rna) {
                bool reject = (rna != 0);
                int32_t qa = algo::text_simd::ScanQuotedAvx2(buf, 0, len, reject);
                qa = algo::text_simd::ScanQuotedScalar(buf, qa, len, reject);
                int32_t qs = algo::text_simd::ScanQuotedScalar(buf, 0, len, reject);
                if (qa != qs) {
                    printf("[FAIL] ScanQuoted AVX2 != Scalar at iter=%d len=%d rna=%d: %d/%d\n", iter, len, rna, qa, qs);
                    VirtualFree(pages, 0, MEM_RELEASE);
                    return false;
                }
                int32_t ia = algo::text_simd::ScanIdentAvx2(buf, 0, len, reject);
                ia = algo::text_simd::ScanIdentScalar(buf, ia, len, reject);
                int32_t is = algo::text_simd::ScanIdentScalar(buf, 0, len, reject);
                if (ia != is) {
                    printf("[FAIL] ScanIdent AVX2 != Scalar at iter=%d len=%d rna=%d: %d/%d\n", iter, len, rna, ia, is);
                    VirtualFree(pages, 0, MEM_RELEASE);
                    return false;
                }
            }

            int32_t pos = 0, line = 1;
            uint8_t last = 0, pb = 0;
            for (int step = 0; step < 32 && pos <= len; ++step) {
                auto ta = eu4_parser::RunLexerStepForTest(buf, len, pos, line, last, pb, true, false);
                auto ts = eu4_parser::RunLexerStepForTest(buf, len, pos, line, last, pb, false, false);
                if (ta.handled_fast != ts.handled_fast || ta.ret != ts.ret || ta.tok_id != ts.tok_id ||
                    ta.new_pos != ts.new_pos || ta.new_line != ts.new_line || ta.new_last != ts.new_last ||
                    ta.new_putback != ts.new_putback || ta.is_quoted != ts.is_quoted ||
                    strcmp(ta.text, ts.text) != 0) {
                    printf("[FAIL] LexerStep AVX2 != Scalar at iter=%d step=%d\n", iter, step);
                    VirtualFree(pages, 0, MEM_RELEASE);
                    return false;
                }
                ++tok_compared;
                if (!ta.handled_fast || ta.ret == 0) break;
                pos  = ta.new_pos;
                line = ta.new_line;
                last = ta.new_last;
                pb   = ta.new_putback;
            }
        }
    }

    {
        const char* sample = "name = \"\xE5\xA4\xA7\xE6\x98\x8E\" culture = han";
        int32_t slen = static_cast<int32_t>(strlen(sample));
        uint8_t* sbuf = pages + 4096 - slen;
        memcpy(sbuf, sample, static_cast<size_t>(slen));

        auto t1 = eu4_parser::RunLexerStepForTest(sbuf, slen, 0, 1, 0, 0, has_avx2, true);
        if (!t1.handled_fast || strcmp(t1.text, "name") != 0) {
            printf("[FAIL] Unicode-coexist ASCII token 1 failed!\n");
            VirtualFree(pages, 0, MEM_RELEASE);
            return false;
        }
        auto t2 = eu4_parser::RunLexerStepForTest(sbuf, slen, t1.new_pos, t1.new_line, t1.new_last, t1.new_putback, has_avx2, true);
        if (!t2.handled_fast || strcmp(t2.text, "=") != 0) {
            printf("[FAIL] Unicode-coexist '=' token failed!\n");
            VirtualFree(pages, 0, MEM_RELEASE);
            return false;
        }
        // Next token is UTF-8 Chinese quoted string: MUST return handled_fast=false with untouched stream!
        auto t3 = eu4_parser::RunLexerStepForTest(sbuf, slen, t2.new_pos, t2.new_line, t2.new_last, t2.new_putback, has_avx2, true);
        if (t3.handled_fast || t3.new_pos != t2.new_pos || t3.new_line != t2.new_line ||
            t3.new_last != t2.new_last || t3.new_putback != t2.new_putback) {
            printf("[FAIL] Unicode-coexist non-ASCII fallback mutated stream or failed to yield!\n");
            VirtualFree(pages, 0, MEM_RELEASE);
            return false;
        }
    }

    VirtualFree(pages, 0, MEM_RELEASE);
    printf("[PASS] P1 SIMD(%s) Guard-Page Fuzz (3,000 buffers / %llu tokens, 0 over-reads) + Unicode Coexistence verified!\n",
           has_avx2 ? "AVX2" : "Scalar", static_cast<unsigned long long>(tok_compared));
    return true;
}

static bool RunP2FixedPointFuzzTests() {
    uint32_t rng = 0x20260405u;
    char buf[32];
    for (int i = 0; i < 500000; ++i) {
        rng = rng * 1664525u + 1013904223u;
        int32_t whole = static_cast<int32_t>(rng % 1000000u);
        rng = rng * 1664525u + 1013904223u;
        int32_t frac = static_cast<int32_t>(rng % 1000u);
        bool neg = ((rng >> 30) & 1u) != 0;
        int mode = static_cast<int>((rng >> 28) & 3u);
        if (mode == 0) {
            sprintf_s(buf, "%s%d", neg ? "-" : "", whole);
            frac = 0;
        } else if (mode == 1) {
            sprintf_s(buf, "%s%d.%03d", neg ? "-" : "", whole, frac);
        } else if (mode == 2) {
            int f2 = frac / 10;
            sprintf_s(buf, "%s%d.%02d", neg ? "-" : "", whole, f2);
            frac = f2 * 10;
        } else {
            int extra = static_cast<int>((rng >> 20) % 100u);
            sprintf_s(buf, "%s%d.%03d%02d", neg ? "-" : "", whole, frac, extra);
        }
        int32_t exp = whole * 1000 + frac;
        if (neg) exp = -exp;
        int32_t got = 0;
        if (!eu4_parser::FastParseFixedPointAscii(buf, got) || got != exp) {
            printf("[FAIL] P2 fuzz mismatch on '%s': got=%d exp=%d\n", buf, got, exp);
            return false;
        }
    }
    printf("[PASS] P2 FastParseFixedPointAscii 500,000-string differential fuzz verified BIT-EXACT!\n");
    return true;
}

static bool RunAsyncLoggerStressTests() {
    char tmp_dir[MAX_PATH]{};
    GetTempPathA(MAX_PATH, tmp_dir);
    char log_file[MAX_PATH]{};
    sprintf_s(log_file, "%seu4_perf_v2_asynclog_test_%lu.log", tmp_dir, static_cast<unsigned long>(GetCurrentProcessId()));
    DeleteFileA(log_file);

    eng::log::InitAsyncLogger();
    eng::log::StartBackgroundDrainThread();
    uint32_t ch = eng::log::RegisterChannel(log_file);
    if (ch == eng::log::kInvalidChannel) {
        printf("[FAIL] AsyncLogger RegisterChannel failed\n");
        return false;
    }

    constexpr int kThreads = 8;
    constexpr int kPerThread = 2000;
    std::vector<std::thread> ths;
    for (int t = 0; t < kThreads; ++t) {
        ths.emplace_back([ch, t]() {
            char line[96];
            for (int i = 0; i < kPerThread; ++i) {
                sprintf_s(line, "T%02d_LINE_%05d_PAYLOAD_OK", t, i);
                eng::log::AppendLine(ch, line);
            }
        });
    }
    for (auto& th : ths) th.join();
    eng::log::FlushAll();
    eng::log::ShutdownAsyncLogger(false);

    FILE* f = nullptr;
    if (fopen_s(&f, log_file, "rb") != 0 || !f) {
        printf("[FAIL] AsyncLogger output file missing!\n");
        return false;
    }
    int line_cnt = 0;
    char rbuf[256];
    while (fgets(rbuf, sizeof(rbuf), f)) {
        if (strncmp(rbuf, "T", 1) == 0 && strstr(rbuf, "_PAYLOAD_OK") != nullptr) {
            ++line_cnt;
        }
    }
    fclose(f);
    DeleteFileA(log_file);

    if (line_cnt != kThreads * kPerThread) {
        printf("[FAIL] AsyncLogger line count mismatch: got=%d exp=%d\n", line_cnt, kThreads * kPerThread);
        return false;
    }
    printf("[PASS] Lock-Free 8-Thread SPSC AsyncLogger Stress Test verified (%d/%d lines intact, 0 lost)!\n",
           line_cnt, kThreads * kPerThread);
    return true;
}

static bool RunModDetectV2AndCompatTests() {
    {
        std::string json = R"({"enabled_mods":["mod/[CN] M&T [3.0] \"Test\".mod","mod/normal_mod.mod"]})";
        std::vector<std::string> mods;
        ckit::mod::ParseDlcLoadJson(json, mods);
        if (mods.size() != 2 || mods[0] != "mod/[CN] M&T [3.0] \"Test\".mod" || mods[1] != "mod/normal_mod.mod") {
            printf("[FAIL] ModDetect JSON ']' parser failed (count=%zu, m0='%s')\n",
                   mods.size(), mods.empty() ? "" : mods[0].c_str());
            return false;
        }
    }

    {
        wchar_t tmp_dir[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tmp_dir);
        wchar_t zip_path[MAX_PATH]{};
        swprintf_s(zip_path, L"%seu4_perf_v2_test_%lu.zip", tmp_dir, static_cast<unsigned long>(GetCurrentProcessId()));

        std::vector<uint8_t> z;
        auto put16 = [&](uint16_t v) { z.push_back(static_cast<uint8_t>(v)); z.push_back(static_cast<uint8_t>(v >> 8)); };
        auto put32 = [&](uint32_t v) {
            z.push_back(static_cast<uint8_t>(v)); z.push_back(static_cast<uint8_t>(v >> 8));
            z.push_back(static_cast<uint8_t>(v >> 16)); z.push_back(static_cast<uint8_t>(v >> 24));
        };
        uint32_t cd_off = 0;
        constexpr uint32_t kNumEntries = 12;
        for (uint32_t i = 0; i < kNumEntries; ++i) {
            char ename[64];
            sprintf_s(ename, "common/scripted_effects/SYS-Test%02u.txt", i);
            uint16_t nlen = static_cast<uint16_t>(strlen(ename));
            put32(0x02014B50u);
            put16(20); put16(20); put16(0); put16(0);
            put16(0); put16(0);
            put32(0);
            put32(100000u);
            put32(250000u);
            put16(nlen); put16(0); put16(0); put16(0); put16(0);
            put32(0); put32(0);
            for (uint16_t k = 0; k < nlen; ++k) z.push_back(static_cast<uint8_t>(ename[k]));
        }
        uint32_t cd_sz = static_cast<uint32_t>(z.size()) - cd_off;
        put32(0x06054B50u);
        put16(0); put16(0);
        put16(static_cast<uint16_t>(kNumEntries)); put16(static_cast<uint16_t>(kNumEntries));
        put32(cd_sz); put32(cd_off);
        put16(0);

        HANDLE hf = CreateFileW(zip_path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD w = 0;
        if (hf != INVALID_HANDLE_VALUE) {
            WriteFile(hf, z.data(), static_cast<DWORD>(z.size()), &w, nullptr);
            CloseHandle(hf);
        }
        uint32_t se_f = 0, sys_f = 0;
        uint64_t se_b = 0;
        bool ok = ckit::mod::InspectZipArchive(zip_path, eu4::DefaultModProfileConfig(), se_f, sys_f, se_b);
        DeleteFileW(zip_path);
        if (!ok || se_f != 12 || sys_f != 12 || se_b != 12ULL * 250000ULL) {
            printf("[FAIL] ZIP EOCD reader failed: ok=%d se=%u sys=%u bytes=%llu\n",
                   ok ? 1 : 0, se_f, sys_f, static_cast<unsigned long long>(se_b));
            return false;
        }
    }

    {
        uint8_t clean_bytes[16] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0xC3};
        auto c_res = eng::compat::InspectTargetOwnership(reinterpret_cast<uintptr_t>(clean_bytes), 0);
        if (c_res.kind != eng::compat::OwnerKind::Clean) {
            printf("[FAIL] CompatShield misclassified clean bytes!\n");
            return false;
        }
        uint8_t jmp_ff25[16]{};
        jmp_ff25[0] = 0xFF; jmp_ff25[1] = 0x25;
        uint64_t sleep_addr = reinterpret_cast<uint64_t>(GetProcAddress(GetModuleHandleA("kernel32.dll"), "Sleep"));
        memcpy(jmp_ff25 + 6, &sleep_addr, 8);
        auto f_res = eng::compat::InspectTargetOwnership(reinterpret_cast<uintptr_t>(jmp_ff25), 0);
        if (f_res.kind != eng::compat::OwnerKind::ForeignModule || !f_res.owner_mod[0]) {
            printf("[FAIL] CompatShield failed to resolve FF 25 foreign module (kind=%u, mod='%s')\n",
                   static_cast<unsigned>(f_res.kind), f_res.owner_mod);
            return false;
        }
        uint8_t jmp_abs12[16]{};
        jmp_abs12[0] = 0x48; jmp_abs12[1] = 0xB8;
        memcpy(jmp_abs12 + 2, &sleep_addr, 8);
        jmp_abs12[10] = 0xFF; jmp_abs12[11] = 0xE0;
        auto f_res2 = eng::compat::InspectTargetOwnership(reinterpret_cast<uintptr_t>(jmp_abs12), 0);
        if (f_res2.kind != eng::compat::OwnerKind::ForeignModule) {
            printf("[FAIL] CompatShield failed to resolve 48 B8 FF E0 foreign module!\n");
            return false;
        }
    }

    eng::os::InitOsTune();
    const auto& topo = eng::os::GetTopologyInfo();
    if (topo.logical_cpus == 0) {
        printf("[FAIL] OSTune reported 0 logical CPUs!\n");
        return false;
    }

    printf("[PASS] ModDetect v2 (JSON ']' + ZIP EOCD) + CompatShield + OSTune (%s) verified!\n", topo.summary);
    return true;
}

static bool RunSlabStressTests() {
    if (!eng::slab::InitSlabArenaForTest()) {
        printf("[FAIL] InitSlabArenaForTest failed!\n");
        return false;
    }

    for (size_t sz = 0; sz <= 1024; ++sz) {
        void* p = eng::slab::TestSlabAlloc(sz, true);
        if (!p || !eng::slab::TestIsInSlabArena(p)) {
            printf("[FAIL] SlabAlloc(%zu) failed!\n", sz);
            return false;
        }
        if ((reinterpret_cast<uintptr_t>(p) & 15ULL) != 0) {
            printf("[FAIL] SlabAlloc(%zu) NOT 16-byte aligned: %p!\n", sz, p);
            return false;
        }
        size_t bsz = eng::slab::TestSlabSize(p);
        if (bsz < (sz ? sz : 16) || (bsz & 15) != 0) {
            printf("[FAIL] SlabSize(%zu) invalid: %zu!\n", sz, bsz);
            return false;
        }
        auto* bytes = reinterpret_cast<uint8_t*>(p);
        for (size_t i = 0; i < sz; ++i) {
            if (bytes[i] != 0) { printf("[FAIL] HEAP_ZERO_MEMORY violated at sz=%zu off=%zu!\n", sz, i); return false; }
            bytes[i] = static_cast<uint8_t>((i ^ sz) & 0xFF);
        }

        void* ip_same = eng::slab::TestSlabReAlloc(p, bsz, false, true);
        if (ip_same != p) { printf("[FAIL] ReAlloc IN_PLACE same failed at sz=%zu!\n", sz); return false; }
        if (bsz < 1024) {
            void* ip_grow = eng::slab::TestSlabReAlloc(p, bsz + 1, false, true);
            if (ip_grow != nullptr) { printf("[FAIL] ReAlloc IN_PLACE grow should return null!\n"); return false; }
        }

        size_t new_sz = (sz <= 512) ? (sz + 177) : 1024;
        void* p2 = eng::slab::TestSlabReAlloc(p, new_sz, true, false);
        if (!p2 || (reinterpret_cast<uintptr_t>(p2) & 15ULL) != 0) {
            printf("[FAIL] ReAlloc(%zu -> %zu) failed!\n", sz, new_sz);
            return false;
        }
        auto* b2 = reinterpret_cast<uint8_t*>(p2);
        for (size_t i = 0; i < sz; ++i) {
            if (b2[i] != static_cast<uint8_t>((i ^ sz) & 0xFF)) {
                printf("[FAIL] ReAlloc data corruption at sz=%zu i=%zu!\n", sz, i);
                return false;
            }
        }
        eng::slab::TestSlabFree(p2);
    }

    static constexpr int kThreads = 16;
    static constexpr int kOpsPerThread = 50000;
    static constexpr int kCrossSlots = 4096;
    std::vector<std::atomic<void*>> cross_q(kCrossSlots);
    for (int i = 0; i < kCrossSlots; ++i) cross_q[i].store(nullptr, std::memory_order_relaxed);
    std::atomic<bool> failed{false};

    std::vector<std::thread> workers;
    for (int t = 0; t < kThreads; ++t) {
        workers.emplace_back([t, &cross_q, &failed]() {
            uint32_t rng = 0x13560001u + static_cast<uint32_t>(t) * 2654435761u;
            void* local_ring[64]{};
            uint8_t local_pat[64]{};
            size_t local_sz[64]{};
            for (int i = 0; i < kOpsPerThread; ++i) {
                rng = rng * 1664525u + 1013904223u;
                size_t sz = (rng % 1024u) + 1u;
                uint8_t pat = static_cast<uint8_t>((rng >> 16) ^ t);
                void* p = eng::slab::TestSlabAlloc(sz, false);
                if (!p || (reinterpret_cast<uintptr_t>(p) & 15ULL) != 0) {
                    failed.store(true, std::memory_order_relaxed);
                    return;
                }
                memset(p, pat, sz);

                int slot = i & 63;
                if (local_ring[slot]) {
                    auto* b = reinterpret_cast<uint8_t*>(local_ring[slot]);
                    if (b[0] != local_pat[slot] || b[local_sz[slot] - 1] != local_pat[slot]) {
                        failed.store(true, std::memory_order_relaxed);
                        return;
                    }

                    if ((rng & 1u) == 0) {
                        eng::slab::TestSlabFree(local_ring[slot]);
                    } else {
                        int cidx = static_cast<int>((rng >> 8) & (kCrossSlots - 1));
                        void* prev = cross_q[cidx].exchange(local_ring[slot], std::memory_order_acq_rel);
                        if (prev) eng::slab::TestSlabFree(prev);
                    }
                }
                local_ring[slot] = p;
                local_pat[slot] = pat;
                local_sz[slot] = sz;
            }
            for (int s = 0; s < 64; ++s) {
                if (local_ring[s]) eng::slab::TestSlabFree(local_ring[s]);
            }
        });
    }
    for (auto& th : workers) th.join();
    for (int i = 0; i < kCrossSlots; ++i) {
        void* p = cross_q[i].exchange(nullptr, std::memory_order_acq_rel);
        if (p) eng::slab::TestSlabFree(p);
    }

    for (int r = 0; r < 8; ++r) {
        std::thread([&failed]() {
            void* ptrs[256]{};
            for (int i = 0; i < 256; ++i) {
                ptrs[i] = eng::slab::TestSlabAlloc(64, true);
                if (!ptrs[i]) failed.store(true, std::memory_order_relaxed);
            }
            for (int i = 0; i < 256; ++i) eng::slab::TestSlabFree(ptrs[i]);
        }).join();
    }

    if (failed.load()) {
        printf("[FAIL] 16-thread Slab stress test detected corruption or alignment fault!\n");
        return false;
    }
    auto ss = eng::slab::GetSlabStats();
    if (!eng::slab::TestVerifyNtdllPrologues()) return false;
    printf("[PASS] 16-Thread Microsoft mimalloc v2.1.9 Stress Test + ntdll Rtl*Heap Prologue Verify passed (commit=%llu MB, peak=%llu MB)!\n",
           static_cast<unsigned long long>(ss.current_commit_mb),
           static_cast<unsigned long long>(ss.peak_commit_mb));
    return true;
}

bool RunV21ZipAndCrLfTests() {
    {
        bool has_avx2 = (algo::text_simd::DetectSimdLevel() == algo::text_simd::SimdLevel::Avx2);
        const char* edge_cases[] = {
            "",
            "no_cr_at_all_pure_lf\nline2\nline3\n",
            "windows\r\nlines\r\nhere\r\n",
            "lone_cr\rkept\r\nstripped\r\r\ndouble\r",
            "\r",
            "\r\n",
            "\n\r",
        };
        for (const char* tc : edge_cases) {
            size_t len = strlen(tc);
            std::vector<uint8_t> out_s(len + 4), out_a(len + 4);
            bool carry_s = false, carry_a = false;
            size_t ns = algo::text_simd::NormalizeCrLfScalar(
                reinterpret_cast<const uint8_t*>(tc), len, out_s.data(), carry_s);
            if (has_avx2) {
                size_t na = algo::text_simd::NormalizeCrLfAvx2(
                    reinterpret_cast<const uint8_t*>(tc), len, out_a.data(), carry_a);
                if (na == static_cast<size_t>(-1)) {
                    if (ns != len || carry_s || carry_a || (len > 0 && memcmp(out_s.data(), tc, len) != 0)) {
                        printf("[FAIL] NormalizeCrLfAvx2 zero-copy mismatch on edge case!\n");
                        return false;
                    }
                } else if (na != ns || carry_s != carry_a || (ns > 0 && memcmp(out_s.data(), out_a.data(), ns) != 0)) {
                    printf("[FAIL] NormalizeCrLfAvx2 mismatch on edge case (ns=%zu na=%zu)!\n", ns, na);
                    return false;
                }
            }
        }
        uint32_t rng = 0x51A7BEEFu;
        std::vector<uint8_t> stream;
        stream.reserve(131072);
        for (int i = 0; i < 131072; ++i) {
            rng = rng * 1664525u + 1013904223u;
            uint32_t m = rng & 31u;
            if (m == 0) stream.push_back('\r');
            else if (m == 1) stream.push_back('\n');
            else stream.push_back(static_cast<uint8_t>('a' + (rng % 26u)));
        }
        std::vector<uint8_t> full_s, full_a;
        bool cs = false, ca = false;
        size_t pos = 0;
        while (pos < stream.size()) {
            rng = rng * 1664525u + 1013904223u;
            size_t step = (std::min)(stream.size() - pos, static_cast<size_t>((rng % 700u) + 1u));
            std::vector<uint8_t> bs(step + 4), ba(step + 4);
            size_t ns = algo::text_simd::NormalizeCrLfScalar(stream.data() + pos, step, bs.data(), cs);
            full_s.insert(full_s.end(), bs.data(), bs.data() + ns);
            if (has_avx2) {
                size_t na = algo::text_simd::NormalizeCrLfAvx2(stream.data() + pos, step, ba.data(), ca);
                if (na == static_cast<size_t>(-1)) {
                    full_a.insert(full_a.end(), stream.data() + pos, stream.data() + pos + step);
                } else {
                    full_a.insert(full_a.end(), ba.data(), ba.data() + na);
                }
            }
            pos += step;
        }
        if (cs) full_s.push_back('\r');
        if (has_avx2) {
            if (ca) full_a.push_back('\r');
            if (full_s != full_a) {
                printf("[FAIL] NormalizeCrLfAvx2 chunk-boundary fuzz mismatch (s=%zu a=%zu)!\n",
                       full_s.size(), full_a.size());
                return false;
            }
        }
        printf("[PASS] v2.1 P5C NormalizeCrLfAvx2 vs Scalar 128KB chunk-boundary fuzz verified BIT-EXACT!\n");
    }

    {
        std::string small_txt = "EU4txt\ndate=1444.11.11\nplayer=\"MNG\"\n";
        for (int i = 0; i < 400; ++i) small_txt += "province_id=1816 tax=12.345 prod=10.000 manp=8.500\n";
        std::vector<uint8_t> comp_s;
        uint32_t crc_s = 0;
        if (!eu4_zip::ParallelDeflateRaw(
                reinterpret_cast<const uint8_t*>(small_txt.data()), small_txt.size(),
                3, 0xFFFFFFFFu, 8, comp_s, crc_s)) {
            printf("[FAIL] ParallelDeflateRaw small input failed!\n");
            return false;
        }
        std::vector<uint8_t> dec_s(small_txt.size());
        if (!eu4_zip::FastInflateRaw(comp_s.data(), comp_s.size(), dec_s.data(), dec_s.size(), crc_s) ||
            memcmp(dec_s.data(), small_txt.data(), small_txt.size()) != 0) {
            printf("[FAIL] FastInflateRaw small round-trip or CRC mismatch!\n");
            return false;
        }

        std::vector<uint8_t> big_save;
        big_save.reserve(6u * 1024u * 1024u + 1024u);
        char line[128];
        for (int p = 1; p <= 80000; ++p) {
            int n = sprintf_s(line, "-%d={\n\towner=\"MNG\"\n\tvariables={\n\t\tpop=%d.%03d\n\t}\n}\n",
                              p, (p * 17) % 999, (p * 31) % 1000);
            big_save.insert(big_save.end(), reinterpret_cast<uint8_t*>(line), reinterpret_cast<uint8_t*>(line) + n);
        }

        LARGE_INTEGER freq{}, t0{}, t1{}, t2{};
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&t0);
        std::vector<uint8_t> comp_b;
        uint32_t crc_b = 0;
        if (!eu4_zip::ParallelDeflateRaw(big_save.data(), big_save.size(), 3, 0xFFFFFFFFu, 8, comp_b, crc_b)) {
            printf("[FAIL] ParallelDeflateRaw 8-thread multi-chunk failed!\n");
            return false;
        }
        QueryPerformanceCounter(&t1);

        std::vector<uint8_t> comp_1t;
        uint32_t crc_1t = 0;
        if (!eu4_zip::ParallelDeflateRaw(big_save.data(), big_save.size(), 3, 0xFFFFFFFFu, 1, comp_1t, crc_1t) ||
            crc_1t != crc_b) {
            printf("[FAIL] ParallelDeflateRaw 1-thread vs 8-thread CRC mismatch (0x%08X vs 0x%08X)!\n", crc_1t, crc_b);
            return false;
        }

        std::vector<uint8_t> dec_b(big_save.size());
        QueryPerformanceCounter(&t1);
        if (!eu4_zip::FastInflateRaw(comp_b.data(), comp_b.size(), dec_b.data(), dec_b.size(), crc_b) ||
            dec_b != big_save) {
            printf("[FAIL] FastInflateRaw 8-thread multi-chunk round-trip mismatch!\n");
            return false;
        }
        QueryPerformanceCounter(&t2);

        double def_ms = 1000.0 * static_cast<double>(t1.QuadPart - t0.QuadPart) / static_cast<double>(freq.QuadPart);
        double inf_ms = 1000.0 * static_cast<double>(t2.QuadPart - t1.QuadPart) / static_cast<double>(freq.QuadPart);
        printf("[PASS] v2.1 ZipAccel 8-thread zlib-ng Deflate + libdeflate Inflate BIT-EXACT (%.2f MB -> %.2f MB, crc=0x%08X, inf=%.1f ms, total=%.1f ms)!\n",
               static_cast<double>(big_save.size()) / (1024.0 * 1024.0),
               static_cast<double>(comp_b.size()) / (1024.0 * 1024.0),
               crc_b, inf_ms, def_ms);
    }

    {
        uint64_t k1 = eu4_simcache::PackRelStrengthKey(12, 34, 1, 0x015u);
        uint64_t k2 = eu4_simcache::PackRelStrengthKey(12, 34, 1, 0x014u);
        uint64_t k3 = eu4_simcache::PackRelStrengthKey(34, 12, 1, 0x015u);
        uint64_t k4 = eu4_simcache::PackRelStrengthKey(-1, 34, 1, 0x015u);
        if (k1 == k2 || k1 == k3 || k1 == k4 || k2 == k3) {
            printf("[FAIL] v2.2 PackRelStrengthKey collision!\n");
            return false;
        }
        eu4_simcache::InvalidateSimCachesGlobal();
        uint64_t m1 = eu4_simcache::PackMilAccessKey(12, 34, 1, 0, 1);
        uint64_t m2 = eu4_simcache::PackMilAccessKey(12, 34, 1, 1, 1);
        uint64_t m3 = eu4_simcache::PackMilAccessKey(34, 12, 1, 0, 1);
        uint64_t m4 = eu4_simcache::PackMilAccessKey(12, 34, 0, 0, 1);
        if (m1 == m2 || m1 == m3 || m1 == m4 || m2 == m3) {
            printf("[FAIL] v3.5 PackMilAccessKey collision!\n");
            return false;
        }
        eu4_simcache::BeginMilAccessMutation();
        eu4_simcache::EndMilAccessMutation();
        uint64_t a1 = eu4_simcache::PackAdjDepthKey(100, 0, 42, 0);
        uint64_t a2 = eu4_simcache::PackAdjDepthKey(100, 0, 42, 1);
        uint64_t a3 = eu4_simcache::PackAdjDepthKey(100, 1, 42, 0);
        uint64_t a4 = eu4_simcache::PackAdjDepthKey(100, 0, 43, 0);
        uint64_t a5 = eu4_simcache::PackAdjDepthKey(101, 0, 42, 0);
        uint64_t a6 = eu4_simcache::PackAdjDepthKey(0xFFFFu, 15u, 0xFFFFu, 1u);
        if (a1 == a2 || a1 == a3 || a1 == a4 || a1 == a5 || a2 == a3 || (a6 >> 37) != 0ULL) {
            printf("[FAIL] Wave3 PackAdjDepthKey collision or overflow!\n");
            return false;
        }
        eu4_simcache::NotifyAiProvDesireMutated();
        printf("[PASS] v2.2+v3.5+Wave3 SimCache RelStrength + MilAccess + AdjDepth key packing & O(1) epoch invalidation verified!\n");
    }

    {
        if (eu4::FixedSqrt(-5000) != 0 || eu4::FixedSqrt(0) != 0 ||
            eu4::FixedSqrt(1) != 43 || eu4::FixedSqrt(1000) != 1001 ||
            eu4::FixedSqrt(4000) != 2000 || eu4::FixedSqrt(9000) != 3001 ||
            eu4::FixedSqrt(1000000) != 31623) {
            printf("[FAIL] v3.0 FixedSqrt edge case mismatch!\n");
            return false;
        }

        std::vector<ckit::ir::MicroOp> ops(10);
        ops[0].op = ckit::ir::MOP_SET_IMM;      ops[0].lhs_id = 1; ops[0].imm = 0;
        ops[1].op = ckit::ir::MOP_SET_IMM;      ops[1].lhs_id = 2; ops[1].imm = 10000;
        ops[2].op = ckit::ir::MOP_LOOP_INIT;    ops[2].imm = 100000;
        ops[3].op = ckit::ir::MOP_JZ_CHECK_IMM; ops[3].lhs_id = 2; ops[3].imm = 1000; ops[3].target_ip = 7;
        ops[4].op = ckit::ir::MOP_ADD_IMM;      ops[4].lhs_id = 1; ops[4].imm = 2000;
        ops[5].op = ckit::ir::MOP_SUB_IMM;      ops[5].lhs_id = 2; ops[5].imm = 1000;
        ops[6].op = ckit::ir::MOP_LOOP_DEC_JNZ; ops[6].target_ip = 3;
        ops[7].op = ckit::ir::MOP_MUL_IMM;      ops[7].lhs_id = 1; ops[7].imm = 2000;
        ops[8].op = ckit::ir::MOP_DIV_IMM;      ops[8].lhs_id = 1; ops[8].imm = 10000;
        ops[9].op = ckit::ir::MOP_SQRT;         ops[9].lhs_id = 1;

        auto jit_fn = ckit::jit::CompileBlockToX64(ops.data(), static_cast<uint32_t>(ops.size()));
        if (!jit_fn) {
            printf("[FAIL] v3.0 JIT failed to compile Whole-Loop + SQRT block!\n");
            return false;
        }
        ckit::ir::FlatTable tbl{};
        ckit::ir::VarChunk chunk{};
        tbl.chunks[0].store(&chunk, std::memory_order_relaxed);
        ckit::ir::JitRuntime rt{};
        rt.sqrt_cb = [](int32_t x) -> int32_t { return eu4::FixedSqrt(x); };
        jit_fn(&tbl, &tbl, nullptr, 0, &rt);
        if (chunk.val[1] != 2000 || chunk.val[2] != 0) {
            printf("[FAIL] v3.0 JIT Whole-Loop + KnownNodeAspects + SQRT wrong result: var1=%d (exp 2000), var2=%d (exp 0)!\n",
                   chunk.val[1], chunk.val[2]);
            return false;
        }

        if (algo::bitset_simd::HasVarSimdAvx2()) {
            uint32_t rng = 0xC0FFEE99u;
            for (int t = 0; t < 1000; ++t) {
                rng = rng * 1664525u + 1013904223u;
                size_t len = rng % 160u;
                std::vector<uint16_t> arr(len);
                for (size_t i = 0; i < len; ++i) {
                    rng = rng * 1664525u + 1013904223u;
                    arr[i] = static_cast<uint16_t>(rng & 0x1FFu);
                }
                uint16_t needle = static_cast<uint16_t>((rng >> 16) & 0x1FFu);
                bool rs = algo::bitset_simd::ScanU16ArrayScalar(arr.data(), arr.data() + len, needle);
                bool ra = algo::bitset_simd::ScanU16ArrayAvx2(arr.data(), arr.data() + len, needle);
                if (rs != ra) {
                    printf("[FAIL] v3.0 ScanU16ArrayAvx2 mismatch (len=%zu, needle=%u)!\n", len, needle);
                    return false;
                }
            }
            for (int t = 0; t < 2000; ++t) {
                uint64_t st[4], rq[4];
                for (int w = 0; w < 4; ++w) {
                    rng = rng * 1664525u + 1013904223u;
                    st[w] = (static_cast<uint64_t>(rng) << 32) ^ (rng * 2654435761u);
                    rng = rng * 1664525u + 1013904223u;
                    rq[w] = (t & 1) ? (st[w] & ((static_cast<uint64_t>(rng) << 16) | 0xFFULL)) : (static_cast<uint64_t>(rng) << 11);
                }
                bool bs = algo::bitset_simd::BitsetHasAll256Scalar(st, rq);
                bool ba = algo::bitset_simd::BitsetHasAll256Avx2(st, rq);
                if (bs != ba) {
                    printf("[FAIL] v3.0 BitsetHasAll256Avx2 mismatch!\n");
                    return false;
                }
            }
        }
        printf("[PASS] v3.0 JIT Whole-Loop + KnownNodeAspects + FixedSqrt + var_simd_avx2 (3,000 fuzz trials) verified BIT-EXACT!\n");
    }
    return true;
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    auto d1 = eu4::DecodeEu4Date(55678560);
    auto d2 = eu4::DecodeEu4Date(55678560 + 31 * 24);
    auto d3 = eu4::DecodeEu4Date(55678560 + 364 * 24);
    if (d1.year != 1356 || d1.month != 1 || d1.day != 1 ||
        d2.year != 1356 || d2.month != 2 || d2.day != 1 ||
        d3.year != 1356 || d3.month != 12 || d3.day != 31) {
        printf("[FAIL] CDate decoder mismatch\n");
        return 1;
    }
    printf("[PASS] CDate decoder exact\n");

    if (eu4::FixedRound(1200, 1) != 2000 || eu4::FixedRound(1000, 1) != 1000 ||
        eu4::FixedRound(-1200, 1) != -1000 || eu4::FixedRound(1500, 0) != 2000 ||
        eu4::FixedRound(1499, 0) != 1000 || eu4::FixedRound(-1500, 0) != -2000 ||
        eu4::FixedRound(1900, -1) != 1000 || eu4::FixedRound(-1200, -1) != -2000 ||
        eu4::FixedMod(5500, 2000) != 1500 || eu4::FixedMod(5500, 0) != 0) {
        printf("[FAIL] FixedRound / FixedMod exactness failed!\n");
        return 1;
    }
    printf("[PASS] FixedRound & FixedMod verified BIT-EXACT!\n");

    if (!RunJitUnitTests()) return 1;
    if (!RunJitV2FuzzAndWxTests()) return 1;
    if (!RunSimdParserGuardPageFuzzTests()) return 1;
    if (!RunP2FixedPointFuzzTests()) return 1;
    if (!RunAsyncLoggerStressTests()) return 1;
    if (!RunModDetectV2AndCompatTests()) return 1;
    if (!RunSlabStressTests()) return 1;
    if (!RunV21ZipAndCrLfTests()) return 1;

    {
        auto det = ckit::mod::DetectActiveModProfile(nullptr, eu4::DefaultModProfileConfig());
        printf("[PASS] Smart Mod Auto-Detector ran cleanly: heavy_script=%d (%s%s%s)\n",
               det.is_heavy_script ? 1 : 0,
               det.matched_mod_name[0] ? det.matched_mod_name : "none",
               det.reason[0] ? " | " : "",
               det.reason);
    }

    std::string eu4_path;
    if (argc >= 2 && argv[1] && argv[1][0]) {
        eu4_path = argv[1];
    } else {
        char env_buf[MAX_PATH] = {};
        if (GetEnvironmentVariableA("EU4_EXE_PATH", env_buf, MAX_PATH) > 0) {
            eu4_path = env_buf;
        } else {
            const char* candidates[] = {
                "C:\\Program Files (x86)\\Steam\\steamapps\\common\\Europa Universalis IV\\eu4.exe",
                "D:\\SteamLibrary\\steamapps\\common\\Europa Universalis IV\\eu4.exe",
                "E:\\SteamLibrary\\steamapps\\common\\Europa Universalis IV\\eu4.exe",
                "F:\\SteamLibrary\\steamapps\\common\\Europa Universalis IV\\eu4.exe"
            };
            for (const char* cand : candidates) {
                if (GetFileAttributesA(cand) != INVALID_FILE_ATTRIBUTES) {
                    eu4_path = cand;
                    break;
                }
            }
        }
    }

    FILE* f = nullptr;
    if (eu4_path.empty() || fopen_s(&f, eu4_path.c_str(), "rb") != 0 || !f) {
        printf("[SKIP] eu4.exe not found (pass path as argv[1] or set EU4_EXE_PATH to verify binary RVAs).\n");
    } else {
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::vector<unsigned char> pe(static_cast<size_t>(sz));
    fread(pe.data(), 1, pe.size(), f);
    fclose(f);

    if (pe.size() >= sizeof(IMAGE_DOS_HEADER)) {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(pe.data());
        if (dos->e_magic == IMAGE_DOS_SIGNATURE && static_cast<size_t>(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS64) <= pe.size()) {
            const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(pe.data() + dos->e_lfanew);
            if (nt->Signature == IMAGE_NT_SIGNATURE) {
                auto sf = eu4::InitRvaTableForPe(nt->OptionalHeader.SizeOfImage, nt->FileHeader.TimeDateStamp);
                if (sf == eu4::Storefront::Unknown) {
                    const auto* sec = IMAGE_FIRST_SECTION(nt);
                    uint32_t t_va = 0, t_vs = 0, r_va = 0, r_vs = 0, d_va = 0;
                    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
                        char nm[9] = {};
                        memcpy(nm, sec[i].Name, 8);
                        if (strcmp(nm, ".text") == 0)       { t_va = sec[i].VirtualAddress; t_vs = sec[i].Misc.VirtualSize; }
                        else if (strcmp(nm, ".rdata") == 0) { r_va = sec[i].VirtualAddress; r_vs = sec[i].Misc.VirtualSize; }
                        else if (strcmp(nm, ".data") == 0)  { d_va = sec[i].VirtualAddress; }
                    }
                    sf = eu4::InitRvaTableForExtendedPe(
                        nt->OptionalHeader.SizeOfImage, nt->FileHeader.TimeDateStamp,
                        t_va, t_vs, r_va, r_vs, d_va);
                }
                printf("[INFO] Detected PE storefront: %s (SizeOfImage=0x%X, TimeDateStamp=0x%08X)\n",
                       eu4::StorefrontName(sf),
                       nt->OptionalHeader.SizeOfImage,
                       nt->FileHeader.TimeDateStamp);
            }
        }
    }

    const eu4::HookSpec* inline_specs[] = {
        &eu4::kHookDailyUpdate, &eu4::kHookDailySub, &eu4::kHookMonthlySub, &eu4::kHookCountryCalcMod,
        &eu4::kHookRecalcEstate, &eu4::kHookCtryMod34D160, &eu4::kHookCtryMod34DEA0, &eu4::kHookCtryMod2E1670,
        &eu4::kHookGetFromScope, &eu4::kHookGetVariable, &eu4::kHookSetVariable, &eu4::kHookHasVariable,
        &eu4::kHookProvReset, &eu4::kHookCountryReset, &eu4::kHookMapClear,
        &eu4::kHookNativeMut1, &eu4::kHookNativeMut2, &eu4::kHookNativeMut3, &eu4::kHookNativeMut4,
        &eu4::kHookChangeTags,
        &eu4::kHookAndTrig, &eu4::kHookFlagsSet, &eu4::kHookFlagsClear, &eu4::kHookFlagsClearAll,
        &eu4::kHookEventCanTrigger,
        &eu4::kHookRefreshKnowledge, &eu4::kHookUpdateTruce,
        &eu4::kHookRelCheckA758C0, &eu4::kHookRelUndA6BCF0, &eu4::kHookCtryCheck35A470, &eu4::kHookEstateUpdatePriv, &eu4::kHookAiCalcProvVal,
        &eu4::kHookProvSetOwner, &eu4::kHookProvSetOwner2, &eu4::kHookProvSetOwner3,
        &eu4::kHookProvSetReligion,
        &eu4::kHookProvAddCore, &eu4::kHookProvRemCore,
        &eu4::kHookProvXferClaim, &eu4::kHookProvAddClaim, &eu4::kHookProvRemClaim,
        &eu4::kHookReadFixedPoint, &eu4::kHookPhysfsPlatformStat,
        &eu4::kHookPhysfsPlatformOpenRead, &eu4::kHookPhysfsPlatformDelete,
        &eu4::kHookCalcChecksumHashFile,
        &eu4::kHookZipDeflateStream, &eu4::kHookZipExtractFile,
        &eu4::kHookAppUpdateOneFrame, &eu4::kHookYieldToRender, &eu4::kHookInGameRender,
        &eu4::kHookGetRelativeStrength,
        &eu4::kHookProvGetTax, &eu4::kHookProvGetProd, &eu4::kHookProvGetManp, &eu4::kHookProvCalcModInvalid,
        &eu4::kProbeHasMilAccess, &eu4::kProbeGetFortLevel, &eu4::kProbeUpdateBorderDist, &eu4::kProbeProvGetDev, &eu4::kProbeProvGetUnrest,
        &eu4::kProbeOutlinerUpdate, &eu4::kHookDiploSetRelEntry, &eu4::kHookDiploClear,
        &eu4::kHookCtryRebuildAtWar, &eu4::kHookCtryUpdateWarLists, &eu4::kHookCtrySetOverlord,
        &eu4::kHookCtryInit, &eu4::kHookCtryMonthlySerial, &eu4::kHookGSInitSavegame, &eu4::kHookProvSetFortMaint,
        &eu4::kHookGovMechUiGuard,
        &eu4::kHookClimateWinter, &eu4::kHookProvPruneMods,
        &eu4::kProbeCtryUpdEstates, &eu4::kProbeCtryTrdRouteClr,
        &eu4::kProbeMonthRebelFac,
        &eu4::kProbeAiForeignMin, &eu4::kHookMetaCond, &eu4::kHookMetaParam,
        &eu4::kHookEstateIsValid, &eu4::kHookGovReformIsPotential, &eu4::kHookGovReformIsValid,
        &eu4::kHookValidateReforms, &eu4::kHookDiploActionCond,
        &eu4::kHookNewDiploVisible, &eu4::kHookNewDiploAllowed, &eu4::kHookNewDiploAIWill,
        &eu4::kHookCopyStaticModAssign,
        &eu4::kHookMonProg3E0C30, &eu4::kHookUpdateTriggeredMods, &eu4::kHookCTrigModEval,
        &eu4::kHookGetLoyaltyEquil,
        &eu4::kHookInGameIdle, &eu4::kHookAlertMgrUpdate, &eu4::kHookTopBarUpdate,
        &eu4::kHookHREStripUpdate, &eu4::kHookUpdateSession,
        &eu4::kHookDailyTbb1, &eu4::kHookDailyProvTbb2,
        &eu4::kHookProvCalcS12, &eu4::kHookProvCalcS15, &eu4::kHookProvCalcS21, &eu4::kHookProvCalcS22,
        &eu4::kHookProvUpdTradePow, &eu4::kHookDailyProvTbb1,
        &eu4::kHookThreadPoolInit, &eu4::kHookThreadPoolWorker,
        &eu4::kHookParallelFor, &eu4::kHookParallelWait2,
        &eu4::kHookLargeFileDtor, &eu4::kHookLargeFileStart,
        &eu4::kHookLargeFileAccept, &eu4::kHookLargeFileSendNext,
        &eu4::kHookLargeFileUpdate, &eu4::kHookNakamaSend,
        &eu4::kHookReaderReadBlob, &eu4::kHookWriterWriteBlob,
        &eu4::kHookCalcBaseWarScore, &eu4::kHookIsWithinAdjDepth, &eu4::kHookCalcAiProvWeight
    };
    int inline_ok = 0;
    for (const auto* s : inline_specs) {
        size_t off = 0;
        if (!RvaToFileOffset(pe, s->rva, off) || off + s->len > pe.size() ||
            memcmp(pe.data() + off, s->prologue, s->len) != 0) {
            printf("[FAIL] Inline %s mismatch at RVA 0x%llX!\n", s->name, static_cast<unsigned long long>(s->rva));
            return 1;
        }
        ++inline_ok;
    }

    {
        static const unsigned char kOuterLoopTop[8] = {0x4C, 0x8B, 0x26, 0x4C, 0x89, 0x64, 0x24, 0x40};
        static const unsigned char kOuterStart[5] = {0x41, 0xF6, 0x45, 0x46, 0x02};
        static const unsigned char kMidStart[8]   = {0x45, 0x32, 0xFF, 0x32, 0xC9, 0x45, 0x32, 0xC0};
        static const unsigned char kMidEnd[8]     = {0x41, 0xF6, 0xDF, 0x1A, 0xD2, 0x80, 0xE2, 0x10};
        static const unsigned char kHarmLoop[11]  = {0x33, 0xC0, 0x8B, 0xC8, 0x4C, 0x8B, 0x87, 0x98, 0x1C, 0x00, 0x00};
        static const unsigned char kRelLoop1[8]   = {0x48, 0x8B, 0x18, 0x0F, 0x1F, 0x44, 0x00, 0x00};
        static const unsigned char kRelLoop2[5]   = {0x44, 0x8B, 0xEE, 0x8B, 0xD6};
        static const unsigned char kCmClear1[7]   = {0x4C, 0x8D, 0xBE, 0xC0, 0x28, 0x00, 0x00};
        static const unsigned char kCmClear2[7]   = {0x4C, 0x8D, 0x79, 0x08, 0x48, 0x8B, 0xF1};
        static const unsigned char kCmLoop120[11] = {0xFF, 0x13, 0x48, 0x83, 0xC3, 0x08, 0x49, 0x3B, 0xDC, 0x7C, 0xF0};
        size_t off_ol = 0, off_gn = 0, off0 = 0, off1 = 0, off2 = 0, off3 = 0, off4 = 0, off5 = 0, off6 = 0, off7 = 0, off8 = 0, off_tbl = 0;
        if (!RvaToFileOffset(pe, eu4::RVA_RK_OuterLoopTop, off_ol) || memcmp(pe.data() + off_ol, kOuterLoopTop, 8) != 0 ||
            !RvaToFileOffset(pe, eu4::RVA_UpdateGovName_LoopStart, off_gn) || memcmp(pe.data() + off_gn, eu4::kGovNameLoopBytes, 5) != 0 ||
            !RvaToFileOffset(pe, eu4::RVA_RK_OuterFastSite, off0) || memcmp(pe.data() + off0, kOuterStart, 5) != 0 ||
            !RvaToFileOffset(pe, eu4::RVA_RK_InnerLoopStart, off1) || memcmp(pe.data() + off1, kMidStart, 8) != 0 ||
            !RvaToFileOffset(pe, eu4::RVA_RK_InnerLoopEnd, off2) || memcmp(pe.data() + off2, kMidEnd, 8) != 0 ||
            !RvaToFileOffset(pe, eu4::RVA_AI_HarmLoopStart, off3) || memcmp(pe.data() + off3, kHarmLoop, 11) != 0 ||
            !RvaToFileOffset(pe, eu4::RVA_RelLoop2_Start, off4) || memcmp(pe.data() + off4, kRelLoop2, 5) != 0 ||
            !RvaToFileOffset(pe, eu4::RVA_CalcMod_Clear1_Start, off5) || memcmp(pe.data() + off5, kCmClear1, 7) != 0 ||
            !RvaToFileOffset(pe, eu4::RVA_CalcMod_Clear2_Start, off6) || memcmp(pe.data() + off6, kCmClear2, 7) != 0 ||
            !RvaToFileOffset(pe, eu4::RVA_RelLoop1_Start, off7) || memcmp(pe.data() + off7, kRelLoop1, 8) != 0 ||
            !RvaToFileOffset(pe, eu4::RVA_CalcMod_LoopSite, off8) || memcmp(pe.data() + off8, kCmLoop120, 11) != 0 ||
            !RvaToFileOffset(pe, eu4::RVA_CalcMod_SlotTable120, off_tbl)) {
            printf("[FAIL] mid-function patch bytes mismatch!\n");
            return 1;
        }
        uint64_t slot7 = 0;
        memcpy(&slot7, pe.data() + off_tbl + 7 * 8, 8);
        bool all120_ok = (slot7 == 0x140000000ULL + eu4::RVA_Fn_CalcModSlot7);
        for (size_t s = 0; all120_ok && s < 120; ++s) {
            uint64_t fn_va = 0;
            memcpy(&fn_va, pe.data() + off_tbl + s * 8, 8);
            if (fn_va < 0x140001000ULL || fn_va >= 0x141C00000ULL) all120_ok = false;
        }
        if (!all120_ok) {
            printf("[FAIL] CalcMod 120-slot table anchor mismatch (slot7=0x%llX)!\n",
                   static_cast<unsigned long long>(slot7));
            return 1;
        }
    }
    printf("[PASS] Verified all %d minimal near-jump inline prologues + 11 mid-sites + 120-slot CalcMod table in eu4.exe!\n", inline_ok);

    const eu4::VTableHookSpec* v_specs[] = {
        &eu4::kVHookSetVarEff, &eu4::kVHookChangeVarEff, &eu4::kVHookSubVarEff,
        &eu4::kVHookMulVarEff, &eu4::kVHookDivVarEff,
        &eu4::kVHookRoundVarEff, &eu4::kVHookSqrtVarEff, &eu4::kVHookModVarEff,
        &eu4::kVHookCheckVarTrig, &eu4::kVHookIsEqVarTrig, &eu4::kVHookVarArithTrig,
        &eu4::kVHookWriteMembers, &eu4::kVHookReadMember,
        &eu4::kVHookProvWriteMem, &eu4::kVHookCountryWriteMem,
        &eu4::kVHookOrTrig, &eu4::kVHookNotTrig, &eu4::kVHookIfEff,
        &eu4::kVHookWhileEff, &eu4::kVHookAddProvModEff, &eu4::kVHookRemProvModEff,
        &eu4::kVHookAddCtryModEff, &eu4::kVHookRemCtryModEff,
        &eu4::kVHookHasProvModTrig, &eu4::kVHookHasCtryModTrig, &eu4::kVHookAnyProvTrig,
        &eu4::kVHookEveryProvEff, &eu4::kVHookEveryOwnedEff, &eu4::kVHookProvGroupEff, &eu4::kVHookProvGroup2Eff,
        &eu4::kVHookRegionEff, &eu4::kVHookProvList6783E0,
        &eu4::kVHookHasProvFlag, &eu4::kVHookHasCountryFlag, &eu4::kVHookFlagsReadMember,
        &eu4::kVHookLocResolve, &eu4::kVHookAndBoolWrap, &eu4::kVHookScopeSwitchTrig,
        &eu4::kVHookScopeSwitchEff, &eu4::kVHookTriggerSwitchEff, &eu4::kVHookExportVarEff,
        &eu4::kVHookChangeBaseDevEff, &eu4::kVHookEveryCountryEff,
        &eu4::kVHookTextLexerGnt
    };
    constexpr uint64_t kImageBase = 0x140000000ULL;
    int v_ok = 0;
    for (const auto* v : v_specs) {
        size_t off = 0;
        if (!RvaToFileOffset(pe, v->slot_rva, off) || off + 8 > pe.size()) {
            printf("[FAIL] VTable %s slot out of bounds\n", v->name);
            return 1;
        }
        uint64_t actual = *reinterpret_cast<const uint64_t*>(pe.data() + off);
        if (actual != kImageBase + v->fn_rva) {
            printf("[FAIL] VTable %s slot 0x%llX mismatch: got 0x%llX expected 0x%llX\n",
                   v->name, static_cast<unsigned long long>(v->slot_rva),
                   static_cast<unsigned long long>(actual),
                   static_cast<unsigned long long>(kImageBase + v->fn_rva));
            return 1;
        }
        ++v_ok;
    }
    for (int i = 0; i < 8; ++i) {
        size_t off = 0;
        if (!RvaToFileOffset(pe, eu4::kCompoundEffSlots[i], off) || off + 8 > pe.size()) return 1;
        uint64_t actual = *reinterpret_cast<const uint64_t*>(pe.data() + off);
        if (actual != kImageBase + eu4::kCompoundEffFnRva) {
            printf("[FAIL] CompoundEff slot[%d] mismatch\n", i);
            return 1;
        }
        ++v_ok;
    }
    const struct { const char* name; uintptr_t vtbl_rva; uintptr_t eval_rva; } kNativeTrigSlots[8] = {
        {"TrigIsYear",    eu4::RVA_Vtbl_TrigIsYear,    eu4::RVA_Fn_TrigIsYear},
        {"TrigAi",        eu4::RVA_Vtbl_TrigAi,        eu4::RVA_Fn_TrigAi},
        {"TrigIsAtWar",   eu4::RVA_Vtbl_TrigIsAtWar,   eu4::RVA_Fn_TrigIsAtWar},
        {"TrigIsSubject", eu4::RVA_Vtbl_TrigIsSubject, eu4::RVA_Fn_TrigIsSubj},
        {"HasGlobalFlag", eu4::RVA_Vtbl_HasGlobalFlag, eu4::RVA_Fn_TrigHasGlobFlag},
        {"TrigReligTol",  eu4::RVA_Vtbl_TrigReligTol,  eu4::RVA_Fn_TrigReligTol},
        {"TrigIsCapital", eu4::RVA_Vtbl_TrigIsCapital, eu4::RVA_Fn_TrigIsCapital},
        {"TrigAlways",    eu4::RVA_Vtbl_TrigAlways,    eu4::RVA_Fn_TrigAlways},
    };
    for (const auto& t : kNativeTrigSlots) {
        size_t off = 0;
        if (!RvaToFileOffset(pe, t.vtbl_rva + 0x30, off) || off + 8 > pe.size()) return 1;
        uint64_t actual = *reinterpret_cast<const uint64_t*>(pe.data() + off);
        if (actual != kImageBase + t.eval_rva) {
            printf("[FAIL] NativeTrig %s vtbl+0x30 mismatch: got 0x%llX expected 0x%llX\n",
                   t.name, static_cast<unsigned long long>(actual),
                   static_cast<unsigned long long>(kImageBase + t.eval_rva));
            return 1;
        }
        ++v_ok;
    }
    const int v_total = static_cast<int>(sizeof(v_specs) / sizeof(v_specs[0])) + 8 + 8;
    printf("[PASS] Verified all %d/%d Pure VTable slots (0 .text bytes modified!) in eu4.exe!\n",
           v_ok, v_total);

    {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(pe.data());
        const auto* nt  = reinterpret_cast<const IMAGE_NT_HEADERS64*>(pe.data() + dos->e_lfanew);
        const size_t img_sz = nt->OptionalHeader.SizeOfImage;
        std::vector<unsigned char> vimg(img_sz, 0);
        const size_t hdr_sz = (nt->OptionalHeader.SizeOfHeaders < pe.size()) ? nt->OptionalHeader.SizeOfHeaders : pe.size();
        memcpy(vimg.data(), pe.data(), hdr_sz);
        const auto* sec = IMAGE_FIRST_SECTION(nt);
        for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
            if (sec[i].SizeOfRawData == 0) continue;
            const size_t dst_off = sec[i].VirtualAddress;
            const size_t src_off = sec[i].PointerToRawData;
            const size_t cpy_sz  = sec[i].SizeOfRawData;
            if (src_off + cpy_sz <= pe.size() && dst_off + cpy_sz <= vimg.size()) {
                memcpy(vimg.data() + dst_off, pe.data() + src_off, cpy_sz);
            }
        }
        const uintptr_t ref_gs   = eu4::RVA_g_GameState;
        const uintptr_t ref_du   = eu4::kHookDailyUpdate.rva;
        const uintptr_t ref_pf   = eu4::kHookParallelFor.rva;
        const uintptr_t ref_idle = eu4::kHookInGameIdle.rva;
        const uintptr_t ref_mon  = eu4::RVA_MonSub_PostLoopEnd;
        const size_t    ref_o1   = eu4::OFF_Idler_PopupCount;
        const size_t    ref_o2   = eu4::OFF_Idler_GfxContext;

        wchar_t tmp_dir[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, tmp_dir);
        wchar_t cache_file[MAX_PATH] = {};
        swprintf_s(cache_file, L"%seu4_sigs_%08X_%08X.cache", tmp_dir,
                   nt->FileHeader.TimeDateStamp, nt->OptionalHeader.SizeOfImage);
        DeleteFileW(cache_file);

        eu4_sigs::SigResolveReport cold{}, warm{}, fault{};
        bool ok_cold = eu4_sigs::ResolveAllEu4Symbols(reinterpret_cast<uintptr_t>(vimg.data()), tmp_dir, cold, false);
        bool ok_warm = eu4_sigs::ResolveAllEu4Symbols(reinterpret_cast<uintptr_t>(vimg.data()), tmp_dir, warm, false);
        DeleteFileW(cache_file);

        if (!ok_cold || cold.from_cache || !ok_warm || !warm.from_cache ||
            !(cold.elapsed_ms < 80.0) || !(warm.elapsed_ms < 2.0) ||
            cold.resolved_symbols != cold.total_symbols || cold.unresolved_symbols != 0 ||
            cold.resolved_offsets != cold.total_offsets || cold.safe_near_hooks != cold.total_hooks ||
            !cold.caps.all_resolved ||
            eu4::RVA_g_GameState != ref_gs || eu4::kHookDailyUpdate.rva != ref_du ||
            eu4::kHookParallelFor.rva != ref_pf || eu4::kHookInGameIdle.rva != ref_idle ||
            eu4::RVA_MonSub_PostLoopEnd != ref_mon ||
            eu4::OFF_Idler_PopupCount != ref_o1 || eu4::OFF_Idler_GfxContext != ref_o2) {
            printf("[FAIL] Dynamic SigEngine mismatch! cold=%d(cache=%d, %u/%u, off=%u/%u, near=%u/%u, %.2fms) warm=%d(cache=%d, %.2fms)\n",
                   ok_cold ? 1 : 0, cold.from_cache ? 1 : 0, cold.resolved_symbols, cold.total_symbols,
                   cold.resolved_offsets, cold.total_offsets, cold.safe_near_hooks, cold.total_hooks, cold.elapsed_ms,
                   ok_warm ? 1 : 0, warm.from_cache ? 1 : 0, warm.elapsed_ms);
            return 1;
        }
        const char* kFailZip[1] = {"kHookZipDeflateStream"};
        bool ok_flt = eu4_sigs::ResolveAllEu4SymbolsWithFaults(reinterpret_cast<uintptr_t>(vimg.data()), fault, false, kFailZip, 1);
        eu4_sigs::SigResolveReport fault_mp{};
        const char* kFailMp[1] = {"kHookLargeFileSendNext"};
        bool ok_flt_mp = eu4_sigs::ResolveAllEu4SymbolsWithFaults(reinterpret_cast<uintptr_t>(vimg.data()), fault_mp, false, kFailMp, 1);
        eu4_sigs::SigResolveReport restore{};
        eu4_sigs::ResolveAllEu4Symbols(reinterpret_cast<uintptr_t>(vimg.data()), nullptr, restore, false);
        if (!ok_flt || !fault.caps.core_engine || fault.caps.zip_accel || !fault.caps.sim_cache || !fault.caps.speed5_decouple ||
            !cold.caps.mp_transfer || !ok_flt_mp || !fault_mp.caps.core_engine || fault_mp.caps.mp_transfer || !fault_mp.caps.zip_accel) {
            printf("[FAIL] Dynamic SigEngine fault-injection degradation check failed!\n");
            return 1;
        }
        uint32_t steam_fn_rva = 0u, steam_nagle_rva = 0u;
        const bool found_steam = eu4_mp::ProbeSteamSendPacketInMappedPeForTest(
            reinterpret_cast<uintptr_t>(vimg.data()), false, steam_fn_rva, steam_nagle_rva);
        const bool is_steam_pe = (nt->OptionalHeader.SizeOfImage == 0x25E0000u && nt->FileHeader.TimeDateStamp == 0x66FE6AB9u);
        const bool is_gog_pe   = (nt->OptionalHeader.SizeOfImage == 0x25C3000u && nt->FileHeader.TimeDateStamp == 0x6915E11Fu);
        if (is_steam_pe && (!found_steam || steam_fn_rva != 0x1661F50u || steam_nagle_rva != 0x166201Au)) {
            printf("[FAIL] Steam MP SendPacket AOB mismatch (found=%d fn=0x%X nagle=0x%X)!\n",
                   found_steam ? 1 : 0, steam_fn_rva, steam_nagle_rva);
            return 1;
        }
        if (is_gog_pe && found_steam) {
            printf("[FAIL] GOG PE unexpectedly matched Steam-only SendPacket AOB (fn=0x%X)!\n", steam_fn_rva);
            return 1;
        }
        // Also verify Loader-Lock-safe single-threaded live-relocated resolution (is_live_relocated = true)
        // by applying real DIR64 .reloc fixups to a relocated image copy at its live heap address.
        eu4_sigs::SigResolveReport live_st{};
        {
            std::vector<unsigned char> vimg_reloc = vimg;
            const uint64_t new_base = reinterpret_cast<uint64_t>(vimg_reloc.data());
            const int64_t  delta    = static_cast<int64_t>(new_base - nt->OptionalHeader.ImageBase);
            if (nt->OptionalHeader.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_BASERELOC) {
                const auto& rdir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
                if (rdir.VirtualAddress != 0 && rdir.Size >= sizeof(IMAGE_BASE_RELOCATION) &&
                    static_cast<size_t>(rdir.VirtualAddress) + rdir.Size <= vimg_reloc.size()) {
                    size_t off = rdir.VirtualAddress;
                    const size_t end_off = off + rdir.Size;
                    while (off + sizeof(IMAGE_BASE_RELOCATION) <= end_off) {
                        IMAGE_BASE_RELOCATION blk{};
                        memcpy(&blk, vimg_reloc.data() + off, sizeof(blk));
                        if (blk.SizeOfBlock < sizeof(IMAGE_BASE_RELOCATION)) break;
                        const size_t cnt = (blk.SizeOfBlock - sizeof(IMAGE_BASE_RELOCATION)) / sizeof(uint16_t);
                        const auto* entries = reinterpret_cast<const uint16_t*>(vimg_reloc.data() + off + sizeof(IMAGE_BASE_RELOCATION));
                        for (size_t e = 0; e < cnt; ++e) {
                            const uint16_t type = entries[e] >> 12;
                            const uint16_t roff = entries[e] & 0x0FFFu;
                            if (type == IMAGE_REL_BASED_DIR64) {
                                const size_t target_rva = static_cast<size_t>(blk.VirtualAddress) + roff;
                                if (target_rva + 8 <= vimg_reloc.size()) {
                                    uint64_t q = 0;
                                    memcpy(&q, vimg_reloc.data() + target_rva, 8);
                                    q = static_cast<uint64_t>(static_cast<int64_t>(q) + delta);
                                    memcpy(vimg_reloc.data() + target_rva, &q, 8);
                                }
                            }
                        }
                        off += blk.SizeOfBlock;
                    }
                }
            }
            const bool ok_live = eu4_sigs::ResolveAllEu4Symbols(
                reinterpret_cast<uintptr_t>(vimg_reloc.data()), nullptr, live_st, true);
            if (!ok_live || live_st.resolved_symbols != cold.total_symbols ||
                live_st.unresolved_symbols != 0 || live_st.resolved_offsets != cold.total_offsets ||
                live_st.safe_near_hooks != cold.total_hooks || !live_st.caps.all_resolved ||
                eu4::RVA_g_GameState != ref_gs || eu4::kHookDailyUpdate.rva != ref_du) {
                printf("[FAIL] Live-relocated single-threaded SigEngine mismatch! ok=%d syms=%u/%u offs=%u/%u hooks=%u/%u (%.1fms)\n",
                       ok_live ? 1 : 0, live_st.resolved_symbols, live_st.total_symbols,
                       live_st.resolved_offsets, live_st.total_offsets,
                       live_st.safe_near_hooks, live_st.total_hooks, live_st.elapsed_ms);
                return 1;
            }
        }
        printf("[PASS] v3.0.1 Dynamic SigEngine verified 100%% (%u/%u syms, %u/%u OFF_Idler, %u/%u auto_near, cold=%.1fms, live_st=%.1fms, warm=%.2fms, fault_degrade=OK, steam_mp_aob=%s)!\n",
               cold.resolved_symbols, cold.total_symbols, cold.resolved_offsets, cold.total_offsets,
               cold.safe_near_hooks, cold.total_hooks, cold.elapsed_ms, live_st.elapsed_ms, warm.elapsed_ms,
               found_steam ? "MATCH(0x1661F50/0x166201A)" : "SKIP_GOG");
    }
    }

    {
        struct FpCase { const char* s; bool exp_ok; int32_t exp_val; };
        static const FpCase kCases[] = {
            {"0", true, 0}, {"-0", true, 0}, {"0.0", true, 0}, {"-0.000", true, 0},
            {"1", true, 1000}, {"-1", true, -1000}, {"42.5", true, 42500},
            {"-0.05", true, -50}, {"-0.005", true, -5}, {"-0.5", true, -500},
            {"12.345", true, 12345}, {"12.3456", true, 12345}, {"-12.3456", true, -12345},
            {"1.08", true, 1080}, {"0.08", true, 80}, {"100.", true, 100000},
            {"999999.999", true, 999999999}, {"-999999.999", true, -999999999},
            {"010", false, 0}, {"0x10", false, 0}, {"+1.5", false, 0},
            {"", false, 0}, {"abc", false, 0}, {"1.2.3", false, 0},
            {"1234567", false, 0}, {" 1.5", false, 0}, {"1.5abc", false, 0},
        };
        for (const auto& c : kCases) {
            int32_t v = 0;
            bool ok = eu4_parser::FastParseFixedPointAscii(c.s, v);
            if (ok != c.exp_ok || (ok && v != c.exp_val)) {
                printf("[FAIL] FastParseFixedPointAscii('%s'): ok=%d (exp %d) val=%d (exp %d)\n",
                       c.s, ok ? 1 : 0, c.exp_ok ? 1 : 0, v, c.exp_val);
                return 1;
            }
        }
        printf("[PASS] FastParseFixedPointAscii verified BIT-EXACT across 27 edge cases!\n");
    }

    DummyFn fake_vtable[2] = { &BaseVFunc, nullptr };
    if (!perf_hook::InstallVTableHook("TestVTable", reinterpret_cast<uintptr_t>(&fake_vtable[0]),
                                      reinterpret_cast<uintptr_t>(&BaseVFunc),
                                      reinterpret_cast<void*>(&DetourVFunc),
                                      reinterpret_cast<void**>(&g_orig_vfunc))) {
        printf("[FAIL] InstallVTableHook failed!\n");
        return 1;
    }
    if (fake_vtable[0](1, 2, 3, 4) != 1019) {
        printf("[FAIL] VTable hook detour returned wrong result!\n");
        return 1;
    }

    unsigned char stub[32] = {
        0x48, 0x89, 0xC8, 0x48, 0x01, 0xD0, 0x4C, 0x01, 0xC0,
        0x4C, 0x01, 0xC8, 0x48, 0x83, 0xC0, 0x64, 0xC3
    };
    auto* exec_fn = reinterpret_cast<unsigned char*>(
        VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    memcpy(exec_fn, stub, sizeof(stub));
    perf_hook::InitNearPool(reinterpret_cast<uintptr_t>(exec_fn));
    auto fn = reinterpret_cast<DummyFn>(exec_fn);
    if (!perf_hook::InstallHookNear5("SyntheticNear5", reinterpret_cast<uintptr_t>(exec_fn),
                                     stub, 16, 6,
                                     reinterpret_cast<void*>(&DummyDetour),
                                     reinterpret_cast<void**>(&g_orig_dummy))) {
        printf("[FAIL] InstallHookNear5 failed!\n");
        return 1;
    }
    auto hs = perf_hook::GetHookStats();
    uint32_t near_prot = perf_hook::GetNearPoolProtectionForTest();
    if (fn(1, 2, 3, 4) != 111 || g_dummy_calls != 1 || hs.vtable_hooks != 1 || hs.inline_near5_hooks != 1 ||
        !hs.pool_is_wx_sealed || near_prot != PAGE_EXECUTE_READ) {
        printf("[FAIL] Near5 hook call, W^X seal, or stats mismatch (vt=%zu near5=%zu wx=%d prot=0x%X)\n",
               hs.vtable_hooks, hs.inline_near5_hooks, hs.pool_is_wx_sealed ? 1 : 0, near_prot);
        return 1;
    }
    perf_hook::UninstallAllHooks();
    if (fn(1, 2, 3, 4) != 110 || fake_vtable[0](1, 2, 3, 4) != 19) {
        printf("[FAIL] UninstallAllHooks restore failed!\n");
        return 1;
    }
    printf("[PASS] Live VTable Atomic Hook (0B .text) + Live 5-Byte Near-Jump Hook (W^X PAGE_EXECUTE_READ) + Clean Restore verified!\n");

    wchar_t exe_dir[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe_dir, MAX_PATH);
    if (wchar_t* sl = wcsrchr(exe_dir, L'\\')) *(sl + 1) = L'\0';
    wchar_t proxy_path[MAX_PATH] = {};
    swprintf_s(proxy_path, L"%sversion.dll", exe_dir);
    if (GetFileAttributesW(proxy_path) != INVALID_FILE_ATTRIBUTES) {
        HMODULE hProxy = LoadLibraryW(proxy_path);
        if (!hProxy) {
            printf("[FAIL] Failed to load built version.dll proxy!\n");
            return 1;
        }
        static const char* kVerExports[17] = {
            "GetFileVersionInfoA", "GetFileVersionInfoByHandle", "GetFileVersionInfoExA",
            "GetFileVersionInfoExW", "GetFileVersionInfoSizeA", "GetFileVersionInfoSizeExA",
            "GetFileVersionInfoSizeExW", "GetFileVersionInfoSizeW", "GetFileVersionInfoW",
            "VerFindFileA", "VerFindFileW", "VerInstallFileA", "VerInstallFileW",
            "VerLanguageNameA", "VerLanguageNameW", "VerQueryValueA", "VerQueryValueW"
        };
        for (const char* nm : kVerExports) {
            if (!GetProcAddress(hProxy, nm)) {
                printf("[FAIL] version.dll proxy missing export %s!\n", nm);
                FreeLibrary(hProxy);
                return 1;
            }
        }
        using FnGetVerSizeW = DWORD(WINAPI*)(LPCWSTR, LPDWORD);
        auto fn_sz = reinterpret_cast<FnGetVerSizeW>(GetProcAddress(hProxy, "GetFileVersionInfoSizeW"));
        DWORD dummy = 0;
        DWORD vsz = fn_sz(L"kernel32.dll", &dummy);
        FreeLibrary(hProxy);
        if (vsz == 0) {
            printf("[FAIL] version.dll proxy GetFileVersionInfoSizeW(kernel32.dll) returned 0!\n");
            return 1;
        }
        printf("[PASS] Open-source version.dll proxy verified (all 17 exports + live GetFileVersionInfoSizeW=%lu B)!\n",
               static_cast<unsigned long>(vsz));
    }
    return 0;
}
