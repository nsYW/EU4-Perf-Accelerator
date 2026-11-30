// Module: K-SWI Tier-0 + 1-Witness EventCanTrigger Accelerator
// Included inside namespace eu4_accel::(anonymous) from var_accel.cpp (zero TLS/inline overhead).

static constexpr struct { uint32_t off; uintptr_t global_rva; } kEventDlcPairs[11] = {
    {0xA64, 0x233FF54}, {0xA62, 0x233FF58}, {0xA63, 0x233FF5C}, {0xA65, 0x233FF60},
    {0xA66, 0x233FF50}, {0xA68, 0x233FED4}, {0xA67, 0x233FF94}, {0xA69, 0x233FF64},
    {0xA6A, 0x233FF40}, {0xA6C, 0x233FF30}, {0xA6B, 0x233FF68},
};

uint16_t ComputeEventDlcMask(const uint8_t* ev) {
    uint16_t mask = 0;
    for (uint32_t i = 0; i < 11; ++i) {
        if (ev[kEventDlcPairs[i].off] != 0) {
            mask |= static_cast<uint16_t>(1u << i);
        }
    }
    return mask;
}

__forceinline bool CheckEventDlcMaskExact(uint16_t mask) {
    uint32_t m = mask;
    unsigned long bit = 0;
    while (_BitScanForward(&bit, m)) {
        m &= (m - 1);
        if (!g_fn_check_dlc(reinterpret_cast<const uint8_t*>(g_eu4_base + kEventDlcPairs[bit].global_rva))) {
            return false;
        }
    }
    return true;
}

// Fast helper: cached current game year (1 integer compare per day)
__forceinline int32_t GetCurrentYearCached(uintptr_t gs) {
    int32_t raw_date = *reinterpret_cast<const int32_t*>(gs + eu4::OFF_GameState_Date);
    thread_local int32_t t_raw = static_cast<int32_t>(0x80000000u);
    thread_local int32_t t_yr  = 0;
    if (raw_date != t_raw) {
        t_yr  = g_fn_get_date_year(reinterpret_cast<const void*>(gs + eu4::OFF_GameState_Date));
        t_raw = raw_date;
    }
    return t_yr;
}

// K-SWI Tier-0 O(1) certificate check: returns true if event is PROVABLY FALSE (instant skip!).
__forceinline bool CheckEventTier0Reject(EventCacheSlot& slot, void* scope) {
    if (!slot.has_tier0_guards) return false;
    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) return false;

    if (slot.min_year > -1000000) {
        if (GetCurrentYearCached(gs) < slot.min_year) return true;
    }
    if (slot.req_gflag_id != 0xFFFFu) {
        uint32_t ep = g_global_flag_epoch.load(std::memory_order_acquire);
        bool has_gf = false;
        uint64_t packed = slot.cached_gflag_packed.load(std::memory_order_acquire);
        if (g_flag_hooks_installed && ep != 0 && static_cast<uint32_t>(packed >> 1) == ep) {
            has_gf = ((packed & 1ULL) != 0);
        } else {
            const auto* b = *reinterpret_cast<const uint16_t* const*>(gs + 0xB48);
            const auto* e = *reinterpret_cast<const uint16_t* const*>(gs + 0xB50);
            has_gf = SimdScanU16Array(b, e, slot.req_gflag_id);
            if (g_flag_hooks_installed && ep != 0) {
                uint64_t np = (static_cast<uint64_t>(ep) << 1) | (has_gf ? 1ULL : 0ULL);
                slot.cached_gflag_packed.store(np, std::memory_order_release);
            }
        }
        if (!has_gf) return true;
    }
    if (slot.req_ai | slot.req_war | slot.req_subj) {
        auto* sc = reinterpret_cast<const uint8_t*>(scope);
        uint32_t off = (sc[0x4B] != 0) ? 0x44u : 0x2Cu;
        uint64_t tag = *reinterpret_cast<const uint64_t*>(sc + off);
        if ((tag >> 56) != 0) {
            int16_t cid = static_cast<int16_t>(tag >> 32);
            if (slot.req_ai != 0) {
                uintptr_t beg = *reinterpret_cast<const uintptr_t*>(gs + 0x1D48);
                uintptr_t end = *reinterpret_cast<const uintptr_t*>(gs + 0x1D50);
                int32_t cnt = (beg && end >= beg) ? static_cast<int32_t>((end - beg) >> 2) : 0;
                if (cnt > 0 && cid >= 0 && cid < cnt) {
                    uint8_t is_ai = (*reinterpret_cast<const int32_t*>(beg + static_cast<int64_t>(cid) * 4) == 0) ? 1u : 0u;
                    uint8_t want  = (slot.req_ai == 1u) ? 1u : 0u;
                    if (is_ai != want) return true;
                }
            }
            if (slot.req_war | slot.req_subj) {
                const uint8_t* c = GetCountryFromScopeFast(scope);
                if (c) {
                    if (slot.req_war != 0) {
                        uint8_t want = (slot.req_war == 1u) ? 1u : 0u;
                        if (c[0x289B] != want) return true;
                    }
                    if (slot.req_subj != 0) {
                        uint8_t has_ov = static_cast<uint8_t>((*reinterpret_cast<const uint64_t*>(c + 0x18F0)) >> 56);
                        uint8_t want = (slot.req_subj == 1u) ? 1u : 0u;
                        if (has_ov != want) return true;
                    }
                }
            }
        }
    }
    return false;
}

