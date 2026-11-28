#pragma once
#include <cstddef>
#include <cstdint>

// EU4 1.37.5.0 x64 RVAs and struct offsets (ImageBase = 0x140000000).
namespace eu4 {

constexpr uintptr_t RVA_g_GameState       = 0x233FE78;
constexpr uintptr_t RVA_g_CountryMgr      = 0x233D8D0;
constexpr uintptr_t RVA_g_LocalVarMap     = 0x1FD5F48;
constexpr uintptr_t RVA_g_LocalVarDepth   = 0x1FD5FA8;
constexpr uintptr_t RVA_g_TokenMap        = 0x2326720;
constexpr uintptr_t RVA_g_TokenTableInit  = 0x2357B30;
constexpr uintptr_t RVA_g_DynTokensBeg    = 0x242B8A0;
constexpr uintptr_t RVA_g_DynTokensEnd    = 0x242B8A8;
constexpr uintptr_t RVA_Vtbl_MemoryStream = 0x1DC0358;
constexpr uintptr_t RVA_Fn_LexerQuotedStr = 0x170DF00;
constexpr uintptr_t RVA_Fn_TokenMapLookup = 0x6E4880;
constexpr uintptr_t RVA_Fn_CrtIsspace     = 0x1A5B23C;

constexpr uintptr_t RVA_EffGetSrcProvId   = 0x5EDAD0;
constexpr uintptr_t RVA_EffGetSrcCountry  = 0x5ED880;
constexpr uintptr_t RVA_TrigGetSrcProvId  = 0xB97B40;
constexpr uintptr_t RVA_TrigGetSrcCountry = 0xB979B0;
constexpr uintptr_t RVA_CScope_Ctor       = 0x6F7140;
constexpr uintptr_t RVA_CScope_Dtor       = 0x947F0;
constexpr uintptr_t RVA_ReadFixedPoint    = 0x170F620;
constexpr uintptr_t RVA_ReadError         = 0x170A080;
constexpr uintptr_t RVA_ProvAddTempMod    = 0x9F9DE0;
constexpr uintptr_t RVA_ProvRemTempMod    = 0x9F9CC0;
constexpr uintptr_t RVA_ProvCalcRevolt    = 0xA255D0;
constexpr uintptr_t RVA_ProvCalcMod       = 0x9F9500;
constexpr uintptr_t RVA_g_ProvGroupMgr    = 0x233FED8;
constexpr uintptr_t RVA_LookupProvGroup   = 0x885310;
constexpr uintptr_t RVA_CheckDlcFlag      = 0xCFC70;
constexpr uintptr_t RVA_ResolveTargetScope = 0x6F7060;
constexpr uintptr_t RVA_GetCountryGov     = 0x40A6D0;
constexpr uintptr_t RVA_GovCheck7AC920    = 0x7AC920;
constexpr uintptr_t RVA_GetOverlord       = 0x3D79F0;
constexpr uintptr_t RVA_GovAttr7B1A80     = 0x7B1A80;
constexpr uintptr_t RVA_GovRef7A6020      = 0x7A6020;
constexpr uintptr_t RVA_GovRef7A6650      = 0x7A6650;
constexpr uintptr_t RVA_HasDlcEval        = 0xCC6140;
constexpr uintptr_t RVA_GetDateYear       = 0xCFD70;

constexpr uintptr_t RVA_Vtbl_SetVarEff       = 0x1C92BB0;
constexpr uintptr_t RVA_Vtbl_ChangeVarEff    = 0x1C92C48;
constexpr uintptr_t RVA_Vtbl_SubVarEff       = 0x1C92CE0;
constexpr uintptr_t RVA_Vtbl_MulVarEff       = 0x1C92D78;
constexpr uintptr_t RVA_Vtbl_DivVarEff       = 0x1C91F88;
constexpr uintptr_t RVA_Vtbl_IfEff           = 0x1C8E970;
constexpr uintptr_t RVA_Vtbl_EveryProvEff    = 0x1C96340;
constexpr uintptr_t RVA_Vtbl_EveryOwnedEff   = 0x1C97228;
constexpr uintptr_t RVA_Vtbl_ProvGroupEff    = 0x1CA3120;
constexpr uintptr_t RVA_Vtbl_ProvGroup2Eff   = 0x1CA31B8;
constexpr uintptr_t RVA_Vtbl_WhileEff        = 0x1C9C268;
constexpr uintptr_t RVA_Vtbl_CustomTooltip   = 0x1C9C588;
constexpr uintptr_t RVA_Vtbl_AddProvModEff   = 0x1C99EA0;
constexpr uintptr_t RVA_Vtbl_RemProvModEff   = 0x1C94C48;
constexpr uintptr_t RVA_Vtbl_AddCtryModEff   = 0x1C99270;
constexpr uintptr_t RVA_Vtbl_RemCtryModEff   = 0x1C948A8;
constexpr uintptr_t RVA_Vtbl_CheckVarTrig    = 0x1D07FF8;
constexpr uintptr_t RVA_Vtbl_IsEqVarTrig     = 0x1D174F0;
constexpr uintptr_t RVA_Vtbl_VarArithTrig    = 0x1D07570;
constexpr uintptr_t RVA_Vtbl_HasProvFlag     = 0x1CFC1D0;
constexpr uintptr_t RVA_Vtbl_HasCountryFlag  = 0x1CFBD00;
constexpr uintptr_t RVA_Vtbl_HasProvModTrig  = 0x1D17DB0;
constexpr uintptr_t RVA_Vtbl_HasCtryModTrig  = 0x1D17F40;
constexpr uintptr_t RVA_Vtbl_AnyProvTrig     = 0x1CFDA80;
constexpr uintptr_t RVA_Vtbl_OrTrig          = 0x1D04E60;
constexpr uintptr_t RVA_Vtbl_NotTrig         = 0x1D04F60;
constexpr uintptr_t RVA_Vtbl_EstateEff1      = 0x1CA0D20;
constexpr uintptr_t RVA_Vtbl_EstateEff2      = 0x1C9E678;
constexpr uintptr_t RVA_Vtbl_AndBoolWrap     = 0x1D07670;
constexpr uintptr_t RVA_Vtbl_ScopeSwitchTrig = 0x1D076F0;
constexpr uintptr_t RVA_Vtbl_HasDlcTrig      = 0x1D172B0;
constexpr uintptr_t RVA_Vtbl_TrigGovReform   = 0x1D07830;
constexpr uintptr_t RVA_Vtbl_TrigGovAttr     = 0x1D05760;
constexpr uintptr_t RVA_Vtbl_TrigGovFlag     = 0x1CF3168;
constexpr uintptr_t RVA_Vtbl_TrigOverlordB   = 0x1CF3AE8;
constexpr uintptr_t RVA_Vtbl_TrigCtryInt     = 0x1D079F0;
constexpr uintptr_t RVA_Vtbl_TrigProvPtr     = 0x1CF2668;
constexpr uintptr_t RVA_Vtbl_TrigIsYear      = 0x1D04660;
constexpr uintptr_t RVA_Vtbl_TrigAi          = 0x1CF49E8;
constexpr uintptr_t RVA_Vtbl_TrigIsAtWar     = 0x1D04248;
constexpr uintptr_t RVA_Vtbl_TrigIsSubject   = 0x1CF38E8;
constexpr uintptr_t RVA_Vtbl_HasGlobalFlag   = 0x1CFC140;
constexpr uintptr_t RVA_Fn_AndTrigEval       = 0xB98200;

constexpr uintptr_t OFF_GameState_Provinces  = 0x1CA8;
constexpr uintptr_t OFF_GameState_AllProvs   = 0x1CD8;
constexpr uintptr_t OFF_GameState_AllProvCnt = 0x1CE4;
constexpr uintptr_t OFF_GameState_Date       = 0x1DD0;
constexpr uintptr_t OFF_Province_Stride      = 0x2E10;
constexpr uintptr_t OFF_Province_Flags1      = 0x1C8;
constexpr uintptr_t OFF_Province_Flags2      = 0x208;
constexpr uintptr_t OFF_Province_Variables   = 0x238;
constexpr uintptr_t OFF_CountryMgr_Array     = 0x118;
constexpr uintptr_t OFF_Country_Flags1       = 0x280;
constexpr uintptr_t OFF_Country_Flags2       = 0x300;
constexpr uintptr_t OFF_Country_Variables    = 0x330;
constexpr uintptr_t OFF_Country_OwnedProvs   = 0x1330;

struct MsvcString {
    union {
        char buf[16];
        char* ptr;
    };
    size_t size;
    size_t cap;

