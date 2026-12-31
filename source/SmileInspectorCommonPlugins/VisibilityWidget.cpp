#include "VisibilityWidget.h"

#include "PluginsManager.h"
#include "SIUIElements.h"
#include "ToothChartPlugin.h"
#include "UIUtils.h"

#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/CaseManagementCreateCase.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "DataModel/Attachment.h"
#include "DataModel/CTTooth.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/Nightguard.h"
#include "DataModel/OriginalScan.h"
#include "DataModel/Pontic.h"
#include "DataModel/SkullBone.h"
#include "DataModel/SkullVoxels.h"
#include "DataModel/Veneer.h"

#include "MRMesh/MRVisualObject.h"
#include "MRViewer/MRUITestEngine.h"

namespace
{

// chart of teeth shown and hidden, as Final Position draws its chart: numbers keep size of design
constexpr char cIndividualVisibilityChartStyle[] = "IndividualVisibilityChart";

// where window of individual teeth or crowns opens: beside its button, as opacity control stands
std::unordered_map<VisibilityType, ImVec2> sIndividualWindowAnchors;

VisibilityWidget::OpenCloseButton* sInstance{ nullptr };

const std::unordered_set<VisibilityType> visibilityIndividualTypes = {
    VisibilityType::IndividualCrowns, VisibilityType::IndividualTeeth };

const std::unordered_set<VisibilityType> visibilityOriginalTypes = {
    VisibilityType::OriginalScans, VisibilityType::UpperOriginalScan, VisibilityType::LowerOriginalScan };

// Values double as RibbonMenuItem registration keys (must stay stable English).
// Mark with _t for xgettext extraction; translate only at display sites.
const std::unordered_map<VisibilityType, std::string_view> visibilityTypeNames = {
    { VisibilityType::UpperJaw, _t( "Upper Jaw" ) },
    { VisibilityType::LowerJaw, _t( "Lower Jaw" ) },
    { VisibilityType::UpperOriginalScan, _t( "Upper Original Scan" ) },
    { VisibilityType::LowerOriginalScan, _t( "Lower Original Scan" ) },
    { VisibilityType::UpperJawScan, _t( "Upper Jaw Scan" ) },
    { VisibilityType::LowerJawScan, _t( "Lower Jaw Scan" ) },
    { VisibilityType::UpperGingivaScan, _t( "Upper Gingiva Scan" ) },
    { VisibilityType::LowerGingivaScan, _t( "Lower Gingiva Scan" ) },
    { VisibilityType::UpperGingiva, _t( "Upper Gingiva" ) },
    { VisibilityType::LowerGingiva, _t( "Lower Gingiva" ) },
    { VisibilityType::UpperCrowns, _t( "Upper Crowns" ) },
    { VisibilityType::LowerCrowns, _t( "Lower Crowns" ) },
    { VisibilityType::UpperTeeth, _t( "Upper Teeth" ) },
    { VisibilityType::LowerTeeth, _t( "Lower Teeth" ) },
    { VisibilityType::UpperPontics, _t( "Upper Pontics" ) },
    { VisibilityType::LowerPontics, _t( "Lower Pontics" ) },
    { VisibilityType::UpperCTTeeth, _t( "Upper CT Teeth" ) },
    { VisibilityType::LowerCTTeeth, _t( "Lower CT Teeth" ) },
    { VisibilityType::UpperVeneerUnits, _t( "Upper Veneer Units" ) },
    { VisibilityType::LowerVeneerUnits, _t( "Lower Veneer Units" ) },
    { VisibilityType::UpperVeneerMinimumThickness, _t( "Upper Veneer Minimum Thickness" ) },
    { VisibilityType::LowerVeneerMinimumThickness, _t( "Lower Veneer Minimum Thickness" ) },
    { VisibilityType::UpperVeneer, _t( "Upper Veneer" ) },
    { VisibilityType::LowerVeneer, _t( "Lower Veneer" ) },
    { VisibilityType::UpperArch, _t( "Upper Arch" ) },
    { VisibilityType::LowerArch, _t( "Lower Arch" ) },
    { VisibilityType::LowerNightguard, _t( "Lower Nightguard" ) },
    { VisibilityType::UpperNightguard, _t( "Upper Nightguard" ) },
    { VisibilityType::OriginalScans, _t( "Original Scans" ) },
    { VisibilityType::JawScans, _t( "Jaw Scans" ) },
    { VisibilityType::GingivaScans, _t( "Gingiva Scans" ) },
    { VisibilityType::Gingivae, _t( "Gingivae" ) },
    { VisibilityType::Crowns, _t( "Crowns" ) },
    { VisibilityType::Fillers, _t( "Fillers" ) },
    { VisibilityType::PrintableModels, _t( "Printable Models" ) },
    { VisibilityType::PrintableMatrices, _t( "Printable Matrices" ) },
    { VisibilityType::Aligners, _t( "Aligners" ) },
    { VisibilityType::Teeth, _t( "Teeth" ) },
    { VisibilityType::Pontics, _t( "Pontics" ) },
    { VisibilityType::CTTeeth, _t( "CT Teeth" ) },
    { VisibilityType::Arches, _t( "Arches" ) },
    { VisibilityType::Nightguards, _t( "Nightguards" ) },
    { VisibilityType::IndividualCrowns, _t( "Individual Crowns" ) },
    { VisibilityType::IndividualTeeth, _t( "Individual Teeth" ) },
    { VisibilityType::UpperFillers, _t( "Upper Fillers" ) },
    { VisibilityType::LowerFillers, _t( "Lower Fillers" ) },
    { VisibilityType::UpperPrintableModels, _t( "Upper Printable Models" ) },
    { VisibilityType::LowerPrintableModels, _t( "Lower Printable Models" ) },
    { VisibilityType::UpperPrintableMatrices, _t( "Upper Printable Matrices" ) },
    { VisibilityType::LowerPrintableMatrices, _t( "Lower Printable Matrices" ) },
    { VisibilityType::UpperAligners, _t( "Upper Aligners" ) },
    { VisibilityType::LowerAligners, _t( "Lower Aligners" ) },
    { VisibilityType::UpperSkullBone, _t( "Upper Bone (Maxilla)" ) },
    { VisibilityType::LowerSkullBone, _t( "Lower Bone (Mandible)" ) },
    { VisibilityType::Attachments, _t( "Show Attachments" ) }, // TODO: remove "Show"
    { VisibilityType::CBCTScan, _t( "CBCT Scan" ) } };

std::string_view sGetVisibilityTypeName( const VisibilityType type )
{
    if ( visibilityTypeNames.contains( type ) )
        return visibilityTypeNames.at( type );
    return std::string_view{};
}

std::optional<VisibilityType> sGetVisibilityTypeFromName( std::string_view name )
{
    static const std::unordered_map<std::string_view, VisibilityType> nameToVisibilityType = []
    {
        std::unordered_map<std::string_view, VisibilityType> result;
        for ( const auto& [type, str] : visibilityTypeNames )
            result.emplace( str, type );
        return result;
    }();

    auto it = nameToVisibilityType.find( name );
    if ( it == nameToVisibilityType.end() )
        return std::nullopt;
    return it->second;
}

struct OpacityPair
{
    VisibilityType upper;
    VisibilityType lower;
    VisibilityType plural; // VisibilityType::_Count means there is no plural enum entry for this pair
};

// Jaw-pair categories that get an opacity slider: Upper/Lower leaf types the slider drives plus the
// plural type used in the combined layout. Other Upper/Lower types are omitted as
// getObjectsByVisibilityType returns no objects for them.
inline constexpr OpacityPair kOpacityPairs[] = {
    { VisibilityType::UpperOriginalScan, VisibilityType::LowerOriginalScan, VisibilityType::OriginalScans },
    { VisibilityType::UpperJawScan, VisibilityType::LowerJawScan, VisibilityType::JawScans },
    { VisibilityType::UpperGingivaScan, VisibilityType::LowerGingivaScan, VisibilityType::GingivaScans },
    { VisibilityType::UpperGingiva, VisibilityType::LowerGingiva, VisibilityType::Gingivae },
    { VisibilityType::UpperCrowns, VisibilityType::LowerCrowns, VisibilityType::Crowns },
    { VisibilityType::UpperTeeth, VisibilityType::LowerTeeth, VisibilityType::Teeth },
    { VisibilityType::UpperPontics, VisibilityType::LowerPontics, VisibilityType::Pontics },
    { VisibilityType::UpperSkullBone, VisibilityType::LowerSkullBone, VisibilityType::_Count },
};

// Looks the input type up in kOpacityPairs. The input may be the Upper, Lower, or plural form of a
// category — they all resolve to the same row.
const OpacityPair* sFindOpacityPair( VisibilityType type )
{
    for ( const auto& p : kOpacityPairs )
        if ( p.upper == type || p.lower == type || p.plural == type )
            return &p;
    return nullptr;
}

bool sAnyVisible( const std::vector<std::shared_ptr<MR::VisualObject>>& objs )
{
    // Only count viewports shown on screen, and use globalVisibility so a hidden parent also counts as
    // hidden — otherwise a "phantom" view would keep the slider on.
    const MR::ViewportMask presentMask = MR::getViewerInstance().getPresentViewports();
    for ( const auto& obj : objs )
        if ( obj && obj->globalVisibility( presentMask ) )
            return true;
    return false;
}

JawType getJawType_( const VisibilityType type )
{
    switch ( type )
    {
    case VisibilityType::UpperJaw:
    case VisibilityType::UpperOriginalScan:
    case VisibilityType::UpperJawScan:
    case VisibilityType::UpperGingivaScan:
    case VisibilityType::UpperGingiva:
    case VisibilityType::UpperCrowns:
    case VisibilityType::UpperFillers:
    case VisibilityType::UpperPrintableModels:
    case VisibilityType::UpperPrintableMatrices:
    case VisibilityType::UpperAligners:
    case VisibilityType::UpperTeeth:
    case VisibilityType::UpperPontics:
    case VisibilityType::UpperCTTeeth:
    case VisibilityType::UpperVeneerUnits:
    case VisibilityType::UpperVeneerMinimumThickness:
    case VisibilityType::UpperVeneer:
    case VisibilityType::UpperArch:
    case VisibilityType::UpperSkullBone:
    case VisibilityType::UpperNightguard:
        return JawType::Upper;
    case VisibilityType::LowerJaw:
    case VisibilityType::LowerOriginalScan:
    case VisibilityType::LowerJawScan:
    case VisibilityType::LowerGingivaScan:
    case VisibilityType::LowerGingiva:
    case VisibilityType::LowerCrowns:
    case VisibilityType::LowerFillers:
    case VisibilityType::LowerPrintableModels:
    case VisibilityType::LowerPrintableMatrices:
    case VisibilityType::LowerAligners:
    case VisibilityType::LowerTeeth:
    case VisibilityType::LowerPontics:
    case VisibilityType::LowerCTTeeth:
    case VisibilityType::LowerVeneerUnits:
    case VisibilityType::LowerVeneerMinimumThickness:
    case VisibilityType::LowerVeneer:
    case VisibilityType::LowerArch:
    case VisibilityType::LowerSkullBone:
    case VisibilityType::LowerNightguard:
        return JawType::Lower;
    default:
        return JawType::Unknown;
    };
}

// Grid of per-jaw layout: buttons config lists for case type, in its order. Which application runs is not asked:
// each says what it shows in its own config
std::vector<VisibilityType> sGetVisibilityTypes()
{
    const auto& activeJawPair = DataModel::getActiveJawPair();
    const Utils::CaseType caseType =
        activeJawPair ? activeJawPair->getCaseType() : CaseManagement::productCaseType( std::nullopt );

    const auto& buttonsPerCaseType = MLHelpers::getConfig<
        std::map<Utils::CaseType, std::vector<std::string>>, "technical.Plugins.VisibilityWidget.buttonsPerCaseType">();
    auto it = buttonsPerCaseType.find( caseType );
    if ( it == buttonsPerCaseType.end() )
    {
        // case type config forgot is no reason to stop: it gets orthodontic buttons, as it always did
        Logs::warn(
            "Visibility: no buttons for case type {}, the orthodontic ones are shown",
            magic_enum::enum_name( caseType ) );
        it = buttonsPerCaseType.find( Utils::CaseType::Orthodontical );
        if ( it == buttonsPerCaseType.end() )
            return {};
    }

    const bool showOriginalScans = MLHelpers::getConfig<bool, "technical.Plugins.VisibilityWidget.showOriginalScans">();
    std::vector<VisibilityType> types;
    types.reserve( it->second.size() );
    for ( const auto& name : it->second )
    {
        const auto type = sGetVisibilityTypeFromName( name );
        if ( !type )
        {
            Logs::warn( "Visibility: the config names an unknown button \"{}\"", name );
            continue;
        }
        if ( !showOriginalScans && visibilityOriginalTypes.contains( *type ) )
            continue;
        types.push_back( *type );
    }
    return types;
}

std::vector<std::shared_ptr<MR::VisualObject>> getObjectsByVisibilityType( const VisibilityType type )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    JawType jawType = getJawType_( type );
    std::vector<std::shared_ptr<MR::VisualObject>> result;

