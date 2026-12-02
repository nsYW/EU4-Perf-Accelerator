// Included inside namespace eu4_accel::(anonymous) from var_accel.cpp (zero TLS/inline overhead).

static const struct { uint32_t off; const uintptr_t* global_rva; } kEventDlcPairs[11] = {
    {0xA64, &eu4::RVA_g_Dlc_A64}, {0xA62, &eu4::RVA_g_Dlc_A62}, {0xA63, &eu4::RVA_g_Dlc_A63}, {0xA65, &eu4::RVA_g_Dlc_A65},
    {0xA66, &eu4::RVA_g_Dlc_A66}, {0xA68, &eu4::RVA_g_Dlc_A68}, {0xA67, &eu4::RVA_g_Dlc_A67}, {0xA69, &eu4::RVA_g_Dlc_A69},
    {0xA6A, &eu4::RVA_g_Dlc_A6A}, {0xA6C, &eu4::RVA_g_Dlc_A6C}, {0xA6B, &eu4::RVA_g_Dlc_A6B},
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
        if (!g_fn_check_dlc(reinterpret_cast<const uint8_t*>(g_eu4_base + *kEventDlcPairs[bit].global_rva))) {
            return false;
        }
    }
    return true;
}

__forceinline bool CheckEventTier0Reject(EventCacheSlot& slot, void* scope) {
    if (!slot.has_tier0_guards) return false;
    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) return false;

    if (slot.min_year > -1000000 || slot.max_year < 1000000) {
        int32_t cy = GetCurrentYearCached(gs);
        if (cy < slot.min_year || cy > slot.max_year) return true;
    }
    if (slot.req_tag_cid >= 0 || slot.forb_tag_cid >= 0) {
        auto* sc = reinterpret_cast<const uint8_t*>(scope);
        uint32_t off = (sc[0x4B] != 0) ? 0x44u : 0x2Cu;
        uint64_t tag = *reinterpret_cast<const uint64_t*>(sc + off);
        if ((tag >> 56) != 0) {
            int16_t cid = static_cast<int16_t>(tag >> 32);
            if (slot.req_tag_cid >= 0 && cid != slot.req_tag_cid) return true;
            if (slot.forb_tag_cid >= 0 && cid == slot.forb_tag_cid) return true;
        }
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
    if (slot.forb_gflag_id != 0xFFFFu) {
        const auto* b = *reinterpret_cast<const uint16_t* const*>(gs + 0xB48);
        const auto* e = *reinterpret_cast<const uint16_t* const*>(gs + 0xB50);
        if (SimdScanU16Array(b, e, slot.forb_gflag_id)) return true;
    }
    if (slot.req_pflag_id != 0xFFFFu) {
        int32_t pid = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(scope) + 0x28);
        if (pid > 0) {
            bool bres = false;
            bool has_pf = mt_custom::TryQueryProvFlagBitset(pid, slot.req_pflag_id, bres)
                ? bres : CheckProvFlagSimd(pid, slot.req_pflag_id);
            if (!has_pf) return true;
        }
    }
    if (slot.req_cflag_id != 0xFFFFu || slot.forb_cflag_id != 0xFFFFu) {
        auto* sc = reinterpret_cast<const uint8_t*>(scope);
        uint32_t off = (sc[0x4B] != 0) ? 0x44u : 0x2Cu;
        uint64_t tag = *reinterpret_cast<const uint64_t*>(sc + off);
        if ((tag >> 56) != 0) {
            int16_t cid = static_cast<int16_t>(tag >> 32);
            if (slot.req_cflag_id != 0xFFFFu && !CheckCountryFlagSimd(cid, slot.req_cflag_id)) return true;
            if (slot.forb_cflag_id != 0xFFFFu && CheckCountryFlagSimd(cid, slot.forb_cflag_id)) return true;
        }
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
bool ExtractEventTier0Cert(const uint8_t* ev, void* live_scope, EventCacheSlot& out_cert) {
    auto* arr = *reinterpret_cast<void* const* const*>(ev + 0x40 + 0x08);
    int32_t cnt = *reinterpret_cast<const int32_t*>(ev + 0x40 + 0x14);
    if (!arr || cnt <= 0 || cnt > 256) return false;

    const uintptr_t vt_tag = g_eu4_base + eu4::RVA_Vtbl_TrigTag;
    const uintptr_t vt_not = g_eu4_base + eu4::RVA_Vtbl_NotTrig;
    bool perm_false = false;
    bool any_guard = false;
    for (int32_t i = 0; i < cnt; ++i) {
        void* ch = arr[i];
        if (!ch) continue;
        uintptr_t vt = *reinterpret_cast<const uintptr_t*>(ch);
        auto* tb = reinterpret_cast<const uint8_t*>(ch);
        if (vt == g_vtbl_trig_always && tb[0x68] == 0) {
            perm_false = true;
            break;
        } else if (vt == g_vtbl_has_dlc && g_fn_has_dlc_eval) {
            if (!g_fn_has_dlc_eval(ch, live_scope, 0, 0)) {
                g_has_dlc_folded.fetch_add(1, std::memory_order_relaxed);
                perm_false = true;
                break;
            }
        } else if (vt == g_vtbl_trig_is_year) {
            int32_t y = *reinterpret_cast<const int32_t*>(tb + 0x68);
            if (y > out_cert.min_year) out_cert.min_year = y;
            if (out_cert.min_year > out_cert.max_year) { perm_false = true; break; }
            any_guard = true;
        } else if (vt == vt_tag) {
            const uint64_t t = *reinterpret_cast<const uint64_t*>(tb + 0x48);
            if (((t >> 56) & 0xFFu) != 0u) {
                const int16_t cid = static_cast<int16_t>(t >> 32);
                if (cid >= 0) {
                    if (out_cert.req_tag_cid >= 0 && out_cert.req_tag_cid != cid) { perm_false = true; break; }
                    out_cert.req_tag_cid = cid;
                    any_guard = true;
                }
            }
        } else if (vt == vt_not) {
            auto* narr = *reinterpret_cast<void* const* const*>(tb + 0x08);
            const int32_t ncnt = *reinterpret_cast<const int32_t*>(tb + 0x14);
            if (narr && ncnt > 0 && ncnt <= 32) {
                for (int32_t j = 0; j < ncnt; ++j) {
                    void* nch = narr[j];
                    if (!nch) continue;
                    uintptr_t nvt = *reinterpret_cast<const uintptr_t*>(nch);
                    auto* ntb = reinterpret_cast<const uint8_t*>(nch);
                    if (nvt == g_vtbl_trig_is_year) {
                        int32_t y = *reinterpret_cast<const int32_t*>(ntb + 0x68) - 1;
                        if (y < out_cert.max_year) out_cert.max_year = y;
                        if (out_cert.min_year > out_cert.max_year) { perm_false = true; break; }
                        any_guard = true;
                    } else if (nvt == vt_tag && out_cert.forb_tag_cid < 0) {
                        const uint64_t t = *reinterpret_cast<const uint64_t*>(ntb + 0x48);
                        if (((t >> 56) & 0xFFu) != 0u) {
                            const int16_t cid = static_cast<int16_t>(t >> 32);
                            if (cid >= 0) {
                                out_cert.forb_tag_cid = cid;
                                any_guard = true;
                            }
                        }
                    } else if (nvt == g_vtbl_has_glob_flag && out_cert.forb_gflag_id == 0xFFFFu) {
                        if (*reinterpret_cast<const uint64_t*>(ntb + 0x80) == 0) {
                            uint16_t fid = *reinterpret_cast<const uint16_t*>(ntb + 0x68);
                            if (fid != 0xFFFFu) {
                                out_cert.forb_gflag_id = fid;
                                any_guard = true;
                            }
                        }
                    } else if (nvt == g_vtbl_ctry_flag && out_cert.forb_cflag_id == 0xFFFFu) {
                        if (*reinterpret_cast<const uint64_t*>(ntb + 0x80) == 0) {
                            uint16_t fid = *reinterpret_cast<const uint16_t*>(ntb + 0x68);
                            if (fid != 0xFFFFu) {
                                out_cert.forb_cflag_id = fid;
                                any_guard = true;
                            }
                        }
                    }
                }
                if (perm_false) break;
            }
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
        } else if (vt == g_vtbl_ctry_flag && out_cert.req_cflag_id == 0xFFFFu) {
            if (*reinterpret_cast<const uint64_t*>(tb + 0x80) == 0) {
                uint16_t fid = *reinterpret_cast<const uint16_t*>(tb + 0x68);
                if (fid != 0xFFFFu) {
                    out_cert.req_cflag_id = fid;
                    any_guard = true;
                }
            }
        } else if (vt == g_vtbl_prov_flag && out_cert.req_pflag_id == 0xFFFFu) {
            if (*reinterpret_cast<const uint64_t*>(tb + 0x80) == 0) {
                uint16_t fid = *reinterpret_cast<const uint16_t*>(tb + 0x68);
                if (fid != 0xFFFFu) {
                    out_cert.req_pflag_id = fid;
                    any_guard = true;
                }
            }
        }
    }
    out_cert.has_tier0_guards = any_guard ? 1u : 0u;
    return perm_false;
}

// Fast read-only witness kinds; if witness passes, evaluate unmodified trigger in original order (0 reordering on TRUE, 0 OOS risk).
enum WitnessKind : uint8_t {
    WK_NONE        = 0,
    WK_PROV_FLAG   = 1,
    WK_CTRY_FLAG   = 2,
    WK_PROV_MOD    = 3,
    WK_CTRY_MOD    = 4,
    WK_GOV_REF     = 5,
    WK_GOV_ATTR    = 6,
    WK_GOV_FLAG    = 7,
    WK_OVERLORD    = 8,
    WK_CTRY_INT    = 9,
    WK_GLOB_FLAG   = 11,
    WK_IS_CITY_RAW = 12,
    WK_IS_COLONY   = 13,
    WK_HAS_BLDG    = 14,
    WK_IS_CAPITAL  = 15,
    WK_EXISTS_TAG  = 16,
    WK_PROV_PTR550 = 17,
    WK_PROV_BIT3   = 18,
    WK_PROV958_B6  = 19,
    WK_PROV_PTR388 = 20,
    WK_CHECK_VAR   = 21,
    WK_ISEQ_VAR    = 22,
    WK_NOT_PURE    = 23,
};

constexpr uint32_t kWitnessUnavailable = 0xFFFFFFFFu;

__forceinline bool EvalProvFlagDirect(void* ch, void* scope) {
    int32_t pid = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(scope) + 0x28);
    auto* ft = reinterpret_cast<const uint8_t*>(ch);
    if (pid <= 0 || *reinterpret_cast<const uint64_t*>(ft + 0x80) != 0) {
        return g_orig_has_prov_flag(ch, scope, 0, 0);
    }
    uint16_t fid = *reinterpret_cast<const uint16_t*>(ft + 0x68);
    if (fid == 0xFFFFu) return g_orig_has_prov_flag(ch, scope, 0, 0);
    bool bres = false;
    return mt_custom::TryQueryProvFlagBitset(pid, fid, bres) ? bres : CheckProvFlagSimd(pid, fid);
}

