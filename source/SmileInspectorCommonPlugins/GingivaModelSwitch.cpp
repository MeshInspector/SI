#include "GingivaModelSwitch.h"

#include "HistoryActions.h"
#include "SIUIElements.h"
#include "UIUtils.h"

#include "DentalGeometry/RealGingiva/ZeroStageBuilder.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/Jaw.h"
#include "DataModel/RealGingiva.h"

#include "MRViewer/MRAppendHistory.h"

namespace
{

// the model a jaw's combo shows: the fake gingiva first, then the real one under each deformer in enum order
constexpr int cFakeGingivaModelIndex = 0;

std::vector<std::string> sGingivaModelNames()
{
    static_assert(
        magic_enum::enum_count<DataModel::GingivaDeformerType>() == 4, "name every deformer, in enum order" );
    return {
        s_tr( "Fake gingiva" ), s_tr( "Static" ), s_tr( "Laplacian" ), s_tr( "As rigid as possible" ),
        s_tr( "Follows the nearest teeth" ) };
}

std::vector<std::string> sGingivaModelTooltips()
{
    return {
        s_tr( "The artificial gingiva, generated around the teeth on every stage." ),
        s_tr( "The real gingiva, built from the scan, shown as built on every stage." ),
        s_tr( "The real gingiva follows the teeth and smooths the scan." ),
        s_tr( "The real gingiva follows the teeth and keeps the detail of the scan." ),
        s_tr( "Every part of the real gingiva moves as the teeth nearest to it, at the least cost." ) };
}

int sGingivaModelIndex( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    int modelIndex = cFakeGingivaModelIndex;
    if ( DataModel::getJaw( jawPair, jawType )->getGingivaType() == DataModel::GingivaType::RealGingiva )
    {
        const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType );
        const DataModel::GingivaDeformerType deformerType =
            realGingiva ? realGingiva->getDeformerType() : DataModel::GingivaDeformerType::Static;
        modelIndex = cFakeGingivaModelIndex + 1 + static_cast<int>( deformerType );
    }
    return modelIndex;
}

void sSetGingivaModel( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const int modelIndex )
{
    MR::ScopeHistory scope( _t( "Switch the gingiva model" ) );
    if ( modelIndex == cFakeGingivaModelIndex )
    {
        SI::HistoryActions::setJawGingivaTypeWithHistory(
            jawPair, jawType, DataModel::GingivaType::FakeGingiva, _t( "Switch the gingiva model" ) );
    }
    else if ( DataModel::getRealGingiva( jawPair, jawType ) )
    {
        const auto deformerType =
            static_cast<DataModel::GingivaDeformerType>( modelIndex - cFakeGingivaModelIndex - 1 );
        SI::HistoryActions::setRealGingivaDeformerTypeWithHistory(
            jawPair, jawType, deformerType, _t( "Switch the gingiva deformer" ) );
        SI::HistoryActions::setJawGingivaTypeWithHistory(
            jawPair, jawType, DataModel::GingivaType::RealGingiva, _t( "Switch the gingiva model" ) );
    }
}

// Why jaw has no real gingiva at all; empty where one may be built
std::string sNoRealGingivaReason( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    if ( DataModel::getJaw( jawPair, jawType )->getGingivaType() == DataModel::GingivaType::FixedTrimLineGingiva )
        return s_tr( "The gingiva of this case type is cut along a fixed trim line: it has no real gingiva." );
    if ( !RealGingiva::canBuildZeroStage( jawPair, jawType ) )
        return s_tr( "This jaw has no gingiva scan to build the real gingiva from." );
    return {};
}

void sDrawJawModelCombo(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const std::string& idSuffix )
{
    const auto gingivaType = DataModel::getJaw( jawPair, jawType )->getGingivaType();
    const bool isRealGingiva = gingivaType == DataModel::GingivaType::RealGingiva;
    const bool realGingivaBuilt = DataModel::hasZeroStageGingiva( jawPair, jawType );
    const bool notBuiltYet = !isRealGingiva && !realGingivaBuilt;
    const std::string noRealGingivaReason = sNoRealGingivaReason( jawPair, jawType );
    std::vector<std::string> modelNames = sGingivaModelNames();
    std::vector<std::string> modelTooltips = sGingivaModelTooltips();
    if ( !realGingivaBuilt )
    {
        modelNames.resize( 1 );
        modelTooltips.resize( 1 );
    }
    const std::string label = ( jawType == JawType::Upper ? s_tr( "Upper jaw" ) : s_tr( "Lower jaw" ) ) + idSuffix;
    // a jaw set to the real gingiva before one is built shows none at all, and may only go back to the fake one
    int modelIndex = realGingivaBuilt || !isRealGingiva ? sGingivaModelIndex( jawPair, jawType ) : -1;
    // fixed trim line is neither of models combo offers
    const bool fixedTrimLine = gingivaType == DataModel::GingivaType::FixedTrimLineGingiva;
    if ( fixedTrimLine )
        modelIndex = -1;
    ImGui::BeginDisabled( notBuiltYet || !noRealGingivaReason.empty() );
    if ( SI::UI::combo(
             label.c_str(), &modelIndex, modelNames, true, modelTooltips,
             fixedTrimLine ? s_tr( "Gingiva along a fixed trim line" ) : s_tr( "Real gingiva, not built" ) ) )
        sSetGingivaModel( jawPair, jawType, modelIndex );
    ImGui::EndDisabled();
    if ( !noRealGingivaReason.empty() )
        ImGuiHelpers::setDisabledTooltipIfHovered( noRealGingivaReason.c_str() );
    else if ( notBuiltYet )
        ImGuiHelpers::setDisabledTooltipIfHovered(
            _tr( "The real gingiva of this jaw is not built yet: build it in Real Gingiva." ) );
    else
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Which gingiva the jaw shows, and for the real one how it is carried onto the other stages." ) );
}

} // namespace

namespace GingivaModelSwitch
{

void draw( const std::shared_ptr<DataModel::JawPair>& jawPair, const std::string& idSuffix )
{
    SI::UI::sectionHeaderInline( _tr( "Gingiva model" ) );
    for ( const JawType jawType : DataModel::getActiveJawTypes() )
        if ( DataModel::getJaw( jawPair, jawType ) )
            sDrawJawModelCombo( jawPair, jawType, idSuffix );
}

} // namespace GingivaModelSwitch