    switch ( type )
    {
    case VisibilityType::UpperOriginalScan:
    case VisibilityType::LowerOriginalScan:
        return { DataModel::getOriginalScan( jawPair, jawType ) };

    case VisibilityType::UpperJawScan:
    case VisibilityType::LowerJawScan:
        return { DataModel::getJawScan( jawPair, jawType ) };

    case VisibilityType::UpperGingivaScan:
    case VisibilityType::LowerGingivaScan:
        return { DataModel::getGingivaScan( jawPair, jawType ) };

    case VisibilityType::UpperGingiva:
    case VisibilityType::LowerGingiva:
        return { DataModel::getGingiva( jawPair, jawType ) };

    case VisibilityType::UpperCrowns:
    case VisibilityType::LowerCrowns:
        {
            auto dentalContainer = DataModel::getCrowns( jawPair, jawType );
            for ( const auto& object : dentalContainer )
                result.push_back( *object );
            return result;
        }

    case VisibilityType::UpperTeeth:
    case VisibilityType::LowerTeeth:
        {
            auto dentalContainer = DataModel::getTeeth( jawPair, jawType );
            for ( const auto& object : dentalContainer )
                result.push_back( *object );
            return result;
        }

    case VisibilityType::UpperPontics:
    case VisibilityType::LowerPontics:
        {
            auto dentalContainer = DataModel::getPontics( jawPair, jawType );
            for ( const auto& object : dentalContainer )
                result.push_back( *object );
            return result;
        }

    case VisibilityType::UpperCTTeeth:
    case VisibilityType::LowerCTTeeth:
        {
            auto dentalContainer = DataModel::getCTTeeth( jawPair, jawType );
            for ( const auto& object : dentalContainer )
                result.push_back( *object );
            return result;
        }

    case VisibilityType::UpperVeneer:
    case VisibilityType::LowerVeneer:
        return { DataModel::getVeneer( jawPair, jawType ) };

    case VisibilityType::LowerNightguard:
    case VisibilityType::UpperNightguard:
        return { DataModel::getNightguard( jawPair, jawType ) };

    case VisibilityType::UpperSkullBone:
    case VisibilityType::LowerSkullBone:
        return { DataModel::getSkullBone( jawPair, jawType ) };

    case VisibilityType::CBCTScan:
        return { DataModel::getCBCT( jawPair ) };

    // ZT TODO: support other objects
    case VisibilityType::UpperJaw:
    case VisibilityType::LowerJaw:
    case VisibilityType::UpperArch:
    case VisibilityType::LowerArch:
    case VisibilityType::UpperVeneerUnits:
    case VisibilityType::LowerVeneerUnits:
    case VisibilityType::UpperVeneerMinimumThickness:
    case VisibilityType::LowerVeneerMinimumThickness:
    case VisibilityType::OriginalScans:
    case VisibilityType::JawScans:
    case VisibilityType::GingivaScans:
    case VisibilityType::Gingivae:
    case VisibilityType::Crowns:
    case VisibilityType::Fillers:
    case VisibilityType::PrintableModels:
    case VisibilityType::PrintableMatrices:
    case VisibilityType::Aligners:
    case VisibilityType::Teeth:
    case VisibilityType::CTTeeth:
    case VisibilityType::Arches:
    case VisibilityType::Nightguards:
    case VisibilityType::UpperFillers:
    case VisibilityType::LowerFillers:
    case VisibilityType::UpperPrintableModels:
    case VisibilityType::LowerPrintableModels:
    case VisibilityType::UpperPrintableMatrices:
    case VisibilityType::LowerPrintableMatrices:
    case VisibilityType::UpperAligners:
    case VisibilityType::LowerAligners:
    case VisibilityType::Attachments:
        return {};
    default:
        return {};
    }
}