__forceinline bool EvalCtryFlagDirect(void* ch, void* scope) {
    auto* sc = reinterpret_cast<const uint8_t*>(scope);
    uint32_t off = (sc[0x4B] != 0) ? 0x44u : 0x2Cu;
    uint64_t tag = *reinterpret_cast<const uint64_t*>(sc + off);
    auto* ft = reinterpret_cast<const uint8_t*>(ch);
    if ((tag >> 56) == 0 || *reinterpret_cast<const uint64_t*>(ft + 0x80) != 0) {
        return g_orig_has_ctry_flag(ch, scope, 0, 0);
    }
    uint16_t fid = *reinterpret_cast<const uint16_t*>(ft + 0x68);
    if (fid == 0xFFFFu) return g_orig_has_ctry_flag(ch, scope, 0, 0);
    return CheckCountryFlagSimd(static_cast<int16_t>(tag >> 32), fid);
}

__forceinline bool EvalProvModDirect(void* ch, void* scope) {
    int32_t pid = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(scope) + 0x28);
    if (pid <= 0 || static_cast<uint32_t>(pid) >= kMaxProvinces) {
        return g_orig_has_prov_mod(ch, scope, 0, 0);
    }
    auto* tr = reinterpret_cast<const uint8_t*>(ch);
    if (*reinterpret_cast<void* const*>(tr + 0x70) != nullptr) {
        return g_orig_has_prov_mod(ch, scope, 0, 0);
    }
    void* mod_def = *reinterpret_cast<void* const*>(tr + 0x68);
    if (!mod_def) return false;
    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) return g_orig_has_prov_mod(ch, scope, 0, 0);
    uintptr_t prov_arr = *reinterpret_cast<const uintptr_t*>(gs + eu4::OFF_GameState_Provinces);
    if (!prov_arr) return g_orig_has_prov_mod(ch, scope, 0, 0);
    const auto* prov = reinterpret_cast<const uint8_t*>(prov_arr + static_cast<uintptr_t>(pid) * eu4::OFF_Province_Stride);
    return ProvHasModDef(prov, mod_def);
}

__forceinline bool EvalCtryModDirect(void* ch, void* scope) {
    const uint8_t* country = GetCountryFromScopeFast(scope);
    if (!country) return g_orig_has_ctry_mod(ch, scope, 0, 0);
    void* mod_def = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(ch) + 0x68);
    if (!mod_def) return false;
    const uint8_t* n1 = *reinterpret_cast<const uint8_t* const*>(country + 0x1F0);
    while (n1) {
        const uint8_t* next = *reinterpret_cast<const uint8_t* const*>(n1 + 0x10);
        if (next) _mm_prefetch(reinterpret_cast<const char*>(next), _MM_HINT_T0);
        const uint8_t* entry = *reinterpret_cast<const uint8_t* const*>(n1);
        if (entry && *reinterpret_cast<void* const*>(entry + 0x30) == mod_def) return true;
        n1 = next;
    }
    // List 2 (country + 0x220, triggered/static country modifiers) stores CModifierDef* DIRECTLY at *(node + 0x00)
    // (binary-verified at 0xC4ECE5: cmp qword ptr [rcx], rdx).
    const uint8_t* n2 = *reinterpret_cast<const uint8_t* const*>(country + 0x220);
    while (n2) {
        const uint8_t* next = *reinterpret_cast<const uint8_t* const*>(n2 + 0x10);
        if (next) _mm_prefetch(reinterpret_cast<const char*>(next), _MM_HINT_T0);
        if (*reinterpret_cast<void* const*>(n2) == mod_def) return true;
        n2 = next;
    }
    return false;
}

__forceinline bool EvalCheckVarDirect(void* ch, void* scope, bool is_eq) {
    auto* ct = reinterpret_cast<const uint8_t*>(ch);
    uint16_t lhs_id = InternAstString(reinterpret_cast<const eu4::MsvcString*>(ct + 0x68));
    bool has_rhs = (*reinterpret_cast<const uint64_t*>(ct + 0x98) != 0);
    uint16_t rhs_id = has_rhs ? InternAstString(reinterpret_cast<const eu4::MsvcString*>(ct + 0x88)) : 0;
    if (lhs_id == 0 || (has_rhs && rhs_id == 0)) return true; // conservative: fall through to full eval
    void* cv = nullptr;
    FlatTable* tbl = ResolveReadScope(scope, cv);
    if (!tbl || !cv) return true;
    EnsureImported(tbl, cv);
    int32_t lhs = FlatGetNoImport(tbl, lhs_id);
    int32_t rhs = has_rhs ? FlatGetNoImport(tbl, rhs_id) : *reinterpret_cast<const int32_t*>(ct + 0xA8);
    return is_eq ? (lhs == rhs) : (lhs >= rhs);
}

__forceinline uint8_t ClassifyPureWitnessLeaf(void* ch) {
    if (!ch) return WK_NONE;
    uintptr_t vt = *reinterpret_cast<const uintptr_t*>(ch);
    auto* tb = reinterpret_cast<const uint8_t*>(ch);
    if (vt == g_vtbl_prov_flag && g_orig_has_prov_flag) {
        return (*reinterpret_cast<const uint64_t*>(tb + 0x80) == 0 &&
                *reinterpret_cast<const uint16_t*>(tb + 0x68) != 0xFFFFu) ? WK_PROV_FLAG : WK_NONE;
    }
    if (vt == g_vtbl_ctry_flag && g_orig_has_ctry_flag) {
        return (*reinterpret_cast<const uint64_t*>(tb + 0x80) == 0 &&
                *reinterpret_cast<const uint16_t*>(tb + 0x68) != 0xFFFFu) ? WK_CTRY_FLAG : WK_NONE;
    }
    if (vt == g_vtbl_has_prov_mod && g_orig_has_prov_mod) {
        return (*reinterpret_cast<void* const*>(tb + 0x70) == nullptr) ? WK_PROV_MOD : WK_NONE;
    }
    if (vt == g_vtbl_has_ctry_mod && g_orig_has_ctry_mod) {
        return WK_CTRY_MOD;
    }
    if (vt == g_vtbl_trig_gov_ref)      return WK_GOV_REF;
    if (vt == g_vtbl_trig_gov_attr)     return WK_GOV_ATTR;
    if (vt == g_vtbl_trig_gov_flag)     return WK_GOV_FLAG;
    if (vt == g_vtbl_trig_overlord)     return WK_OVERLORD;
    if (vt == g_vtbl_trig_ctry_int)     return WK_CTRY_INT;
    if (vt == g_vtbl_trig_is_city_raw)  return WK_IS_CITY_RAW;
    if (vt == g_vtbl_trig_is_colony)    return WK_IS_COLONY;
    if (vt == g_vtbl_trig_has_building) return WK_HAS_BLDG;
    if (vt == g_vtbl_trig_is_capital)   return WK_IS_CAPITAL;
    if (vt == g_vtbl_trig_exists_tag)   return WK_EXISTS_TAG;
    if (vt == g_vtbl_trig_prov_ptr550)  return WK_PROV_PTR550;
    if (vt == g_vtbl_trig_prov_bit3)    return WK_PROV_BIT3;
    if (vt == g_vtbl_trig_prov958_bit6) return WK_PROV958_B6;
    if (vt == g_vtbl_trig_prov_ptr388)  return WK_PROV_PTR388;
    if (vt == g_vtbl_has_glob_flag) {
        return (*reinterpret_cast<const uint64_t*>(tb + 0x80) == 0 &&
                *reinterpret_cast<const uint16_t*>(tb + 0x68) != 0xFFFFu) ? WK_GLOB_FLAG : WK_NONE;
    }
    if (g_cfg.fast_variables && (vt == g_vtbl_chk || vt == g_vtbl_iseq)) {
        if ((*reinterpret_cast<const uint32_t*>(tb + 0x60) & 0x4000u) == 0) {
            return (vt == g_vtbl_chk) ? WK_CHECK_VAR : WK_ISEQ_VAR;
        }
    }
    return WK_NONE;
}

