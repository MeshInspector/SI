#include "RootProtrudeOutBoneWatcherPlugin.h"

#include "AnimationPlugin.h"
#include "AppStatePlugin.h"
#include "DeveloperModePlugin.h"
#include "SIUIElements.h"

#include "SmileInspectorBasicUtils/ScansColoringComputer.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/Threading.h"

#include "DataModel/SkullBone.h"

#include "Geometry/ReplaceRoot.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRBox.h"
#include "MRMesh/MRPointsToMeshProjector.h"
#include "MRMesh/MRSceneColors.h"
#include "MRViewer/MRPalette.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonRegisterItem.h"
#include "MRViewer/MRViewer.h"
#include "MRViewer/MRViewport.h"

namespace
{

std::unordered_map<JawType, std::shared_ptr<DataModel::SkullBone>> getActiveJawPairSkullBonesForActiveJawTypes()
{
    auto& jawPair = DataModel::getActiveJawPair();
    std::unordered_map<JawType, std::shared_ptr<DataModel::SkullBone>> bones;
    auto activeTypes = DataModel::getActiveJawTypes();
    for ( auto jawType : activeTypes )
    {
        if ( auto skull = DataModel::getSkullBone( jawPair, jawType ) )
        {
            bones.insert( { jawType, std::move( skull ) } );
        }
    }
    return bones;
}

// Last stage at which this jaw's heat map can still change: teeth stay at their final position after their
// final stage, but a later extraction drops a tooth out of the min-merge and recolors the bone again.
int jawLastChangeStage( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    const int setupFinalStage = DataModel::StageController::instance().getFinal().index;
    int lastStage = 0;
    for ( const auto& toothEntry : DataModel::getTeeth( jawPair, jawType ) )
    {
        const auto& tooth = **toothEntry;
        const auto presence = DataModel::getToothPresenceStageRange( jawPair, tooth.getToothID() );
        if ( !presence )
            continue; // never presented: contributes nothing at any stage
        lastStage = std::max( lastStage, tooth.getStages().getFinalStageIndex() );
        if ( presence->second < setupFinalStage )
            lastStage = std::max( lastStage, presence->second + 1 );
    }
    return std::min( lastStage, setupFinalStage );
}

// True if any active-jaw skull bone is visible in a shown viewport (present mask, like VisibilityWidget).
bool anyActiveJawBoneGloballyVisible()
{
    const MR::ViewportMask presentMask = MR::getViewerInstance().getPresentViewports();
    for ( const auto& [jawType, bone] : getActiveJawPairSkullBonesForActiveJawTypes() )
    {
        if ( bone && bone->globalVisibility( presentMask ) )
            return true;
    }
    return false;
}

} // namespace

void RootProtrudeOutBoneWatcherPlugin::rebuild_( const DataModel::SkullBone& bone, const DataModel::Tooth& tooth )
{
    MR::AffineXf3f xfToothToBone;
    xfToothToBone = bone.xf().inverse() * tooth.getStages().getInitialXf();

    const bool hideInitialRootsPenetration =
        MLHelpers::getConfig<bool, "technical.SkullBones.HideInitialRootsPenetration">();

    auto faces =
        CBCT::calcOutsideLargestPart( *bone.meshPtr(), *tooth.meshPtr(), xfToothToBone, hideInitialRootsPenetration );
    initialPosCache_[tooth.getToothID()] = std::move( faces );
}

void RootProtrudeOutBoneWatcherPlugin::rebuild_( const DentalBitset& changedIds )
{
    auto& jawPair = DataModel::getActiveJawPair();
    std::unordered_map<JawType, std::shared_ptr<DataModel::SkullBone>> bones =
        getActiveJawPairSkullBonesForActiveJawTypes();
    if ( bones.empty() )
    {
        return;
    }
    auto teeth = DataModel::getTeeth( jawPair );
    for ( const auto& tooth : teeth )
    {
        auto toothId = tooth->get()->getToothID();
        if ( changedIds[toothId] && bones.contains( toothId.jawType() ) && bones[toothId.jawType()] != nullptr )
        {
            rebuild_( *bones[toothId.jawType()], **tooth );
        }
    }
}

void RootProtrudeOutBoneWatcherPlugin::check_( const DataModel::SkullBone& bone, DataModel::Tooth& tooth )
{
    if ( !( initialPosCache_.index()[tooth.getToothID()] && initialPosCache_[tooth.getToothID()].count() ) )
    {
        return;
    }
    const float rootProtrusionDetectionDistanceLimit =
        MLHelpers::getConfig<float, "technical.SkullBones.RootProtrusionDetectionDistanceLimit">();
    MR::AffineXf3f xfToothToBone;
    xfToothToBone = bone.worldXf().inverse() * tooth.worldXf();
    auto faces = CBCT::checkRootIntersection(
        *bone.meshPtr(), *tooth.meshPtr(), xfToothToBone, initialPosCache_[tooth.getToothID()],
        rootProtrusionDetectionDistanceLimit );

    hasProtrusionCache_.set( tooth.getToothID(), faces.count() > 0 );

    tooth.selectFaces( faces );
}

void RootProtrudeOutBoneWatcherPlugin::check_( const DentalBitset& changedIds )
{
    auto& jawPair = DataModel::getActiveJawPair();
    std::unordered_map<JawType, std::shared_ptr<DataModel::SkullBone>> bones =
        getActiveJawPairSkullBonesForActiveJawTypes();
    if ( bones.empty() )
    {
        return;
    }
    auto teeth = DataModel::getTeeth( jawPair );
    for ( const auto& tooth : teeth )
    {
        auto toothId = tooth->get()->getToothID();
        if ( changedIds[toothId] && bones.contains( toothId.jawType() ) && bones[toothId.jawType()] != nullptr )
        {
            check_( *bones[toothId.jawType()], **tooth );
        }
    }
}

void RootProtrudeOutBoneWatcherPlugin::clear_()
{
    auto& jawPair = DataModel::getActiveJawPair();
    std::unordered_map<JawType, std::shared_ptr<DataModel::SkullBone>> bones =
        getActiveJawPairSkullBonesForActiveJawTypes();
    if ( bones.empty() )
    {
        return;
    }
    hasProtrusionCache_.clear();
    auto teeth = DataModel::getTeeth( jawPair );
    for ( const auto& tooth : teeth )
    {
        tooth->get()->selectFaces( {} );
    }
}

namespace
{
static RootProtrudeOutBoneWatcherPlugin* sInstance{ nullptr };
}

RootProtrudeOutBoneWatcherPlugin::RootProtrudeOutBoneWatcherPlugin()
  : PluginParent( "Root Protrusion Detection", WorkflowType::None, MR::StatePluginTabs::Other, "" )
{
    sInstance = this;
    // Persistent subscription: manages the cache even while the plugin is off (enable-time handler owns enabled).
    dataConnectionPersistent_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            switch ( event.type() )
            {
            case Event::Type::CaseOpened:
                if ( !isEnabled() )
                {
                    clearHeatMapCache_(); // new case: drop everything before prewarming
                    prewarmActiveSetup_();
                }
                break;
            case Event::Type::JawPairChanged:
                if ( !isEnabled() )
                    prewarmActiveSetup_(); // cache keyed by setup UID is retained across switches
                break;
            case Event::Type::CaseClosed:
                clearHeatMapCache_();
                break;
            case Event::Type::WorkflowModeChanged:
                refillActiveSetupCache_(); // editing enter drops + stops the fill; exit refills
                break;
            case Event::Type::TeethMeshChanged:
            case Event::Type::TeethStagingChanged:
            case Event::Type::TeethStatusChanged:
                clearHeatMapCache_(); // just drop; refilling here would thrash on per-stroke sculpting events
                break;
            default:
                break;
            }
        } );
}
RootProtrudeOutBoneWatcherPlugin::~RootProtrudeOutBoneWatcherPlugin() noexcept
{
    dataConnectionPersistent_.disconnect();
    stopHeatMapBackgroundFill_();
    heatMapBgTasks_.wait(); // drain at teardown so the task_group dtor won't terminate (the only wait() we do)
    sInstance = nullptr;
}

