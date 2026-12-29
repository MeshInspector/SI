#include "CutRootsByGingiva.h"

#include "GingivaData.h"
#include "GingivaGeneration.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/FakeGingiva.h"
#include "DataModel/RealGingiva.h"
#include "DataModel/ToothStagesUtils.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRLaplacian.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRRegionBoundary.h"

namespace CaseExport
{

namespace
{

struct RootCorrection
{
    MR::VertBitSet rootVerts; // movable part of the root
    MR::VertBitSet protrudingVerts; // root vertices sticking out of the gingiva on some stage
    MR::VertCoords targetPoints; // in the tooth local space, valid for protrudingVerts
    MR::VertScalars shiftSq; // the deepest correction found so far, valid for protrudingVerts

    void startPass()
    {
        protrudingVerts.clear();
        protrudingVerts.resize( targetPoints.size() );
    }
};

// the boundary ring of the protected zone is excluded as well, otherwise the marginline would move
MR::VertBitSet findMovableRootVerts(
    const MR::Mesh& toothMesh, const MR::FaceBitSet& crownFaces, const int crownProtectionExpansion )
{
    MR::FaceBitSet protectedFaces = crownFaces;
    if ( crownProtectionExpansion > 0 )
        MR::expand( toothMesh.topology, protectedFaces, crownProtectionExpansion );

    const MR::FaceBitSet rootFaces = toothMesh.topology.getValidFaces() - protectedFaces;
    if ( rootFaces.none() )
        return {};

    MR::VertBitSet rootVerts = MR::getIncidentVerts( toothMesh.topology, rootFaces );
    rootVerts -= MR::getIncidentVerts( toothMesh.topology, protectedFaces );
    return rootVerts;
}

std::optional<RootCorrection> makeCorrection(
    const MR::Mesh& toothMesh, const MR::FaceBitSet& crownFaces, const int crownProtectionExpansion )
{
    MR::VertBitSet rootVerts = findMovableRootVerts( toothMesh, crownFaces, crownProtectionExpansion );
    if ( rootVerts.none() )
        return {};

    RootCorrection correction;
    correction.rootVerts = std::move( rootVerts );
    correction.targetPoints.resize( toothMesh.points.size() );
    correction.shiftSq.resize( toothMesh.points.size(), 0.f );
    return correction;
}

// Where the gingiva folds onto itself, the sheet closest to a vertex can be the fold, and its normal points
// into the body the vertex actually sits in: the vertex is then taken for a protruding one and pushed out of
// the gingiva. Averaging the normal over a patch of the fold neighbourhood lets the surface around the fold
// outweigh it, and the folded zone is the only place where the local normal is given up.
class GingivaSurface
{
public:
    GingivaSurface( const MR::Mesh& gingivaMesh, const float foldedZoneRadius ) : mesh_( gingivaMesh )
    {
        if ( foldedZoneRadius <= 0.f )
            return;

        auto maybeFoldedFaces = MR::findSelfCollidingTrianglesBS( mesh_ );
        if ( !maybeFoldedFaces )
        {
            Logs::warn( "Cut roots by gingiva: failed to look for gingiva folds: {}", maybeFoldedFaces.error() );
            return;
        }

        foldedFaces_ = std::move( *maybeFoldedFaces );
        if ( foldedFaces_.none() )
            return;

        const size_t foldFaceCount = foldedFaces_.count();
        MR::dilateRegion( mesh_, foldedFaces_, foldedZoneRadius );
        normalPatchHops_ = std::clamp( int( std::ceil( foldedZoneRadius / mesh_.averageEdgeLength() ) ), 1, 32 );
        Logs::info(
            "Cut roots by gingiva: the gingiva folds on {} faces, the averaged normal covers {} of them", foldFaceCount,
            foldedFaces_.count() );
    }

    const MR::Mesh& mesh() const { return mesh_; }

