#include "ManualFillersPlugin.h"

#include "ExportLazyPlugin.h"
#include "PointsWidgetConfiguration.h"

#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/StageRangeWidget.h"

#include "SmileInspectorBasicUtils/PlatformUI.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DentalGeometry/ManualFillerGeom.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "DataModel/DataModelUtils.h"
#include "DataModel/Filler.h"
#include "DataModel/FillerData.h"
#include "DataModel/PrintableModel.h"
#include "DataModel/Stage.h"
#include "DataModel/Stages.h"

#include "Geometry/ContourUtils.h"
#include "Geometry/GeometryDumper.h"
#include "Geometry/MeshFixingUtils.h"
#include "Geometry/MeshGeometryUtils.h"

#include "MRMesh/MRConfig.h"
#include "MRMesh/MRExtractIsolines.h"
#include "MRMesh/MRHistoryAction.h"
#include "MRMesh/MRMarkedContour.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRPolylineDecimate.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRSphereObject.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRPickPointManager.h"
#include "MRViewer/MRRibbonRegisterItem.h"
#include "MRVoxels/MROffset.h"

namespace
{
// static constexpr int cGlobalAlphaForFiller = 100;
static constexpr int cGlobalAlphaForPrintableModel = 100;

static constexpr char cFillerColorUserConfigKey[] = "ManualFillers.FillerColor";
static constexpr char cFillerAlphaUserConfigKey[] = "ManualFillers.FillerAlpha";

static std::map<MR::VertId, float> sFindDistanceOverPolyHelper(
    const MR::Polyline3& poly, const MR::EdgeId startEdge, const float maxDist )
{
    std::map<MR::VertId, float> distances;

    MR::EdgeId e = startEdge;
    float dist = 0.f;
    while ( true )
    {
        float edgeLength = poly.edgeLength( e );
        dist += edgeLength;
        if ( dist > maxDist )
        {
            break;
        }
        MR::VertId v = poly.topology.dest( e );
        distances.emplace( v, dist );

        MR::EdgeId eSym = e.sym();
        MR::EdgeId nextConnected = poly.topology.next( eSym );

        if ( nextConnected == eSym )
        {
            break; // current edge has no nextEdge
        }

        if ( nextConnected == startEdge )
        {
            break; // full circle done
        }

        e = nextConnected;
    }

    return distances;
}

static std::map<MR::VertId, float> sFindDistanceOverPoly(
    const MR::Polyline3& poly, const MR::VertId startV, const float maxDist )
{
    std::map<MR::VertId, float> distances;
    const MR::VertBitSet& validVerts = poly.topology.getValidVerts();
    if ( !startV.valid() || !( startV < validVerts.endId() ) || !validVerts.test( startV ) )
        return distances; // startV is not a vertex of this polyline

    MR::EdgeId e1 = poly.topology.edgeWithOrg( startV );
    MR::EdgeId e2 = poly.topology.next( e1 );

    distances = sFindDistanceOverPolyHelper( poly, e1, maxDist );
    std::map<MR::VertId, float> distancesOtherWay = sFindDistanceOverPolyHelper( poly, e2, maxDist );
    for ( auto& [vOther, distOther] : distancesOtherWay )
    {
        if ( auto it = distances.find( vOther ); it != std::end( distances ) )
        {
            float& dist = it->second;
            if ( distOther < dist )
            {
                distOther = dist;
            }
        }
        else
        {
            distances.emplace( vOther, distOther );
        }
    }

    // Also add starting point;
    distances.emplace( startV, 0.f );

    return distances;
}

static std::shared_ptr<MR::ObjectMesh> sMakeSlicePlaneGfx( const MR::Vector3f& c, const MR::Vector3f& mesial )
{
    std::shared_ptr<MR::ObjectMesh> planeGfx = std::make_shared<MR::ObjectMesh>();
    MR::Mesh mesh = GeometryUtils::makeCircle( c, mesial, 10.f, 55 );

    planeGfx->setMesh( std::make_shared<MR::Mesh>( std::move( mesh ) ) );
    planeGfx->setFrontColor( MR::Color::gray(), false );
    planeGfx->setBackColor( MR::Color::gray() );
    planeGfx->setAncillary( true );
    planeGfx->setName( "PlaneGFX" );
    planeGfx->setPickable( true );
    planeGfx->setVisualizeProperty( true, MR::MeshVisualizePropertyType::BordersHighlight, MR::ViewportMask::all() );
    planeGfx->setBordersColor( MR::Color::blue() );
    planeGfx->setGlobalAlpha( 0 );
    return planeGfx;
}

ManualFillersPlugin* sInstance{ nullptr };

bool sRangesOverlap(
    const DataModel::FillerData::Data::StagesRange& a, const DataModel::FillerData::Data::StagesRange& b )
{
    return a.stageStart <= b.stageEnd && b.stageStart <= a.stageEnd;
}

// A modal answer arrives later, so the filler may already belong to a case that is not open any more.
bool sIsUnderActiveJawPair( const DataModel::FillerData& filler )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return false;
    const auto jaw = DataModel::getJaw( jawPair, filler.getJawType() );
    return jaw && filler.parent() == jaw.get();
}

// Undo/redo step for filler editing: snapshots FillerData, swaps it on action() and rebuilds visuals.
class FillerDataHistoryAction : public MR::HistoryAction
{
public:
    FillerDataHistoryAction(
        std::string name, std::shared_ptr<DataModel::FillerData> filler, DataModel::FillerData::Data snapshot )
      : name_( std::move( name ) ), filler_( std::move( filler ) ), snapshot_( std::move( snapshot ) )
    {}

    std::string name() const override { return name_; }

    void action( Type ) override
    {
        auto filler = filler_.lock();
        if ( !filler )
            return;
        std::swap( filler->data, snapshot_ );
        if ( auto* plugin = ManualFillersPlugin::instance(); plugin && plugin->isActive() )
        {
            plugin->rebuildAfterHistory( filler ); // rebuilds visuals and fires the changed signal
        }
        else
        {
            // Plugin not active: notify so the DataModel-rendered filler still refreshes from the data.
            EventDataManualFillerChanged eventData;
            eventData.jawType = filler->getJawType();
            DataModel::signal()( { Event::Type::ManualFillerChanged, &eventData } );
        }
    }

    size_t heapBytes() const override
    {
        size_t bytes = name_.capacity();
        for ( const auto* slice : { &snapshot_.sideA, &snapshot_.sideB, &snapshot_.sideI } )
            bytes += slice->contourPoints.capacity() * sizeof( MR::Vector3f ) + slice->controlPointsBV.capacity() / 8;
        return bytes;
    }
private:
    std::string name_;
    std::weak_ptr<DataModel::FillerData> filler_;
    DataModel::FillerData::Data snapshot_;
};

} // namespace

struct ManualFillersPluginDialogStyle : public BaseDialogStyle
{
    ManualFillersPluginDialogStyle()
    {
        dialogWidth_ = MLHelpers::getConfig<float, "technical.ManualFillersPlugin.DialogStyle.dialogWidth">();
    }
};

ManualFillersPlugin::ManualFillersPlugin() : PluginParent( "Manual Fillers" )
{
    sInstance = this;
}

ManualFillersPlugin::~ManualFillersPlugin()
{
    sInstance = {};
}

ManualFillersPlugin* ManualFillersPlugin::instance()
{
    return sInstance;
}

void ManualFillersPlugin::toggleHideOtherFillers()
{
    pluginParams_.hideInactiveFillers = !pluginParams_.hideInactiveFillers;
    // Visibility is applied every frame in preDraw_.
}

void ManualFillersPlugin::toggleRemoveCentralPlane()
{
    if ( !fillerDataObj_ )
        return;
    const bool currentlyRemoved = fillerDataObj_->data.sideI.contourPoints.empty();
    setActiveFillerCentralRemoved_( !currentlyRemoved );
}

void ManualFillersPlugin::switchToAddFillerMode()
{
    changeMode_( ADD_FILLER );
}

void ManualFillersPlugin::appendFillerEditHistory_(
    const DataModel::FillerData::Data& dataBefore, const std::string& name )
{
    if ( !fillerDataObj_ )
        return;
    if ( fillerDataObj_->data == dataBefore )
        return; // nothing changed, no history step
    if ( const auto& store = MR::HistoryStore::getViewerInstance(); store && store->undoRedoInProgress() )
        return; // do not record while an undo/redo is being applied
    MR::AppendHistory<FillerDataHistoryAction>( name, fillerDataObj_, dataBefore );
}

void ManualFillersPlugin::rebuildAfterHistory( const std::shared_ptr<DataModel::FillerData>& filler )
{
    if ( !filler )
        return;

    if ( fillerDataObj_ == filler && fillerObj_ )
    {
        // The restored filler is the one being edited: rebuild its gfx mesh and edit widgets.
        rebuildActiveFillerEdit_();
    }
    else
    {
        // Not currently edited: rebuild its visual mesh in place (if shown at the active stage).
        for ( auto& [gfx, data] : visualRepresentations_ )
        {
            if ( data != filler )
                continue;
            std::shared_ptr<MR::ObjectMesh> rebuilt = createFillerGfx_( *filler );
            gfx->setMesh( rebuilt->varMesh() );
            gfx->setDirtyFlags( MR::DIRTY_ALL );
            break;
        }
    }

    EventDataManualFillerChanged eventData;
    eventData.jawType = filler->getJawType();
    DataModel::signal()( { Event::Type::ManualFillerChanged, &eventData } );
}

static MR::MarkedContour3f sMakeSplineContourFromControlPoints( const MR::Contour3f& contourControlPoints );

// Current unique control points of a slice's contour (widget coords, closing duplicate dropped), in loop order.
static MR::Contour3f sSliceUniqueControlPoints(
    MR::PickPointManager& manager, const std::shared_ptr<MR::ObjectMesh>& planeGfx )
{
    MR::Contour3f pts;
    if ( !planeGfx )
        return pts;
    for ( const auto& w : manager.getSurfaceContour( planeGfx ) )
        pts.push_back( w->getCoords() );
    if ( pts.size() > 1 && pts.front() == pts.back() )
        pts.pop_back();
    return pts;
}

static MR::Vector3f sClosestPointOnSegment( const MR::Vector3f& p, const MR::Vector3f& a, const MR::Vector3f& b )
{
    const MR::Vector3f ab = b - a;
    const float denom = MR::dot( ab, ab );
    const float t = denom > 0.f ? std::clamp( MR::dot( p - a, ab ) / denom, 0.f, 1.f ) : 0.f;
    return a + t * ab;
}

void ManualFillersPlugin::rebuildSliceControlPoints_( SliceEditData& slice, const MR::Contour3f& uniqueControlPoints )
{
    if ( !slice.spliceData || !slice.pickPointManager || !slice.planeGfx || !slice.objLines )
        return;
    if ( uniqueControlPoints.size() < 3 )
        return;

    // Close the loop so the spline / polyline is a closed contour.
    MR::Contour3f closed = uniqueControlPoints;
    closed.push_back( closed.front() );

    if ( pluginParams_.useSplines )
    {
        MR::MarkedContour3f markedContour = sMakeSplineContourFromControlPoints( closed );
        slice.spliceData->contourPoints = markedContour.contour;
        slice.spliceData->controlPointsBV = markedContour.marks;
    }
    else
    {
        MR::BitSet controlBV( closed.size() );
        for ( size_t i = 0; i + 1 < closed.size(); ++i )
            controlBV.set( i );
        slice.spliceData->contourPoints = closed;
        slice.spliceData->controlPointsBV = std::move( controlBV );
    }

    refreshSliceWidgets_( slice );
}