RootProtrudeOutBoneWatcherPlugin* RootProtrudeOutBoneWatcherPlugin::instance()
{
    return sInstance;
}

std::string RootProtrudeOutBoneWatcherPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();

    if ( const auto checkSkullBoneExists =
             DataModel::checkSkullBoneExists( DataModel::getActiveJawPair(), JawType::Unknown );
         !checkSkullBoneExists )
        return checkSkullBoneExists.error();

    return {};
}

bool RootProtrudeOutBoneWatcherPlugin::enableProtrusionMode_()
{
    const auto allTeeth = DataModel::getTeethIds( DataModel::getActiveJawPair() );
    rebuild_( allTeeth );
    check_( allTeeth );
    return true;
}

void RootProtrudeOutBoneWatcherPlugin::disableProtrusionMode_()
{
    clear_();
}

void RootProtrudeOutBoneWatcherPlugin::rebuildPalette_()
{
    // heatMapSettings_ is refreshed in onSmilePluginEnable_(); reuse it here.
    const auto& mode = ( heatMapPaletteMode_ == HeatMap::Mode::Sharp ) ? heatMapSettings_.VisualModes.Sharp
                                                                       : heatMapSettings_.VisualModes.Smooth;

    // Fresh map each time: a running background fill reads the previous one, so in-place update would race.
    colorMap_ = std::make_shared<Coloring::DistanceColorMap>( mode.points, mode.paletteSetup.colors );
    colorMap_->update(
        mode.points, mode.paletteSetup.discretization, mode.paletteSetup.filter, mode.paletteSetup.colors,
        mode.labelsDiscretization );

    if ( !mode.points.empty() )
    {
        paletteMinValue_ = mode.points.begin()->first;
        paletteMaxValue_ = mode.points.rbegin()->first;
    }
    heatMapMargin_ = heatMapSettings_.HeatMapMargin;
}

namespace
{
using clock_t_ = std::chrono::steady_clock;
inline double msBetween( const clock_t_::time_point& a, const clock_t_::time_point& b )
{
    return std::chrono::duration<double, std::milli>( b - a ).count();
}

// --- Shared heat-map passes, used by both the live recompute path and the off-screen cache fill. ---

// Bone verts inside the union of teeth bboxes (both xf in the same frame), expanded by `expand`.
MR::VertBitSet heatMapActiveVerts(
    const MR::Mesh& boneMesh, const MR::AffineXf3f& boneXf,
    const std::vector<std::pair<const MR::Mesh*, MR::AffineXf3f>>& teeth, const float expand )
{
    MR::VertBitSet activeVerts;
    activeVerts.resize( boneMesh.topology.vertSize() );
    MR::Box3f box;
    for ( const auto& [mesh, xf] : teeth )
        if ( mesh )
            box.include( mesh->computeBoundingBox( &xf ) );
    if ( !box.valid() )
        return activeVerts;
    box.min -= MR::Vector3f::diagonal( expand );
    box.max += MR::Vector3f::diagonal( expand );
    MR::BitSetParallelFor(
        boneMesh.topology.getValidVerts(),
        [&]( MR::VertId v )
        {
            if ( box.contains( boneXf( boneMesh.points[v] ) ) )
                activeVerts.set( v );
        } );
    return activeVerts;
}

// Signed distance from one tooth to the bone points over activeVerts (both xf in the same frame).
MR::VertScalars heatMapToothDist(
    const MR::Mesh& toothMesh, const MR::VertCoords& bonePoints, const MR::VertBitSet& activeVerts,
    const MR::AffineXf3f& toothXf, const MR::AffineXf3f& boneXf, const float limit )
{
    MR::AffineXf3f tx = toothXf, bx = boneXf;
    MR::MeshProjectionParameters params;
    params.refXf = &tx;
    params.xf = &bx;
    params.upDistLimitSq = limit * limit;
    return MR::findSignedDistances( toothMesh, bonePoints, &activeVerts, params );
}

// Min-merges per-tooth distances over activeVerts into colours; verts past paletteMax keep frontColor.
void heatMapColorize(
    MR::VertColors& colors, const MR::VertBitSet& activeVerts, const std::vector<const MR::VertScalars*>& distArrays,
    const Coloring::DistanceColorMap& colorMap, const float paletteMin, const float paletteMax,
    const MR::Color frontColor )
{
    const float maxValSafe = std::nextafter( paletteMax, std::numeric_limits<float>::lowest() );
    MR::BitSetParallelFor(
        activeVerts,
        [&]( MR::VertId v )
        {
            float d = std::numeric_limits<float>::max();
            for ( const auto* arr : distArrays )
            {
                const float dt = ( *arr )[v];
                if ( dt < d )
                    d = dt;
            }
            colors[v] = d <= paletteMax ? colorMap( std::clamp( d, paletteMin, maxValSafe ) ) : frontColor;
        } );
}
} // namespace

void RootProtrudeOutBoneWatcherPlugin::recomputeActiveVertsFor_( JawType jawType )
{
    auto jawIt = heatMapBones_.find( jawType );
    if ( jawIt == heatMapBones_.end() || !jawIt->second.bone )
        return;
    auto& jawState = jawIt->second;
    const auto boneMeshPtr = jawState.bone->meshPtr();
    if ( !boneMeshPtr )
        return;

    const auto& jawPair = DataModel::getActiveJawPair();
    const auto teeth = DataModel::getTeethPresented( jawPair, DataModel::getActiveStageIndex(), jawType );
    std::vector<std::pair<const MR::Mesh*, MR::AffineXf3f>> teethXf;
    teethXf.reserve( teeth.count() );
    for ( const auto& toothEntry : teeth )
    {
        const auto& tooth = **toothEntry;
        if ( const MR::Mesh* const m = tooth.meshPtr() )
            teethXf.emplace_back( m, tooth.worldXf() );
    }

    // Bulk-reset colours to bone front colour: verts that just left activeVerts must lose their heat colour.
    const auto frontColor = jawState.bone->getFrontColor( false );
    jawState.colors.assign( boneMeshPtr->topology.vertSize(), frontColor );
    jawState.colorsDirty = true;

    jawState.activeVerts =
        heatMapActiveVerts( *boneMeshPtr, jawState.bone->worldXf(), teethXf, paletteMaxValue_ + heatMapMargin_ );
}

void RootProtrudeOutBoneWatcherPlugin::recomputeToothDistFor_( JawType jawType, const DataModel::Tooth& tooth )
{
    auto jawIt = heatMapBones_.find( jawType );
    if ( jawIt == heatMapBones_.end() || !jawIt->second.bone )
        return;
    auto& jawState = jawIt->second;
    const auto boneMeshPtr = jawState.bone->meshPtr();
    const auto toothMeshPtr = tooth.meshPtr();
    if ( !boneMeshPtr || !toothMeshPtr )
        return;

    jawState.perToothDist[tooth.getToothID()] = heatMapToothDist(
        *toothMeshPtr, boneMeshPtr->points, jawState.activeVerts, tooth.worldXf(), jawState.bone->worldXf(),
        paletteMaxValue_ + heatMapMargin_ );
}

