#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include "fixed_point.h"
#include "msvc_layout.h"
#include "hook_spec.h"

namespace eu4 {

inline uintptr_t RVA_g_GameState       = 0;
inline uintptr_t RVA_g_CountryMgr      = 0;
inline uintptr_t RVA_g_LocalVarMap     = 0;
inline uintptr_t RVA_g_LocalVarDepth   = 0;
inline uintptr_t RVA_g_TokenMap        = 0;
inline uintptr_t RVA_g_TokenTableInit  = 0;
inline uintptr_t RVA_g_DynTokensBeg    = 0;
inline uintptr_t RVA_g_DynTokensEnd    = 0;
inline uintptr_t RVA_Vtbl_MemoryStream = 0;
inline uintptr_t RVA_Fn_LexerQuotedStr = 0;
inline uintptr_t RVA_Fn_TokenMapLookup = 0;
inline uintptr_t RVA_Fn_CrtIsspace     = 0;

inline uintptr_t RVA_EffGetSrcProvId   = 0;
inline uintptr_t RVA_EffGetSrcCountry  = 0;
inline uintptr_t RVA_TrigGetSrcProvId  = 0;
inline uintptr_t RVA_TrigGetSrcCountry = 0;
inline uintptr_t RVA_CScope_Ctor       = 0;
inline uintptr_t RVA_CScope_Dtor       = 0;
inline uintptr_t RVA_ReadFixedPoint    = 0;
inline uintptr_t RVA_ReadError         = 0;
inline uintptr_t RVA_ProvAddTempMod    = 0;
inline uintptr_t RVA_ProvRemTempMod    = 0;
inline uintptr_t RVA_ProvCalcRevolt    = 0;
inline uintptr_t RVA_ProvCalcMod       = 0;
inline uintptr_t RVA_g_ProvGroupMgr    = 0;
inline uintptr_t RVA_g_DiploCondMgr    = 0;
inline uintptr_t RVA_g_EmptyDiploCond  = 0;
inline uintptr_t RVA_LookupProvGroup   = 0;
inline uintptr_t RVA_LookupRegion      = 0;
inline uintptr_t RVA_LookupArea        = 0;
inline uintptr_t RVA_ProvGetFlagDate   = 0;
inline uintptr_t RVA_Fn_GetProvData9AA80 = 0;
inline uintptr_t RVA_Fn_CtryD18Query     = 0;
inline uintptr_t RVA_CheckDlcFlag      = 0;
inline uintptr_t RVA_ResolveTargetScope = 0;
inline uintptr_t RVA_GetCountryGov     = 0;
inline uintptr_t RVA_GovCheck7AC920    = 0;
inline uintptr_t RVA_GetOverlord       = 0;
inline uintptr_t RVA_GovAttr7B1A80     = 0;
inline uintptr_t RVA_GovRef7A6020      = 0;
inline uintptr_t RVA_GovRef7A6650      = 0;
inline uintptr_t RVA_Fn_GetDefaultGov  = 0;
inline uintptr_t RVA_Fn_GetFallbackGov = 0;
inline uintptr_t RVA_Fn_GovNoEstates   = 0;
inline uintptr_t RVA_Fn_GetAllGovNames = 0;
inline uintptr_t RVA_Fn_GetGovCategory = 0;
inline uintptr_t RVA_Fn_ResolveRelig   = 0;
inline uintptr_t RVA_Fn_ResolveReligGrp = 0;
inline uintptr_t RVA_Fn_ResolveCult    = 0;
inline uintptr_t RVA_Fn_ResolveCultGrp = 0;
inline uintptr_t RVA_UpdateGovName_LoopStart = 0;
inline uintptr_t RVA_UpdateGovName_Exit      = 0;
inline uintptr_t RVA_HasDlcEval        = 0;
inline uintptr_t RVA_GetDateYear       = 0;
inline uintptr_t RVA_CtryGetTolCore    = 0;
inline uintptr_t RVA_Fn_ExportEval1    = 0;
inline uintptr_t RVA_Fn_ExportEval2    = 0;
inline uintptr_t RVA_Vtbl_ExportVarEff = 0;
inline uintptr_t RVA_Vtbl_CEventScope  = 0;
inline uintptr_t RVA_Vtbl_CModifier    = 0;
inline uintptr_t RVA_Vtbl_CModArr      = 0;

inline uintptr_t RVA_Vtbl_SetVarEff       = 0;
inline uintptr_t RVA_Vtbl_ChangeVarEff    = 0;
inline uintptr_t RVA_Vtbl_SubVarEff       = 0;
inline uintptr_t RVA_Vtbl_MulVarEff       = 0;
inline uintptr_t RVA_Vtbl_DivVarEff       = 0;
inline uintptr_t RVA_Vtbl_IfEff           = 0;
inline uintptr_t RVA_Vtbl_EveryProvEff    = 0;
inline uintptr_t RVA_Vtbl_EveryOwnedEff   = 0;
inline uintptr_t RVA_Vtbl_ProvGroupEff    = 0;
inline uintptr_t RVA_Vtbl_ProvGroup2Eff   = 0;
inline uintptr_t RVA_Vtbl_RegionEff       = 0;
inline uintptr_t RVA_Vtbl_WhileEff        = 0;
inline uintptr_t RVA_Vtbl_CustomTooltip   = 0;
inline uintptr_t RVA_Vtbl_AddProvModEff   = 0;
inline uintptr_t RVA_Vtbl_RemProvModEff   = 0;
inline uintptr_t RVA_Vtbl_AddCtryModEff   = 0;
inline uintptr_t RVA_Vtbl_RemCtryModEff   = 0;
inline uintptr_t RVA_Vtbl_CheckVarTrig    = 0;
inline uintptr_t RVA_Vtbl_IsEqVarTrig     = 0;
inline uintptr_t RVA_Vtbl_VarArithTrig    = 0;
inline uintptr_t RVA_Vtbl_HasProvFlag     = 0;
inline uintptr_t RVA_Vtbl_HasCountryFlag  = 0;
inline uintptr_t RVA_Vtbl_HasProvModTrig  = 0;
inline uintptr_t RVA_Vtbl_HasCtryModTrig  = 0;
inline uintptr_t RVA_Vtbl_AnyProvTrig     = 0;
inline uintptr_t RVA_Vtbl_OrTrig          = 0;
inline uintptr_t RVA_Vtbl_NotTrig         = 0;
inline uintptr_t RVA_Vtbl_EstateEff1      = 0;
inline uintptr_t RVA_Vtbl_EstateEff2      = 0;
inline uintptr_t RVA_Vtbl_AndBoolWrap     = 0;
inline uintptr_t RVA_Vtbl_ScopeSwitchTrig = 0;
inline uintptr_t RVA_Vtbl_HasDlcTrig      = 0;
inline uintptr_t RVA_Vtbl_TrigGovReform   = 0;
inline uintptr_t RVA_Vtbl_TrigGovAttr     = 0;
inline uintptr_t RVA_Vtbl_TrigGovAttrBool = 0;
inline uintptr_t RVA_Vtbl_TrigGovFlag     = 0;
inline uintptr_t RVA_Vtbl_TrigOverlordB   = 0;
inline uintptr_t RVA_Vtbl_TrigCtryInt     = 0;
inline uintptr_t RVA_Vtbl_TrigProvPtr     = 0;
inline uintptr_t RVA_Vtbl_TrigIsYear      = 0;
inline uintptr_t RVA_Vtbl_TrigAi          = 0;
inline uintptr_t RVA_Vtbl_TrigIsAtWar     = 0;
inline uintptr_t RVA_Vtbl_TrigIsSubject   = 0;
inline uintptr_t RVA_Vtbl_HasGlobalFlag   = 0;
inline uintptr_t RVA_Vtbl_TrigReligTol    = 0;
inline uintptr_t RVA_Vtbl_TrigIsCapital   = 0;
inline uintptr_t RVA_Vtbl_TrigAlways      = 0;
inline uintptr_t RVA_Vtbl_TrigOwnedBy     = 0;
inline uintptr_t RVA_Vtbl_TrigIsCity      = 0;
inline uintptr_t RVA_Vtbl_TrigIsCityRaw   = 0;
inline uintptr_t RVA_Vtbl_TrigIsColony    = 0;
inline uintptr_t RVA_Vtbl_TrigProv958Bit6 = 0;
inline uintptr_t RVA_Vtbl_TrigProvBit3    = 0;
inline uintptr_t RVA_Vtbl_TrigProvPtr550  = 0;
inline uintptr_t RVA_Vtbl_TrigProvPtr388  = 0;
inline uintptr_t RVA_Vtbl_TrigHasBuilding = 0;
inline uintptr_t RVA_Vtbl_TrigProvId      = 0;
inline uintptr_t RVA_Vtbl_TrigExistsTag   = 0;
inline uintptr_t RVA_Vtbl_TrigTag         = 0;
inline uintptr_t RVA_Vtbl_TrigSubjOfType  = 0;
inline uintptr_t RVA_Vtbl_TrigSubjOfType1 = 0;
inline uintptr_t RVA_Vtbl_TrigGovernment  = 0;
inline uintptr_t RVA_Vtbl_TrigReligion    = 0;
inline uintptr_t RVA_Vtbl_TrigReligGroup  = 0;
inline uintptr_t RVA_Vtbl_TrigCulture     = 0;
inline uintptr_t RVA_Vtbl_TrigCultGroup   = 0;
inline uintptr_t RVA_Vtbl_GovNameAndTrig  = 0;
inline uintptr_t RVA_Vtbl_SetProvFlagEff  = 0;
inline uintptr_t RVA_Vtbl_ClrProvFlagEff  = 0;
inline uintptr_t RVA_Vtbl_SetGlobFlagEff  = 0;
inline uintptr_t RVA_Vtbl_ClrGlobFlagEff  = 0;
inline uintptr_t RVA_Vtbl_ProvList6783E0  = 0;
inline uintptr_t RVA_Vtbl_ScopeSwitchEff  = 0;
inline uintptr_t RVA_Vtbl_TrigSwitchEff   = 0;
inline uintptr_t RVA_Vtbl_TrigInstProg    = 0;
inline uintptr_t RVA_Vtbl_TrigHadProvFlag = 0;
inline uintptr_t RVA_Vtbl_TrigArea        = 0;
inline uintptr_t RVA_Vtbl_TrigProv42C     = 0;
inline uintptr_t RVA_Vtbl_TrigCtryIdea    = 0;
inline uintptr_t RVA_Vtbl_TrigProvEstate  = 0;
inline uintptr_t RVA_Vtbl_TrigRelig2      = 0;
inline uintptr_t RVA_Vtbl_TrigCtryE1C     = 0;
inline uintptr_t RVA_Vtbl_TrigRulerAdm    = 0;
inline uintptr_t RVA_Vtbl_TrigRulerDip    = 0;
inline uintptr_t RVA_Vtbl_TrigRulerMil    = 0;
inline uintptr_t RVA_Vtbl_TrigCtryD18_6   = 0;
inline uintptr_t RVA_Vtbl_TrigCtryD18_5   = 0;
inline uintptr_t RVA_Vtbl_TrigCtry1C7C    = 0;
inline uintptr_t RVA_Fn_AndTrigEval       = 0;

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

using eng::abi::MsvcString;
using eng::hook::HookSpec;
using eng::hook::VTableHookSpec;

inline VTableHookSpec kVHookSetVarEff       = {"SetVarEff",       0, 0};
inline VTableHookSpec kVHookChangeVarEff    = {"ChangeVarEff",    0, 0};
inline VTableHookSpec kVHookSubVarEff       = {"SubVarEff",       0, 0};
inline VTableHookSpec kVHookMulVarEff       = {"MulVarEff",       0, 0};
inline VTableHookSpec kVHookDivVarEff       = {"DivVarEff",       0, 0};
inline VTableHookSpec kVHookRoundVarEff     = {"RoundVarEff",     0, 0};
inline VTableHookSpec kVHookSqrtVarEff      = {"SqrtVarEff",      0, 0};
inline VTableHookSpec kVHookModVarEff       = {"ModVarEff",       0, 0};
inline VTableHookSpec kVHookCheckVarTrig    = {"CheckVarTrig",    0, 0};
inline VTableHookSpec kVHookIsEqVarTrig     = {"IsEqVarTrig",     0, 0};
inline VTableHookSpec kVHookVarArithTrig    = {"VarArithTrig",    0, 0};
inline VTableHookSpec kVHookWriteMembers    = {"WriteMembers",    0, 0};
inline VTableHookSpec kVHookReadMember      = {"ReadMember",      0, 0};
inline VTableHookSpec kVHookProvWriteMem    = {"ProvWriteMem",    0, 0};
inline VTableHookSpec kVHookCountryWriteMem = {"CountryWriteMem", 0, 0};
inline VTableHookSpec kVHookOrTrig          = {"COrTrigger",      0, 0};
inline VTableHookSpec kVHookNotTrig         = {"CNotTrigger",     0, 0};
inline VTableHookSpec kVHookIfEff           = {"CIfEffect",       0, 0};
inline VTableHookSpec kVHookEveryProvEff    = {"CEveryProvEff",   0, 0};
inline VTableHookSpec kVHookEveryOwnedEff   = {"CEveryOwnedEff",  0, 0};
inline VTableHookSpec kVHookProvGroupEff    = {"CProvGroupEff",   0, 0};
inline VTableHookSpec kVHookProvGroup2Eff   = {"CProvGroup2Eff",  0, 0};
inline VTableHookSpec kVHookRegionEff       = {"CRegionEffect",   0, 0};
inline VTableHookSpec kVHookProvList6783E0  = {"CProvList6783E0", 0, 0};
inline VTableHookSpec kVHookWhileEff        = {"CWhileEffect",    0, 0};
inline VTableHookSpec kVHookAddProvModEff   = {"AddProvModEff",   0, 0};
inline VTableHookSpec kVHookRemProvModEff   = {"RemProvModEff",   0, 0};
inline VTableHookSpec kVHookAddCtryModEff   = {"AddCtryModEff",   0, 0};
inline VTableHookSpec kVHookRemCtryModEff   = {"RemCtryModEff",   0, 0};
inline VTableHookSpec kVHookHasProvModTrig  = {"HasProvModTrig",  0, 0};
inline VTableHookSpec kVHookHasCtryModTrig  = {"HasCtryModTrig",  0, 0};
inline VTableHookSpec kVHookAnyProvTrig     = {"CAnyProvTrig",    0, 0};
inline VTableHookSpec kVHookHasProvFlag     = {"HasProvFlag",     0, 0};
inline VTableHookSpec kVHookHasCountryFlag  = {"HasCountryFlag",  0, 0};
inline VTableHookSpec kVHookFlagsReadMember = {"FlagsReadMember", 0, 0};
inline VTableHookSpec kVHookExportVarEff    = {"ExportVarEff",    0, 0};
inline VTableHookSpec kVHookLocResolve      = {"LocResolveProp",  0, 0};
inline VTableHookSpec kVHookAndBoolWrap     = {"AndBoolWrap",     0, 0};
inline VTableHookSpec kVHookScopeSwitchTrig = {"ScopeSwitchTrig", 0, 0};
inline VTableHookSpec kVHookScopeSwitchEff  = {"ScopeSwitchEff",  0, 0};
inline VTableHookSpec kVHookTriggerSwitchEff = {"TrigSwitchEff",  0, 0};
inline VTableHookSpec kVHookTextLexerGnt    = {"CTextLexer_Gnt",  0, 0};

inline HookSpec kHookReadFixedPoint = {
    "ReadFixedPoint", 0, 15, 8,
    {0x40, 0x53, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8D, 0x71, 0x04, 0x48, 0x8B, 0xFA}
};
inline uintptr_t RVA_Fn_PhysfsFileTimeToUnix = 0;
inline uintptr_t RVA_Fn_PhysfsSetErr         = 0;
inline uintptr_t RVA_Fn_PhysfsWinErrMap      = 0;
inline HookSpec kHookPhysfsPlatformStat = {
    "Physfs_Stat", 0, 16, 7,
    {0x40, 0x55, 0x57, 0x41, 0x54, 0x41, 0x56, 0x41, 0x57, 0x48, 0x81, 0xEC, 0xB0, 0x02, 0x00, 0x00}
};
inline HookSpec kHookPhysfsPlatformOpenRead = {
    "Physfs_OpenRead", 0, 15, 6,
    {0x40, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x50, 0x48, 0x8D, 0x6C, 0x24, 0x40}
};
inline HookSpec kHookPhysfsPlatformDelete = {
    "Physfs_Delete", 0, 14, 5,
    {0x40, 0x55, 0x57, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x50, 0x48, 0x8D, 0x6C, 0x24, 0x20}
};
inline uintptr_t RVA_Fn_PhysfsReadBytes = 0;
inline uintptr_t RVA_Fn_Md5Update       = 0;
inline HookSpec kHookCalcChecksumHashFile = {
    "CalcChecksum_HashFile", 0, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x56, 0x57, 0x41, 0x56}
};
inline HookSpec kHookZipDeflateStream = {
    "Zip_DeflateStream", 0, 15, 7,
    {0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x10, 0x48, 0x89, 0x68, 0x18, 0x48, 0x89, 0x70, 0x20}
};
inline HookSpec kHookZipExtractFile = {
    "Zip_ExtractFile", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08}
};
inline uintptr_t RVA_g_GfxContext         = 0;
constexpr uintptr_t OFF_GameState_HasRender  = 0x1E00;
constexpr uintptr_t OFF_GameState_Speed      = 0x1E08;
constexpr uintptr_t OFF_GameState_LastRender = 0x1E20;
constexpr uintptr_t OFF_App_Minimized        = 0x2F9;
constexpr uintptr_t OFF_App_RunInBackground  = 0x32B;
constexpr uintptr_t OFF_Gfx_DeviceReady      = 0x530;
inline HookSpec kHookAppUpdateOneFrame = {
    "App_UpdateOneFrame", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18}
};
inline HookSpec kHookYieldToRender = {
    "YieldToRender", 0, 14, 7,
    {0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x10, 0x4C, 0x89, 0x40, 0x18, 0x55, 0x56, 0x57}
};
inline HookSpec kHookInGameRender = {
    "InGameIdler_Render", 0, 14, 7,
    {0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x08, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55}
};
inline HookSpec kHookGetRelativeStrength = {
    "Country_GetRelStrength", 0, 15, 5,
    {0x4C, 0x89, 0x44, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08}
};
inline HookSpec kHookProvGetTax = {
    "Prov_GetTax", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};