// Extracts K-SWI Tier-0 top-level conjunction guards from CEvent::m_Trigger (ev + 0x40).
// Returns true if any immutable HasDlcTrig evaluated permanently FALSE.
bool ExtractEventTier0Cert(const uint8_t* ev, void* live_scope, EventCacheSlot& out_cert) {
    auto* arr = *reinterpret_cast<void* const* const*>(ev + 0x40 + 0x08);
    int32_t cnt = *reinterpret_cast<const int32_t*>(ev + 0x40 + 0x14);
    if (!arr || cnt <= 0 || cnt > 256) return false;

    bool perm_false = false;
    bool any_guard = false;
    for (int32_t i = 0; i < cnt; ++i) {
        void* ch = arr[i];
        if (!ch) continue;
        uintptr_t vt = *reinterpret_cast<const uintptr_t*>(ch);
        auto* tb = reinterpret_cast<const uint8_t*>(ch);
        if (vt == g_vtbl_has_dlc && g_fn_has_dlc_eval) {
            if (!g_fn_has_dlc_eval(ch, live_scope, 0, 0)) {
                g_has_dlc_folded.fetch_add(1, std::memory_order_relaxed);
                perm_false = true;
                break;
            }
        } else if (vt == g_vtbl_trig_is_year) {
            int32_t y = *reinterpret_cast<const int32_t*>(tb + 0x68);
            if (y > out_cert.min_year) out_cert.min_year = y;
            any_guard = true;
        } else if (vt == g_vtbl_trig_ai) {
            uint8_t want = tb[0x68] ? 1u : 2u;
            if (out_cert.req_ai != 0 && out_cert.req_ai != want) { perm_false = true; break; }
            out_cert.req_ai = want;
            any_guard = true;
        } else if (vt == g_vtbl_trig_is_at_war) {
            uint8_t want = tb[0x68] ? 1u : 2u;
            if (out_cert.req_war != 0 && out_cert.req_war != want) { perm_false = true; break; }
            out_cert.req_war = want;
            any_guard = true;
        } else if (vt == g_vtbl_trig_is_subj) {
            uint8_t want = tb[0x68] ? 1u : 2u;
            if (out_cert.req_subj != 0 && out_cert.req_subj != want) { perm_false = true; break; }
            out_cert.req_subj = want;
            any_guard = true;
        } else if (vt == g_vtbl_has_glob_flag && out_cert.req_gflag_id == 0xFFFFu) {
            if (*reinterpret_cast<const uint64_t*>(tb + 0x80) == 0) {
                uint16_t fid = *reinterpret_cast<const uint16_t*>(tb + 0x68);
                if (fid != 0xFFFFu) {
                    out_cert.req_gflag_id = fid;
                    any_guard = true;
                }
            }
        }
    }
    out_cert.has_tier0_guards = any_guard ? 1u : 0u;
    return perm_false;
}

