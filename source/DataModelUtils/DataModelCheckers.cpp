#include "DataModelCheckers.h"

#include "CaseManagement.h"
#include "i18n.h"

#include "DataModel/Aligner.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/Filler.h"
#include "DataModel/Fillers.h"
#include "DataModel/JawPair.h"
#include "DataModel/PrintableMatrix.h"
#include "DataModel/PrintableModel.h"
#include "DataModel/Stage.h"

#include "Settings/global_config.h"

namespace
{

MR::Expected<void> checkCrownsForGeneratingVeneersImpl(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const DentalBitset& range )
{
    auto veneersRange = jawPair->product().veneersRange( jawType );
    auto teethInsideVeneerRange = veneersRange & range;
    if ( teethInsideVeneerRange.count() < 2 )
    {
        return MR::unexpected(
            fmt::format(
                "Insufficient data to build veneer. Need at least two segmented teeth inside {} veneer range.",
                toString( jawType ) ) );
    }
    return {};
}

// Builds a fully-translated "no object in setup" message. The object name and jaw are baked into
// the fixed per-jaw strings (noObject / noUpperObject / noLowerObject) so the whole phrase is
// translatable as one unit; the optional stage range is appended as a separate translatable suffix.
std::string sNoObjectInSetupMessage(
    const char* noObject, const char* noUpperObject, const char* noLowerObject,
    const JawType jawType = JawType::Unknown, const int fromStageIndex = -1, const int toStageIndex = -1 )
{
    const std::string base = jawType == JawType::Upper ? s_tr( noUpperObject )
        : jawType == JawType::Lower                    ? s_tr( noLowerObject )
                                                       : s_tr( noObject );
    const std::string stagesStr = fromStageIndex < 0
        ? ""
        : ( toStageIndex < 0 ? fmt::format( f_tr( " on stage {}" ), fromStageIndex )
                             : fmt::format( f_tr( " on stages from {} to {}" ), fromStageIndex, toStageIndex ) );

    return base + stagesStr;
}

} // namespace

namespace DataModel
{

MR::Expected<void> checkCrownsForGeneratingVeneers( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    const auto crowns = DataModel::getCrowns( jawPair, jawType );
    return checkCrownsForGeneratingVeneersImpl( jawPair, jawType, crowns.index() );
}

MR::Expected<void> checkTeethForGeneratingVeneers( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    const auto teeth = DataModel::getTeeth( jawPair, jawType );
    return checkCrownsForGeneratingVeneersImpl( jawPair, jawType, teeth.index() );
}

MR::Expected<void> checkCMSAvailable()
{
    if ( !isCaseOpenedFromCMS() )
        return MR::unexpected( NO_CMS_AVAILABLE_FOR_CASE );

    return {};
}

MR::Expected<void> checkCaseOpened()
{
    if ( !isCaseOpened() )
        return MR::unexpected( s_tr( CHECKER_NO_CASE_OPENED ) );
    return {};
}

MR::Expected<void> checkCaseOpenedFromCMS()
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened;

    if ( !isCaseOpenedFromCMS() )
        return MR::unexpected( CHECKER_NO_CASE_OPENED_FROM_CMS );

    return {};
}

MR::Expected<void> checkCaseEditable()
{
    if ( isCaseLocked() )
        return { MR::unexpected( "Case is locked" ) };
    return {};
}

MR::Expected<void> checkCaseOpenedAndEditable()
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened;
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable;

    return {};
}

bool isRevisionLocked( const std::shared_ptr<JawPair>& jawPair )
{
    if ( jawPair )
        return jawPair->isRevisionLocked();
    return true;
}

MR::Expected<void> checkRevisionEditable( const std::shared_ptr<JawPair>& jawPair )
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened;
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable;

    if ( isRevisionLocked( jawPair ) )
        return MR::unexpected( s_tr( REVISION_IS_LOCKED ) );

    return {};
}

bool isRevisionCanBeUnlocked( const std::shared_ptr<JawPair>& jawPair )
{
    if ( jawPair )
        return jawPair->isRevisionCanBeUnlocked();
    return false;
}

MR::Expected<void> checkRevisionCanBeUnlocked( const std::shared_ptr<JawPair>& jawPair )
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened;
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable;

    if ( !isRevisionCanBeUnlocked( jawPair ) )
        return MR::unexpected( s_tr( REVISION_CANT_BE_UNLOCKED ) );

    return {};
}

