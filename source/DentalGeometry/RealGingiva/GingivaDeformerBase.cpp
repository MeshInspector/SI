#include "GingivaDeformerBase.h"

#include "BaseClearance.h"
#include "CollarCleanup.h"
#include "CrossingCleanup.h"
#include "CrownPatches.h"
#include "MarginShift.h"
#include "RootClearance.h"
#include "ToothSockets.h"

#include "Geometry/MeshGeometryUtils.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRFillContours2D.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRMeshMath.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRSurfaceDistance.h"

namespace
{

// a scan's slivers and tiny edges are its noise: their stretch or turn shows nothing, yet would fire on every stage
constexpr float cMinJudgedEdgeLength = 0.01f; // mm
constexpr float cMinJudgedDoubleArea = 1e-4f; // mm^2, the length of the cross product of two edges

bool isEdgeStretched(
    const MR::VertCoords& zeroStagePoints, const MR::VertCoords& points, const MR::VertId from, const MR::VertId to,
    const float maxStretch )
{
    const float zeroStageLength = ( zeroStagePoints[to] - zeroStagePoints[from] ).length();
    const float length = ( points[to] - points[from] ).length();
    return zeroStageLength >= cMinJudgedEdgeLength &&
        ( length > zeroStageLength * maxStretch || length * maxStretch < zeroStageLength );
}

bool isTangled(
    const MR::MeshTopology& topology, const MR::VertCoords& zeroStagePoints, const MR::VertCoords& points,
    const MR::FaceId f, const float minTurnCos, const float maxStretch )
{
    const MR::ThreeVertIds faceVerts = topology.getTriVerts( f );
    return RealGingiva::isFaceTurned(
               MR::dirDblArea( topology, zeroStagePoints, f ), MR::dirDblArea( topology, points, f ), minTurnCos,
               cMinJudgedDoubleArea ) ||
        isEdgeStretched( zeroStagePoints, points, faceVerts[0], faceVerts[1], maxStretch ) ||
        isEdgeStretched( zeroStagePoints, points, faceVerts[1], faceVerts[2], maxStretch ) ||
        isEdgeStretched( zeroStagePoints, points, faceVerts[2], faceVerts[0], maxStretch );
}

size_t countBottomFacesTurnedUp( const MR::Mesh& mesh, const MR::FaceBitSet& bottom, const MR::Vector3f& occlusalDir )
{
    size_t turnedCount = 0;
    for ( const MR::FaceId f : bottom )
        if ( mesh.topology.hasFace( f ) && MR::dot( mesh.dirDblArea( f ), occlusalDir ) > 0.f )
            ++turnedCount;
    return turnedCount;
}

// the base ring placed by the teeth may leave the bottom's old triangulation turned over: the ring is filled anew flat
MR::Expected<size_t> refillTurnedBottom( DataModel::GingivaResult& deformed, const MR::Vector3f& occlusalDir )
{
    MR::Mesh& mesh = deformed.mesh;
    MR::FaceBitSet& bottom = deformed.regions.bottom;
    const size_t turnedCount = countBottomFacesTurnedUp( mesh, bottom, occlusalDir );
    if ( turnedCount == 0 )
        return turnedCount;
    std::vector<MR::EdgeId> holeEdges;
    for ( const MR::EdgeLoop& loop : MR::findLeftBoundary( mesh.topology, bottom ) )
        if ( !loop.empty() )
            holeEdges.push_back( loop.front() );
    const MR::FaceId firstNewFace( mesh.topology.faceSize() );
    mesh.deleteFaces( bottom );
    if ( auto filled = MR::fillContours2D( mesh, holeEdges ); !filled )
        return MR::unexpected( "The turned bottom could not be filled anew: " + filled.error() );
    bottom = mesh.topology.getValidFaces();
    for ( MR::FaceId f( 0 ); f < firstNewFace && f < bottom.size(); ++f )
        bottom.reset( f );
    deformed.regions.restoreBottomBoundary( mesh.topology );
    return turnedCount;
}

// planned on the zero stage, where the ring lies as scanned: a plan made on the moved surface can fold over itself
DentalContainer<std::vector<RealGingiva::UnderToothHoleFill>> planUnderToothRefills(
    const MR::Mesh& zeroStageMesh, const DentalContainer<MR::FaceBitSet>& underTooth )
{
    MR::Mesh refilled = zeroStageMesh;
    DentalContainer<std::vector<RealGingiva::UnderToothHoleFill>> plans;
    for ( const auto patch : underTooth )
    {
        if ( patch->none() )
            continue;
        std::vector<RealGingiva::UnderToothHoleFill>& holeFills = plans[patch.id()];
        // one patch at a time keeps what borders it, a bridge or the next patch, which deleteFaces would drop as lone
        for ( const MR::EdgeLoop& hole : MR::delRegionKeepBd( refilled, *patch ) )
        {
            if ( hole.empty() )
                continue;
            RealGingiva::UnderToothHoleFill holeFill{ hole.front(), MR::getHoleFillPlan( refilled, hole.front() ) };
            MR::HoleFillPlan executedPlan = holeFill.plan;
            MR::executeHoleFillPlan( refilled, hole.front(), executedPlan );
            holeFills.push_back( std::move( holeFill ) );
        }
    }
    return plans;
}

// the plan's hole edges border the patch here as they did on the zero stage, so cutting the patch opens its holes
bool fitsThePlan(
    const MR::MeshTopology& topology, const MR::FaceBitSet& patch,
    const std::vector<RealGingiva::UnderToothHoleFill>& holeFills )
{
    return !holeFills.empty() &&
        std::ranges::all_of(
            holeFills,
            [&]( const RealGingiva::UnderToothHoleFill& holeFill )
            {
                const MR::FaceId patchFace = topology.left( holeFill.holeEdge );
                const MR::FaceId outerFace = topology.right( holeFill.holeEdge );
                return patchFace && patch.test( patchFace ) && ( !outerFace || !patch.test( outerFace ) );
            } );
}

bool isCancelled( const DataModel::GingivaDeformerInput& input )
{
    return input.cancelled && input.cancelled->load( std::memory_order_relaxed );
}

constexpr float cMarginShiftTolerance = 0.01f; // mm

std::string toothName( const ToothID tooth )
{
    return tooth.isValid() ? fmt::format( "tooth {}", toString( tooth ) ) : std::string( "nowhere" );
}

// a dragged frame measures only under trace: it runs on every mouse move
class MarginShiftLog
{
public:
    MarginShiftLog(
        const DataModel::GingivaDeformerInput& input, const DataModel::GingivaResult& deformed,
        const std::vector<RealGingiva::MarginRing>& rings )
      : isRealTime_( input.isRealTime ), occlusalDir_( input.basis.occlusalDir )
    {
        enabled_ = !isRealTime_ || Logs::isLevelEnabled( spdlog::level::trace );
        stepsEnabled_ = Logs::isLevelEnabled( isRealTime_ ? spdlog::level::trace : spdlog::level::debug );
        if ( !enabled_ )
            return;
        ringPoints_ = RealGingiva::collectRingPoints( rings, deformed.mesh.points );
        startEdge_ = RealGingiva::findCrownEdge( deformed.mesh, deformed.regions.crown );
        if ( stepsEnabled_ )
            lastEdge_ = startEdge_;
    }