inline HookSpec kHookProvGetProd = {
    "Prov_GetProd", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};
inline HookSpec kHookProvGetManp = {
    "Prov_GetManp", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};
inline HookSpec kHookProvCalcModInvalid = {
    "Prov_CalcMod", 0, 11, 6,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0xB8, 0x90, 0x24, 0x00, 0x00}
};
inline HookSpec kProbeHasMilAccess = {
    "Probe_HasMilAccess", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x55, 0x56, 0x57, 0x41, 0x54}
};
inline HookSpec kProbeGetFortLevel = {
    "Probe_GetFortLevel", 0, 15, 5,
    {0x48, 0x89, 0x54, 0x24, 0x10, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
inline HookSpec kProbeUpdateBorderDist = {
    "Probe_UpdateBorderDist", 0, 15, 9,
    {0x88, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54}
};
inline HookSpec kProbeProvGetDev = {
    "Probe_ProvGetDev", 0, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
inline HookSpec kProbeProvGetUnrest = {
    "Probe_ProvGetUnrest", 0, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x56, 0x57, 0x41, 0x56}
};
inline uintptr_t RVA_g_2dWidgetDrawCount = 0;
inline HookSpec kProbeOutlinerUpdate = {
    "Probe_OutlinerUpdate", 0, 15, 5,
    {0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
inline uintptr_t RVA_CalcMod_SlotTable120  = 0;
inline uintptr_t RVA_CalcMod_LoopSite      = 0;

inline uintptr_t RVA_GfxDX9_SetVB          = 0;
inline uintptr_t RVA_GfxDX9_SetIB          = 0;
inline uintptr_t RVA_GfxDX9_SetConst       = 0;
inline uintptr_t RVA_GfxDX9_SetTex         = 0;
inline uintptr_t RVA_GfxDX9_SetScissor     = 0;
inline uintptr_t RVA_GfxDX9_CreateCtx      = 0;
inline uintptr_t RVA_GfxDX9_Reset          = 0;
inline uintptr_t RVA_GfxDX9_Present        = 0;

inline HookSpec kHookDiploSetRelEntry = {
    "Diplo_SetRelEntry", 0, 16, 5,
    {0x48, 0x89, 0x54, 0x24, 0x10, 0x55, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0xC1, 0xEA, 0x20}
};
inline HookSpec kHookDiploClear = {
    "Diplo_Clear", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18}
};
inline HookSpec kHookCtryRebuildAtWar = {
    "Ctry_RebuildAtWar", 0, 14, 5,
    {0x48, 0x89, 0x74, 0x24, 0x20, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57}
};
inline HookSpec kHookCtryUpdateWarLists = {
    "Ctry_UpdateWarLists", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x20}
};
inline HookSpec kHookCtrySetOverlord = {
    "Ctry_SetOverlord", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x20, 0x48, 0x89, 0x54, 0x24, 0x10, 0x55, 0x56, 0x57, 0x41, 0x54}
};
inline HookSpec kHookCtryInit = {
    "Ctry_Init", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20}
};
inline HookSpec kHookCtryMonthlySerial = {
    "Ctry_MonthlySerial", 0, 15, 7,
    {0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x10, 0x44, 0x88, 0x40, 0x18, 0x48, 0x89, 0x48, 0x08}
};
inline HookSpec kHookGSInitSavegame = {
    "GS_InitSavegame", 0, 15, 5,
    {0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
inline HookSpec kHookProvSetFortMaint = {
    "Prov_SetFortMaint", 0, 16, 6,
    {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x0F, 0xB6, 0x81, 0xF4, 0x08, 0x00, 0x00, 0x48, 0x8B, 0xD9}
};
inline HookSpec kHookGovMechUiGuard = {
    "GovMechUI_Guard", 0, 15, 5,
    {0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
inline uintptr_t RVA_Str_GovMechBg = 0;
inline HookSpec kHookClimateWinter = {
    "Climate_UpdateWinter", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18}
};
inline HookSpec kHookProvPruneMods = {
    "Prov_PruneExpiredMods", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41}
};
inline HookSpec kProbeCtryUpdEstates = {
    "Probe_CtryUpdEstates", 0, 15, 5,
    {0x44, 0x88, 0x44, 0x24, 0x18, 0x88, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55}
};
inline HookSpec kProbeCtryTrdRouteClr = {
    "Probe_CtryTrdRouteClr", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x6C, 0x24, 0x20, 0x56, 0x57, 0x41, 0x56, 0x48}
};
inline HookSpec kProbeMonthRebelFac = {
    "Probe_MonthRebelFac", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};
inline HookSpec kProbeAiForeignMin = {
    "Probe_AiForeignMin", 0, 15, 7,
    {0x48, 0x8B, 0xC4, 0x48, 0x89, 0x50, 0x10, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55}
};
inline uintptr_t RVA_Fn_MsvcStrAssign        = 0;
inline HookSpec kHookMetaCond = {
    "Meta_ApplyCond", 0, 15, 5,
    {0x4C, 0x89, 0x44, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08}
};
inline HookSpec kHookMetaParam = {
    "Meta_ApplyParam", 0, 15, 5,
    {0x4C, 0x89, 0x4C, 0x24, 0x20, 0x4C, 0x89, 0x44, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10}
};

inline HookSpec kHookEventCanTrigger = {
    "EventCanTrigger", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18}
};