void RootProtrudeOutBoneWatcherPlugin::recomputeMinAndColorsFor_( JawType jawType )
{
    auto jawIt = heatMapBones_.find( jawType );
    if ( jawIt == heatMapBones_.end() || !jawIt->second.bone )
        return;
    auto& jawState = jawIt->second;
    const auto boneMeshPtr = jawState.bone->meshPtr();
    if ( !boneMeshPtr )
        return;
    const size_t nVerts = boneMeshPtr->topology.vertSize();

    const auto& jawPair = DataModel::getActiveJawPair();
    const auto teeth = DataModel::getTeethPresented( jawPair, DataModel::getActiveStageIndex(), jawType );

    // Gather pointers to populated per-tooth arrays once, outside the hot per-vertex loop.
    std::vector<const MR::VertScalars*> distArrays;
    distArrays.reserve( teeth.count() );
    for ( const auto& toothEntry : teeth )
    {
        const auto toothId = ( *toothEntry )->getToothID();
        if ( !jawState.perToothDist.index()[toothId] )
            continue;
        const MR::VertScalars& toothDist = jawState.perToothDist[toothId];
        if ( !toothDist.empty() )
            distArrays.push_back( &toothDist );
    }

    const auto frontColor = jawState.bone->getFrontColor( false );
    if ( jawState.colors.size() != nVerts )
        jawState.colors.assign( nVerts, frontColor );

    heatMapColorize(
        jawState.colors, jawState.activeVerts, distArrays, *colorMap_, paletteMinValue_, paletteMaxValue_, frontColor );
    jawState.colorsDirty = true;
}

void RootProtrudeOutBoneWatcherPlugin::recomputeHeatMapAll_()
{
    const bool traceOn = Logs::isLevelEnabled( spdlog::level::trace );
    const auto tStart = traceOn ? clock_t_::now() : clock_t_::time_point{};
    const auto& jawPair = DataModel::getActiveJawPair();
    const int stageIdx = DataModel::getActiveStageIndex();

    for ( auto& [jt, jawState] : heatMapBones_ )
    {
        if ( !jawState.bone )
            continue;
        const auto t0 = traceOn ? clock_t_::now() : clock_t_::time_point{};
        recomputeActiveVertsFor_( jt );
        const auto t1 = traceOn ? clock_t_::now() : clock_t_::time_point{};

        jawState.perToothDist.clear();
        // Stage-removed (or status-removed) teeth are skipped: getTeethPresented filters them out,
        // so they never contribute to the min-merge and the bone stays in its non-heatmap color near
        // their (former) socket.
        const auto teeth = DataModel::getTeethPresented( jawPair, stageIdx, jt );
        int teethCount = 0;
        // findSignedDistances already runs ParallelFor over test points internally
        // (see MRPointsToMeshProjector.cpp); wrapping this loop in tbb::parallel_for would only
        // oversubscribe TBB without improving throughput.
        for ( const auto& toothEntry : teeth )
        {
            recomputeToothDistFor_( jt, **toothEntry );
            ++teethCount;
        }
        const auto t2 = traceOn ? clock_t_::now() : clock_t_::time_point{};

        recomputeMinAndColorsFor_( jt );
        const auto t3 = traceOn ? clock_t_::now() : clock_t_::time_point{};

        if ( traceOn )
            Logs::trace(
                "ToothBoneDistance full jaw={}: activeVerts {} ({:.1f}ms), {} teeth distances ({:.1f}ms), "
                "recolor ({:.1f}ms)",
                int( jt ), int( jawState.activeVerts.count() ), msBetween( t0, t1 ), teethCount, msBetween( t1, t2 ),
                msBetween( t2, t3 ) );
    }
    if ( traceOn )
        Logs::trace( "ToothBoneDistance full total: {:.1f}ms", msBetween( tStart, clock_t_::now() ) );

    heatMapDistValid_ = true; // activeVerts + all per-tooth distances now match the shown stage
}

void RootProtrudeOutBoneWatcherPlugin::recomputeHeatMapForChangedTeeth_( const DentalBitset& changedIds )
{
    const bool traceOn = Logs::isLevelEnabled( spdlog::level::trace );
    const auto& jawPair = DataModel::getActiveJawPair();
    const int stageIdx = DataModel::getActiveStageIndex();

    // Drop cache entries for teeth that are no longer presented at the active stage. Otherwise their
    // last-known distances would still contribute to the min-merge and stain the bone near an empty
    // socket.
    DentalBitset droppedFromJaw;
    for ( const auto id : changedIds )
    {
        if ( DataModel::isToothPresented( jawPair, id, stageIdx ) )
            continue;
        auto it = heatMapBones_.find( id.jawType() );
        if ( it == heatMapBones_.end() )
            continue;
        it->second.perToothDist.remove( id );
        droppedFromJaw.insert( id );
    }

    for ( auto& [jt, jawState] : heatMapBones_ )
    {
        if ( !jawState.bone || !jawState.bone->isVisible() )
            continue;

        const auto t0 = traceOn ? clock_t_::now() : clock_t_::time_point{};
        const auto teeth = DataModel::getTeethPresented( jawPair, stageIdx, jt );
        int updatedCount = 0;
        for ( const auto& toothEntry : teeth )
        {
            const auto toothId = ( *toothEntry )->getToothID();
            if ( !changedIds[toothId] )
                continue;
            recomputeToothDistFor_( jt, **toothEntry );
            ++updatedCount;
        }
        // Recolor even with 0 recomputed teeth if a tooth was dropped from this jaw - the min-merge
        // result still changes.
        bool dropped = false;
        for ( const auto id : droppedFromJaw )
        {
            if ( id.jawType() == jt )
            {
                dropped = true;
                break;
            }
        }
        if ( updatedCount == 0 && !dropped )
            continue;
        const auto t1 = traceOn ? clock_t_::now() : clock_t_::time_point{};

        recomputeMinAndColorsFor_( jt );
        const auto t2 = traceOn ? clock_t_::now() : clock_t_::time_point{};

        if ( traceOn )
            Logs::trace(
                "ToothBoneDistance incr jaw={}: {} teeth ({:.1f}ms), recolor ({:.1f}ms)", int( jt ), updatedCount,
                msBetween( t0, t1 ), msBetween( t1, t2 ) );
    }
}

// TODO: honour ToothBoneDistance::parseDistanceSource(loadSettings().DistanceSource) once RootOnly is implemented.
bool RootProtrudeOutBoneWatcherPlugin::enableHeatMapMode_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return false;

    const auto activeBones = getActiveJawPairSkullBonesForActiveJawTypes();
    for ( const auto& [jt, bone] : activeBones )
    {
        if ( !DataModel::hasTeeth( jawPair, jt ) )
            continue;
        HeatMapJawState jawState;
        jawState.bone = bone;
        jawState.lastChangeStage = jawLastChangeStage( jawPair, jt );
        jawState.originalColoringType = bone->getColoringType();
        jawState.originalVertColors = bone->getVertsColorMap();
        jawState.originalGlobalAlpha = bone->getGlobalAlphaForAllViewports();
        bone->setColoringType( MR::ColoringType::VertsColorMap );
        heatMapBones_[jt] = std::move( jawState );
    }
    if ( heatMapBones_.empty() )
        return false;

    applyBoneAlpha_();
    if ( heatMapSettings_.DepthPeelPassesForHeatMapOnly > 0 )
        setDepthPeelPasses_( heatMapSettings_.DepthPeelPassesForHeatMapOnly );
    renderStats_ = {};
    logRenderSetup_();

    rebuildPalette_();
    const bool decimationWanted =
        boneDecimation_.OnHeatMap && !boneDecimationCancelled_ && anyActiveBoneNeedsDecimation_();
    if ( boneDecimationRunning_ || ( decimationWanted && decimateBones_( true ) ) )
    {
        // plain bones until applyDecimatedBones_ re-enters here over the light meshes with the compute and the fill
        for ( auto& [jt, jawState] : heatMapBones_ )
        {
            const auto boneMeshPtr = jawState.bone->meshPtr();
            if ( !boneMeshPtr )
                continue;
            jawState.colors.assign( boneMeshPtr->topology.vertSize(), jawState.bone->getFrontColor( false ) );
            jawState.colorsDirty = true;
        }
        return true;
    }
    recomputeHeatMapAll_();
    startHeatMapBackgroundFill_();
    return true;
}