void ManualFillersPlugin::refreshSliceWidgets_( SliceEditData& slice )
{
    if ( !slice.spliceData || !slice.pickPointManager || !slice.planeGfx || !slice.objLines )
        return;

    *slice.objLines->varPolyline() = MR::Polyline3( slice.spliceData->contourPoints );
    slice.objLines->setDirtyFlags( MR::DIRTY_ALL );

    slice.pickPointManager->clear();
    for ( auto v : slice.spliceData->controlPointsBV )
    {
        const MR::Vector3f& p = slice.spliceData->contourPoints[v];
        slice.pickPointManager->appendPoint(
            slice.planeGfx, slice.planeGfx->meshPtr()->projectPoint( p ).mtp( slice.planeGfx->meshPtr()->topology ) );
    }

    updateFiller_();
}

void ManualFillersPlugin::insertControlPointNonSpline_( SliceEditData& slice, const MR::Vector3f& borderPosLocal )
{
    // Dense contour: mark the nearest dense vertex, do not resample (that flattens the shape).
    const MR::Contour3f& contour = slice.spliceData->contourPoints;
    int bestV = -1;
    float bestD2 = FLT_MAX;
    for ( int v = 0; v + 1 < (int)contour.size(); ++v ) // skip the closing duplicate
    {
        const float d2 = ( contour[v] - borderPosLocal ).lengthSq();
        if ( d2 < bestD2 )
        {
            bestD2 = d2;
            bestV = v;
        }
    }
    if ( bestV < 0 || slice.spliceData->controlPointsBV.test( bestV ) )
        return; // click landed on an existing control point

    const DataModel::FillerData::Data dataBefore =
        fillerDataObj_ ? fillerDataObj_->data : DataModel::FillerData::Data{};
    slice.spliceData->controlPointsBV.set( bestV );
    refreshSliceWidgets_( slice );
    appendFillerEditHistory_( dataBefore, _t( "Add manual filler point" ) );
}

void ManualFillersPlugin::insertControlPointSpline_( SliceEditData& slice, const MR::Vector3f& borderPosLocal )
{
    MR::Contour3f pts = sSliceUniqueControlPoints( *slice.pickPointManager, slice.planeGfx );
    const int n = (int)pts.size();
    if ( n < 2 )
        return;

    // Insert between the two nearest neighbouring control points (loop edges, incl. the closing one).
    int insertBefore = n;
    float bestEdgeD2 = FLT_MAX;
    for ( int i = 0; i < n; ++i )
    {
        const MR::Vector3f proj = sClosestPointOnSegment( borderPosLocal, pts[i], pts[( i + 1 ) % n] );
        const float d2 = ( borderPosLocal - proj ).lengthSq();
        if ( d2 < bestEdgeD2 )
        {
            bestEdgeD2 = d2;
            insertBefore = i + 1;
        }
    }

    const DataModel::FillerData::Data dataBefore =
        fillerDataObj_ ? fillerDataObj_->data : DataModel::FillerData::Data{};
    pts.insert( pts.begin() + insertBefore, borderPosLocal );
    rebuildSliceControlPoints_( slice, pts );
    appendFillerEditHistory_( dataBefore, _t( "Add manual filler point" ) );
}

void ManualFillersPlugin::insertControlPointAtBorderPos_( SliceEditData& slice, const MR::Vector3f& borderPosLocal )
{
    if ( !slice.objLines || !slice.pickPointManager || !slice.planeGfx || !slice.spliceData )
        return;
    if ( pluginParams_.useSplines )
        insertControlPointSpline_( slice, borderPosLocal );
    else
        insertControlPointNonSpline_( slice, borderPosLocal );
}

void ManualFillersPlugin::removeControlPointNonSpline_( SliceEditData& slice, int widgetIndex )
{
    // Widgets are the set bits in order (+ maybe a trailing duplicate); clear the picked mark.
    const int numControl = (int)slice.spliceData->controlPointsBV.count();
    if ( numControl <= 3 )
        return;
    int steps = widgetIndex % numControl;
    auto v = slice.spliceData->controlPointsBV.find_first();
    for ( int k = 0; k < steps; ++k )
        v = slice.spliceData->controlPointsBV.find_next( v );

    const DataModel::FillerData::Data dataBefore =
        fillerDataObj_ ? fillerDataObj_->data : DataModel::FillerData::Data{};
    slice.spliceData->controlPointsBV.reset( v );
    refreshSliceWidgets_( slice );
    appendFillerEditHistory_( dataBefore, _t( "Remove manual filler point" ) );
}

void ManualFillersPlugin::removeControlPointSpline_( SliceEditData& slice, int widgetIndex )
{
    MR::Contour3f pts = sSliceUniqueControlPoints( *slice.pickPointManager, slice.planeGfx );
    if ( pts.size() <= 3 )
        return;
    const int removeIdx = widgetIndex % (int)pts.size(); // trailing closing-duplicate maps to the first point
    const DataModel::FillerData::Data dataBefore =
        fillerDataObj_ ? fillerDataObj_->data : DataModel::FillerData::Data{};
    pts.erase( pts.begin() + removeIdx );
    rebuildSliceControlPoints_( slice, pts );
    appendFillerEditHistory_( dataBefore, _t( "Remove manual filler point" ) );
}

bool ManualFillersPlugin::removeControlPointUnderPick_( const std::shared_ptr<MR::VisualObject>& obj )
{
    if ( !obj )
        return false;

    for ( auto& slice : fillerSlices_ )
    {
        if ( !slice.pickPointManager || !slice.planeGfx || !slice.spliceData )
            continue;
        const auto& widgets = slice.pickPointManager->getSurfaceContour( slice.planeGfx );
        for ( int i = 0; i < (int)widgets.size(); ++i )
        {
            if ( widgets[i]->getPickSphere() != obj )
                continue;
            if ( pluginParams_.useSplines )
                removeControlPointSpline_( slice, i );
            else
                removeControlPointNonSpline_( slice, i );
            return true;
        }
    }
    return false;
}

void ManualFillersPlugin::createDialogStyle_()
{
    style_ = std::make_shared<ManualFillersPluginDialogStyle>();
}

std::shared_ptr<ManualFillersPluginDialogStyle> ManualFillersPlugin::style()
{
    return std::dynamic_pointer_cast<ManualFillersPluginDialogStyle>( style_ );
}

std::string ManualFillersPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable.error();
    if ( const auto checkTeethExists = DataModel::checkTeethExists( DataModel::getActiveJawPair() ); !checkTeethExists )
        return checkTeethExists.error();

    return {};
}

void ManualFillersPlugin::initDataFromConfig_()
{
    pluginParams_ = MLHelpers::getConfig<ManualFillersPluginParams, "technical.ManualFillersPlugin.PluginParams">();

    const auto& userConfig = MR::Config::instance();
    if ( userConfig.hasColor( cFillerColorUserConfigKey ) )
        pluginParams_.fillerColor = userConfig.getColor( cFillerColorUserConfigKey );
    if ( userConfig.hasInt( cFillerAlphaUserConfigKey ) )
        pluginParams_.fillerAlpha = userConfig.getInt( cFillerAlphaUserConfigKey );
}

void ManualFillersPlugin::storeAppearanceInUserConfig_()
{
    auto& userConfig = MR::Config::instance();
    userConfig.setColor( cFillerColorUserConfigKey, pluginParams_.fillerColor );
    userConfig.setInt( cFillerAlphaUserConfigKey, fillerAlphaU8_() );
}

bool ManualFillersPlugin::onSmilePluginEnable_()
{
    SET_BUSY_BLOCK;
    initDataFromConfig_();

    Visibility::setFillersTreeVisible( false, DataModel::getActiveJawPair(), JawType::Unknown );

    for ( auto& [_, model] : DataModel::getPrintableModelsMap( DataModel::getActiveJawPair() ) )
    {
        model->setPickable( true );
        model->setGlobalAlpha( cGlobalAlphaForPrintableModel );
    }
    updateFillersGfxOnStageChange_(); // TODO:: rename?
    changeMode_( ADD_FILLER );
    restoreStateAfterReopen_();
    placeBesideExportDialog_();

    return true;
}

void ManualFillersPlugin::placeBesideExportDialog_()
{
    const auto exportPlugin = ExportLazyPlugin::instance();
    if ( !exportPlugin )
        return;
    // uiName is public on the state plugin and protected on ours
    const auto& exportName = static_cast<const MR::StateBasePlugin&>( *exportPlugin ).uiName();
    const ImGuiWindow* exportWindow = ImGui::FindWindowByName( exportName.c_str() );
    if ( !exportWindow || !exportWindow->Active )
        return;

    // Both dialogs open at the right edge of the scene, so this one would cover the Export it is opened from
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float viewportLeft = ImGui::GetMainViewport()->Pos.x;
    const float x = std::max( viewportLeft, exportWindow->Pos.x - style()->dialogWidth() - gap );
    setDialogWindowPos( ImVec2{ x, exportWindow->Pos.y } );
}

bool ManualFillersPlugin::onSmilePluginDisable_()
{
    clearFillerSelection_();
    for ( auto& [gfx, fillerData] : visualRepresentations_ )
    {
        gfx->detachFromParent();
    }
    visualRepresentations_.clear();

    clearUserInputForAddingMode_();

    fillerSlices_.clear();

    fillerObj_ = nullptr;
    fillerDataObj_ = nullptr;

    for ( auto& [_, model] : DataModel::getPrintableModelsMap( DataModel::getActiveJawPair() ) )
    {
        model->setPickable( true );
        model->setGlobalAlpha( 255 );
    }

    // Flushed here, not at the edit site: a color-picker drag would otherwise write the file every frame.
    MR::Config::instance().writeToFile();
    return true;
}

struct ContourAndPlane
{
    MR::Contour3f contour;
    MR::Plane3f plane; // we do not care about exact direction of plane
};

static ContourAndPlane sContourFromSections(
    const MR::Mesh& mesh, MR::PlaneSections sections, const MR::Plane3f& plane )
{
    ContourAndPlane result;
    if ( !sections.empty() )
    {
        // most probably we have only one contour but better to check and keep largest
        if ( sections.size() > 1 )
        {
            std::partial_sort(
                sections.begin(), sections.begin() + 1, sections.end(),
                []( const MR::SurfacePath& path1, const MR::SurfacePath& path2 ) -> bool
                { return path1.size() > path2.size(); } );
            sections.resize( 1 );
        }

        // Simple inefficient conversion to contour via poly
        MR::Polyline3 poly;
        poly.addFromSurfacePath( mesh, sections.front() );
        result = ContourAndPlane{ std::move( poly.contours().front() ), plane };
    }

    return result;
}

static ContourAndPlane sExtractMainSectionContour( const MR::Mesh& mesh, const MR::Plane3f& plane )
{
    return sContourFromSections( mesh, MR::extractPlaneSections( mesh, plane ), plane );
}

struct SideSectionOffsetParams
{
    float offset = 0.5f; // inward offset (mm)
    float voxelSize = 0.5f; // voxel size (mm) for the offset
    int bisectionSteps = 4; // steps to shrink the offset when the section splits
};

// Inward voxel offset of a crown; returns src unchanged for offset<=0, nullopt on failure.
static std::optional<MR::Mesh> sOffsetCrown( const MR::Mesh& src, float offset, float voxelSize )
{
    if ( offset <= 0.f )
        return src;
    MR::OffsetParameters op;
    op.voxelSize = voxelSize;
    auto offsetResult = MR::offsetMesh( src, -offset, op );
    if ( !offsetResult )
        return std::nullopt;
    return std::move( offsetResult.value() );
}