inline uintptr_t RVA_Fn_GetTopOverlord     = 0;
inline uintptr_t RVA_Fn_SameContOrDist     = 0;
inline uintptr_t RVA_Fn_GetTordesillas     = 0;
inline uintptr_t RVA_Fn_RkCheck2C6370      = 0;
inline uintptr_t RVA_Fn_AiCalcProvValOne   = 0;
inline uintptr_t RVA_Fn_AiParFor191F30     = 0;
inline uintptr_t RVA_Fn_AiCommitProvVal    = 0;
inline uintptr_t RVA_Fn_GovHarmCheck7B30D0 = 0;
inline uintptr_t RVA_Fn_CtryCheck40A790    = 0;
inline uintptr_t RVA_Fn_AiCheck099E40      = 0;
inline uintptr_t RVA_g_DlcFlag_187CE4      = 0;

inline uintptr_t RVA_RK_OuterLoopTop       = 0;
inline uintptr_t RVA_RK_OuterLoopResume    = 0;
inline uintptr_t RVA_RK_OuterLoopDone      = 0;
inline uintptr_t RVA_RK_OuterFastSite      = 0;
inline uintptr_t RVA_RK_OuterFallback      = 0;
inline uintptr_t RVA_RK_InnerLoopStart     = 0;
inline uintptr_t RVA_RK_InnerLoopResume    = 0;
inline uintptr_t RVA_RK_InnerLoopEnd       = 0;
inline uintptr_t RVA_RK_InnerLoopEndNext   = 0;
inline uintptr_t RVA_AI_HarmLoopStart      = 0;
inline uintptr_t RVA_AI_HarmLoopEnd        = 0;
inline uintptr_t RVA_RelLoop1_Start        = 0;
inline uintptr_t RVA_RelLoop1_Exit         = 0;
inline uintptr_t RVA_Fn_RelLoop1_A6BCF0    = 0;
inline uintptr_t RVA_Fn_RelLoop1_A6BEE0    = 0;
inline uintptr_t RVA_g_TagExcl0            = 0;
inline uintptr_t RVA_g_TagExcl1            = 0;
inline uintptr_t RVA_g_TagExcl2            = 0;
inline uintptr_t RVA_RelLoop2_Start        = 0;
inline uintptr_t RVA_RelLoop2_Resume       = 0;
inline uintptr_t RVA_RelLoop2_Exit         = 0;
inline uintptr_t RVA_Fn_RelLoop2_A67550    = 0;
inline uintptr_t RVA_Fn_RelLoop2_A70000    = 0;
inline uintptr_t RVA_WarRepLoop_Start      = 0;
inline uintptr_t RVA_WarRepLoop_Resume     = 0;
inline uintptr_t RVA_WarRepLoop_Exit       = 0;
inline uintptr_t RVA_LoopC2C6F_Start       = 0;
inline uintptr_t RVA_LoopC2C6F_Resume      = 0;
inline uintptr_t RVA_LoopC2C6F_Exit        = 0;
inline uintptr_t RVA_CalcMod_Clear1_Start  = 0;
inline uintptr_t RVA_CalcMod_Clear1_Resume = 0;
inline uintptr_t RVA_CalcMod_Clear1_Skip   = 0;
inline uintptr_t RVA_CalcMod_Clear2_Start  = 0;
inline uintptr_t RVA_CalcMod_Clear2_Resume = 0;
inline uintptr_t RVA_CalcMod_Clear2_Skip   = 0;
inline uintptr_t RVA_Fn_CalcMod_Dtor93AE10 = 0;
inline uintptr_t RVA_Fn_CalcMod_Ctor939EF0 = 0;

inline HookSpec kHookRefreshKnowledge = {
    "RefreshKnowledge", 0, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
inline HookSpec kHookUpdateTruce = {
    "CRel_UpdateTruce", 0, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
inline HookSpec kHookRelCheckA758C0 = {
    "CRel_CheckA758C0", 0, 16, 6,
    {0x40, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x80, 0x3D, 0x63, 0xA6, 0x8C, 0x01, 0x00, 0x48, 0x8B, 0xF9}
};
inline HookSpec kHookRelUndA6BCF0 = {
    "CRel_UndA6BCF0", 0, 16, 6,
    {0x40, 0x53, 0x48, 0x83, 0xEC, 0x40, 0x48, 0x8B, 0x19, 0x4C, 0x8B, 0xD9, 0x48, 0x8B, 0x51, 0x10}
};
inline HookSpec kHookCtryCheck35A470 = {
    "Ctry_Check35A470", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57}
};
inline HookSpec kHookEstateUpdatePriv = {
    "Estate_UpdPriv71E000", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08}
};
inline HookSpec kHookAiCalcProvVal = {
    "AI_CalcProvVal", 0, 15, 6,
    {0x40, 0x55, 0x48, 0x83, 0xEC, 0x50, 0x48, 0x8D, 0x6C, 0x24, 0x20, 0x48, 0x89, 0x5D, 0x48}
};
inline HookSpec kHookProvSetOwner = {
    "ProvSetOwner", 0, 14, 5,
    {0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57}
};
inline HookSpec kHookProvSetOwner2 = {
    "ProvSetOwner2", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};
