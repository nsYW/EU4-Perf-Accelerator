#pragma once
#include <cstddef>
#include <cstdint>

namespace eu4 {

// ============================================================================
// Verified EU4 1.37.5.0 x64 RVAs & Memory Offsets (ImageBase = 0x140000000)
// ============================================================================

// Global pointers & TLS
constexpr uintptr_t RVA_g_GameState       = 0x233FE78; // CGameState*
constexpr uintptr_t RVA_g_CountryMgr      = 0x233D8D0; // CCountryManager*
constexpr uintptr_t RVA_g_LocalVarMap     = 0x1FD5F48; // tbb::combinable<unordered_map<CScope*, vector<CVariables*>>>
constexpr uintptr_t RVA_g_LocalVarDepth   = 0x1FD5FA8; // tbb::combinable<int>

// Helper functions called directly (not hooked)
constexpr uintptr_t RVA_EffGetSrcProvId   = 0x5EDAD0;  // int32_t(CEffect*, CScope*)
constexpr uintptr_t RVA_EffGetSrcCountry  = 0x5ED880;  // uint64_t*(CEffect*, uint64_t* out, CScope*)
constexpr uintptr_t RVA_TrigGetSrcProvId  = 0xB97B40;  // int32_t(CTrigger*, CScope*)
constexpr uintptr_t RVA_TrigGetSrcCountry = 0xB979B0;  // uint64_t*(CTrigger*, uint64_t* out, CScope*)
constexpr uintptr_t RVA_CScope_Ctor       = 0x6F7140;  // void(CScope* dst, void* zero, CScope* parent)
constexpr uintptr_t RVA_CScope_Dtor       = 0x947F0;   // void(CScope* obj)
constexpr uintptr_t RVA_ReadFixedPoint    = 0x170F620; // bool(void* token, int32_t* out)
constexpr uintptr_t RVA_ReadError         = 0x170A080; // void(void* reader)
constexpr uintptr_t RVA_ProvAddTempMod    = 0x9F9DE0;  // void(CProvince*, void* mod_def, int32_t dur, uint64_t zero, uint8_t hidden)
constexpr uintptr_t RVA_ProvRemTempMod    = 0x9F9CC0;  // void(CProvince*, void* mod_def)
constexpr uintptr_t RVA_ProvCalcRevolt    = 0xA255D0;  // void(CProvince*, uint64_t zero, uint8_t flag1)
constexpr uintptr_t RVA_ProvCalcMod       = 0x9F9500;  // void(CProvince*)
constexpr uintptr_t RVA_g_ProvGroupMgr    = 0x233FED8; // CProvinceGroupManager*
constexpr uintptr_t RVA_LookupProvGroup   = 0x885310;  // CProvinceGroup*(mgr, const MsvcString* name)
constexpr uintptr_t RVA_CheckDlcFlag      = 0xCFC70;   // bool(const uint8_t* global_dlc_byte)
constexpr uintptr_t RVA_ResolveTargetScope = 0x6F7060; // void(CEventScope* out, CEventScope* src, void* target_desc)
constexpr uintptr_t RVA_GetCountryGov     = 0x40A6D0;  // void*(CCountry*)
constexpr uintptr_t RVA_GovCheck7AC920    = 0x7AC920;  // bool(void* gov)
constexpr uintptr_t RVA_GetOverlord       = 0x3D79F0;  // void*(CCountry*)
constexpr uintptr_t RVA_GovAttr7B1A80     = 0x7B1A80;  // bool(void* gov_stack, void* attr_ptr)
constexpr uintptr_t RVA_GovRef7A6020      = 0x7A6020;  // bool(void* reform, int32_t id)
constexpr uintptr_t RVA_GovRef7A6650      = 0x7A6650;  // bool(void* reform, int32_t id)
constexpr uintptr_t RVA_HasDlcEval        = 0xCC6140;  // bool(CTrigger*, void*) — pure DLC check!

// Exact Vtable RVAs (verified via constructor LEAs & slot checks in eu4.exe)
constexpr uintptr_t RVA_Vtbl_SetVarEff       = 0x1C92BB0; // Execute @ +0x78 -> 0x663200
constexpr uintptr_t RVA_Vtbl_ChangeVarEff    = 0x1C92C48; // Execute @ +0x78 -> 0x6636D0
constexpr uintptr_t RVA_Vtbl_SubVarEff       = 0x1C92CE0; // Execute @ +0x78 -> 0x663C40
constexpr uintptr_t RVA_Vtbl_MulVarEff       = 0x1C92D78; // Execute @ +0x78 -> 0x6641B0
constexpr uintptr_t RVA_Vtbl_DivVarEff       = 0x1C91F88; // Execute @ +0x78 -> 0x664740
constexpr uintptr_t RVA_Vtbl_IfEff           = 0x1C8E970; // Execute @ +0x78 -> 0xDD6570
constexpr uintptr_t RVA_Vtbl_EveryProvEff    = 0x1C96340; // Execute @ +0x78 -> 0x6367A0
constexpr uintptr_t RVA_Vtbl_EveryOwnedEff   = 0x1C97228; // Execute @ +0x78 -> 0x63C2B0
constexpr uintptr_t RVA_Vtbl_ProvGroupEff    = 0x1CA3120; // Execute @ +0x78 -> 0x635040
constexpr uintptr_t RVA_Vtbl_ProvGroup2Eff   = 0x1CA31B8; // Execute @ +0x78 -> 0x632B60 (primary province_group/contgroup!)
constexpr uintptr_t RVA_Vtbl_WhileEff        = 0x1C9C268; // Execute @ +0x78 -> 0xDD5FE0
constexpr uintptr_t RVA_Vtbl_CustomTooltip   = 0x1C9C588; // Execute @ +0x78 -> 0x0955A0 (2-insn no-op!)
constexpr uintptr_t RVA_Vtbl_AddProvModEff   = 0x1C99EA0; // Execute @ +0x78 -> 0x60C230
constexpr uintptr_t RVA_Vtbl_RemProvModEff   = 0x1C94C48; // Execute @ +0x78 -> 0x60FEE0
constexpr uintptr_t RVA_Vtbl_AddCtryModEff   = 0x1C99270; // Execute @ +0x78 -> 0x60D3B0
constexpr uintptr_t RVA_Vtbl_RemCtryModEff   = 0x1C948A8; // Execute @ +0x78 -> 0x610280
constexpr uintptr_t RVA_Vtbl_CheckVarTrig    = 0x1D07FF8; // Eval    @ +0x30 -> 0xCA45A0
constexpr uintptr_t RVA_Vtbl_IsEqVarTrig     = 0x1D174F0; // Eval    @ +0x30 -> 0xCA4F40
constexpr uintptr_t RVA_Vtbl_VarArithTrig    = 0x1D07570; // Eval    @ +0x30 -> 0xB9AEA0
constexpr uintptr_t RVA_Vtbl_HasProvFlag     = 0x1CFC1D0; // Eval    @ +0x30 -> 0xC4DB60
constexpr uintptr_t RVA_Vtbl_HasCountryFlag  = 0x1CFBD00; // Eval    @ +0x30 -> 0xC49DC0
constexpr uintptr_t RVA_Vtbl_HasProvModTrig  = 0x1D17DB0; // Eval    @ +0x30 -> 0xC50340
constexpr uintptr_t RVA_Vtbl_HasCtryModTrig  = 0x1D17F40; // Eval    @ +0x30 -> 0xC4E960
constexpr uintptr_t RVA_Vtbl_AnyProvTrig     = 0x1CFDA80; // Eval    @ +0x30 -> 0xC1F860
constexpr uintptr_t RVA_Vtbl_OrTrig          = 0x1D04E60; // Eval    @ +0x30 -> 0xB985B0
constexpr uintptr_t RVA_Vtbl_NotTrig         = 0x1D04F60; // Eval    @ +0x30 -> 0xB98910
constexpr uintptr_t RVA_Vtbl_EstateEff1      = 0x1CA0D20; // Execute @ +0x78 -> 0x6C5A80 (calls RecalcEstate)
constexpr uintptr_t RVA_Vtbl_EstateEff2      = 0x1C9E678; // Execute @ +0x78 -> 0x6C6AD0 (calls RecalcEstate)
constexpr uintptr_t RVA_Vtbl_AndBoolWrap     = 0x1D07670; // Eval    @ +0x30 -> 0xB99B30 (CAndTrigger + [this+0xA0] bool)
constexpr uintptr_t RVA_Vtbl_ScopeSwitchTrig = 0x1D076F0; // Eval    @ +0x30 -> 0xB98DF0 (ScopeSwitch + CAndTrigger children)
constexpr uintptr_t RVA_Vtbl_HasDlcTrig      = 0x1D172B0; // Eval    @ +0x30 -> 0xCC6140 (static session-constant has_dlc!)
constexpr uintptr_t RVA_Vtbl_TrigGovReform   = 0x1D07830; // Eval    @ +0x30 -> 0xD135C0
constexpr uintptr_t RVA_Vtbl_TrigGovAttr     = 0x1D05760; // Eval    @ +0x30 -> 0xD10C70
constexpr uintptr_t RVA_Vtbl_TrigGovFlag     = 0x1CF3168; // Eval    @ +0x30 -> 0xCB1FA0
constexpr uintptr_t RVA_Vtbl_TrigOverlordB   = 0x1CF3AE8; // Eval    @ +0x30 -> 0xC983B0
constexpr uintptr_t RVA_Vtbl_TrigCtryInt     = 0x1D079F0; // Eval    @ +0x30 -> 0xD17F70
constexpr uintptr_t RVA_Vtbl_TrigProvPtr     = 0x1CF2668; // Eval    @ +0x30 -> 0xCD8E40
constexpr uintptr_t RVA_Fn_AndTrigEval       = 0xB98200;  // Shared across 8 CAndTrigger/CLimitTrigger vtables

// Struct offsets
constexpr uintptr_t OFF_GameState_Provinces  = 0x1CA8; // CProvince* contiguous array
constexpr uintptr_t OFF_GameState_AllProvs   = 0x1CD8; // CProvince** ptr array (for every_province)
constexpr uintptr_t OFF_GameState_AllProvCnt = 0x1CE4; // int32_t count of AllProvs
constexpr uintptr_t OFF_GameState_Date       = 0x1DD0; // CDate (int32_t raw)
constexpr uintptr_t OFF_Province_Stride      = 0x2E10;
constexpr uintptr_t OFF_Province_Flags1      = 0x1C8;  // uint16_t* beg (+0), uint16_t* end (+8)
constexpr uintptr_t OFF_Province_Flags2      = 0x208;  // uint16_t* beg (+0), uint16_t* end (+8)
constexpr uintptr_t OFF_Province_Variables   = 0x238;  // CVariables
constexpr uintptr_t OFF_CountryMgr_Array     = 0x118;  // CArray<CCountry*>: +0 data, +8 cap, +0x0C size
constexpr uintptr_t OFF_Country_Flags1       = 0x280;  // uint16_t* beg (+0), uint16_t* end (+8)
constexpr uintptr_t OFF_Country_Flags2       = 0x300;  // uint16_t* beg (+0), uint16_t* end (+8)
constexpr uintptr_t OFF_Country_Variables    = 0x330;  // CVariables
constexpr uintptr_t OFF_Country_OwnedProvs   = 0x1330; // CArray<int32_t> owned province IDs (+8 data, +0x14 count)

// MSVC x64 std::string ABI layout (matches EU4 1.37.5.0)
struct MsvcString {
    union {
        char buf[16];
        char* ptr;
    };
    size_t size;
    size_t cap;