static ContourAndPlane sExtractContour(
    const DataModel::Tooth& tooth, const MR::Plane3f& localPlane, const SideSectionOffsetParams& offsetParams )
{
    // Use the tooth's own live mesh crown faces; the separate Crown object goes stale after sculpting.
    const auto& crownFaces = tooth.getCrownFaces();
    const MR::FaceBitSet* crownPart = ( crownFaces && crownFaces->any() ) ? &*crownFaces : nullptr;
    MR::Mesh crownMeshCopy;
    crownMeshCopy.addMeshPart( { *tooth.meshPtr(), crownPart } );
    MeshFixingUtils::fillAllHolesComplexWithAvgEdgeSize( crownMeshCopy, false );

    GeometryDumper& dumper = GeometryDumper::getInstance();
    dumper.configureDump();
    constexpr bool doDump = false;

    dumper.dumpMesh( doDump, crownMeshCopy, "crownMeshCopy", __LINE__ );
    dumper.dumpMesh( doDump, *tooth.meshPtr(), "toothMesh", __LINE__ );
    dumper.dumpPlane( doDump, localPlane.n, localPlane.project( {} ), 100.f, "localPlane", __LINE__ );

    // Connected (pre-offset) crown: sectioning it always yields a single full-outline loop.
    const MR::Mesh crownConnected = std::move( crownMeshCopy );

    // Bisect to the largest inward offset (<= desired) whose section stays a single loop; reuse its sections.
    MR::Mesh sectionMesh;
    MR::PlaneSections sectionMeshSections;
    bool haveSection = false;

    if ( auto full = sOffsetCrown( crownConnected, offsetParams.offset, offsetParams.voxelSize ) )
    {
        MR::PlaneSections s = MR::extractPlaneSections( *full, localPlane );
        if ( s.size() == 1 )
        {
            sectionMesh = std::move( *full );
            sectionMeshSections = std::move( s );
            haveSection = true;
        }
    }

    if ( !haveSection )
    {
        float lo = 0.f; // known single-loop offset
        float hi = offsetParams.offset; // splits the section
        for ( int i = 0; i < offsetParams.bisectionSteps; ++i )
        {
            const float mid = 0.5f * ( lo + hi );
            auto m = sOffsetCrown( crownConnected, mid, offsetParams.voxelSize );
            MR::PlaneSections s = m ? MR::extractPlaneSections( *m, localPlane ) : MR::PlaneSections{};
            if ( m && s.size() == 1 )
            {
                lo = mid;
                sectionMesh = std::move( *m );
                sectionMeshSections = std::move( s );
                haveSection = true;
            }
            else
            {
                hi = mid;
            }
        }
    }

    // Fallback: no offset kept a single loop, section the connected crown (guaranteed single loop).
    ContourAndPlane result = haveSection
        ? sContourFromSections( sectionMesh, std::move( sectionMeshSections ), localPlane )
        : sExtractMainSectionContour( crownConnected, localPlane );

    if ( result.contour.empty() )
    {
        // Nothing we can do
        Logs::trace( "Empty section of tooth" ); // May be we do not need this log
        return {};
    }

    return result;
}

static ContourAndPlane sExtractContour( const DataModel::Tooth& tooth, const SideSectionOffsetParams& offsetParams )
{
    MR::Vector3f c = tooth.getOrigin(); // mesh.findCenterFromPoints();
    MR::Vector3f mesial = tooth.getMesialDirection();
    MR::Plane3f plane = MR::Plane3f::fromDirAndPt( mesial, c );

    return sExtractContour( tooth, plane, offsetParams );
}

static MR::VertBitSet sSelectControlPoints( const MR::Contour3f& contour, const int N )
{
    assert( contour.front() == contour.back() ); // MR way contour determined as closed this way

    MR::Polyline3 poly( contour );
    assert( poly.topology.numValidVerts() == contour.size() - 1 ); // last closing point is not a point in created poly

    MR::DecimatePolylineSettings3 decimateSettings;
    decimateSettings.maxError = FLT_MAX;
    decimateSettings.maxDeletedVertices = (int)contour.size() - N;
    decimateSettings.optimizeVertexPos = false;
    MR::decimatePolyline( poly, decimateSettings );
    return poly.topology.getValidVerts();
}

static MR::Contour3f sKeepNPoints( const MR::Contour3f& contour, const int N )
{
    MR::Contour3f result = contour;
    MR::DecimatePolylineSettings3 decimateSettings;
    decimateSettings.maxError = FLT_MAX;
    decimateSettings.maxDeletedVertices = (int)contour.size() - N;
    MR::decimateContour( result, decimateSettings );
    return result;
}

static MR::MarkedContour3f sMakeSplineContourFromControlPoints( const MR::Contour3f& contourControlPoints )
{
    MR::SplineSettings splineSettings;
    splineSettings.samplingStep = 0.1f; // mm;
    return MR::makeSpline( contourControlPoints, splineSettings );
}

std::shared_ptr<MR::PickPointManager> ManualFillersPlugin::makePickPointManager_(
    DataModel::FillerData::Data::SliceData& spliceData, // data of existing object!
    std::shared_ptr<MR::ObjectMesh> planeGfx, MR::ObjectLines& objLines )
{
    // Strip any control mark on the contour's duplicate last index (not a Polyline vertex; would crash the move).
    if ( !pluginParams_.useSplines && spliceData.contourPoints.size() >= 2 )
    {
        const size_t dupIdx = spliceData.contourPoints.size() - 1;
        if ( dupIdx < spliceData.controlPointsBV.size() )
            spliceData.controlPointsBV.reset( dupIdx );
    }

    std::shared_ptr<MR::PickPointManager> pickPointManager = std::make_shared<MR::PickPointManager>();
    // Plugin owns undo/redo (FillerDataHistoryAction); disable the manager's own per-widget history.
    pickPointManager->params.writeHistory = false;
    pickPointManager->params.surfacePointParams.radiusSizeType =
        MR::SurfacePointWidget::Parameters::PointSizeType::Metrical;
    pickPointManager->params.surfacePointParams.radius = 0.1f; // style()->editSphereRadius;
    pickPointManager->params.ordinaryPointColor = MR::Color::purple(); // style()->editSphereColor;
    pickPointManager->params.lastPointColor = MR::Color::purple(); // style()->editSphereColor;
    pickPointManager->params.surfacePointParams.activeColor = MR::Color::green(); ////style()->editSphereActiveColor;
    pickPointManager->params.surfacePointParams.hoveredColor =
        MR::Color::yellow(); // //style()->editSphereHoveredColor;
    // Add/remove is plugin-side (clean rebuild); disable the manager's tearing mouse add/remove.
    pickPointManager->params.canAddPoint = []( const std::shared_ptr<MR::VisualObject>&, int ) -> bool
    {
        return false;
    };
    pickPointManager->params.canRemovePoint = []( const std::shared_ptr<MR::VisualObject>&, int ) -> bool
    {
        return false;
    };

    pickPointManager->params.onPointMove =
        [this, &spliceData, &objLines, &planeGfx = *planeGfx,
         &ppManager = *pickPointManager]( std::shared_ptr<MR::VisualObject> o, int index ) -> bool
    {
        movedDuringDrag_ = true;
        const auto& surfaceContour = ppManager.getSurfaceContour( o );

        MR::Contour3f points;
        for ( auto& sp : surfaceContour )
        {
            points.emplace_back( sp->getCoords() );
        }

        // A closed contour needs at least 3 control points; fewer would blow up spline resampling.
        if ( points.size() < 3 )
            return true;

        if ( pluginParams_.useSplines )
        {
            MR::MarkedContour3f markedContour = sMakeSplineContourFromControlPoints( points );
            spliceData.contourPoints = markedContour.contour;
            spliceData.controlPointsBV = markedContour.marks;

            *objLines.varPolyline() = MR::Polyline3( markedContour.contour );
            objLines.setDirtyFlags( MR::DIRTY_ALL );
        }
        else
        {
            MR::Vector3f newPos = ppManager.getPointWidget( o, index )->getCoords();
            const int numControl = (int)spliceData.controlPointsBV.count();
            if ( numControl == 0 )
                return true;
            // Map a trailing closing-duplicate widget back to the first control point.
            int steps = index % numControl;
            auto v = spliceData.controlPointsBV.find_first();
            while ( steps-- > 0 )
            {
                v = spliceData.controlPointsBV.find_next( v );
            }

            MR::Vector3f moveControl = newPos - spliceData.contourPoints[v];

            MR::Polyline3 poly( spliceData.contourPoints ); // for geodesic distance over the contour
            constexpr float cMaxDist = 2.f; // mm
            // The duplicate last index is not a polyline vertex; geometrically it is the first.
            const MR::VertId startV = ( v + 1 == spliceData.contourPoints.size() ) ? MR::VertId( 0 ) : MR::VertId( v );
            std::map<MR::VertId, float> distances = sFindDistanceOverPoly( poly, startV, cMaxDist );
            for ( auto& [vertex, dist] : distances )
            {
                float q = 0.5f * ( 1.f + std::cos( MR::PI_F * dist / cMaxDist ) );
                spliceData.contourPoints[vertex] += q * moveControl;
            }

            // Also enforce MR marker of closed loop! ( poly does not have it)
            spliceData.contourPoints.back() = spliceData.contourPoints.front();

            *objLines.varPolyline() = MR::Polyline3( spliceData.contourPoints );
            objLines.setDirtyFlags( MR::DIRTY_ALL );

            // Yet need to update spheres in pickpoint manager
            int widgetIndex = 0;
            for ( auto controlPointVertex : spliceData.controlPointsBV )
            {
                MR::Vector3f p = spliceData.contourPoints[controlPointVertex];
                auto widget = ppManager.getPointWidget( o, widgetIndex );
                if ( !widget ) // widget contour may be one shorter (dropped closed-loop duplicate)
                    break;
                widget->setCurrentPosition( planeGfx.meshPtr()->projectPoint( p ).mtp( planeGfx.meshPtr()->topology ) );
                ++widgetIndex;
            }
        }

        updateFiller_();

        return true;
    };

    // Arm only the dragged point's disk for its drag; disks are otherwise non-pickable (overlap would shadow).
    pickPointManager->params.onPointMoveStart = [this]( std::shared_ptr<MR::VisualObject> o, int )
    {
        draggingPoint_ = true;
        movedDuringDrag_ = false;
        if ( fillerDataObj_ )
            dataBeforeEdit_ = fillerDataObj_->data; // snapshot for undo of this drag
        for ( auto& slice : fillerSlices_ )
            if ( slice.planeGfx )
                slice.planeGfx->setPickable( slice.planeGfx.get() == o.get() );
    };

    pickPointManager->params.onPointMoveFinish = [this]( std::shared_ptr<MR::VisualObject>, int )
    {
        draggingPoint_ = false;
        for ( auto& slice : fillerSlices_ )
            if ( slice.planeGfx )
                slice.planeGfx->setPickable( false );
        if ( movedDuringDrag_ )
            appendFillerEditHistory_( dataBeforeEdit_, _t( "Move manual filler point" ) );
        movedDuringDrag_ = false;
    };

    // One pick point per control vertex; the closing duplicate makes makeSpline rebuild a closed contour.
    for ( auto v : spliceData.controlPointsBV )
    {
        const MR::Vector3f& p = spliceData.contourPoints[v];
        MR::MeshTriPoint mtp = planeGfx->meshPtr()->projectPoint( p ).mtp( planeGfx->meshPtr()->topology );
        pickPointManager->appendPoint( planeGfx, mtp );
    }

    return pickPointManager;
}

static std::vector<DataModel::FillerData::Data::SliceData> sPrepareInitialDataForFiller(
    std::shared_ptr<DataModel::Tooth>& tooth1, std::shared_ptr<DataModel::Tooth>& tooth2, const bool useSplines,
    const SideSectionOffsetParams& offsetParams )
{
    std::vector<DataModel::FillerData::Data::SliceData> dataForSlices;
    for ( auto& toothObj : { tooth1, tooth2 } )
    {
        DataModel::FillerData::Data::SliceData sliceData;
        auto [contour, contourPlane] = sExtractContour( *toothObj, offsetParams );

        if ( useSplines )
        {
            MR::Contour3f reducedContour = sKeepNPoints( contour, 8 );
            MR::MarkedContour3f markedContour = sMakeSplineContourFromControlPoints( reducedContour );
            sliceData.contourPoints = markedContour.contour;
            sliceData.controlPointsBV = markedContour.marks;
            sliceData.plane = contourPlane;
        }
        else
        {
            MR::VertBitSet controlPointsVBV = sSelectControlPoints( contour, 8 );

            sliceData.contourPoints = contour;
            sliceData.controlPointsBV = controlPointsVBV;
            sliceData.plane = contourPlane;
        }

        dataForSlices.emplace_back( std::move( sliceData ) );
    }

    return dataForSlices;
}