// ---------------------------------------------------------------------------
// 1-Witness Adaptive Failure Shortcut (SAT Watched-Literal for CEvent::m_Trigger)
// Strictly whitelists ONLY 100% pure read-only leaf triggers (no side effects,
// no event_target dependency). On witness==FALSE, conjunction is mathematically
// guaranteed FALSE -> O(1) instant reject. On witness==TRUE, executes the exact
// unmodified trigger in original order (0 reordering on TRUE, 0 OOS risk).
// ---------------------------------------------------------------------------
enum WitnessKind : uint8_t {
    WK_NONE      = 0,
    WK_PROV_FLAG = 1,
    WK_CTRY_FLAG = 2,
    WK_PROV_MOD  = 3,
    WK_CTRY_MOD  = 4,
    WK_GOV_REF   = 5,
    WK_GOV_ATTR  = 6,
    WK_GOV_FLAG  = 7,
    WK_OVERLORD  = 8,
    WK_CTRY_INT  = 9,
    WK_PROV_PTR  = 10,
    WK_GLOB_FLAG = 11,
};

constexpr uint32_t kWitnessUnavailable = 0xFFFFFFFFu;

__forceinline uint8_t ClassifyPureWitnessChild(void* ch) {
    if (!ch) return WK_NONE;
    uintptr_t vt = *reinterpret_cast<const uintptr_t*>(ch);
    auto* tb = reinterpret_cast<const uint8_t*>(ch);
    if (g_cfg.simd_flags) {
        if (vt == g_vtbl_prov_flag && g_orig_has_prov_flag) {
            if (*reinterpret_cast<const uint64_t*>(tb + 0x80) == 0 &&
                *reinterpret_cast<const uint16_t*>(tb + 0x68) != 0xFFFFu) {
                return WK_PROV_FLAG;
            }
            return WK_NONE;
        }
        if (vt == g_vtbl_ctry_flag && g_orig_has_ctry_flag) {
            if (*reinterpret_cast<const uint64_t*>(tb + 0x80) == 0 &&
                *reinterpret_cast<const uint16_t*>(tb + 0x68) != 0xFFFFu) {
                return WK_CTRY_FLAG;
            }
            return WK_NONE;
        }
    }
    if (g_cfg.fast_mod_triggers) {
        if (vt == g_vtbl_has_prov_mod && g_orig_has_prov_mod) {
            if (*reinterpret_cast<void* const*>(tb + 0x70) == nullptr) {
                return WK_PROV_MOD;
            }
            return WK_NONE;
        }
        if (vt == g_vtbl_has_ctry_mod && g_orig_has_ctry_mod) {
            return WK_CTRY_MOD;
        }
    }
    if (g_cfg.fast_native_triggers) {
        if (vt == g_vtbl_trig_gov_ref)   return WK_GOV_REF;
        if (vt == g_vtbl_trig_gov_attr)  return WK_GOV_ATTR;
        if (vt == g_vtbl_trig_gov_flag)  return WK_GOV_FLAG;
        if (vt == g_vtbl_trig_overlord)  return WK_OVERLORD;
        if (vt == g_vtbl_trig_ctry_int)  return WK_CTRY_INT;
        if (vt == g_vtbl_has_glob_flag) {
            if (*reinterpret_cast<const uint64_t*>(tb + 0x80) == 0 &&
                *reinterpret_cast<const uint16_t*>(tb + 0x68) != 0xFFFFu) {
                return WK_GLOB_FLAG;
            }
            return WK_NONE;
        }
    }
    return WK_NONE;
}

__forceinline bool EvalPureWitnessChild(void* ch, uint8_t kind, void* scope) {
    switch (kind) {
        case WK_PROV_FLAG: return DetourHasProvFlag(ch, scope, 0, 0);
        case WK_CTRY_FLAG: return DetourHasCountryFlag(ch, scope, 0, 0);
        case WK_PROV_MOD:  return DetourHasProvModTrig(ch, scope, 0, 0);
        case WK_CTRY_MOD:  return DetourHasCtryModTrig(ch, scope, 0, 0);
        case WK_GOV_REF:   return FastTrig_GovReform_1D07830(ch, scope, 0, 0);
        case WK_GOV_ATTR:  return FastTrig_GovAttr_1D05760(ch, scope, 0, 0);
        case WK_GOV_FLAG:  return FastTrig_GovFlag_1CF3168(ch, scope, 0, 0);
        case WK_OVERLORD:  return FastTrig_OverlordB_1CF3AE8(ch, scope, 0, 0);
        case WK_CTRY_INT:  return FastTrig_CtryInt_1D079F0(ch, scope, 0, 0);
        case WK_GLOB_FLAG: return FastTrig_HasGlobalFlag_1CFC140(ch, scope, 0, 0);
        default:           return true;
    }
}