    void logStep( const std::string_view stepName, const DataModel::GingivaResult& deformed )
    {
        ++stepCount_;
        if ( !stepsEnabled_ )
            return;
        RealGingiva::CrownEdge edge = RealGingiva::findCrownEdge( deformed.mesh, deformed.regions.crown );
        const std::string description = RealGingiva::describeMarginShift(
            RealGingiva::measureMarginShift( lastEdge_, edge, occlusalDir_, cMarginShiftTolerance, ringPoints_ ) );
        if ( isRealTime_ )
            Logs::trace( "Real gingiva cleanup on a dragged frame, {}: the margin {}", stepName, description );
        else
            Logs::debug( "Real gingiva cleanup, {}: the margin {}", stepName, description );
        lastEdge_ = std::move( edge );
    }

    void logFillDepth(
        const std::string_view stepName, const MR::Mesh& meshBefore, const RealGingiva::CollarCleanup& cleanup,
        const DataModel::GingivaResult& deformed ) const
    {
        if ( isRealTime_ || !Logs::isLevelEnabled( spdlog::level::debug ) )
            return;
        const RealGingiva::FillDepth depth = RealGingiva::measureFillDepth(
            meshBefore, cleanup.removedFaces, deformed.mesh, cleanup.newFaces, deformed.regions.crown, ringPoints_ );
        Logs::debug(
            "Real gingiva cleanup, {}: the fill lies under the surface it replaced by up to {:.2f} mm under the crowns "
            "({}), {:.2f} mm in the gingiva ({})",
            stepName, depth.crownDepth, toothName( depth.crownTooth ), depth.gingivaDepth,
            toothName( depth.gingivaTooth ) );
    }