inline HookSpec kHookProvSetOwner3 = {
    "ProvSetOwner3", 0, 14, 7,
    {0x40, 0x55, 0x56, 0x48, 0x83, 0xEC, 0x38, 0x48, 0x8B, 0x05, 0xFA, 0xC0, 0x91, 0x01}
};
inline HookSpec kHookProvSetReligion = {
    "ProvSetReligion", 0, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x55, 0x57, 0x41, 0x56}
};
inline HookSpec kHookProvAddCore = {
    "ProvAddCore", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x55, 0x56, 0x57, 0x41, 0x54}
};
inline HookSpec kHookProvRemCore = {
    "ProvRemCore", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x48, 0x89, 0x54, 0x24, 0x10}
};
inline HookSpec kHookProvXferClaim = {
    "ProvXferClaim", 0, 13, 5,
    {0x4C, 0x89, 0x44, 0x24, 0x18, 0x53, 0x55, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x20}
};
inline HookSpec kHookProvAddClaim = {
    "ProvAddClaim", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x55, 0x56, 0x57, 0x41, 0x54}
};
inline HookSpec kHookProvRemClaim = {
    "ProvRemClaim", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x48, 0x89, 0x54, 0x24, 0x10}
};

inline uintptr_t kCompoundEffFnRva = 0;
inline uintptr_t kCompoundEffSlots[8] = {0, 0, 0, 0, 0, 0, 0, 0};
inline uint8_t kGovNameLoopBytes[5] = {0xE8, 0x4B, 0x50, 0x48, 0x00};

inline HookSpec kHookDailyUpdate = {
    "DailyUpdate", 0, 15, 5,
    {0x48, 0x8B, 0xC4, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57}
};
inline HookSpec kHookDailySub = {
    "DailySub", 0, 15, 5,
    {0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
inline HookSpec kHookMonthlySub = {
    "MonthlySub", 0, 14, 5,
    {0x88, 0x54, 0x24, 0x10, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};

inline HookSpec kHookGetFromScope = {
    "GetFromScope", 0, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
inline HookSpec kHookGetVariable = {
    "GetVariable", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30}
};
inline HookSpec kHookSetVariable = {
    "SetVariable", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};
inline HookSpec kHookHasVariable = {
    "HasVariable", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x83, 0x7A, 0x18, 0x10}
};
inline HookSpec kHookProvReset = {
    "ProvReset", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48, 0x89, 0x7C, 0x24, 0x20}
};
inline HookSpec kHookCountryReset = {
    "CountryReset", 0, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
inline HookSpec kHookMapClear = {
    "MapClear_417110", 0, 14, 6,
    {0x40, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x83, 0x79, 0x10, 0x00, 0x48, 0x8B, 0xF1}
};
inline HookSpec kHookNativeMut1 = {
    "NativeMut_2385F0", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x56, 0x57, 0x41, 0x54}
};
inline HookSpec kHookNativeMut2 = {
    "NativeMut_963B10", 0, 15, 5,
    {0x48, 0x89, 0x4C, 0x24, 0x08, 0x53, 0x55, 0x56, 0x57, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57}
};
inline HookSpec kHookNativeMut3 = {
    "NativeMut_9CFDC0", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08}
};
inline HookSpec kHookNativeMut4 = {
    "NativeMut_9630C0", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48, 0x89, 0x7C, 0x24, 0x20}
};
inline HookSpec kHookChangeTags = {
    "ChangeTags", 0, 14, 5,
    {0x4C, 0x89, 0x44, 0x24, 0x18, 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57}
};

inline HookSpec kHookAndTrig = {
    "CAndTrigger", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20}
};

inline HookSpec kHookFlagsSet = {
    "CFlags_Set", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x44, 0x89, 0x44, 0x24, 0x18, 0x66, 0x89, 0x54, 0x24, 0x10}
};
inline HookSpec kHookFlagsClear = {
    "CFlags_Clear", 0, 15, 7,
    {0x4C, 0x8B, 0x51, 0x10, 0x4C, 0x8B, 0xC9, 0x48, 0x8B, 0x49, 0x18, 0x4D, 0x8B, 0xC2, 0x4C}
};
inline HookSpec kHookFlagsClearAll = {
    "CFlags_ClearAll", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x40}
};

inline HookSpec kHookCountryCalcMod = {
    "CountryCalcMod", 0, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
inline HookSpec kHookRecalcEstate = {
    "RecalcEstate", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x57, 0x48, 0x83, 0xEC, 0x20}
};
inline HookSpec kHookEstateIsValid = {
    "Estate_IsValid", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};
inline HookSpec kHookGovReformIsPotential = {
    "GovRef_IsPot", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};
inline HookSpec kHookGovReformIsValid = {
    "GovRef_IsValid", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};
inline uintptr_t RVA_Fn_CalcStrMaxFL     = 0;
inline uintptr_t RVA_Fn_CalcStrCur       = 0;
inline uintptr_t RVA_Const_RelStrBase    = 0;
inline uintptr_t RVA_Const_RelStrSubjWt  = 0;
inline uintptr_t RVA_Const_RelStrAllyWt  = 0;
inline uintptr_t RVA_Fn_DbgLoggerInst    = 0;
inline uintptr_t RVA_Fn_ProvModCalc36    = 0;
inline uintptr_t RVA_Fn_GetStaticMods    = 0;
inline uintptr_t RVA_Fn_StrTidy          = 0;
inline uintptr_t RVA_Fn_VecDtor08EAC0    = 0;
inline uintptr_t RVA_Fn_VecDtor094300    = 0;
inline uintptr_t RVA_Fn_VecDtor0943E0    = 0;
inline uintptr_t RVA_Fn_VecDtor094E60    = 0;
inline uintptr_t RVA_Tbl_ProvCalc36      = 0;
inline uintptr_t RVA_g_TagReb            = 0;
inline uintptr_t RVA_g_TagPir            = 0;
inline uintptr_t RVA_g_TagNat            = 0;
inline uintptr_t RVA_g_ModHookMgr        = 0;
inline uintptr_t RVA_Fn_OpNew            = 0;
inline uintptr_t RVA_Fn_CopyStaticMod    = 0;
inline uintptr_t RVA_Fn_CModAddScaled    = 0;
inline uintptr_t RVA_Fn_CModAddRef       = 0;
inline uintptr_t RVA_Fn_CModAddOwned     = 0;
inline uintptr_t RVA_Fn_CModScale        = 0;
inline uintptr_t RVA_Fn_SmallArrInsert   = 0;
inline uintptr_t RVA_Fn_SmallArrResize   = 0;
inline uintptr_t RVA_Fn_VecStrClear      = 0;
inline uintptr_t RVA_Fn_VecStrAssign     = 0;
inline uintptr_t RVA_Fn_VecU32Reserve    = 0;
inline HookSpec kHookCopyStaticModAssign = {
    "CopyStaticModAssign", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xDA, 0x48, 0x8B, 0xF9}
};
inline HookSpec kHookValidateReforms = {
    "ValidateReforms", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x44, 0x88, 0x4C, 0x24, 0x20, 0x44, 0x88, 0x44, 0x24, 0x18, 0x48}
};
inline HookSpec kHookDiploActionCond = {
    "DiploActionCond", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};
inline HookSpec kHookNewDiploVisible = {
    "NewDiploVisible", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};
inline HookSpec kHookNewDiploAllowed = {
    "NewDiploAllowed", 0, 15, 5,
    {0x4C, 0x89, 0x4C, 0x24, 0x20, 0x55, 0x53, 0x56, 0x57, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57}
};
inline HookSpec kHookNewDiploAIWill = {
    "NewDiploAIWill", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};
inline uintptr_t RVA_Fn_DisasterDbInst   = 0;
inline uintptr_t RVA_Fn_RngSeed14C7420   = 0;
inline uintptr_t RVA_Str_CountryCpp      = 0;
inline uintptr_t RVA_Str_ProgressSuf     = 0;
inline uintptr_t RVA_Fn_StartDisaster    = 0;
inline uintptr_t RVA_Fn_FireOnEnd943D00  = 0;
inline uintptr_t RVA_g_FireOnEndMgr      = 0;
inline uintptr_t RVA_Fn_StrCtorCStr      = 0;
inline uintptr_t RVA_Fn_StrAppend        = 0;
inline uintptr_t RVA_Fn_SetVarD7C450     = 0;
inline HookSpec kHookMonProg3E0C30 = {
    "Mon_Progress", 0, 16, 5,
    {0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0xAC}
};
inline HookSpec kHookCtryMod34D160 = {
    "CtryMod_34D160", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x55, 0x56, 0x57, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x50}
};
inline HookSpec kHookCtryMod34DEA0 = {
    "CtryMod_34DEA0", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x55, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x48, 0x8B, 0xF9}
};
inline HookSpec kHookCtryMod2E1670 = {
    "CtryMod_2E1670", 0, 17, 5,
    {0x40, 0x53, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x28}
};
inline uintptr_t RVA_Vtbl_TrigHasInstitution = 0;
inline uintptr_t RVA_Fn_TrigHasInstitution   = 0;
inline HookSpec kHookMercCanHire = {
    "MercCanHire", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48, 0x89, 0x7C, 0x24, 0x20}
};
inline HookSpec kHookAddAvailMercs = {
    "AddAvailMercs", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57}
};
inline uintptr_t RVA_Fn_DiploTrigGetTag      = 0;
inline uintptr_t RVA_Vtbl_TrigAnyOwnedProv   = 0;
inline uintptr_t RVA_Vtbl_TrigTechLevel      = 0;
inline uintptr_t RVA_Vtbl_TrigIsRnw          = 0;
inline uintptr_t RVA_Vtbl_TrigIsFemale       = 0;
inline uintptr_t RVA_Vtbl_TrigHasConsort     = 0;
inline uintptr_t RVA_Vtbl_TrigSubjHolds      = 0;
inline uintptr_t RVA_Vtbl_TrigWarWith        = 0;
inline uintptr_t RVA_Vtbl_TrigDefWarWith     = 0;
inline uintptr_t RVA_Vtbl_TrigOffWarWith     = 0;
inline uintptr_t RVA_Vtbl_TrigAllianceWith   = 0;
inline uintptr_t RVA_Vtbl_TrigIsRevTarget    = 0;
inline uintptr_t RVA_Vtbl_TrigControlledBy   = 0;
inline uintptr_t RVA_Vtbl_TrigGreatPowerRank = 0;
inline VTableHookSpec kVHookAnyCountryTrig      = { "VT_AnyCountry",     0, 0 };
inline VTableHookSpec kVHookAnyKnownCountryTrig = { "VT_AnyKnownCtry",   0, 0 };