    // Direction to sink a protruding vertex along, empty for a vertex already hidden under the gingiva.
    std::optional<MR::Vector3f> findSinkDir(
        const MR::Vector3f& gingivaSpacePoint, const MR::MeshProjectionResult& proj ) const
    {
        constexpr float minProtrusionToTakeDir = 1e-4f; // mm

        const MR::Vector3f pointToProj = proj.proj.point - gingivaSpacePoint;
        const MR::Vector3f outwardNormal = findOutwardNormal_( proj );
        if ( MR::dot( pointToProj, outwardNormal ) > 0.f )
            return {};

        const float protrusion = pointToProj.length();
        // in a folded zone the closest point can belong to the fold, and only the averaged normal is trusted
        if ( protrusion > minProtrusionToTakeDir && !foldedFaces_.test( proj.proj.face ) )
            return pointToProj / protrusion;

        // a vertex lying on the gingiva has no direction to it, so its normal is the only thing left
        return -outwardNormal;
    }
private:
    MR::Vector3f findOutwardNormal_( const MR::MeshProjectionResult& proj ) const
    {
        if ( !foldedFaces_.test( proj.proj.face ) )
            return mesh_.pseudonormal( proj.mtp( mesh_.topology ) );

        MR::FaceBitSet patchFaces( mesh_.topology.faceSize() );
        patchFaces.set( proj.proj.face );
        MR::expand( mesh_.topology, patchFaces, normalPatchHops_ );

        MR::Vector3f dblAreaSum;
        for ( const auto f : patchFaces )
            dblAreaSum += mesh_.dirDblArea( f );

        const MR::Vector3f averagedNormal = dblAreaSum.normalized();
        // a patch that averages to nothing says nothing, so the local normal is the best left
        return averagedNormal == MR::Vector3f{} ? mesh_.pseudonormal( proj.mtp( mesh_.topology ) ) : averagedNormal;
    }