    const char* c_str() const { return cap >= 16 ? ptr : buf; }
};

// Inline Hook Spec (used ONLY for non-virtual or direct-called functions; prefers 5-byte near jump!)
struct HookSpec {
    const char* name;
    uintptr_t rva;
    size_t len;           // full 14..18 byte prologue (verified in offline test & profiler)
    size_t near_len;      // exact clean instruction boundary >= 5 bytes for minimal 5-byte E9 hook!
    unsigned char prologue[24];
};

// Pure Atomic VTable Hook Spec (ZERO .text bytes modified — modifies only 8-byte pointer in .rdata!)
struct VTableHookSpec {
    const char* name;
    uintptr_t slot_rva;   // .rdata address of vtable slot
    uintptr_t fn_rva;     // expected target function RVA stored in that slot
};

// ============================================================================
// Pure Atomic VTable Hook Specs (ZERO .text bytes touched!)
// ============================================================================
constexpr VTableHookSpec kVHookSetVarEff       = {"SetVarEff",       0x1C92C28, 0x663200};
constexpr VTableHookSpec kVHookChangeVarEff    = {"ChangeVarEff",    0x1C92CC0, 0x6636D0};
constexpr VTableHookSpec kVHookSubVarEff       = {"SubVarEff",       0x1C92D58, 0x663C40};
constexpr VTableHookSpec kVHookMulVarEff       = {"MulVarEff",       0x1C92DF0, 0x6641B0};
constexpr VTableHookSpec kVHookDivVarEff       = {"DivVarEff",       0x1C92000, 0x664740};
constexpr VTableHookSpec kVHookRoundVarEff     = {"RoundVarEff",     0x1C92098, 0x664D30};
constexpr VTableHookSpec kVHookSqrtVarEff      = {"SqrtVarEff",      0x1C92130, 0x665340};
constexpr VTableHookSpec kVHookRandVarEff      = {"RandVarEff",      0x1C921C8, 0x665600};
constexpr VTableHookSpec kVHookModVarEff       = {"ModVarEff",       0x1C91DA0, 0x665B60};
constexpr VTableHookSpec kVHookCheckVarTrig    = {"CheckVarTrig",    0x1D08028, 0xCA45A0};
constexpr VTableHookSpec kVHookIsEqVarTrig     = {"IsEqVarTrig",     0x1D17520, 0xCA4F40};
constexpr VTableHookSpec kVHookVarArithTrig    = {"VarArithTrig",    0x1D075A0, 0xB9AEA0};
constexpr VTableHookSpec kVHookWriteMembers    = {"WriteMembers",    0x1D1EAF8, 0xD7C500};
constexpr VTableHookSpec kVHookReadMember      = {"ReadMember",      0x1D1EB08, 0xD7C7F0};
constexpr VTableHookSpec kVHookProvWriteMem    = {"ProvWriteMem",    0x1CD6650, 0x9D6E60};
constexpr VTableHookSpec kVHookCountryWriteMem = {"CountryWriteMem", 0x1C574B0, 0x2DC6B0};
constexpr VTableHookSpec kVHookOrTrig          = {"COrTrigger",      0x1D04E90, 0xB985B0};
constexpr VTableHookSpec kVHookNotTrig         = {"CNotTrigger",     0x1D04F90, 0xB98910};
constexpr VTableHookSpec kVHookIfEff           = {"CIfEffect",       0x1C8E9E8, 0xDD6570};
constexpr VTableHookSpec kVHookEveryProvEff    = {"CEveryProvEff",   0x1C963B8, 0x6367A0};
constexpr VTableHookSpec kVHookEveryOwnedEff   = {"CEveryOwnedEff",  0x1C972A0, 0x63C2B0};
constexpr VTableHookSpec kVHookProvGroupEff    = {"CProvGroupEff",   0x1CA3198, 0x635040};
constexpr VTableHookSpec kVHookProvGroup2Eff   = {"CProvGroup2Eff",  0x1CA3230, 0x632B60};
constexpr VTableHookSpec kVHookWhileEff        = {"CWhileEffect",    0x1C9C2E0, 0xDD5FE0};
constexpr VTableHookSpec kVHookAddProvModEff   = {"AddProvModEff",   0x1C99F18, 0x60C230};
constexpr VTableHookSpec kVHookRemProvModEff   = {"RemProvModEff",   0x1C94CC0, 0x60FEE0};
constexpr VTableHookSpec kVHookAddCtryModEff   = {"AddCtryModEff",   0x1C992E8, 0x60D3B0};
constexpr VTableHookSpec kVHookRemCtryModEff   = {"RemCtryModEff",   0x1C94920, 0x610280};
constexpr VTableHookSpec kVHookHasProvModTrig  = {"HasProvModTrig",  0x1D17DE0, 0xC50340};
constexpr VTableHookSpec kVHookHasCtryModTrig  = {"HasCtryModTrig",  0x1D17F70, 0xC4E960};
constexpr VTableHookSpec kVHookAnyProvTrig     = {"CAnyProvTrig",    0x1CFDAB0, 0xC1F860};
constexpr VTableHookSpec kVHookHasProvFlag     = {"HasProvFlag",     0x1CFC200, 0xC4DB60};
constexpr VTableHookSpec kVHookHasCountryFlag  = {"HasCountryFlag",  0x1CFBD30, 0xC49DC0};
constexpr VTableHookSpec kVHookFlagsReadMember = {"FlagsReadMember", 0x1C57540, 0x737390};
constexpr VTableHookSpec kVHookExportVarEff    = {"ExportVarEff",    0x1CA11D0, 0x6A6F00};
constexpr VTableHookSpec kVHookLocResolve      = {"LocResolveProp",  0x1C45BC8, 0x1FBAB0}; // [This.<var>.GetValue] UI reader!
constexpr VTableHookSpec kVHookAndBoolWrap     = {"AndBoolWrap",     0x1D076A0, 0xB99B30}; // v9.0: 9.26M calls/1.4yr!
constexpr VTableHookSpec kVHookScopeSwitchTrig = {"ScopeSwitchTrig", 0x1D07720, 0xB98DF0}; // v9.0: 0.85M calls/1.4yr!

// v9.0: CEvent::CanTrigger (23.43M calls / 4.5s in 1.4yr — 11 immutable DLC checks + CAndTrigger!)
constexpr HookSpec kHookEventCanTrigger = {
    "EventCanTrigger", 0x6EE2C0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18}
};