MR::Expected<void> checkScansFacialOcclusalAdjusted()
{
    if ( !hasJawPairs() )
        return MR::unexpected( s_tr( NO_SETUP_IN_CASE ) );

    return checkScansFacialOcclusalAdjusted( getActiveJawPair() );
}

MR::Expected<void> checkScansFacialOcclusalAdjusted( const std::shared_ptr<JawPair>& jawPair )
{
    if ( !jawPair )
        return MR::unexpected( s_tr( NO_SETUP_IN_CASE ) );
    if ( !jawPair->getGlobalFacialDirection() || !jawPair->getGlobalOcclusalDirection() )
    {
        return MR::unexpected(
            s_tr( "Facial occlusal directions are not adjusted for " ) + jawPair->getRevisionName() );
    }
    return {};
}

MR::Expected<void> checkJawPairsExists()
{
    if ( !hasJawPairs() )
        return MR::unexpected( s_tr( NO_SETUP_IN_CASE ) );

    return {};
}

MR::Expected<void> checkJawExists( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( jawType == JawType::Unknown )
    {
        if ( getJaw( jawPair, JawType::Upper ) || getJaw( jawPair, JawType::Lower ) )
            return {};
        return MR::unexpected( s_tr( NO_JAW_IN_SETUP ) );
    }
    if ( getJaw( jawPair, jawType ) )
        return {};

    return MR::unexpected( s_tr( jawType == JawType::Upper ? NO_JAW_UPPER_IN_SETUP : NO_JAW_LOWER_IN_SETUP ) );
}

MR::Expected<void> checkBothJawsExist( const std::shared_ptr<JawPair>& jawPair )
{
    if ( getJaw( jawPair, JawType::Upper ) && getJaw( jawPair, JawType::Lower ) )
        return {};
    return MR::unexpected( s_tr( "Both jaws have to exist." ) );
}

MR::Expected<void> checkBothJawsTeethExist( const std::shared_ptr<JawPair>& jawPair )
{
    auto upperTeethExist = checkTeethExists( jawPair, JawType::Upper );
    return upperTeethExist ? checkTeethExists( jawPair, JawType::Lower ) : upperTeethExist;
}

MR::Expected<void> checkOriginalScanExists( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( jawType == JawType::Unknown )
    {
        if ( getOriginalScan( jawPair, JawType::Upper ) || getOriginalScan( jawPair, JawType::Lower ) )
            return {};
        return MR::unexpected( s_tr( NO_ORIGINAL_SCAN_IN_SETUP ) );
    }
    if ( getOriginalScan( jawPair, jawType ) )
        return {};

    return MR::unexpected(
        s_tr( jawType == JawType::Upper ? NO_ORIGINAL_SCAN_UPPER_IN_SETUP : NO_ORIGINAL_SCAN_LOWER_IN_SETUP ) );
}

MR::Expected<void> checkJawScanExists( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( jawType == JawType::Unknown )
    {
        if ( getJawScan( jawPair, JawType::Upper ) || getJawScan( jawPair, JawType::Lower ) )
            return {};
        return MR::unexpected( s_tr( NO_JAW_SCAN_IN_SETUP ) );
    }
    if ( getJawScan( jawPair, jawType ) )
        return {};

    return MR::unexpected(
        s_tr( jawType == JawType::Upper ? NO_JAW_SCAN_UPPER_IN_SETUP : NO_JAW_SCAN_LOWER_IN_SETUP ) );
}

MR::Expected<void> checkGingivaScanExists( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( jawType == JawType::Unknown )
    {
        if ( getGingivaScan( jawPair, JawType::Upper ) || getGingivaScan( jawPair, JawType::Lower ) )
            return {};
        return MR::unexpected( s_tr( NO_GINGIVA_SCAN_IN_SETUP ) );
    }
    if ( getGingivaScan( jawPair, jawType ) )
        return {};

    return MR::unexpected(
        s_tr( jawType == JawType::Upper ? NO_GINGIVA_SCAN_UPPER_IN_SETUP : NO_GINGIVA_SCAN_LOWER_IN_SETUP ) );
}