    void logPass(
        const DataModel::GingivaResult& deformed, const int pass, const RealGingiva::CollarCleanup& cleanup,
        const MR::Mesh* meshBefore )
    {
        const std::string stepName = fmt::format( "pass {}", pass + 1 );
        logStep( stepName, deformed );
        if ( meshBefore )
            logFillDepth( stepName, *meshBefore, cleanup, deformed );
    }

    void logWhole( const DataModel::GingivaResult& deformed ) const
    {
        if ( !enabled_ || stepCount_ == 0 )
            return;
        RealGingiva::CrownEdge finalEdge;
        if ( !stepsEnabled_ )
            finalEdge = RealGingiva::findCrownEdge( deformed.mesh, deformed.regions.crown );
        const RealGingiva::MarginShift shift = RealGingiva::measureMarginShift(
            startEdge_, stepsEnabled_ ? lastEdge_ : finalEdge, occlusalDir_, cMarginShiftTolerance, ringPoints_ );
        const std::string description = RealGingiva::describeMarginShift( shift );
        if ( isRealTime_ )
            Logs::trace( "Real gingiva cleanup on a dragged frame: the margin {}", description );
        else if ( shift.movedPointCount > 0 )
            Logs::info( "Real gingiva cleanup: the margin {}", description );
        else
            Logs::debug( "Real gingiva cleanup: the margin {}", description );
    }
private:
    bool isRealTime_ = false;
    bool enabled_ = false;
    bool stepsEnabled_ = false; // each step's own shift, logged at debug
    MR::Vector3f occlusalDir_;
    std::vector<RealGingiva::RingPoint> ringPoints_;
    RealGingiva::CrownEdge startEdge_;
    RealGingiva::CrownEdge lastEdge_;
    int stepCount_ = 0;
};

// empty, and the patch left as it is, when the plan does not fit this mesh
MR::FaceBitSet refillPatch(
    MR::Mesh& mesh, const MR::FaceBitSet& patch, const std::vector<RealGingiva::UnderToothHoleFill>& holeFills,
    const float maxEdgeLen, const int relaxIterations )
{
    MR::FaceBitSet newFaces;
    if ( fitsThePlan( mesh.topology, patch, holeFills ) )
    {
        (void)MR::delRegionKeepBd( mesh, patch );
        MR::UndirectedEdgeBitSet ringEdges;
        for ( const RealGingiva::UnderToothHoleFill& holeFill : holeFills )
        {
            for ( const MR::EdgeId e : MR::trackRightBoundaryLoop( mesh.topology, holeFill.holeEdge ) )
                ringEdges.autoResizeSet( e.undirected() );
            MR::HoleFillPlan plan = holeFill.plan;
            MR::executeHoleFillPlan( mesh, holeFill.holeEdge, plan, &newFaces );
        }
        // the same area at the same edge length takes about as many faces as before, so four times that is plenty
        const int maxEdgeSplits = int( 4 * patch.count() );
        RealGingiva::subdividePatch( mesh, newFaces, ringEdges, ringEdges, maxEdgeLen, maxEdgeSplits );
        RealGingiva::smoothRegion( mesh, MR::getInnerVerts( mesh.topology, newFaces ), true, relaxIterations );
    }
    return newFaces;
}

} // namespace