void RootProtrudeOutBoneWatcherPlugin::applyBoneAlpha_()
{
    for ( auto& [jt, jawState] : heatMapBones_ )
    {
        if ( !jawState.bone )
            continue;
        if ( opaqueBone_ )
            jawState.bone->setGlobalAlphaForAllViewports( MR::ViewportProperty<uint8_t>( uint8_t( 255 ) ) );
        else
            jawState.bone->setGlobalAlphaForAllViewports( jawState.originalGlobalAlpha );
    }
}

void RootProtrudeOutBoneWatcherPlugin::setDepthPeelPasses_( int passes )
{
    if ( originalDepthPeelPasses_ < 0 )
        originalDepthPeelPasses_ = viewer->getDepthPeelNumPasses();
    viewer->setDepthPeelNumPasses( passes );
}

void RootProtrudeOutBoneWatcherPlugin::logRenderSetup_() const
{
    Logs::info(
        "HeatMap render setup: framebuffer {}x{} (pixel ratio {:.2f}), MSAA {}, scene texture {}, alpha sort {}, "
        "depth peeling {} ({} passes)",
        viewer->framebufferSize.x, viewer->framebufferSize.y, viewer->pixelRatio, viewer->getMSAA(),
        viewer->isSceneTextureEnabled(), viewer->isAlphaSortEnabled(), viewer->isDepthPeelingEnabled(),
        viewer->getDepthPeelNumPasses() );

    const auto& jawPair = DataModel::getActiveJawPair();
    const int stageIdx = DataModel::getActiveStageIndex();
    for ( const auto& [jt, jawState] : heatMapBones_ )
    {
        const auto boneMeshPtr = jawState.bone ? jawState.bone->meshPtr() : nullptr;
        if ( !boneMeshPtr )
            continue;
        size_t teethFaces = 0;
        for ( const auto& toothEntry : DataModel::getTeethPresented( jawPair, stageIdx, jt ) )
            if ( const auto toothMeshPtr = ( *toothEntry )->meshPtr() )
                teethFaces += toothMeshPtr->topology.numValidFaces();
        Logs::info(
            "HeatMap render setup: jaw {} bone {} verts / {} faces, global alpha {} -> {}, teeth {} faces", int( jt ),
            boneMeshPtr->topology.numValidVerts(), boneMeshPtr->topology.numValidFaces(),
            int( jawState.originalGlobalAlpha.get() ), int( jawState.bone->getGlobalAlpha() ), teethFaces );
    }
}

void RootProtrudeOutBoneWatcherPlugin::sampleRenderStats_()
{
    if ( heatMapSettings_.RenderStatsLogPeriodSec <= 0.f )
        return;
    const auto now = clock_t_::now();
    if ( renderStats_.drawCalls == 0 )
        renderStats_.periodStart = now;
    ++renderStats_.drawCalls;
    renderStats_.drawTimeMsSum += viewer->getPrevFrameDrawTimeMillisec();

    const double periodMs = msBetween( renderStats_.periodStart, now );
    if ( periodMs < heatMapSettings_.RenderStatsLogPeriodSec * 1000.0 )
        return;
    const double periodSec = periodMs / 1000.0;
    int boneAlpha = -1;
    for ( const auto& [jt, jawState] : heatMapBones_ )
        if ( jawState.bone )
            boneAlpha = int( jawState.bone->getGlobalAlpha() );
    Logs::info(
        "HeatMap render: fps {}, draw calls {:.0f}/s, scene renders {:.0f}/s, max {} tris per scene render, "
        "avg draw {:.1f}ms, depth-peel passes {}, bone alpha {}",
        viewer->getFPS(), renderStats_.drawCalls / periodSec, renderStats_.sceneRenders / periodSec,
        renderStats_.maxTriangles, renderStats_.drawTimeMsSum / renderStats_.drawCalls, viewer->getDepthPeelNumPasses(),
        boneAlpha );
    renderStats_ = {};
}

namespace
{

// Every setup's bone shares the mesh (cloneJawPair shallow-clones it), so the light one goes to all of them.
std::vector<std::shared_ptr<DataModel::SkullBone>> bonesSharingMesh( const MR::Mesh* const mesh )
{
    std::vector<std::shared_ptr<DataModel::SkullBone>> sharingBones;
    for ( int jawPairIndex = 0; jawPairIndex < DataModel::getJawPairCount(); ++jawPairIndex )
        for ( const auto jawType : { JawType::Upper, JawType::Lower } )
        {
            const auto bone = DataModel::getSkullBone( DataModel::getJawPair( jawPairIndex ), jawType );
            if ( bone && bone->meshPtr() == mesh && !bone->isMeshFullProtectedForEditing() )
                sharingBones.push_back( bone );
        }
    return sharingBones;
}

// Snapshotted on the main thread; the worker reads nothing of the scene.
struct BoneDecimationJob
{
    JawType jawType = JawType::Unknown;
    std::shared_ptr<const MR::Mesh> sourceMesh;
    MR::Box3f teethBox;
};

// Runs on the progress-bar thread, so it works on copies: the scene and the heat-map fill still read the originals.
std::vector<std::shared_ptr<MR::Mesh>> decimateBoneMeshes(
    const std::vector<BoneDecimationJob>& jobs, const DataModel::SkullBoneDecimationSettings& settings )
{
    std::vector<std::shared_ptr<MR::Mesh>> decimatedMeshes;
    for ( size_t jobIndex = 0; jobIndex < jobs.size(); ++jobIndex )
    {
        const auto& job = jobs[jobIndex];
        decimatedMeshes.push_back(
            DataModel::decimateSkullBoneMesh(
                *job.sourceMesh, job.jawType, job.teethBox, settings,
                MR::subprogress( MR::ProgressBar::callBackSetProgress, jobIndex, jobs.size() ) ) );
    }
    return decimatedMeshes;
}

// The active setup's bones the decimation takes and what the worker needs of each; the scene is read here only.
std::vector<BoneDecimationJob> collectBoneDecimationJobs(
    const DataModel::SkullBoneDecimationSettings& settings, const bool onlyHeavyBones,
    std::vector<std::shared_ptr<DataModel::SkullBone>>* bones )
{
    const auto jawPair = DataModel::getActiveJawPair();
    std::vector<BoneDecimationJob> jobs;
    for ( const auto& [jawType, bone] : getActiveJawPairSkullBonesForActiveJawTypes() )
    {
        if ( !bone || !bone->meshPtr() || bone->isMeshFullProtectedForEditing() )
            continue;
        if ( onlyHeavyBones && !DataModel::skullBoneNeedsDecimation( *bone->meshPtr(), settings ) )
            continue;
        const auto teethBox = DataModel::teethBoxInBoneMesh( jawPair, jawType, bone->xf().inverse() );
        if ( !teethBox )
            continue;
        jobs.push_back( { jawType, bone->sharedMesh(), *teethBox } );
        if ( bones )
            bones->push_back( bone );
    }
    return jobs;
}

} // namespace

bool RootProtrudeOutBoneWatcherPlugin::anyActiveBoneNeedsDecimation_() const
{
    return !collectBoneDecimationJobs( boneDecimation_, true, nullptr ).empty();
}

bool RootProtrudeOutBoneWatcherPlugin::decimateBones_( const bool onlyHeavyBones )
{
    if ( boneDecimationRunning_ )
        return false;
    if ( DataModel::isCaseLocked() )
    {
        Logs::warn( "Bone decimation skipped: the case is locked" );
        return false;
    }
    std::vector<std::shared_ptr<DataModel::SkullBone>> bones;
    const auto jobs = collectBoneDecimationJobs( boneDecimation_, onlyHeavyBones, &bones );
    if ( jobs.empty() )
        return false;

    // the cache would be filled over the meshes about to be replaced
    boneDecimationRunning_ = true;
    stopHeatMapBackgroundFill_();
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        "Decimate Bone",
        [this, bones, jobs, settings = boneDecimation_]() -> std::function<void()>
        {
            auto decimatedMeshes = decimateBoneMeshes( jobs, settings );
            return [this, bones, decimatedMeshes]()
            {
                applyDecimatedBones_( bones, decimatedMeshes );
            };
        } );
    return true;
}

