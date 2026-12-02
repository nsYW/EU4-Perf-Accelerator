#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include "sig_engine.h"

// Clausewitz Token-Factory Introspection (CTFI):
// 1. Dynamically discovers the ~6,648-entry static token table in .data via "set_variable\0".
// 2. Runs a zero-dependency concrete x86-64 switch-tree interpreter over CreateEffect /
//    CreateTrigger to recover exact VTable RVAs directly from script keyword names.
namespace eu4_ctfi {

struct StaticTokenTable {
    std::unordered_map<std::string, std::vector<uint32_t>> name_to_ids;
    uint32_t table_rva   = 0;
    uint32_t stride      = 0;
    size_t   entry_count = 0;

    bool Lookup(const char* keyword, uint8_t occurrence, uint32_t& out_token_id) const;
};

// Standard x86-64 register indices for factory parameter registers
constexpr uint8_t kRegRdx = 2; // CreateTrigger(this, edx=token_id, ...)
constexpr uint8_t kRegR8  = 8; // CreateEffect(this, rdx=..., r8d=token_id, ...)

bool DiscoverStaticTokenTable(const sig_engine::PeView& pe, StaticTokenTable& out);

// Execute the factory function's switch-tree concretely for `token_id` placed in `token_reg_idx`
// (32-bit zero-extended), returning the materialized CEffect/CTrigger subclass VTable RVA (or 0).
uint32_t EvalFactoryForToken(const sig_engine::PeView& pe,
                             uint32_t factory_fn_rva,
                             uint8_t token_reg_idx,
                             uint32_t token_id);

} // namespace eu4_ctfi