    const char* c_str() const { return cap >= 16 ? ptr : buf; }
};

struct HookSpec {
    const char* name;
    uintptr_t rva;
    size_t len;
    size_t near_len;
    unsigned char prologue[24];
};

struct VTableHookSpec {
    const char* name;
    uintptr_t slot_rva;
    uintptr_t fn_rva;
};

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
constexpr VTableHookSpec kVHookLocResolve      = {"LocResolveProp",  0x1C45BC8, 0x1FBAB0};
constexpr VTableHookSpec kVHookAndBoolWrap     = {"AndBoolWrap",     0x1D076A0, 0xB99B30};
constexpr VTableHookSpec kVHookScopeSwitchTrig = {"ScopeSwitchTrig", 0x1D07720, 0xB98DF0};
constexpr VTableHookSpec kVHookTextLexerGnt    = {"CTextLexer_Gnt",  0x1DBF960, 0x170E700};

constexpr HookSpec kHookReadFixedPoint = {
    "ReadFixedPoint", 0x170F620, 15, 8,
    {0x40, 0x53, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8D, 0x71, 0x04, 0x48, 0x8B, 0xFA}
};
constexpr uintptr_t RVA_Fn_PhysfsFileTimeToUnix = 0x1A05220;
constexpr uintptr_t RVA_Fn_PhysfsSetErr         = 0x19F8510;
constexpr uintptr_t RVA_Fn_PhysfsWinErrMap      = 0x1A06990;
constexpr HookSpec kHookPhysfsPlatformStat = {
    "Physfs_Stat", 0x1A061D0, 16, 7,
    {0x40, 0x55, 0x57, 0x41, 0x54, 0x41, 0x56, 0x41, 0x57, 0x48, 0x81, 0xEC, 0xB0, 0x02, 0x00, 0x00}
};
constexpr uintptr_t RVA_Fn_MsvcStrAssign        = 0x095110;
constexpr HookSpec kHookMetaCond = {
    "Meta_ApplyCond", 0xDB1410, 15, 5,
    {0x4C, 0x89, 0x44, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08}
};
constexpr HookSpec kHookMetaParam = {
    "Meta_ApplyParam", 0xDB1800, 15, 5,
    {0x4C, 0x89, 0x4C, 0x24, 0x20, 0x4C, 0x89, 0x44, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10}
};

constexpr HookSpec kHookEventCanTrigger = {
    "EventCanTrigger", 0x6EE2C0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18}
};