static DataModel::FillerData::Data::SliceData sPrepareInitialSliceDataFromContourAndPlane(
    const MR::Contour3f& contour, const MR::Plane3f& contourPlane, const bool useSplines )
{
    DataModel::FillerData::Data::SliceData sliceData;
    if ( useSplines )
    {
        MR::Contour3f reducedContour = sKeepNPoints( contour, 8 );
        MR::MarkedContour3f markedContour = sMakeSplineContourFromControlPoints( reducedContour );
        sliceData.contourPoints = markedContour.contour;
        sliceData.controlPointsBV = markedContour.marks;
        sliceData.plane = contourPlane;
    }
    else
    {
        MR::VertBitSet controlPointsVBV = sSelectControlPoints( contour, 8 );

        sliceData.contourPoints = contour;
        sliceData.controlPointsBV = controlPointsVBV;
        sliceData.plane = contourPlane;
    }

    return sliceData;
}

static DataModel::FillerData::Data::SliceData sPrepareInitialSliceDataForFiller(
    std::shared_ptr<DataModel::Tooth>& tooth, const MR::Plane3f& plane, const bool useSplines,
    const SideSectionOffsetParams& offsetParams )
{
    const MR::AffineXf3f wxf = tooth->worldXf();
    MR::Plane3f localPlane = MR::transformed( plane, wxf.inverse() );
    auto [contour, contourPlane] = sExtractContour( *tooth, localPlane, offsetParams );

    return sPrepareInitialSliceDataFromContourAndPlane( contour, contourPlane, useSplines );
}

void ManualFillersPlugin::prepareFillerEdit_()
{
    auto addEditForSlice = [this]( DataModel::FillerData::Data::SliceData& spliceData, const MR::AffineXf3f& worldXf )
    {
        std::shared_ptr<MR::ObjectLines> objLine = std::make_shared<MR::ObjectLines>();
        objLine->setPolyline( std::make_shared<MR::Polyline3>( spliceData.contourPoints ) );
        objLine->setAncillary( true );
        objLine->setLineWidth( 3.f );
        objLine->setWorldXf( worldXf );
        objLine->setPickable( false ); // must not intercept picks meant for control points
        MR::SceneRoot::get().addChild( objLine );

        MR::Vector3f c = objLine->polylinePtr()->findCenterFromPoints();
        MR::Vector3f mesial = spliceData.plane.n;

        std::shared_ptr<MR::ObjectMesh> planeGfx = sMakeSlicePlaneGfx( c, mesial );
        planeGfx->setWorldXf( worldXf );
        planeGfx->setPickable( false ); // armed only during a drag (onPointMoveStart)
        MR::SceneRoot::get().addChild( planeGfx );

        std::shared_ptr<MR::PickPointManager> pickPointManager =
            makePickPointManager_( spliceData, planeGfx, *objLine );

        SliceEditData sliceEditData;
        sliceEditData.contourPlane = spliceData.plane;
        sliceEditData.objLines = objLine;
        sliceEditData.pickPointManager = pickPointManager;
        sliceEditData.planeGfx = planeGfx;
        sliceEditData.spliceData = &spliceData;
        fillerSlices_.emplace_back( std::move( sliceEditData ) );
    };

    auto [id1, id2] = fillerDataObj_->getToothPairId();
    auto xf1 = fillerDataObj_->data.sideA.isToothLocal
        ? DataModel::getTooth( DataModel::getActiveJawPair(), id1 )->worldXf()
        : MR::AffineXf3f();

    auto xf2 = fillerDataObj_->data.sideB.isToothLocal
        ? DataModel::getTooth( DataModel::getActiveJawPair(), id2 )->worldXf()
        : MR::AffineXf3f();

    addEditForSlice( fillerDataObj_->data.sideA, xf1 );
    // A 2-contour filler stores an empty sideI: no central edit slice, filler built from 2 contours.
    if ( !fillerDataObj_->data.sideI.contourPoints.empty() )
    {
        MR::Vector3f cA = ContourUtils::getCenterFromPoints( fillerDataObj_->data.sideA.contourPoints );
        MR::Vector3f cB = ContourUtils::getCenterFromPoints( fillerDataObj_->data.sideB.contourPoints );
        auto xfI = makeIntermediateContourXf( cA, xf1, cB, xf2 );
        addEditForSlice( fillerDataObj_->data.sideI, xfI );
    }

    addEditForSlice( fillerDataObj_->data.sideB, xf2 );
}

void ManualFillersPlugin::rebuildActiveFillerEdit_()
{
    if ( !fillerDataObj_ || !fillerObj_ )
        return;

    // Same in-place rebuild pattern as the "Slice follows tooth" toggle.
    std::shared_ptr<DataModel::FillerData> fillerDataObjBackup = fillerDataObj_;
    visualRepresentations_.erase( fillerObj_ );
    fillerObj_->detachFromParent();
    fillerObj_ = nullptr;
    clearFillerSelection_();
    fillerDataObj_ = fillerDataObjBackup;

    std::shared_ptr<MR::ObjectMesh> fillerObj = createFillerGfx_( *fillerDataObj_ );
    MR::SceneRoot::get().addChild( fillerObj );
    visualRepresentations_.emplace( fillerObj, fillerDataObj_ );
    fillerObj_ = fillerObj;
    fillerObj_->setPickable( false ); // active filler is edited, not re-picked
    prepareFillerEdit_();
}

std::vector<std::shared_ptr<DataModel::FillerData>> ManualFillersPlugin::sameTeethFillers_(
    const DataModel::FillerData& filler ) const
{
    std::vector<std::shared_ptr<DataModel::FillerData>> result;
    const std::shared_ptr<DataModel::Jaw> jaw = DataModel::getJaw( DataModel::getActiveJawPair(), filler.getJawType() );
    if ( !jaw )
        return result;

    for ( const auto& other : DataModel::getFillerDataObjects( jaw ) )
    {
        if ( other.get() == &filler || other->getToothPairId() != filler.getToothPairId() )
            continue;
        if ( other->data.stagesRange.stageStart > other->data.stagesRange.stageEnd )
            continue;
        result.emplace_back( other );
    }
    return result;
}

std::optional<DataModel::FillerData::Data::StagesRange> ManualFillersPlugin::freeStageRangeForFiller_(
    const DataModel::FillerData& filler ) const
{
    const int activeStageIndex = DataModel::StageController::instance().getActive().index;

    DataModel::FillerData::Data::StagesRange freeRange;
    for ( const auto& other : sameTeethFillers_( filler ) )
    {
        const auto& otherRange = other->data.stagesRange;
        if ( otherRange.stageStart <= activeStageIndex && activeStageIndex <= otherRange.stageEnd )
            return {}; // the active stage itself is taken, so there is nothing to fit the filler into
        if ( otherRange.stageEnd < activeStageIndex )
            freeRange.stageStart = std::max( freeRange.stageStart, otherRange.stageEnd + 1 );
        else
            freeRange.stageEnd = std::min( freeRange.stageEnd, otherRange.stageStart - 1 );
    }

    return freeRange;
}

void ManualFillersPlugin::warnAboutOverlappingFiller_( const std::shared_ptr<DataModel::FillerData>& filler )
{
    if ( !filler )
        return;

    const auto& range = filler->data.stagesRange;
    const auto [id1, id2] = filler->getToothPairId();
    const auto sameTeeth = sameTeethFillers_( *filler );
    const auto overlapping = std::count_if(
        sameTeeth.begin(), sameTeeth.end(), [&range]( const std::shared_ptr<DataModel::FillerData>& other )
        { return sRangesOverlap( range, other->data.stagesRange ); } );

    Logs::info(
        "New manual filler {}-{} on stages {}: {} more filler(s) on these teeth, {} of them overlapping", id1.fdi(),
        id2.fdi(), SI::UI::stageRangeToString( range.stageStart, range.stageEnd, filler->getJawType() ),
        sameTeeth.size(), overlapping );

    if ( overlapping == 0 || !pluginParams_.warnOnOverlappingFiller )
        return;

    const auto freeRange = freeStageRangeForFiller_( *filler );
    const std::weak_ptr<DataModel::FillerData> weakFiller = filler;

    HelpersUI::ModalDialogData dialog;
    dialog.name = s_tr( "Manual filler already exists" );
    dialog.texts = { fmt::format(
        f_tr(
            "Teeth {}-{} already have a manual filler on these stages, so two fillers will be built one over "
            "another." ),
        toString( id1 ), toString( id2 ) ) };
    dialog.noButtonName = _t( "Delete new" );
    dialog.noCallback = [this, weakFiller]()
    {
        eraseFiller_( weakFiller.lock() );
    };

    if ( freeRange )
    {
        dialog.dialogType = HelpersUI::ModalDialogType::YesNoCancel;
        dialog.texts.emplace_back(
            fmt::format(
                f_tr( "The new filler can be limited to stages {}, where these teeth have none." ),
                SI::UI::stageRangeToString( freeRange->stageStart, freeRange->stageEnd, filler->getJawType() ) ) );
        dialog.yesButtonName = _t( "Fit stages" );
        dialog.cancelButtonName = _t( "Keep both" );
        dialog.okYesCallback = [this, weakFiller, fitRange = *freeRange]()
        {
            applyStagesRange_( weakFiller.lock(), fitRange );
        };
    }
    else
    {
        dialog.dialogType = HelpersUI::ModalDialogType::YesNo;
        dialog.yesButtonName = _t( "Keep both" );
    }

    HelpersUI::ImGuiShowModalDialog( dialog );
}

void ManualFillersPlugin::warnAboutNewFiller_( const std::shared_ptr<DataModel::FillerData>& filler )
{
    if ( !filler )
        return;

    const auto [id1, id2] = filler->getToothPairId();
    // the stage the user drew on; a pontic is on the arch at its tooth's slot, which a bitset walk does not follow
    const DentalBitset presented = DataModel::getTeethIdsPresented(
        DataModel::getActiveJawPair(), DataModel::StageController::instance().getActive().index, id1.jawType(),
        DataModel::ExactToothType::Any );
    // the initializer_list form returns values: the pair form would hold references to the temporaries
    const auto [firstSlot, lastSlot] = std::minmax( { id1.toothIndex(), id2.toothIndex() } );
    std::string between;
    for ( const ToothID toothId : presented )
    {
        if ( firstSlot < toothId.toothIndex() && toothId.toothIndex() < lastSlot )
            between += ( between.empty() ? "" : ", " ) + toString( toothId );
    }

    if ( between.empty() )
    {
        warnAboutOverlappingFiller_( filler );
        return;
    }

    Logs::warn(
        "New manual filler {}-{} joins teeth that are not neighbours: {} between them", id1.fdi(), id2.fdi(), between );

    const std::weak_ptr<DataModel::FillerData> weakFiller = filler;
    HelpersUI::ModalDialogData dialog;
    dialog.dialogType = HelpersUI::ModalDialogType::YesNo;
    dialog.name = s_tr( "Teeth are not neighbours" );
    dialog.texts = {
        fmt::format(
            f_tr( "Teeth {} and {} are not neighbours: {} stand between them, so the filler crosses the arch." ),
            toString( id1 ), toString( id2 ), between ),
        s_tr( "Keep this filler?" ) };
    dialog.yesButtonName = _t( "Keep" );
    dialog.noButtonName = _t( "Delete" );
    dialog.okYesCallback = [this, weakFiller]()
    {
        warnAboutOverlappingFiller_( weakFiller.lock() );
    };
    dialog.noCallback = dialog.cancelCallback = [this, weakFiller]()
    {
        eraseFiller_( weakFiller.lock() );
    };
    HelpersUI::ImGuiShowModalDialog( dialog );
}