void RootProtrudeOutBoneWatcherPlugin::applyDecimatedBones_(
    const std::vector<std::shared_ptr<DataModel::SkullBone>>& bones,
    const std::vector<std::shared_ptr<MR::Mesh>>& meshes )
{
    boneDecimationRunning_ = false;
    const bool heatMapShown = isEnabled() && mode_ == Mode::HeatMap;
    bool anyMesh = false;
    for ( const auto& mesh : meshes )
    {
        if ( mesh )
            anyMesh = true;
        else
            boneDecimationCancelled_ = true;
    }
    if ( DataModel::isCaseLocked() )
    {
        Logs::warn( "Bone decimation dropped: the case got locked while it ran" );
        anyMesh = false;
    }
    if ( !anyMesh )
    {
        // the heat map was waiting for the light meshes: it goes on over the bones as they are
        if ( heatMapShown )
        {
            recomputeHeatMapAll_();
            startHeatMapBackgroundFill_();
        }
        return;
    }
    // The heat-map state is sized to the old vertex count. The originals are kept for the eventual disable, less
    // the colours, which fit the old mesh only; a disable here would upload them for nothing.
    std::unordered_map<JawType, HeatMapJawState> originalStates;
    if ( heatMapShown )
    {
        stopHeatMapBackgroundFill_();
        heatMapRecomputePending_ = false;
        heatMapDirtyTeeth_.clear();
        for ( auto& [jt, jawState] : heatMapBones_ )
            jawState.originalVertColors = {};
        originalStates = std::move( heatMapBones_ );
        heatMapBones_.clear();
    }
    clearHeatMapCache_();
    for ( size_t boneIndex = 0; boneIndex < bones.size(); ++boneIndex )
    {
        if ( !meshes[boneIndex] )
            continue;
        for ( const auto& bone : bonesSharingMesh( bones[boneIndex]->meshPtr() ) )
        {
            bone->setVertsColorMap( {} );
            bone->setMesh( meshes[boneIndex] );
        }
    }
    if ( !heatMapShown )
        return;
    enableHeatMapMode_();
    for ( auto& [jt, jawState] : heatMapBones_ )
    {
        const auto original = originalStates.find( jt );
        if ( original == originalStates.end() )
            continue;
        jawState.originalColoringType = original->second.originalColoringType;
        jawState.originalGlobalAlpha = original->second.originalGlobalAlpha;
    }
}

void RootProtrudeOutBoneWatcherPlugin::draw_()
{
    if ( mode_ != Mode::HeatMap || heatMapSettings_.RenderStatsLogPeriodSec <= 0.f )
        return;
    ++renderStats_.sceneRenders;
    // drawSignal fires after the opaque pass and every depth-peeling pass, so the counter already holds them all
    renderStats_.maxTriangles = std::max(
        renderStats_.maxTriangles,
        viewer->getLastFrameGLPrimitivesCount( MR::Viewer::GLPrimitivesType::TriangleElementsNum ) );
}

void RootProtrudeOutBoneWatcherPlugin::disableHeatMapMode_()
{
    // Drop queued recompute so a re-enable / mode / jaw-pair switch acts fresh.
    stopHeatMapBackgroundFill_();
    heatMapRecomputePending_ = false;
    heatMapDirtyTeeth_.clear();
    for ( auto& [jt, jawState] : heatMapBones_ )
    {
        if ( !jawState.bone )
            continue;
        jawState.bone->setVertsColorMap( jawState.originalVertColors );
        jawState.bone->setColoringType( jawState.originalColoringType );
        jawState.bone->setGlobalAlphaForAllViewports( jawState.originalGlobalAlpha );
        // Drop the pending upload so preDraw_ doesn't overwrite the originals we just restored.
        jawState.colorsDirty = false;
    }
    heatMapBones_.clear();
    colorMap_.reset();
    if ( originalDepthPeelPasses_ >= 0 )
    {
        viewer->setDepthPeelNumPasses( originalDepthPeelPasses_ );
        originalDepthPeelPasses_ = -1;
    }
}

bool RootProtrudeOutBoneWatcherPlugin::onSmilePluginEnable_()
{
    const auto bones = getActiveJawPairSkullBonesForActiveJawTypes();
    if ( bones.empty() )
        return false;

    // Snapshot config once per enable; downstream hot-path methods read from this cache.
    heatMapSettings_ = ToothBoneDistance::loadSettings();
    mode_ = ( heatMapSettings_.DefaultMode == "Protrusion" ) ? Mode::Protrusion : Mode::HeatMap;
    opaqueBone_ = heatMapSettings_.OpaqueBone;
    boneDecimation_ = DataModel::loadSkullBoneDecimationSettings();
    boneDecimationCancelled_ = false;

    const bool modeReady = ( mode_ == Mode::Protrusion ) ? enableProtrusionMode_() : enableHeatMapMode_();
    if ( !modeReady )
        return false;

    // Both modes need the bone visible; default scene state often has it hidden under the gingivas.
    // Preserve historic Protrusion-mode UX: bones in, gingivas out for the duration of the plugin.
    // Done AFTER the mode-specific enable succeeded so visibility flip and the signal subscription
    // do not leak when enable fails (e.g. HeatMap mode with no teeth on the active jaw pair).
    auto& jawPair = DataModel::getActiveJawPair();
    Visibility::setGingivasVisible( false, jawPair );
    Visibility::setSkullBonesVisible( true, jawPair );

    dataConnection_.disconnect();
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( mode_ == Mode::Protrusion )
            {
                EventDataTeethContactChanged eventDataTeethContactChanged;
                if ( event.type() == Event::Type::TeethMeshChanged )
                {
                    if ( const auto eventData = reinterpret_cast<EventDataTeethChanged*>( event.data() ) )
                    {
                        DentalBitset changedIds = eventData->toothIds;
                        rebuild_( changedIds );
                    }
                }
                else if ( event.type() == Event::Type::CaseOpened || event.type() == Event::Type::JawPairChanged )
                {
                    rebuild_( DataModel::getTeethIds( DataModel::getActiveJawPair() ) );
                }
                else if (
                    event.type() == Event::Type::TeethXfChanged || event.type() == Event::Type::TeethStagingChanged )
                {
                    if ( const auto eventData = reinterpret_cast<EventDataTeethChanged*>( event.data() ) )
                    {
                        DentalBitset changedIds = eventData->toothIds;
                        check_( changedIds );
                    }
                }
            }
            else // Mode::HeatMap
            {
                // Handlers only mark state; preDraw_ does one coalesced recompute per frame.
                switch ( event.type() )
                {
                case Event::Type::TeethMeshChanged:
                case Event::Type::TeethXfChanged:
                case Event::Type::TeethStagingChanged:
                    // Live incremental recompute only; cache invalidation is owned by the permanent subscription.
                    if ( const auto eventData = reinterpret_cast<EventDataTeethChanged*>( event.data() ) )
                        heatMapDirtyTeeth_ = heatMapDirtyTeeth_ | eventData->toothIds;
                    break;
                case Event::Type::TeethStatusChanged:
                    {
                        // Queue affected ids; unpresented ones get dropped in recomputeHeatMapForChangedTeeth_.
                        if ( const auto eventData = reinterpret_cast<EventDataTeethStatusChanged*>( event.data() ) )
                        {
                            const auto jp = DataModel::getActiveJawPair();
                            const int stageIdx = DataModel::getActiveStageIndex();
                            const auto changedIds =
                                DataModel::getChangedPresentedStatusTeethIds( jp, stageIdx, *eventData );
                            if ( !changedIds.empty() )
                                heatMapDirtyTeeth_ = heatMapDirtyTeeth_ | changedIds;
                        }
                        break;
                    }
                case Event::Type::StageChanged:
                    // Every tooth moves; follow it live from cache (or a deferred rebuild on miss).
                    heatMapRecomputePending_ = true;
                    heatMapDisplayStage_ = DataModel::getActiveStageIndex();
                    break;
                case Event::Type::AnimationDataChanged:
                    // Player moves teeth; follow it from cache at the player's current stage.
                    heatMapRecomputePending_ = true;
                    if ( const auto eventData = reinterpret_cast<EventDataAnimation*>( event.data() ) )
                        heatMapDisplayStage_ = eventData->currentStage;
                    break;
                case Event::Type::CaseOpened:
                    // New case reuses jaw-pair indices for different setups: drop the cache first.
                    clearHeatMapCache_();
                    disableHeatMapMode_();
                    enableHeatMapMode_();
                    break;
                case Event::Type::JawPairChanged:
                    // Cache is keyed by setup index and retained across setup switches.
                    disableHeatMapMode_();
                    enableHeatMapMode_();
                    break;
                default:
                    break;
                }
            }
        } );

    return true;
}