using eng::fixed::FixedAdd;
using eng::fixed::FixedSub;
using eng::fixed::FixedMul;
using eng::fixed::FixedDiv;
using eng::fixed::FixedRound;
using eng::fixed::FixedMod;
using eng::fixed::FixedSqrt;

struct DecodedDate {
    int year;
    int month;
    int day;
};

inline uintptr_t RVA_Vtbl_EventScope      = 0;
inline uintptr_t RVA_g_GlobalMap          = 0;
inline uintptr_t RVA_g_RebelCfg           = 0;
inline uintptr_t RVA_g_ProfEnabled        = 0;
inline uintptr_t RVA_g_ProfDisabled       = 0;
inline uintptr_t RVA_g_IdeaTechDiscount   = 0;
inline uintptr_t RVA_g_EstateHappyThresh  = 0;
inline uintptr_t RVA_g_EstateNeutralThr   = 0;
inline uintptr_t RVA_g_ProfMinLow         = 0;
inline uintptr_t RVA_g_ProfMaxLow         = 0;
inline uintptr_t RVA_g_ProfMinHi          = 0;
inline uintptr_t RVA_g_ProfMaxHi          = 0;

inline uintptr_t RVA_Fn_GetInfScale       = 0;
inline uintptr_t RVA_Fn_ScopeRootCtor     = 0;
inline uintptr_t RVA_Fn_GetInf            = 0;
inline uintptr_t RVA_Fn_IsModHidden       = 0;
inline uintptr_t RVA_Fn_CModAssign        = 0;
inline uintptr_t RVA_Fn_AgendaName        = 0;
inline uintptr_t RVA_Fn_CModSetName       = 0;
inline uintptr_t RVA_Fn_IsModDlcDis       = 0;
inline uintptr_t RVA_Fn_GetTradeGoodDb    = 0;
inline uintptr_t RVA_Fn_TradeGoodChk      = 0;
inline uintptr_t RVA_Fn_GetProfMgr        = 0;
inline uintptr_t RVA_Fn_GetTechMgr        = 0;
inline uintptr_t RVA_Fn_GetDateYear       = 0;

inline uintptr_t RVA_Fn_IsOverseas        = 0;
inline uintptr_t RVA_Fn_GetSubjectType    = 0;
inline uintptr_t RVA_Fn_BorderPreSync     = 0;
inline uintptr_t RVA_Fn_SetBorderDist     = 0;
inline uintptr_t RVA_Fn_ResolveRebel      = 0;
inline uintptr_t RVA_Fn_ProvGetUnrest     = 0;

inline uintptr_t RVA_Fn_TrigGovRef        = 0;
inline uintptr_t RVA_Fn_TrigGovAttr       = 0;
inline uintptr_t RVA_Fn_TrigGovAttrBool   = 0;
inline uintptr_t RVA_Fn_TrigGovFlag       = 0;
inline uintptr_t RVA_Fn_TrigOverlordB     = 0;
inline uintptr_t RVA_Fn_TrigCtryInt       = 0;
inline uintptr_t RVA_Fn_TrigProvPtr       = 0;
inline uintptr_t RVA_Fn_TrigIsYear        = 0;
inline uintptr_t RVA_Fn_TrigAi            = 0;
inline uintptr_t RVA_Fn_TrigIsAtWar       = 0;
inline uintptr_t RVA_Fn_TrigIsSubj        = 0;
inline uintptr_t RVA_Fn_TrigHasGlobFlag   = 0;
inline uintptr_t RVA_Fn_TrigReligTol      = 0;
inline uintptr_t RVA_Fn_TrigIsCapital     = 0;
inline uintptr_t RVA_Fn_TrigIsCityRaw     = 0;
inline uintptr_t RVA_Fn_TrigIsColony      = 0;
inline uintptr_t RVA_Fn_TrigProv958Bit6   = 0;
inline uintptr_t RVA_Fn_TrigProvBit3      = 0;
inline uintptr_t RVA_Fn_TrigProvPtr550    = 0;
inline uintptr_t RVA_Fn_TrigProvPtr388    = 0;
inline uintptr_t RVA_Fn_TrigHasBuilding   = 0;
inline uintptr_t RVA_Fn_TrigProvId        = 0;
inline uintptr_t RVA_Fn_TrigExistsTag     = 0;
inline uintptr_t RVA_Fn_TrigInstProg      = 0;
inline uintptr_t RVA_Fn_TrigHadPFlag      = 0;
inline uintptr_t RVA_Fn_TrigArea          = 0;
inline uintptr_t RVA_Fn_TrigNumOfCities   = 0;
inline uintptr_t RVA_Fn_TrigHasAnyDis     = 0;
inline uintptr_t RVA_Fn_TrigIsEoC         = 0;
inline uintptr_t RVA_Fn_TrigCurrentAge    = 0;
inline uintptr_t RVA_Fn_TrigContinent     = 0;
inline uintptr_t RVA_Fn_TrigIsMonth       = 0;
inline uintptr_t RVA_Fn_LookupContinent   = 0;
inline uintptr_t RVA_Fn_CModGetVal        = 0;
inline uintptr_t RVA_Fn_ExportLiteral     = 0;
inline uintptr_t RVA_Fn_ExportProvMap     = 0;
inline uintptr_t RVA_Fn_ExportCtryMap     = 0;

inline uintptr_t RVA_Vtbl_TrigNumOfCities = 0;
inline uintptr_t RVA_Vtbl_TrigHasAnyDis   = 0;
inline uintptr_t RVA_Vtbl_TrigIsEoC       = 0;
inline uintptr_t RVA_Vtbl_TrigCurrentAge  = 0;
inline uintptr_t RVA_Vtbl_TrigContinent   = 0;
inline uintptr_t RVA_Vtbl_TrigIsMonth     = 0;
inline uintptr_t RVA_Vtbl_ChangeBaseDev   = 0;
inline uintptr_t RVA_Vtbl_EveryCountry    = 0;

inline VTableHookSpec kVHookChangeBaseDevEff = { "VT_ChangeBaseDev",  0, 0 };
inline VTableHookSpec kVHookEveryCountryEff  = { "VT_EveryCountry",   0, 0 };

