// Included inside namespace eu4_accel::(anonymous) from var_accel.cpp (zero TLS/inline overhead).

bool __fastcall DetourHasProvFlag(void* trig_void, void* scope, uint64_t a3, uint64_t a4) {
    if (t_force_native_trig || !g_cfg.simd_flags || g_cfg.verify_mode || !trig_void || !scope) {
        return g_orig_has_prov_flag(trig_void, scope, a3, a4);
    }
    int32_t pid = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(scope) + 0x28);
    auto* ft = reinterpret_cast<const uint8_t*>(trig_void);
    if (pid <= 0 || *reinterpret_cast<const uint64_t*>(ft + 0x80) != 0) {
        return g_orig_has_prov_flag(trig_void, scope, a3, a4);
    }
    uint16_t fid = *reinterpret_cast<const uint16_t*>(ft + 0x68);
    if (fid == 0xFFFFu) return g_orig_has_prov_flag(trig_void, scope, a3, a4);
    HOT_INC(g_simd_flag_checks);
    if (eu4_xray::IsDeepXRayEnabled()) eu4_xray::RecordFeb1Flag(eu4_xray::FSRC_DETOUR_PROV, fid);
    bool bres = false;
    bool fast_r = false;
    if (mt_custom::TryQueryProvFlagBitset(pid, fid, bres)) {
        HOT_INC(g_bitset_flag_hits);
        fast_r = bres;
    } else {
        fast_r = CheckProvFlagSimd(pid, fid);
    }
    return VerifyTrigOrReturn("HasProvFlag", trig_void, fast_r, [&] {
        return g_orig_has_prov_flag(trig_void, scope, a3, a4);
    });
}

bool __fastcall DetourHasCountryFlag(void* trig_void, void* scope, uint64_t a3, uint64_t a4) {
    if (t_force_native_trig || !g_cfg.simd_flags || g_cfg.verify_mode || !trig_void || !scope) {
        return g_orig_has_ctry_flag(trig_void, scope, a3, a4);
    }
    auto* sc = reinterpret_cast<const uint8_t*>(scope);
    uint32_t off = (sc[0x4B] != 0) ? 0x44u : 0x2Cu;
    uint64_t tag = *reinterpret_cast<const uint64_t*>(sc + off);
    auto* ft = reinterpret_cast<const uint8_t*>(trig_void);
    if ((tag >> 56) == 0 || *reinterpret_cast<const uint64_t*>(ft + 0x80) != 0) {
        return g_orig_has_ctry_flag(trig_void, scope, a3, a4);
    }
    uint16_t fid = *reinterpret_cast<const uint16_t*>(ft + 0x68);
    if (fid == 0xFFFFu) return g_orig_has_ctry_flag(trig_void, scope, a3, a4);
    HOT_INC(g_simd_flag_checks);
    if (eu4_xray::IsDeepXRayEnabled()) eu4_xray::RecordFeb1Flag(eu4_xray::FSRC_DETOUR_CTRY, fid);
    bool fast_r = CheckCountryFlagSimd(static_cast<int16_t>(tag >> 32), fid);
    return VerifyTrigOrReturn("HasCtryFlag", trig_void, fast_r, [&] {
        return g_orig_has_ctry_flag(trig_void, scope, a3, a4);
    });
}

