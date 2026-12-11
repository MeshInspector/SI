#include "MeasureFeatureDistancePlugin.h"

#include "DeveloperModePlugin.h"
#include "GuiViewPortLimitation.h"
#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "MRViewer/MRImGuiMeasurementIndicators.h"
#include "MRViewer/MRPickPointManager.h"
#include "MRViewer/MRRibbonRegisterItem.h"

#include <unordered_set>

namespace
{

MeasureFeatureDistancePlugin* sInstance{ nullptr };

// Maximum number of points allowed when chain mode is off (a single distance).
constexpr size_t cMaxPointsNoChain = 2;

} // namespace

MeasureFeatureDistancePlugin::MeasureFeatureDistancePlugin() : PluginParent( "Measure Feature Distance" )
{
    sInstance = this;
}

MeasureFeatureDistancePlugin::~MeasureFeatureDistancePlugin() noexcept
{
    sInstance = nullptr;
}

MeasureFeatureDistancePlugin* MeasureFeatureDistancePlugin::instance()
{
    return sInstance;
}

std::string MeasureFeatureDistancePlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    return {};
}

bool MeasureFeatureDistancePlugin::onSmilePluginEnable_()
{
    orderedPoints_.clear();

    pickPointManager_ = std::make_shared<MR::PickPointManager>();

    pickPointManager_->params.writeHistory = true;
    pickPointManager_->params.historyNameSuffix = " (Measure Feature Distance)";

    pickPointManager_->params.surfacePointParams.radiusSizeType =
        MR::SurfacePointWidget::Parameters::PointSizeType::Metrical;
    pickPointManager_->params.surfacePointParams.radius =
        MLHelpers::getConfig<float, "technical.Plugins.MeasureFeatureDistancePlugin.PointRadius">();
    const auto pointColor =
        MLHelpers::getConfig<MR::Color, "technical.Plugins.MeasureFeatureDistancePlugin.PointColor">();
    pickPointManager_->params.ordinaryPointColor = pointColor;
    pickPointManager_->params.lastPointColor = pointColor;
    pickPointManager_->params.widgetDeletePointMod = GLFW_MOD_SHIFT;
    pickPointManager_->params.canAddPoint = []( const std::shared_ptr<MR::VisualObject>& /* obj */,
                                                int /* index */ ) -> bool
    {
        return true;
    };
    pickPointManager_->params.canMovePoint = []( const std::shared_ptr<MR::VisualObject>& /* obj */,
                                                 int /* index */ ) -> bool
    {
        return true;
    };
    pickPointManager_->params.canRemovePoint = []( const std::shared_ptr<MR::VisualObject>& /* obj */,
                                                   int /* index */ ) -> bool
    {
        return true;
    };
    pickPointManager_->params.onPointAdd = [this]( std::shared_ptr<MR::VisualObject> obj, int index )
    {
        if ( !pickPointManager_ )
            return;
        if ( auto widget = pickPointManager_->getPointWidget( obj, index ) )
        {
            for ( const auto& [trackedObj, trackedWidget] : orderedPoints_ )
            {
                if ( trackedWidget == widget )
                    return; // already tracked
            }
            orderedPoints_.emplace_back( std::move( obj ), std::move( widget ) );

            if ( !chainMode_ && orderedPoints_.size() > cMaxPointsNoChain )
                pendingNonChainTrim_ = true;
        }
    };

    dataConnection_ = DataModel::signal().connect(
        []( const Event& event )
        {
            switch ( event.type() )
            {
            case Event::Type::TeethXfChanged:
            case Event::Type::StageChanged:
            case Event::Type::JawPairChanged:
            case Event::Type::TeethMeshChanged:
            case Event::Type::AnimationDataChanged:
                MR::getViewerInstance().incrementForceRedrawFrames();
                break;
            default:
                break;
            }
        } );

    return true;
}

bool MeasureFeatureDistancePlugin::onSmilePluginDisable_()
{
    dataConnection_.disconnect();
    // The manager's destructor removes its own undo/redo actions from the history.
    pickPointManager_.reset();
    orderedPoints_.clear();
    return true;
}

void MeasureFeatureDistancePlugin::toggleChainMode()
{
    chainMode_ = !chainMode_;
}

void MeasureFeatureDistancePlugin::clearPoints()
{
    if ( pickPointManager_ )
        pickPointManager_->clear();
    orderedPoints_.clear();
    pendingNonChainTrim_ = false;
}