constexpr uintptr_t RVA_Fn_GetTopOverlord     = 0x3D7C00;
constexpr uintptr_t RVA_Fn_SameContOrDist     = 0x9FABE0;
constexpr uintptr_t RVA_Fn_GetTordesillas     = 0xA47DB0;
constexpr uintptr_t RVA_Fn_RkCheck2C6370      = 0x2C6370;
constexpr uintptr_t RVA_Fn_AiCalcProvValOne   = 0x187C00;
constexpr uintptr_t RVA_Fn_AiParFor191F30     = 0x191F30;
constexpr uintptr_t RVA_Fn_AiCommitProvVal    = 0x17E630;
constexpr uintptr_t RVA_Fn_GovHarmCheck7B30D0 = 0x7B30D0;
constexpr uintptr_t RVA_Fn_CtryCheck40A790    = 0x40A790;
constexpr uintptr_t RVA_Fn_AiCheck099E40      = 0x099E40;
constexpr uintptr_t RVA_g_DlcFlag_187CE4      = 0x233FF30;

constexpr uintptr_t RVA_RK_OuterFastSite      = 0x94152D;
constexpr uintptr_t RVA_RK_OuterFallback      = 0x941532;
constexpr uintptr_t RVA_RK_InnerLoopStart     = 0x941DC7;
constexpr uintptr_t RVA_RK_InnerLoopResume    = 0x941DCC;
constexpr uintptr_t RVA_RK_InnerLoopEnd       = 0x941FD7;
constexpr uintptr_t RVA_RK_InnerLoopEndNext   = 0x941FDC;
constexpr uintptr_t RVA_AI_HarmLoopStart      = 0x188C3B;
constexpr uintptr_t RVA_AI_HarmLoopEnd        = 0x188CA8;
constexpr uintptr_t RVA_RelLoop1_Start        = 0x2F3F58;
constexpr uintptr_t RVA_RelLoop1_Exit         = 0x2F40A5;
constexpr uintptr_t RVA_Fn_RelLoop1_A6BCF0    = 0xA6BCF0;
constexpr uintptr_t RVA_Fn_RelLoop1_A6BEE0    = 0xA6BEE0;
constexpr uintptr_t RVA_g_TagExcl0            = 0x233D8A4;
constexpr uintptr_t RVA_g_TagExcl1            = 0x233D8D8;
constexpr uintptr_t RVA_g_TagExcl2            = 0x233D8DC;
constexpr uintptr_t RVA_RelLoop2_Start        = 0x2F40E0;
constexpr uintptr_t RVA_RelLoop2_Resume       = 0x2F40E5;
constexpr uintptr_t RVA_RelLoop2_Exit         = 0x2F4217;
constexpr uintptr_t RVA_Fn_RelLoop2_A67550    = 0xA67550;
constexpr uintptr_t RVA_Fn_RelLoop2_A70000    = 0xA70000;
constexpr uintptr_t RVA_CalcMod_Clear1_Start  = 0x327F7F;
constexpr uintptr_t RVA_CalcMod_Clear1_Resume = 0x327F86;
constexpr uintptr_t RVA_CalcMod_Clear1_Skip   = 0x327F9B;
constexpr uintptr_t RVA_CalcMod_Clear2_Start  = 0x93D146;
constexpr uintptr_t RVA_CalcMod_Clear2_Resume = 0x93D14D;
constexpr uintptr_t RVA_CalcMod_Clear2_Skip   = 0x93D160;
constexpr uintptr_t RVA_Fn_CalcMod_Dtor93AE10 = 0x93AE10;
constexpr uintptr_t RVA_Fn_CalcMod_Ctor939EF0 = 0x939EF0;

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
constexpr HookSpec kHookEstateUpdatePriv = {
    "Estate_UpdPriv71E000", 0x71E000, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08}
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
constexpr HookSpec kHookProvAddCore = {
    "ProvAddCore", 0xA05770, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x55, 0x56, 0x57, 0x41, 0x54}
};
constexpr HookSpec kHookProvRemCore = {
    "ProvRemCore", 0xA062D0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x48, 0x89, 0x54, 0x24, 0x10}
};
constexpr HookSpec kHookProvXferClaim = {
    "ProvXferClaim", 0xA067D0, 13, 5,
    {0x4C, 0x89, 0x44, 0x24, 0x18, 0x53, 0x55, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x20}
};
constexpr HookSpec kHookProvAddClaim = {
    "ProvAddClaim", 0xA069C0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x55, 0x56, 0x57, 0x41, 0x54}
};
constexpr HookSpec kHookProvRemClaim = {
    "ProvRemClaim", 0xA06E50, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x48, 0x89, 0x54, 0x24, 0x10}
};