/*
bool isViewportTopVisibility_( const size_t index )
{
    const auto countViewports = MR::Viewer::instanceRef().viewport_list.size();
    if ( countViewports == 2 )
        return index == 1;
    if ( countViewports == 4 )
        return index == 2;
    if ( countViewports == 6 )
        return index == 0;

    return false;
}

bool isViewportBottomVisibility_( const size_t index )
{
    const auto countViewports = MR::Viewer::instanceRef().viewport_list.size();
    if ( countViewports == 2 )
        return index == 0;
    if ( countViewports == 4 )
        return index == 3;
    if ( countViewports == 6 )
        return index == 4;

    return false;
}

bool isViewportSupportedJawVisibility_( const JawType jawType, const size_t index )
{
    if ( jawType == JawType::Lower )
    {
        if ( isViewportBottomVisibility_( index ) )
            return false;
        return true;
    }
    if ( isViewportTopVisibility_( index ) )
        return false;
    return true;
}
*/
void setJawVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setJawVisible( on, jawPair, JawType::Upper, viewportMask );
        Visibility::setJawVisible( on, jawPair, JawType::Lower, viewportMask );
        return;
    }
    Visibility::setJawVisible( on, jawPair, jawType, viewportMask );
}

void setOriginalScanVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setOriginalScansVisible( on, jawPair, viewportMask );
        return;
    }
    Visibility::setOriginalScanVisible( on, jawPair, jawType, viewportMask );
}

void setNightguardVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setNightguardsVisible( on, jawPair, viewportMask );
        return;
    }
    Visibility::setNightguardVisible( on, jawPair, jawType, viewportMask );
}

void setJawScanVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setJawScansVisible( on, jawPair, viewportMask );
        return;
    }
    Visibility::setJawScanVisible( on, jawPair, jawType, viewportMask );
}

void setGingivaScanVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setGingivaScansVisible( on, jawPair, viewportMask );
        return;
    }
    Visibility::setGingivaScanVisible( on, jawPair, jawType, viewportMask );
}

void setGingivaVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setGingivasVisible( on, jawPair, viewportMask );
        return;
    }
    Visibility::setGingivaVisible( on, jawPair, jawType, viewportMask );
}

void setCrownsTreeVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setCrownsTreesVisible( on, jawPair, viewportMask );
        return;
    }
    Visibility::setCrownsTreeVisible( on, jawPair, jawType, viewportMask );
}

void setFillersTreeVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setFillersTreesVisible( on, jawPair, viewportMask );
        return;
    }
    Visibility::setFillersTreeVisible( on, jawPair, jawType, viewportMask );
}

void setAttachmentsVisible( const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    Visibility::setAttachmentsVisible( on, jawPair );
}

void setPrintableModelsVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setPrintableModelsVisible( on, jawPair, viewportMask );
        return;
    }
    Visibility::setPrintableModelVisible( on, jawPair, jawType, viewportMask );
}

void setPrintableMatricesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setPrintableMatricesVisible( on, jawPair, viewportMask );
        return;
    }
    Visibility::setPrintableMatrixVisible( on, jawPair, jawType, viewportMask );
}

void setAlignersVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setAlignersVisible( on, jawPair, viewportMask );
        return;
    }
    Visibility::setAlignerVisible( on, jawPair, jawType, viewportMask );
}

void setTeethTreeVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setTeethTreesVisible( on, jawPair, viewportMask );
        return;
    }
    Visibility::setTeethTreeVisible( on, jawPair, jawType, viewportMask );
}
void setPonticsTreeVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setPonticsTreesVisible( on, jawPair, viewportMask );
        return;
    }
    Visibility::setPonticsTreeVisible( on, jawPair, jawType, viewportMask );
}

void setCTTeethTreeVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setCTTeethTreesVisible( on, jawPair, viewportMask );
        return;
    }
    Visibility::setCTTeethTreeVisible( on, jawPair, jawType, viewportMask );
}

void setVeneerUnitsTreeVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setVeneerUnitsTreesVisible( on, jawPair, viewportMask );
        return;
    }
    Visibility::setVeneerUnitsTreeVisible( on, jawPair, jawType, viewportMask );
}

void setVeneerMinimumThicknessVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setVeneerMinimumThicknessesVisible( on, jawPair, viewportMask );
        return;
    }
    Visibility::setVeneerMinimumThicknessVisible( on, jawPair, jawType, viewportMask );
}

void setVeneerVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setVeneersVisible( on, jawPair, viewportMask );
        return;
    }
    Visibility::setVeneerVisible( on, jawPair, jawType, viewportMask );
}

void setArchVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setArchesVisible( on, jawPair, viewportMask );
        return;
    }
    Visibility::setArchVisible( on, jawPair, jawType, viewportMask );
}

void setSkullBoneVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        Visibility::setSkullBonesVisible( on, jawPair, viewportMask );
        return;
    }
    Visibility::setSkullBoneVisible( on, jawPair, jawType, viewportMask );
}

void setCBCTVisible( const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, MR::ViewportMask viewportMask )
{
    Visibility::setCBCTVisible( on, jawPair, viewportMask );
}

bool isJawVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isJawVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isJawVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isJawVisible( jawPair, jawType, viewportMask );
}

bool isNightguardVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isNightguardVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isNightguardVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isNightguardVisible( jawPair, jawType, viewportMask );
}

bool isVeneerVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isVeneerVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isVeneerVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isVeneerVisible( jawPair, jawType, viewportMask );
}

bool isVeneerMinimumThicknessVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isVeneerMinimumThicknessVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isVeneerMinimumThicknessVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isVeneerMinimumThicknessVisible( jawPair, jawType, viewportMask );
}

bool isVeneerUnitsTreeVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isVeneerUnitsTreeVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isVeneerUnitsTreeVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isVeneerUnitsTreeVisible( jawPair, jawType, viewportMask );
}

bool isOriginalScanVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isOriginalScanVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isOriginalScanVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isOriginalScanVisible( jawPair, jawType, viewportMask );
}

bool isJawScanVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isJawScanVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isJawScanVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isJawScanVisible( jawPair, jawType, viewportMask );
}

bool isGingivaScanVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isGingivaScanVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isGingivaScanVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isGingivaScanVisible( jawPair, jawType, viewportMask );
}

bool isGingivaVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isGingivaVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isGingivaVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isGingivaVisible( jawPair, jawType, viewportMask );
}