void ManualFillersPlugin::applyStagesRange_(
    std::shared_ptr<DataModel::FillerData> filler, const DataModel::FillerData::Data::StagesRange& range )
{
    if ( !filler || !sIsUnderActiveJawPair( *filler ) || filler->data.stagesRange == range )
        return;

    const DataModel::FillerData::Data dataBefore = filler->data;
    filler->data.stagesRange = range;
    if ( const auto& store = MR::HistoryStore::getViewerInstance(); !store || !store->undoRedoInProgress() )
        MR::AppendHistory<FillerDataHistoryAction>( _t( "Change manual filler stage range" ), filler, dataBefore );

    EventDataManualFillerChanged eventData;
    eventData.jawType = filler->getJawType();
    DataModel::signal()( { Event::Type::ManualFillerChanged, &eventData } );
}

// Takes the filler by value: the caller may pass fillerDataObj_, which clearFillerSelection_ resets below.
void ManualFillersPlugin::eraseFiller_( std::shared_ptr<DataModel::FillerData> filler )
{
    if ( !filler || !sIsUnderActiveJawPair( *filler ) )
        return;

    const DataModel::ToothPairId toothPair = filler->getToothPairId();
    for ( const ToothID toothId : { toothPair.toothId, toothPair.nextToothId } )
    {
        if ( const auto tooth = DataModel::getTooth( DataModel::getActiveJawPair(), toothId ) )
        {
            tooth->setPickable( true );
            tooth->setGlobalAlpha( 255 );
        }
    }

    std::shared_ptr<MR::ObjectMesh> gfx;
    for ( const auto& [visual, data] : visualRepresentations_ )
    {
        if ( data == filler )
        {
            gfx = visual;
            break;
        }
    }

    if ( fillerDataObj_ == filler )
        clearFillerSelection_();
    if ( gfx )
    {
        visualRepresentations_.erase( gfx );
        gfx->detachFromParent();
    }
    filler->detachFromParent();

    EventDataManualFillerChanged eventData;
    eventData.jawType = filler->getJawType();
    DataModel::signal()( { Event::Type::ManualFillerChanged, &eventData } );
}

void ManualFillersPlugin::updateFiller_()
{
    // Side contours A and B (front/back edit slices).
    MR::Contour3f contourA = fillerSlices_.front().objLines->polylinePtr()->contours().front();
    MR::AffineXf3f xfA = fillerSlices_.front().objLines->worldXf();
    MR::Contour3f contourB = fillerSlices_.back().objLines->polylinePtr()->contours().front();
    MR::AffineXf3f xfB = fillerSlices_.back().objLines->worldXf();

    const bool hasIntermediate = fillerSlices_.size() == 3;

    MR::Contour3f contourI;
    MR::AffineXf3f xfI;
    if ( hasIntermediate )
    {
        contourI = fillerSlices_[1].objLines->polylinePtr()->contours().front();
        xfI = fillerSlices_[1].objLines->worldXf();
    }

    MR::Mesh fillerMesh = contourI.empty()
        ? makeManualFillerMeshFromContours( contourA, xfA, contourB, xfB )
        : makeManualFillerMeshFromContours3( contourA, xfA, contourB, xfB, contourI, xfI );
    *fillerObj_->varMesh() = std::move( fillerMesh );
    fillerObj_->setDirtyFlags( MR::DIRTY_ALL );

    MR::Plane3f contourPlaneA = fillerSlices_.front().contourPlane;
    MR::Plane3f contourPlaneB = fillerSlices_.back().contourPlane;

    MR::Plane3f contourPlaneI = hasIntermediate ? fillerSlices_[1].contourPlane : MR::Plane3f{};

    fillerDataObj_->data.sideA.contourPoints = contourA;
    fillerDataObj_->data.sideA.plane = contourPlaneA;

    fillerDataObj_->data.sideB.contourPoints = contourB;
    fillerDataObj_->data.sideB.plane = contourPlaneB;

    // Persist sideI only while it is edited (3rd slice); a 2-contour filler keeps it empty.
    if ( hasIntermediate )
    {
        fillerDataObj_->data.sideI.contourPoints = contourI;
        fillerDataObj_->data.sideI.plane = contourPlaneI;
    }

    EventDataManualFillerChanged eventData;
    eventData.jawType = fillerDataObj_->getJawType();
    DataModel::signal()( { Event::Type::ManualFillerChanged, &eventData } );
}

// Fictitious central slice: loft the side contours, section at mid-plane; empty if a side normal is degenerate.
static DataModel::FillerData::Data::SliceData sMakeIntermediateSlice(
    const MR::Contour3f& contourA, const MR::AffineXf3f& xfA, const MR::Vector3f& worldNormalA,
    const MR::Contour3f& contourB, const MR::AffineXf3f& xfB, const MR::Vector3f& worldNormalB, const bool useSplines )
{
    const float lenA2 = worldNormalA.lengthSq();
    const float lenB2 = worldNormalB.lengthSq();
    if ( !( lenA2 > 1.e-12f ) || !( lenB2 > 1.e-12f ) )
        return {}; // degenerate side plane normal (e.g. corrupt data): no central section

    const MR::Vector3f nA = worldNormalA / std::sqrt( lenA2 );
    const MR::Vector3f nB = worldNormalB / std::sqrt( lenB2 );

    const MR::Mesh loft = ::makeManualFillerMeshFromContours( contourA, xfA, contourB, xfB );
    const MR::Vector3f c1 = xfA( ContourUtils::getCenterFromPoints( contourA ) );
    const MR::Vector3f c2 = xfB( ContourUtils::getCenterFromPoints( contourB ) );
    const MR::Vector3f n = MR::dot( nA, nB ) > 0.f ? ( nA + nB ).normalized() : ( nA - nB ).normalized();
    const MR::Plane3f planeMid = MR::Plane3f::fromDirAndPt( n, 0.5f * ( c1 + c2 ) );

    auto [contourMid, _] = sExtractMainSectionContour( loft, planeMid );

    // Recalculate to the intermediate-slice local frame (inverse of the xf used to render it).
    const MR::AffineXf3f xfBack = ::makeIntermediateContourXf( c1, xfA.inverse(), c2, xfB.inverse() );
    for ( MR::Vector3f& p : contourMid )
        p = xfBack( p );

    return sPrepareInitialSliceDataFromContourAndPlane( contourMid, MR::transformed( planeMid, xfBack ), useSplines );
}

void ManualFillersPlugin::computeIntermediateSlice_( DataModel::FillerData& filler )
{
    auto [id1, id2] = filler.getToothPairId();
    const MR::AffineXf3f xfA = filler.data.sideA.isToothLocal
        ? DataModel::getTooth( DataModel::getActiveJawPair(), id1 )->worldXf()
        : MR::AffineXf3f();
    const MR::AffineXf3f xfB = filler.data.sideB.isToothLocal
        ? DataModel::getTooth( DataModel::getActiveJawPair(), id2 )->worldXf()
        : MR::AffineXf3f();
    filler.data.sideI = sMakeIntermediateSlice(
        filler.data.sideA.contourPoints, xfA, xfA.A * filler.data.sideA.plane.n, filler.data.sideB.contourPoints, xfB,
        xfB.A * filler.data.sideB.plane.n, pluginParams_.useSplines );
}

void ManualFillersPlugin::setActiveFillerCentralRemoved_( bool remove )
{
    if ( !fillerDataObj_ || !fillerObj_ )
        return; // must have an active filler with an edit visual to rebuild
    if ( remove == fillerDataObj_->data.sideI.contourPoints.empty() )
        return; // already in the requested state

    const DataModel::FillerData::Data dataBefore = fillerDataObj_->data;
    if ( remove )
        fillerDataObj_->data.sideI = {}; // 2-contour filler: production lofts sideA -> sideB directly
    else
        computeIntermediateSlice_( *fillerDataObj_ );

    // Record before rebuilding: rebuildActiveFillerEdit_ mutates controlPointsBV in makePickPointManager_.
    appendFillerEditHistory_( dataBefore, _t( "Toggle manual filler central plane" ) );
    rebuildActiveFillerEdit_();

    EventDataManualFillerChanged eventData;
    eventData.jawType = fillerDataObj_->getJawType();
    DataModel::signal()( { Event::Type::ManualFillerChanged, &eventData } );
}

void ManualFillersPlugin::processInputOfTeethWithPlanes_()
{
    SET_BUSY_BLOCK;
    assert( teethAndPlaneToMakeFiller_.size() == 2 );

    auto& [tooth1, plane1] = teethAndPlaneToMakeFiller_.front();
    auto& [tooth2, plane2] = teethAndPlaneToMakeFiller_.back();

    const ToothID id1 = tooth1->getToothID();
    const ToothID id2 = tooth2->getToothID();

    // All checks before call please
    assert( id1 != id2 );

    Logs::info( "Processing planes inpit for manual filler id1={}  id2={}", id1.fdi(), id2.fdi() );
    const SideSectionOffsetParams offsetParams{
        pluginParams_.sideSectionOffset, pluginParams_.sideSectionOffsetVoxelSize,
        pluginParams_.sideSectionOffsetBisectionSteps };

    DataModel::FillerData::Data::SliceData sliceData1 =
        sPrepareInitialSliceDataForFiller( tooth1, plane1, pluginParams_.useSplines, offsetParams );

    DataModel::FillerData::Data::SliceData sliceData2 =
        sPrepareInitialSliceDataForFiller( tooth2, plane2, pluginParams_.useSplines, offsetParams );

    if ( sliceData1.contourPoints.empty() || sliceData2.contourPoints.empty() )
    {
        Logs::info(
            "Bad sections for planes: sec1={}  sec2={}", sliceData1.contourPoints.size(),
            sliceData2.contourPoints.size() );
        // bad section
        teethAndPlaneToMakeFiller_.pop_back(); // keep only 1st
        if ( sliceData1.contourPoints.empty() )
        {
            clearUserInputForAddingMode_();
            HelpersUI::ImGuiShowModalDialog(
                HelpersUI::ModalDialogType::Error, s_tr( "Please try again." ),
                s_tr( "Creation of manual filler failed." ) );
        }
        return;
    }

    // Now make intermediate slice
    DataModel::FillerData::Data::SliceData sliceData3 = sMakeIntermediateSlice(
        sliceData1.contourPoints, tooth1->worldXf(), plane1.n, sliceData2.contourPoints, tooth2->worldXf(), plane2.n,
        pluginParams_.useSplines );

    // Also we want to create new data only object for filler
    std::shared_ptr<DataModel::FillerData> fillerDataObj = std::make_shared<DataModel::FillerData>();
    fillerDataObj->setToothPairId(
        id1 < id2 ? DataModel::ToothPairId{ id1, id2 } : DataModel::ToothPairId{ id2, id1 } );

    // Order sections by tooth id: edit/gfx pair sideA with the smaller id, sideB with the larger.
    fillerDataObj->data.sideA = ( id1 < id2 ) ? sliceData1 : sliceData2;
    fillerDataObj->data.sideB = ( id1 < id2 ) ? sliceData2 : sliceData1;
    fillerDataObj->data.sideI = sliceData3;

    std::shared_ptr<DataModel::Jaw> jawObj = DataModel::getJaw( DataModel::getActiveJawPair(), id1.jawType() );
    DataModel::addFillerData( jawObj, fillerDataObj );

    EventDataManualFillerChanged eventData;
    eventData.jawType = fillerDataObj->getJawType();
    DataModel::signal()( { Event::Type::ManualFillerChanged, &eventData } );

    std::shared_ptr<MR::ObjectMesh> fillerObj = createFillerGfx_( *fillerDataObj );

    MR::SceneRoot::get().addChild( fillerObj );
    visualRepresentations_.emplace( fillerObj, fillerDataObj );

    // make it currently selected
    fillerDataObj_ = fillerDataObj;
    fillerObj_ = fillerObj;
    fillerObj_->setPickable( false );
    prepareFillerEdit_();

    changeMode_( ADJUST_FILLER );

    warnAboutNewFiller_( fillerDataObj );
}