__forceinline uint8_t ClassifyPureWitnessChild(void* ch) {
    if (!ch) return WK_NONE;
    uint8_t k = ClassifyPureWitnessLeaf(ch);
    if (k != WK_NONE) return k;
    uintptr_t vt = *reinterpret_cast<const uintptr_t*>(ch);
    if (vt == g_vtbl_not) {
        auto* tr = reinterpret_cast<const uint8_t*>(ch);
        auto* arr = *reinterpret_cast<void* const* const*>(tr + 0x08);
        int32_t cnt = *reinterpret_cast<const int32_t*>(tr + 0x14);
        if (cnt == 1 && arr && arr[0] && ClassifyPureWitnessLeaf(arr[0]) != WK_NONE) {
            return WK_NOT_PURE;
        }
    }
    return WK_NONE;
}

__forceinline bool EvalPureWitnessLeaf(void* ch, uint8_t kind, void* scope) {
    switch (kind) {
        case WK_PROV_FLAG:   return EvalProvFlagDirect(ch, scope);
        case WK_CTRY_FLAG:   return EvalCtryFlagDirect(ch, scope);
        case WK_PROV_MOD:    return EvalProvModDirect(ch, scope);
        case WK_CTRY_MOD:    return EvalCtryModDirect(ch, scope);
        case WK_GOV_REF:     return FastTrig_GovReform_1D07830(ch, scope, 0, 0);
        case WK_GOV_ATTR:    return FastTrig_GovAttr_1D05760(ch, scope, 0, 0);
        case WK_GOV_FLAG:    return FastTrig_GovFlag_1CF3168(ch, scope, 0, 0);
        case WK_OVERLORD:    return FastTrig_OverlordB_1CF3AE8(ch, scope, 0, 0);
        case WK_CTRY_INT:    return FastTrig_CtryInt_1D079F0(ch, scope, 0, 0);
        case WK_GLOB_FLAG:   return FastTrig_HasGlobalFlag_1CFC140(ch, scope, 0, 0);
        case WK_IS_CITY_RAW: return FastTrig_IsCityRaw_1CFC4C0(ch, scope, 0, 0);
        case WK_IS_COLONY:   return FastTrig_IsColony_1CFCA80(ch, scope, 0, 0);
        case WK_HAS_BLDG:    return FastTrig_HasBuilding_1CF9D10(ch, scope, 0, 0);
        case WK_IS_CAPITAL:  return FastTrig_IsCapital_1CF8510(ch, scope, 0, 0);
        case WK_EXISTS_TAG:  return FastTrig_ExistsTag_1D07230(ch, scope, 0, 0);
        case WK_PROV_PTR550: return FastTrig_ProvPtr550_1D00280(ch, scope, 0, 0);
        case WK_PROV_BIT3:   return FastTrig_ProvBit3_1CFCA00(ch, scope, 0, 0);
        case WK_PROV958_B6:  return FastTrig_Prov958Bit6_1CFC900(ch, scope, 0, 0);
        case WK_PROV_PTR388: return FastTrig_ProvPtr388_1CFC880(ch, scope, 0, 0);
        case WK_CHECK_VAR:   return EvalCheckVarDirect(ch, scope, false);
        case WK_ISEQ_VAR:    return EvalCheckVarDirect(ch, scope, true);
        default:             return true;
    }
}