bool isCrownsTreeVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isCrownsTreeVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isCrownsTreeVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isCrownsTreeVisible( jawPair, jawType, viewportMask );
}

bool isFillersTreeVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isFillersTreeVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isFillersTreeVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isFillersTreeVisible( jawPair, jawType, viewportMask );
}

bool isAnyAttachmentVisible( const std::shared_ptr<DataModel::JawPair>& jawPair, const int stageIdx )
{
    return Visibility::isAnyAttachmentVisible( jawPair, stageIdx );
}

bool isPrintableModelsVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isPrintableModelVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isPrintableModelVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isPrintableModelVisible( jawPair, jawType, viewportMask );
}

bool isPrintableMatricesVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isPrintableMatrixVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isPrintableMatrixVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isPrintableMatrixVisible( jawPair, jawType, viewportMask );
}

bool isAlignersVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isAlignerVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isAlignerVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isAlignerVisible( jawPair, jawType, viewportMask );
}

bool isTeethTreeVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isTeethTreeVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isTeethTreeVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isTeethTreeVisible( jawPair, jawType, viewportMask );
}

bool isPonticsTreeVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isPonticsTreeVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isPonticsTreeVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isPonticsTreeVisible( jawPair, jawType, viewportMask );
}

bool isCTTeethTreeVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isCTTeethTreeVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isCTTeethTreeVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isCTTeethTreeVisible( jawPair, jawType, viewportMask );
}

bool isArchVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isArchVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isArchVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isArchVisible( jawPair, jawType, viewportMask );
}

bool isSkullBoneVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, MR::ViewportMask viewportMask )
{
    if ( jawType == JawType::Unknown )
    {
        return Visibility::isSkullBoneVisible( jawPair, JawType::Upper, viewportMask ) ||
            Visibility::isSkullBoneVisible( jawPair, JawType::Lower, viewportMask );
    }
    return Visibility::isSkullBoneVisible( jawPair, jawType, viewportMask );
}

bool isCBCTVisible( const std::shared_ptr<DataModel::JawPair>& jawPair, MR::ViewportMask viewportMask )
{
    return Visibility::isCBCTVisible( jawPair, viewportMask );
}

} // namespace

VisibilityWidget::VisibilityWidget( const ButtonsWidgetParams& params, const IButtonsWidget* parent )
  : ChildSegmentedButtonsWidget( "Visibility Grid", params, parent )
{
    opacityParams_ = MLHelpers::getConfig<
        VisibilityWidget::OpacityControlParams, "technical.Plugins.VisibilityWidget.OpacityControl">();
}

void VisibilityWidget::resetButtons_()
{
    clearButtons();

    static const MR::RibbonSchema& schema = MR::RibbonSchemaHolder::schema();

    const bool manageVisibilityPerJawSeparately =
        MLHelpers::getConfig<bool, "technical.Plugins.VisibilityWidget.manageVisibilityPerJawSeparately">();
    if ( manageVisibilityPerJawSeparately )
    {
        int pos{ 0 };

        const std::vector<VisibilityType> types = sGetVisibilityTypes();
        for ( const VisibilityType objType : types )
        {
            const auto typeName = sGetVisibilityTypeName( objType );
            const auto it = schema.items.find( typeName );
            if ( it == schema.items.end() )
                continue;

            addButton( { { 1 + pos % 2, pos / 2 }, it->second } );
            ++pos;
        }
    }
    else
    {
        const bool showOriginalScans =
            MLHelpers::getConfig<bool, "technical.Plugins.VisibilityWidget.showOriginalScans">();

        // set the button at the correct position depend on is there original scan or not - use it on 1st row
        int leftPos = 0;

        // 1. type; 2. button position in the grid; 3. extra flag to show
        const std::vector<std::tuple<VisibilityType, MR::Vector2i, bool>> typeToButtonPosition{
            { VisibilityType::UpperJaw, { 1, 0 }, true },
            { VisibilityType::LowerJaw, { 2, 0 }, true },
            { VisibilityType::OriginalScans, showOriginalScans ? MR::Vector2i{ ++leftPos, 1 } : MR::Vector2i{ -1, 1 },
              showOriginalScans },
            { VisibilityType::JawScans, { ++leftPos, 1 }, true },
            { VisibilityType::GingivaScans, { ++leftPos, 1 }, true },
            { VisibilityType::Gingivae, { ++leftPos, 1 }, true },
            { VisibilityType::Crowns, { 1, 2 }, true },
            { VisibilityType::IndividualCrowns, { 2, 2 }, true },
            { VisibilityType::Teeth, { 3, 2 }, true },
            { VisibilityType::IndividualTeeth, { 4, 2 }, true },
            { VisibilityType::CTTeeth, { 5, 2 }, true },
            { VisibilityType::CBCTScan, { 3, 0 }, true },
            { VisibilityType::Fillers, { 4, 0 }, true },
            { VisibilityType::PrintableModels, { 5, 0 }, true },
            { VisibilityType::PrintableMatrices, { 6, 0 }, true },
            { VisibilityType::Aligners, { 7, 0 }, true },
            { VisibilityType::Attachments, { 8, 0 }, true } };

        for ( const auto& [objType, buttonPos, need] : typeToButtonPosition )
        {
            if ( !need )
                continue;

            const auto typeName = sGetVisibilityTypeName( objType );
            const auto it = schema.items.find( typeName );
            if ( it == schema.items.end() )
                continue;

            addButton( { buttonPos, it->second } );
        }
    }
}

void VisibilityWidget::init( MR::Viewer* viewer_ )
{
    resetButtons_();

    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::CaseOpened )
            {
                resetButtons_();
            }
            else if ( event.type() == Event::Type::JawPairChanged ) // EK: if setups have different case types
            {
                resetButtons_();
            }
            else if ( event.type() == Event::Type::ConfigParamsChanged )
            {
                opacityParams_ = MLHelpers::getConfig<
                    VisibilityWidget::OpacityControlParams, "technical.Plugins.VisibilityWidget.OpacityControl">();
            }
        } );

    ChildSegmentedButtonsWidget::init( viewer_ );
}

void VisibilityWidget::shutdown()
{
    ChildSegmentedButtonsWidget::shutdown();

    dataConnection_.disconnect();
}

void VisibilityWidget::draw()
{
    if ( const auto openCloseButton = OpenCloseButton::instance(); openCloseButton->isActive() )
    {
        ChildSegmentedButtonsWidget::draw();
    }
}

void VisibilityWidget::drawButton_( const ButtonData& button ) const
{
    ChildSegmentedButtonsWidget::drawButton_( button );

    if ( const auto type = sGetVisibilityTypeFromName( button.menuItemInfo.item->name() );
         parent_ && ( type == VisibilityType::IndividualTeeth || type == VisibilityType::IndividualCrowns ) )
    {
        const float widthUnscaled = MLHelpers::getConfig<float, "technical.BaseDialogStyle.dialogWidth">();
        sIndividualWindowAnchors[*type] = {
            sideWindowX_( widthUnscaled ) * MR::UI::scale() + MR::ImGuiMV::GetMainViewportShift().x,
            ImGui::GetItemRectMin().y };
    }

    drawOpacityControlWidget_( button );
}

float VisibilityWidget::sideWindowX_( const float widthUnscaled ) const
{
    const float buttonsRowX = calculateWidgetPosition_().x;
    return parent_->getParams().positionOffset.x >= 0
        ? buttonsRowX + getWidth() + parent_->getParams().padding.x + opacityParams_.gapFromMenu
        : buttonsRowX - parent_->getParams().padding.x - opacityParams_.gapFromMenu - widthUnscaled;
}