MR::Expected<void> checkGingivaExists( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    // todo: implement when gingiva object will be implemented
    if ( jawType == JawType::Unknown )
    {
        if ( getGingiva( jawPair, JawType::Upper ) || getGingiva( jawPair, JawType::Lower ) )
            return {};
        return MR::unexpected( s_tr( NO_GINGIVA_IN_SETUP ) );
    }
    if ( getGingiva( jawPair, jawType ) )
        return {};

    return MR::unexpected( s_tr( jawType == JawType::Upper ? NO_GINGIVA_UPPER_IN_SETUP : NO_GINGIVA_LOWER_IN_SETUP ) );
}

MR::Expected<void> checkCrownsExists( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( hasCrowns( jawPair, jawType ) )
        return {};

    return MR::unexpected(
        jawType == JawType::Unknown
            ? s_tr( NO_JAW_SCAN_SEGMENTED )
            : s_tr( jawType == JawType::Upper ? NO_JAW_SCAN_UPPER_SEGMENTED : NO_JAW_SCAN_LOWER_SEGMENTED ) );
}

MR::Expected<void> checkCrownsNoExists( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( !hasCrowns( jawPair, jawType ) )
        return {};

    return MR::unexpected(
        jawType == JawType::Unknown
            ? s_tr( JAW_SCAN_SEGMENTED )
            : s_tr( jawType == JawType::Upper ? JAW_SCAN_UPPER_SEGMENTED : JAW_SCAN_LOWER_SEGMENTED ) );
}

MR::Expected<void> checkTeethExists( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( hasTeeth( jawPair, jawType ) )
        return {};

    return MR::unexpected(
        jawType == JawType::Unknown     ? s_tr( NO_TEETH_IN_SETUP )
            : jawType == JawType::Upper ? s_tr( NO_TEETH_UPPER_IN_SETUP )
                                        : s_tr( NO_TEETH_LOWER_IN_SETUP ) );
}

MR::Expected<void> checkPonticsExists( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( hasPontics( jawPair, jawType ) )
        return {};

    return MR::unexpected(
        jawType == JawType::Unknown     ? s_tr( NO_PONTICS_IN_SETUP )
            : jawType == JawType::Upper ? s_tr( NO_PONTICS_UPPER_IN_SETUP )
                                        : s_tr( NO_PONTICS_LOWER_IN_SETUP ) );
}

MR::Expected<void> checkTeethNoExists( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( !hasTeeth( jawPair, jawType ) )
        return {};

    return MR::unexpected(
        jawType == JawType::Unknown ? "Teeth exist in jaw pair"
                                    : fmt::format( "{} teeth exist in jaw pair", toString( jawType ) ) );
}

MR::Expected<void> checkScansNotSegmented( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( const auto check = checkTeethNoExists( jawPair, jawType ); !check )
        return check;

    return checkCrownsNoExists( jawPair, jawType );
}

MR::Expected<void> checkCTTeethExists( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( hasCTTeeth( jawPair, jawType ) )
        return {};

    return MR::unexpected(
        jawType == JawType::Unknown     ? s_tr( NO_CT_TEETH_IN_SETUP )
            : jawType == JawType::Upper ? s_tr( NO_CT_TEETH_UPPER_IN_SETUP )
                                        : s_tr( NO_CT_TEETH_LOWER_IN_SETUP ) );
}

MR::Expected<void> checkVeneerUnitsExists( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( hasVeneerUnits( jawPair, jawType ) )
        return {};

    return MR::unexpected(
        jawType == JawType::Unknown     ? s_tr( NO_VENEER_UNITS_IN_SETUP )
            : jawType == JawType::Upper ? s_tr( NO_VENEER_UNITS_UPPER_IN_SETUP )
                                        : s_tr( NO_VENEER_UNITS_LOWER_IN_SETUP ) );
}

MR::Expected<void> checkSkullBoneExists( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( jawType == JawType::Unknown )
    {
        if ( getSkullBone( jawPair, JawType::Upper ) || getSkullBone( jawPair, JawType::Lower ) )
            return {};
        return MR::unexpected( s_tr( NO_CT_BONES_IN_SETUP ) );
    }
    if ( getSkullBone( jawPair, jawType ) )
        return {};

    return MR::unexpected( s_tr( jawType == JawType::Upper ? NO_CT_BONE_UPPER_IN_SETUP : NO_CT_BONE_LOWER_IN_SETUP ) );
}