CompiledVarArith* GetOrCompileVarArith(void* va_void) {
    uintptr_t k = reinterpret_cast<uintptr_t>(va_void);
    uint32_t idx = static_cast<uint32_t>((k * 0x9e3779b97f4a7c15ULL) >> (64 - 16)) & kVarArithCacheMsk;
    for (uint32_t probe = 0; probe < 16; ++probe) {
        VarArithSlot& slot = g_var_arith_cache[(idx + probe) & kVarArithCacheMsk];
        uintptr_t cur = slot.key.load(std::memory_order_acquire);
        if (cur == k) return slot.va;
        if (cur == 0) {
            auto* va = reinterpret_cast<const uint8_t*>(va_void);
            // Only pure local blocks without export_to_variable (va+0x68..0x70) can bypass native setup.
            auto* exp_beg  = *reinterpret_cast<void* const* const*>(va + 0x68);
            auto* exp_end  = *reinterpret_cast<void* const* const*>(va + 0x70);
            auto* trig_beg = *reinterpret_cast<void* const* const*>(va + 0x80);
            auto* trig_end = *reinterpret_cast<void* const* const*>(va + 0x88);
            auto* eff_beg  = *reinterpret_cast<void* const* const*>(va + 0x98);
            ptrdiff_t cnt = trig_end - trig_beg;

            CompiledVarArith* out = nullptr;
            if (exp_beg == exp_end && trig_beg && eff_beg && cnt > 0 && cnt <= 64) {
                std::vector<LocalArithStep> steps(static_cast<size_t>(cnt));
                bool pure = true;
                for (ptrdiff_t i = 0; i < cnt && pure; ++i) {
                    LocalArithStep& st = steps[static_cast<size_t>(i)];
                    st.eff_op = 0xFF;
                    st.trig_op = 0xFF;

                    void* e = eff_beg[i];
                    if (e) {
                        // TLS fallback 0x1FD6008 (invisible to subsequent checks); fall back natively.
                        pure = false;
                        break;
                    }

                    void* t = trig_beg[i];
                    if (t) {
                        uintptr_t vt = *reinterpret_cast<const uintptr_t*>(t);
                        if (vt != g_vtbl_chk && vt != g_vtbl_iseq) { pure = false; break; }
                        auto* tb = reinterpret_cast<const uint8_t*>(t);
                        if ((*reinterpret_cast<const uint32_t*>(tb + 0x60) & 0x4000u) != 0) { pure = false; break; }
                        uint16_t lhs = InternAstString(reinterpret_cast<const eu4::MsvcString*>(tb + 0x68));
                        bool has_rhs = (*reinterpret_cast<const uint64_t*>(tb + 0x98) != 0);
                        uint16_t rhs = has_rhs ? InternAstString(reinterpret_cast<const eu4::MsvcString*>(tb + 0x88)) : 0;
                        if (lhs == 0 || (has_rhs && rhs == 0)) { pure = false; break; }
                        if (vt == g_vtbl_chk) st.trig_op = has_rhs ? MOP_JZ_CHECK_VAR : MOP_JZ_CHECK_IMM;
                        else                  st.trig_op = has_rhs ? MOP_JZ_ISEQ_VAR  : MOP_JZ_ISEQ_IMM;
                        st.trig_lhs = lhs;
                        st.trig_rhs = rhs;
                        st.trig_imm = *reinterpret_cast<const int32_t*>(tb + 0xA8);
                    }
                }
                if (pure) {
                    size_t bytes = sizeof(CompiledVarArith) + (steps.size() > 1 ? (steps.size() - 1) * sizeof(LocalArithStep) : 0);
                    out = reinterpret_cast<CompiledVarArith*>(g_jit_pool.Alloc(bytes, 16));
                    if (out) {
                        out->step_count = static_cast<uint32_t>(steps.size());
                        out->pure_local = true;
                        memcpy(out->steps, steps.data(), steps.size() * sizeof(LocalArithStep));
                    }
                }
            }

            uintptr_t expected = 0;
            if (slot.key.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
                slot.va = out;
                slot.key.store(k, std::memory_order_release);
                return out;
            }
            if (expected == k) return slot.va;
            if (expected == 1) {
                while (slot.key.load(std::memory_order_acquire) == 1) { _mm_pause(); }
                if (slot.key.load(std::memory_order_acquire) == k) return slot.va;
            }
        } else if (cur == 1) {
            while (slot.key.load(std::memory_order_acquire) == 1) { _mm_pause(); }
            if (slot.key.load(std::memory_order_acquire) == k) return slot.va;
        }
    }
    return nullptr;
}