inline HookSpec kHookUpdateTriggeredMods = {
    "Ctry_UpdTrigMods", 0, 14, 5,
    {0x88, 0x54, 0x24, 0x10, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
inline HookSpec kHookCTrigModEval = {
    "CTrigMod_Eval", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};
inline HookSpec kHookGetLoyaltyEquil = {
    "Estate_GetLoyEquil", 0, 15, 7,
    {0x48, 0x8B, 0xC4, 0x4C, 0x89, 0x48, 0x20, 0x4C, 0x89, 0x40, 0x18, 0x48, 0x89, 0x50, 0x10}
};
inline HookSpec kHookDiploAddActive = {
    "Diplo_AddActive", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x44, 0x88, 0x44, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41, 0x56}
};

inline uintptr_t RVA_Fn_LexerGetNextToken = 0;
inline uintptr_t RVA_g_CrtHeap            = 0;
inline uintptr_t RVA_Iat_HeapFree         = 0;
inline uintptr_t RVA_Iat_HeapAlloc        = 0;
inline uintptr_t RVA_Iat_HeapReAlloc      = 0;
inline uintptr_t RVA_Iat_HeapSize         = 0;

inline uintptr_t RVA_Fn_GfxDX9_Present    = 0;
inline uintptr_t RVA_Fn_GfxDX9_CreateCtx  = 0;
inline uintptr_t RVA_Fn_GfxDX9_Reset      = 0;
inline uintptr_t RVA_Fn_GfxDX9_SetScissor = 0;
inline uintptr_t RVA_Fn_GfxDX9_SetIB      = 0;
inline uintptr_t RVA_Fn_GfxDX9_SetVB      = 0;
inline uintptr_t RVA_Fn_GfxDX9_SetConst   = 0;
inline uintptr_t RVA_Fn_GfxDX9_SetTex     = 0;

inline uintptr_t RVA_g_Dlc_A64            = 0;
inline uintptr_t RVA_g_Dlc_A62            = 0;
inline uintptr_t RVA_g_Dlc_A63            = 0;
inline uintptr_t RVA_g_Dlc_A65            = 0;
inline uintptr_t RVA_g_Dlc_A66            = 0;
inline uintptr_t RVA_g_Dlc_A68            = 0;
inline uintptr_t RVA_g_Dlc_A67            = 0;
inline uintptr_t RVA_g_Dlc_A69            = 0;
inline uintptr_t RVA_g_Dlc_A6A            = 0;
inline uintptr_t RVA_g_Dlc_A6C            = 0;
inline uintptr_t RVA_g_Dlc_A6B            = 0;

inline uintptr_t RVA_Fn_TrigAlways        = 0;
inline uintptr_t RVA_Fn_CalcModSlot7      = 0;
inline uintptr_t RVA_Fn_GetTrigModMgr     = 0;
inline uintptr_t RVA_Vtbl_TrigMissionComp = 0;
inline uintptr_t RVA_Fn_TrigMissionComp   = 0;

inline size_t OFF_Idler_PopupCount      = 0x88;
inline size_t OFF_Idler_DialogCount     = 0xA0;
inline size_t OFF_Idler_DeltaTime       = 0x310;
inline size_t OFF_Idler_App             = 0x330;
inline size_t OFF_Idler_PopupMgr        = 0x418;
inline size_t OFF_Idler_PendingAutoSave = 0x588;
inline size_t OFF_Idler_PendingSaveSync = 0x589;
inline size_t OFF_Idler_GfxContext      = 0x11C0;
inline size_t OFF_Idler_LobbyChat       = 0x12E0;
inline size_t OFF_Idler_MenuConsole     = 0x12F0;
inline size_t OFF_Idler_ShownEventsBeg  = 0x19F8;

inline uintptr_t RVA_Fn_GameStateUpdate = 0;
inline uintptr_t RVA_Fn_HasBlockingPop  = 0;
inline HookSpec kHookInGameIdle = {
    "InGameIdle", 0, 14, 6,
    {0x48, 0x8B, 0xC4, 0x88, 0x50, 0x10, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55}
};
inline HookSpec kHookAlertMgrUpdate = {
    "AlertMgrUpdate", 0, 15, 5,
    {0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
inline HookSpec kHookTopBarUpdate = {
    "TopBarUpdate", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41}
};
inline HookSpec kHookHREStripUpdate = {
    "HREStripUpdate", 0, 16, 5,
    {0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0x6C}
};
inline HookSpec kHookUpdateSession = {
    "UpdateSession", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xF9, 0x48, 0x8B, 0x81}
};

inline uintptr_t RVA_Fn_DailyTbb1Dlc    = 0;
inline uintptr_t RVA_Fn_ProvCalcTradePw = 0;
inline uintptr_t RVA_MonSub_PostLoopN2  = 0;
inline uintptr_t RVA_MonSub_PostLoopEnd = 0;
inline HookSpec kHookDailyTbb1 = {
    "DailyTbb1_SpyFavors", 0, 9, 6,
    {0x40, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x48, 0x8B, 0xF9}
};
inline HookSpec kHookDailyProvTbb2 = {
    "DailyProvTbb2_Coastal", 0, 16, 6,
    {0x40, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x49, 0x8B, 0x38, 0x48, 0x8B, 0x47, 0x28, 0xF6, 0x80, 0x28}
};
inline HookSpec kHookProvCalcS12 = {
    "ProvCalcS12_Monuments", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x20}
};
inline HookSpec kHookProvCalcS15 = {
    "ProvCalcS15_DevManp", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x55, 0x57, 0x41, 0x54, 0x41, 0x56}
};
inline HookSpec kHookProvCalcS21 = {
    "ProvCalcS21_Autonomy", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x6C, 0x24, 0x20, 0x56, 0x41, 0x56, 0x41, 0x57, 0x48}
};
inline HookSpec kHookProvCalcS22 = {
    "ProvCalcS22_TradeMRTC", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x20, 0x55, 0x57, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x29}
};
inline HookSpec kHookProvUpdTradePow = {
    "ProvUpdTradePower", 0, 16, 6,
    {0x40, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x33, 0xC0, 0x4C, 0x8D, 0x4C, 0x24, 0x50, 0x89, 0x44, 0x24}
};
inline HookSpec kHookDailyProvTbb1 = {
    "DailyProvTbb1_MTTH", 0, 16, 5,
    {0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54}
};

inline uintptr_t RVA_AppRun_SetAffinityCall = 0;
inline uintptr_t RVA_g_ThreadPoolMain       = 0;
inline uintptr_t RVA_g_ThreadPoolLowPrio    = 0;
inline HookSpec kHookThreadPoolInit = {
    "ThreadPool_Init", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57}
};
inline HookSpec kHookThreadPoolWorker = {
    "ThreadPool_WorkerEntry", 0, 9, 6,
    {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9}
};
inline HookSpec kHookParallelFor = {
    "ParallelFor_1798A0", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x89, 0x54, 0x24, 0x10, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55}
};
inline HookSpec kHookParallelWait2 = {
    "ParallelWait2_179E90", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x20, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x48, 0x8B, 0xF9, 0x48, 0x83, 0xC1}
};

inline uintptr_t RVA_Fn_NakamaSendInt     = 0;
inline uintptr_t RVA_Fn_ReaderMacro       = 0;
inline uintptr_t RVA_Fn_Base64Decode      = 0;
inline uintptr_t RVA_Fn_VecCharInsert     = 0;
inline uintptr_t RVA_Fn_WriterWriteKey    = 0;
inline uintptr_t RVA_Fn_WriterOpenBrace   = 0;
inline uintptr_t RVA_Fn_WriterCloseBrace  = 0;
inline uintptr_t RVA_Fn_WriterWriteString = 0;
inline HookSpec kHookLargeFileDtor = {
    "LargeFile_Dtor", 0, 6, 6,
    {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20}
};
inline HookSpec kHookLargeFileStart = {
    "LargeFile_StartTransfer", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x6C, 0x24, 0x20, 0x48, 0x89, 0x54, 0x24, 0x10}
};
inline HookSpec kHookLargeFileAccept = {
    "LargeFile_AcceptChunk", 0, 16, 7,
    {0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x18, 0x48, 0x89, 0x50, 0x10, 0x55, 0x56, 0x57, 0x41, 0x56}
};
inline HookSpec kHookLargeFileSendNext = {
    "LargeFile_SendNextChunk", 0, 13, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x55, 0x56, 0x57, 0x48, 0x8D, 0x6C, 0x24, 0xB0}
};
inline HookSpec kHookLargeFileUpdate = {
    "LargeFile_Update", 0, 15, 7,
    {0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x10, 0x48, 0x89, 0x70, 0x18, 0x48, 0x89, 0x78, 0x20}
};
inline HookSpec kHookNakamaSend = {
    "NakamaNet_Send", 0, 8, 8,
    {0x48, 0x83, 0xEC, 0x38, 0x83, 0x79, 0x24, 0x00}
};
inline HookSpec kHookReaderReadBlob = {
    "Reader_ReadBlob", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48, 0x89, 0x7C, 0x24, 0x20}
};
inline HookSpec kHookWriterWriteBlob = {
    "Writer_WriteBlob", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};

inline uintptr_t RVA_g_ModDefTable           = 0;
inline uintptr_t RVA_Vtbl_CountryModExpPred  = 0;
inline uintptr_t RVA_Defines_BaseTrust       = 0;
inline uintptr_t RVA_Fn_DiploHasDep          = 0;
inline HookSpec kHookBookmarkDiploExec = {
    "BookmarkDiplo_Exec", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20}
};
inline HookSpec kHookCModAdd = {
    "CModifier_Add", 0, 15, 8,
    {0x40, 0x55, 0x41, 0x55, 0x48, 0x83, 0xEC, 0x48, 0x4C, 0x63, 0x4A, 0x64, 0x45, 0x33, 0xC0}
};
inline HookSpec kHookCModGetVal = {
    "CModifier_GetVal", 0, 16, 6,
    {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x80, 0x79, 0x10, 0x00, 0x48, 0x8B, 0xDA, 0x4C, 0x8B, 0xD9}
};
inline HookSpec kHookMt19937Next = {
    "MT19937_Next", 0, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x8B, 0x91, 0xC0, 0x09, 0x00, 0x00, 0x48, 0x8B, 0xD9}
};
inline HookSpec kHookIsTradeNodeDownstream = {
    "IsTradeNodeDownstream", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18}
};
inline HookSpec kHookCtryRemoveTimedMods = {
    "Ctry_RemoveTimedMods", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x55, 0x56, 0x57, 0x41, 0x54}
};
inline HookSpec kHookUpdateTrust = {
    "Ctry_UpdateTrust", 0, 15, 5,
    {0x48, 0x89, 0x54, 0x24, 0x10, 0x53, 0x55, 0x56, 0x57, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57}
};
inline HookSpec kHookOpinionProvOwn = {
    "Opinion_ProvListOwn", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x8B, 0x02, 0x49, 0x8B, 0xD8, 0x48, 0x8B, 0xF9}
};
inline HookSpec kHookOpinionProvSubj = {
    "Opinion_ProvListSubj", 0, 16, 7,
    {0x40, 0x56, 0x41, 0x56, 0x48, 0x8B, 0x02, 0x4D, 0x8B, 0xD1, 0x49, 0x8B, 0xF0, 0x4C, 0x8B, 0xF1}
};

inline uintptr_t RVA_Fn_GetToleranceImpl  = 0;
inline uintptr_t RVA_Vtbl_CModInnerArr    = 0;
inline uintptr_t RVA_Vtbl_CModMain        = 0;
inline uintptr_t RVA_g_GovDlcTableStart   = 0;
inline uintptr_t RVA_g_GovDlcTableEnd     = 0;
inline HookSpec kHookGetToleranceOfReligion = {
    "Ctry_GetToleranceRelig", 0, 16, 5,
    {0x4C, 0x89, 0x4C, 0x24, 0x20, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55}
};
inline HookSpec kHookGovHasReformAttr = {
    "Gov_HasReformAttr", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x89, 0x54, 0x24, 0x10, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55}
};
inline HookSpec kHookFindStaticModifier = {
    "ModDB_FindStaticMod", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x83, 0x7A, 0x18, 0x10, 0x48}
};
inline uintptr_t RVA_g_MapDatabase        = 0;
inline HookSpec kHookSuperRegionTrig = {
    "Trig_SuperRegion", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18, 0x55}
};
inline HookSpec kHookIsInSameFederation = {
    "Ctry_IsInSameFed", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41}
};