MR::Expected<void> checkArchExists( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( jawType == JawType::Unknown )
    {
        if ( getArch( jawPair, JawType::Upper ) || getArch( jawPair, JawType::Lower ) )
            return {};
        return MR::unexpected( s_tr( NO_ARCH_IN_SETUP ) );
    }
    if ( getArch( jawPair, jawType ) )
        return {};

    return MR::unexpected( s_tr( jawType == JawType::Upper ? NO_ARCH_UPPER_IN_SETUP : NO_ARCH_LOWER_IN_SETUP ) );
}

MR::Expected<void> checkNightguardExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType /*= JawType::Unknown*/ )
{
    if ( jawType == JawType::Unknown )
    {
        if ( getNightguard( jawPair, JawType::Upper ) || getNightguard( jawPair, JawType::Lower ) )
            return {};
        return MR::unexpected( s_tr( NO_NIGHTGUARD_IN_SETUP ) );
    }
    if ( getNightguard( jawPair, jawType ) )
        return {};

    return MR::unexpected(
        s_tr( jawType == JawType::Upper ? NO_NIGHTGUARD_UPPER_IN_SETUP : NO_NIGHTGUARD_LOWER_IN_SETUP ) );
}

MR::Expected<void> checkVeneerExists( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( jawType == JawType::Unknown )
    {
        if ( getVeneer( jawPair, JawType::Upper ) || getVeneer( jawPair, JawType::Lower ) )
            return {};
        return MR::unexpected( s_tr( NO_VENEER_IN_SETUP ) );
    }
    if ( getVeneer( jawPair, jawType ) )
        return {};

    return MR::unexpected( s_tr( jawType == JawType::Upper ? NO_VENEER_UPPER_IN_SETUP : NO_VENEER_LOWER_IN_SETUP ) );
}

MR::Expected<void> checkVeneerMinimumThicknessExists( const std::shared_ptr<JawPair>& jawPair, const JawType jawType )
{
    if ( jawType == JawType::Unknown )
    {
        if ( getVeneerMinimumThickness( jawPair, JawType::Upper ) ||
             getVeneerMinimumThickness( jawPair, JawType::Lower ) )
            return {};
        return MR::unexpected( s_tr( NO_VENEER_MIN_THICKNESS_IN_SETUP ) );
    }
    if ( getVeneerMinimumThickness( jawPair, jawType ) )
        return {};

    return MR::unexpected( s_tr(
        jawType == JawType::Upper ? NO_VENEER_MIN_THICKNESS_UPPER_IN_SETUP : NO_VENEER_MIN_THICKNESS_LOWER_IN_SETUP ) );
}

MR::Expected<void> checkCBCTScanExists( const std::shared_ptr<JawPair>& jawPair )
{
    if ( getCBCT( jawPair ) )
    {
        return {};
    }
    return MR::unexpected( s_tr( "No CBCT scan found" ) );
}

MR::Expected<void> checkAttachmentsExists( const std::shared_ptr<JawPair>& jawPair, const int stageIdx )
{
    for ( const auto& tooth : DataModel::getTeethPresented( jawPair, stageIdx ) )
    {
        const auto attachments = DataModel::getAttachments( tooth );
        if ( !attachments.empty() )
        {
            return {};
        }
    }

    return MR::unexpected( s_tr( NO_ATTACHMENTS_IN_SETUP ) );
}

MR::Expected<void> checkFillersExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType /*= JawType::Unknown*/,
    const int fromStageIndex /*= -1*/, const int toStageIndex /*= -1*/ )
{
    const auto stages = DataModel::getStageMap( jawPair, jawType, fromStageIndex, toStageIndex );
    for ( const auto& [_, stage] : stages )
    {
        if ( auto fillers = stage->find<Fillers>(); fillers )
            if ( fillers->find<Filler>() != nullptr )
                return {};
    };

    return MR::unexpected( sNoObjectInSetupMessage(
        NO_FILLERS_IN_SETUP, NO_FILLERS_UPPER_IN_SETUP, NO_FILLERS_LOWER_IN_SETUP, jawType, fromStageIndex,
        toStageIndex ) );
}

