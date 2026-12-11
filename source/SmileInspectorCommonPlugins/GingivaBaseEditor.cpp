#include "GingivaBaseEditor.h"

#include "HistoryActions.h"
#include "SIUIElements.h"
#include "UIShowModal.h"

#include "DentalGeometry/GingivaGeneration.h"
#include "DentalGeometry/RealGingiva/ZeroStageBuilder.h"

#include "DataModelUtils/i18n.h"

#include "DataModel/CaseObjects.h"

#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRUIStyle.h"

namespace
{

using RebuiltWalls = std::vector<MR::Expected<DataModel::RealGingivaGeometry>>;

std::string sLabel( const std::string& caption, const JawType jawType )
{
    return caption + "##gingivaBase_" + toString( jawType );
}

bool sDrawBaseControls( DataModel::GingivaBaseSettings& base, const JawType jawType )
{
    bool changed = MR::UI::drag<MR::AngleUnit>(
        sLabel( s_tr( "Inclination Angle" ), jawType ).c_str(), base.bottomInclinationAngle, MR::PI_F / 1800,
        -MR::PI_F / 9, MR::PI_F / 9 );
    float baseHeight = -base.baseOcclusalShift;
    changed = MR::UI::drag<MR::LengthUnit>( sLabel( s_tr( "Height" ), jawType ).c_str(), baseHeight, 0.1f ) || changed;
    base.baseOcclusalShift = -baseHeight;
    changed =
        MR::UI::drag<MR::LengthUnit>( sLabel( s_tr( "Width" ), jawType ).c_str(), base.baseWidth, 0.1f ) || changed;
    changed = MR::UI::drag<MR::LengthUnit>( sLabel( s_tr( "Shift" ), jawType ).c_str(), base.baseLingualShift, 0.1f ) ||
        changed;

    const std::string planeLabel = fmt::format( f_tr( "{} Gingiva Base Plane" ), toString( jawType ) );
    if ( auto planeBlock = SI::UI::CollapsingBlock( planeLabel.c_str() ) )
    {
        changed =
            MR::UI::drag<MR::NoUnit>( sLabel( s_tr( "Occlusal" ), jawType ).c_str(), base.occlusalDirection, 0.01f ) ||
            changed;
        changed =
            MR::UI::drag<MR::NoUnit>( sLabel( s_tr( "Origin" ), jawType ).c_str(), base.occlusalPlanePoint, 0.01f ) ||
            changed;
    }
    return changed;
}

RebuiltWalls sRebuildWalls(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<GingivaBaseEdit>& edits )
{
    RebuiltWalls rebuiltWalls;
    for ( size_t editIdx = 0; editIdx < edits.size(); ++editIdx )
    {
        if ( MR::ProgressBar::isCanceled() )
            rebuiltWalls.emplace_back( MR::unexpectedOperationCanceled() );
        else
            rebuiltWalls.emplace_back( RealGingiva::rebuildZeroStageWall( jawPair, edits[editIdx].jawType ) );
        MR::ProgressBar::setProgress( float( editIdx + 1 ) / edits.size() );
    }
    return rebuiltWalls;
}

void sApplyRebuiltWall(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const GingivaBaseEdit& edit,
    MR::Expected<DataModel::RealGingivaGeometry>& rebuiltWall )
{
    if ( !rebuiltWall )
    {
        Logs::warn( "The {} jaw keeps its old gingiva base: {}", toString( edit.jawType ), rebuiltWall.error() );
        DataModel::setGingivaBase( jawPair, edit.jawType, edit.baseBeforeEdit );
        if ( rebuiltWall.error() == MR::stringOperationCanceled() )
            return;
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::Error,
              .name = s_tr( "Gingiva base" ),
              .texts = { fmt::format(
                  f_tr( "The real gingiva of the {} jaw could not be rebuilt on the new base." ),
                  toString( edit.jawType ) ) } } );
        return;
    }
    MR::ScopeHistory scope( _t( "Change the gingiva base" ) );
    MR::AppendHistory<SI::HistoryActions::JawGingivaBaseChanged>(
        _t( "Change the gingiva base" ), jawPair, edit.jawType, edit.baseBeforeEdit );
    MR::AppendHistory<SI::HistoryActions::ZeroStageGeometryChanged>(
        _t( "Change the gingiva base" ), jawPair, edit.jawType );
    DataModel::setZeroStageGeometry( jawPair, edit.jawType, std::move( *rebuiltWall ) );
}