void LearnEventWitness(EventCacheSlot& slot, const uint8_t* ev, void* scope) {
    auto* arr = *reinterpret_cast<void* const* const*>(ev + 0x40 + 0x08);
    int32_t cnt = *reinterpret_cast<const int32_t*>(ev + 0x40 + 0x14);
    if (!arr || cnt < 2) {
        slot.witness_packed.store(kWitnessUnavailable, std::memory_order_relaxed);
        return;
    }
    int32_t lim = (cnt < 32) ? cnt : 32;
    bool any_candidate = false;
    // Start at index 1: index 0 is already evaluated first by normal execution.
    for (int32_t i = 1; i < lim; ++i) {
        uint8_t k = ClassifyPureWitnessChild(arr[i]);
        if (k == WK_NONE) continue;
        any_candidate = true;
        if (!EvalPureWitnessChild(arr[i], k, scope)) {
            uint32_t packed = (static_cast<uint32_t>(k) << 16) | static_cast<uint32_t>(i);
            slot.witness_packed.store(packed, std::memory_order_relaxed);
            slot.witness_misses.store(0, std::memory_order_relaxed);
            return;
        }
    }
    if (!any_candidate) {
        slot.witness_packed.store(kWitnessUnavailable, std::memory_order_relaxed);
    }
}

bool EvalEventSlotFast(EventCacheSlot& slot, void* ev_void, void* scope, uint64_t a3, uint64_t a4, bool& out_used_fast) {
    HOT_INC(g_fast_event_can_trig);
    if (slot.dlc_mask != 0 && !CheckEventDlcMaskExact(slot.dlc_mask)) {
        HOT_INC(g_fast_event_dlc_skips);
        return false;
    }
    uint8_t st = slot.state;
    if (st == EV_FALSE) { HOT_INC(g_fast_event_dlc_skips); return false; }
    if (st == EV_TRUE)  return true;
    if (CheckEventTier0Reject(slot, scope)) {
        HOT_INC(g_kswi_tier0_skips);
        return false;
    }

    auto* ev = reinterpret_cast<const uint8_t*>(ev_void);
    uint32_t wp = slot.witness_packed.load(std::memory_order_relaxed);
    if (wp != 0 && wp != kWitnessUnavailable) {
        auto* arr = *reinterpret_cast<void* const* const*>(ev + 0x40 + 0x08);
        int32_t cnt = *reinterpret_cast<const int32_t*>(ev + 0x40 + 0x14);
        uint32_t wi = wp & 0xFFFFu;
        uint8_t  wk = static_cast<uint8_t>(wp >> 16);
        if (arr && wi < static_cast<uint32_t>(cnt) && arr[wi]) {
            if (!EvalPureWitnessChild(arr[wi], wk, scope)) {
                slot.witness_misses.store(0, std::memory_order_relaxed);
                HOT_INC(g_event_witness_skips);
                out_used_fast = true;
                return false;
            }
        }
    }

    bool res = false;
    if (st == EV_COMPILED) {
        res = EvalCompiledTrigger(slot.trig, scope);
    } else {
        out_used_fast = false;
        res = g_orig_event_can_trigger(ev_void, scope, a3, a4);
    }

    if (!res && wp != kWitnessUnavailable) {
        if (wp == 0) {
            LearnEventWitness(slot, ev, scope);
        } else if (slot.witness_misses.fetch_add(1, std::memory_order_relaxed) >= 7) {
            slot.witness_misses.store(0, std::memory_order_relaxed);
            LearnEventWitness(slot, ev, scope);
        }
    }
    return res;
}