__forceinline bool EvalPureWitnessChild(void* ch, uint8_t kind, void* scope) {
    if (kind == WK_NOT_PURE) {
        auto* tr = reinterpret_cast<const uint8_t*>(ch);
        auto* arr = *reinterpret_cast<void* const* const*>(tr + 0x08);
        if (!arr || !arr[0]) return true;
        uint8_t ik = ClassifyPureWitnessLeaf(arr[0]);
        if (ik == WK_NONE) return true;
        // Never false-reject on missing read scope for check_variable inside NOT
        if (ik == WK_CHECK_VAR || ik == WK_ISEQ_VAR) {
            void* cv = nullptr;
            if (!ResolveReadScope(scope, cv) || !cv) return true;
        }
        return !EvalPureWitnessLeaf(arr[0], ik, scope);
    }
    return EvalPureWitnessLeaf(ch, kind, scope);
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
    uint32_t prev_w1 = slot.witness_packed.load(std::memory_order_relaxed);
    uint32_t found1 = 0, found2 = 0;
    // Start at index 0 for universal 2-Watched-Literal so even index-0 expensive children get cached as pure witnesses
    for (int32_t i = 0; i < lim; ++i) {
        uint8_t k = ClassifyPureWitnessChild(arr[i]);
        if (k == WK_NONE) continue;
        any_candidate = true;
        if (!EvalPureWitnessChild(arr[i], k, scope)) {
            uint32_t packed = (static_cast<uint32_t>(k) << 16) | static_cast<uint32_t>(i);
            if (found1 == 0) {
                found1 = packed;
            } else {
                found2 = packed;
                break;
            }
        }
    }
    if (found1 != 0) {
        if (prev_w1 != 0 && prev_w1 != kWitnessUnavailable && prev_w1 != found1 && found2 == 0) {
            if (slot.witness2_packed.load(std::memory_order_relaxed) != prev_w1) {
                slot.witness2_packed.store(prev_w1, std::memory_order_relaxed);
            }
        } else if (found2 != 0 && slot.witness2_packed.load(std::memory_order_relaxed) != found2) {
            slot.witness2_packed.store(found2, std::memory_order_relaxed);
        }
        if (prev_w1 != found1) {
            slot.witness_packed.store(found1, std::memory_order_relaxed);
        }
        if (slot.witness_misses.load(std::memory_order_relaxed) != 0) {
            slot.witness_misses.store(0, std::memory_order_relaxed);
        }
        return;
    }
    if (!any_candidate) {
        if (prev_w1 != kWitnessUnavailable) {
            slot.witness_packed.store(kWitnessUnavailable, std::memory_order_relaxed);
        }
    } else if (prev_w1 == 0 && slot.witness_misses.load(std::memory_order_relaxed) == 0) {
        slot.witness_misses.store(1, std::memory_order_relaxed);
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
                HOT_INC(g_event_witness_skips);
                out_used_fast = true;
                return false;
            }
        }
        uint32_t wp2 = slot.witness2_packed.load(std::memory_order_relaxed);
        if (wp2 != 0 && wp2 != kWitnessUnavailable) {
            uint32_t wi2 = wp2 & 0xFFFFu;
            uint8_t  wk2 = static_cast<uint8_t>(wp2 >> 16);
            if (arr && wi2 < static_cast<uint32_t>(cnt) && arr[wi2]) {
                if (!EvalPureWitnessChild(arr[wi2], wk2, scope)) {
                    HOT_INC(g_event_witness_skips);
                    out_used_fast = true;
                    return false;
                }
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

    // Keep EventCacheSlot 100% read-only in steady state (zero cross-core MESI RFO / lock xadd traffic
    // across 24 TBB threads during parallel EventCanTrigger evaluation!).
    if (!res && wp != kWitnessUnavailable) {
        thread_local uint32_t tl_witness_sample = 0;
        if (wp == 0) {
            if (slot.witness_misses.load(std::memory_order_relaxed) == 0 ||
                (++tl_witness_sample & 255u) == 0u) {
                LearnEventWitness(slot, ev, scope);
            }
        } else if ((++tl_witness_sample & 1023u) == 0u) {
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
                slot.max_year         = tmp.max_year;
                slot.req_tag_cid      = tmp.req_tag_cid;
                slot.forb_tag_cid     = tmp.forb_tag_cid;
                slot.forb_gflag_id    = tmp.forb_gflag_id;
                slot.forb_cflag_id    = tmp.forb_cflag_id;
                slot.dlc_mask         = tmp.dlc_mask;
                slot.req_gflag_id     = tmp.req_gflag_id;
                slot.req_cflag_id     = tmp.req_cflag_id;
                slot.req_pflag_id     = tmp.req_pflag_id;
                slot.state            = st;
                slot.req_ai           = tmp.req_ai;
                slot.req_war          = tmp.req_war;
                slot.req_subj         = tmp.req_subj;
                slot.has_tier0_guards = tmp.has_tier0_guards;
                slot.witness_packed.store(0, std::memory_order_relaxed);
                slot.witness2_packed.store(0, std::memory_order_relaxed);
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
        --t_in_trig_verify;
        if (!used_fast) return fast_r;
        return VerifyTrigOrReturn("EventCanTrig", ev_void, fast_r, [&] {
            return g_orig_event_can_trigger(ev_void, scope, a3, a4);
        });
    }
    bool unused_fast = false;
    return EvalEventCanTriggerFast(ev_void, scope, a3, a4, unused_fast);
}

// CEstate::IsValidForCountry (0x723120) Pure Read-Only x64 JIT Accelerator
struct EstateCacheSlot {
    std::atomic<uintptr_t> key{0};
    CompiledTrigger*       ct = nullptr;
    uint8_t                const_res = 0; // 0=compiled/dynamic, 1=always false, 2=always true (after gov check)
};
constexpr uint32_t kEstateCacheSize = 64;
constexpr uint32_t kEstateCacheMask = kEstateCacheSize - 1u;
alignas(64) EstateCacheSlot g_estate_valid_cache[kEstateCacheSize]{};

// ============================================================================
// CCountry::UpdateEstates (0x37C730) TLS Hoisted Frame
// Caches HasNoEstates (0x7ACC80) ONCE per UpdateEstates + reuses ONE CEventScope
// across all EstateIsValid, EstateUpdPriv, and ValidateReforms calls (both MT30 & UNIVERSAL_NATIVE!).
// ============================================================================
struct UpdEstatesFrame {
    const uint8_t* ctry           = nullptr;
    uint64_t       country_tag    = 0;
    const uint8_t* gov_ref_snap   = nullptr;
    uint64_t       gov_dq_sz_snap = 0;
    uintptr_t      estates_sz_snap = 0;
    int8_t         has_no_estates = -1; // -1=uncomputed, 0=false, 1=true
    bool           scope_init     = false;
    bool           scope_in_use   = false;
    // Lazy per-country 20D K-SWI attribute snapshot cached ONCE per UpdateEstates
    bool            kswi_init        = false;
    int16_t         this_cid         = -1;
    bool            is_subj          = false;
    uintptr_t       subj_type        = 0;
    int32_t         my_gov_cat       = -1;
    uintptr_t       my_relig         = 0;
    uintptr_t       my_rg            = 0;
    uintptr_t       my_cult          = 0;
    uintptr_t       my_cg            = 0;
    uintptr_t       cur_age          = 0;
    int32_t         cur_year         = 0;
    int32_t         my_cities        = 0;
    int32_t         my_owned_cnt     = 0;
    int32_t         my_adm           = 999;
    int32_t         my_dip           = 999;
    int32_t         my_mil           = 999;
    int8_t          my_fem           = -1;
    int8_t          my_con           = -1;
    int32_t         my_t0            = 999;
    int32_t         my_t1            = 999;
    int32_t         my_t2            = 999;
    int8_t          my_eoc           = 0;
    int8_t          my_rev           = 0;
    int8_t          my_war           = 0;
    int32_t         my_inst_cnt      = 0;
    uint64_t        my_inst_mask     = 0;
    const uint16_t* gf_beg           = nullptr;
    const uint16_t* gf_end           = nullptr;
    uint32_t        n_reforms        = 0;
    bool            reforms_overflow = false;
    uintptr_t       reforms[32]{};
    alignas(16) uint8_t sc[0xD0];
    UpdEstatesFrame* prev         = nullptr;
};
thread_local UpdEstatesFrame* tl_updest_frame = nullptr;

__forceinline void InitCountryEventScope(uint8_t* sc, uint64_t tag);
bool CheckEstateKswiReject(void* estate_void, uint64_t tag);
void __fastcall DetourDailyProvTbb1(void* prov_void, const int32_t* rand_table);

__forceinline uintptr_t ReadCountryEstatesSpan(const uint8_t* ctry) {
    if (!ctry) return 0u;
    return *reinterpret_cast<const uintptr_t*>(ctry + 0x21B8)
         - *reinterpret_cast<const uintptr_t*>(ctry + 0x21B0);
}

__forceinline void InvalidateUpdEstatesFrame(uint64_t tag) {
    if (tl_updest_frame && tl_updest_frame->country_tag == tag) {
        tl_updest_frame->has_no_estates = -1;
        tl_updest_frame->kswi_init = false;
    }
}

struct UpdEstatesFrameGuard {
    UpdEstatesFrame frame{};
    explicit UpdEstatesFrameGuard(const void* ctry_void) {
        if (ctry_void) {
            frame.ctry = reinterpret_cast<const uint8_t*>(ctry_void);
            frame.country_tag = *reinterpret_cast<const uint64_t*>(frame.ctry + 0x20);
            frame.estates_sz_snap = ReadCountryEstatesSpan(frame.ctry);
        }
        frame.prev = tl_updest_frame;
        tl_updest_frame = &frame;
    }
    ~UpdEstatesFrameGuard() {
        tl_updest_frame = frame.prev;
        if (frame.scope_init && ScopeNeedsDtor(frame.sc)) {
            g_fn_cscope_dtor(frame.sc);
        }
    }
};

struct HoistedScopeLease {
    UpdEstatesFrame* owner = nullptr;
    uint8_t*         ptr   = nullptr;
    bool             local_init = false;
    alignas(16) uint8_t local_sc[0xD0];

    __forceinline uint8_t* Acquire(uint64_t tag) {
        if (ptr) return ptr;
        if (tl_updest_frame && tl_updest_frame->country_tag == tag && !tl_updest_frame->scope_in_use) {
            owner = tl_updest_frame;
            owner->scope_in_use = true;
            if (!owner->scope_init) {
                InitCountryEventScope(owner->sc, tag);
                owner->scope_init = true;
            }
            ptr = owner->sc;
            return ptr;
        }
        InitCountryEventScope(local_sc, tag);
        local_init = true;
        ptr = local_sc;
        return ptr;
    }

    __forceinline void ResetIfDirty(uint64_t tag) {
        if (ptr && ScopeNeedsDtor(ptr)) {
            g_fn_cscope_dtor(ptr);
            InitCountryEventScope(ptr, tag);
        }
    }

    ~HoistedScopeLease() {
        if (owner) {
            if (ScopeNeedsDtor(owner->sc)) {
                g_fn_cscope_dtor(owner->sc);
                owner->scope_init = false;
            }
            owner->scope_in_use = false;
        } else if (local_init && ScopeNeedsDtor(local_sc)) {
            g_fn_cscope_dtor(local_sc);
        }
    }
};

__forceinline bool EvalNativeTriggerChildren(void* const* arr, int32_t cnt, void* sc) {
    for (int32_t i = 0; i < cnt; ++i) {
        void* ch = arr[i];
        if (!ch) continue;
        auto* vt = *reinterpret_cast<void* const* const*>(ch);
        if (!reinterpret_cast<FnTrigEval>(vt[0x30 / 8])(ch, sc, 0, 0)) return false;
    }
    return true;
}

__forceinline bool CheckHasNoEstatesCached(uint64_t tag, bool& out_ok) {
    out_ok = false;
    const uint8_t* country = nullptr;
    UpdEstatesFrame* fr = (tl_updest_frame && tl_updest_frame->ctry && tl_updest_frame->country_tag == tag)
                              ? tl_updest_frame : nullptr;
    if (fr) {
        country = fr->ctry;
    } else {
        uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
        if (!cm) return false;
        int32_t ccnt = *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C);
        int16_t cid = static_cast<int16_t>(tag >> 32);
        if (cid < 0 || cid >= ccnt) return false;
        const auto* carr = *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array);
        if (!carr || !carr[cid]) return false;
        country = reinterpret_cast<const uint8_t*>(carr[cid]);
    }

    const uintptr_t cur_est_sz = ReadCountryEstatesSpan(country);
    if (fr && cur_est_sz != fr->estates_sz_snap) {
        fr->has_no_estates  = -1;
        fr->kswi_init       = false;
        fr->estates_sz_snap = cur_est_sz;
    }

    uint8_t* gov_ref = *reinterpret_cast<uint8_t* const*>(country + 0x1420);
    const uint64_t dq_sz = gov_ref ? *reinterpret_cast<const uint64_t*>(gov_ref + 0x70) : 0ULL;
    if (fr && fr->has_no_estates >= 0 && fr->gov_ref_snap == gov_ref && fr->gov_dq_sz_snap == dq_sz) {
        out_ok = true;
        return fr->has_no_estates != 0;
    }

    uint8_t* gov_ptr = gov_ref ? *reinterpret_cast<uint8_t* const*>(gov_ref + 0x10)
                               : reinterpret_cast<uint8_t*>(g_fn_get_def_gov());
    void* no_est_arg = gov_ref ? static_cast<void*>(gov_ref + 0x38)
                               : (gov_ptr ? static_cast<void*>(gov_ptr + 0x78)
                                          : static_cast<void*>(reinterpret_cast<uint8_t*>(g_fn_get_fb_gov()) + 0x58));
    const bool no_est = g_fn_gov_no_estates(no_est_arg, 0);
    if (fr) {
        fr->gov_ref_snap    = gov_ref;
        fr->gov_dq_sz_snap  = dq_sz;
        fr->estates_sz_snap = cur_est_sz;
        fr->has_no_estates  = no_est ? 1 : 0;
    }
    out_ok = true;
    return no_est;
}