bool __fastcall DetourVarArithTrig(void* va_void, void* scope, uint64_t a3, uint64_t a4) {
    if (t_force_native_trig || !g_cfg.fast_localvar || g_cfg.verify_mode || !va_void || !scope ||
        t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        return g_orig_var_arith_trig(va_void, scope, a3, a4);
    }

    CompiledVarArith* cva = GetOrCompileVarArith(va_void);
    if (!cva || !cva->pure_local) {
        return g_orig_var_arith_trig(va_void, scope, a3, a4);
    }

    void* rd_cv = nullptr;
    FlatTable* rd_tbl = ResolveReadScope(scope, rd_cv);
    if (rd_tbl && rd_cv) EnsureImported(rd_tbl, rd_cv);

    uint16_t loc_ids[64];
    int32_t  loc_vals[64];
    uint32_t loc_cnt = 0;

    auto read_var = [&](uint16_t id) -> int32_t {
        for (uint32_t j = 0; j < loc_cnt; ++j) {
            if (loc_ids[j] == id) return loc_vals[j];
        }
        return rd_tbl ? FlatGetNoImport(rd_tbl, id) : 0;
    };
    auto write_var = [&](uint16_t id, int32_t v) {
        for (uint32_t j = 0; j < loc_cnt; ++j) {
            if (loc_ids[j] == id) { loc_vals[j] = v; return; }
        }
        if (loc_cnt < 64) {
            loc_ids[loc_cnt] = id;
            loc_vals[loc_cnt] = v;
            ++loc_cnt;
        }
    };

    HOT_INC(g_fast_localvar_exec);
    for (uint32_t i = 0; i < cva->step_count; ++i) {
        const LocalArithStep& st = cva->steps[i];
        if (st.eff_op != 0xFF) {
            int32_t rhs = st.eff_imm;
            if (st.eff_op == MOP_SET_VAR || st.eff_op == MOP_ADD_VAR || st.eff_op == MOP_SUB_VAR ||
                st.eff_op == MOP_MUL_VAR || st.eff_op == MOP_DIV_VAR) {
                rhs = read_var(st.eff_rhs);
            }
            int32_t res = rhs;
            if (st.eff_op == MOP_ADD_IMM || st.eff_op == MOP_ADD_VAR) {
                res = eu4::FixedAdd(read_var(st.eff_lhs), rhs);
            } else if (st.eff_op == MOP_SUB_IMM || st.eff_op == MOP_SUB_VAR) {
                res = eu4::FixedSub(read_var(st.eff_lhs), rhs);
            } else if (st.eff_op == MOP_MUL_IMM || st.eff_op == MOP_MUL_VAR) {
                res = eu4::FixedMul(read_var(st.eff_lhs), rhs);
            } else if (st.eff_op == MOP_DIV_IMM || st.eff_op == MOP_DIV_VAR) {
                if (rhs == 0) {

                    return g_orig_var_arith_trig(va_void, scope, a3, a4);
                }
                res = eu4::FixedDiv(read_var(st.eff_lhs), rhs);
            }
            write_var(st.eff_lhs, res);
        }
        if (st.trig_op != 0xFF) {
            int32_t lhs = read_var(st.trig_lhs);
            int32_t rhs = (st.trig_op == MOP_JZ_CHECK_VAR || st.trig_op == MOP_JZ_ISEQ_VAR)
                              ? read_var(st.trig_rhs) : st.trig_imm;
            bool ok = (st.trig_op == MOP_JZ_ISEQ_IMM || st.trig_op == MOP_JZ_ISEQ_VAR)
                          ? (lhs == rhs) : (lhs >= rhs);
            if (!ok) return false;
        }
    }
    return true;
}

bool ResolveEffectRhs(void* eff_void, void* scope, uint16_t lhs_id, int32_t& out_rhs) {
    auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
    int32_t rhs = *reinterpret_cast<const int32_t*>(eff + 0x78);
    uint32_t flags = *reinterpret_cast<const uint32_t*>(eff + 0x2C);

    if (flags & 0x400u) {
        int32_t src_pid = g_fn_eff_src_prov(eff_void, scope);
        void* src_cv = nullptr;
        FlatTable* src_tbl = nullptr;
        if (src_pid > 0) {
            src_tbl = ResolveProvTable(src_pid, src_cv);
        } else {
            uint64_t tag = 0;
            g_fn_eff_src_country(eff_void, &tag, scope);
            if ((tag >> 56) != 0) {
                src_tbl = ResolveCountryTable(static_cast<int16_t>(tag >> 32), src_cv);
            } else {
                goto check_rhs_name;
            }
        }
        if (!src_tbl || !src_cv) return false;
        rhs = FlatGet(src_tbl, src_cv, lhs_id);
    }

check_rhs_name:
    if (*reinterpret_cast<const uint64_t*>(eff + 0x68) != 0) {
        uint16_t rhs_id = InternAstString(reinterpret_cast<const eu4::MsvcString*>(eff + 0x58));
        if (rhs_id == 0) return false;
        void* rcv = nullptr;
        FlatTable* rtbl = ResolveReadScope(scope, rcv);
        rhs = (rtbl && rcv) ? FlatGet(rtbl, rcv, rhs_id) : 0;
    }

    out_rhs = rhs;
    return true;
}