inline uintptr_t RVA_Fn_VecPushPtr        = 0;
inline uintptr_t RVA_Fn_OpNewArr          = 0;
inline uintptr_t RVA_Fn_FindRegion        = 0;
inline uintptr_t RVA_Vtbl_TrigRegion      = 0;
inline uintptr_t RVA_Vtbl_TrigProvGroup   = 0;
inline uintptr_t RVA_Vtbl_TrigSuperRegion = 0;
inline VTableHookSpec kVHookAllProvCount  = {"CAllProvCount", 0, 0};
inline HookSpec kHookAreaTrig = {
    "Trig_Area", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};
inline HookSpec kHookRegionTrig = {
    "Trig_Region", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48, 0x89, 0x7C, 0x24, 0x20, 0x55}
};
inline HookSpec kHookProvGroupTrig = {
    "Trig_ProvGroup", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18}
};
inline HookSpec kHookCalcBaseWarScore = {
    "Prov_CalcBaseWarScore", 0, 16, 5,
    {0x44, 0x88, 0x44, 0x24, 0x18, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41}
};
inline HookSpec kHookIsWithinAdjDepth = {
    "Prov_IsWithinAdjDepth", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57}
};
inline HookSpec kHookCalcAiProvWeight = {
    "Prov_CalcAiProvWeight", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x20}
};

inline uintptr_t RVA_Fn_GetRangeBase         = 0;
inline uintptr_t RVA_Fn_RangeMinDist         = 0;
inline uintptr_t RVA_Fn_ProvDist             = 0;
inline uintptr_t RVA_Fn_MapLine              = 0;
inline uintptr_t RVA_Fn_RangeBonus           = 0;
inline uintptr_t RVA_Fn_RelatedBonus         = 0;
inline uintptr_t RVA_Fn_PortRange            = 0;
inline uintptr_t RVA_g_RangeBonusVal         = 0;

inline HookSpec kHookIsProvInRange = {
    "Ctry_IsProvInRange", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x57, 0x48, 0x83, 0xEC, 0x30}
};
inline HookSpec kHookUpdatePortTable = {
    "Ctry_UpdatePortTable", 0, 18, 5,
    {0x4C, 0x8B, 0xDC, 0x53, 0x55, 0x56, 0x57, 0x41, 0x56, 0x41, 0x57, 0x48, 0x81, 0xEC, 0x98, 0x00, 0x00, 0x00}
};
inline HookSpec kHookAiArmySearch = {
    "AI_ArmySearch", 0, 14, 5,
    {0x4C, 0x89, 0x4C, 0x24, 0x20, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08}
};
inline HookSpec kHookUnitPathSearch = {
    "Unit_PathSearch", 0, 15, 5,
    {0x4C, 0x89, 0x4C, 0x24, 0x20, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08}
};
inline HookSpec kHookUnitNeighbourMoves = {
    "Unit_NeighbourMoves", 0, 14, 5,
    {0x44, 0x88, 0x4C, 0x24, 0x20, 0x48, 0x89, 0x54, 0x24, 0x10, 0x55, 0x53, 0x41, 0x54}
};
inline HookSpec kHookArmyHasMod = {
    "CArmy_HasModifier", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x4C, 0x89, 0x4C, 0x24, 0x20}
};
inline HookSpec kHookArmyGetModVal = {
    "CArmy_GetModifierVal", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x44, 0x88, 0x4C, 0x24, 0x20, 0x55, 0x56, 0x57, 0x41, 0x54}
};
inline HookSpec kHookRoughTravel = {
    "Unit_RoughTravel", 0, 15, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x8B, 0x05, 0xCC, 0x3A, 0x9D, 0x01, 0x48, 0x8B, 0xD9}
};
inline HookSpec kHookEtsTableLookup = {
    "Tbb_EtsTableLookup", 0, 15, 6,
    {0x40, 0x53, 0x55, 0x57, 0x41, 0x54, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x30, 0x4C, 0x8B, 0xF1}
};
inline HookSpec kHookCtryGetCachedMods = {
    "Ctry_GetCachedMods", 0, 16, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18, 0x55, 0x48, 0x8D, 0x6C, 0x24, 0xB0}
};
inline HookSpec kHookProvAddTempMod = {
    "Prov_AddTempMod", 0, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x56, 0x57, 0x41, 0x54}
};
inline HookSpec kHookProvReadMember = {
    "Prov_ReadMember", 0, 14, 5,
    {0x48, 0x89, 0x5C, 0x24, 0x08, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56}
};
inline HookSpec kHookChecksumTaskInvoke = {
    "Startup_ChecksumInvoke", 0, 18, 6,
    {0x40, 0x53, 0x48, 0x83, 0xEC, 0x60, 0x48, 0x8B, 0xD9, 0x48, 0xC7, 0x44, 0x24, 0x40, 0x00, 0x00, 0x00, 0x00}
};
inline HookSpec kHookDatabaseLoad = {
    "Startup_DatabaseLoad", 0, 17, 6,
    {0x40, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0xB8, 0xF0, 0xF5, 0x00, 0x00}
};
inline HookSpec kHookMenuChecksumPoll = {
    "Startup_MenuChecksumPoll", 0, 16, 6,
    {0x40, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x81, 0x30, 0x04, 0x00, 0x00, 0x48, 0x8B, 0xF9}
};

inline HookSpec  kHookCalcLibertyDesire = {"Ctry_CalcLibertyDesire", 0, 0, 0, {}};
inline HookSpec  kHookAiFmAddAction     = {"AiFm_AddOrUpdAction",    0, 0, 0, {}};
inline HookSpec  kHookWarCalcWarScore   = {"CWar_CalcWarScore",      0, 0, 0, {}};
inline HookSpec  kHookCalcStrMaxFL      = {"Ctry_CalcStrMaxFL",      0, 0, 0, {}};
inline HookSpec  kHookIsProvInCoreRange = {"Ctry_IsProvInCoreRange", 0, 0, 0, {}};
inline uintptr_t RVA_Fn_AiFmIsOngoing   = 0;
inline uintptr_t RVA_g_AiFmMinActScore  = 0;

inline uintptr_t      RVA_Vtbl_TrigAbsolutism = 0;
inline uintptr_t      RVA_Vtbl_TrigLightShip  = 0;
inline uintptr_t      RVA_Vtbl_TrigHeavyShip  = 0;
inline uintptr_t      RVA_Vtbl_SetCtryFlagEff = 0;
inline uintptr_t      RVA_Vtbl_ClrCtryFlagEff = 0;
inline VTableHookSpec kVHookSetCtryFlagEff    = {"SetCtryFlagEff", 0, 0};
inline VTableHookSpec kVHookClrCtryFlagEff    = {"ClrCtryFlagEff", 0, 0};

inline uintptr_t RVA_Vtbl_TrigFormerColonial = 0;
inline uintptr_t RVA_Vtbl_TrigIsIsland       = 0;
inline uintptr_t RVA_Vtbl_TrigNumOfLoans     = 0;
inline uintptr_t RVA_Vtbl_TrigGovRank        = 0;
inline uintptr_t RVA_Vtbl_TrigNormalHist     = 0;
inline uintptr_t RVA_Vtbl_TrigIsReligEnabled = 0;
inline uintptr_t RVA_Vtbl_TrigUsesDoom       = 0;
inline uintptr_t RVA_Fn_CtryUsesDoom         = 0;
inline uintptr_t RVA_g_EstateDb              = 0;

inline uintptr_t RVA_Vtbl_TrigSameTradeNode   = 0;
inline uintptr_t RVA_Vtbl_TrigHasOwnerAccCult = 0;
inline uintptr_t RVA_Vtbl_TrigIsPartOfHRE     = 0;

inline uintptr_t RVA_Vtbl_TrigOwnerCulture    = 0;
inline uintptr_t RVA_Vtbl_TrigIsRevolutionary = 0;

inline HookSpec  kHookGetMonthlyPowerUpkeep   = {"Ctry_GetMonthlyPowerUpkeep", 0, 0, 0, {}};
inline uintptr_t RVA_Fn_PowerUpkeepBase       = 0;
inline uintptr_t RVA_Fn_GetMaxFreeDipLeaders  = 0;
inline uintptr_t RVA_Fn_CModHasMod            = 0;
inline uintptr_t RVA_g_LeaderUpkeepCost       = 0;

inline HookSpec  kHookUpdateTotalDev          = {"Ctry_UpdateTotalDev",        0, 0, 0, {}};
inline uintptr_t RVA_Fn_UpdTotDev_Check       = 0;
inline uintptr_t RVA_Fn_CalcTotalDev          = 0;
inline uintptr_t RVA_g_DevCapVal              = 0;
inline uintptr_t RVA_Fn_UpdTotDev_E2C         = 0;
inline uintptr_t RVA_Fn_UpdTotDev_E34         = 0;
inline uintptr_t RVA_g_E34Min                 = 0;
inline uintptr_t RVA_g_E34Max                 = 0;
inline HookSpec  kHookRkDevMod93F2A0          = {"Ctry_RkDevMod93F2A0",        0, 0, 0, {}};

inline HookSpec  kHookUpdatePowerProjection   = {"Ctry_UpdatePowerProjection", 0, 0, 0, {}};
inline uintptr_t RVA_Vtbl_TrigNonSovSubjHolds = 0;