void __fastcall DetourCtryUpdEstates(void* ctry_void, uint8_t a2, uint8_t a3) {
    UpdEstatesFrameGuard guard(ctry_void);
    if (g_cfg.log_bench) {
        thread_local uint32_t tl_ue_n = 0;
        const bool sample = ((++tl_ue_n & 15u) == 0u);
        if (sample) {
            LARGE_INTEGER q0{}, q1{};
            QueryPerformanceCounter(&q0);
            g_orig_ctry_upd_estates(ctry_void, a2, a3);
            QueryPerformanceCounter(&q1);
            eu4_simcache::RecordUpdEstatesQpc(q1.QuadPart - q0.QuadPart, true);
            return;
        }
        eu4_simcache::RecordUpdEstatesQpc(0, false);
    }
    g_orig_ctry_upd_estates(ctry_void, a2, a3);
}

bool EvalEstateIsValidFast(void* estate_void, uint64_t tag, bool& out_used_fast, bool& out_kswi_rejected) {
    out_used_fast = true;
    out_kswi_rejected = false;
    auto* est = reinterpret_cast<uint8_t*>(estate_void);

    // Step 1: Exact HasNoEstates check (0x7ACC80 Steam / 0x7ABFF0 GOG), cached once per UpdateEstates.
    bool ok_ne = false;
    if (CheckHasNoEstatesCached(tag, ok_ne)) {
        HOT_INC(g_estate_isvalid_fast);
        return false;
    }
    if (!ok_ne) {
        out_used_fast = false;
        return g_orig_estate_is_valid(estate_void, tag);
    }

    const int32_t cnt = *reinterpret_cast<const int32_t*>(est + 0x3CC);
    if (cnt <= 0) {
        HOT_INC(g_estate_isvalid_fast);
        HOT_INC(g_estate_isvalid_const);
        return true;
    }

    // Step 2: Estate 20D K-SWI Prefilter (~5ns reject, active in BOTH MT30 & UNIVERSAL_NATIVE!)
    if (CheckEstateKswiReject(estate_void, tag)) {
        out_kswi_rejected = true;
        HOT_INC(g_estate_isvalid_fast);
        HOT_INC(g_estate_kswi_rejects);
        return false;
    }

    if (!g_cfg.bytecode_triggers) {
        void* const* arr = *reinterpret_cast<void* const* const*>(est + 0x3C0);
        if (!arr) {
            out_used_fast = false;
            return g_orig_estate_is_valid(estate_void, tag);
        }
        HoistedScopeLease lease;
        uint8_t* sc = lease.Acquire(tag);
        const bool res = EvalNativeTriggerChildren(arr, cnt, sc);
        HOT_INC(g_estate_isvalid_fast);
        return res;
    }

    uintptr_t k = reinterpret_cast<uintptr_t>(estate_void);
    uint32_t idx = static_cast<uint32_t>((k * 0x9e3779b97f4a7c15ULL) >> (64 - 6)) & kEstateCacheMask;
    EstateCacheSlot& es = g_estate_valid_cache[idx];
    CompiledTrigger* ct = nullptr;
    uint8_t cres = 0;

    if (es.key.load(std::memory_order_acquire) == k) {
        cres = es.const_res;
        ct   = es.ct;
    } else {
        ct = GetOrCompileTrigger(est + 0x3B8, true, true);
        if (ct) cres = ct->const_result;
        uintptr_t expected = 0;
        if (es.key.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
            es.ct = ct;
            es.const_res = cres;
            es.key.store(k, std::memory_order_release);
        }
    }

    if (cres == 1) {
        HOT_INC(g_estate_isvalid_fast);
        HOT_INC(g_estate_isvalid_const);
        return false;
    }
    if (cres == 2) {
        HOT_INC(g_estate_isvalid_fast);
        HOT_INC(g_estate_isvalid_const);
        return true;
    }
    if (!ct) {
        out_used_fast = false;
        return g_orig_estate_is_valid(estate_void, tag);
    }

    HoistedScopeLease lease;
    uint8_t* sc = lease.Acquire(tag);
    bool res = EvalCompiledTrigger(ct, sc);
    HOT_INC(g_estate_isvalid_fast);
    return res;
}

bool __fastcall DetourEstateIsValid(void* estate_void, uint64_t tag) {
    if (t_force_native_trig || !g_cfg.fast_event_triggers ||
        g_cfg.verify_mode || !estate_void || t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        return g_orig_estate_is_valid(estate_void, tag);
    }
    if (g_cfg.verify_rk && t_in_trig_verify == 0) {
        ++t_in_trig_verify;
        bool used_fast = false;
        bool kswi_rej = false;
        bool fast_r = EvalEstateIsValidFast(estate_void, tag, used_fast, kswi_rej);
        --t_in_trig_verify;
        if (!kswi_rej && !used_fast) return fast_r;
        return VerifyTrigOrReturn(kswi_rej ? "EstateKSWI" : "EstateIsValid",
                                  estate_void, kswi_rej ? false : fast_r, [&] {
            return g_orig_estate_is_valid(estate_void, tag);
        });
    }
    bool unused_fast = false;
    bool unused_kswi = false;
    return EvalEstateIsValidFast(estate_void, tag, unused_fast, unused_kswi);
}

// CEstateInstance::UpdatePrivileges (0x71E000) Zero-Alloc In-Place Walk + JIT
// Eliminates ~10.7M daily operator new(0x30) + std::map deep-copies + delete(0x30)
// + 0x3A0 stack CEventScope constructions + raw virtual is_valid trigger dispatch!
struct PrivTrigCacheSlot {
    std::atomic<uintptr_t> key{0};
    CompiledTrigger* ct = nullptr;
    uint8_t const_res = 0; // 0=dyn, 1=false, 2=true
};
constexpr uint32_t kPrivTrigCacheSz = 1024;
PrivTrigCacheSlot g_priv_trig_cache[kPrivTrigCacheSz]{};

__forceinline void GetOrCachePrivIsValid(uint8_t* priv, CompiledTrigger*& out_ct, uint8_t& out_cres) {
    const uintptr_t k = reinterpret_cast<uintptr_t>(priv);
    const uint32_t base_idx = static_cast<uint32_t>((k >> 5) * 0x9E3779B1u) & (kPrivTrigCacheSz - 1u);
    for (uint32_t probe = 0; probe < 8u; ++probe) {
        PrivTrigCacheSlot& sl = g_priv_trig_cache[(base_idx + probe) & (kPrivTrigCacheSz - 1u)];
        uintptr_t cur = sl.key.load(std::memory_order_acquire);
        if (cur == k) {
            out_ct = sl.ct;
            out_cres = sl.const_res;
            return;
        }
        if (cur == 0u) {
            uintptr_t exp = 0u;
            if (sl.key.compare_exchange_strong(exp, 1u, std::memory_order_acq_rel)) {
                const int32_t cnt = *reinterpret_cast<const int32_t*>(priv + 0x59C);
                if (cnt <= 0) {
                    out_ct = nullptr;
                    out_cres = 2u;
                } else {
                    out_ct = GetOrCompileTrigger(priv + 0x588, true, true);
                    out_cres = out_ct ? out_ct->const_result : 0u;
                }
                sl.ct = out_ct;
                sl.const_res = out_cres;
                sl.key.store(k, std::memory_order_release);
                return;
            }
            cur = sl.key.load(std::memory_order_acquire);
        }
        if (cur == 1u) {
            while (sl.key.load(std::memory_order_acquire) == 1u) { _mm_pause(); }
            if (sl.key.load(std::memory_order_acquire) == k) {
                out_ct = sl.ct;
                out_cres = sl.const_res;
                return;
            }
        }
    }
    const int32_t cnt = *reinterpret_cast<const int32_t*>(priv + 0x59C);
    if (cnt <= 0) { out_ct = nullptr; out_cres = 2u; }
    else { out_ct = GetOrCompileTrigger(priv + 0x588, true, true); out_cres = out_ct ? out_ct->const_result : 0u; }
}