bool RootProtrudeOutBoneWatcherPlugin::onSmilePluginDisable_()
{
    dataConnection_.disconnect();
    if ( mode_ == Mode::Protrusion )
        disableProtrusionMode_();
    else
    {
        disableHeatMapMode_();
        clearHeatMapCache_();
    }

    auto& jawPair = DataModel::getActiveJawPair();
    Visibility::setGingivasVisible( true, jawPair );
    Visibility::setSkullBonesVisible( false, jawPair );
    return true;
}

void RootProtrudeOutBoneWatcherPlugin::setMode( Mode mode )
{
    if ( mode == mode_ )
        return;
    Logs::info(
        "RootProtrudeOutBoneWatcherPlugin: mode switched {} -> {}",
        mode_ == Mode::Protrusion ? "Protrusion" : "HeatMap", mode == Mode::Protrusion ? "Protrusion" : "HeatMap" );
    if ( isEnabled() )
    {
        // Switch off current mode visuals, then on the new one.
        // Visibility flags set by enableProtrusionMode_() are deliberately preserved across the switch:
        // disable<X>_ does NOT touch visibility, only its own visualization state.
        if ( mode_ == Mode::Protrusion )
            clear_();
        else
            disableHeatMapMode_();

        mode_ = mode;

        if ( mode_ == Mode::Protrusion )
        {
            const auto allTeeth = DataModel::getTeethIds( DataModel::getActiveJawPair() );
            rebuild_( allTeeth );
            check_( allTeeth );
        }
        else
        {
            enableHeatMapMode_();
        }
    }
    else
    {
        mode_ = mode;
    }
}

void RootProtrudeOutBoneWatcherPlugin::preDraw_()
{
    // Switch off (restoring default visibility) once every jaw bone is hidden, unless config opts out.
    if ( heatMapSettings_.CloseWhenBonesHidden && !anyActiveJawBoneGloballyVisible() )
    {
        enable( false );
        return;
    }

    if ( mode_ != Mode::HeatMap || !colorMap_ )
        return;

    sampleRenderStats_();

    // One recompute per frame: full (gated by player/drag) wins over incremental; none while a decimation runs.
    const auto* animation = AnimationPlugin::instance();
    if ( heatMapRecomputePending_ && !boneDecimationRunning_ )
    {
        const bool navBusy = ( animation && animation->isPlaying() ) || ImGui::IsMouseDown( ImGuiMouseButton_Left );
        const int displayStage = heatMapDisplayStage_.load();
        const int stage = displayStage >= 0 ? displayStage : DataModel::getActiveStageIndex();
        // Warm cache follows the movement live (applied every frame); only the live recompute is deferred.
        if ( tryApplyHeatMapFromCache_( stage ) )
        {
            heatMapRecomputePending_ = false;
            heatMapDirtyTeeth_.clear();
        }
        else if ( !navBusy )
        {
            heatMapRecomputePending_ = false;
            heatMapDirtyTeeth_.clear();
            recomputeHeatMapAll_();
        }
    }
    else if ( !heatMapDirtyTeeth_.empty() && !boneDecimationRunning_ )
    {
        const auto dirty = heatMapDirtyTeeth_;
        heatMapDirtyTeeth_.clear();
        // If the last frame came from cache, activeVerts/perToothDist are stale: full-rebuild them first.
        if ( heatMapDistValid_ )
            recomputeHeatMapForChangedTeeth_( dirty );
        else
            recomputeHeatMapAll_();
    }

    // Coalesced GPU upload: multiple TeethXfChanged events per frame collapse to one setVertsColorMap.
    for ( auto& [jt, jawState] : heatMapBones_ )
    {
        if ( !jawState.bone || !jawState.colorsDirty )
            continue;
        jawState.bone->setVertsColorMap( jawState.colors );
        jawState.colorsDirty = false;
    }
    const auto params = ToothBoneDistance::makeLegendWindowParams( heatMapSettings_ );
    // Palette label background follows the viewport background; override + restore so it tracks config.
    auto& viewport = MR::getViewerInstance().viewport();
    const auto originalBackground = viewport.getParameters().backgroundColor;
    const bool viewportNeedsRedraw = viewport.getRedrawFlag();
    viewport.setBackgroundColor( params.labelsBackgroundColor );
    const auto& originalLabelsColor = MR::SceneColors::get( MR::SceneColors::Labels );
    MR::SceneColors::set( MR::SceneColors::Labels, params.labelsColor );
    // Distinct window name so the legend doesn't merge with the plugin's dialog (both use plugin_name otherwise).
    colorMap_->getPalette().draw( _tr( "Bone Heat Map" ), params.legendWindowPos, params.legendWindowSize );
    MR::SceneColors::set( MR::SceneColors::Labels, originalLabelsColor );
    viewport.setBackgroundColor( originalBackground );
    // Both setBackgroundColor calls raise the redraw flag, which re-renders the whole scene every other idle frame.
    if ( !viewportNeedsRedraw )
        viewport.resetRedrawFlag();
}

void RootProtrudeOutBoneWatcherPlugin::setHeatMapPaletteMode_( HeatMap::Mode mode )
{
    if ( mode == heatMapPaletteMode_ )
        return;
    heatMapPaletteMode_ = mode;
    if ( !isEnabled() || mode_ != Mode::HeatMap )
        return;
    rebuildPalette_();
    clearHeatMapCache_(); // colours depend on the palette
    recomputeHeatMapAll_();
    startHeatMapBackgroundFill_();
}

void RootProtrudeOutBoneWatcherPlugin::drawDialog( ImGuiContext* ctx )
{
    // Content is empty outside dev mode (see drawDialogContent_); skip the window so it isn't drawn.
    if ( !DeveloperModePlugin::isDeveloperModeEnabled() )
        return;
    SmileBasePlugin::drawDialog( ctx );
}