void ManualFillersPlugin::clearFillerSelection_()
{
    for ( auto& slice : fillerSlices_ )
    {
        slice.planeGfx->detachFromParent();
        slice.objLines->detachFromParent();
    }
    fillerSlices_.clear();

    if ( fillerObj_ )
    {
        // we must be able to reselect it!
        fillerObj_->setPickable( true );
    }
    // no selection
    fillerDataObj_ = nullptr;
    fillerObj_ = nullptr;
}

void ManualFillersPlugin::changeMode_( Mode m )
{
    if ( mode_ == ADD_FILLER )
    {
        clearUserInputForAddingMode_();
    }
    else if ( mode_ == ADJUST_FILLER )
    {
        clearFillerSelection_();
    }
    else
    {
    }

    mode_ = m;

    if ( mode_ == ADD_FILLER )
    {
        for ( auto& [_, model] : DataModel::getPrintableModelsMap( DataModel::getActiveJawPair() ) )
        {
            model->setPickable( true );
            model->setGlobalAlpha( 255 );
        }
    }
    else if ( mode_ == ADJUST_FILLER )
    {
        for ( auto& [_, model] : DataModel::getPrintableModelsMap( DataModel::getActiveJawPair() ) )
        {
            model->setPickable( false );
            model->setGlobalAlpha( cGlobalAlphaForPrintableModel );
        }
    }
    else
    {
    }
}

void ManualFillersPlugin::connectDataOnEnable_()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::StageChanged )
                onActiveStageChanged_();
        } );
}

void ManualFillersPlugin::onActiveStageChanged_()
{
    const std::shared_ptr<DataModel::FillerData> selectedFiller = fillerDataObj_;
    clearFillerSelection_();
    updateFillersGfxOnStageChange_();
    selectFiller_( selectedFiller );
}

void ManualFillersPlugin::selectFiller_( const std::shared_ptr<DataModel::FillerData>& filler )
{
    if ( !filler )
        return;

    std::shared_ptr<MR::ObjectMesh> gfxToEdit;
    for ( const auto& [gfx, data] : visualRepresentations_ )
    {
        if ( data == filler )
        {
            gfxToEdit = gfx;
            break;
        }
    }
    if ( !gfxToEdit )
        return;

    clearFillerSelection_();
    fillerDataObj_ = filler;
    fillerObj_ = gfxToEdit;
    fillerObj_->setPickable( false );
    prepareFillerEdit_();
}

void ManualFillersPlugin::keepStateOnNextReopen()
{
    modeToRestoreOnEnable_ = mode_;
    fillerToReselectOnEnable_ = fillerDataObj_;
    jawPairOfStateToRestore_ = DataModel::getActiveJawPair();
}

void ManualFillersPlugin::restoreStateAfterReopen_()
{
    if ( !modeToRestoreOnEnable_ )
        return;

    const Mode modeToRestore = *modeToRestoreOnEnable_;
    const std::shared_ptr<DataModel::FillerData> fillerToReselect = fillerToReselectOnEnable_.lock();
    const std::shared_ptr<DataModel::JawPair> jawPairOfState = jawPairOfStateToRestore_.lock();
    modeToRestoreOnEnable_.reset();
    fillerToReselectOnEnable_.reset();
    jawPairOfStateToRestore_.reset();

    if ( modeToRestore != ADJUST_FILLER || !jawPairOfState || jawPairOfState != DataModel::getActiveJawPair() )
        return;

    changeMode_( ADJUST_FILLER );
    if ( fillerToReselect && sIsUnderActiveJawPair( *fillerToReselect ) )
        selectFiller_( fillerToReselect );
}

void ManualFillersPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

void ManualFillersPlugin::updateFillersGfxOnStageChange_()
{
    // Most safe is just to drop all gfx objects and create new
    for ( auto& [gfx, fillerData] : visualRepresentations_ )
    {
        gfx->detachFromParent();
    }
    visualRepresentations_.clear();

    const int activeStageIndex = DataModel::StageController::instance().getActive().index;

    // create new
    for ( auto& jaw : DataModel::getActiveJaws() )
    {
        for ( auto& fillerData : DataModel::getFillerDataObjects( jaw ) )
        {
            if ( fillerData->data.stagesRange.stageStart <= activeStageIndex &&
                 activeStageIndex <= fillerData->data.stagesRange.stageEnd )
            {
                std::shared_ptr<MR::ObjectMesh> fillerMesh = createFillerGfx_( *fillerData );
                MR::SceneRoot::get().addChild( fillerMesh );
                visualRepresentations_.emplace( fillerMesh, fillerData );
            }
        }
    }
}

std::shared_ptr<MR::ObjectMesh> ManualFillersPlugin::createFillerGfx_( const DataModel::FillerData& fillerData )
{
    // create gfx object
    std::shared_ptr<MR::ObjectMesh> fillerObj = std::make_shared<MR::ObjectMesh>();
    fillerObj->setFrontColor( pluginParams_.fillerColor, false );
    fillerObj->setGlobalAlpha( fillerAlphaU8_() );
    fillerObj->setAncillary( true );

    const auto& contourA = fillerData.data.sideA.contourPoints;
    const auto& contourB = fillerData.data.sideB.contourPoints;
    const auto& contourI = fillerData.data.sideI.contourPoints;
    auto [id1, id2] = fillerData.getToothPairId();
    auto xf1 = fillerData.data.sideA.isToothLocal ? DataModel::getTooth( DataModel::getActiveJawPair(), id1 )->worldXf()
                                                  : MR::AffineXf3f();
    auto xf2 = fillerData.data.sideB.isToothLocal ? DataModel::getTooth( DataModel::getActiveJawPair(), id2 )->worldXf()
                                                  : MR::AffineXf3f();

    if ( contourI.empty() )
    {
        fillerObj->setMesh(
            std::make_shared<MR::Mesh>( makeManualFillerMeshFromContours( contourA, xf1, contourB, xf2 ) ) );
    }
    else
    {
        MR::Vector3f cA = ContourUtils::getCenterFromPoints( contourA );
        MR::Vector3f cB = ContourUtils::getCenterFromPoints( contourB );
        auto xfI = makeIntermediateContourXf( cA, xf1, cB, xf2 );

        fillerObj->setMesh(
            std::make_shared<MR::Mesh>(
                makeManualFillerMeshFromContours3( contourA, xf1, contourB, xf2, contourI, xfI ) ) );
    }

    fillerObj->setDirtyFlags( MR::DIRTY_ALL );
    return fillerObj;
}

void ManualFillersPlugin::clearUserInputForAddingMode_()
{
    teethToMakeFiller_.clear();
    teethAndPlaneToMakeFiller_.clear();
    pointsToMakePlane_.clear();

    if ( firstPlaneGfx_ )
    {
        firstPlaneGfx_->detachFromParent();
        firstPlaneGfx_.reset();
    }
}

void ManualFillersPlugin::addFirstPlaneGfx_(
    const std::pair<std::shared_ptr<DataModel::Tooth>, MR::Plane3f>& toothAndPlane )
{
    const auto& [tooth, plane] = toothAndPlane;
    MR::Vector3f c = tooth->meshPtr()->findCenterFromPoints();
    c = tooth->worldXf()( c );
    c = plane.project( c );

    const MR::Vector3f& n = plane.n;

    std::shared_ptr<MR::ObjectMesh> planeGfx = std::make_shared<MR::ObjectMesh>();
    MR::Mesh mesh = GeometryUtils::makeCircle( c, n, 10.f, 55 );

    planeGfx->setMesh( std::make_shared<MR::Mesh>( std::move( mesh ) ) );
    planeGfx->setFrontColor( MR::Color::green(), false );
    planeGfx->setBackColor( MR::Color::green() );
    planeGfx->setAncillary( true );
    planeGfx->setName( "Plane1GFX" );
    planeGfx->setPickable( true );
    planeGfx->setVisualizeProperty( true, MR::MeshVisualizePropertyType::BordersHighlight, MR::ViewportMask::all() );
    planeGfx->setBordersColor( MR::Color::blue() );
    MR::SceneRoot::get().addChild( planeGfx );
    firstPlaneGfx_ = planeGfx;
}

static std::pair<JawType, const DataModel::JawPair*> sFindJawFromPrintable(
    const DataModel::PrintableModel& printableModel )
{
    std::pair<JawType, const DataModel::JawPair*> result = { JawType::Unknown, nullptr };
    if ( const auto stage = dynamic_cast<const DataModel::Stage*>( printableModel.parent() ) )
    {
        if ( const auto stages = dynamic_cast<const DataModel::Stages*>( stage->parent() ) )
        {
            if ( const auto jaw = dynamic_cast<const DataModel::Jaw*>( stages->parent() ) )
            {
                result.first = jaw->getJawType();
                result.second = dynamic_cast<const DataModel::JawPair*>( jaw->parent() );
            }
        }
    }

    return result;
}

static std::shared_ptr<DataModel::Tooth> sFindToothFromPickedPrintable(
    const DataModel::PrintableModel& printableModel, std::optional<MR::Vector2f> screenPoint )
{
    std::shared_ptr<DataModel::Tooth> pickedTooth;

    auto [jawType, jawPair] = sFindJawFromPrintable( printableModel );
    assert( jawPair == DataModel::getActiveJawPair().get() );

    DentalContainer<std::shared_ptr<DataModel::Tooth>> teeth =
        DataModel::getTeeth( DataModel::getActiveJawPair(), jawType, DataModel::ExactToothType::Any );
    std::vector<MR::VisualObject*> teethVisuals;
    for ( std::shared_ptr<DataModel::Tooth> tooth : teeth )
    {
        teethVisuals.emplace_back( tooth.get() );
    }

    MR::Viewport& viewport = MR::getViewerInstance().viewport();
    MR::Viewport::PickRenderObjectParams params;
    params.point = screenPoint;
    auto [toothPtr, pick] = viewport.pickRenderObject( teethVisuals, params );
    if ( toothPtr )
    {
        for ( std::shared_ptr<DataModel::Tooth> tooth : teeth )
        {
            if ( toothPtr == tooth )
            {
                pickedTooth = tooth;
                break;
            }
        }
    }
    return pickedTooth;
}

static std::shared_ptr<DataModel::Tooth> sFindToothUnderPoint( const MR::Vector2f& p )
{
    std::shared_ptr<DataModel::Tooth> tooth;
    MR::Viewer& viewer = MR::getViewerInstance();
    MR::Viewport& viewport = viewer.viewport();

    MR::Viewport::PickRenderObjectParams params;
    params.point = p;
    auto [obj, pick] = viewport.pickRenderObject( params );
    if ( obj )
    {
        if ( std::shared_ptr<DataModel::PrintableModel> modelObj =
                 std::dynamic_pointer_cast<DataModel::PrintableModel>( obj ) )
        {
            tooth = sFindToothFromPickedPrintable( *modelObj, params.point );
        }
    }

    if ( tooth )
    {
        Logs::info( "sFindToothUnderPoint id={}   x={}  y={}", tooth->getToothID().fdi(), p.x, p.y );
    }
    else
    {
        Logs::info( "no tooth under section" );
    }
    return tooth;
}

static float sSectionAngleToOcclusalPlaneDeg( const MR::Plane3f& plane, const JawType jawType )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const MR::Vector3f occlusal = DataModel::getJaw( jawPair, jawType )->worldXf().A *
        DataModel::getJawOcclusalDirectionLocal( jawPair, jawType );
    const float cosine = std::clamp( std::abs( MR::dot( plane.n.normalized(), occlusal.normalized() ) ), 0.f, 1.f );
    return std::acos( cosine ) * 180.f / MR::PI_F;
}