__declspec(noinline) void DetourEstateUpdatePrivSlow(void* est_void, uint64_t tag, uint8_t flag_r8) {
    auto* est = reinterpret_cast<const uint8_t*>(est_void);
    if (t_force_native_trig || !g_cfg.fast_event_triggers ||
        g_cfg.verify_mode || t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        HOT_INC(g_estpriv_fbk);
        InvalidateUpdEstatesFrame(tag);
        g_orig_estate_update_priv(est_void, tag, flag_r8);
        return;
    }

    uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) {
        HOT_INC(g_estpriv_fbk);
        InvalidateUpdEstatesFrame(tag);
        g_orig_estate_update_priv(est_void, tag, flag_r8);
        return;
    }
    const int32_t cur_date = *reinterpret_cast<const int32_t*>(gs + eu4::OFF_GameState_Date);
    const uint8_t* head = *reinterpret_cast<const uint8_t* const*>(est + 0x90);
    if (!head) {
        HOT_INC(g_estpriv_fbk);
        InvalidateUpdEstatesFrame(tag);
        g_orig_estate_update_priv(est_void, tag, flag_r8);
        return;
    }

    const bool use_bc = g_cfg.bytecode_triggers;
    const int16_t cid = static_cast<int16_t>(tag >> 32);
    FlatTable* rd_tbl = (use_bc && g_country_tables && cid >= 0 && cid < kMaxCountries) ? &g_country_tables[cid] : nullptr;
    if (rd_tbl) {
        uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
        int32_t ccnt = cm ? *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C) : 0;
        const auto* carr = cm ? *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array) : nullptr;
        if (carr && cid < ccnt && carr[cid]) {
            EnsureImported(rd_tbl, reinterpret_cast<void*>(carr[cid] + eu4::OFF_Country_Variables));
        }
    }

    bool all_ok = true;
    const uint8_t* node = *reinterpret_cast<const uint8_t* const*>(head); // leftmost
    uint32_t guard = 0;

    {
        HoistedScopeLease lease;
        while (node && node[0x19] == 0) {
            if (++guard > 256u) { all_ok = false; break; }
            // Loop 1 (0x71E1B4): expiry_date == cur_date triggers on_invalid/expiry effect -> delegate to vanilla.
            if (*reinterpret_cast<const int32_t*>(node + 0x28) == cur_date) {
                all_ok = false;
                break;
            }
            auto* priv = *reinterpret_cast<uint8_t* const*>(node + 0x20);
            if (priv && (flag_r8 == 0 || priv[0x880] != 0)) {
                if (use_bc) {
                    CompiledTrigger* ct = nullptr;
                    uint8_t cres = 0;
                    GetOrCachePrivIsValid(priv, ct, cres);
                    if (cres == 1u) {
                        all_ok = false;
                        break;
                    }
                    if (cres == 0u) {
                        if (!ct) { all_ok = false; break; }
                        uint8_t* sc = lease.Acquire(tag);
                        IsolatedScopeGuard iso;
                        bool pass = false;
                        JitTrigFn tj = ct->jit_fn.load(std::memory_order_acquire);
                        if (tj) {
                            if (ct->has_native_trig && HasAnyDirtyBatch()) {
                                FlushDirtyEstatesInternal("est_priv_jit", 0);
                            }
                            HOT_INC(g_trig_jit_calls);
                            pass = tj(rd_tbl, sc, &g_jit_runtime);
                        } else {
                            pass = EvalCompiledTrigger(ct, sc);
                        }
                        lease.ResetIfDirty(tag);
                        if (!pass) { all_ok = false; break; }
                    }
                } else {
                    // UNIVERSAL_NATIVE zero-alloc in-place native virtual trigger check (0x71E2DF..0x71E31A)
                    const int32_t cnt = *reinterpret_cast<const int32_t*>(priv + 0x59C);
                    if (cnt > 0) {
                        void* const* arr = *reinterpret_cast<void* const* const*>(priv + 0x590);
                        if (!arr) { all_ok = false; break; }
                        uint8_t* sc = lease.Acquire(tag);
                        const bool pass = EvalNativeTriggerChildren(arr, cnt, sc);
                        lease.ResetIfDirty(tag);
                        if (!pass) { all_ok = false; break; }
                    }
                }
            }
            const uint8_t* right = *reinterpret_cast<const uint8_t* const*>(node + 0x10);
            if (right && right[0x19] == 0) {
                node = right;
                while (true) {
                    const uint8_t* left = *reinterpret_cast<const uint8_t* const*>(node);
                    if (!left || left[0x19] != 0) break;
                    node = left;
                }
            } else {
                const uint8_t* par = *reinterpret_cast<const uint8_t* const*>(node + 0x08);
                while (par && par[0x19] == 0 && node == *reinterpret_cast<const uint8_t* const*>(par + 0x10)) {
                    node = par;
                    par = *reinterpret_cast<const uint8_t* const*>(par + 0x08);
                }
                node = par;
            }
        }
    }

    if (all_ok) {
        HOT_INC(g_estpriv_fast);
        if (g_cfg.verify_rk) {
            const uint64_t before_cnt = *reinterpret_cast<const uint64_t*>(est + 0x98);
            InvalidateUpdEstatesFrame(tag);
            g_orig_estate_update_priv(est_void, tag, flag_r8);
            const uint64_t after_cnt = *reinterpret_cast<const uint64_t*>(est + 0x98);
            if (after_cnt != before_cnt) {
                RecordTrigVerify("EstateUpdPriv", est_void, true, false);
            }
            return;
        }
        return;
    }

    HOT_INC(g_estpriv_fbk);
    InvalidateUpdEstatesFrame(tag);
    g_orig_estate_update_priv(est_void, tag, flag_r8);
}

void __fastcall DetourEstateUpdatePriv(void* est_void, uint64_t tag, uint8_t flag_r8) {
    if (!est_void) {
        InvalidateUpdEstatesFrame(tag);
        g_orig_estate_update_priv(est_void, tag, flag_r8);
        return;
    }
    if (*reinterpret_cast<const uint64_t*>(reinterpret_cast<const uint8_t*>(est_void) + 0x98) == 0) {
        HOT_INC(g_estpriv_empty);
        return;
    }
    DetourEstateUpdatePrivSlow(est_void, tag, flag_r8);
}

// CCountry::UpdateTriggeredModifiers (0x2EC1D0) + CTriggeredModifier::Eval (0xD2F6B0) x64 JIT + Loop-2 dedup
struct TrigModCacheSlot {
    std::atomic<uintptr_t> key{0};
    CompiledTrigger* ct_pot = nullptr;
    CompiledTrigger* ct_trg = nullptr;
    uint8_t cres_pot = 0; // 0=dyn, 1=false, 2=true
    uint8_t cres_trg = 0;
};
constexpr uint32_t kTrigModCacheSz = 4096;
TrigModCacheSlot g_trigmod_cache[kTrigModCacheSz]{};

struct TrigModPassMemo {
    const void* tm = nullptr;
    uint64_t tag = 0;
    uint64_t pass_id = 0;
    bool res = false;
};
constexpr uint32_t kTrigModMemoSz = 1024;
thread_local TrigModPassMemo tl_tm_memo[kTrigModMemoSz]{};
thread_local uint64_t tl_tm_pass_id = 0;
thread_local int32_t  tl_tm_active = 0;
thread_local uint64_t tl_tm_mut_epoch = 0;

void __fastcall DetourUpdateTriggeredMods(void* ctry, uint8_t flag);

__forceinline void GetOrCacheTrigMod(void* tm_void, CompiledTrigger*& ct_pot, uint8_t& cres_pot,
                                     CompiledTrigger*& ct_trg, uint8_t& cres_trg) {
    const uintptr_t k = reinterpret_cast<uintptr_t>(tm_void);
    const uint32_t base_idx = static_cast<uint32_t>((k >> 5) * 0x9E3779B1u) & (kTrigModCacheSz - 1u);
    for (uint32_t probe = 0; probe < 8u; ++probe) {
        TrigModCacheSlot& sl = g_trigmod_cache[(base_idx + probe) & (kTrigModCacheSz - 1u)];
        uintptr_t cur = sl.key.load(std::memory_order_acquire);
        if (cur == k) {
            ct_pot = sl.ct_pot; cres_pot = sl.cres_pot;
            ct_trg = sl.ct_trg; cres_trg = sl.cres_trg;
            return;
        }
        if (cur == 0u) {
            uintptr_t exp = 0u;
            if (sl.key.compare_exchange_strong(exp, 1u, std::memory_order_acq_rel)) {
                auto* tb = reinterpret_cast<uint8_t*>(tm_void);
                const int32_t c1 = *reinterpret_cast<const int32_t*>(tb + 0x18C);
                if (c1 <= 0) { cres_pot = 2u; ct_pot = nullptr; }
                else { ct_pot = GetOrCompileTrigger(tb + 0x178, true, true); cres_pot = ct_pot ? ct_pot->const_result : 0u; }
                const int32_t c2 = *reinterpret_cast<const int32_t*>(tb + 0x204);
                if (c2 <= 0) { cres_trg = 2u; ct_trg = nullptr; }
                else { ct_trg = GetOrCompileTrigger(tb + 0x1F0, true, true); cres_trg = ct_trg ? ct_trg->const_result : 0u; }
                sl.ct_pot = ct_pot; sl.cres_pot = cres_pot;
                sl.ct_trg = ct_trg; sl.cres_trg = cres_trg;
                sl.key.store(k, std::memory_order_release);
                return;
            }
            cur = sl.key.load(std::memory_order_acquire);
        }
        if (cur == 1u) {
            while (sl.key.load(std::memory_order_acquire) == 1u) { _mm_pause(); }
            if (sl.key.load(std::memory_order_acquire) == k) {
                ct_pot = sl.ct_pot; cres_pot = sl.cres_pot;
                ct_trg = sl.ct_trg; cres_trg = sl.cres_trg;
                return;
            }
        }
    }
    auto* tb = reinterpret_cast<uint8_t*>(tm_void);
    const int32_t c1 = *reinterpret_cast<const int32_t*>(tb + 0x18C);
    if (c1 <= 0) { cres_pot = 2u; ct_pot = nullptr; }
    else { ct_pot = GetOrCompileTrigger(tb + 0x178, true, true); cres_pot = ct_pot ? ct_pot->const_result : 0u; }
    const int32_t c2 = *reinterpret_cast<const int32_t*>(tb + 0x204);
    if (c2 <= 0) { cres_trg = 2u; ct_trg = nullptr; }
    else { ct_trg = GetOrCompileTrigger(tb + 0x1F0, true, true); cres_trg = ct_trg ? ct_trg->const_result : 0u; }
}