    const MR::Mesh& mesh_;
    MR::FaceBitSet foldedFaces_;
    int normalPatchHops_ = 1;
};

void accumulateStageCorrection(
    const MR::Mesh& toothMesh, const MR::AffineXf3f& toothToGingivaXf, const GingivaSurface& gingiva,
    const float sinkDepth, RootCorrection& correction )
{
    const MR::AffineXf3f gingivaToToothXf = toothToGingivaXf.inverse();
    MR::BitSetParallelFor(
        correction.rootVerts,
        [&]( const MR::VertId v )
        {
            const MR::Vector3f toothLocalPoint = toothMesh.points[v];
            const MR::Vector3f gingivaSpacePoint = toothToGingivaXf( toothLocalPoint );
            const auto proj = gingiva.mesh().projectPoint( gingivaSpacePoint );
            if ( !proj )
                return;

            const auto maybeSinkDir = gingiva.findSinkDir( gingivaSpacePoint, proj );
            if ( !maybeSinkDir )
                return;

            const MR::Vector3f targetPoint = gingivaToToothXf( proj.proj.point + sinkDepth * *maybeSinkDir );
            const float shiftSq = ( targetPoint - toothLocalPoint ).lengthSq();
            if ( correction.protrudingVerts.test( v ) && shiftSq <= correction.shiftSq[v] )
                return;

            correction.shiftSq[v] = shiftSq;
            correction.targetPoints[v] = targetPoint;
            correction.protrudingVerts.set( v );
        } );
}

MR::VertCoords makeSnappedPoints( const MR::Mesh& toothMesh, const RootCorrection& correction )
{
    MR::VertCoords points = toothMesh.points;
    for ( const auto v : correction.protrudingVerts )
        points[v] = correction.targetPoints[v];
    return points;
}

MR::VertId findDeepestVert( const MR::VertBitSet& verts, const MR::VertScalars& shiftSq )
{
    MR::VertId deepestVert;
    float deepestShiftSq = -1.f;
    for ( const auto v : verts )
    {
        if ( shiftSq[v] <= deepestShiftSq )
            continue;
        deepestShiftSq = shiftSq[v];
        deepestVert = v;
    }
    return deepestVert;
}

// one anchor per island: pinning every vertex folds the surface where their projections coincide on a sharp gingiva
std::vector<MR::VertId> findAnchorVerts( const MR::Mesh& toothMesh, const RootCorrection& correction )
{
    const std::vector<MR::VertBitSet> islands =
        MR::MeshComponents::getAllComponentsVerts( toothMesh, &correction.protrudingVerts );

    std::vector<MR::VertId> anchorVerts;
    for ( const auto& islandVerts : islands )
    {
        if ( const auto deepestVert = findDeepestVert( islandVerts, correction.shiftSq ) )
            anchorVerts.push_back( deepestVert );
    }
    return anchorVerts;
}

// Cotan weights are negative on obtuse triangles, so a badly shaped root can make the solution blow up.
bool isBentRootSane( const MR::Mesh& toothMesh, const RootCorrection& correction, const MR::VertCoords& bentPoints )
{
    const float maxAllowedShiftSq = MR::sqr( toothMesh.computeBoundingBox().diagonal() );
    for ( const auto v : correction.rootVerts )
    {
        const MR::Vector3f shift = bentPoints[v] - toothMesh.points[v];
        if ( !shift.isFinite() || shift.lengthSq() > maxAllowedShiftSq )
            return false;
    }
    return true;
}

// the anchors stay inside the Laplacian region on purpose: it then bends the whole root, not only them
MR::VertCoords makeCorrectedPoints(
    const MR::Mesh& toothMesh, const RootCorrection& correction, const bool smoothRootShape )
{
    if ( !smoothRootShape )
        return makeSnappedPoints( toothMesh, correction );

    const std::vector<MR::VertId> anchorVerts = findAnchorVerts( toothMesh, correction );
    if ( anchorVerts.empty() )
        return makeSnappedPoints( toothMesh, correction );

    MR::VertCoords points = toothMesh.points;
    MR::Laplacian laplacian( toothMesh.topology, points );
    laplacian.init( correction.rootVerts, MR::EdgeWeights::Cotan, MR::VertexMass::NeiArea );
    for ( const auto v : anchorVerts )
        laplacian.fixVertex( v, correction.targetPoints[v] );
    laplacian.apply();

    if ( !isBentRootSane( toothMesh, correction, points ) )
    {
        Logs::warn( "Cut roots by gingiva: the root bending blew up, the protruding vertices are snapped instead" );
        return makeSnappedPoints( toothMesh, correction );
    }
    return points;
}

void applyCorrection(
    MR::Mesh& toothMesh, const RootCorrection& correction, const CutRootsByGingivaParams& params,
    const bool smoothRootShape )
{
    toothMesh.points = makeCorrectedPoints( toothMesh, correction, smoothRootShape );
    toothMesh.invalidateCaches();

    // the region argument keeps relaxSelfIntersections off everything outside it, the protected crown included
    FixSelfIntersections::relaxSelfIntersections(
        toothMesh, params.relaxSelfIntersectionsParams, &correction.rootVerts );
}

struct ToothWork
{
    MR::Mesh mesh; // working copy, its points are updated by every pass
    RootCorrection correction;
    bool changed = false;
};

// Accumulates the corrections of all the teeth over all their stages, reading the current working meshes.
using StageSweep = std::function<MR::Expected<void>()>;

// a budget of no passes at all would report every root hidden without a single correction applied
int getMaxPasses( const CutRootsByGingivaParams& params )
{
    return std::max( 1, params.maxPasses );
}

// bending can push a hidden neighbour out, so passes repeat; the last one snaps the vertices instead of bending
MR::Expected<size_t> runCutPasses(
    const std::vector<ToothWork*>& teeth, const CutRootsByGingivaParams& params, const StageSweep& sweepStages )
{
    const int maxPasses = getMaxPasses( params );
    for ( int pass = 0; pass <= maxPasses; ++pass )
    {
        for ( auto* tooth : teeth )
            tooth->correction.startPass();

        if ( auto res = sweepStages(); !res )
            return MR::unexpected( res.error() );

        size_t protrudingVertCount = 0;
        for ( const auto* tooth : teeth )
            protrudingVertCount += tooth->correction.protrudingVerts.count();

        if ( protrudingVertCount == 0 || pass == maxPasses )
            return protrudingVertCount;

        const bool smoothRootShape = params.smoothRootShape && pass + 1 < maxPasses;
        for ( auto* tooth : teeth )
        {
            if ( tooth->correction.protrudingVerts.none() )
                continue;
            applyCorrection( tooth->mesh, tooth->correction, params, smoothRootShape );
            tooth->changed = true;
        }
    }
    return size_t( 0 );
}

size_t countMovedVerts( const MR::VertCoords& before, const MR::VertCoords& after )
{
    size_t movedVertCount = 0;
    for ( MR::VertId v( 0 ); v < before.size(); ++v )
    {
        if ( before[v] != after[v] )
            ++movedVertCount;
    }
    return movedVertCount;
}

struct JawWork
{
    JawType jawType = JawType::Unknown;
    // of every tooth, a pontic included, anew: the margins a fake gingiva object keeps may be stale or absent
    DentalContainer<MR::Contour3f> fakeGingivaMargins;
    FakeGingivaGeneratorParams fakeGingivaParams;
    // a stage its fake gingiva cannot be built for is then skipped: nobody sees that gingiva, the real one follows
    bool showsRealGingiva = false;
    int lastStageIndex = 0;
    DentalContainer<std::shared_ptr<DataModel::Tooth>> teeth;
};

std::vector<JawWork> collectJawWork(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const FakeGingivaParamsByJaw& fakeGingivaParams )
{
    std::vector<JawWork> out;
    for ( const auto& [jawType, jawFakeGingivaParams] : fakeGingivaParams )
    {
        auto teeth = DataModel::getTeeth( jawPair, jawType );
        if ( teeth.empty() )
            continue;

        JawWork work;
        work.jawType = jawType;
        work.fakeGingivaMargins =
            SI::calculateMargins( DataModel::getTeeth( jawPair, jawType, DataModel::ExactToothType::Any ) );
        work.fakeGingivaParams = jawFakeGingivaParams;
        work.showsRealGingiva =
            std::dynamic_pointer_cast<DataModel::RealGingiva>( DataModel::getGingiva( jawPair, jawType ) ) != nullptr;
        work.lastStageIndex = DataModel::lastStageOf( jawType );
        work.teeth = std::move( teeth );
        out.push_back( std::move( work ) );
    }
    return out;
}

// the gingiva of a stage does not depend on the pass, and regenerating it costs far more than keeping it
class StageGingivaCache
{
public:
    StageGingivaCache(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const JawWork& jawWork, const float foldedZoneRadius )
      : jawPair_( jawPair ), jawWork_( jawWork ), foldedZoneRadius_( foldedZoneRadius ),
        stages_( jawWork.lastStageIndex + 1 ), skippedStages_( jawWork.lastStageIndex + 1, false )
    {}