void RootProtrudeOutBoneWatcherPlugin::drawDialogContent_( ImGuiContext* )
{
    if ( !DeveloperModePlugin::isDeveloperModeEnabled() )
        return;

    if ( SI::UI::radioButton( _tr( "Root Protrusion" ), mode_ == Mode::Protrusion ) )
        setMode( Mode::Protrusion );
    ImGui::SameLine();
    if ( SI::UI::radioButton( _tr( "Bone Heat Map" ), mode_ == Mode::HeatMap ) )
        setMode( Mode::HeatMap );

    // Sharp/Smooth toggle is gated to dev mode until the production UX for it is finalized.
    // Without this control the JSON Sharp preset is effectively dead config.
    if ( mode_ == Mode::HeatMap )
    {
        ImGui::Separator();
        ImGui::TextUnformatted( "Palette (dev):" );
        ImGui::SameLine();
        if ( SI::UI::radioButton( "Smooth##palette", heatMapPaletteMode_ == HeatMap::Mode::Smooth ) )
            setHeatMapPaletteMode_( HeatMap::Mode::Smooth );
        ImGui::SameLine();
        if ( SI::UI::radioButton( "Sharp##palette", heatMapPaletteMode_ == HeatMap::Mode::Sharp ) )
            setHeatMapPaletteMode_( HeatMap::Mode::Sharp );

        ImGui::Separator();
        ImGui::TextUnformatted( "Render (dev):" );
        if ( SI::UI::checkbox( "Opaque bone##render", &opaqueBone_ ) )
            applyBoneAlpha_();
        int depthPeelPasses = viewer->getDepthPeelNumPasses();
        if ( depthPeelPasses > 0 && SI::UI::slider( "Depth peel passes##render", depthPeelPasses, 1, 5 ) )
            setDepthPeelPasses_( depthPeelPasses );

        ImGui::Separator();
        ImGui::TextUnformatted( "Bone decimation (dev, irreversible):" );
        constexpr ImGuiSliderFlags cVertCountFlags = ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp;
        SI::UI::slider( "Teeth box margin, mm##decimation", boneDecimation_.TeethBoxMargin, 0.f, 30.f, "%.1f" );
        SI::UI::slider(
            "Verts near teeth##decimation", boneDecimation_.VertsNearTeeth, 10000, 2000000, "%d", cVertCountFlags );
        SI::UI::slider(
            "Verts elsewhere##decimation", boneDecimation_.VertsElsewhere, 1000, 500000, "%d", cVertCountFlags );
        if ( SI::UI::button( SI::UI::ButtonType::Secondary, "Decimate bone##decimation", {} ) )
            decimateBones_( false );
    }
}

bool RootProtrudeOutBoneWatcherPlugin::hasProtrusion( const ToothID& toothId )
{
    return isEnabled() && mode_ == Mode::Protrusion ? hasProtrusionCache_[toothId] : false;
}

namespace
{

// Immutable per-tooth input for off-screen distance computation (jaw-local space).
struct HeatMapToothInput
{
    std::shared_ptr<const MR::Mesh> mesh;
    MR::AffineXf3f localXf;
};

// All inputs to compute one (setup, jaw, stage) colour buffer; snapshotted on the main thread.
struct HeatMapWorkItem
{
    std::string jawPairUid;
    JawType jawType = JawType::Unknown;
    int stage = -1;
    std::shared_ptr<const MR::Mesh> boneMesh;
    MR::AffineXf3f boneLocalXf;
    MR::Color frontColor;
    std::vector<HeatMapToothInput> teeth;
};

// Pure, thread-safe full colour computation for one bone at one stage; mirrors the live pipeline.
MR::VertColors computeStageHeatMapColors(
    const MR::Mesh& boneMesh, const MR::AffineXf3f& boneLocalXf, const MR::Color frontColor,
    const std::vector<HeatMapToothInput>& teeth, const Coloring::DistanceColorMap& colorMap, const float paletteMin,
    const float paletteMax, const float margin, const std::atomic<unsigned>& currentGeneration,
    const unsigned fillGeneration )
{
    MR::VertColors colors;
    colors.assign( boneMesh.topology.vertSize(), frontColor );

    std::vector<std::pair<const MR::Mesh*, MR::AffineXf3f>> teethXf;
    teethXf.reserve( teeth.size() );
    for ( const auto& t : teeth )
        teethXf.emplace_back( t.mesh.get(), t.localXf );

    const float expand = paletteMax + margin;
    const MR::VertBitSet activeVerts = heatMapActiveVerts( boneMesh, boneLocalXf, teethXf, expand );
    if ( currentGeneration.load() != fillGeneration )
        return colors;

    std::vector<MR::VertScalars> perTooth;
    perTooth.reserve( teeth.size() );
    for ( const auto& t : teeth )
    {
        if ( currentGeneration.load() != fillGeneration )
            return colors;
        if ( t.mesh )
            perTooth.push_back(
                heatMapToothDist( *t.mesh, boneMesh.points, activeVerts, t.localXf, boneLocalXf, expand ) );
    }
    if ( currentGeneration.load() != fillGeneration )
        return colors;

    std::vector<const MR::VertScalars*> distArrays;
    distArrays.reserve( perTooth.size() );
    for ( const auto& d : perTooth )
        if ( !d.empty() )
            distArrays.push_back( &d );

    heatMapColorize( colors, activeVerts, distArrays, colorMap, paletteMin, paletteMax, frontColor );
    return colors;
}

// Snapshots inputs for the active setup (all jaws / stages) on the main thread, current stage first.
std::vector<HeatMapWorkItem> buildHeatMapWorkItems()
{
    std::vector<HeatMapWorkItem> items;
    const auto activeJawPair = DataModel::getActiveJawPair();
    if ( !activeJawPair )
        return items;
    const int activeStage = DataModel::getActiveStageIndex();
    const std::initializer_list<JawType> jawTypes = { JawType::Upper, JawType::Lower };

    // The player scrubs the whole setup range; each jaw only needs entries up to its own last change.
    const int setupFinalStage = DataModel::StageController::instance().getFinal().index;
    std::unordered_map<JawType, int> jawLastChange;
    for ( const auto jt : jawTypes )
        jawLastChange[jt] = jawLastChangeStage( activeJawPair, jt );

    std::unordered_map<const MR::Mesh*, std::shared_ptr<const MR::Mesh>> toothMeshCopies;
    std::set<std::pair<int, int>> queued; // (jawType, stage) pairs already added
    const auto addItem = [&]( const std::shared_ptr<DataModel::JawPair>& jp, const JawType jt, const int stage )
    {
        if ( !queued.emplace( int( jt ), stage ).second )
            return; // stages past a jaw's last change clamp onto the same entry
        const auto bone = DataModel::getSkullBone( jp, jt );
        if ( !bone || !bone->meshPtr() )
            return;
        HeatMapWorkItem item;
        item.jawPairUid = jp->getUid();
        item.jawType = jt;
        item.stage = stage;
        item.boneMesh = bone->sharedMesh();
        item.boneLocalXf = bone->xf();
        item.frontColor = bone->getFrontColor( false );
        for ( const auto& toothEntry : DataModel::getTeethPresented( jp, stage, jt ) )
        {
            const auto& tooth = **toothEntry;
            const MR::Mesh* const meshPtr = tooth.meshPtr();
            if ( !meshPtr )
                continue;
            auto& meshCopy = toothMeshCopies[meshPtr];
            if ( !meshCopy )
                meshCopy = std::make_shared<const MR::Mesh>( *meshPtr );
            item.teeth.push_back( { meshCopy, DataModel::calcToothStageTransform( jp, tooth.getToothID(), stage ) } );
        }
        // Keep even empty-teeth stages (trivial all-front buffer) so tryApply doesn't miss and recompute both jaws.
        items.push_back( std::move( item ) );
    };

    // Active setup only: current stage first, then outward over the whole setup range. Each jaw's stage is
    // clamped to its last change, so a jaw that settles earlier still covers the stages above it.
    for ( const auto jt : jawTypes )
    {
        for ( int d = 0; d <= setupFinalStage; ++d )
        {
            if ( activeStage + d <= setupFinalStage )
                addItem( activeJawPair, jt, std::min( activeStage + d, jawLastChange[jt] ) );
            if ( d != 0 && activeStage - d >= 0 )
                addItem( activeJawPair, jt, std::min( activeStage - d, jawLastChange[jt] ) );
        }
    }
    return items;
}

} // namespace