bool TryReadLocalOverlay(void* scope, const eu4::MsvcString* name, int32_t& out_val) {
    const uint8_t* lmap = FastGetLocalVarMap();
    if (!lmap || !scope || !name) return false;

    const uint64_t sz = *reinterpret_cast<const uint64_t*>(lmap + 0x10);
    if (sz == 0) {
        ++g_overlay_localvar_misses;
        return false;
    }
    const uintptr_t head = *reinterpret_cast<const uintptr_t*>(lmap + 0x08);
    if (!head) {
        ++g_overlay_localvar_misses;
        return false;
    }

    if (sz == 1) {
        const uintptr_t node = *reinterpret_cast<const uintptr_t*>(head);
        if (node && node != head) {
            const uintptr_t only_key = *reinterpret_cast<const uintptr_t*>(node + 0x10);
            void* cur = scope;
            for (int depth = 0; depth < 256 && cur; ++depth) {
                if (reinterpret_cast<uintptr_t>(cur) == only_key) {
                    auto* beg = *reinterpret_cast<void* const* const*>(node + 0x18);
                    auto* end = *reinterpret_cast<void* const* const*>(node + 0x20);
                    for (ptrdiff_t i = (end - beg) - 1; i >= 0; --i) {
                        void* lcv = beg[i];
                        if (lcv && g_orig_has_var(lcv, name)) {
                            g_orig_get_var(lcv, &out_val, name);
                            ++g_overlay_localvar_hits;
                            return true;
                        }
                    }
                    break;
                }
                void* next = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(cur) + 0x18);
                if (next == cur) break;
                cur = next;
            }
        }
        ++g_overlay_localvar_misses;
        return false;
    }

    const auto* buckets  = *reinterpret_cast<const uintptr_t* const*>(lmap + 0x18);
    const uint64_t mask  = *reinterpret_cast<const uint64_t*>(lmap + 0x30);
    if (!buckets) return false;

    void* cur = scope;
    for (int depth = 0; depth < 256 && cur; ++depth) {
        uintptr_t key = reinterpret_cast<uintptr_t>(cur);

        uint64_t h = 0xcbf29ce484222325ULL;
        for (int b = 0; b < 8; ++b) {
            h ^= ((key >> (b * 8)) & 0xFFu);
            h *= 0x100000001b3ULL;
        }
        uint64_t bi = (h & mask) << 1;
        uintptr_t node = buckets[bi + 1];
        if (node && node != head) {
            uintptr_t last = buckets[bi];
            for (;;) {
                if (*reinterpret_cast<const uintptr_t*>(node + 0x10) == key) {
                    auto* beg = *reinterpret_cast<void* const* const*>(node + 0x18);
                    auto* end = *reinterpret_cast<void* const* const*>(node + 0x20);
                    for (ptrdiff_t i = (end - beg) - 1; i >= 0; --i) {
                        void* lcv = beg[i];
                        if (lcv && g_orig_has_var(lcv, name)) {
                            g_orig_get_var(lcv, &out_val, name);
                            ++g_overlay_localvar_hits;
                            return true;
                        }
                    }
                    break;
                }
                if (node == last) break;
                node = *reinterpret_cast<const uintptr_t*>(node + 8);
            }
        }
        void* next = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(cur) + 0x18);
        if (next == cur) break;
        cur = next;
    }
    ++g_overlay_localvar_misses;
    return false;
}

int32_t* __fastcall DetourGetFromScope(int32_t* out, void* scope, const eu4::MsvcString* name) {
    if (!scope || !name || t_bypass_flat_vars > 0) {
        return g_orig_get_from_scope(out, scope, name);
    }

    if (FastGetLocalVarDepth() > 0) {
        if (!g_cfg.verify_mode && g_cfg.fast_localvar) {
            int32_t lv = 0;
            if (TryReadLocalOverlay(scope, name, lv)) {
                *out = lv;
                return out;
            }

        } else {
            ++g_fallback_localvar;
            void* cv = nullptr;
            FlatTable* tbl = ResolveReadScope(scope, cv);
            if (tbl && cv) FlushTableToNative(tbl, cv);
            return g_orig_get_from_scope(out, scope, name);
        }
    }

    void* cv = nullptr;
    FlatTable* tbl = ResolveReadScope(scope, cv);
    if (!tbl || !cv) {
        if (!g_cfg.verify_mode) { *out = 0; return out; }
        int32_t* nat = g_orig_get_from_scope(out, scope, name);
        if (*nat != 0) ReportMismatch("GetFromScope(null)", name->c_str(), 0, *nat, 0);
        return nat;
    }

    uint16_t id = InternByContent(name);
    if (id == 0) {
        FlushTableToNative(tbl, cv);
        return g_orig_get_from_scope(out, scope, name);
    }

    int32_t fv = FlatGet(tbl, cv, id);
    if (g_cfg.verify_mode) {
        g_verify_ops.fetch_add(1, std::memory_order_relaxed);
        int32_t nv = 0;
        g_orig_get_from_scope(&nv, scope, name);
        if (fv != nv) ReportMismatch("GetFromScope", name->c_str(), fv, nv, reinterpret_cast<uintptr_t>(cv));
        *out = nv;
        return out;
    }
    *out = fv;
    return out;
}