// v10.0 + v11.0: Algorithmic Native C++ Engine Fixes
// (RefreshKnowledge O(N*P)->O(P_own) + Outer Fast-Skip + UpdateTruce/A758C0/A6BCF0/35A470 Leaf Fast-Paths + AI CalcProvVal)
constexpr uintptr_t RVA_Fn_GetTopOverlord     = 0x3D7C00; // uint64_t*(CCountry*, uint64_t* out, uint8_t flag)
constexpr uintptr_t RVA_Fn_SameContOrDist     = 0x9FABE0; // bool(CProvince*, CProvince*, uint8_t flag)
constexpr uintptr_t RVA_Fn_GetTordesillas     = 0xA47DB0; // void*(void* relig_opt)
constexpr uintptr_t RVA_Fn_RkCheck2C6370      = 0x2C6370; // bool(CCountry*)
constexpr uintptr_t RVA_Fn_AiCalcProvValOne   = 0x187C00; // int32_t(CAIStrategy*, CProvince*)
constexpr uintptr_t RVA_Fn_AiParFor191F30     = 0x191F30; // void(vector<CProvince*>*, PvFunctor*)
constexpr uintptr_t RVA_Fn_AiCommitProvVal    = 0x17E630; // void(CAIStrategy*, int32_t idx, int32_t val)
constexpr uintptr_t RVA_Fn_GovHarmCheck7B30D0 = 0x7B30D0; // void*(void* gov) -> [+0x14] != 0 means harmonizing
constexpr uintptr_t RVA_Fn_CtryCheck40A790    = 0x40A790; // bool(CCountry*)
constexpr uintptr_t RVA_Fn_AiCheck099E40      = 0x099E40; // bool(CAIStrategy*)
constexpr uintptr_t RVA_g_DlcFlag_187CE4      = 0x233FF30; // global byte passed to 0xCFC70 at 0x187CE4