void RootProtrudeOutBoneWatcherPlugin::startHeatMapBackgroundFill_()
{
    if ( !heatMapSettings_.CacheEnabled || !Threading::isMultiThread() || !colorMap_ ||
         AppState::isTeethEditingActive() || boneDecimationRunning_ )
        return;
    stopHeatMapBackgroundFill_();

    auto items = std::make_shared<std::vector<HeatMapWorkItem>>( buildHeatMapWorkItems() );
    if ( items->empty() )
        return;
    reserveSetupInCache_( items->front().jawPairUid ); // LRU bookkeeping + evict beyond MaxCachedSetups
    auto colorMap = colorMap_;
    const float paletteMin = paletteMinValue_, paletteMax = paletteMaxValue_, margin = heatMapMargin_;
    const unsigned fillGeneration = heatMapFillGeneration_.load();
    Logs::info(
        "HeatMap cache fill started: setup {}, {} entries, {} threads", items->front().jawPairUid, items->size(),
        tbb::this_task_arena::max_concurrency() );
    heatMapBgTasks_.run(
        [this, items, colorMap, paletteMin, paletteMax, margin, fillGeneration]()
        {
            const auto startTime = clock_t_::now();
            int computedCount = 0;
            int alreadyCachedCount = 0;
            bool cancelled = false;
            for ( const auto& item : *items )
            {
                if ( heatMapFillGeneration_.load() != fillGeneration )
                {
                    cancelled = true;
                    break;
                }
                const HeatMapCacheKey key{ item.jawPairUid, item.jawType, item.stage };
                {
                    std::lock_guard<std::mutex> lock( heatMapCacheMutex_ );
                    if ( heatMapCache_.find( key ) != heatMapCache_.end() )
                    {
                        ++alreadyCachedCount;
                        continue;
                    }
                }
                if ( !item.boneMesh )
                    continue;
                MR::VertColors colors = computeStageHeatMapColors(
                    *item.boneMesh, item.boneLocalXf, item.frontColor, item.teeth, *colorMap, paletteMin, paletteMax,
                    margin, heatMapFillGeneration_, fillGeneration );
                std::lock_guard<std::mutex> lock( heatMapCacheMutex_ );
                if ( heatMapFillGeneration_.load() != fillGeneration )
                {
                    cancelled = true;
                    break; // cancelled during compute: don't publish a stale entry
                }
                heatMapCache_.emplace( key, std::move( colors ) );
                ++computedCount;
            }
            logHeatMapCacheFill_(
                cancelled, computedCount, alreadyCachedCount, msBetween( startTime, clock_t_::now() ) );
        } );
}

void RootProtrudeOutBoneWatcherPlugin::logHeatMapCacheFill_(
    bool cancelled, int computedCount, int alreadyCachedCount, double elapsedMs )
{
    size_t cacheBytes = 0;
    size_t cacheEntries = 0;
    {
        std::lock_guard<std::mutex> lock( heatMapCacheMutex_ );
        cacheEntries = heatMapCache_.size();
        for ( const auto& [key, colors] : heatMapCache_ )
            cacheBytes += colors.size() * sizeof( MR::Color );
    }
    Logs::info(
        "HeatMap cache fill {}: computed {}, already cached {}, {:.1f}s ({:.0f}ms per entry), cache {} entries / {:.0f} MB",
        cancelled ? "cancelled" : "finished", computedCount, alreadyCachedCount, elapsedMs / 1000.0,
        computedCount > 0 ? elapsedMs / computedCount : 0.0, cacheEntries, cacheBytes / ( 1024.0 * 1024.0 ) );
}

void RootProtrudeOutBoneWatcherPlugin::stopHeatMapBackgroundFill_()
{
    // No wait()/join: blocking a pending TBB task on the WASM main thread can trap; the fill self-terminates.
    heatMapFillGeneration_.fetch_add( 1 );
}

void RootProtrudeOutBoneWatcherPlugin::clearHeatMapCache_()
{
    stopHeatMapBackgroundFill_();
    std::lock_guard<std::mutex> lock( heatMapCacheMutex_ );
    heatMapCache_.clear();
    heatMapSetupLru_.clear();
}

void RootProtrudeOutBoneWatcherPlugin::touchSetupLruLocked_( const std::string& setupUid )
{
    const auto it = std::find( heatMapSetupLru_.begin(), heatMapSetupLru_.end(), setupUid );
    if ( it != heatMapSetupLru_.end() )
        heatMapSetupLru_.erase( it );
    heatMapSetupLru_.push_front( setupUid );
}

void RootProtrudeOutBoneWatcherPlugin::reserveSetupInCache_( const std::string& setupUid )
{
    std::lock_guard<std::mutex> lock( heatMapCacheMutex_ );
    touchSetupLruLocked_( setupUid );
    const int limit = heatMapSettings_.MaxCachedSetups;
    if ( limit <= 0 )
        return; // unlimited
    while ( (int)heatMapSetupLru_.size() > limit )
    {
        const std::string victim = heatMapSetupLru_.back();
        heatMapSetupLru_.pop_back();
        for ( auto it = heatMapCache_.begin(); it != heatMapCache_.end(); )
        {
            if ( it->first.jawPairUid == victim )
                it = heatMapCache_.erase( it );
            else
                ++it;
        }
    }
}

bool RootProtrudeOutBoneWatcherPlugin::tryApplyHeatMapFromCache_( int stage )
{
    if ( !heatMapSettings_.CacheEnabled || !Threading::isMultiThread() )
        return false;
    const auto activeJawPair = DataModel::getActiveJawPair();
    if ( !activeJawPair )
        return false;
    const std::string uid = activeJawPair->getUid();

    // Collect element pointers under the lock (map refs survive background inserts), copy outside it.
    std::vector<std::pair<JawType, const MR::VertColors*>> hits;
    {
        std::lock_guard<std::mutex> lock( heatMapCacheMutex_ );
        for ( const auto& [jt, jawState] : heatMapBones_ )
        {
            if ( !jawState.bone )
                continue;
            // Nothing changes for this jaw past its last-change stage, so that entry holds the right colours.
            const int jawStage = std::min( stage, jawState.lastChangeStage );
            const auto it = heatMapCache_.find( { uid, jt, jawStage } );
            if ( it == heatMapCache_.end() )
                return false;
            hits.emplace_back( jt, &it->second );
        }
        touchSetupLruLocked_( uid ); // full hit: keep this setup most-recently-used
    }
    if ( hits.empty() )
        return false;
    for ( const auto& [jt, colors] : hits )
    {
        auto& jawState = heatMapBones_[jt];
        jawState.colors = *colors; // big copy done outside the lock
        jawState.colorsDirty = true;
    }
    heatMapDistValid_ = false; // colours came from cache; activeVerts/perToothDist are stale for this stage
    return true;
}

void RootProtrudeOutBoneWatcherPlugin::prewarmActiveSetup_()
{
    if ( !Threading::isMultiThread() )
        return;
    heatMapSettings_ = ToothBoneDistance::loadSettings();
    if ( !heatMapSettings_.CacheEnabled || !heatMapSettings_.PrewarmOnSetupChange )
        return;
    if ( getActiveJawPairSkullBonesForActiveJawTypes().empty() )
        return; // not a CBCT case
    boneDecimation_ = DataModel::loadSkullBoneDecimationSettings();
    if ( boneDecimation_.OnHeatMap && anyActiveBoneNeedsDecimation_() )
        return; // the heat map decimates this bone when switched on, and a cache over it would be dropped then
    rebuildPalette_();
    startHeatMapBackgroundFill_();
}

void RootProtrudeOutBoneWatcherPlugin::refillActiveSetupCache_()
{
    clearHeatMapCache_(); // drop stale + stop any running fill
    if ( AppState::isTeethEditingActive() )
        return; // recompute blocked while editing; refills on editor exit (WorkflowModeChanged)
    if ( isEnabled() )
        startHeatMapBackgroundFill_();
    else
        prewarmActiveSetup_();
}

MR_REGISTER_RIBBON_ITEM( RootProtrudeOutBoneWatcherPlugin )