int32_t* __fastcall DetourGetVariable(void* cv, int32_t* out, const eu4::MsvcString* name) {
    if (t_bypass_flat_vars > 0) return g_orig_get_var(cv, out, name);
    FlatTable* tbl = LookupTableForCVariables(cv);
    if (!tbl || !name) return g_orig_get_var(cv, out, name);
    uint16_t id = InternByContent(name);
    if (id == 0) {
        FlushTableToNative(tbl, cv);
        return g_orig_get_var(cv, out, name);
    }
    int32_t fv = FlatGet(tbl, cv, id);
    if (g_cfg.verify_mode) {
        g_verify_ops.fetch_add(1, std::memory_order_relaxed);
        int32_t nv = 0;
        g_orig_get_var(cv, &nv, name);
        if (fv != nv) ReportMismatch("GetVariable", name->c_str(), fv, nv, reinterpret_cast<uintptr_t>(cv));
        *out = nv;
        return out;
    }
    *out = fv;
    return out;
}

void __fastcall DetourSetVariable(void* cv, const eu4::MsvcString* name, const int32_t* val) {
    if (eu4_simcache::IsInAiForeignMinister()) {
        eu4_simcache::BumpDiploMemoEpoch();
    }
    if (eu4_simcache::IsInMonCtrySer()) {
        g_pure_any_ctry_epoch.fetch_add(1, std::memory_order_release);
    }
    if (t_bypass_flat_vars > 0) {
        g_orig_set_var(cv, name, val);
        if (FlatTable* tbl = LookupTableForCVariables(cv)) InvalidateTable(tbl);
        return;
    }
    FlatTable* tbl = LookupTableForCVariables(cv);
    if (!tbl || !name || !val) {
        g_orig_set_var(cv, name, val);
        return;
    }
    uint16_t id = InternByContent(name);
    if (id == 0) {
        FlushTableToNative(tbl, cv);
        g_orig_set_var(cv, name, val);
        return;
    }
    FlatSet(tbl, cv, id, *val);
    if (g_cfg.verify_mode) {
        g_verify_ops.fetch_add(1, std::memory_order_relaxed);
        g_orig_set_var(cv, name, val);
    }
}

bool __fastcall DetourHasVariable(void* cv, const eu4::MsvcString* name) {
    if (t_bypass_flat_vars > 0) return g_orig_has_var(cv, name);
    FlatTable* tbl = LookupTableForCVariables(cv);
    if (!tbl || !name) return g_orig_has_var(cv, name);
    uint16_t id = InternByContent(name);
    if (id == 0) {
        FlushTableToNative(tbl, cv);
        return g_orig_has_var(cv, name);
    }
    bool fh = FlatHas(tbl, cv, id);
    if (g_cfg.verify_mode) {
        g_verify_ops.fetch_add(1, std::memory_order_relaxed);
        bool nh = g_orig_has_var(cv, name);
        if (fh != nh) ReportMismatch("HasVariable", name->c_str(), fh ? 1 : 0, nh ? 1 : 0, reinterpret_cast<uintptr_t>(cv));
        return nh;
    }
    return fh;
}