MR::Expected<void> checkAlignerExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType /*= JawType::Unknown*/,
    const int fromStageIndex /*= -1*/, const int toStageIndex /*= -1*/ )
{
    const auto stages = DataModel::getStageMap( jawPair, jawType, fromStageIndex, toStageIndex );
    for ( const auto& [_, stage] : stages )
    {
        if ( auto aligner = stage->find<Aligner>() )
            return {};
    };

    return MR::unexpected( sNoObjectInSetupMessage(
        NO_ALIGNERS_IN_SETUP, NO_ALIGNERS_UPPER_IN_SETUP, NO_ALIGNERS_LOWER_IN_SETUP, jawType, fromStageIndex,
        toStageIndex ) );
}

MR::Expected<void> checkPrintableModelExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType /*= JawType::Unknown*/,
    const int fromStageIndex /*= -1*/, const int toStageIndex /*= -1*/ )
{
    const auto stages = DataModel::getStageMap( jawPair, jawType, fromStageIndex, toStageIndex );
    for ( const auto& [_, stage] : stages )
    {
        if ( auto printableModel = stage->findExactChild<PrintableModel>() )
            return {};
    };

    return MR::unexpected( sNoObjectInSetupMessage(
        NO_PRINTABLE_MODELS_IN_SETUP, NO_PRINTABLE_MODELS_UPPER_IN_SETUP, NO_PRINTABLE_MODELS_LOWER_IN_SETUP, jawType,
        fromStageIndex, toStageIndex ) );
}

MR::Expected<void> checkPrintableMatrixExists(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType /*= JawType::Unknown*/,
    const int fromStageIndex /*= -1*/, const int toStageIndex /*= -1*/ )
{
    const auto stages = DataModel::getStageMap( jawPair, jawType, fromStageIndex, toStageIndex );
    for ( const auto& [_, stage] : stages )
    {
        if ( auto printableMatrix = stage->find<PrintableMatrix>() )
            return {};
    };

    return MR::unexpected( sNoObjectInSetupMessage(
        NO_PRINTABLE_MATRICES_IN_SETUP, NO_PRINTABLE_MATRICES_UPPER_IN_SETUP, NO_PRINTABLE_MATRICES_LOWER_IN_SETUP,
        jawType, fromStageIndex, toStageIndex ) );
}

MR::Expected<void> checkCaseReadyToExportToViewer()
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened;

    for ( int index = 0; index < getJawPairCount(); ++index )
    {
        if ( checkRevisonReadyToExportToViewer( DataModel::getJawPair( index ) ) )
            return {};
    }
    return MR::unexpected( s_tr( NO_REVISIONS_READY_TO_EXPORT_TO_VIEWER ) );
}

MR::Expected<void> checkRevisonReadyToExportToViewer( const std::shared_ptr<JawPair>& jawPair )
{
    if ( const auto check = checkTeethExists( jawPair ); !check )
        return check;

    const bool saveOnlyRevisionsWithFiPosToViewerPreviewFile =
        MLHelpers::getConfig<bool, "technical.Plugins.Save.SaveOnlyRevisionsWithFiPosToViewerPreviewFile">();
    if ( !saveOnlyRevisionsWithFiPosToViewerPreviewFile )
        return {}; // save all revisions

    if ( hasTeethMovement( jawPair ) )
        return {}; // don't skip export of revision

    return MR::unexpected( "No teeth transforms" ); // skip export of revision
}

MR::Expected<std::unordered_set<std::string>> revisionsForViewerPreview(
    const std::unordered_set<std::string>& requested )
{
    std::unordered_set<std::string> ready;
    std::string firstRefusal;
    for ( int index = 0; index < getJawPairCount(); ++index )
    {
        const auto& jawPair = getJawPair( index );
        if ( !jawPair )
            continue;
        if ( !requested.empty() && !requested.contains( jawPair->getUid() ) )
            continue;

        if ( const auto check = checkRevisonReadyToExportToViewer( jawPair ) )
            ready.insert( jawPair->getUid() );
        else if ( firstRefusal.empty() )
            firstRefusal = check.error();
    }

    if ( ready.empty() )
        return MR::unexpected( firstRefusal.empty() ? s_tr( NO_REVISIONS_READY_TO_EXPORT_TO_VIEWER ) : firstRefusal );

    return ready;
}

} // namespace DataModel