void VisibilityWidget::drawOpacityControlWidget_( const ButtonData& button ) const
{
    if ( !opacityControlVisible_ )
        return;

    if ( !parent_ )
        return;

    const auto& buttonItem = button.menuItemInfo.item;
    const std::string buttonName = buttonItem->name();
    if ( !opacityParams_.objectsEnable.contains( buttonName ) )
        return;

    const auto buttonType = sGetVisibilityTypeFromName( buttonName );
    if ( !buttonType )
        return;

    const auto* pair = sFindOpacityPair( *buttonType );
    if ( !pair )
        return;

    // Draw once per pair: the Upper (or plural) button is the anchor, the Lower button skips.
    if ( *buttonType == pair->lower )
        return;

    auto upperObjs = getObjectsByVisibilityType( pair->upper );
    auto lowerObjs = getObjectsByVisibilityType( pair->lower );
    const bool upperPresent = !upperObjs.empty();
    const bool lowerPresent = !lowerObjs.empty();
    const bool upperVisible = upperPresent && sAnyVisible( upperObjs );
    const bool lowerVisible = lowerPresent && sAnyVisible( lowerObjs );
    // Show both jaw sliders together; the hidden jaw's slider is disabled. If neither jaw is
    // visible, show nothing at all.
    if ( !upperVisible && !lowerVisible )
        return;

    const float scale = MR::UI::scale();
    const float widgetWidth = opacityParams_.widgetWidth;
    const float widgetHeight = params_.buttonSize.y;

    const float xPos = sideWindowX_( widgetWidth );
    MR::ImGuiMV::SetNextWindowPosMainViewport(
        { xPos * scale, ImGui::GetItemRectMin().y - MR::ImGuiMV::GetMainViewportShift().y }, ImGuiCond_Always );
    ImGui::SetNextWindowSize( ImVec2{ widgetWidth, widgetHeight } * scale );

    const std::string windowId = "##Opacity_" + buttonName;
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoDocking |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoBringToFrontOnFocus;

    ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( 4.f, 4.f ) * scale );
    ImGui::Begin( windowId.c_str(), nullptr, flags );
    // The sliders are named alike for every button, and the test engine tells them apart by its tree, not by the
    // window: two buttons with their opacity open in one frame would register the same entry twice
    const MR::UI::TestEngine::TreeGuard testEngineTree( windowId );

    auto applyAlpha = []( int percent, const std::vector<std::shared_ptr<MR::VisualObject>>& objs )
    {
        const float alpha = percent / 100.0f;
        MR::ViewportProperty<uint8_t> alphaProperty( static_cast<uint8_t>( alpha * 255 ) );
        Logs::info( "Set opacity {}, alphaProperty = {}", percent, alphaProperty.get() );
        for ( const auto& o : objs )
            if ( o )
                o->setGlobalAlphaForAllViewports( alphaProperty );
    };

    auto readPercent = []( const std::vector<std::shared_ptr<MR::VisualObject>>& objs ) -> int
    {
        for ( const auto& o : objs )
            if ( o )
                return int( 100 * ( float( o->getGlobalAlphaForAllViewports().get() ) / 255.f ) );
        return 100;
    };

    const bool perJawSeparately =
        MLHelpers::getConfig<bool, "technical.Plugins.VisibilityWidget.manageVisibilityPerJawSeparately">();

    if ( perJawSeparately )
    {
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        // Both present jaws get a slider; the hidden one is disabled rather than dropped.
        const int sliderCount = ( upperPresent ? 1 : 0 ) + ( lowerPresent ? 1 : 0 );
        const float availWidth = ImGui::GetContentRegionAvail().x;
        const float sliderWidth = sliderCount > 1 ? ( availWidth - spacing ) / 2.f : availWidth;

        bool placedFirst = false;
        if ( upperPresent )
        {
            ImGui::BeginDisabled( !upperVisible );
            int p = readPercent( upperObjs );
            ImGui::SetNextItemWidth( sliderWidth );
            if ( SI::UI::slider( "##OpacityUpper", p, 0, 100, "" ) )
                applyAlpha( p, upperObjs );
            ImGui::EndDisabled();
            if ( !upperVisible )
                ImGuiHelpers::setDisabledTooltipIfHovered( _tr( "Show this jaw to adjust its opacity" ) );
            placedFirst = true;
        }
        if ( lowerPresent )
        {
            if ( placedFirst )
                ImGui::SameLine();
            ImGui::BeginDisabled( !lowerVisible );
            int p = readPercent( lowerObjs );
            ImGui::SetNextItemWidth( sliderWidth );
            if ( SI::UI::slider( "##OpacityLower", p, 0, 100, "" ) )
                applyAlpha( p, lowerObjs );
            ImGui::EndDisabled();
            if ( !lowerVisible )
                ImGuiHelpers::setDisabledTooltipIfHovered( _tr( "Show this jaw to adjust its opacity" ) );
        }
    }
    else
    {
        // Combined mode: one slider drives both jaws, including only the ones currently visible.
        std::vector<std::shared_ptr<MR::VisualObject>> combined;
        combined.reserve( upperObjs.size() + lowerObjs.size() );
        if ( upperVisible )
            combined.insert( combined.end(), upperObjs.begin(), upperObjs.end() );
        if ( lowerVisible )
            combined.insert( combined.end(), lowerObjs.begin(), lowerObjs.end() );

        int p = readPercent( combined );
        ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x );
        if ( SI::UI::slider( "##Opacity", p, 0, 100, "" ) )
            applyAlpha( p, combined );
    }

    ImGui::End();
    ImGui::PopStyleVar();
}

bool VisibilityWidget::opacityControlVisible_ = true;

bool VisibilityWidget::isOpacityControlVisible()
{
    return opacityControlVisible_;
}

void VisibilityWidget::setOpacityControlVisible( bool visible )
{
    opacityControlVisible_ = visible;
}

void VisibilityWidget::toggleOpacityControlVisible()
{
    opacityControlVisible_ = !opacityControlVisible_;
}

VisibilityWidget::OpenCloseButton::OpenCloseButton() : PluginParent( "Visibility" )
{
    sInstance = this;
}

VisibilityWidget::OpenCloseButton::~OpenCloseButton()
{
    shutdown();

    sInstance = nullptr;
}

VisibilityWidget::OpenCloseButton* VisibilityWidget::OpenCloseButton::instance()
{
    return sInstance;
}

VisibilityMenuItem::VisibilityMenuItem( const VisibilityType objType )
  : MR::RibbonMenuItem( std::string( sGetVisibilityTypeName( objType ) ) ), type_{ objType },
    jawType_{ getJawType_( objType ) }
{}