namespace RealGingiva
{

MR::Expected<void> GingivaDeformerBase::prepare(
    const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const DataModel::GingivaBasis& basis,
    const DataModel::BaseRingLayout* baseRing )
{
    prepared_ = false;
    rings_ = collectMarginRings( zeroStageMesh.topology, markup.underTooth );
    if ( rings_.empty() )
        return MR::unexpected( "No margin rings to carry the gingiva by" );
    if ( auto prepared = prepareSurface_( zeroStageMesh, markup, basis, rings_ ); !prepared )
        return prepared;
    const bool needsTopologyCopy = params_.relayUnderTooth || params_.untangle.enabled || params_.sockets.enabled ||
        markup.exportRegions.wall.any();
    zeroStageTopology_ =
        needsTopologyCopy ? std::make_shared<const MR::MeshTopology>( zeroStageMesh.topology ) : nullptr;
    const MR::FaceBitSet patches = unionOfPatches( markup.underTooth );
    preparePostProcessing_( zeroStageMesh, markup, patches );
    if ( auto prepared = prepareRemeshing_( zeroStageMesh, markup, patches ); !prepared )
        return prepared;
    if ( auto prepared = wallFollower_.prepare(
             zeroStageMesh, zeroStageTopology_, markup, rings_, params_.baseSmoothingRadius, baseRing );
         !prepared )
        return prepared;
    prepared_ = true;
    return {};
}

SurfaceSolveSetup GingivaDeformerBase::setUpSurfaceSolve_(
    const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const DataModel::GingivaBasis& basis,
    const std::vector<MarginRing>& rings ) const
{
    return setUpSurfaceSolve(
        zeroStageMesh, markup, basis, rings, params_.distalAnchorOffset, params_.cutLineFollowsTeeth );
}

MR::Expected<void> GingivaDeformerBase::deformPoints(
    const DataModel::GingivaDeformerInput& input, MR::VertCoords& points ) const
{
    if ( !prepared_ )
        return MR::unexpected( "The gingiva deformer was not prepared" );
    if ( points.size() != input.zeroStageMesh.points.size() )
        return MR::unexpected( "The gingiva deformer was given points of another mesh" );
    const std::vector<RingMotion> motions =
        computeRingMotions( rings_, input.zeroStageToothXfs, input.targetToothXfs, input.zeroStageMesh.points );
    const bool teethMove = std::ranges::any_of( motions, &RingMotion::moves );
    const MR::FaceBitSet missingSockets = collectMissingSockets_( input );
    if ( !teethMove && missingSockets.none() )
        return {};
    const bool wallFollows = teethMove || ( missingSockets.any() && params_.sockets.smoothCutLine );
    const std::vector<MR::Vector3f> stageBaseRing =
        wallFollows ? wallFollower_.layOutStageBaseRing( input ) : std::vector<MR::Vector3f>{};
    // a tooth extracted while none moves still leaves its socket to smooth, on a surface that stays where it was
    if ( teethMove )
    {
        // the solve down the wall holds the base where the teeth carry it, not where the zero stage put it
        if ( params_.cutLineFollowsTeeth )
            wallFollower_.placeBase( input, motions, stageBaseRing, points );
        if ( auto deformed = deformSurfacePoints_( input, motions, points ); !deformed )
            return deformed;
        if ( params_.relayUnderTooth )
            relayUnderTooth_( input.zeroStageMesh, points );
        if ( params_.untangle.enabled )
            untangle_( input.zeroStageMesh, points );
    }
    if ( missingSockets.any() )
        findSocketSmoother_( input.zeroStageMesh, missingSockets )->apply( points );
    // after the surface: the follower takes the trimline it has just been given as the top of the wall
    if ( wallFollows )
        wallFollower_.follow( input, motions, stageBaseRing, points );
    // after the wall: until the follower moves it, the wall stands where the zero stage put it
    if ( params_.rootClearance.enabled && teethMove )
        keepClearOfRoots_( input, points );
    if ( params_.baseClearance.enabled )
        keepAboveBase_( input, points );
    return {};
}

std::shared_ptr<const SocketSmoother> GingivaDeformerBase::findSocketSmoother_(
    const MR::Mesh& zeroStageMesh, const MR::FaceBitSet& missingSockets ) const
{
    const SocketSmoothingParams smoothingParams{
        .blendWidth = params_.sockets.blendWidth, .relaxIterations = params_.sockets.relaxIterations };
    return socketSmoothers_.findOrMake(
        missingSockets,
        [&]
        {
            return std::make_shared<const SocketSmoother>(
                zeroStageMesh, zeroStageTopology_, missingSockets, smoothingParams );
        } );
}

void GingivaDeformerBase::preparePostProcessing_(
    const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const MR::FaceBitSet& patches )
{
    const MR::MeshTopology& topology = zeroStageMesh.topology;
    const MR::VertBitSet patchInnerVerts = MR::getInnerVerts( topology, patches );
    const MR::VertBitSet marginRingVerts = MR::getIncidentVerts( topology, patches ) - patchInnerVerts;
    underToothSmoother_.reset();
    if ( params_.relayUnderTooth && patchInnerVerts.any() )
        underToothSmoother_ =
            std::make_unique<GeometryUtils::DisplacementSmoother>( zeroStageTopology_, patchInnerVerts );

    deformableFaces_ = markup.deformable;
    heldVerts_ = marginRingVerts | MR::getBoundaryVerts( topology, &deformableFaces_ ) | surfaceHeldVerts_;
    // one pass over the scan and the wall together, so that no seam is held between them along the trimline
    trimlineVerts_ = MR::getIncidentVerts( topology, deformableFaces_ ) &
        MR::getIncidentVerts( topology, markup.exportRegions.wall );
    rootClearedVerts_ = MR::getIncidentVerts( topology, deformableFaces_ | markup.exportRegions.wall ) -
        MR::getIncidentVerts( topology, markup.exportRegions.bottom ) - marginRingVerts - patchInnerVerts;
    baseClearedVerts_ = markup.exportRegions.bottom.any()
        ? topology.getValidVerts() - MR::getIncidentVerts( topology, markup.exportRegions.bottom ) - marginRingVerts
        : MR::VertBitSet{};
    toothSockets_ =
        params_.sockets.enabled ? findToothSockets( zeroStageMesh, markup ) : DentalContainer<MR::FaceBitSet>{};
    socketSmoothers_.clear();
    if ( params_.sockets.enabled && params_.sockets.smoothCutLine )
        toothSockets_ = extendSocketsOntoWall(
            zeroStageMesh, std::move( toothSockets_ ), markup.exportRegions.wall, params_.sockets.wallReach );
    marginDistances_ = params_.rootClearance.enabled && params_.rootClearance.marginTaper > 0.f
        ? MR::computeSurfaceDistances( zeroStageMesh, marginRingVerts, params_.rootClearance.marginTaper )
        : MR::VertScalars{};
}

void GingivaDeformerBase::relayUnderTooth_( const MR::Mesh& zeroStageMesh, MR::VertCoords& points ) const
{
    if ( underToothSmoother_ )
        underToothSmoother_->apply( zeroStageMesh.points, points );
}

void GingivaDeformerBase::untangle_( const MR::Mesh& zeroStageMesh, MR::VertCoords& points ) const
{
    const MR::MeshTopology& topology = zeroStageMesh.topology;
    const float minTurnCos = std::cos( std::clamp( params_.untangle.maxTurnDeg, 1.f, 179.f ) * MR::PI_F / 180.f );
    const float maxStretch = std::max( params_.untangle.maxStretch, 1.01f );

    MR::FaceBitSet tangled( topology.faceSize() );
    MR::BitSetParallelFor(
        deformableFaces_,
        [&]( const MR::FaceId f )
        {
            if ( isTangled( topology, zeroStageMesh.points, points, f, minTurnCos, maxStretch ) )
                tangled.set( f );
        } );
    if ( tangled.none() )
        return;

    MR::expand( topology, tangled, std::max( params_.untangle.expandHops, 0 ) );
    tangled &= deformableFaces_;
    const MR::VertBitSet freeVerts = MR::getInnerVerts( topology, tangled ) - heldVerts_;
    if ( freeVerts.none() )
        return;
    // the motion is smoothed, not the positions, so the zero-stage shape survives
    GeometryUtils::DisplacementSmoother( zeroStageTopology_, freeVerts ).apply( zeroStageMesh.points, points );

    smoothRegion( topology, points, freeVerts, false, params_.untangle.relaxIterations );
}

MR::FaceBitSet GingivaDeformerBase::collectMissingSockets_( const DataModel::GingivaDeformerInput& input ) const
{
    MR::FaceBitSet missingSockets;
    for ( const auto socket : toothSockets_ )
    {
        if ( !input.targetToothXfs.index()[socket.id()] )
            missingSockets |= *socket;
    }
    return missingSockets;
}

void GingivaDeformerBase::keepClearOfRoots_(
    const DataModel::GingivaDeformerInput& input, MR::VertCoords& points ) const
{
    const RootClearanceStats stats = keepClearOfRoots(
        input, input.zeroStageMesh.topology, rootClearedVerts_, trimlineVerts_, marginDistances_,
        { .minClearance = params_.rootClearance.minClearance,
          .marginTaper = params_.rootClearance.marginTaper,
          .spreadRadius = params_.rootClearance.spreadRadius,
          .iterations = params_.rootClearance.iterations },
        points );
    if ( !input.isRealTime && stats.intrudedVertCount > 0 )
        Logs::info(
            "Real gingiva: {} vertices came closer to a root than allowed, the worst by {:.2f} mm; after the push {} "
            "still are, the worst by {:.2f} mm",
            stats.intrudedVertCount, stats.worstMissingBefore, stats.remainingVertCount, stats.worstMissingAfter );
}

void GingivaDeformerBase::keepAboveBase_( const DataModel::GingivaDeformerInput& input, MR::VertCoords& points ) const
{
    if ( baseClearedVerts_.none() )
        return;
    const MR::Plane3f basePlane( input.basis.occlusalDir.normalized(), input.markup.bottomOcclusalLevel );
    const BaseClearanceStats stats = keepAboveBase(
        input.zeroStageMesh.topology, input.zeroStageMesh.points, basePlane, baseClearedVerts_, trimlineVerts_,
        params_.baseClearance, points );
    if ( !input.isRealTime && stats.sunkVertCount > 0 )
        Logs::info(
            "Real gingiva: {} vertices went under the base plane, the deepest by {:.2f} mm; lifted {:.2f} mm above "
            "it, {} of them again after the relax; {} faces around turned over by the lift",
            stats.sunkVertCount, stats.deepestBelowBase, params_.baseClearance.clearance, stats.remainingVertCount,
            stats.turnedFaceCount );
}

MR::Expected<void> GingivaDeformerBase::prepareRemeshing_(
    const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const MR::FaceBitSet& patches )
{
    refillEdgeLength_ = longestInnerEdge( zeroStageMesh, patches );
    const bool fillsAnew = params_.underToothFill == DataModel::UnderToothFill::FilledAnew ||
        params_.underToothFill == DataModel::UnderToothFill::FilledAnewWhereMissing;
    refillPlans_ = fillsAnew ? planUnderToothRefills( zeroStageMesh, markup.underTooth )
                             : DentalContainer<std::vector<UnderToothHoleFill>>{};

    collarFaces_ = markup.deformable - patches;
    collarEdgeLength_ =
        collarFaces_.any() ? GeometryUtils::getAverageEdgeLength( MR::MeshPart( zeroStageMesh, &collarFaces_ ) ) : 0.f;
    zeroStageSelfIntersectionPairs_.clear();
    if ( !params_.cleanup.fixSelfIntersections )
        return {};
    auto zeroStagePairs = findSelfIntersectingPairs( zeroStageMesh, markup.deformable );
    if ( !zeroStagePairs )
        return MR::unexpected( std::move( zeroStagePairs.error() ) );
    zeroStageSelfIntersectionPairs_ = std::move( *zeroStagePairs );
    return {};
}

MR::Expected<void> GingivaDeformerBase::remeshDeformed_(
    const DataModel::GingivaDeformerInput& input, DataModel::GingivaResult& deformed ) const
{
    if ( isCancelled( input ) )
        return MR::unexpectedOperationCanceled();
    if ( !input.isRealTime )
    {
        auto turnedBottomCount = refillTurnedBottom( deformed, input.basis.occlusalDir.normalized() );
        if ( !turnedBottomCount )
            return MR::unexpected( std::move( turnedBottomCount.error() ) );
        if ( *turnedBottomCount > 0 )
            Logs::info(
                "Real gingiva: {} faces of the bottom turned over, the bottom filled anew with {} faces",
                *turnedBottomCount, deformed.regions.bottom.count() );
    }
    auto missingToothPatches = remeshUnderTooth_( input, deformed );
    if ( !missingToothPatches )
        return MR::unexpected( std::move( missingToothPatches.error() ) );
    if ( !params_.cleanup.refillLongEdges && !params_.cleanup.fixSelfIntersections )
        return {};
    // the patches may have been filled anew on this stage, so they are taken as the mesh has them now
    MR::FaceBitSet zone = deformed.regions.crown | collarFaces_;
    MarginShiftLog marginShiftLog( input, deformed, rings_ );
    const CrossingCleanupContext crossingCleanupContext{
        .referenceMesh = &input.zeroStageMesh,
        .referenceCrossings = &zeroStageSelfIntersectionPairs_,
        .crownEdgeLength = refillEdgeLength_,
        .collarEdgeLength = collarEdgeLength_,
        .missingToothPatches = &*missingToothPatches,
        .isRealTime = input.isRealTime,
        .cancelled = input.cancelled,
        .onPass = std::bind_front( &MarginShiftLog::logPass, &marginShiftLog, std::cref( deformed ) ) };
    if ( auto cleaned =
             cleanUpCrossings( deformed.mesh, deformed.regions, zone, params_.cleanup, crossingCleanupContext );
         !cleaned )
        return cleaned;
    auto wallRefilled =
        refillWallCrossings( deformed.mesh, deformed.regions, zone, params_.cleanup, crossingCleanupContext );
    if ( !wallRefilled )
        return MR::unexpected( std::move( wallRefilled.error() ) );
    if ( wallRefilled->any() )
        marginShiftLog.logStep( "the wall", deformed );
    marginShiftLog.logWhole( deformed );
    return {};
}

MR::Expected<MR::FaceBitSet> GingivaDeformerBase::remeshUnderTooth_(
    const DataModel::GingivaDeformerInput& input, DataModel::GingivaResult& deformed ) const
{
    MR::FaceBitSet missingToothPatches;
    for ( const auto patch : input.markup.underTooth )
        if ( !input.targetToothXfs.index()[patch.id()] )
            missingToothPatches |= *patch;
    // a hole left open is for looking at, not for a model to print: what the stage bakes or exports keeps the fill
    const bool leftOpen = params_.underToothFill == DataModel::UnderToothFill::Open && input.isRealTime;
    if ( params_.underToothFill == DataModel::UnderToothFill::Moved ||
         ( params_.underToothFill == DataModel::UnderToothFill::Open && !leftOpen ) )
        return missingToothPatches;
    const bool missingTeethOnly = params_.underToothFill == DataModel::UnderToothFill::FilledAnewWhereMissing;
    for ( const auto patch : input.markup.underTooth )
    {
        const bool toothMissing = !input.targetToothXfs.index()[patch.id()];
        if ( patch->none() || ( missingTeethOnly && !toothMissing ) )
            continue;
        MR::FaceBitSet newFaces;
        if ( leftOpen )
            (void)MR::delRegionKeepBd( deformed.mesh, *patch );
        else if ( refillPlans_.index()[patch.id()] )
            newFaces = refillPatch(
                deformed.mesh, *patch, refillPlans_[patch.id()], refillEdgeLength_,
                params_.cleanup.refillRelaxIterations );
        if ( !leftOpen && newFaces.none() )
        {
            Logs::warn(
                "Real gingiva: the fill under tooth {} moves along, it could not be made anew",
                toString( patch.id() ) );
            continue;
        }
        deformed.regions.crown -= *patch;
        deformed.regions.crown |= newFaces;
        if ( toothMissing )
            missingToothPatches |= newFaces;
    }
    // none of the cut, the fill and the split drops the cached trees of the mesh
    deformed.mesh.invalidateCaches();
    return missingToothPatches;
}

} // namespace RealGingiva