constexpr uintptr_t RVA_RK_OuterFastSite      = 0x94152D; // 5B: 41 F6 45 46 02 (test byte [r13+0x46], 2)
constexpr uintptr_t RVA_RK_OuterFallback      = 0x941532; // je 0x14094168a
constexpr uintptr_t RVA_RK_InnerLoopStart     = 0x941DC7; // 5B: 45 32 FF 32 C9 (xor r15b,r15b; xor cl,cl)
constexpr uintptr_t RVA_RK_InnerLoopResume    = 0x941DCC; // fallback continuation
constexpr uintptr_t RVA_RK_InnerLoopEnd       = 0x941FD7; // 5B: 41 F6 DF 1A D2 (neg r15b; sbb dl,dl)
constexpr uintptr_t RVA_RK_InnerLoopEndNext   = 0x941FDC; // shadow-verify continuation
constexpr uintptr_t RVA_AI_HarmLoopStart      = 0x188C3B; // 11B: 33 C0 8B C8 4C 8B 87 98 1C 00 00
constexpr uintptr_t RVA_AI_HarmLoopEnd        = 0x188CA8; // test ecx, ecx; mov r12, [rsp+0x78]; jle

constexpr HookSpec kHookRefreshKnowledge = {
    "RefreshKnowledge", 0x93FE30, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
constexpr HookSpec kHookUpdateTruce = {
    "CRel_UpdateTruce", 0xA675B0, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
constexpr HookSpec kHookRelCheckA758C0 = {
    "CRel_CheckA758C0", 0xA758C0, 16, 6,
    {0x40, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x80, 0x3D, 0x63, 0xA6, 0x8C, 0x01, 0x00, 0x48, 0x8B, 0xF9}
};
constexpr HookSpec kHookRelUndA6BCF0 = {
    "CRel_UndA6BCF0", 0xA6BCF0, 16, 6,
    {0x40, 0x53, 0x48, 0x83, 0xEC, 0x40, 0x48, 0x8B, 0x19, 0x4C, 0x8B, 0xD9, 0x48, 0x8B, 0x51, 0x10}
};
constexpr HookSpec kHookCtryCheck35A470 = {
    "Ctry_Check35A470", 0x35A470, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57}
};
constexpr HookSpec kHookAiCalcProvVal = {
    "AI_CalcProvVal", 0x187AD0, 15, 6,
    {0x40, 0x55, 0x48, 0x83, 0xEC, 0x50, 0x48, 0x8D, 0x6C, 0x24, 0x20, 0x48, 0x89, 0x5D, 0x48}
};
constexpr HookSpec kHookProvSetOwner = {
    "ProvSetOwner", 0xA00270, 14, 5,
    {0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57}
};
constexpr HookSpec kHookProvSetOwner2 = {
    "ProvSetOwner2", 0x9E3210, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};
constexpr HookSpec kHookProvSetOwner3 = {
    "ProvSetOwner3", 0xA23D70, 14, 7,
    {0x40, 0x55, 0x56, 0x48, 0x83, 0xEC, 0x38, 0x48, 0x8B, 0x05, 0xFA, 0xC0, 0x91, 0x01}
};
constexpr HookSpec kHookProvSetReligion = {
    "ProvSetReligion", 0xA15C60, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x55, 0x57, 0x41, 0x56}
};
constexpr HookSpec kHookProvSetReligion2 = {
    "ProvSetRelig2", 0x9FBCE0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08}
};
constexpr HookSpec kHookProvSetReligion3 = {
    "ProvSetRelig3", 0xA0C6D0, 15, 5,
    {0x44, 0x88, 0x4C, 0x24, 0x20, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08}
};