void MeasureFeatureDistancePlugin::reconcileOrder_()
{
    if ( !pickPointManager_ )
    {
        orderedPoints_.clear();
        return;
    }

    const auto& contours = pickPointManager_->getSurfaceContours();

    // All widgets currently owned by the manager.
    std::unordered_set<const MR::SurfacePointWidget*> current;
    for ( const auto& [obj, contour] : contours )
        for ( const auto& widget : contour )
            current.insert( widget.get() );

    // Drop points that no longer exist (removed by the user or via undo/redo).
    std::erase_if(
        orderedPoints_, [&]( const PickedRef& ref ) { return current.find( ref.second.get() ) == current.end(); } );

    // Append any widgets that appeared without going through onPointAdd (e.g. redo).
    std::unordered_set<const MR::SurfacePointWidget*> tracked;
    for ( const auto& [obj, widget] : orderedPoints_ )
        tracked.insert( widget.get() );
    for ( const auto& [obj, contour] : contours )
        for ( const auto& widget : contour )
            if ( tracked.find( widget.get() ) == tracked.end() )
                orderedPoints_.emplace_back( obj, widget );
}

void MeasureFeatureDistancePlugin::trimToLatest_()
{
    reconcileOrder_();
    if ( !pickPointManager_ || orderedPoints_.size() <= 1 )
        return;

    // Keep only the most recently added point; remove the others (the previous measurement).
    const PickedRef keep = orderedPoints_.back();
    for ( size_t i = 0; i + 1 < orderedPoints_.size(); ++i )
    {
        const auto& [obj, widget] = orderedPoints_[i];
        if ( !obj || !widget )
            continue;
        const int idx = pickPointManager_->getPointIndex( obj, *widget );
        if ( idx >= 0 )
            pickPointManager_->removePoint( obj, idx );
    }
    orderedPoints_.clear();
    if ( keep.first && keep.second )
        orderedPoints_.push_back( keep );
    reconcileOrder_();
}

void MeasureFeatureDistancePlugin::postDraw_()
{
    if ( pendingNonChainTrim_ )
    {
        trimToLatest_();
        pendingNonChainTrim_ = false;
    }

    reconcileOrder_();

    if ( orderedPoints_.size() < 2 )
        return;

    ImDrawList* const drawList = ImGui::GetBackgroundDrawList();
    MR::ImGuiMeasurementIndicators::Params params;
    params.list = drawList;

    for ( const MR::Viewport& viewport : viewer->viewport_list )
    {
        HelpersUI::LimitImGuiToViewport limit( viewport, { drawList } );

        for ( size_t i = 0; i + 1 < orderedPoints_.size(); ++i )
        {
            const auto& [objA, widgetA] = orderedPoints_[i];
            const auto& [objB, widgetB] = orderedPoints_[i + 1];
            if ( !objA || !objB || !widgetA || !widgetB )
                continue;

            // Skip segments touching objects hidden in this viewport.
            if ( !objA->globalVisibility( viewport.id ) || !objB->globalVisibility( viewport.id ) )
                continue;

            // getCoords() returns local object coordinates, so apply the world xf.
            const MR::Vector3f worldA = objA->worldXf()( widgetA->getCoords() );
            const MR::Vector3f worldB = objB->worldXf()( widgetB->getCoords() );

            MR::ImGuiMeasurementIndicators::Text label = fmt::format( "{:.1f} mm", ( worldB - worldA ).length() );

            MR::ImGuiMeasurementIndicators::distance(
                MR::ImGuiMeasurementIndicators::Element::both, params, transformToScreenCoords( viewport, worldA ),
                transformToScreenCoords( viewport, worldB ), label );
        }
    }
}

void MeasureFeatureDistancePlugin::drawDialog( ImGuiContext* )
{
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
        return SmileBasePlugin::drawDialog( {} );
}

void MeasureFeatureDistancePlugin::drawDialogContent_( ImGuiContext* )
{
    SI::UI::checkbox( _tr( "Chain measurements" ), &chainMode_ );

    reconcileOrder_();

    float total = 0.f;
    for ( size_t i = 0; i + 1 < orderedPoints_.size(); ++i )
    {
        const auto& [objA, widgetA] = orderedPoints_[i];
        const auto& [objB, widgetB] = orderedPoints_[i + 1];
        if ( !objA || !objB || !widgetA || !widgetB )
            continue;

        const MR::Vector3f worldA = objA->worldXf()( widgetA->getCoords() );
        const MR::Vector3f worldB = objB->worldXf()( widgetB->getCoords() );
        const float length = ( worldB - worldA ).length();
        total += length;

        ImGui::Text( "%s %d: %.1f mm", s_tr( "Segment" ).c_str(), (int)i + 1, length );
    }

    if ( orderedPoints_.size() >= 2 )
        ImGui::Text( "%s %.1f mm", s_tr( "Total:" ).c_str(), total );
    else
        ImGui::Text( "%s", _tr( "Click on a surface to place measurement points." ) );

    if ( MR::UI::button( _tr( "Clear" ) ) )
    {
        if ( pickPointManager_ )
            pickPointManager_->clear();
        orderedPoints_.clear();
    }
}

MR_REGISTER_RIBBON_ITEM( MeasureFeatureDistancePlugin )