    // Null for a stage skipped, see JawWork::showsRealGingiva.
    MR::Expected<const GingivaSurface*> get( const int stageIndex )
    {
        auto& stage = stages_[stageIndex];
        if ( stage || skippedStages_[stageIndex] )
            return stage ? &*stage : nullptr;

        auto maybeGingiva = buildFakeStageGingiva(
            jawPair_, jawWork_.jawType, stageIndex, jawWork_.fakeGingivaMargins, jawWork_.fakeGingivaParams,
            DataModel::ExactToothType::Any, false );
        if ( !maybeGingiva )
            return skipOrFail_( stageIndex, maybeGingiva.error() );

        auto& mesh = meshes_.emplace_back( std::move( maybeGingiva->mesh ) );
        mesh.getAABBTree(); // build it once here, not under the lock in every per-vertex loop
        stage.emplace( mesh, foldedZoneRadius_ );
        return &*stage;
    }
private:
    MR::Expected<const GingivaSurface*> skipOrFail_( const int stageIndex, const std::string& buildError )
    {
        const std::string error = fmt::format(
            "Failed to generate gingiva for stage {}, {} jaw: {}", stageIndex, toString( jawWork_.jawType ),
            buildError );
        if ( !jawWork_.showsRealGingiva )
            return MR::unexpected( error );

        Logs::warn( "Cut roots by gingiva: {}; the real gingiva shown follows the roots there by itself", error );
        skippedStages_[stageIndex] = true;
        return nullptr;
    }