bool EvalCTrigModFast(void* tm_void, uint64_t tag, bool& out_used_fast) {
    out_used_fast = true;
    CompiledTrigger* ct_pot = nullptr;
    CompiledTrigger* ct_trg = nullptr;
    uint8_t cres_pot = 0, cres_trg = 0;
    GetOrCacheTrigMod(tm_void, ct_pot, cres_pot, ct_trg, cres_trg);

    if (cres_pot == 1u || cres_trg == 1u) { HOT_INC(g_trigmod_fast); return false; }
    if (cres_pot == 2u && cres_trg == 2u) { HOT_INC(g_trigmod_fast); return true; }
    if ((cres_pot == 0u && !ct_pot) || (cres_trg == 0u && !ct_trg)) {
        out_used_fast = false;
        HOT_INC(g_trigmod_fbk);
        return g_orig_trigmod_eval(tm_void, tag);
    }

    const int16_t cid = static_cast<int16_t>(tag >> 32);
    FlatTable* rd_tbl = (g_country_tables && cid >= 0 && cid < kMaxCountries) ? &g_country_tables[cid] : nullptr;
    if (rd_tbl) {
        uintptr_t cm = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_CountryMgr);
        int32_t ccnt = cm ? *reinterpret_cast<const int32_t*>(cm + eu4::OFF_CountryMgr_Array + 0x0C) : 0;
        const auto* carr = cm ? *reinterpret_cast<const uintptr_t* const*>(cm + eu4::OFF_CountryMgr_Array) : nullptr;
        if (carr && cid < ccnt && carr[cid]) {
            EnsureImported(rd_tbl, reinterpret_cast<void*>(carr[cid] + eu4::OFF_Country_Variables));
        }
    }

    alignas(16) uint8_t sc[0xD0];
    InitCountryEventScope(sc, tag);
    IsolatedScopeGuard iso;
    bool res = true;
    if (cres_pot == 0u) {
        JitTrigFn tj = ct_pot->jit_fn.load(std::memory_order_acquire);
        if (tj) {
            if (ct_pot->has_native_trig && HasAnyDirtyBatch()) {
                FlushDirtyEstatesInternal("trigmod_pot_jit", 0);
            }
            HOT_INC(g_trig_jit_calls);
            res = tj(rd_tbl, sc, &g_jit_runtime);
        } else {
            res = EvalCompiledTrigger(ct_pot, sc);
        }
    }
    if (res && cres_trg == 0u) {
        JitTrigFn tj = ct_trg->jit_fn.load(std::memory_order_acquire);
        if (tj) {
            if (ct_trg->has_native_trig && HasAnyDirtyBatch()) {
                FlushDirtyEstatesInternal("trigmod_trg_jit", 0);
            }
            HOT_INC(g_trig_jit_calls);
            res = tj(rd_tbl, sc, &g_jit_runtime);
        } else {
            res = EvalCompiledTrigger(ct_trg, sc);
        }
    }
    if (ScopeNeedsDtor(sc)) g_fn_cscope_dtor(sc);
    HOT_INC(g_trigmod_fast);
    return res;
}

bool __fastcall DetourCTrigModEval(void* tm_void, uint64_t tag) {
    if (!tm_void) return false;
    if (tl_tm_active > 0 && !g_cfg.verify_mode) {
        const uint32_t midx = static_cast<uint32_t>((reinterpret_cast<uintptr_t>(tm_void) >> 5) * 0x9E3779B1u) & (kTrigModMemoSz - 1u);
        TrigModPassMemo& mm = tl_tm_memo[midx];
        if (mm.tm == tm_void && mm.tag == tag && mm.pass_id == tl_tm_pass_id) {
            if (g_cfg.verify_rk) {
                bool orig_r = g_orig_trigmod_eval(tm_void, tag);
                RecordTrigVerify("CTrigModMemo", tm_void, mm.res, orig_r);
                return orig_r;
            }
            HOT_INC(g_trigmod_memo);
            return mm.res;
        }
    }
    if (t_force_native_trig || !g_cfg.fast_event_triggers || !g_cfg.bytecode_triggers ||
        g_cfg.verify_mode || t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        HOT_INC(g_trigmod_fbk);
        bool orig_r = g_orig_trigmod_eval(tm_void, tag);
        if (tl_tm_active > 0) {
            const uint32_t midx = static_cast<uint32_t>((reinterpret_cast<uintptr_t>(tm_void) >> 5) * 0x9E3779B1u) & (kTrigModMemoSz - 1u);
            tl_tm_memo[midx] = {tm_void, tag, tl_tm_pass_id, orig_r};
        }
        return orig_r;
    }
    if (g_cfg.verify_rk) {
        bool used_fast = false;
        bool fast_r = EvalCTrigModFast(tm_void, tag, used_fast);
        bool orig_r = g_orig_trigmod_eval(tm_void, tag);
        if (used_fast) RecordTrigVerify("CTrigModEval", tm_void, fast_r, orig_r);
        if (tl_tm_active > 0) {
            const uint32_t midx = static_cast<uint32_t>((reinterpret_cast<uintptr_t>(tm_void) >> 5) * 0x9E3779B1u) & (kTrigModMemoSz - 1u);
            tl_tm_memo[midx] = {tm_void, tag, tl_tm_pass_id, orig_r};
        }
        return orig_r;
    }
    bool unused_fast = false;
    bool res = EvalCTrigModFast(tm_void, tag, unused_fast);
    if (tl_tm_active > 0) {
        const uint32_t midx = static_cast<uint32_t>((reinterpret_cast<uintptr_t>(tm_void) >> 5) * 0x9E3779B1u) & (kTrigModMemoSz - 1u);
        tl_tm_memo[midx] = {tm_void, tag, tl_tm_pass_id, res};
    }
    return res;
}

__forceinline void InitCountryEventScope(uint8_t* sc, uint64_t tag) {
    memset(sc, 0, 0xD0);
    *reinterpret_cast<uintptr_t*>(sc + 0x00) = g_eu4_base + eu4::RVA_Vtbl_CEventScope;
    *reinterpret_cast<int32_t*>(sc + 0x08)   = 0x165;
    *reinterpret_cast<void**>(sc + 0x10)     = sc;
    *reinterpret_cast<void**>(sc + 0x18)     = sc;
    *reinterpret_cast<void**>(sc + 0x20)     = sc;
    *reinterpret_cast<int32_t*>(sc + 0x28)   = 0;
    *reinterpret_cast<uint64_t*>(sc + 0x2C)  = tag;
    *reinterpret_cast<int32_t*>(sc + 0x34)   = 1;
    *reinterpret_cast<uint16_t*>(sc + 0x44)  = 0x2D2D;
    *reinterpret_cast<uint32_t*>(sc + 0x46)  = 0x2D;
    *reinterpret_cast<uint16_t*>(sc + 0x4A)  = 0;
}

__forceinline void InitProvEventScope(uint8_t* sc, int32_t pid) {
    memset(sc, 0, 0xD0);
    *reinterpret_cast<uintptr_t*>(sc + 0x00) = g_eu4_base + eu4::RVA_Vtbl_CEventScope;
    *reinterpret_cast<int32_t*>(sc + 0x08)   = 0x165;
    *reinterpret_cast<void**>(sc + 0x10)     = sc;
    *reinterpret_cast<void**>(sc + 0x18)     = sc;
    *reinterpret_cast<void**>(sc + 0x20)     = sc;
    *reinterpret_cast<int32_t*>(sc + 0x28)   = pid;
    *reinterpret_cast<uint16_t*>(sc + 0x2C)  = 0x2D2D;
    *reinterpret_cast<uint32_t*>(sc + 0x2E)  = 0x2D;
    *reinterpret_cast<uint16_t*>(sc + 0x32)  = 0;
    *reinterpret_cast<int32_t*>(sc + 0x34)   = 1;
    *reinterpret_cast<uint16_t*>(sc + 0x44)  = 0x2D2D;
    *reinterpret_cast<uint32_t*>(sc + 0x46)  = 0x2D;
    *reinterpret_cast<uint16_t*>(sc + 0x4A)  = 0;
}

// CGovernmentReform::IsPotential (0x7A5880) & IsValid (0x7A5AE0) x64 JIT
// Eliminates ~4M+ daily 0xD0-byte CEventScope constructions + raw virtual trigger
// scans inside CCountryGovernment::ValidateReforms (0x7B2940 -> UpdateEstates)!
struct GovRefCacheSlot {
    std::atomic<uintptr_t> key{0};
    CompiledTrigger* ct_pot = nullptr;
    CompiledTrigger* ct_val = nullptr;
    uint8_t cres_pot = 0; // 0=dyn, 1=false, 2=true
    uint8_t cres_val = 0;
};
constexpr uint32_t kGovRefCacheSz = 512;
GovRefCacheSlot g_govref_cache[kGovRefCacheSz]{};

