#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "eu4_sigs.h"
#include "eu4_rvas.h"
#include "x64_len_dec.h"
#include "sig_engine.h"
#include "sig_solver.h"
#include "ctfi.h"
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
        SYM_kHookDailyUpdate, SYM_kHookDailySub, SYM_kHookMonthlySub,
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
        SYM_kHookGetFromScope,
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

    c.mp_transfer = AllNonZero(s, {
        SYM_RVA_Fn_NakamaSendInt, SYM_RVA_Fn_ReaderMacro, SYM_RVA_Fn_Base64Decode,
        SYM_RVA_Fn_VecCharInsert, SYM_RVA_Fn_WriterWriteKey, SYM_RVA_Fn_WriterOpenBrace,
        SYM_RVA_Fn_WriterCloseBrace, SYM_RVA_Fn_WriterWriteString,
        SYM_kHookLargeFileDtor, SYM_kHookLargeFileStart, SYM_kHookLargeFileAccept,
        SYM_kHookLargeFileSendNext, SYM_kHookLargeFileUpdate, SYM_kHookNakamaSend,
        SYM_kHookReaderReadBlob, SYM_kHookWriterWriteBlob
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

    c.path_range = c.core_engine && AllNonZero(s, {
        SYM_RVA_g_MapDatabase, SYM_RVA_Fn_GetDefaultGov, SYM_RVA_Fn_GetFallbackGov,
        SYM_RVA_Fn_GetRangeBase, SYM_RVA_Fn_RangeMinDist, SYM_RVA_Fn_ProvDist,
        SYM_RVA_Fn_MapLine, SYM_RVA_Fn_RangeBonus, SYM_RVA_Fn_RelatedBonus,
        SYM_RVA_Fn_PortRange, SYM_RVA_g_RangeBonusVal,
        SYM_kHookIsProvInRange, SYM_kHookUpdatePortTable,
        SYM_kHookAiArmySearch, SYM_kHookUnitPathSearch, SYM_kHookUnitNeighbourMoves,
        SYM_kHookArmyHasMod, SYM_kHookArmyGetModVal, SYM_kHookRoughTravel,
        SYM_kHookEtsTableLookup, SYM_kHookCtryGetCachedMods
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

    const sig_engine::DiskCacheConfig cache_cfg{ cache_dir, L"eu4_sigs", 0x43533445u , 3u };
    const bool use_cache = (cache_dir != nullptr && cache_dir[0] != L'\0' && fail_sym_count == 0);
    if (use_cache &&
        sig_engine::RvaDiskCache::Load(
            cache_cfg, pe.timestamp, pe.size_of_image, pe.checksum, kSigTableHash,
            kSymCount, kOffCount, sizeof(gov_bytes), sym_rvas, off_vals, gov_bytes) &&
        VerifyCacheAnchors(pe, sym_rvas)) {
        out.from_cache = true;
    } else {
        std::memset(gov_bytes, 0, sizeof(gov_bytes));

        static_assert(sizeof(IatDesc)       == sizeof(ckit::sig::IatDesc));
        static_assert(sizeof(StrDesc)       == sizeof(ckit::sig::StrDesc));
        static_assert(sizeof(CtfiKwDesc)    == sizeof(ckit::sig::CtfiKwDesc));
        static_assert(sizeof(CtfiSymDesc)   == sizeof(ckit::sig::CtfiSymDesc));
        static_assert(sizeof(AobDesc)       == sizeof(ckit::sig::AobDesc));
        static_assert(sizeof(FallbackDesc)  == sizeof(ckit::sig::FallbackDesc));
        static_assert(sizeof(CallGraphDesc) == sizeof(ckit::sig::CallGraphDesc));
        static_assert(sizeof(RipRelDesc)    == sizeof(ckit::sig::RipRelDesc));
        static_assert(sizeof(MidSiteDesc)   == sizeof(ckit::sig::MidSiteDesc));
        static_assert(sizeof(StructOffDesc) == sizeof(ckit::sig::StructOffDesc));
        static_assert(sizeof(TblBindDesc)   == sizeof(ckit::sig::TblBindDesc));
        static_assert(sizeof(FnSymBind)     == sizeof(ckit::sig::FnSymBind));
        static_assert(sizeof(VtblDerefDesc) == sizeof(ckit::sig::VtblDerefDesc));
        static_assert(sizeof(RevPtrDesc)    == sizeof(ckit::sig::RevPtrDesc));

        const ckit::sig::TableExpandSpec tbl_expands[2] = {
            { SYM_RVA_CalcMod_SlotTable120, reinterpret_cast<const ckit::sig::TblBindDesc*>(kCalcMod120Binds), std::size(kCalcMod120Binds) },
            { SYM_RVA_Tbl_ProvCalc36,       reinterpret_cast<const ckit::sig::TblBindDesc*>(kProvCalc36Binds), std::size(kProvCalc36Binds) },
        };
        static constexpr uint16_t kCompSlotSyms[8] = {
            SYM_kCompoundEffSlots_0_, SYM_kCompoundEffSlots_1_,
            SYM_kCompoundEffSlots_2_, SYM_kCompoundEffSlots_3_,
            SYM_kCompoundEffSlots_4_, SYM_kCompoundEffSlots_5_,
            SYM_kCompoundEffSlots_6_, SYM_kCompoundEffSlots_7_,
        };
        const ckit::sig::MultiRevSlotSpec multi_rev[1] = {
            { SYM_kCompoundEffFnRva, kCompSlotSyms, 8 },
        };

        ckit::sig::SigTableView view{};
        view.sym_count          = kSymCount;
        view.off_count          = kOffCount;
        view.fn_node_count      = kFnNodeCount;
        view.pat_blob           = kPatBlob;
        view.mask_blob          = kMaskBlob;
        view.iat_descs          = reinterpret_cast<const ckit::sig::IatDesc*>(kIatDescs);
        view.iat_count          = std::size(kIatDescs);
        view.str_descs          = reinterpret_cast<const ckit::sig::StrDesc*>(kStrDescs);
        view.str_count          = std::size(kStrDescs);
        view.enable_ctfi        = true;
        view.fn_create_effect   = kFnCreateEffect;
        view.fn_create_trigger  = kFnCreateTrigger;
        view.effect_tok_reg     = ckit::ctfi::kRegR8;
        view.trigger_tok_reg    = ckit::ctfi::kRegRdx;
        view.ctfi_kws           = reinterpret_cast<const ckit::sig::CtfiKwDesc*>(kCtfiKeywords);
        view.ctfi_kw_count      = std::size(kCtfiKeywords);
        view.ctfi_syms          = reinterpret_cast<const ckit::sig::CtfiSymDesc*>(kCtfiSymDescs);
        view.ctfi_sym_count     = std::size(kCtfiSymDescs);
        view.root_entry_aobs    = reinterpret_cast<const ckit::sig::AobDesc*>(kRootEntryAobs);
        view.root_entry_count   = std::size(kRootEntryAobs);
        view.root_body_aobs     = reinterpret_cast<const ckit::sig::AobDesc*>(kRootBodyAobs);
        view.root_body_count    = kRootBodyAobCount;
        view.fallback_aobs      = reinterpret_cast<const ckit::sig::FallbackDesc*>(kFallbackAobs);
        view.fallback_count     = std::size(kFallbackAobs);
        view.call_graph_descs   = reinterpret_cast<const ckit::sig::CallGraphDesc*>(kCallGraphDescs);
        view.call_graph_count   = std::size(kCallGraphDescs);
        view.rip_rel_descs      = reinterpret_cast<const ckit::sig::RipRelDesc*>(kRipRelDescs);
        view.rip_rel_count      = std::size(kRipRelDescs);
        view.table_expands      = tbl_expands;
        view.table_expand_cnt   = std::size(tbl_expands);
        view.fn_to_sym_binds    = reinterpret_cast<const ckit::sig::FnSymBind*>(kFnToSymBinds);
        view.fn_to_sym_count    = std::size(kFnToSymBinds);
        view.vtbl_deref_descs   = reinterpret_cast<const ckit::sig::VtblDerefDesc*>(kVtblDerefDescs);
        view.vtbl_deref_count   = kVtblDerefCount;
        view.mid_site_descs     = reinterpret_cast<const ckit::sig::MidSiteDesc*>(kMidSiteDescs);
        view.mid_site_count     = std::size(kMidSiteDescs);
        view.multi_rev_rdata    = multi_rev;
        view.multi_rev_count    = std::size(multi_rev);
        view.rev_rdata_descs    = reinterpret_cast<const ckit::sig::RevPtrDesc*>(kRevRdataDescs);
        view.rev_rdata_count    = std::size(kRevRdataDescs);
        view.rev_rdata_fn_descs = reinterpret_cast<const ckit::sig::RevPtrDesc*>(kRevRdataFromFnDescs);
        view.rev_rdata_fn_cnt   = kRevRdataFromFnCount;
        view.vtbl_from_slot     = reinterpret_cast<const ckit::sig::RevPtrDesc*>(kVtblFromSlotDescs);
        view.vtbl_from_cnt      = kVtblFromSlotCount;
        view.rev_data_descs     = reinterpret_cast<const ckit::sig::RevPtrDesc*>(kRevDataDescs);
        view.rev_data_count     = std::size(kRevDataDescs);
        view.struct_off_descs   = reinterpret_cast<const ckit::sig::StructOffDesc*>(kStructOffDescs);
        view.struct_off_count   = std::size(kStructOffDescs);

        ckit::sig::SolveStats sst{};
        ckit::sig::SolveTable(pe, view, sym_rvas, off_vals, sst);
        out.tier0_count        = sst.tier0_count;
        out.tier1_count        = sst.tier1_count;
        out.tier2_count        = sst.tier2_count;
        out.tier3_count        = sst.tier3_count;
        out.lazy_fallback_used = sst.lazy_fallback_used;
        out.t0_ms              = sst.t0_ms;
        out.t1_ctfi_ms         = sst.t1_ctfi_ms;
        out.t2_aob_ms          = sst.t2_aob_ms;
        out.t3_graph_ms        = sst.t3_graph_ms;

        if (sym_rvas[SYM_RVA_UpdateGovName_LoopStart] != 0 && sym_rvas[SYM_RVA_Fn_GetAllGovNames] != 0) {
            const uint32_t site = sym_rvas[SYM_RVA_UpdateGovName_LoopStart];
            const uint8_t* sp = pe.RvaToPtr(site, 5);
            uint32_t tgt = 0;
            if (sp && sig_x64::ExtractCallRel32Target(sp, 5, site, tgt) &&
                tgt == sym_rvas[SYM_RVA_Fn_GetAllGovNames]) {
                std::memcpy(gov_bytes, sp, 5);
            }
        }
    }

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
            cache_cfg, pe.timestamp, pe.size_of_image, pe.checksum, kSigTableHash,
            sym_rvas, off_vals, gov_bytes, sizeof(gov_bytes));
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

}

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

}