std::string VisibilityMenuItem::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();

    if ( type_ == VisibilityType::UpperJaw || type_ == VisibilityType::LowerJaw )
    {
        if ( const auto checkJawExists = DataModel::checkJawExists( DataModel::getActiveJawPair(), jawType_ );
             !checkJawExists )
            return checkJawExists.error();
    }
    else if (
        type_ == VisibilityType::OriginalScans || type_ == VisibilityType::UpperOriginalScan ||
        type_ == VisibilityType::LowerOriginalScan )
    {
        if ( const auto checkOriginalScanExists =
                 DataModel::checkOriginalScanExists( DataModel::getActiveJawPair(), jawType_ );
             !checkOriginalScanExists )
            return checkOriginalScanExists.error();
    }
    else if (
        type_ == VisibilityType::JawScans || type_ == VisibilityType::UpperJawScan ||
        type_ == VisibilityType::LowerJawScan )
    {
        if ( const auto checkJawScanExists = DataModel::checkJawScanExists( DataModel::getActiveJawPair(), jawType_ );
             !checkJawScanExists )
            return checkJawScanExists.error();
    }
    else if (
        type_ == VisibilityType::GingivaScans || type_ == VisibilityType::UpperGingivaScan ||
        type_ == VisibilityType::LowerGingivaScan )
    {
        if ( const auto checkGingivaScanExists =
                 DataModel::checkGingivaScanExists( DataModel::getActiveJawPair(), jawType_ );
             !checkGingivaScanExists )
            return checkGingivaScanExists.error();
    }
    else if (
        type_ == VisibilityType::Gingivae || type_ == VisibilityType::UpperGingiva ||
        type_ == VisibilityType::LowerGingiva )
    {
        if ( const auto checkGingivaExists = DataModel::checkGingivaExists( DataModel::getActiveJawPair(), jawType_ );
             !checkGingivaExists )
            return checkGingivaExists.error();
    }
    else if (
        type_ == VisibilityType::Crowns || type_ == VisibilityType::UpperCrowns ||
        type_ == VisibilityType::LowerCrowns )
    {
        if ( const auto checkCrownsExists = DataModel::checkCrownsExists( DataModel::getActiveJawPair(), jawType_ );
             !checkCrownsExists )
            return checkCrownsExists.error();
    }
    else if (
        type_ == VisibilityType::Teeth || type_ == VisibilityType::UpperTeeth || type_ == VisibilityType::LowerTeeth )
    {
        if ( const auto checkTeethExists = DataModel::checkTeethExists( DataModel::getActiveJawPair(), jawType_ );
             !checkTeethExists )
            return checkTeethExists.error();
    }
    else if (
        type_ == VisibilityType::Pontics || type_ == VisibilityType::UpperPontics ||
        type_ == VisibilityType::LowerPontics )
    {
        if ( const auto checkPonticsExists = DataModel::checkPonticsExists( DataModel::getActiveJawPair(), jawType_ );
             !checkPonticsExists )
            return checkPonticsExists.error();
    }
    else if (
        type_ == VisibilityType::CTTeeth || type_ == VisibilityType::UpperCTTeeth ||
        type_ == VisibilityType::LowerCTTeeth )
    {
        if ( const auto checkCTTeethExists = DataModel::checkCTTeethExists( DataModel::getActiveJawPair(), jawType_ );
             !checkCTTeethExists )
            return checkCTTeethExists.error();
    }
    else if (
        type_ == VisibilityType::Arches || type_ == VisibilityType::UpperArch || type_ == VisibilityType::LowerArch )
    {
        if ( const auto checkArchExists = DataModel::checkArchExists( DataModel::getActiveJawPair(), jawType_ );
             !checkArchExists )
            return checkArchExists.error();
    }
    else if ( type_ == VisibilityType::UpperVeneer || type_ == VisibilityType::LowerVeneer )
    {
        if ( const auto check = DataModel::checkVeneerExists( DataModel::getActiveJawPair(), jawType_ ); !check )
            return check.error();
    }
    else if ( type_ == VisibilityType::UpperVeneerUnits || type_ == VisibilityType::LowerVeneerUnits )
    {
        if ( const auto check = DataModel::checkVeneerUnitsExists( DataModel::getActiveJawPair(), jawType_ ); !check )
            return check.error();
    }
    else if (
        type_ == VisibilityType::UpperVeneerMinimumThickness || type_ == VisibilityType::LowerVeneerMinimumThickness )
    {
        if ( const auto check = DataModel::checkVeneerMinimumThicknessExists( DataModel::getActiveJawPair(), jawType_ );
             !check )
            return check.error();
    }
    else if ( type_ == VisibilityType::UpperSkullBone || type_ == VisibilityType::LowerSkullBone )
    {
        if ( const auto checkBonesExist = DataModel::checkSkullBoneExists( DataModel::getActiveJawPair(), jawType_ );
             !checkBonesExist )
            return checkBonesExist.error();
    }
    else if ( type_ == VisibilityType::CBCTScan )
    {
        if ( const auto checkCBCTScanExists = DataModel::checkCBCTScanExists( DataModel::getActiveJawPair() );
             !checkCBCTScanExists )
            return checkCBCTScanExists.error();
    }
    else if (
        type_ == VisibilityType::Fillers || type_ == VisibilityType::UpperFillers ||
        type_ == VisibilityType::LowerFillers )
    {
        if ( const auto checkFillersExists = DataModel::checkFillersExists( DataModel::getActiveJawPair(), jawType_ );
             !checkFillersExists )
            return checkFillersExists.error();
    }
    else if (
        type_ == VisibilityType::PrintableModels || type_ == VisibilityType::UpperPrintableModels ||
        type_ == VisibilityType::LowerPrintableModels )
    {
        if ( const auto checkPrintableModelExists =
                 DataModel::checkPrintableModelExists( DataModel::getActiveJawPair(), jawType_ );
             !checkPrintableModelExists )
            return checkPrintableModelExists.error();
    }
    else if (
        type_ == VisibilityType::PrintableMatrices || type_ == VisibilityType::UpperPrintableMatrices ||
        type_ == VisibilityType::LowerPrintableMatrices )
    {
        if ( const auto checkPrintableMatrixExists =
                 DataModel::checkPrintableMatrixExists( DataModel::getActiveJawPair(), jawType_ );
             !checkPrintableMatrixExists )
            return checkPrintableMatrixExists.error();
    }
    else if (
        type_ == VisibilityType::Aligners || type_ == VisibilityType::UpperAligners ||
        type_ == VisibilityType::LowerAligners )
    {
        if ( const auto checkAlignersExists = DataModel::checkAlignerExists( DataModel::getActiveJawPair(), jawType_ );
             !checkAlignersExists )
            return checkAlignersExists.error();
    }
    else if (
        type_ == VisibilityType::Nightguards || type_ == VisibilityType::UpperNightguard ||
        type_ == VisibilityType::LowerNightguard )
    {
        if ( const auto checkNightguardExists =
                 DataModel::checkNightguardExists( DataModel::getActiveJawPair(), jawType_ );
             !checkNightguardExists )
            return checkNightguardExists.error();
    }
    else if ( type_ == VisibilityType::Attachments )
    {
        const int activeStageIndex = DataModel::getActiveStageIndex();
        if ( const auto checkAttachmentsExist =
                 DataModel::checkAttachmentsExists( DataModel::getActiveJawPair(), activeStageIndex );
             !checkAttachmentsExist )
            return checkAttachmentsExist.error();
    }
    return PluginsManager::isNonBlockingPluginAvailable( this );
}