__forceinline void GetOrCacheGovReform(void* ref_void, CompiledTrigger*& ct_pot, uint8_t& cres_pot,
                                       CompiledTrigger*& ct_val, uint8_t& cres_val) {
    const uintptr_t k = reinterpret_cast<uintptr_t>(ref_void);
    const uint32_t idx = static_cast<uint32_t>((k >> 5) * 0x9E3779B1u) & (kGovRefCacheSz - 1u);
    GovRefCacheSlot& gs = g_govref_cache[idx];
    if (gs.key.load(std::memory_order_acquire) == k) {
        ct_pot = gs.ct_pot; cres_pot = gs.cres_pot;
        ct_val = gs.ct_val; cres_val = gs.cres_val;
        return;
    }
    auto* rb = reinterpret_cast<uint8_t*>(ref_void);
    const int32_t cnt1 = *reinterpret_cast<const int32_t*>(rb + 0x1C4);
    if (cnt1 <= 0) {
        cres_pot = 2; ct_pot = nullptr;
    } else {
        ct_pot = GetOrCompileTrigger(rb + 0x1B0, true, true);
        cres_pot = ct_pot ? ct_pot->const_result : 0;
    }
    const int32_t cnt2 = *reinterpret_cast<const int32_t*>(rb + 0x23C);
    if (cnt2 <= 0) {
        cres_val = 2; ct_val = nullptr;
    } else {
        ct_val = GetOrCompileTrigger(rb + 0x228, true, true);
        cres_val = ct_val ? ct_val->const_result : 0;
    }
    uintptr_t exp = 0;
    if (gs.key.compare_exchange_strong(exp, 1, std::memory_order_acq_rel)) {
        gs.ct_pot = ct_pot; gs.cres_pot = cres_pot;
        gs.ct_val = ct_val; gs.cres_val = cres_val;
        gs.key.store(k, std::memory_order_release);
    }
}

bool EvalGovReformFast(void* ref_void, uint64_t tag, bool check_both, bool& out_used_fast) {
    out_used_fast = true;
    CompiledTrigger* ct_pot = nullptr; CompiledTrigger* ct_val = nullptr;
    uint8_t cres_pot = 0, cres_val = 0;
    GetOrCacheGovReform(ref_void, ct_pot, cres_pot, ct_val, cres_val);

    if (cres_pot == 1 || (check_both && cres_val == 1)) {
        HOT_INC(g_govref_fast);
        HOT_INC(g_govref_const);
        return false;
    }
    if (cres_pot == 2 && (!check_both || cres_val == 2)) {
        HOT_INC(g_govref_fast);
        HOT_INC(g_govref_const);
        return true;
    }
    if ((cres_pot == 0 && !ct_pot) || (check_both && cres_val == 0 && !ct_val)) {
        out_used_fast = false;
        return check_both ? g_orig_govref_is_valid(ref_void, tag) : g_orig_govref_is_pot(ref_void, tag);
    }

    alignas(16) uint8_t sc[0xD0];
    InitCountryEventScope(sc, tag);
    bool res = true;
    if (cres_pot != 2) res = EvalCompiledTrigger(ct_pot, sc);
    if (res && check_both && cres_val != 2) res = EvalCompiledTrigger(ct_val, sc);
    if (ScopeNeedsDtor(sc)) g_fn_cscope_dtor(sc);
    HOT_INC(g_govref_fast);
    return res;
}

template <bool CheckBoth>
bool __fastcall DetourGovReformCheck(void* ref_void, uint64_t tag) {
    auto orig_fn = CheckBoth ? g_orig_govref_is_valid : g_orig_govref_is_pot;
    if (t_force_native_trig || !g_cfg.fast_event_triggers || !g_cfg.bytecode_triggers ||
        g_cfg.verify_mode || !ref_void || t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        return orig_fn(ref_void, tag);
    }
    if (g_cfg.verify_rk && t_in_trig_verify == 0) {
        ++t_in_trig_verify;
        bool used = false;
        bool fast_r = EvalGovReformFast(ref_void, tag, CheckBoth, used);
        --t_in_trig_verify;
        if (!used) return fast_r;
        return VerifyTrigOrReturn(CheckBoth ? "GovRefIsValid" : "GovRefIsPot", ref_void, fast_r, [&] {
            return orig_fn(ref_void, tag);
        });
    }
    bool unused = false;
    return EvalGovReformFast(ref_void, tag, CheckBoth, unused);
}

// CCountryGovernment::ValidateReforms (0x7B2940, called 564K+ times daily in UpdateEstates!)
// Native EU4 calls IsPotential (0x7A5880) AND IsValid (0x7A5AE0) per reform — re-evaluating potential
// twice AND constructing two 0xD0-byte CEventScopes per reform! Hoists ONE lazy CEventScope per pass.
void __fastcall DetourValidateReforms(void* gov_void, uint64_t country_tag, uint8_t a3, uint8_t a4) {
    if (!gov_void) return;
    if (t_force_native_trig || !g_cfg.fast_event_triggers ||
        g_cfg.verify_mode || t_bypass_flat_vars > 0 || FastGetLocalVarDepth() > 0) {
        InvalidateUpdEstatesFrame(country_tag);
        g_orig_validate_reforms(gov_void, country_tag, a3, a4);
        return;
    }
    const uintptr_t gs = *reinterpret_cast<const uintptr_t*>(g_eu4_base + eu4::RVA_g_GameState);
    if (!gs) return;
    const auto* gsb = reinterpret_cast<const uint8_t*>(gs);
    if (gsb[0x7484] == 0 || gsb[0x7485] != 0) return;

    const auto* gov = reinterpret_cast<const uint8_t*>(gov_void);
    const uint64_t dq_off = *reinterpret_cast<const uint64_t*>(gov + 0x30);
    const uint64_t dq_sz  = *reinterpret_cast<const uint64_t*>(gov + 0x38);
    if (dq_sz == 0) return;
    const uintptr_t* const* dq_map = *reinterpret_cast<const uintptr_t* const* const*>(gov + 0x20);
    const uint64_t dq_msz = *reinterpret_cast<const uint64_t*>(gov + 0x28);
    if (!dq_map || dq_msz == 0) {
        InvalidateUpdEstatesFrame(country_tag);
        g_orig_validate_reforms(gov_void, country_tag, a3, a4);
        HOT_INC(g_valref_fbk);
        return;
    }
    const uint64_t mmask = dq_msz - 1ULL;
    const bool use_bc = g_cfg.bytecode_triggers;
    bool all_ok = true;

    {
        HoistedScopeLease lease;
        for (uint64_t k = 0; k < dq_sz; ++k) {
            const uint64_t pos = dq_off + k;
            const uintptr_t* blk = dq_map[(pos >> 1) & mmask];
            if (!blk) { all_ok = false; break; }
            void* ref_void = reinterpret_cast<void*>(blk[pos & 1ULL]);
            if (!ref_void) { all_ok = false; break; }
            const auto* rb = reinterpret_cast<const uint8_t*>(ref_void);
            if (rb[0x58] != 0) continue;

            if (use_bc) {
                CompiledTrigger* ct_pot = nullptr; CompiledTrigger* ct_val = nullptr;
                uint8_t cres_pot = 0, cres_val = 0;
                GetOrCacheGovReform(ref_void, ct_pot, cres_pot, ct_val, cres_val);

                if (cres_pot == 1 || cres_val == 1) { all_ok = false; break; }
                if (cres_pot == 2 && cres_val == 2) continue;
                if ((cres_pot == 0 && !ct_pot) || (cres_val == 0 && !ct_val)) { all_ok = false; break; }

                uint8_t* sc = lease.Acquire(country_tag);
                if (cres_pot != 2 && !EvalCompiledTrigger(ct_pot, sc)) { all_ok = false; break; }
                lease.ResetIfDirty(country_tag);
                if (cres_val != 2 && !EvalCompiledTrigger(ct_val, sc)) { all_ok = false; break; }
                lease.ResetIfDirty(country_tag);
            } else {
                const int32_t cnt1 = *reinterpret_cast<const int32_t*>(rb + 0x1C4);
                const int32_t cnt2 = *reinterpret_cast<const int32_t*>(rb + 0x23C);
                if (cnt1 <= 0 && cnt2 <= 0) continue;
                uint8_t* sc = lease.Acquire(country_tag);
                if (cnt1 > 0) {
                    void* const* arr1 = *reinterpret_cast<void* const* const*>(rb + 0x1B8);
                    if (!arr1 || !EvalNativeTriggerChildren(arr1, cnt1, sc)) { all_ok = false; break; }
                    lease.ResetIfDirty(country_tag);
                }
                if (cnt2 > 0) {
                    void* const* arr2 = *reinterpret_cast<void* const* const*>(rb + 0x230);
                    if (!arr2 || !EvalNativeTriggerChildren(arr2, cnt2, sc)) { all_ok = false; break; }
                    lease.ResetIfDirty(country_tag);
                }
            }
        }
    }

    if (!all_ok) {
        InvalidateUpdEstatesFrame(country_tag);
        g_orig_validate_reforms(gov_void, country_tag, a3, a4);
        HOT_INC(g_valref_fbk);
        return;
    }
    HOT_INC(g_valref_fast);
    if (g_cfg.verify_rk) {
        const uint64_t before_sz = *reinterpret_cast<const uint64_t*>(gov + 0x38);
        g_orig_validate_reforms(gov_void, country_tag, a3, a4);
        const uint64_t after_sz = *reinterpret_cast<const uint64_t*>(gov + 0x38);
        if (after_sz != before_sz) {
            RecordTrigVerify("ValidateReforms", gov_void, true, false);
        }
    }
}