// CCompoundEffect::Execute (0x5ED800) is shared across 8 vtables (0 direct calls -> 100% pure VTable hook!)
constexpr uintptr_t kCompoundEffFnRva = 0x5ED800;
constexpr uintptr_t kCompoundEffSlots[8] = {
    0x1C9A518, 0x1C9C248, 0x1C9C698, 0x1C9E5C0,
    0x1CA2740, 0x1CA2EA0, 0x1CA3B20, 0x1D23B18
};

// ============================================================================
// Inline Hook Specs (Only 12 non-virtual / direct-called functions need 5B E9!)
// ============================================================================
constexpr HookSpec kHookDailyUpdate = {
    "DailyUpdate", 0x758430, 15, 5,
    {0x48, 0x8B, 0xC4, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57}
};
constexpr HookSpec kHookDailySub = {
    "DailySub", 0x75BBE0, 15, 5,
    {0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
constexpr HookSpec kHookMonthlySub = {
    "MonthlySub", 0x75D690, 14, 5,
    {0x88, 0x54, 0x24, 0x10, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
constexpr HookSpec kHookYearlySub = {
    "YearlySub", 0x75E260, 15, 7,
    {0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x10, 0x48, 0x89, 0x70, 0x18, 0x48, 0x89, 0x78, 0x20}
};

// Variable effects/triggers (kept for Phase 0 profiler compatibility)
constexpr HookSpec kHookSetVarEff = {
    "SetVarEff", 0x663200, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x56, 0x57, 0x41, 0x56}
};
constexpr HookSpec kHookChangeVarEff = {
    "ChangeVarEff", 0x6636D0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20}
};
constexpr HookSpec kHookSubVarEff = {
    "SubVarEff", 0x663C40, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20}
};
constexpr HookSpec kHookMulVarEff = {
    "MulVarEff", 0x6641B0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20}
};
constexpr HookSpec kHookDivVarEff = {
    "DivVarEff", 0x664740, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x56, 0x57, 0x41, 0x56}
};
constexpr HookSpec kHookExportVarEff = {
    "ExportVarEff", 0x6A6F00, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x4C, 0x8D, 0x44, 0x24, 0x48}
};
constexpr HookSpec kHookCheckVarTrig = {
    "CheckVarTrig", 0xCA45A0, 15, 10,
    {0x48, 0x83, 0xEC, 0x28, 0x8B, 0x81, 0xA8, 0x00, 0x00, 0x00, 0x4C, 0x8D, 0x4C, 0x24, 0x40}
};
constexpr HookSpec kHookIsEqVarTrig = {
    "IsEqVarTrig", 0xCA4F40, 18, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x55, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x8B, 0x99, 0xA8, 0x00, 0x00, 0x00}
};