static std::shared_ptr<DataModel::Tooth> sFindToothUnderSection( const MR::Vector2f& p1, const MR::Vector2f& p2 )
{
    std::shared_ptr<DataModel::Tooth> result;
    // Sample endpoints and intermediate points along the section.
    constexpr int N = 10;

    std::unordered_map<std::shared_ptr<DataModel::Tooth>, int> counter;
    for ( int i = 0; i <= N; ++i ) // can be parallel
    {
        float q = float( i ) / N;
        MR::Vector2f p = q * p1 + ( 1.f - q ) * p2;
        if ( std::shared_ptr<DataModel::Tooth> tooth = sFindToothUnderPoint( p ) )
        {
            ++counter[tooth];
        }
    }

    if ( !counter.empty() )
    {
        using Pair = decltype( counter )::value_type;
        auto it = std::max_element(
            std::begin( counter ), std::end( counter ),
            []( const Pair& pair1, const Pair& pair2 ) { return pair1.second < pair2.second; } );
        auto& maxPair = *it;
        result = maxPair.first;
    }

    return result;
}

void ManualFillersPlugin::preDraw_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const bool hideInactive = pluginParams_.hideInactiveFillers && fillerObj_;
    for ( auto& [gfxObj, data] : visualRepresentations_ )
    {
        if ( hideInactive && gfxObj != fillerObj_ )
        {
            gfxObj->setVisibilityMask( {} );
            continue;
        }
        const auto& jawObj = DataModel::getJaw( jawPair, data->getJawType() );
        gfxObj->setVisibilityMask( jawObj->visibilityMask() );
    }

    // Hold the add-point key to arm slice disks for picking; skip while dragging (drag owns pickability).
    if ( !fillerSlices_.empty() && !draggingPoint_ )
    {
        const bool addPointKeyHeld = isAddPointKeyHeld();
        for ( auto& slice : fillerSlices_ )
            if ( slice.planeGfx )
                slice.planeGfx->setPickable( addPointKeyHeld );
    }

    // Plane select code
    if ( mode_ == ADD_FILLER && selectToothWithClickAndMove_ )
    {
        if ( pointsToMakePlane_.size() == 1 )
        {
            auto drawList = ImGui::GetBackgroundDrawList();
            const ImVec2& startPos = pointsToMakePlane_.front();
            const ImVec2 p1 = MR::ImGuiMV::Window2ScreenSpaceImVec2( startPos );

            const auto& currentPos = MR::getViewerInstance().mouseController().getMousePos();
            const ImVec2 p2 =
                MR::ImGuiMV::Window2ScreenSpaceImVec2( ImVec2{ (float)currentPos.x, (float)currentPos.y } );

            drawList->AddLine( p1, p2, MR::Color::green().getUInt32() );
        }

        // Test picking with tooltip - I want to keep code for a while. But to be removed later.
        if ( 0 )
        {
            std::string s;
            const auto& mousePos = MR::getViewerInstance().mouseController().getMousePos();

            {
                MR::Viewport& viewport = MR::getViewerInstance().viewport();

                MR::Vector3f cp = viewer->screenToViewport(
                    MR::Vector3f( float( mousePos.x ), float( mousePos.y ), 0.f ), viewport.id );

                if ( auto tooth = sFindToothUnderPoint( MR::Vector2f( cp ) ) )
                {
                    s = toString( tooth->getToothID() );
                }
            }

            // And the content of 1st point!!!
            if ( !pointsToMakePlane_.empty() )
            {
                const ImVec2& p1 = pointsToMakePlane_.front();
                MR::Viewport& viewport = MR::getViewerInstance().viewport();
                MR::Vector3f cp1 = viewer->screenToViewport( MR::Vector3f( p1.x, p1.y, 0.f ), viewport.id );

                s += " First Point is over: ";

                if ( std::shared_ptr<DataModel::Tooth> tooth = sFindToothUnderPoint( MR::Vector2f( cp1 ) ) )
                {
                    s += toString( tooth->getToothID() );
                }
                else
                {
                    s += "Nothing";
                }
            }

            ImGui::SetTooltip( "%s  x=%d  y=%d", s.c_str(), mousePos.x, mousePos.y );
        }
    }
}

bool ManualFillersPlugin::tryAddPointUnderCursor_()
{
    // Add to the screen-nearest contour within the threshold, so the click can't hit a wrong overlapping one.
    MR::Viewport& viewport = MR::getViewerInstance().viewport();
    const MR::Vector2i mouse = MR::getViewerInstance().mouseController().getMousePos();
    const MR::Vector3f mouseVp = viewer->screenToViewport( { (float)mouse.x, (float)mouse.y, 0.f }, viewport.id );

    SliceEditData* bestSlice = nullptr;
    MR::Vector3f bestBorderLocal;
    float bestDistPx = FLT_MAX;
    for ( auto& slice : fillerSlices_ )
    {
        if ( !slice.objLines || !slice.planeGfx || !slice.pickPointManager )
            continue;
        const auto& contours = slice.objLines->polylinePtr()->contours();
        if ( contours.empty() )
            continue;
        const MR::AffineXf3f xf = slice.objLines->worldXf();
        for ( const MR::Vector3f& pLocal : contours.front() )
        {
            const MR::Vector3f vp = viewport.projectToViewportSpace( xf( pLocal ) );
            const float distPx = MR::Vector2f( vp.x - mouseVp.x, vp.y - mouseVp.y ).length();
            if ( distPx < bestDistPx )
            {
                bestDistPx = distPx;
                bestSlice = &slice;
                bestBorderLocal = pLocal;
            }
        }
    }

    constexpr float cMaxAddDistPx = 10.f; // only add if the click is near a contour
    if ( bestSlice && bestDistPx <= cMaxAddDistPx )
        insertControlPointAtBorderPos_( *bestSlice, bestBorderLocal );
    return true;
}

bool ManualFillersPlugin::onMouseDown_( MR::MouseButton btn, [[maybe_unused]] int modifiers )
{
    if ( btn != MR::MouseButton::Left )
    {
        return false;
    }

    // A+click near a contour inserts a point; Alt+click a point removes it.
    if ( mode_ == ADJUST_FILLER && !fillerSlices_.empty() )
    {
        const bool textFocused = ImGui::GetIO().WantTextInput;
        if ( !textFocused && ImGui::GetIO().KeyAlt )
        {
            auto [obj, pick] = MR::getViewerInstance().viewport().pick_render_object();
            if ( obj && removeControlPointUnderPick_( obj ) )
                return true;
        }
        else if ( isAddPointKeyHeld() )
        {
            return tryAddPointUnderCursor_();
        }
    }

    // Plane select code
    if ( mode_ == ADD_FILLER && selectToothWithClickAndMove_ )
    {
        pointsToMakePlane_.clear();

        const auto& mousePos = MR::getViewerInstance().mouseController().getMousePos();
        pointsToMakePlane_.emplace_back( mousePos.x, mousePos.y );
    }

    if ( mode_ == ADD_FILLER && !selectToothWithClickAndMove_ )
    {
        MR::Viewport& viewport = MR::getViewerInstance().viewport();
        auto [obj, pick] = viewport.pick_render_object();
        if ( obj )
        {
            if ( std::shared_ptr<DataModel::PrintableModel> modelObj =
                     std::dynamic_pointer_cast<DataModel::PrintableModel>( obj ) )
            {
                if ( auto toothObj = sFindToothFromPickedPrintable( *modelObj, std::nullopt ) )
                {
                    if ( teethToMakeFiller_.empty() )
                    {
                        SET_BUSY_BLOCK;
                        teethToMakeFiller_.emplace_back( toothObj );
                    }
                    else if ( teethToMakeFiller_.size() == 1 && teethToMakeFiller_.back() != toothObj )
                    {
                        ToothID toothId1 = teethToMakeFiller_.front()->getToothID();
                        ToothID toothId2 = toothObj->getToothID();

                        // Same jaw only for now; crowding jump-over not handled.
                        if ( toothId1.jawType() == toothId2.jawType() )
                        {
                            teethToMakeFiller_.emplace_back( toothObj );

                            const SideSectionOffsetParams offsetParams{
                                pluginParams_.sideSectionOffset, pluginParams_.sideSectionOffsetVoxelSize,
                                pluginParams_.sideSectionOffsetBisectionSteps };
                            std::vector<DataModel::FillerData::Data::SliceData> dataForSlices =
                                sPrepareInitialDataForFiller(
                                    teethToMakeFiller_.front(), teethToMakeFiller_.back(), pluginParams_.useSplines,
                                    offsetParams );

                            // Also we want to create new data only object for filler
                            std::shared_ptr<DataModel::FillerData> fillerDataObj =
                                std::make_shared<DataModel::FillerData>();
                            fillerDataObj->setToothPairId(
                                toothId1 < toothId2 ? DataModel::ToothPairId{ toothId1, toothId2 }
                                                    : DataModel::ToothPairId{ toothId2, toothId1 } );

                            // Order sections by tooth id: sideA is paired with the smaller id at edit/gfx time.
                            fillerDataObj->data.sideA =
                                ( toothId1 < toothId2 ) ? dataForSlices.front() : dataForSlices.back();
                            fillerDataObj->data.sideB =
                                ( toothId1 < toothId2 ) ? dataForSlices.back() : dataForSlices.front();
                            computeIntermediateSlice_( *fillerDataObj ); // 3-contour by default, like the plane path

                            std::shared_ptr<DataModel::Jaw> jawObj =
                                DataModel::getJaw( DataModel::getActiveJawPair(), toothId1.jawType() );
                            DataModel::addFillerData( jawObj, fillerDataObj );
                            EventDataManualFillerChanged eventData;
                            eventData.jawType = fillerDataObj->getJawType();
                            DataModel::signal()( { Event::Type::ManualFillerChanged, &eventData } );

                            std::shared_ptr<MR::ObjectMesh> fillerObj = createFillerGfx_( *fillerDataObj );

                            MR::SceneRoot::get().addChild( fillerObj );
                            visualRepresentations_.emplace( fillerObj, fillerDataObj );

                            // make it currently selected
                            fillerDataObj_ = fillerDataObj;
                            fillerObj_ = fillerObj;
                            fillerObj_->setPickable( false );
                            prepareFillerEdit_();

                            changeMode_( ADJUST_FILLER );

                            warnAboutNewFiller_( fillerDataObj );
                        }
                    }
                }
            }
        }
    }
    else if ( mode_ == ADJUST_FILLER )
    {
        MR::Viewport& viewport = MR::getViewerInstance().viewport();
        auto [obj, pick] = viewport.pick_render_object();
        if ( obj && obj != fillerObj_ ) // no action for currently edited filler
        {
            if ( std::shared_ptr<MR::ObjectMesh> objMesh = std::dynamic_pointer_cast<MR::ObjectMesh>( obj ) )
            {
                if ( auto it = visualRepresentations_.find( objMesh ); it != visualRepresentations_.end() )
                {
                    selectFiller_( it->second );
                }
            }
        }
    }

    return false;
}