bool EvalEventCanTriggerFast(void* ev_void, void* scope, uint64_t a3, uint64_t a4, bool& out_used_fast) {
    out_used_fast = true;
    auto* ev = reinterpret_cast<const uint8_t*>(ev_void);
    uintptr_t k = reinterpret_cast<uintptr_t>(ev_void);
    uint32_t idx = static_cast<uint32_t>((k * 0x9e3779b97f4a7c15ULL) >> (64 - 15)) & kEventCacheMask;
    for (uint32_t probe = 0; probe < 16; ++probe) {
        EventCacheSlot& slot = g_event_cache[(idx + probe) & kEventCacheMask];
        uintptr_t cur = slot.key.load(std::memory_order_acquire);
        if (cur == k) {
            return EvalEventSlotFast(slot, ev_void, scope, a3, a4, out_used_fast);
        }
        if (cur == 0) {
            EventCacheSlot tmp{};
            tmp.dlc_mask = ComputeEventDlcMask(ev);
            uint8_t st = EV_FALLBACK;
            CompiledTrigger* ct = nullptr;
            int32_t cnt = *reinterpret_cast<const int32_t*>(ev + 0x40 + 0x14);
            if (cnt == 0) {
                st = EV_TRUE;
            } else if (ExtractEventTier0Cert(ev, scope, tmp)) {
                st = EV_FALSE;
            } else if (g_cfg.bytecode_triggers) {
                ct = GetOrCompileTrigger(const_cast<uint8_t*>(ev + 0x40), true, false);
                if (ct) {
                    if (ct->const_result == 1)      st = EV_FALSE;
                    else if (ct->const_result == 2) st = EV_TRUE;
                    else                            st = EV_COMPILED;
                }
            }
            uintptr_t expected = 0;
            if (slot.key.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
                slot.trig             = ct;
                slot.min_year         = tmp.min_year;
                slot.dlc_mask         = tmp.dlc_mask;
                slot.req_gflag_id     = tmp.req_gflag_id;
                slot.state            = st;
                slot.req_ai           = tmp.req_ai;
                slot.req_war          = tmp.req_war;
                slot.req_subj         = tmp.req_subj;
                slot.has_tier0_guards = tmp.has_tier0_guards;
                slot.witness_packed.store(0, std::memory_order_relaxed);
                slot.witness_misses.store(0, std::memory_order_relaxed);
                slot.key.store(k, std::memory_order_release);
                return EvalEventSlotFast(slot, ev_void, scope, a3, a4, out_used_fast);
            } else if (expected == 1) {
                while (slot.key.load(std::memory_order_acquire) == 1) { _mm_pause(); }
            }
            if (slot.key.load(std::memory_order_acquire) == k) {
                return EvalEventSlotFast(slot, ev_void, scope, a3, a4, out_used_fast);
            }
            tmp.state = st;
            tmp.trig = ct;
            return EvalEventSlotFast(tmp, ev_void, scope, a3, a4, out_used_fast);
        } else if (cur == 1) {
            while (slot.key.load(std::memory_order_acquire) == 1) { _mm_pause(); }
            if (slot.key.load(std::memory_order_acquire) == k) {
                return EvalEventSlotFast(slot, ev_void, scope, a3, a4, out_used_fast);
            }
        }
    }
    out_used_fast = false;
    return g_orig_event_can_trigger(ev_void, scope, a3, a4);
}

bool __fastcall DetourEventCanTrigger(void* ev_void, void* scope, uint64_t a3, uint64_t a4) {
    if (t_force_native_trig || !g_cfg.fast_event_triggers || g_cfg.verify_mode || !ev_void || !scope ||
        t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        return g_orig_event_can_trigger(ev_void, scope, a3, a4);
    }
    if (g_cfg.verify_rk && t_in_trig_verify == 0) {
        ++t_in_trig_verify;
        bool used_fast = false;
        bool fast_r = EvalEventCanTriggerFast(ev_void, scope, a3, a4, used_fast);
        bool prev_force = t_force_native_trig;
        t_force_native_trig = true;
        bool orig_r = g_orig_event_can_trigger(ev_void, scope, a3, a4);
        t_force_native_trig = prev_force;
        --t_in_trig_verify;
        if (used_fast) RecordTrigVerify("EventCanTrig", ev_void, fast_r, orig_r);
        return orig_r;
    }
    bool unused_fast = false;
    return EvalEventCanTriggerFast(ev_void, scope, a3, a4, unused_fast);
}

