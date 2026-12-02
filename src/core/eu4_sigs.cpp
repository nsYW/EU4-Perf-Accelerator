#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "eu4_sigs.h"
#include "eu4_rvas.h"
#include "x64_len_dec.h"
#include "sig_engine.h"
#include "eu4_ctfi.h"
#include "eu4_sigs_table.inl"

#include <cstdio>
#include <cstring>
#include <vector>

namespace eu4_sigs {

namespace {

using namespace eu4_sigs_tbl;

SubsystemCaps g_active_caps = {};

double QpcMs(LARGE_INTEGER t0, LARGE_INTEGER t1, LARGE_INTEGER freq) {
    return (static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0) / static_cast<double>(freq.QuadPart);
}

inline bool AllNonZero(const std::vector<uint32_t>& vals, std::initializer_list<uint16_t> ids) {
    for (uint16_t id : ids) {
        if (id >= vals.size() || vals[id] == 0) return false;
    }
    return true;
}

void EvaluateSubsystemCaps(const std::vector<uint32_t>& s,
                           const std::vector<uint32_t>& o,
                           const uint8_t gov_bytes[5],
                           SubsystemCaps& c) {
    c = SubsystemCaps{};

    c.core_engine = AllNonZero(s, {
        SYM_RVA_g_GameState, SYM_RVA_g_CountryMgr,
        SYM_kHookDailyUpdate, SYM_kHookDailySub, SYM_kHookMonthlySub, SYM_kHookYearlySub,
        SYM_kHookProvReset, SYM_kHookCountryCalcMod
    });

    c.var_accel = c.core_engine && AllNonZero(s, {
        SYM_RVA_g_LocalVarMap, SYM_RVA_g_LocalVarDepth,
        SYM_RVA_EffGetSrcProvId, SYM_RVA_EffGetSrcCountry,
        SYM_RVA_TrigGetSrcProvId, SYM_RVA_TrigGetSrcCountry,
        SYM_RVA_CScope_Ctor, SYM_RVA_CScope_Dtor,
        SYM_RVA_ReadFixedPoint, SYM_RVA_ReadError,
        SYM_RVA_Vtbl_SetVarEff, SYM_RVA_Vtbl_ChangeVarEff, SYM_RVA_Vtbl_SubVarEff,
        SYM_RVA_Vtbl_MulVarEff, SYM_RVA_Vtbl_DivVarEff,
        SYM_RVA_Vtbl_CheckVarTrig, SYM_RVA_Vtbl_IsEqVarTrig,
        SYM_kVHookSetVarEff_slot, SYM_kVHookSetVarEff_fn,
        SYM_kVHookChangeVarEff_slot, SYM_kVHookChangeVarEff_fn,
        SYM_kVHookSubVarEff_slot, SYM_kVHookSubVarEff_fn,
        SYM_kVHookMulVarEff_slot, SYM_kVHookMulVarEff_fn,
        SYM_kVHookDivVarEff_slot, SYM_kVHookDivVarEff_fn,
        SYM_kVHookRoundVarEff_slot, SYM_kVHookRoundVarEff_fn,
        SYM_kVHookSqrtVarEff_slot, SYM_kVHookSqrtVarEff_fn,
        SYM_kVHookModVarEff_slot, SYM_kVHookModVarEff_fn,
        SYM_kVHookCheckVarTrig_slot, SYM_kVHookCheckVarTrig_fn,
        SYM_kVHookIsEqVarTrig_slot, SYM_kVHookIsEqVarTrig_fn,
        SYM_kVHookVarArithTrig_slot, SYM_kVHookVarArithTrig_fn,
        SYM_kVHookWriteMembers_slot, SYM_kVHookWriteMembers_fn,
        SYM_kVHookReadMember_slot, SYM_kVHookReadMember_fn,
        SYM_kVHookProvWriteMem_slot, SYM_kVHookProvWriteMem_fn,
        SYM_kVHookCountryWriteMem_slot, SYM_kVHookCountryWriteMem_fn,
        SYM_kVHookLocResolve_slot, SYM_kVHookLocResolve_fn,
        SYM_kHookGetFromScope, SYM_kHookGetTargetVars,
        SYM_kHookGetVariable, SYM_kHookSetVariable, SYM_kHookHasVariable,
        SYM_kHookProvReset, SYM_kHookCountryReset, SYM_kHookMapClear, SYM_kHookChangeTags,
        SYM_kHookNativeMut1, SYM_kHookNativeMut2, SYM_kHookNativeMut3, SYM_kHookNativeMut4
    });

    c.flag_accel = c.core_engine && AllNonZero(s, {
        SYM_kHookFlagsSet, SYM_kHookFlagsClear, SYM_kHookFlagsClearAll,
        SYM_kVHookHasProvFlag_slot, SYM_kVHookHasProvFlag_fn,
        SYM_kVHookHasCountryFlag_slot, SYM_kVHookHasCountryFlag_fn,
        SYM_kVHookFlagsReadMember_slot, SYM_kVHookFlagsReadMember_fn,
        SYM_RVA_Vtbl_HasProvFlag, SYM_RVA_Vtbl_HasCountryFlag,
        SYM_RVA_Vtbl_HasGlobalFlag, SYM_RVA_Vtbl_TrigHadProvFlag,
        SYM_RVA_Vtbl_SetProvFlagEff, SYM_RVA_Vtbl_ClrProvFlagEff,
        SYM_RVA_Vtbl_SetGlobFlagEff, SYM_RVA_Vtbl_ClrGlobFlagEff,
        SYM_RVA_ProvGetFlagDate
    });

    c.bytecode_effects = c.core_engine && AllNonZero(s, {
        SYM_RVA_EffGetSrcProvId, SYM_RVA_EffGetSrcCountry,
        SYM_RVA_TrigGetSrcProvId, SYM_RVA_TrigGetSrcCountry,
        SYM_RVA_CScope_Ctor, SYM_RVA_CScope_Dtor,
        SYM_RVA_g_ProvGroupMgr, SYM_RVA_LookupProvGroup, SYM_RVA_LookupRegion, SYM_RVA_LookupArea,
        SYM_RVA_ProvAddTempMod, SYM_RVA_ProvRemTempMod, SYM_RVA_ProvCalcRevolt, SYM_RVA_ProvCalcMod,
        SYM_RVA_Fn_ExportEval1, SYM_RVA_Fn_ExportEval2,
        SYM_RVA_Vtbl_ExportVarEff, SYM_RVA_Vtbl_CEventScope, SYM_RVA_Vtbl_CModifier, SYM_RVA_Vtbl_CModArr,
        SYM_RVA_Vtbl_IfEff, SYM_RVA_Vtbl_RegionEff, SYM_RVA_Vtbl_WhileEff, SYM_RVA_Vtbl_CustomTooltip,
        SYM_RVA_Vtbl_AddProvModEff, SYM_RVA_Vtbl_RemProvModEff,
        SYM_RVA_Vtbl_AddCtryModEff, SYM_RVA_Vtbl_RemCtryModEff,
        SYM_RVA_Vtbl_EstateEff1, SYM_RVA_Vtbl_EstateEff2,
        SYM_RVA_Vtbl_ScopeSwitchEff, SYM_RVA_Vtbl_TrigSwitchEff,
        SYM_kVHookIfEff_slot, SYM_kVHookIfEff_fn,
        SYM_kVHookEveryProvEff_slot, SYM_kVHookEveryProvEff_fn,
        SYM_kVHookEveryOwnedEff_slot, SYM_kVHookEveryOwnedEff_fn,
        SYM_kVHookEveryCountryEff_slot, SYM_kVHookEveryCountryEff_fn,
        SYM_kVHookProvGroupEff_slot, SYM_kVHookProvGroupEff_fn,
        SYM_kVHookProvGroup2Eff_slot, SYM_kVHookProvGroup2Eff_fn,
        SYM_kVHookRegionEff_slot, SYM_kVHookRegionEff_fn,
        SYM_kVHookProvList6783E0_slot, SYM_kVHookProvList6783E0_fn,
        SYM_kVHookWhileEff_slot, SYM_kVHookWhileEff_fn,
        SYM_kVHookExportVarEff_slot, SYM_kVHookExportVarEff_fn,
        SYM_kVHookScopeSwitchEff_slot, SYM_kVHookScopeSwitchEff_fn,
        SYM_kVHookTriggerSwitchEff_slot, SYM_kVHookTriggerSwitchEff_fn,
        SYM_kVHookChangeBaseDevEff_slot, SYM_kVHookChangeBaseDevEff_fn,
        SYM_kCompoundEffFnRva,
        SYM_kCompoundEffSlots_0_, SYM_kCompoundEffSlots_1_, SYM_kCompoundEffSlots_2_, SYM_kCompoundEffSlots_3_,
        SYM_kCompoundEffSlots_4_, SYM_kCompoundEffSlots_5_, SYM_kCompoundEffSlots_6_, SYM_kCompoundEffSlots_7_
    });

    c.bytecode_triggers = c.core_engine && AllNonZero(s, {
        SYM_kHookAndTrig, SYM_RVA_Fn_AndTrigEval, SYM_kHookEventCanTrigger,
        SYM_kVHookOrTrig_slot, SYM_kVHookOrTrig_fn,
        SYM_kVHookNotTrig_slot, SYM_kVHookNotTrig_fn,
        SYM_kVHookAnyProvTrig_slot, SYM_kVHookAnyProvTrig_fn,
        SYM_kVHookAnyCountryTrig_slot, SYM_kVHookAnyCountryTrig_fn,
        SYM_kVHookAnyKnownCountryTrig_slot, SYM_kVHookAnyKnownCountryTrig_fn,
        SYM_kVHookScopeSwitchTrig_slot, SYM_kVHookScopeSwitchTrig_fn,
        SYM_kVHookAndBoolWrap_slot, SYM_kVHookAndBoolWrap_fn,
        SYM_kVHookHasProvModTrig_slot, SYM_kVHookHasProvModTrig_fn,
        SYM_kVHookHasCtryModTrig_slot, SYM_kVHookHasCtryModTrig_fn,
        SYM_RVA_TrigGetSrcProvId, SYM_RVA_TrigGetSrcCountry,
        SYM_RVA_g_ProvGroupMgr, SYM_RVA_g_DiploCondMgr, SYM_RVA_g_EmptyDiploCond, SYM_RVA_LookupArea,
        SYM_RVA_Fn_GetProvData9AA80, SYM_RVA_Fn_CtryD18Query, SYM_RVA_CheckDlcFlag,
        SYM_RVA_ResolveTargetScope, SYM_RVA_GetCountryGov, SYM_RVA_GovCheck7AC920,
        SYM_RVA_GetOverlord, SYM_RVA_GovAttr7B1A80, SYM_RVA_GovRef7A6020, SYM_RVA_GovRef7A6650,
        SYM_RVA_Fn_GetDefaultGov, SYM_RVA_Fn_GetFallbackGov, SYM_RVA_Fn_GovNoEstates, SYM_RVA_Fn_GetGovCategory,
        SYM_RVA_Fn_ResolveRelig, SYM_RVA_Fn_ResolveReligGrp, SYM_RVA_Fn_ResolveCult, SYM_RVA_Fn_ResolveCultGrp,
        SYM_RVA_HasDlcEval, SYM_RVA_GetDateYear, SYM_RVA_CtryGetTolCore, SYM_RVA_Fn_LookupContinent,
        SYM_RVA_g_Dlc_A62, SYM_RVA_g_Dlc_A63, SYM_RVA_g_Dlc_A64, SYM_RVA_g_Dlc_A65,
        SYM_RVA_g_Dlc_A66, SYM_RVA_g_Dlc_A67, SYM_RVA_g_Dlc_A68, SYM_RVA_g_Dlc_A69,
        SYM_RVA_g_Dlc_A6A, SYM_RVA_g_Dlc_A6B, SYM_RVA_g_Dlc_A6C,
        SYM_RVA_Vtbl_CEventScope, SYM_RVA_Vtbl_OrTrig, SYM_RVA_Vtbl_NotTrig,
        SYM_RVA_Vtbl_AndBoolWrap, SYM_RVA_Vtbl_ScopeSwitchTrig,
        SYM_RVA_Vtbl_HasProvModTrig, SYM_RVA_Vtbl_HasCtryModTrig, SYM_RVA_Vtbl_HasDlcTrig,
        SYM_RVA_Vtbl_TrigGovReform, SYM_RVA_Vtbl_TrigGovAttr, SYM_RVA_Vtbl_TrigGovFlag,
        SYM_RVA_Vtbl_TrigOverlordB, SYM_RVA_Vtbl_TrigCtryInt, SYM_RVA_Vtbl_TrigProvPtr,
        SYM_RVA_Vtbl_TrigIsYear, SYM_RVA_Vtbl_TrigAi, SYM_RVA_Vtbl_TrigIsAtWar, SYM_RVA_Vtbl_TrigIsSubject,
        SYM_RVA_Vtbl_TrigReligTol, SYM_RVA_Vtbl_TrigIsCapital, SYM_RVA_Vtbl_TrigAlways,
        SYM_RVA_Vtbl_TrigOwnedBy, SYM_RVA_Vtbl_TrigIsCity, SYM_RVA_Vtbl_TrigIsCityRaw, SYM_RVA_Vtbl_TrigIsColony,
        SYM_RVA_Vtbl_TrigProv958Bit6, SYM_RVA_Vtbl_TrigProvBit3, SYM_RVA_Vtbl_TrigProvPtr550, SYM_RVA_Vtbl_TrigProvPtr388,
        SYM_RVA_Vtbl_TrigHasBuilding, SYM_RVA_Vtbl_TrigProvId, SYM_RVA_Vtbl_TrigExistsTag, SYM_RVA_Vtbl_TrigTag,
        SYM_RVA_Vtbl_TrigSubjOfType, SYM_RVA_Vtbl_TrigSubjOfType1,
        SYM_RVA_Vtbl_TrigGovernment, SYM_RVA_Vtbl_TrigReligion, SYM_RVA_Vtbl_TrigReligGroup,
        SYM_RVA_Vtbl_TrigCulture, SYM_RVA_Vtbl_TrigCultGroup,
        SYM_RVA_Vtbl_TrigInstProg, SYM_RVA_Vtbl_TrigArea, SYM_RVA_Vtbl_TrigProv42C,
        SYM_RVA_Vtbl_TrigCtryIdea, SYM_RVA_Vtbl_TrigProvEstate, SYM_RVA_Vtbl_TrigRelig2,
        SYM_RVA_Vtbl_TrigCtryE1C, SYM_RVA_Vtbl_TrigRulerAdm, SYM_RVA_Vtbl_TrigRulerDip, SYM_RVA_Vtbl_TrigRulerMil,
        SYM_RVA_Vtbl_TrigCtryD18_6, SYM_RVA_Vtbl_TrigCtryD18_5, SYM_RVA_Vtbl_TrigCtry1C7C,
        SYM_RVA_Vtbl_TrigNumOfCities, SYM_RVA_Vtbl_TrigHasAnyDis, SYM_RVA_Vtbl_TrigIsEoC,
        SYM_RVA_Vtbl_TrigCurrentAge, SYM_RVA_Vtbl_TrigContinent, SYM_RVA_Vtbl_TrigIsMonth,
        SYM_RVA_Fn_TrigGovRef, SYM_RVA_Fn_TrigGovAttr, SYM_RVA_Fn_TrigGovFlag,
        SYM_RVA_Fn_TrigOverlordB, SYM_RVA_Fn_TrigCtryInt, SYM_RVA_Fn_TrigProvPtr,
        SYM_RVA_Fn_TrigIsYear, SYM_RVA_Fn_TrigAi, SYM_RVA_Fn_TrigIsAtWar, SYM_RVA_Fn_TrigIsSubj,
        SYM_RVA_Fn_TrigHasGlobFlag, SYM_RVA_Fn_TrigReligTol, SYM_RVA_Fn_TrigIsCapital,
        SYM_RVA_Fn_TrigIsCityRaw, SYM_RVA_Fn_TrigIsColony,
        SYM_RVA_Fn_TrigProv958Bit6, SYM_RVA_Fn_TrigProvBit3, SYM_RVA_Fn_TrigProvPtr550, SYM_RVA_Fn_TrigProvPtr388,
        SYM_RVA_Fn_TrigHasBuilding, SYM_RVA_Fn_TrigProvId, SYM_RVA_Fn_TrigExistsTag,
        SYM_RVA_Fn_TrigInstProg, SYM_RVA_Fn_TrigHadPFlag, SYM_RVA_Fn_TrigArea,
        SYM_RVA_Fn_TrigNumOfCities, SYM_RVA_Fn_TrigHasAnyDis, SYM_RVA_Fn_TrigIsEoC,
        SYM_RVA_Fn_TrigCurrentAge, SYM_RVA_Fn_TrigContinent
    });

    c.parser_accel = AllNonZero(s, {
        SYM_kVHookTextLexerGnt_slot, SYM_kVHookTextLexerGnt_fn, SYM_RVA_Fn_LexerGetNextToken,
        SYM_kHookReadFixedPoint, SYM_RVA_Fn_LexerQuotedStr,
        SYM_RVA_g_TokenMap, SYM_RVA_Fn_TokenMapLookup,
        SYM_RVA_g_TokenTableInit, SYM_RVA_g_DynTokensBeg, SYM_RVA_g_DynTokensEnd,
        SYM_RVA_Vtbl_MemoryStream, SYM_RVA_Fn_CrtIsspace,
        SYM_kHookPhysfsPlatformStat, SYM_kHookPhysfsPlatformOpenRead, SYM_kHookPhysfsPlatformDelete,
        SYM_RVA_Fn_PhysfsFileTimeToUnix, SYM_RVA_Fn_PhysfsSetErr,
        SYM_RVA_Fn_PhysfsWinErrMap, SYM_RVA_Fn_PhysfsReadBytes,
        SYM_RVA_Fn_Md5Update, SYM_RVA_Fn_MsvcStrAssign,
        SYM_kHookCalcChecksumHashFile, SYM_kHookMetaCond, SYM_kHookMetaParam
    });

    c.slab_alloc = AllNonZero(s, {
        SYM_RVA_g_CrtHeap,
        SYM_RVA_Iat_HeapAlloc, SYM_RVA_Iat_HeapFree, SYM_RVA_Iat_HeapReAlloc, SYM_RVA_Iat_HeapSize
    });

    c.zip_accel = AllNonZero(s, {
        SYM_kHookZipDeflateStream, SYM_kHookZipExtractFile
    });

    c.frame_governor = c.core_engine && AllNonZero(s, {
        SYM_RVA_g_GfxContext, SYM_kHookAppUpdateOneFrame, SYM_kHookYieldToRender, SYM_kHookInGameRender
    });

    c.speed5_decouple = c.frame_governor && AllNonZero(s, {
        SYM_RVA_Fn_GameStateUpdate, SYM_RVA_Fn_HasBlockingPop,
        SYM_kHookInGameIdle, SYM_kHookAlertMgrUpdate, SYM_kHookTopBarUpdate,
        SYM_kHookHREStripUpdate, SYM_kHookUpdateSession
    }) && AllNonZero(o, {
        OID_OFF_Idler_PopupCount, OID_OFF_Idler_DialogCount, OID_OFF_Idler_DeltaTime,
        OID_OFF_Idler_App, OID_OFF_Idler_PopupMgr, OID_OFF_Idler_PendingAutoSave,
        OID_OFF_Idler_PendingSaveSync, OID_OFF_Idler_GfxContext, OID_OFF_Idler_LobbyChat,
        OID_OFF_Idler_MenuConsole, OID_OFF_Idler_ShownEventsBeg
    });

    c.sim_cache = c.core_engine && AllNonZero(s, {
        SYM_kHookGetRelativeStrength, SYM_kHookProvGetTax, SYM_kHookProvGetProd, SYM_kHookProvGetManp,
        SYM_kHookProvCalcModInvalid, SYM_kHookClimateWinter, SYM_kHookProvPruneMods,
        SYM_kHookDiploSetRelEntry, SYM_kHookDiploClear, SYM_kHookCtryRebuildAtWar,
        SYM_kHookCtryUpdateWarLists, SYM_kHookCtrySetOverlord, SYM_kHookCtryInit,
        SYM_kHookProvSetOwner, SYM_kHookProvSetFortMaint, SYM_kHookGSInitSavegame,
        SYM_kHookMonRivals2F1D20, SYM_kHookMonOpin2F2BD0, SYM_kHookMonClaim303B40,
        SYM_kHookMonWar3C5200, SYM_kHookMon3C5820,
        SYM_RVA_Fn_MsvcStrAssign, SYM_RVA_Fn_CalcStrMaxFL, SYM_RVA_Fn_CalcStrCur,
        SYM_RVA_Const_RelStrBase, SYM_RVA_Const_RelStrSubjWt, SYM_RVA_Const_RelStrAllyWt,
        SYM_RVA_Fn_DbgLoggerInst, SYM_RVA_Fn_GetStaticMods, SYM_RVA_Fn_StrTidy,
        SYM_RVA_Fn_VecDtor08EAC0, SYM_RVA_Fn_VecDtor094300, SYM_RVA_Fn_VecDtor0943E0, SYM_RVA_Fn_VecDtor094E60,
        SYM_RVA_g_TagReb, SYM_RVA_g_TagPir, SYM_RVA_g_TagNat,
        SYM_RVA_g_TagExcl0, SYM_RVA_g_TagExcl1, SYM_RVA_g_TagExcl2,
        SYM_RVA_g_ModHookMgr, SYM_RVA_Fn_OpNew, SYM_RVA_Fn_CopyStaticMod,
        SYM_RVA_Fn_CModAddScaled, SYM_RVA_Fn_CModAddRef, SYM_RVA_Fn_CModAddOwned, SYM_RVA_Fn_CModScale,
        SYM_RVA_Fn_SmallArrInsert, SYM_RVA_Fn_VecStrClear, SYM_RVA_Fn_VecStrAssign, SYM_RVA_Fn_VecU32Reserve,
        SYM_RVA_g_GlobalMap, SYM_RVA_g_RebelCfg,
        SYM_RVA_Fn_IsOverseas, SYM_RVA_Fn_GetSubjectType,
        SYM_RVA_Fn_BorderPreSync, SYM_RVA_Fn_SetBorderDist,
        SYM_RVA_Fn_ResolveRebel, SYM_RVA_Fn_ProvGetUnrest
    });

    c.calcmod_accel = c.core_engine && AllNonZero(s, {
        SYM_RVA_CalcMod_SlotTable120, SYM_RVA_CalcMod_LoopSite,
        SYM_RVA_CalcMod_Clear1_Start, SYM_RVA_CalcMod_Clear1_Resume, SYM_RVA_CalcMod_Clear1_Skip,
        SYM_RVA_CalcMod_Clear2_Start, SYM_RVA_CalcMod_Clear2_Resume, SYM_RVA_CalcMod_Clear2_Skip,
        SYM_kHookCountryCalcMod, SYM_RVA_Fn_ProvModCalc36, SYM_RVA_Tbl_ProvCalc36,
        SYM_kHookCopyStaticModAssign,
        SYM_RVA_CScope_Dtor, SYM_RVA_Fn_GetStaticMods, SYM_RVA_g_ModHookMgr,
        SYM_RVA_Fn_CModAddRef, SYM_RVA_Fn_SmallArrResize, SYM_RVA_Vtbl_EventScope,
        SYM_RVA_g_ProfEnabled, SYM_RVA_g_ProfDisabled, SYM_RVA_g_IdeaTechDiscount,
        SYM_RVA_g_EstateHappyThresh, SYM_RVA_g_EstateNeutralThr,
        SYM_RVA_g_ProfMinLow, SYM_RVA_g_ProfMaxLow, SYM_RVA_g_ProfMinHi, SYM_RVA_g_ProfMaxHi,
        SYM_RVA_Fn_GetInfScale, SYM_RVA_Fn_ScopeRootCtor, SYM_RVA_Fn_GetInf,
        SYM_RVA_Fn_IsModHidden, SYM_RVA_Fn_CModAssign, SYM_RVA_Fn_AgendaName, SYM_RVA_Fn_CModSetName,
        SYM_RVA_Fn_IsModDlcDis, SYM_RVA_Fn_GetTradeGoodDb, SYM_RVA_Fn_TradeGoodChk,
        SYM_RVA_Fn_GetProfMgr, SYM_RVA_Fn_GetTechMgr, SYM_RVA_Fn_GetDateYear
    });

    c.render_accel = AllNonZero(s, {
        SYM_RVA_g_2dWidgetDrawCount, SYM_kProbeOutlinerUpdate, SYM_kHookDiploAddActive,
        SYM_RVA_GfxDX9_SetVB, SYM_RVA_GfxDX9_SetIB, SYM_RVA_GfxDX9_SetConst,
        SYM_RVA_GfxDX9_SetTex, SYM_RVA_GfxDX9_SetScissor, SYM_RVA_GfxDX9_CreateCtx,
        SYM_RVA_GfxDX9_Reset, SYM_RVA_GfxDX9_Present,
        SYM_RVA_Fn_GfxDX9_Present, SYM_RVA_Fn_GfxDX9_CreateCtx, SYM_RVA_Fn_GfxDX9_Reset,
        SYM_RVA_Fn_GfxDX9_SetScissor, SYM_RVA_Fn_GfxDX9_SetIB, SYM_RVA_Fn_GfxDX9_SetVB,
        SYM_RVA_Fn_GfxDX9_SetConst, SYM_RVA_Fn_GfxDX9_SetTex
    });

    c.rk_accel = c.core_engine && AllNonZero(s, {
        SYM_kHookRefreshKnowledge, SYM_kHookUpdateTruce, SYM_kHookRelCheckA758C0,
        SYM_kHookRelUndA6BCF0, SYM_kHookCtryCheck35A470, SYM_kHookAiCalcProvVal, SYM_kHookCtryMonthlySerial,
        SYM_kHookProvSetOwner, SYM_kHookProvSetOwner2, SYM_kHookProvSetOwner3,
        SYM_kHookProvSetReligion, SYM_kHookProvAddCore, SYM_kHookProvRemCore,
        SYM_kHookProvXferClaim, SYM_kHookProvAddClaim, SYM_kHookProvRemClaim,
        SYM_RVA_RK_OuterLoopTop, SYM_RVA_RK_OuterLoopResume, SYM_RVA_RK_OuterLoopDone,
        SYM_RVA_RK_OuterFastSite, SYM_RVA_RK_OuterFallback,
        SYM_RVA_RK_InnerLoopStart, SYM_RVA_RK_InnerLoopResume, SYM_RVA_RK_InnerLoopEnd, SYM_RVA_RK_InnerLoopEndNext,
        SYM_RVA_AI_HarmLoopStart, SYM_RVA_AI_HarmLoopEnd,
        SYM_RVA_RelLoop1_Start, SYM_RVA_RelLoop1_Exit,
        SYM_RVA_RelLoop2_Start, SYM_RVA_RelLoop2_Resume, SYM_RVA_RelLoop2_Exit,
        SYM_RVA_WarRepLoop_Start, SYM_RVA_WarRepLoop_Resume, SYM_RVA_WarRepLoop_Exit,
        SYM_RVA_LoopC2C6F_Start, SYM_RVA_LoopC2C6F_Resume, SYM_RVA_LoopC2C6F_Exit,
        SYM_RVA_CheckDlcFlag, SYM_RVA_GetCountryGov, SYM_RVA_g_DlcFlag_187CE4,
        SYM_RVA_g_TagExcl0, SYM_RVA_g_TagExcl1, SYM_RVA_g_TagExcl2,
        SYM_RVA_Fn_GetTopOverlord, SYM_RVA_Fn_SameContOrDist, SYM_RVA_Fn_GetTordesillas,
        SYM_RVA_Fn_RkCheck2C6370, SYM_RVA_Fn_AiCalcProvValOne, SYM_RVA_Fn_AiParFor191F30,
        SYM_RVA_Fn_AiCommitProvVal, SYM_RVA_Fn_GovHarmCheck7B30D0, SYM_RVA_Fn_CtryCheck40A790,
        SYM_RVA_Fn_AiCheck099E40, SYM_RVA_Fn_RelLoop1_A6BCF0, SYM_RVA_Fn_RelLoop1_A6BEE0,
        SYM_RVA_Fn_RelLoop2_A67550, SYM_RVA_Fn_RelLoop2_A70000,
        SYM_RVA_Fn_CalcMod_Dtor93AE10, SYM_RVA_Fn_CalcMod_Ctor939EF0
    });

    c.mt_custom = c.core_engine && (gov_bytes[0] == 0xE8) && AllNonZero(s, {
        SYM_kHookRecalcEstate, SYM_kHookEstateIsValid, SYM_kHookEstateUpdatePriv,
        SYM_kHookGovReformIsPotential, SYM_kHookGovReformIsValid, SYM_kHookValidateReforms,
        SYM_RVA_UpdateGovName_LoopStart, SYM_RVA_UpdateGovName_Exit, SYM_RVA_Fn_GetAllGovNames,
        SYM_kHookDiploActionCond, SYM_kHookNewDiploVisible, SYM_kHookNewDiploAllowed, SYM_kHookNewDiploAIWill,
        SYM_kHookMonProg3E0C30, SYM_kHookMercCanHire, SYM_kHookAddAvailMercs,
        SYM_kHookUpdateTriggeredMods, SYM_kHookCTrigModEval, SYM_kHookGetLoyaltyEquil,
        SYM_kHookCtryMod34D160, SYM_kHookCtryMod34DEA0, SYM_kHookCtryMod2E1670,
        SYM_kVHookAddProvModEff_slot, SYM_kVHookAddProvModEff_fn,
        SYM_kVHookRemProvModEff_slot, SYM_kVHookRemProvModEff_fn,
        SYM_kVHookAddCtryModEff_slot, SYM_kVHookAddCtryModEff_fn,
        SYM_kVHookRemCtryModEff_slot, SYM_kVHookRemCtryModEff_fn,
        SYM_kVHookProvList6783E0_slot, SYM_kVHookProvList6783E0_fn,
        SYM_RVA_Fn_DisasterDbInst, SYM_RVA_Fn_RngSeed14C7420,
        SYM_RVA_Str_CountryCpp, SYM_RVA_Str_ProgressSuf,
        SYM_RVA_Fn_StartDisaster, SYM_RVA_Fn_FireOnEnd943D00, SYM_RVA_g_FireOnEndMgr,
        SYM_RVA_Fn_StrCtorCStr, SYM_RVA_Fn_StrAppend, SYM_RVA_Fn_SetVarD7C450, SYM_RVA_Fn_StrTidy,
        SYM_RVA_Fn_DiploTrigGetTag, SYM_RVA_Fn_GetTrigModMgr, SYM_RVA_Fn_GetDateYear,
        SYM_RVA_g_TagReb, SYM_RVA_g_TagPir, SYM_RVA_g_TagNat,
        SYM_RVA_g_TagExcl0, SYM_RVA_g_TagExcl1, SYM_RVA_g_TagExcl2,
        SYM_RVA_g_ProvGroupMgr, SYM_RVA_LookupProvGroup, SYM_RVA_LookupRegion,
        SYM_RVA_CScope_Ctor, SYM_RVA_CScope_Dtor, SYM_RVA_TrigGetSrcProvId, SYM_RVA_TrigGetSrcCountry,
        SYM_RVA_Vtbl_CEventScope, SYM_RVA_Vtbl_GovNameAndTrig, SYM_RVA_Vtbl_TrigMissionComp,
        SYM_RVA_Vtbl_TrigHasInstitution, SYM_RVA_Vtbl_TrigAnyOwnedProv, SYM_RVA_Vtbl_TrigTechLevel,
        SYM_RVA_Vtbl_TrigIsRnw, SYM_RVA_Vtbl_TrigIsFemale, SYM_RVA_Vtbl_TrigHasConsort,
        SYM_RVA_Vtbl_TrigSubjHolds, SYM_RVA_Vtbl_TrigWarWith, SYM_RVA_Vtbl_TrigDefWarWith,
        SYM_RVA_Vtbl_TrigOffWarWith, SYM_RVA_Vtbl_TrigAllianceWith, SYM_RVA_Vtbl_TrigIsRevTarget,
        SYM_RVA_Vtbl_TrigControlledBy, SYM_RVA_Vtbl_TrigGreatPowerRank
    });

    c.v4_daily_monthly = c.core_engine && AllNonZero(s, {
        SYM_RVA_Fn_DailyTbb1Dlc, SYM_RVA_Fn_ProvCalcTradePw,
        SYM_RVA_MonSub_PostLoopN2, SYM_RVA_MonSub_PostLoopEnd,
        SYM_kHookDailyTbb1, SYM_kHookDailyProvTbb1, SYM_kHookDailyProvTbb2,
        SYM_kHookProvCalcS12, SYM_kHookProvCalcS15, SYM_kHookProvCalcS21, SYM_kHookProvCalcS22,
        SYM_kHookProvUpdTradePow
    });

    c.v4_parallel_pool = AllNonZero(s, {
        SYM_RVA_AppRun_SetAffinityCall,
        SYM_RVA_g_ThreadPoolMain, SYM_RVA_g_ThreadPoolLowPrio,
        SYM_kHookThreadPoolInit, SYM_kHookThreadPoolWorker,
        SYM_kHookParallelFor, SYM_kHookParallelWait2
    });

    c.gov_mech_guard = AllNonZero(s, {
        SYM_kHookGovMechUiGuard, SYM_RVA_Str_GovMechBg
    });

    c.deep_probes = AllNonZero(s, {
        SYM_kProbeCalcPath, SYM_kProbeMapRender3D, SYM_kProbeDailyWarsPeace, SYM_kProbeMonthTradeGoods,
        SYM_kHookSetVarEff, SYM_kHookChangeVarEff, SYM_kHookSubVarEff, SYM_kHookMulVarEff,
        SYM_kHookDivVarEff, SYM_kHookExportVarEff, SYM_kHookCheckVarTrig, SYM_kHookIsEqVarTrig,
        SYM_kHookAddTempModEff
    });
}

bool VerifyCacheAnchors(const sig_engine::PeView& pe, const std::vector<uint32_t>& sym_rvas) {
    const uint32_t s_rva = sym_rvas[SYM_RVA_Str_GovMechBg];
    const uint8_t* sp = (s_rva != 0) ? pe.RvaToPtr(s_rva, 20) : nullptr;
    if (!sp || std::memcmp(sp, "government_mechanics", 20) != 0) return false;

    const uint32_t iat_rva = sym_rvas[SYM_RVA_Iat_HeapAlloc];
    if (iat_rva == 0 || !pe.RvaToPtr(iat_rva, 8) ||
        iat_rva != pe.ResolveIatSlot("kernel32.dll", "HeapAlloc")) {
        return false;
    }

    const uint32_t du_rva = sym_rvas[SYM_kHookDailyUpdate];
    const uint8_t* dup = (du_rva != 0 && pe.IsTextRva(du_rva, 5)) ? pe.RvaToPtr(du_rva, 5) : nullptr;
    if (!dup) return false;
    const size_t avail = static_cast<size_t>(pe.size_of_image - du_rva);
    return sig_x64::AutoComputeNearLen(dup, avail < 32 ? avail : 32, 5) >= 5;
}

bool RunResolveInternal(uintptr_t module_base,
                        const wchar_t* cache_dir,
                        SigResolveReport& out,
                        bool is_live_relocated,
                        const char* const* fail_sym_names,
                        size_t fail_sym_count) {
    out = SigResolveReport{};
    out.total_symbols = kSymCount;
    out.total_offsets = kOffCount;

    LARGE_INTEGER freq{}, t_start{}, t_cur{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t_start);

    sig_engine::PeView pe{};
    if (!pe.InitFromMappedImage(module_base, is_live_relocated)) {
        _snprintf_s(out.summary, sizeof(out.summary), _TRUNCATE, "Invalid PE64 image at 0x%llX",
                    static_cast<unsigned long long>(module_base));
        return false;
    }
    out.valid_pe = true;
    out.pe_timestamp = pe.timestamp;
    out.pe_size_of_image = pe.size_of_image;

    std::vector<uint32_t> sym_rvas(kSymCount, 0);
    std::vector<uint32_t> off_vals(kOffCount, 0);
    uint8_t gov_bytes[5] = {};

    const bool use_cache = (cache_dir != nullptr && cache_dir[0] != L'\0' && fail_sym_count == 0);
    if (use_cache &&
        sig_engine::RvaDiskCache::Load(
            cache_dir, pe.timestamp, pe.size_of_image, pe.checksum, kSigTableHash,
            kSymCount, kOffCount, sym_rvas, off_vals, gov_bytes) &&
        VerifyCacheAnchors(pe, sym_rvas)) {
        out.from_cache = true;
    } else {
        sym_rvas.assign(kSymCount, 0u);
        off_vals.assign(kOffCount, 0u);
        std::memset(gov_bytes, 0, sizeof(gov_bytes));

        std::vector<uint32_t> fn_rvas(kFnNodeCount, 0);

        // Tier 0: PE IAT + Unique .rdata Strings + Static Token Table
        LARGE_INTEGER t0a{}, t0b{};
        QueryPerformanceCounter(&t0a);

        for (const auto& d : kIatDescs) {
            const uint32_t rva = pe.ResolveIatSlot(d.dll, d.fn);
            if (rva != 0) {
                sym_rvas[d.sym_id] = rva;
                ++out.tier0_count;
            }
        }
        for (const auto& d : kStrDescs) {
            const uint32_t rva = pe.FindUniqueStringRdata(d.str, d.len_with_nul);
            if (rva != 0) {
                sym_rvas[d.sym_id] = rva;
                ++out.tier0_count;
            }
        }

        eu4_ctfi::StaticTokenTable tokens{};
        const bool have_tokens = eu4_ctfi::DiscoverStaticTokenTable(pe, tokens);

        QueryPerformanceCounter(&t0b);
        out.t0_ms = QpcMs(t0a, t0b, freq);

        // Tier 2: Single-Pass .pdata Multi-AOB + Body-Anchored AOBs (Roots)
        LARGE_INTEGER t2a{}, t2b{};
        QueryPerformanceCounter(&t2a);

        {
            sig_engine::MultiAobScanner scanner;
            scanner.Reserve(std::size(kRootEntryAobs));
            for (const auto& d : kRootEntryAobs) {
                scanner.AddPattern(d.fn_id, kPatBlob + d.blob_off, kMaskBlob + d.blob_off, d.len);
            }
            std::vector<sig_engine::AobHitList> hits;
            scanner.ScanEntryPatterns(pe, hits);
            for (const auto& h : hits) {
                if (h.hit_count == 1) fn_rvas[h.id] = h.first_rva;
            }
        }

        if (kRootBodyAobCount > 0) {
            sig_engine::MultiAobScanner bscan;
            bscan.Reserve(kRootBodyAobCount);
            for (size_t i = 0; i < kRootBodyAobCount; ++i) {
                const auto& d = kRootBodyAobs[i];
                bscan.AddPattern(d.fn_id, kPatBlob + d.blob_off, kMaskBlob + d.blob_off, d.len);
            }
            std::vector<sig_engine::AobHitList> bhits;
            bscan.ScanBodyPatterns(pe, bhits);
            for (const auto& h : bhits) {
                if (h.hit_count == 1) fn_rvas[h.id] = h.first_rva;
            }
        }

        QueryPerformanceCounter(&t2b);
        out.t2_aob_ms = QpcMs(t2a, t2b, freq);

        // Tier 1: CTFI (Clausewitz Token-Factory Introspection)
        LARGE_INTEGER t1a{}, t1b{};
        QueryPerformanceCounter(&t1a);

        if (have_tokens) {
            const uint32_t ce_rva = fn_rvas[kFnCreateEffect];
            const uint32_t ct_rva = fn_rvas[kFnCreateTrigger];
            std::vector<uint32_t> kw_vtbls(std::size(kCtfiKeywords), 0);

            for (size_t i = 0; i < std::size(kCtfiKeywords); ++i) {
                const auto& kw = kCtfiKeywords[i];
                uint32_t tid = 0;
                if (!tokens.Lookup(kw.keyword, kw.occ, tid)) continue;
                const uint32_t factory = kw.is_trig ? ct_rva : ce_rva;
                const uint8_t reg_idx  = kw.is_trig ? eu4_ctfi::kRegRdx : eu4_ctfi::kRegR8;
                if (factory != 0) {
                    kw_vtbls[i] = eu4_ctfi::EvalFactoryForToken(pe, factory, reg_idx, tid);
                }
            }

            for (const auto& d : kCtfiSymDescs) {
                const uint32_t vtbl = kw_vtbls[d.kw_idx];
                if (vtbl == 0) continue;
                if (d.deref_fn) {
                    uint32_t fn_rva = 0;
                    if (pe.ReadPtrRva(vtbl + d.vtbl_off, fn_rva) && pe.IsTextRva(fn_rva)) {
                        sym_rvas[d.sym_id] = fn_rva;
                        if (d.bind_fn != kNoId) fn_rvas[d.bind_fn] = fn_rva;
                        ++out.tier1_count;
                    }
                } else {
                    sym_rvas[d.sym_id] = vtbl + d.vtbl_off;
                    ++out.tier1_count;
                }
            }
        }

        QueryPerformanceCounter(&t1b);
        out.t1_ctfi_ms = QpcMs(t1a, t1b, freq);

        // Tier 3: Fixed-Point Graph Propagation + Lazy Fallback + Reverse Ptr
        LARGE_INTEGER t3a{}, t3b{};
        QueryPerformanceCounter(&t3a);

        auto try_extract_rip_sym = [&](const RipRelDesc& d) -> bool {
            if (sym_rvas[d.sym_id] != 0) return false;
            const uint32_t parent_rva = fn_rvas[d.parent_fn];
            if (parent_rva == 0) return false;
            uint32_t pb = 0, pe_end = 0;
            if (!pe.LookupFunction(parent_rva, pb, pe_end)) return false;
            uint32_t hit[2] = {};
            const size_t n = sig_engine::ScanScopedAob(
                pe, pb, pe_end, kPatBlob + d.blob_off, kMaskBlob + d.blob_off, d.len, hit, 2);
            if (n != 1) return false;
            const uint32_t ir = hit[0] + d.delta;
            const uint8_t* ip = pe.RvaToPtr(ir, 1);
            if (!ip) return false;
            uint32_t target_rva = 0;
            const size_t avail = static_cast<size_t>(pe.size_of_image - ir);
            if (sig_x64::ExtractRipRelTarget(ip, avail < 15 ? avail : 15, ir, target_rva) &&
                target_rva < pe.size_of_image) {
                sym_rvas[d.sym_id] = target_rva;
                ++out.tier3_count;
                return true;
            }
            return false;
        };

        bool cm120_expanded = false;
        bool pc36_expanded  = false;

        auto expand_one_table = [&](bool& expanded, uint16_t tbl_sym, const TblBindDesc* binds, size_t cnt) -> bool {
            if (expanded || sym_rvas[tbl_sym] == 0) return false;
            bool prog = false;
            const uint32_t tbl = sym_rvas[tbl_sym];
            for (size_t i = 0; i < cnt; ++i) {
                const auto& b = binds[i];
                uint32_t fn = 0;
                if (pe.ReadPtrRva(tbl + static_cast<uint32_t>(b.slot_idx) * 8u, fn) && pe.IsTextRva(fn)) {
                    if (b.fn_id != kNoId && fn_rvas[b.fn_id] == 0) {
                        fn_rvas[b.fn_id] = fn;
                        prog = true;
                    }
                    if (b.sym_id != kNoId && sym_rvas[b.sym_id] == 0) {
                        sym_rvas[b.sym_id] = fn;
                        ++out.tier3_count;
                    }
                }
            }
            expanded = true;
            return prog;
        };

        auto expand_tables = [&]() -> bool {
            bool p1 = expand_one_table(cm120_expanded, SYM_RVA_CalcMod_SlotTable120, kCalcMod120Binds, std::size(kCalcMod120Binds));
            bool p2 = expand_one_table(pc36_expanded, SYM_RVA_Tbl_ProvCalc36, kProvCalc36Binds, std::size(kProvCalc36Binds));
            return p1 || p2;
        };

        auto run_graph_rounds = [&](int max_rounds) {
            for (int round = 0; round < max_rounds; ++round) {
                bool prog = false;
                for (const auto& d : kRipRelDescs) {
                    if (d.sym_id == SYM_RVA_CalcMod_SlotTable120 || d.sym_id == SYM_RVA_Tbl_ProvCalc36) {
                        if (try_extract_rip_sym(d)) prog = true;
                    }
                }
                if (expand_tables()) prog = true;

                for (const auto& d : kCallGraphDescs) {
                    if (fn_rvas[d.child_fn] != 0) continue;
                    const uint32_t pr = fn_rvas[d.parent_fn];
                    if (pr == 0) continue;
                    uint32_t pb = 0, pe_end = 0;
                    if (!pe.LookupFunction(pr, pb, pe_end)) continue;
                    uint32_t hits[8] = {};
                    const size_t n = sig_engine::ScanScopedAob(
                        pe, pb, pe_end, kPatBlob + d.blob_off, kMaskBlob + d.blob_off, d.len, hits, 8);
                    if (n == d.exp_cnt && d.ord < n) {
                        const uint32_t cir = hits[d.ord] + d.delta;
                        const uint8_t* cp = pe.RvaToPtr(cir, 5);
                        uint32_t callee = 0;
                        if (cp && sig_x64::ExtractCallRel32Target(cp, 15, cir, callee) && pe.IsTextRva(callee)) {
                            fn_rvas[d.child_fn] = callee;
                            prog = true;
                        }
                    }
                }
                if (!prog) break;
            }
        };

        run_graph_rounds(6);

        // Lazy Fallback AOB scan ONLY for CallGraph nodes that failed to resolve
        {
            sig_engine::MultiAobScanner lazy_entry;
            sig_engine::MultiAobScanner lazy_body;
            for (const auto& d : kFallbackAobs) {
                if (fn_rvas[d.fn_id] != 0) continue;
                if (d.is_body) lazy_body.AddPattern(d.fn_id, kPatBlob + d.blob_off, kMaskBlob + d.blob_off, d.len);
                else lazy_entry.AddPattern(d.fn_id, kPatBlob + d.blob_off, kMaskBlob + d.blob_off, d.len);
            }
            const size_t n_lazy = lazy_entry.PatternCount() + lazy_body.PatternCount();
            if (n_lazy > 0) {
                out.lazy_fallback_used = static_cast<uint32_t>(n_lazy);
                if (lazy_entry.PatternCount() > 0) {
                    std::vector<sig_engine::AobHitList> lhits;
                    lazy_entry.ScanEntryPatterns(pe, lhits);
                    for (const auto& h : lhits) {
                        if (h.hit_count == 1) fn_rvas[h.id] = h.first_rva;
                    }
                }
                if (lazy_body.PatternCount() > 0) {
                    std::vector<sig_engine::AobHitList> lbhits;
                    lazy_body.ScanBodyPatterns(pe, lbhits);
                    for (const auto& h : lbhits) {
                        if (h.hit_count == 1) fn_rvas[h.id] = h.first_rva;
                    }
                }
                run_graph_rounds(3);
            }
        }

        for (const auto& b : kFnToSymBinds) {
            if (sym_rvas[b.sym_id] == 0 && fn_rvas[b.fn_id] != 0) {
                sym_rvas[b.sym_id] = fn_rvas[b.fn_id];
                ++out.tier2_count;
            }
        }

        for (const auto& d : kRipRelDescs) {
            try_extract_rip_sym(d);
        }
        expand_tables();

        for (size_t i = 0; i < kVtblDerefCount; ++i) {
            const auto& d = kVtblDerefDescs[i];
            if (sym_rvas[d.sym_id] == 0 && sym_rvas[d.vtbl_sym] != 0) {
                uint32_t fn = 0;
                if (pe.ReadPtrRva(sym_rvas[d.vtbl_sym] + d.off, fn) && pe.IsTextRva(fn)) {
                    sym_rvas[d.sym_id] = fn;
                    if (d.bind_fn != kNoId && fn_rvas[d.bind_fn] == 0) fn_rvas[d.bind_fn] = fn;
                    ++out.tier3_count;
                }
            }
        }

        for (const auto& d : kMidSiteDescs) {
            if (sym_rvas[d.sym_id] != 0) continue;
            const uint32_t pr = fn_rvas[d.parent_fn];
            if (pr == 0) continue;
            uint32_t pb = 0, pe_end = 0;
            if (!pe.LookupFunction(pr, pb, pe_end)) continue;
            uint32_t hit[2] = {};
            const size_t n = sig_engine::ScanScopedAob(
                pe, pb, pe_end, kPatBlob + d.blob_off, kMaskBlob + d.blob_off, d.len, hit, 2);
            if (n == 1) {
                sym_rvas[d.sym_id] = hit[0];
                ++out.tier3_count;
            }
        }

        // Batch Reverse .rdata Pointer Scan (single pass)
        {
            std::vector<uint64_t> needles;
            needles.reserve(1 + std::size(kRevRdataDescs) + kRevRdataFromFnCount);
            const uint32_t comp_fn = sym_rvas[SYM_kCompoundEffFnRva];
            needles.push_back(comp_fn ? (pe.ptr_base + comp_fn) : 0ULL);
            for (const auto& d : kRevRdataDescs) {
                const uint32_t fn = sym_rvas[d.ref_id];
                needles.push_back(fn ? (pe.ptr_base + fn) : 0ULL);
            }
            for (size_t i = 0; i < kRevRdataFromFnCount; ++i) {
                const uint32_t fn = fn_rvas[kRevRdataFromFnDescs[i].ref_id];
                needles.push_back(fn ? (pe.ptr_base + fn) : 0ULL);
            }

            std::vector<std::vector<uint32_t>> rdata_hits;
            sig_engine::ReversePtrScanner::BatchFindQwords(
                pe, pe.rdata, needles.data(), needles.size(), rdata_hits);

            if (rdata_hits[0].size() == 8) {
                static constexpr uint16_t kCompSlotSyms[8] = {
                    SYM_kCompoundEffSlots_0_, SYM_kCompoundEffSlots_1_,
                    SYM_kCompoundEffSlots_2_, SYM_kCompoundEffSlots_3_,
                    SYM_kCompoundEffSlots_4_, SYM_kCompoundEffSlots_5_,
                    SYM_kCompoundEffSlots_6_, SYM_kCompoundEffSlots_7_,
                };
                for (size_t i = 0; i < 8; ++i) {
                    sym_rvas[kCompSlotSyms[i]] = rdata_hits[0][i];
                    ++out.tier3_count;
                }
            }

            size_t cursor = 1;
            auto apply_rev_hits = [&](const RevPtrDesc* descs, size_t cnt) {
                for (size_t i = 0; i < cnt; ++i) {
                    const auto& d = descs[i];
                    if (sym_rvas[d.sym_id] == 0 && rdata_hits[cursor].size() == 1) {
                        sym_rvas[d.sym_id] = static_cast<uint32_t>(
                            static_cast<int64_t>(rdata_hits[cursor][0]) + d.delta);
                        ++out.tier3_count;
                    }
                    ++cursor;
                }
            };
            apply_rev_hits(kRevRdataDescs, std::size(kRevRdataDescs));
            apply_rev_hits(kRevRdataFromFnDescs, kRevRdataFromFnCount);
        }

        for (size_t i = 0; i < kVtblFromSlotCount; ++i) {
            const auto& d = kVtblFromSlotDescs[i];
            if (sym_rvas[d.sym_id] == 0 && sym_rvas[d.ref_id] != 0) {
                sym_rvas[d.sym_id] = static_cast<uint32_t>(
                    static_cast<int64_t>(sym_rvas[d.ref_id]) + d.delta);
                ++out.tier3_count;
            }
        }

        // Batch Reverse .data Pointer Scan (GfxDX9 function pointers -> .data table slots)
        {
            std::vector<uint64_t> dneedles(std::size(kRevDataDescs), 0);
            for (size_t i = 0; i < std::size(kRevDataDescs); ++i) {
                const uint32_t fn = sym_rvas[kRevDataDescs[i].ref_id];
                dneedles[i] = fn ? (pe.ptr_base + fn) : 0ULL;
            }
            std::vector<std::vector<uint32_t>> dhits;
            sig_engine::ReversePtrScanner::BatchFindQwords(
                pe, pe.data, dneedles.data(), dneedles.size(), dhits);
            for (size_t i = 0; i < std::size(kRevDataDescs); ++i) {
                const auto& d = kRevDataDescs[i];
                if (sym_rvas[d.sym_id] == 0 && dhits[i].size() == 1) {
                    sym_rvas[d.sym_id] = dhits[i][0];
                    ++out.tier3_count;
                }
            }
        }

        // Dynamic OFF_Idler_* struct-offset extraction
        for (const auto& d : kStructOffDescs) {
            const uint32_t pr = fn_rvas[d.parent_fn];
            if (pr == 0) continue;
            uint32_t pb = 0, pe_end = 0;
            if (!pe.LookupFunction(pr, pb, pe_end)) continue;
            uint32_t hit[2] = {};
            const size_t n = sig_engine::ScanScopedAob(
                pe, pb, pe_end, kPatBlob + d.blob_off, kMaskBlob + d.blob_off, d.len, hit, 2);
            if (n == 1) {
                const uint32_t ir = hit[0] + d.delta;
                const uint8_t* ip = pe.RvaToPtr(ir, 1);
                uint32_t disp = 0;
                const size_t avail = static_cast<size_t>(pe.size_of_image - ir);
                if (ip && sig_x64::ExtractMemDisp(ip, avail < 15 ? avail : 15, disp) && disp < 0x10000u) {
                    off_vals[d.off_id] = disp;
                }
            }
        }

        // Extract kGovNameLoopBytes[5] from RVA_UpdateGovName_LoopStart
        if (sym_rvas[SYM_RVA_UpdateGovName_LoopStart] != 0 && sym_rvas[SYM_RVA_Fn_GetAllGovNames] != 0) {
            const uint32_t site = sym_rvas[SYM_RVA_UpdateGovName_LoopStart];
            const uint8_t* sp = pe.RvaToPtr(site, 5);
            uint32_t tgt = 0;
            if (sp && sig_x64::ExtractCallRel32Target(sp, 5, site, tgt) &&
                tgt == sym_rvas[SYM_RVA_Fn_GetAllGovNames]) {
                std::memcpy(gov_bytes, sp, 5);
            }
        }

        QueryPerformanceCounter(&t3b);
        out.t3_graph_ms = QpcMs(t3a, t3b, freq);
    }

    // Optional fault injection for offline SubsystemCaps degradation verification
    if (fail_sym_names && fail_sym_count > 0) {
        for (size_t f = 0; f < fail_sym_count; ++f) {
            const char* target = fail_sym_names[f];
            if (!target) continue;
            for (uint32_t i = 0; i < kSymCount; ++i) {
                if (std::strcmp(kSymNames[i], target) == 0) sym_rvas[i] = 0;
            }
            for (uint32_t i = 0; i < kOffCount; ++i) {
                if (std::strcmp(kOffNames[i], target) == 0) off_vals[i] = 0;
            }
        }
    }

    // Apply all resolved symbols (and zero unresolved/unsafe hooks in-place before evaluating caps)
    ApplyAllResolvedToEu4(pe, sym_rvas.data(), off_vals.data(), gov_bytes,
                          out.total_hooks, out.safe_near_hooks);

    for (uint32_t i = 0; i < kSymCount; ++i) {
        if (sym_rvas[i] != 0) {
            ++out.resolved_symbols;
        } else {
            ++out.unresolved_symbols;
            out.missing_names.push_back(kSymNames[i]);
        }
    }
    for (uint32_t i = 0; i < kOffCount; ++i) {
        if (off_vals[i] != 0) {
            ++out.resolved_offsets;
        } else {
            out.missing_names.push_back(kOffNames[i]);
        }
    }

    EvaluateSubsystemCaps(sym_rvas, off_vals, gov_bytes, out.caps);
    out.caps.all_resolved = (out.unresolved_symbols == 0 && out.resolved_offsets == out.total_offsets);
    g_active_caps = out.caps;

    if (use_cache && !out.from_cache && out.caps.core_engine && out.caps.all_resolved) {
        sig_engine::RvaDiskCache::Save(
            cache_dir, pe.timestamp, pe.size_of_image, pe.checksum, kSigTableHash,
            sym_rvas, off_vals, gov_bytes);
    }

    QueryPerformanceCounter(&t_cur);
    out.elapsed_ms = QpcMs(t_start, t_cur, freq);

    _snprintf_s(
        out.summary, sizeof(out.summary), _TRUNCATE,
        "PE=0x%X/ts=0x%X | %s | syms=%u/%u offs=%u/%u hooks=%u/%u | %.2fms (T0=%.1f AOB=%.1f CTFI=%.1f Graph=%.1f)",
        pe.size_of_image, pe.timestamp,
        out.from_cache ? "CACHE_HIT" : "COLD_SCAN",
        out.resolved_symbols, out.total_symbols,
        out.resolved_offsets, out.total_offsets,
        out.safe_near_hooks, out.total_hooks,
        out.elapsed_ms, out.t0_ms, out.t2_aob_ms, out.t1_ctfi_ms, out.t3_graph_ms);

    return out.caps.core_engine;
}

} // namespace

bool ResolveAllEu4Symbols(uintptr_t module_base,
                          const wchar_t* cache_dir,
                          SigResolveReport& out,
                          bool is_live_relocated) {
    return RunResolveInternal(module_base, cache_dir, out, is_live_relocated, nullptr, 0);
}

bool ResolveAllEu4SymbolsWithFaults(uintptr_t module_base,
                                    SigResolveReport& out,
                                    bool is_live_relocated,
                                    const char* const* fail_sym_names,
                                    size_t fail_sym_count) {
    return RunResolveInternal(module_base, nullptr, out, is_live_relocated, fail_sym_names, fail_sym_count);
}

const SubsystemCaps& GetActiveCaps() {
    return g_active_caps;
}

} // namespace eu4_sigs