bool ManualFillersPlugin::onMouseUp_( [[maybe_unused]] MR::MouseButton btn, [[maybe_unused]] int modifiers )
{
    // Plane select code
    if ( mode_ == ADD_FILLER && selectToothWithClickAndMove_ )
    {
        const auto& mousePos = MR::getViewerInstance().mouseController().getMousePos();
        MR::Viewport& viewport = MR::getViewerInstance().viewport();

        pointsToMakePlane_.emplace_back( mousePos.x, mousePos.y );

        if ( pointsToMakePlane_.size() == 2 && pointsToMakePlane_.front() != pointsToMakePlane_.back() )
        {
            // perform tooth selection and plane
            const ImVec2& p1 = pointsToMakePlane_.front();
            const ImVec2& p2 = pointsToMakePlane_.back();
            MR::Vector3f pSpace1 =
                viewport.unprojectFromViewportSpace( viewer->screenToViewport( { p1.x, p1.y, 0.f }, viewport.id ) );

            MR::Vector3f pSpace2 =
                viewport.unprojectFromViewportSpace( viewer->screenToViewport( { p2.x, p2.y, 0.f }, viewport.id ) );

            MR::Vector3f toUser = viewport.getBackwardDirection();

            MR::Plane3f plane =
                MR::Plane3f::fromDirAndPt( MR::cross( pSpace1 - pSpace2, toUser ).normalized(), pSpace1 );

            MR::Vector3f cp1 = viewer->screenToViewport( MR::Vector3f( p1.x, p1.y, 0.f ), viewport.id );
            MR::Vector3f cp2 = viewer->screenToViewport( MR::Vector3f( p2.x, p2.y, 0.f ), viewport.id );

            std::shared_ptr<DataModel::Tooth> tooth =
                sFindToothUnderSection( MR::Vector2f( cp1 ), MR::Vector2f( cp2 ) );
            if ( tooth )
            {
                if ( const float angle = sSectionAngleToOcclusalPlaneDeg( plane, tooth->getToothID().jawType() );
                     angle < pluginParams_.minSectionAngleToOcclusalPlaneDeg )
                {
                    // a section drawn in a side view lies along the occlusal plane, and the filler lofted from it is
                    // flat
                    Logs::warn(
                        "Manual filler section rejected: its plane is {:.1f} deg off the occlusal plane, {} needed",
                        angle, pluginParams_.minSectionAngleToOcclusalPlaneDeg );
                    HelpersUI::ImGuiShowModalDialog(
                        HelpersUI::ModalDialogType::Warning, s_tr( "Section not accepted" ),
                        s_tr(
                            "The section runs almost along the occlusal plane. Look at the jaw from above and draw "
                            "the section across the tooth." ) );
                    tooth.reset();
                }
            }
            if ( tooth )
            {
                if ( teethAndPlaneToMakeFiller_.empty() )
                {
                    teethAndPlaneToMakeFiller_.emplace_back( tooth, plane );
                    addFirstPlaneGfx_( teethAndPlaneToMakeFiller_.front() );
                }
                else
                {
                    ToothID id1 = teethAndPlaneToMakeFiller_.front().first->getToothID();
                    ToothID id2 = tooth->getToothID();
                    if ( id1 != id2 && id1.jawType() == id2.jawType() )
                    {
                        teethAndPlaneToMakeFiller_.emplace_back( tooth, plane );
                    }
                }

                if ( teethAndPlaneToMakeFiller_.size() == 2 )
                {
                    processInputOfTeethWithPlanes_();
                }
            }
        }

        pointsToMakePlane_.clear();
    }

    return false;
}

void ManualFillersPlugin::drawDialogContent_( ImGuiContext* )
{
    SI::UI::checkbox( _tr( "Use splines" ), &pluginParams_.useSplines );

    // Body color is RGB only; transparency is the separate "Filler opacity" control below.
    if ( MR::UI::colorEdit4(
             _tr( "Filler color" ), pluginParams_.fillerColor,
             ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_PickerHueWheel ) )
    {
        for ( auto& [gfxObj, data] : visualRepresentations_ )
            gfxObj->setFrontColor( pluginParams_.fillerColor, false );
        storeAppearanceInUserConfig_();
    }

    if ( SI::UI::slider( _tr( "Filler opacity" ), pluginParams_.fillerAlpha, 0, 255 ) )
    {
        for ( auto& [gfxObj, data] : visualRepresentations_ )
            gfxObj->setGlobalAlpha( fillerAlphaU8_() );
        storeAppearanceInUserConfig_();
    }

    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        ImGui::SeparatorText( "Dev: side section offset" );
        SI::UI::slider( "Offset, mm", pluginParams_.sideSectionOffset, 0.f, 2.f );
        SI::UI::slider( "Voxel size, mm", pluginParams_.sideSectionOffsetVoxelSize, 0.1f, 1.f );
        SI::UI::slider( "Bisection steps", pluginParams_.sideSectionOffsetBisectionSteps, 0, 8 );
        ImGui::TextDisabled( "%s", "Applied when a filler is created" );
    }

    ImGui::Separator();
    int modeIdx = ( mode_ == ADJUST_FILLER ) ? 1 : 0;
    // unscaled; 0 width fills available
    const MR::Vector2f switcherSize = { 0.f, SI::UI::getSegmentedSwitcherHeightUnscaled() };
    if ( SI::UI::modeSwitcher(
             "##FillerMode", { std::string( s_tr( "Add" ) ) + " (N)", std::string( s_tr( "Adjust" ) ) }, modeIdx,
             switcherSize, {},
             { std::string( s_tr( "Add new filler" ) ), std::string( s_tr( "Adjust filler params" ) ) } ) )
    {
        changeMode_( modeIdx == 1 ? ADJUST_FILLER : ADD_FILLER );
    }

    SI::UI::separator();

    if ( mode_ == ADD_FILLER )
    {
        if ( selectToothWithClickAndMove_ )
        {
            ImGui::Text( "%s", _tr( "Mark 2 planes on 2 neighbour teeth to add manual filler." ) );
            ImGui::Text( "%s: %zu", _tr( "Planes set" ), teethAndPlaneToMakeFiller_.size() );

            if ( !teethAndPlaneToMakeFiller_.empty() )
            {
                ImGui::SameLine();
                const auto clearInputLabel = s_tr( "Clear Input" ) + "##manual_fillers";
                if ( SI::UI::button( SI::UI::ButtonType::Standard, clearInputLabel.c_str(), ImVec2{ 0, 0 } ) )
                {
                    clearUserInputForAddingMode_();
                }

                ImGui::Text(
                    "%s: %s", _tr( "First plane is on" ),
                    toString( teethAndPlaneToMakeFiller_.front().first->getToothID() ).c_str() );
            }
        }
        else
        {
            ImGui::Text( "%s", _tr( "Click on 2 neighbour teeth to add manual filler." ) );
        }
    }
    else
    {
        JawType jawOfSelectedFiller = JawType::Unknown;

        bool changed = false;
        ImGui::Text( "%s", _tr( "Selected filler:" ) );
        if ( fillerDataObj_ )
        {
            jawOfSelectedFiller = fillerDataObj_->getJawType();

            DataModel::ToothPairId id = fillerDataObj_->getToothPairId();
            std::string s = std::string( "teeth {" ) + toString( id.toothId ) + "-" + toString( id.nextToothId ) + "}";

            const auto& shownRange = fillerDataObj_->data.stagesRange;
            s += " stages[" +
                SI::UI::stageRangeToString( shownRange.stageStart, shownRange.stageEnd, jawOfSelectedFiller ) + "]";
            ImGui::Text( "%s", s.c_str() );

            // One checkbox for both sides for now.
            bool isToothLocal = fillerDataObj_->data.sideA.isToothLocal;
            if ( SI::UI::checkbox( _tr( "Slice follows tooth" ), &isToothLocal ) )
            {
                changed = true;
                const DataModel::FillerData::Data dataBefore = fillerDataObj_->data;
                fillerDataObj_->data.sideA.isToothLocal = isToothLocal;
                fillerDataObj_->data.sideB.isToothLocal = isToothLocal;

                const int stageStart = fillerDataObj_->data.stagesRange.stageStart;

                const auto [id1, id2] = fillerDataObj_->getToothPairId();
                // current  active stage may be not stageStart1
                const auto xf1 = DataModel::calcToothStageTransform( DataModel::getActiveJawPair(), id1, stageStart );
                const auto xf2 = DataModel::calcToothStageTransform( DataModel::getActiveJawPair(), id2, stageStart );

                auto transformCoordinates =
                    []( DataModel::FillerData::Data::SliceData& sliceData, const MR::AffineXf3f& xf )
                {
                    for ( MR::Vector3f& p : sliceData.contourPoints )
                    {
                        p = xf( p );
                    }

                    sliceData.plane = MR::transformed( sliceData.plane, xf );
                };

                if ( isToothLocal )
                {
                    // making coordinates local to tooth first stage where filler exists
                    transformCoordinates( fillerDataObj_->data.sideA, xf1.inverse() );
                    transformCoordinates( fillerDataObj_->data.sideB, xf2.inverse() );
                }
                else
                {
                    // making coordinates global
                    transformCoordinates( fillerDataObj_->data.sideA, xf1 );
                    transformCoordinates( fillerDataObj_->data.sideB, xf2 );
                }

                // rebuild edit gfx and filler gfx
                auto fillerDataObjBackup = fillerDataObj_;
                visualRepresentations_.erase( fillerObj_ );
                fillerObj_->detachFromParent();
                fillerObj_ = nullptr;
                clearFillerSelection_();
                fillerDataObj_ = fillerDataObjBackup;
                std::shared_ptr<MR::ObjectMesh> fillerObj = createFillerGfx_( *fillerDataObj_ );
                MR::SceneRoot::get().addChild( fillerObj );
                visualRepresentations_.emplace( fillerObj, fillerDataObj_ );
                fillerObj_ = fillerObj;
                prepareFillerEdit_();
                appendFillerEditHistory_( dataBefore, _t( "Toggle manual filler slice-follows-tooth" ) );
            }

            // Reflects/edits this filler's own 2-vs-3-contour state (empty sideI == central removed).
            bool centralRemoved = fillerDataObj_->data.sideI.contourPoints.empty();
            const std::string removeCentralLabel = std::string( _tr( "Remove central plane" ) ) + " (C)";
            if ( SI::UI::checkbox( removeCentralLabel.c_str(), &centralRemoved ) )
                setActiveFillerCentralRemoved_( centralRemoved );

            const std::string hideOthersLabel = std::string( _tr( "Hide other fillers" ) ) + " (H)";
            SI::UI::checkbox( hideOthersLabel.c_str(), &pluginParams_.hideInactiveFillers );

            ImGui::TextDisabled(
                "%s", _tr( "Hold A and click a plane to add a point; Alt + click a point to remove" ) );

            auto range = fillerDataObj_->data.stagesRange;
            const SI::UI::StageRangeEdit rangeEdit =
                SI::UI::drawStageRangeSliders( range.stageStart, range.stageEnd, jawOfSelectedFiller );
            if ( rangeEdit.editStarted )
                dataBeforeSliderEdit_ = fillerDataObj_->data;
            const bool stageRangeReleased = rangeEdit.editFinished;

            if ( range != fillerDataObj_->data.stagesRange )
            {
                // Apply on real change
                fillerDataObj_->data.stagesRange = range;
                changed = true;

                // Auto switch seems to be confusing in export
                // If we moved range outside of current range probably it is better to switch to place where selected
                // object now is available But that drops selection currently!!!
                // const int activeStageIndex = DataModel::StageController::instance().getActive().index;
                // if ( !( range.stageStart <= activeStageIndex && activeStageIndex <= range.stageEnd ) )
                //{
                //    std::shared_ptr<DataModel::FillerData> rememberedObj = fillerDataObj_;
                //    auto result =
                //        DataModel::StageController::instance().switchTo( DataModel::StageID{ range.stageStart } );
                //    if ( !result.has_value() )
                //    {
                //        Logs::error( "Failed to switch to stage" );
                //    }
                //
                //    for ( auto& [visual, obj] : visualRepresentations_ )
                //    {
                //        if ( rememberedObj == obj )
                //        {
                //            // force re-selection
                //            clearFillerSelection_();
                //            fillerDataObj_ = rememberedObj;
                //            fillerObj_ = visual;
                //
                //            prepareFillerEdit_();
                //            break;
                //        }
                //    }
                //}
            }

            if ( stageRangeReleased )
                appendFillerEditHistory_( dataBeforeSliderEdit_, _t( "Change manual filler stage range" ) );

            if ( SI::UI::button(
                     SI::UI::ButtonType::Standard, _tr( "Erase selected" ), { 0.f, 0.f },
                     _tr( "Erase selected filler" ) ) )
            {
                eraseFiller_( fillerDataObj_ );
            }

            if ( changed )
            {
                EventDataManualFillerChanged eventData;
                eventData.jawType = jawOfSelectedFiller;
                DataModel::signal()( { Event::Type::ManualFillerChanged, &eventData } );
            }
        }
        else
        {
            ImGui::Text( "%s", _tr( "Filler not selected." ) );
        }

        // ImGui::Text( "adjust filler params." );
    }
}

MR_REGISTER_RIBBON_ITEM( ManualFillersPlugin )