// Non-virtual CVariables & Lifecycle (5-byte near-jump E9!)
constexpr HookSpec kHookGetFromScope = {
    "GetFromScope", 0xD7CE90, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
constexpr HookSpec kHookGetTargetVars = {
    "GetTargetVars", 0xD7C9A0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};
constexpr HookSpec kHookGetVariable = {
    "GetVariable", 0xD7C3B0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30}
};
constexpr HookSpec kHookSetVariable = {
    "SetVariable", 0xD7C450, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};
constexpr HookSpec kHookHasVariable = {
    "HasVariable", 0xD7C330, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x83, 0x7A, 0x18, 0x10}
};
constexpr HookSpec kHookProvReset = {
    "ProvReset", 0x9DCC10, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48, 0x89, 0x7C, 0x24, 0x20}
};
constexpr HookSpec kHookCountryReset = {
    "CountryReset", 0x2E1A30, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
constexpr HookSpec kHookMapClear = {
    "MapClear_417110", 0x417110, 14, 6,
    {0x40, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x83, 0x79, 0x10, 0x00, 0x48, 0x8B, 0xF1}
};
constexpr HookSpec kHookNativeMut1 = {
    "NativeMut_2385F0", 0x2385F0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x56, 0x57, 0x41, 0x54}
};
constexpr HookSpec kHookNativeMut2 = {
    "NativeMut_963B10", 0x963B10, 15, 5,
    {0x48, 0x89, 0x4C, 0x24, 0x08, 0x53, 0x55, 0x56, 0x57, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57}
};
constexpr HookSpec kHookNativeMut3 = {
    "NativeMut_9CFDC0", 0x9CFDC0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08}
};
// CAndTrigger::Evaluate has 75 direct E8 callers -> uses 5-byte near-jump to intercept both direct & virtual calls!
constexpr HookSpec kHookAndTrig = {
    "CAndTrigger", 0xB98200, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20}
};