template <bool IsEq>
bool __fastcall DetourVarTrigger(void* trig_void, void* scope, uint64_t a3, uint64_t a4) {
    auto orig_fn = IsEq ? g_orig_iseq_trig : g_orig_check_trig;
    if (t_force_native_trig || !trig_void || !scope || t_bypass_flat_vars > 0) {
        return orig_fn(trig_void, scope, a3, a4);
    }

    bool in_local = (FastGetLocalVarDepth() > 0);
    if (in_local && (g_cfg.verify_mode || !g_cfg.fast_localvar)) {
        ++g_fallback_localvar;
        void* cv = nullptr;
        FlatTable* tbl = ResolveReadScope(scope, cv);
        if (tbl && cv) FlushTableToNative(tbl, cv);
        return orig_fn(trig_void, scope, a3, a4);
    }

    auto* trig = reinterpret_cast<const uint8_t*>(trig_void);
    const auto* lhs_str = reinterpret_cast<const eu4::MsvcString*>(trig + 0x68);
    void* cv = nullptr;
    FlatTable* tbl = ResolveReadScope(scope, cv);

    int32_t lhs = 0;
    uint16_t lhs_id = 0;
    if (in_local && TryReadLocalOverlay(scope, lhs_str, lhs)) {

    } else {
        lhs_id = InternAstString(lhs_str);
        if (lhs_id == 0) {
            if (tbl && cv) FlushTableToNative(tbl, cv);
            return orig_fn(trig_void, scope, a3, a4);
        }
        lhs = (tbl && cv) ? FlatGet(tbl, cv, lhs_id) : 0;
    }

    int32_t rhs = *reinterpret_cast<const int32_t*>(trig + 0xA8);
    if (*reinterpret_cast<const uint64_t*>(trig + 0x98) != 0) {
        const auto* rhs_str = reinterpret_cast<const eu4::MsvcString*>(trig + 0x88);
        if (!in_local || !TryReadLocalOverlay(scope, rhs_str, rhs)) {
            uint16_t rhs_id = InternAstString(rhs_str);
            if (rhs_id == 0) {
                if (tbl && cv) FlushTableToNative(tbl, cv);
                return orig_fn(trig_void, scope, a3, a4);
            }
            rhs = (tbl && cv) ? FlatGet(tbl, cv, rhs_id) : 0;
        }
    }

    if ((*reinterpret_cast<const uint32_t*>(trig + 0x60) & 0x4000u) != 0) {
        if (in_local) {
            if (tbl && cv) FlushTableToNative(tbl, cv);
            return orig_fn(trig_void, scope, a3, a4);
        }
        if (lhs_id == 0) {
            lhs_id = InternAstString(lhs_str);
            if (lhs_id == 0) {
                if (tbl && cv) FlushTableToNative(tbl, cv);
                return orig_fn(trig_void, scope, a3, a4);
            }
        }
        int32_t src_pid = g_fn_trig_src_prov(trig_void, scope);
        void* scv = nullptr;
        FlatTable* stbl = nullptr;
        bool valid_scope = true;
        if (src_pid > 0) {
            stbl = ResolveProvTable(src_pid, scv);
        } else {
            uint64_t tag = 0;
            g_fn_trig_src_country(trig_void, &tag, scope);
            if ((tag >> 56) != 0) {
                stbl = ResolveCountryTable(static_cast<int16_t>(tag >> 32), scv);
            } else {
                valid_scope = false;
            }
        }
        if (valid_scope) {
            if (!stbl || !scv) {
                if (tbl && cv) FlushTableToNative(tbl, cv);
                return orig_fn(trig_void, scope, a3, a4);
            }
            rhs = FlatGet(stbl, scv, lhs_id);
        }
    }

    bool res = IsEq ? (lhs == rhs) : (lhs >= rhs);
    if (g_cfg.verify_mode) {
        g_verify_ops.fetch_add(1, std::memory_order_relaxed);
        bool nres = orig_fn(trig_void, scope, a3, a4);
        if (res != nres) {
            ReportMismatch(IsEq ? "IsEqVarTrig" : "CheckVarTrig", lhs_str->c_str(),
                           res ? 1 : 0, nres ? 1 : 0, reinterpret_cast<uintptr_t>(cv));
        }
        return nres;
    }
    return res;
}

enum class VarOp { Set, Add, Sub, Mul, Div };