void sApplyRebuiltWalls(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<GingivaBaseEdit>& edits,
    RebuiltWalls& rebuiltWalls )
{
    for ( size_t editIdx = 0; editIdx < edits.size(); ++editIdx )
        sApplyRebuiltWall( jawPair, edits[editIdx], rebuiltWalls[editIdx] );
}

} // namespace

void GingivaBaseEditor::draw( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !jawPair )
        return;
    SI::UI::sectionHeaderInline( _tr( "Gingiva base" ) );
    for ( const JawType jawType : DataModel::getActiveJawTypes() )
    {
        if ( !DataModel::getFakeGingiva( jawPair, jawType ) && !DataModel::hasZeroStageGingiva( jawPair, jawType ) )
            continue;
        SI::UI::sectionHeaderInline( fmt::format( f_tr( "{} jaw gingiva base" ), toString( jawType ) ).c_str() );
        const DataModel::GingivaBaseSettings baseBeforeFrame = SI::getGingivaBaseOfJaw( jawPair, jawType );
        DataModel::GingivaBaseSettings base = baseBeforeFrame;
        if ( !sDrawBaseControls( base, jawType ) )
            continue;
        recordEdit( jawPair, jawType, baseBeforeFrame );
        DataModel::setGingivaBase( jawPair, jawType, base );
    }
}

void GingivaBaseEditor::recordEdit(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DataModel::GingivaBaseSettings& baseBeforeEdit )
{
    if ( pendingJawPair_.lock() != jawPair )
        commitPendingEdits();
    pendingJawPair_ = jawPair;
    if ( std::ranges::none_of(
             pendingEdits_, [jawType]( const GingivaBaseEdit& edit ) { return edit.jawType == jawType; } ) )
        pendingEdits_.push_back( { .jawType = jawType, .baseBeforeEdit = baseBeforeEdit } );
}

bool GingivaBaseEditor::commitReleasedEdits()
{
    // a wall stands under a progress bar, so a drag commits once, when it is let go of
    if ( pendingEdits_.empty() || ImGui::IsAnyItemActive() )
        return false;
    commitPendingEdits();
    return true;
}

void GingivaBaseEditor::commitPendingEdits()
{
    if ( pendingEdits_.empty() )
        return;
    if ( const auto jawPair = pendingJawPair_.lock() )
        commitGingivaBaseEdits( jawPair, pendingEdits_ );
    pendingEdits_.clear();
}

void commitGingivaBaseEdits(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<GingivaBaseEdit>& edits )
{
    std::vector<GingivaBaseEdit> realGingivaEdits;
    for ( const GingivaBaseEdit& edit : edits )
    {
        if ( SI::getGingivaBaseOfJaw( jawPair, edit.jawType ) == edit.baseBeforeEdit )
            continue;
        if ( DataModel::hasZeroStageGingiva( jawPair, edit.jawType ) )
            realGingivaEdits.push_back( edit );
        else
            MR::AppendHistory<SI::HistoryActions::JawGingivaBaseChanged>(
                _t( "Change the gingiva base" ), jawPair, edit.jawType, edit.baseBeforeEdit );
    }
    if ( realGingivaEdits.empty() )
        return;
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Rebuild the real gingiva on its base" ),
        [jawPair, realGingivaEdits]() -> std::function<void()>
        {
            auto rebuiltWalls = std::make_shared<RebuiltWalls>( sRebuildWalls( jawPair, realGingivaEdits ) );
            return [jawPair, realGingivaEdits, rebuiltWalls]
            {
                sApplyRebuiltWalls( jawPair, realGingivaEdits, *rebuiltWalls );
            };
        } );
}