    const std::shared_ptr<DataModel::JawPair>& jawPair_;
    const JawWork& jawWork_;
    float foldedZoneRadius_ = 0.f;
    // GingivaSurface keeps a reference to its mesh, so the meshes outlive it in a deque, not in a vector
    std::deque<MR::Mesh> meshes_;
    std::vector<std::optional<GingivaSurface>> stages_;
    std::vector<bool> skippedStages_;
};

void sAccumulateJawStageCorrection(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawWork& jawWork, const int stageIndex,
    const GingivaSurface& gingiva, const float sinkDepth, DentalContainer<ToothWork>& teethWork )
{
    // an extracted tooth shapes its root by the stages it is still present on
    const DentalBitset presentedIds = DataModel::getTeethIdsPresented( jawPair, stageIndex, jawWork.jawType );
    for ( auto toothWork : teethWork )
    {
        if ( !presentedIds[toothWork.id()] )
            continue;

        accumulateStageCorrection(
            toothWork.value().mesh, DataModel::calcToothStageTransform( jawWork.teeth[toothWork.id()], stageIndex ),
            gingiva, sinkDepth, toothWork.value().correction );
    }
}

DentalContainer<ToothWork> initTeethWork(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const int crownProtectionExpansion )
{
    DentalContainer<ToothWork> out;
    for ( const auto tooth : teeth )
    {
        const auto toothMesh = tooth.value()->meshPtr();
        if ( !toothMesh )
            continue;

        if ( tooth.value()->isMeshFullProtectedForEditing() )
        {
            Logs::info(
                "Cut roots by gingiva: tooth {} is protected for editing, its root is left as it is",
                toString( tooth.id() ) );
            continue;
        }

        const auto& crownFaces = tooth.value()->getCrownFaces();
        if ( !crownFaces || crownFaces->none() )
        {
            Logs::warn(
                "Cut roots by gingiva: tooth {} has no crown region, its root is left as it is",
                toString( tooth.id() ) );
            continue;
        }

        auto correction = makeCorrection( *toothMesh, *crownFaces, crownProtectionExpansion );
        if ( !correction )
        {
            Logs::info(
                "Cut roots by gingiva: tooth {} has no movable root part, its root is left as it is",
                toString( tooth.id() ) );
            continue;
        }

        ToothWork work;
        work.mesh = *toothMesh;
        work.correction = std::move( *correction );
        out[tooth.id()] = std::move( work );
    }
    return out;
}

} // namespace

bool hasGingivaToCutRootsUnder( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    return DataModel::getFakeGingiva( jawPair, jawType ) || DataModel::getRealGingiva( jawPair, jawType );
}

FakeGingivaParamsByJaw collectFakeGingivaParamsToCutRootsBy( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    FakeGingivaParamsByJaw fakeGingivaParams;
    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        if ( hasGingivaToCutRootsUnder( jawPair, jawType ) )
            fakeGingivaParams[jawType] =
                fakeGingivaParamsFromConfig( SI::getFakeGingivaParamsOfJaw( jawPair, jawType ) );
    }
    return fakeGingivaParams;
}

std::optional<MR::VertCoords> cutToothRootByGingiva(
    const MR::Mesh& toothMesh, const MR::FaceBitSet& crownFaces, const std::vector<ToothStageGingiva>& stages,
    const CutRootsByGingivaParams& params )
{
    auto correction = makeCorrection( toothMesh, crownFaces, params.crownProtectionExpansion );
    if ( !correction )
        return {};

    ToothWork work;
    work.mesh = toothMesh;
    work.correction = std::move( *correction );

    std::vector<GingivaSurface> gingivaSurfaces;
    for ( const auto& stage : stages )
    {
        if ( !stage.gingivaMesh )
            continue;
        stage.gingivaMesh->getAABBTree();
        gingivaSurfaces.emplace_back( *stage.gingivaMesh, params.foldedZoneRadius );
    }

    const std::vector<ToothWork*> teeth{ &work };
    const auto sweepStages = [&stages, &gingivaSurfaces, &work, &params]() -> MR::Expected<void>
    {
        size_t surfaceIndex = 0;
        for ( const auto& stage : stages )
        {
            if ( !stage.gingivaMesh )
                continue;
            accumulateStageCorrection(
                work.mesh, stage.toothToGingivaXf, gingivaSurfaces[surfaceIndex++], params.sinkDepth, work.correction );
        }
        return {};
    };

    const auto maybeProtrudingVertCount = runCutPasses( teeth, params, sweepStages );
    if ( maybeProtrudingVertCount && *maybeProtrudingVertCount > 0 )
    {
        Logs::warn(
            "Cut roots by gingiva: {} vertices still protrude the gingiva after {} passes", *maybeProtrudingVertCount,
            getMaxPasses( params ) );
    }

    if ( !work.changed )
        return {};

    return std::move( work.mesh.points );
}