template <VarOp Op>
void __fastcall DetourVarEffect(void* eff_void, void* scope, uint64_t a3, uint64_t a4) {
    FnEffExec orig_fn = nullptr;
    const char* op_name = "";
    switch (Op) {
        case VarOp::Set: orig_fn = g_orig_set_var_eff; op_name = "SetVarEff"; break;
        case VarOp::Add: orig_fn = g_orig_change_var_eff; op_name = "ChangeVarEff"; break;
        case VarOp::Sub: orig_fn = g_orig_sub_var_eff; op_name = "SubVarEff"; break;
        case VarOp::Mul: orig_fn = g_orig_mul_var_eff; op_name = "MulVarEff"; break;
        case VarOp::Div: orig_fn = g_orig_div_var_eff; op_name = "DivVarEff"; break;
    }

    if (!eff_void || !scope || t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        if (t_bypass_flat_vars == 0 && FastGetLocalVarDepth() > 0) {

            if (g_cfg.verify_mode || !g_cfg.fast_localvar) {
                ++g_fallback_localvar;
                void* cv = nullptr;
                FlatTable* tbl = ResolveTargetScope(scope, cv);
                if (tbl && cv) FlushTableToNative(tbl, cv);
            }
        }
        orig_fn(eff_void, scope, a3, a4);
        return;
    }

    auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
    const auto* lhs_str = reinterpret_cast<const eu4::MsvcString*>(eff + 0x38);
    uint16_t lhs_id = InternAstString(lhs_str);
    void* dst_cv = nullptr;
    FlatTable* dst_tbl = ResolveTargetScope(scope, dst_cv);

    int32_t rhs = 0;
    if (lhs_id == 0 || !dst_tbl || !dst_cv || !ResolveEffectRhs(eff_void, scope, lhs_id, rhs)) {
        if (dst_tbl && dst_cv) FlushTableToNative(dst_tbl, dst_cv);
        orig_fn(eff_void, scope, a3, a4);
        if (dst_tbl) InvalidateTable(dst_tbl);
        return;
    }

    if constexpr (Op == VarOp::Div) {
        if (rhs == 0) {
            rhs = 1;
            g_div0_fast_cnt.fetch_add(1u, std::memory_order_relaxed);
        }
    }

    int32_t res = rhs;
    if constexpr (Op != VarOp::Set) {
        int32_t lhs = FlatGet(dst_tbl, dst_cv, lhs_id);
        if constexpr (Op == VarOp::Add) res = eu4::FixedAdd(lhs, rhs);
        else if constexpr (Op == VarOp::Sub) res = eu4::FixedSub(lhs, rhs);
        else if constexpr (Op == VarOp::Mul) res = eu4::FixedMul(lhs, rhs);
        else if constexpr (Op == VarOp::Div) res = eu4::FixedDiv(lhs, rhs);
    }

    if (g_cfg.verify_mode) {
        g_verify_ops.fetch_add(1, std::memory_order_relaxed);
        orig_fn(eff_void, scope, a3, a4);
        int32_t nv = 0;
        g_orig_get_var(dst_cv, &nv, lhs_str);
        if (res != nv) ReportMismatch(op_name, lhs_str->c_str(), res, nv, reinterpret_cast<uintptr_t>(dst_cv));
        FlatSet(dst_tbl, dst_cv, lhs_id, nv);
        return;
    }

    FlatSet(dst_tbl, dst_cv, lhs_id, res);
}

void __fastcall DetourRoundVarEff(void* eff_void, void* scope, uint64_t a3, uint64_t a4) {
    if (!eff_void || !scope || g_cfg.verify_mode || t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        g_orig_round_var_eff(eff_void, scope, a3, a4);
        return;
    }
    auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
    const auto* lhs_str = reinterpret_cast<const eu4::MsvcString*>(eff + 0x38);
    uint16_t lhs_id = InternAstString(lhs_str);
    void* dst_cv = nullptr;
    FlatTable* dst_tbl = ResolveTargetScope(scope, dst_cv);
    int32_t rhs = 0;
    if (lhs_id == 0 || !dst_tbl || !dst_cv || !ResolveEffectRhs(eff_void, scope, lhs_id, rhs)) {
        if (dst_tbl && dst_cv) FlushTableToNative(dst_tbl, dst_cv);
        g_orig_round_var_eff(eff_void, scope, a3, a4);
        if (dst_tbl) InvalidateTable(dst_tbl);
        return;
    }
    int32_t lhs = FlatGet(dst_tbl, dst_cv, lhs_id);
    FlatSetNoImport(dst_tbl, lhs_id, eu4::FixedRound(lhs, rhs));
    g_round_fast_cnt.fetch_add(1u, std::memory_order_relaxed);
}

void __fastcall DetourModVarEff(void* eff_void, void* scope, uint64_t a3, uint64_t a4) {
    if (!eff_void || !scope || g_cfg.verify_mode || t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        g_orig_mod_var_eff(eff_void, scope, a3, a4);
        return;
    }
    auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
    const auto* lhs_str = reinterpret_cast<const eu4::MsvcString*>(eff + 0x38);
    uint16_t lhs_id = InternAstString(lhs_str);
    void* dst_cv = nullptr;
    FlatTable* dst_tbl = ResolveTargetScope(scope, dst_cv);
    int32_t rhs = 0;
    if (lhs_id == 0 || !dst_tbl || !dst_cv || !ResolveEffectRhs(eff_void, scope, lhs_id, rhs)) {
        if (dst_tbl && dst_cv) FlushTableToNative(dst_tbl, dst_cv);
        g_orig_mod_var_eff(eff_void, scope, a3, a4);
        if (dst_tbl) InvalidateTable(dst_tbl);
        return;
    }
    int32_t lhs = FlatGet(dst_tbl, dst_cv, lhs_id);
    FlatSetNoImport(dst_tbl, lhs_id, eu4::FixedMod(lhs, rhs));
    g_mod_fast_cnt.fetch_add(1u, std::memory_order_relaxed);
}