inline HookSpec  kHookCountryCheckRandomEvents = {"Ctry_CheckRandomEvents",    0, 0, 0, {}};
inline uintptr_t RVA_Fn_DateGetDayOfYear       = 0;
inline HookSpec  kHookCtryAddModList1F0        = {"Ctry_AddModList1F0",        0, 0, 0, {}};
inline uintptr_t RVA_Vtbl_TrigIsHomeOwnerArea  = 0;
inline uintptr_t RVA_Vtbl_TrigIsCore           = 0;
inline uintptr_t RVA_Vtbl_TrigDevelopment      = 0;
inline uintptr_t RVA_Vtbl_TrigHasOpinion       = 0;
inline uintptr_t RVA_Fn_TokenToStr             = 0;
inline HookSpec  kHookUpdateCoalitionTargets   = {"Ctry_UpdateCoalitionTgts",  0, 0, 0, {}};
inline uintptr_t RVA_Fn_CoalitionFallback      = 0;
inline uintptr_t RVA_Fn_CoalitionPushPtr       = 0;
inline HookSpec  kHookCalcDiploRelSlots        = {"Ctry_CalcDiploRelSlots",    0, 0, 0, {}};
inline uintptr_t RVA_Fn_CountsTowardsRelLimit  = 0;
inline HookSpec  kHookUpdateActiveCountries    = {"GS_UpdateActiveCountries",  0, 0, 0, {}};
inline HookSpec  kHookAiBuildBuildings         = {"Ai_BuildBuildings",         0, 0, 0, {}};
inline HookSpec  kHookCountProvBuildings       = {"Prov_CountBuildings",       0, 0, 0, {}};
inline uintptr_t RVA_Fn_CListPushTag           = 0;
inline HookSpec  kHookProvCalcS26              = {"Prov_CalcS26",              0, 0, 0, {}};
inline HookSpec  kHookProvCalcS33              = {"Prov_CalcS33",              0, 0, 0, {}};
inline uintptr_t RVA_Fn_S33_A07320             = 0;

inline HookSpec       kHookSetArmyTradition       = {"Ctry_SetArmyTradition",   0, 0, 0, {}};
inline HookSpec       kHookSetNavyTradition       = {"Ctry_SetNavyTradition",   0, 0, 0, {}};
inline uintptr_t      RVA_CtryDailyUpd_FlushSite  = 0;
inline uintptr_t      RVA_CtryDailyUpd_FlushRes   = 0;
inline uintptr_t      RVA_CtryDailyUpd_ReasonStr  = 0;
inline uintptr_t      RVA_Fn_CtryCachedDataUpd    = 0;
inline uint32_t       OFF_Ctry_RKDirty            = 0;
inline uint32_t       OFF_Ctry_RKReason           = 0;
inline uint32_t       OFF_Ctry_CachedData         = 0;
inline uint32_t       OFF_StaticMods_ArmyTrad     = 0;
inline uint32_t       OFF_StaticMods_NavyTrad     = 0;

inline uintptr_t      RVA_RK_BorderDivStart       = 0;
inline uintptr_t      RVA_RK_BorderDivExit        = 0;
inline uintptr_t      RVA_RK_Zero1C38Start        = 0;
inline uintptr_t      RVA_RK_Zero1C38Exit         = 0;
inline uintptr_t      RVA_RK_Zero2060Start        = 0;
inline uintptr_t      RVA_RK_Zero2060Exit         = 0;
inline HookSpec       kHookAddBorderProv          = {"Ctry_AddBorderProv",      0, 0, 0, {}};

inline uintptr_t      RVA_Fn_EffResolveEventTgt   = 0;
inline uintptr_t      RVA_g_EventTgtNames         = 0;
inline uintptr_t      RVA_g_EventTgtEmptyStr      = 0;

inline uintptr_t      RVA_Vtbl_SaveEventTgtEff    = 0;
inline uintptr_t      RVA_Fn_SaveEventTgtScope    = 0;

inline uintptr_t      RVA_Vtbl_RemBuildingEff     = 0;
inline VTableHookSpec kVHookRemBuildingEff        = {"RemBuildingEff",          0, 0};
inline HookSpec       kHookRelHasAlliance         = {"CRel_HasAlliance",        0, 0, 0, {}};
inline HookSpec       kHookDiploMonAgreements     = {"CDiplo_MonAgreements",    0, 0, 0, {}};
inline uintptr_t      RVA_Fn_TrigIsPartOfHRE      = 0;
inline uintptr_t      RVA_Fn_TrigCulture          = 0;
inline HookSpec       kHookGovAttr7B1A80          = {"CGov_HasAttr7B1A80",      0, 0, 0, {}};

inline VTableHookSpec kVHookSelectEventOpt        = {"SelectEventOpt_Exec",     0, 0};
inline uintptr_t      RVA_Str_EvOptRKReason       = 0;
inline uintptr_t      RVA_Fn_ResolveEventHandle   = 0;
inline uintptr_t      RVA_Vtbl_TrigIsNeighborOf   = 0;
inline uintptr_t      RVA_Vtbl_TrigDynasty        = 0;
inline VTableHookSpec kVHookTrigDynasty           = {"Trig_Dynasty",            0, 0};
inline uintptr_t      RVA_Fn_RulerHasDynasty      = 0;
inline HookSpec       kHookGetValidCasusBellis    = {"Diplo_GetValidCBs",       0, 0, 0, {}};
inline uintptr_t      RVA_Fn_GetDatabase1F9210    = 0;
inline uintptr_t      RVA_Fn_VecPushTagDFDE0      = 0;
inline HookSpec       kHookRebelShortCircuit      = {"Rebel_ShortCircuit",      0, 0, 0, {}};
inline uintptr_t      RVA_Fn_CalcTotalUnrest      = 0;
inline uintptr_t      RVA_Fn_RebelAddA85650       = 0;
inline HookSpec       kHookHreEmperorAccess       = {"HRE_EmperorAccess",       0, 0, 0, {}};
inline HookSpec       kHookHasMilAccessOverlord   = {"Ctry_HasMilAccOv",        0, 0, 0, {}};
inline HookSpec       kHookCalcUnitTypeStrength   = {"Reg_CalcUnitTypeStr",     0, 0, 0, {}};
inline HookSpec       kHookGetLastCoreActivity    = {"Prov_GetLastCoreAct",     0, 0, 0, {}};
inline HookSpec       kHookProvCalcS27            = {"Prov_CalcS27_B44F50",     0, 0, 0, {}};
inline HookSpec       kHookBorderStampRebuild     = {"BorderStamp_Rebuild",     0, 0, 0, {}};
inline HookSpec       kHookCalcAggressiveExp      = {"Ctry_CalcAE",             0, 0, 0, {}};
inline uintptr_t      RVA_g_AeCacheEts            = 0;
inline uint32_t       TOK_LexerGt                 = 0x1D3;
inline uint32_t       TOK_LexerLt                 = 0x1D4;

#include "eu4_rvas_steam.inl"
#include "eu4_rvas_gog.inl"

enum class Storefront : uint8_t {
    Unknown              = 0,
    Steam_13750          = 1,
    Gog_13752            = 2,
    DynamicResolved      = 3,
    Steam_13750_Extended = 4,
    Gog_13752_Extended   = 5
};
inline Storefront g_active_storefront = Storefront::Unknown;

inline const char* StorefrontName(Storefront sf) {
    switch (sf) {
        case Storefront::Steam_13750:          return "Steam 1.37.5.0";
        case Storefront::Gog_13752:            return "GOG 1.37.5.2 (86512)";
        case Storefront::DynamicResolved:      return "Dynamic (Auto-Resolved)";
        case Storefront::Steam_13750_Extended: return "Steam 1.37.5.0 (Extended PE)";
        case Storefront::Gog_13752_Extended:   return "GOG 1.37.5.2 (Extended PE)";
        default:                               return "Unknown";
    }
}

inline void ApplyStaticStorefrontTable(Storefront base_sf) {
    if (base_sf == Storefront::Steam_13750) ApplySteam13750Rvas();
    else if (base_sf == Storefront::Gog_13752) ApplyGog13752Rvas();
}

inline Storefront InitRvaTableForPe(uint32_t size_of_image, uint32_t timestamp) {
    if (size_of_image == 0x25E0000u && timestamp == 0x66FE6AB9u) {
        ApplyStaticStorefrontTable(Storefront::Steam_13750);
        g_active_storefront = Storefront::Steam_13750;
        return g_active_storefront;
    }
    if (size_of_image == 0x25C3000u && timestamp == 0x6915E11Fu) {
        ApplyStaticStorefrontTable(Storefront::Gog_13752);
        g_active_storefront = Storefront::Gog_13752;
        return g_active_storefront;
    }
    g_active_storefront = Storefront::Unknown;
    return g_active_storefront;
}

inline Storefront InitRvaTableForExtendedPe(uint32_t size_of_image,
                                            uint32_t timestamp,
                                            uint32_t text_va,
                                            uint32_t text_vsize,
                                            uint32_t rdata_va,
                                            uint32_t rdata_vsize,
                                            uint32_t data_va) {
    const Storefront exact = InitRvaTableForPe(size_of_image, timestamp);
    if (exact != Storefront::Unknown) return exact;

    if (timestamp == 0x66FE6AB9u && size_of_image > 0x25E0000u && size_of_image <= 0x10000000u &&
        text_va == 0x00001000u && text_vsize == 0x01B64D78u &&
        rdata_va == 0x01B66000u && rdata_vsize == 0x0044999Au &&
        data_va == 0x01FB0000u) {
        ApplyStaticStorefrontTable(Storefront::Steam_13750);
        g_active_storefront = Storefront::Steam_13750_Extended;
        return g_active_storefront;
    }
    if (timestamp == 0x6915E11Fu && size_of_image > 0x25C3000u && size_of_image <= 0x10000000u &&
        text_va == 0x00001000u && rdata_va != 0u && data_va != 0u) {
        ApplyStaticStorefrontTable(Storefront::Gog_13752);
        g_active_storefront = Storefront::Gog_13752_Extended;
        return g_active_storefront;
    }
    g_active_storefront = Storefront::Unknown;
    return g_active_storefront;
}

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
