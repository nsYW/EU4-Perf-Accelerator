#pragma once
#include "micro_ir.h"

namespace eu4_jit {

// Compile a MicroOp[] control-flow + pure-math sequence directly into native x64 machine code!
// Returns nullptr if the block exceeds JIT limits or memory allocation fails (caller falls back to VM).
eu4_accel::JitBlockFn CompileBlockToX64(const eu4_accel::MicroOp* ops, uint32_t count);

// Compile a MicroOp[] short-circuit boolean trigger graph (AND/OR/NOT + vars + SIMD flags + direct native) into native x64!
eu4_accel::JitTrigFn CompileTriggerToX64(const eu4_accel::MicroOp* ops, uint32_t count, bool direct_native_calls = false);

// Stats for telemetry
uint64_t GetJitCompiledCount();
uint64_t GetJitTrigCompiledCount();
uint64_t GetJitBytesEmitted();

} // namespace eu4_jit