void __fastcall DetourSqrtVarEff(void* eff_void, void* scope, uint64_t a3, uint64_t a4) {
    FlatTable* fallback_tbl = nullptr;
    if (eff_void && scope && !g_cfg.verify_mode && t_bypass_flat_vars == 0 && FastGetLocalVarDepth() == 0) {
        auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
        const auto* lhs_str = reinterpret_cast<const eu4::MsvcString*>(eff + 0x38);
        uint16_t lhs_id = InternAstString(lhs_str);
        void* dst_cv = nullptr;
        FlatTable* dst_tbl = ResolveTargetScope(scope, dst_cv);
        if (dst_tbl && dst_cv) {
            if (lhs_id != 0) {
                int32_t cur_v = FlatGet(dst_tbl, dst_cv, lhs_id);
                FlatSet(dst_tbl, dst_cv, lhs_id, eu4::FixedSqrt(cur_v));
                return;
            }
            FlushTableToNative(dst_tbl, dst_cv);
            fallback_tbl = dst_tbl;
        }
    }
    g_orig_sqrt_var_eff(eff_void, scope, a3, a4);
    if (fallback_tbl) InvalidateTable(fallback_tbl);
}

void __fastcall DetourExportVarEff(void* eff_void, void* scope, uint64_t a3, uint64_t a4) {
    if (!eff_void || !scope || g_cfg.verify_mode || t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        g_orig_export_var_eff(eff_void, scope, a3, a4);
        return;
    }
    auto* eff = reinterpret_cast<const uint8_t*>(eff_void);
    // Always flush pending batched estate/country/prov modifier recalcs before ANY export_to_variable
    // (covers both modifier exports AND trigger_value:estate_loyalty/development/unrest/local_autonomy!).
    if (HasAnyDirtyBatch()) {
        FlushDirtyEstatesInternal("export_var", 0);
    }
    auto* sc = reinterpret_cast<const uint8_t*>(scope);
    int32_t val = 0;
    // Match vanilla ExportVarEff (0x6A6F89) priority strictly: Eval1 before Eval2.
    bool ok = g_fn_export_eval1(eff_void, scope, &val) || g_fn_export_eval2(eff_void, scope, &val);
    if (!ok) {
        return;
    }
    // Match vanilla guard: refuse write on empty scope (tag == 0 && pid <= 0).
    uint32_t off = (sc[0x4B] != 0) ? 0x44u : 0x2Cu;
    uint64_t tag = *reinterpret_cast<const uint64_t*>(sc + off);
    int32_t cur_pid = *reinterpret_cast<const int32_t*>(sc + 0x28);
    if ((tag >> 56) == 0 && cur_pid <= 0) {
        return;
    }
    uint16_t lhs_id = InternAstString(reinterpret_cast<const eu4::MsvcString*>(eff + 0x58));
    if (lhs_id != 0) {
        void* dst_cv = nullptr;
        FlatTable* dst_tbl = ResolveTargetScope(scope, dst_cv);
        if (dst_tbl && dst_cv) {
            FlatSet(dst_tbl, dst_cv, lhs_id, val);
            HOT_INC(g_export_var_fast_cnt);
            return;
        }
    }
    // Fallback: write via native CVariables if scope/var_id couldn't be fast-mapped
    void* cv = nullptr;
    if ((tag >> 56) != 0) {
        int16_t cid = static_cast<int16_t>(tag >> 32);
        uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
        if (cm && cid >= 0) {
            const auto* carr  = *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array);
            const int32_t cnt = *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C);
            if (carr && cnt > 0 && static_cast<int32_t>(cid) < cnt && carr[cid]) {
                cv = reinterpret_cast<void*>(carr[cid] + eu4::OFF_Country_Variables);
            }
        }
    } else if (cur_pid > 0) {
        uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
        if (gs) {
            uintptr_t prov_arr = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
            if (prov_arr) cv = reinterpret_cast<void*>(prov_arr + static_cast<uintptr_t>(cur_pid) * eu4::OFF_Province_Stride + eu4::OFF_Province_Variables);
        }
    }
    if (cv) {
        DetourSetVariable(cv, reinterpret_cast<const eu4::MsvcString*>(eff + 0x58), &val);
    }
}

