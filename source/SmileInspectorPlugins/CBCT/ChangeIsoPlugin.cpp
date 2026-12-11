#include "ChangeIsoPlugin.h"

#include "CbctToolAccess.h"

#include "DataModelUtils/i18n.h"

#include "DataModel/DataModelUtils.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRStringConvert.h"
#include "MRViewer/ImGuiHelpers.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRUIStyle.h"
#include "MRViewer/MRViewer.h"
#include "MRVoxels/MRChangeVoxelsAction.h"
#include "MRVoxels/MRObjectVoxels.h"
#include "MRVoxels/MRVDBConversions.h"

#define DASH "\xE2\x80\x93"

namespace CbctTools
{

using namespace MR;

ChangeIsoPlugin::ChangeIsoPlugin():
    StatePlugin( cChangeIsoItemName, StatePluginTabs::Voxels )
{
}

void ChangeIsoPlugin::drawDialog( ImGuiContext* )
{
    auto menuWidth = 280.0f * UI::scale();
    auto menuHeight = 280.0f * UI::scale();
    auto menuSize = ImVec2( menuWidth, menuHeight );
    ImGui::SetNextWindowSizeConstraints( menuSize, ImVec2( menuSize.x*5.0f, menuSize.y*5.0f ) );
    static ImVec2 changedSize { menuWidth, menuHeight };
    if ( !ImGuiBeginWindow_( { .width = menuWidth,
                               .flags = ImGuiWindowFlags_None,
                               .changedSize = &changedSize } ) )
        return;

    const auto& dims = object_->dimensions();
    size_t totalCount = size_t( dims.x ) * dims.y * dims.z;

    bool dual = object_->getDualMarchingCubes();

    bool needUpdate = false;
    if ( UI::checkbox( _tr("Dual Marching Cubes"), &dual ) )
        needUpdate = true;
    UI::setTooltipIfHovered( _tr("Check to construct iso-surface using Dual Marching Cubes algorithm, "
        "and remove check to construct iso-surface using Standard Marching Cubes algorithm") );

    float iso = editedIso_ ? *editedIso_ : object_->getIsoValue();

    const auto min = object_->histogram().getMin();
    const auto max = object_->histogram().getMax();
    const bool isoChanged = UI::drag<NoUnit>( _tr("Iso-value"), iso, (max - min) / 1000, min, max );
    UI::setTooltipIfHovered( _tr("The surface representing current voxel object will pass via this value in voxels") );
    bool isoDragging = ImGui::IsItemActive();
    if ( isoDragging )
        editedIso_ = iso;
    else
        editedIso_.reset();
    // a programmatic write (UI test engine, MCP) changes the value without activating the item
    needUpdate = ImGui::IsItemDeactivatedAfterEdit() || ( isoChanged && !isoDragging ) || needUpdate;

    if ( getViewerInstance().experimentalFeatures )
    {
        UI::checkbox( _tr("Ratio scale"), &ratioScale_ );
        UI::setTooltipIfHovered( _tr("Scale not depending on total voxels count") );
    }

    const std::vector<size_t>& bins = object_->histogram().getBins();
    size_t maxCount = !bins.empty() ? *std::max_element( bins.begin(), bins.end() ) : 0;
    using ScaleFn = std::function<float( size_t )>;
    constexpr float coef = 80.0f; // 10% line at 0.5 height
    auto logScale = ratioScale_ ?
        ScaleFn( [maxCount] ( size_t count ) -> float { return std::log( float( count ) / float( maxCount ) * coef + 1 ); } ) :
        ScaleFn( [] ( size_t count ) -> float { return count == 0 ? 0.0f : std::log( float( count + 1 ) ); } );
    float maxCountF = logScale( maxCount );

    auto toCountString = []( size_t count ) { return valueToString<NoUnit>( count, { .precision = 4 } ); };
    auto toValueString = []( float value ) { return valueToString<NoUnit>( value, { .precision = 4 } ); };
    auto toPercentString = []( float ratio ) { return valueToString<RatioUnit>( ratio,
                { .sourceUnit = RatioUnit::factor, .targetUnit = RatioUnit::percents, .precision = 4 } ); };

    using ImGui::HistogramGridLine;
    auto size = ImGui::GetContentRegionAvail();
    constexpr size_t gridLines = 11;
    static std::vector<HistogramGridLine> grid( gridLines );
    grid.resize( std::min( maxCount + 1, gridLines ) );
    for ( size_t i{}; i < grid.size(); i++ )
    {
        size_t count = i * maxCount / ( grid.size() - 1 ); // Integer values for grid
        grid[i] = i == 0 ? HistogramGridLine{ 0 } : // Base line
            HistogramGridLine{ logScale( count ), toPercentString( float( count ) / float( totalCount ) ), toCountString( count ) };
    }
    constexpr int gridIndexesSize = 9;
    static std::vector<HistogramGridLine> gridIndexes( gridIndexesSize );
    for ( size_t i{}; i < gridIndexesSize; i++ )
    {
        size_t id = i * ( bins.size() - 1 ) / ( gridIndexesSize - 1 ); // Integer values for grid
        auto [minI, maxI] = object_->histogram().getBinMinMax( id );
        float value = i == 0 ? minI : i == gridIndexesSize - 1 ? maxI : ( minI + maxI ) * 0.5f; // Display min/max
        gridIndexes[i] = { float( id ), toValueString( value ) };
    }
    ImGui::PlotCustomHistogram(
        "Histogram",
        [this, logScale]( int idx )
        {
            return logScale( object_->histogram().getBins()[idx] );
        },
        [this, toValueString, toCountString, toPercentString, totalCount]( int id )
        {
            auto [minI, maxI] = object_->histogram().getBinMinMax( id );
            size_t count = object_->histogram().getBins()[id];
            ImGui::SetTooltip( "%s" DASH "%s : %s (%s)",
                               toValueString( minI ).c_str(), toValueString( maxI ).c_str(),
                               toCountString( count ).c_str(), toPercentString( float( count ) / float( totalCount ) ).c_str() );
        },
        [this, &iso, &needUpdate] ( int id )
        {
            auto [minI, maxI] = object_->histogram().getBinMinMax( id );
            iso = ( minI + maxI ) * 0.5f;
            needUpdate = true;
        },
        int( object_->histogram().getBins().size() ), 0, 0, maxCountF, size,
        int( object_->histogram().getBinId( object_->getIsoValue() ) ),
        isoDragging ? int( object_->histogram().getBinId( iso ) ) : -1,
        gridIndexes, grid );

    if ( needUpdate )
        update_( iso, dual );

    ImGui::EndCustomStatePlugin();
}


std::string ChangeIsoPlugin::isAvailable( const std::vector<std::shared_ptr<const Object>>& ) const
{
    return unavailableReason();
}

bool ChangeIsoPlugin::onEnable_()
{
    // tool takes selected volume: select it for the time of enabling
    DataModel::ResetSelectedObjectsGuard selectionGuard;
    selectFirstVolume();

    object_ = getDepthFirstObject<ObjectVoxels>( &SceneRoot::get(), ObjectSelectivityType::Selected );

    return true;
}

bool ChangeIsoPlugin::onDisable_()
{
    object_ = nullptr;
    editedIso_.reset();

    return true;
}

void ChangeIsoPlugin::update_( float iso, bool dual )
{
    ProgressBar::orderWithMainThreadPostProcessing( "Build Iso-Surface",
                                                    [obj = object_, iso, dual] () -> std::function<void()>
    {
        const auto prevDual = obj->getDualMarchingCubes();
        const bool changingDual = prevDual != dual;
        if ( changingDual )
            obj->setDualMarchingCubes( dual, false );
        auto newSurfaceRes = obj->recalculateIsoSurface( iso, ProgressBar::callBackSetProgress );
        if ( newSurfaceRes.has_value() )
            return [obj, iso, prevDual, changingDual, newSurface = *newSurfaceRes] ()
            {
                SCOPED_HISTORY( _t( "Change Iso-Surface" ) );
                AppendHistory<ChangeIsoAction>( "iso-value", obj );
                if ( changingDual )
                    AppendHistory<ChangeDualMarchingCubesAction>( "dual", obj, prevDual );
                AppendHistory<ChangeSurfaceAction>( "surface", obj );
                if ( auto e = obj->setIsoValue( iso, {}, false ); !e )
                    showError( e.error() );
                obj->updateIsoSurface( newSurface );
            };
        return [error = std::move( newSurfaceRes.error() ), obj, prevDual, changingDual]()
        {
            if ( changingDual )
                obj->setDualMarchingCubes( prevDual, false );
            showError( error );
        };
    } );
}

MR_REGISTER_RIBBON_ITEM( ChangeIsoPlugin )

}