bool VisibilityMenuItem::action()
{
    if ( !isAvailable( {} ).empty() )
        return false;

    const bool currentViewport =
        MLHelpers::getConfig<bool, "technical.Plugins.VisibilityWidget.manageVisibilityOnlyInCurrentViewport">();

    MR::ViewportMask viewportMask = currentViewport ? MR::getViewerInstance().viewport().id : MR::ViewportMask::all();
    const auto& jawPair = DataModel::getActiveJawPair();

    if ( type_ == VisibilityType::UpperJaw || type_ == VisibilityType::LowerJaw )
    {
        setJawVisible( !isJawVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if (
        type_ == VisibilityType::OriginalScans || type_ == VisibilityType::UpperOriginalScan ||
        type_ == VisibilityType::LowerOriginalScan )
    {
        setOriginalScanVisible(
            !isOriginalScanVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if (
        type_ == VisibilityType::JawScans || type_ == VisibilityType::UpperJawScan ||
        type_ == VisibilityType::LowerJawScan )
    {
        setJawScanVisible( !isJawScanVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if (
        type_ == VisibilityType::GingivaScans || type_ == VisibilityType::UpperGingivaScan ||
        type_ == VisibilityType::LowerGingivaScan )
    {
        setGingivaScanVisible(
            !isGingivaScanVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if (
        type_ == VisibilityType::Gingivae || type_ == VisibilityType::UpperGingiva ||
        type_ == VisibilityType::LowerGingiva )
    {
        setGingivaVisible( !isGingivaVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if (
        type_ == VisibilityType::Crowns || type_ == VisibilityType::UpperCrowns ||
        type_ == VisibilityType::LowerCrowns )
    {
        setCrownsTreeVisible(
            !isCrownsTreeVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if (
        type_ == VisibilityType::Teeth || type_ == VisibilityType::UpperTeeth || type_ == VisibilityType::LowerTeeth )
    {
        setTeethTreeVisible( !isTeethTreeVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if (
        type_ == VisibilityType::Pontics || type_ == VisibilityType::UpperPontics ||
        type_ == VisibilityType::LowerPontics )
    {
        setPonticsTreeVisible(
            !isPonticsTreeVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if (
        type_ == VisibilityType::CTTeeth || type_ == VisibilityType::UpperCTTeeth ||
        type_ == VisibilityType::LowerCTTeeth )
    {
        setCTTeethTreeVisible(
            !isCTTeethTreeVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if (
        type_ == VisibilityType::Arches || type_ == VisibilityType::UpperArch || type_ == VisibilityType::LowerArch )
    {
        setArchVisible( !isArchVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if ( type_ == VisibilityType::UpperVeneer || type_ == VisibilityType::LowerVeneer )
    {
        setVeneerVisible( !isVeneerVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if (
        type_ == VisibilityType::UpperVeneerMinimumThickness || type_ == VisibilityType::LowerVeneerMinimumThickness )
    {
        setVeneerMinimumThicknessVisible(
            !isVeneerMinimumThicknessVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if ( type_ == VisibilityType::UpperVeneerUnits || type_ == VisibilityType::LowerVeneerUnits )
    {
        setVeneerUnitsTreeVisible(
            !isVeneerUnitsTreeVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if ( type_ == VisibilityType::UpperSkullBone || type_ == VisibilityType::LowerSkullBone )
    {
        setSkullBoneVisible( !isSkullBoneVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if ( type_ == VisibilityType::CBCTScan )
    {
        setCBCTVisible( !isCBCTVisible( jawPair, viewportMask ), jawPair, viewportMask );
    }
    else if (
        type_ == VisibilityType::Fillers || type_ == VisibilityType::UpperFillers ||
        type_ == VisibilityType::LowerFillers )
    {
        setFillersTreeVisible(
            !isFillersTreeVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if (
        type_ == VisibilityType::PrintableModels || type_ == VisibilityType::UpperPrintableModels ||
        type_ == VisibilityType::LowerPrintableModels )
    {
        setPrintableModelsVisible(
            !isPrintableModelsVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if (
        type_ == VisibilityType::PrintableMatrices || type_ == VisibilityType::UpperPrintableMatrices ||
        type_ == VisibilityType::LowerPrintableMatrices )
    {
        setPrintableMatricesVisible(
            !isPrintableMatricesVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if (
        type_ == VisibilityType::Aligners || type_ == VisibilityType::UpperAligners ||
        type_ == VisibilityType::LowerAligners )
    {
        setAlignersVisible( !isAlignersVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if (
        type_ == VisibilityType::Nightguards || type_ == VisibilityType::UpperNightguard ||
        type_ == VisibilityType::LowerNightguard )
    {
        setNightguardVisible(
            !isNightguardVisible( jawPair, jawType_, viewportMask ), jawPair, jawType_, viewportMask );
    }
    else if ( type_ == VisibilityType::Attachments )
    {
        const int activeStageIndex = DataModel::getActiveStageIndex();
        setAttachmentsVisible( !isAnyAttachmentVisible( jawPair, activeStageIndex ), jawPair );
    }
    return true;
}

bool VisibilityMenuItem::isActive() const
{
    if ( !isAvailable( {} ).empty() )
        return false;

    const bool currentViewport =
        MLHelpers::getConfig<bool, "technical.Plugins.VisibilityWidget.manageVisibilityOnlyInCurrentViewport">();
    MR::ViewportMask viewportMask = currentViewport ? MR::getViewerInstance().viewport().id : MR::ViewportMask::all();
    const auto& jawPair = DataModel::getActiveJawPair();

    if ( type_ == VisibilityType::UpperJaw || type_ == VisibilityType::LowerJaw )
        return isJawVisible( jawPair, jawType_, viewportMask );
    else if (
        type_ == VisibilityType::OriginalScans || type_ == VisibilityType::UpperOriginalScan ||
        type_ == VisibilityType::LowerOriginalScan )
        return isOriginalScanVisible( jawPair, jawType_, viewportMask );
    else if (
        type_ == VisibilityType::JawScans || type_ == VisibilityType::UpperJawScan ||
        type_ == VisibilityType::LowerJawScan )
        return isJawScanVisible( jawPair, jawType_, viewportMask );
    else if (
        type_ == VisibilityType::GingivaScans || type_ == VisibilityType::UpperGingivaScan ||
        type_ == VisibilityType::LowerGingivaScan )
        return isGingivaScanVisible( jawPair, jawType_, viewportMask );
    else if (
        type_ == VisibilityType::Gingivae || type_ == VisibilityType::UpperGingiva ||
        type_ == VisibilityType::LowerGingiva )
        return isGingivaVisible( jawPair, jawType_, viewportMask );
    else if (
        type_ == VisibilityType::Crowns || type_ == VisibilityType::UpperCrowns ||
        type_ == VisibilityType::LowerCrowns )
        return isCrownsTreeVisible( jawPair, jawType_, viewportMask );
    else if (
        type_ == VisibilityType::Teeth || type_ == VisibilityType::UpperTeeth || type_ == VisibilityType::LowerTeeth )
        return isTeethTreeVisible( jawPair, jawType_, viewportMask );
    else if (
        type_ == VisibilityType::Pontics || type_ == VisibilityType::UpperPontics ||
        type_ == VisibilityType::LowerPontics )
        return isPonticsTreeVisible( jawPair, jawType_, viewportMask );
    else if (
        type_ == VisibilityType::CTTeeth || type_ == VisibilityType::UpperCTTeeth ||
        type_ == VisibilityType::LowerCTTeeth )
        return isCTTeethTreeVisible( jawPair, jawType_, viewportMask );
    else if (
        type_ == VisibilityType::Arches || type_ == VisibilityType::UpperArch || type_ == VisibilityType::LowerArch )
        return isArchVisible( jawPair, jawType_, viewportMask );
    else if ( type_ == VisibilityType::UpperVeneer || type_ == VisibilityType::LowerVeneer )
        return isVeneerVisible( jawPair, jawType_, viewportMask );
    else if (
        type_ == VisibilityType::UpperVeneerMinimumThickness || type_ == VisibilityType::LowerVeneerMinimumThickness )
        return isVeneerMinimumThicknessVisible( jawPair, jawType_, viewportMask );
    else if ( type_ == VisibilityType::UpperVeneerUnits || type_ == VisibilityType::LowerVeneerUnits )
        return isVeneerUnitsTreeVisible( jawPair, jawType_, viewportMask );
    else if ( type_ == VisibilityType::UpperSkullBone || type_ == VisibilityType::LowerSkullBone )
        return isSkullBoneVisible( jawPair, jawType_, viewportMask );
    else if ( type_ == VisibilityType::CBCTScan )
        return isCBCTVisible( jawPair, viewportMask );
    else if (
        type_ == VisibilityType::Fillers || type_ == VisibilityType::UpperFillers ||
        type_ == VisibilityType::LowerFillers )
        return DataModel::checkFillersExists( jawPair, jawType_ ) &&
            isFillersTreeVisible( jawPair, jawType_, viewportMask );
    else if (
        type_ == VisibilityType::PrintableModels || type_ == VisibilityType::UpperPrintableModels ||
        type_ == VisibilityType::LowerPrintableModels )
        return DataModel::checkPrintableModelExists( jawPair, jawType_ ) &&
            isPrintableModelsVisible( jawPair, jawType_, viewportMask );
    else if (
        type_ == VisibilityType::PrintableMatrices || type_ == VisibilityType::UpperPrintableMatrices ||
        type_ == VisibilityType::LowerPrintableMatrices )
        return DataModel::checkPrintableMatrixExists( jawPair, jawType_ ) &&
            isPrintableMatricesVisible( jawPair, jawType_, viewportMask );
    else if (
        type_ == VisibilityType::Aligners || type_ == VisibilityType::UpperAligners ||
        type_ == VisibilityType::LowerAligners )
        return DataModel::checkAlignerExists( jawPair, jawType_ ) &&
            isAlignersVisible( jawPair, jawType_, viewportMask );
    else if (
        type_ == VisibilityType::Nightguards || type_ == VisibilityType::UpperNightguard ||
        type_ == VisibilityType::LowerNightguard )
        return DataModel::checkNightguardExists( jawPair, jawType_ ) &&
            isNightguardVisible( jawPair, jawType_, viewportMask );
    else if ( type_ == VisibilityType::Attachments )
    {
        const int activeStageIndex = DataModel::getActiveStageIndex();
        return DataModel::checkAttachmentsExists( jawPair, activeStageIndex ) &&
            isAnyAttachmentVisible( jawPair, activeStageIndex );
    }
    return false;
}

VisibilityIndividualMenuItem::VisibilityIndividualMenuItem( const VisibilityType objType )
  : PluginParent( std::string( sGetVisibilityTypeName( objType ) ) ), type_{ objType }
{}

std::string VisibilityIndividualMenuItem::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();

    if ( type_ == VisibilityType::IndividualCrowns )
    {
        if ( const auto checkCrownsExist = DataModel::checkCrownsExists( DataModel::getActiveJawPair() );
             !checkCrownsExist )
            return checkCrownsExist.error();
    }
    else if ( type_ == VisibilityType::IndividualTeeth )
    {
        if ( const auto checkTeethExist = DataModel::checkTeethExists( DataModel::getActiveJawPair() );
             !checkTeethExist )
            return checkTeethExist.error();
    }

    return "";
}
void VisibilityIndividualMenuItem::drawDialog( ImGuiContext* )
{
    if ( type_ != VisibilityType::IndividualCrowns && type_ != VisibilityType::IndividualTeeth )
        return;

    // Plain window and not plugin's one: that one always draws header. Button that opened it closes it
    const float width = MLHelpers::getConfig<float, "technical.BaseDialogStyle.dialogWidth">() * MR::UI::scale();
    // Opens beside its button each time it appears, moved by hand after that
    if ( const auto anchor = sIndividualWindowAnchors.find( type_ ); anchor != sIndividualWindowAnchors.end() )
        ImGui::SetNextWindowPos( anchor->second, ImGuiCond_Appearing );
    ImGui::SetNextWindowSizeConstraints( { width, 0.f }, { width, FLT_MAX } );

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings;
    if ( ImGui::Begin( ( uiName() + "##IndividualVisibility" ).c_str(), nullptr, flags ) )
    {
        drawIndividualVisibilityChart(
            type_, DataModel::getActiveJawPair(), MR::getViewerInstance().viewport().id,
            ImGui::GetContentRegionAvail().x );
    }
    ImGui::End();
}

bool drawIndividualVisibilityChart(
    const VisibilityType type, const std::shared_ptr<DataModel::JawPair>& jawPair, const MR::ViewportMask viewportMask,
    const float width )
{
    auto* chart = ToothChartPlugin::instance();
    if ( !chart || !jawPair )
        return false;

    const bool teeth = type == VisibilityType::IndividualTeeth;
    bool pressed = false;
    const auto present = [&]( const ToothID toothId )
    {
        return teeth ? bool( DataModel::getTooth( jawPair, toothId ) )
                     : bool( DataModel::getCrown( jawPair, toothId ) );
    };
    const auto visible = [&]( const ToothID toothId )
    {
        return teeth ? Visibility::isToothVisible( jawPair, toothId, viewportMask )
                     : Visibility::isCrownVisible( jawPair, toothId, viewportMask );
    };

    ToothChartBehavior behavior;
    behavior.styleName = cIndividualVisibilityChartStyle;
    // Missing ones as any chart paints them, and not pressed
    behavior.useStatusColors = true;
    behavior.enabled = present;
    // Hidden one tinted grey but pressed, apart from dark missing one; no outline, that is selection
    behavior.faded = [&]( const ToothID toothId )
    {
        return present( toothId ) && !visible( toothId );
    };
    behavior.pressed = [&]( const ToothID toothId )
    {
        pressed = true;
        if ( teeth )
            Visibility::setToothVisible( !visible( toothId ), jawPair, toothId, viewportMask );
        else
            Visibility::setCrownVisible( !visible( toothId ), jawPair, toothId, viewportMask );
    };

    const std::string groupId = teeth ? "IndividualTeethVisibility" : "IndividualCrownsVisibility";
    chart->drawTeethRow( JawType::Upper, width, ImGui::GetCursorPos(), behavior, groupId );
    chart->drawTeethRow( JawType::Lower, width, ImGui::GetCursorPos(), behavior, groupId );
    return pressed;
}

template <VisibilityType T>
class VisibilityMenuItemTemplate : public VisibilityMenuItem
{
public:
    VisibilityMenuItemTemplate() : VisibilityMenuItem( T ) {}
};

template <VisibilityType T>
class VisibilityIndividualMenuItemTemplate : public VisibilityIndividualMenuItem
{
public:
    VisibilityIndividualMenuItemTemplate() : VisibilityIndividualMenuItem( T ) {}
};

#define MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( objVisibilityType ) \
    using _##objVisibilityType = VisibilityMenuItemTemplate<VisibilityType::objVisibilityType>; \
    MR_REGISTER_RIBBON_ITEM( _##objVisibilityType )

MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperJaw )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerJaw )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperOriginalScan )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerOriginalScan )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperJawScan )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerJawScan )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperGingivaScan )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerGingivaScan )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperGingiva )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerGingiva )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperCrowns )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerCrowns )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperTeeth )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerTeeth )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperPontics )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerPontics )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperCTTeeth )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerCTTeeth )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperVeneerUnits )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerVeneerUnits )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperVeneerMinimumThickness )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerVeneerMinimumThickness )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperVeneer )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerVeneer )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperArch )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerArch )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( OriginalScans )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( JawScans )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( GingivaScans )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( Gingivae )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( Crowns )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( Fillers )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( PrintableModels )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( PrintableMatrices )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( Aligners )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( Teeth )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( Pontics )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( CTTeeth )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( Arches )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperFillers )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerFillers )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperPrintableModels )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerPrintableModels )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperPrintableMatrices )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerPrintableMatrices )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperAligners )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerAligners )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperSkullBone )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerSkullBone )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( CBCTScan )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( UpperNightguard )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( LowerNightguard )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( Nightguards )
MR_REGISTER_RIBBON_VISIBILITY_MENU_ITEM( Attachments )

#define MR_REGISTER_RIBBON_INDIVIDUAL_VISIBILITY_MENU_ITEM( objVisibilityType ) \
    using _##objVisibilityType = VisibilityIndividualMenuItemTemplate<VisibilityType::objVisibilityType>; \
    MR_REGISTER_RIBBON_ITEM( _##objVisibilityType )

MR_REGISTER_RIBBON_INDIVIDUAL_VISIBILITY_MENU_ITEM( IndividualCrowns )
MR_REGISTER_RIBBON_INDIVIDUAL_VISIBILITY_MENU_ITEM( IndividualTeeth )

using OpenCloseVisibilityGrid = VisibilityWidget::OpenCloseButton;

MR_REGISTER_RIBBON_ITEM( OpenCloseVisibilityGrid )