constexpr uintptr_t kCompoundEffFnRva = 0x5ED800;
constexpr uintptr_t kCompoundEffSlots[8] = {
    0x1C9A518, 0x1C9C248, 0x1C9C698, 0x1C9E5C0,
    0x1CA2740, 0x1CA2EA0, 0x1CA3B20, 0x1D23B18
};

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
constexpr HookSpec kHookNativeMut4 = {
    "NativeMut_9630C0", 0x9630C0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48, 0x89, 0x7C, 0x24, 0x20}
};
constexpr HookSpec kHookChangeTags = {
    "ChangeTags", 0x763B70, 14, 5,
    {0x4C, 0x89, 0x44, 0x24, 0x18, 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57}
};

constexpr HookSpec kHookAndTrig = {
    "CAndTrigger", 0xB98200, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20}
};

constexpr HookSpec kHookFlagsSet = {
    "CFlags_Set", 0x7371F0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x44, 0x89, 0x44, 0x24, 0x18, 0x66, 0x89, 0x54, 0x24, 0x10}
};
constexpr HookSpec kHookFlagsClear = {
    "CFlags_Clear", 0x7372F0, 15, 7,
    {0x4C, 0x8B, 0x51, 0x10, 0x4C, 0x8B, 0xC9, 0x48, 0x8B, 0x49, 0x18, 0x4D, 0x8B, 0xC2, 0x4C}
};
constexpr HookSpec kHookFlagsClearAll = {
    "CFlags_ClearAll", 0x43F200, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x40}
};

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
        uint32_t u = static_cast<uint32_t>(lhs);
        int32_t adj = static_cast<int32_t>((lhs >= 0) ? (u + 500u) : (u - 500u));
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

}