// CFlags Set/Clear (for O(K) Database-Grade Inverted Flag Bitset Index!)
constexpr HookSpec kHookFlagsSet = {
    "CFlags_Set", 0x7371F0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x44, 0x89, 0x44, 0x24, 0x18, 0x66, 0x89, 0x54, 0x24, 0x10}
};
constexpr HookSpec kHookFlagsClear = {
    "CFlags_Clear", 0x7372F0, 15, 7,
    {0x4C, 0x8B, 0x51, 0x10, 0x4C, 0x8B, 0xC9, 0x48, 0x8B, 0x49, 0x18, 0x4D, 0x8B, 0xC2, 0x4C}
};

// Modifiers (profiler, X-Ray & surgical estate-privilege coalescing)
constexpr HookSpec kHookCountryCalcMod = {
    "CountryCalcMod", 0x327DC0, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
constexpr HookSpec kHookRecalcEstate = {
    "RecalcEstate", 0x720620, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x57, 0x48, 0x83, 0xEC, 0x20}
};
constexpr HookSpec kHookCtryMod34D160 = {
    "CtryMod_34D160", 0x34D160, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x55, 0x56, 0x57, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x50}
};
constexpr HookSpec kHookCtryMod34DEA0 = {
    "CtryMod_34DEA0", 0x34DEA0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x55, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x48, 0x8B, 0xF9}
};
constexpr HookSpec kHookCtryMod2E1670 = {
    "CtryMod_2E1670", 0x2E1670, 17, 5,
    {0x40, 0x53, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x28}
};
constexpr HookSpec kHookAddTempModEff = {
    "AddTempModEff", 0x60F3E0, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x55, 0x57, 0x41, 0x54}
};