MR::Expected<CutRootsByGingivaResult> computeTeethRootsCutByGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const CutRootsByGingivaParams& params,
    const FakeGingivaParamsByJaw& fakeGingivaParams, MR::ProgressCallback progressCallback )
{
    if ( !jawPair )
        return MR::unexpected( std::string( "No jaw pair to cut teeth roots for" ) );

    const std::vector<JawWork> jaws = collectJawWork( jawPair, fakeGingivaParams );

    int totalSteps = 0;
    for ( const auto& jawWork : jaws )
        totalSteps += ( jawWork.lastStageIndex + 1 ) * ( getMaxPasses( params ) + 1 );
    if ( totalSteps == 0 )
        return CutRootsByGingivaResult{};

    CutRootsByGingivaResult result;
    int doneSteps = 0;
    for ( const auto& jawWork : jaws )
    {
        DentalContainer<ToothWork> teethWork = initTeethWork( jawWork.teeth, params.crownProtectionExpansion );

        std::vector<ToothWork*> teeth;
        for ( auto toothWork : teethWork )
            teeth.push_back( &toothWork.value() );

        if ( teeth.empty() )
        {
            Logs::info( "Cut roots by gingiva: no tooth of the {} jaw can be reshaped", toString( jawWork.jawType ) );
            continue;
        }

        StageGingivaCache gingivaCache( jawPair, jawWork, params.foldedZoneRadius );
        const auto sweepStages = [&]() -> MR::Expected<void>
        {
            for ( int stageIndex = 0; stageIndex <= jawWork.lastStageIndex; ++stageIndex )
            {
                const auto maybeGingiva = gingivaCache.get( stageIndex );
                if ( !maybeGingiva )
                    return MR::unexpected( maybeGingiva.error() );

                if ( const GingivaSurface* gingiva = *maybeGingiva )
                    sAccumulateJawStageCorrection(
                        jawPair, jawWork, stageIndex, *gingiva, params.sinkDepth, teethWork );

                if ( !MR::reportProgress( progressCallback, float( ++doneSteps ) / totalSteps ) )
                    return MR::unexpectedOperationCanceled();
            }
            return {};
        };

        const auto maybeProtrudingVertCount = runCutPasses( teeth, params, sweepStages );
        if ( !maybeProtrudingVertCount )
            return MR::unexpected( maybeProtrudingVertCount.error() );

        if ( *maybeProtrudingVertCount > 0 )
        {
            Logs::warn(
                "Cut roots by gingiva: {} vertices of the {} jaw still protrude the gingiva after {} passes",
                *maybeProtrudingVertCount, toString( jawWork.jawType ), getMaxPasses( params ) );
        }

        for ( auto toothWork : teethWork )
        {
            if ( !toothWork.value().changed )
                continue;

            const auto& originalPoints = jawWork.teeth[toothWork.id()]->meshPtr()->points;
            Logs::info(
                "Cut roots by gingiva: tooth {} is reshaped, {} vertices moved", toString( toothWork.id() ),
                countMovedVerts( originalPoints, toothWork.value().mesh.points ) );
            result[toothWork.id()] = std::move( toothWork.value().mesh.points );
        }
    }

    // an early convergence and a jaw with nothing to reshape both leave the counted steps unspent
    MR::reportProgress( progressCallback, 1.f );
    return result;
}

} // namespace CaseExport