// ============================================================================
// Exact EU4 CFixedPoint (int32_t * 1000) saturating arithmetic
// ============================================================================
inline int32_t FixedAdd(int32_t a, int32_t b) {
    int32_t r = static_cast<int32_t>(static_cast<uint32_t>(a) + static_cast<uint32_t>(b));
    if (a > 0) {
        if (b > 0 && r < 0) r = 0x7FFFFFFF;
    } else if (a < 0) {
        if (b < 0 && r > 0) r = static_cast<int32_t>(0x80000000u);
    }
    return r;
}

inline int32_t FixedSub(int32_t a, int32_t b) {
    int32_t r = static_cast<int32_t>(static_cast<uint32_t>(a) - static_cast<uint32_t>(b));
    if (a > 0) {
        if (b < 0 && r < 0) r = 0x7FFFFFFF;
    } else if (a < 0) {
        if (b > 0 && r > 0) r = static_cast<int32_t>(0x80000000u);
    }
    return r;
}

inline int32_t FixedMul(int32_t a, int32_t b) {
    int64_t q = (static_cast<int64_t>(a) * static_cast<int64_t>(b)) / 1000LL;
    int32_t r = static_cast<int32_t>(q);
    if (a > 0) {
        if (b > 0) { if (r < 0) r = 0x7FFFFFFF; }
        else if (b < 0) { if (r > 0) r = static_cast<int32_t>(0x80000000u); }
    } else if (a < 0) {
        if (b < 0) { if (r < 0) r = 0x7FFFFFFF; }
        else if (b > 0) { if (r > 0) r = static_cast<int32_t>(0x80000000u); }
    }
    return r;
}

inline int32_t FixedDiv(int32_t a, int32_t b) {
    int64_t q = (static_cast<int64_t>(a) * 1000LL) / static_cast<int64_t>(b);
    int32_t r = static_cast<int32_t>(q);
    if (static_cast<uint32_t>(b + 999) <= 1998u) {
        if (a > 0) {
            if (b > 0) { if (r < 0) r = 0x7FFFFFFF; }
            else if (b < 0) { if (r > 0) r = static_cast<int32_t>(0x80000000u); }
        } else if (a < 0) {
            if (b < 0) { if (r < 0) r = 0x7FFFFFFF; }
            else if (b > 0) { if (r > 0) r = static_cast<int32_t>(0x80000000u); }
        }
    }
    return r;
}

inline int32_t FixedRound(int32_t lhs, int32_t rhs) {
    if (rhs > 0) {
        int32_t q = lhs / 1000;
        int32_t rem = lhs - q * 1000;
        if (rem != 0 && lhs > 0) q += 1;
        return q * 1000;
    } else if (rhs == 0) {
        int32_t adj = (lhs >= 0) ? (lhs + 500) : (lhs - 500);
        return (adj / 1000) * 1000;
    } else {
        int32_t q = lhs / 1000;
        int32_t rem = lhs - q * 1000;
        if (rem != 0 && lhs < 0) q -= 1;
        return q * 1000;
    }
}

inline int32_t FixedMod(int32_t lhs, int32_t rhs) {
    if (rhs == 0) rhs = 1;
    if (lhs == static_cast<int32_t>(0x80000000u) && rhs == -1) return 0;
    return lhs % rhs;
}

struct DecodedDate {
    int year;
    int month;
    int day;
};

inline DecodedDate DecodeEu4Date(int32_t raw) {
    static constexpr int kMonthDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int64_t h = static_cast<int64_t>(raw) - 43800000LL;
    int64_t days = (h >= 0) ? (h / 24) : ((h - 23) / 24);
    int64_t y = (days >= 0) ? (days / 365) : ((days - 364) / 365);
    int doy = static_cast<int>(days - y * 365);
    int m = 0;
    while (m < 11 && doy >= kMonthDays[m]) {
        doy -= kMonthDays[m];
        ++m;
    }
    return {static_cast<int>(y), m + 1, doy + 1};
}

} // namespace eu4
