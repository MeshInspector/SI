#include "ObjectsNonSolidTransformation.h"

#include "MeshGeometryUtils.h"

#include "Utils/JsonReflections.h"
#include "Utils/Logs.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRDirMax.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRLaplacian.h"
#include "MRMesh/MRLine3.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRMeshIntersect.h"
#include "MRMesh/MRMeshMeshDistance.h"
#include "MRMesh/MRMeshNormals.h"
#include "MRMesh/MRMeshRelax.h"
#include "MRMesh/MRObjectMesh.h"
#include "MRMesh/MRPointCloudRelax.h"
#include "MRMesh/MRPositionVertsSmoothly.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRingIterator.h"

namespace Geometry
{
// project point to mesh and then analyze triangle and get closest Vert to the projection point
// in case of no valid project return std::nullopt
std::optional<MR::VertId> getBestVertexCorrespondingToPoint(
    const MR::Mesh& targetMesh, const MR::Vector3f& point,
    const MR::FaceBitSet* projectedRegion /*= (MR::FaceBitSet*)nullptr*/ )
{
    std::optional<MR::VertId> bestVert;
    const auto pointOnLibrary = targetMesh.projectPoint( point, std::numeric_limits<float>::max(), projectedRegion );
    if ( pointOnLibrary )
    {
        float minDistanseSq = std::numeric_limits<float>::max();
        for ( MR::EdgeId e : MR::leftRing( targetMesh.topology, pointOnLibrary.proj.face ) )
        {
            const auto& v = targetMesh.topology.org( e );
            const auto distanceSq = ( targetMesh.points[v] - pointOnLibrary.proj.point ).lengthSq();
            if ( distanceSq < minDistanseSq )
            {
                minDistanseSq = distanceSq;
                bestVert = v;
            }
        }
    }
    return bestVert;
}

// get boundary vertices  bitset, i.e. VertBitSet of vets which locate on a object boundary.
MR::VertBitSet getVertexOnBoundary( const MR::MeshTopology& topology, const MR::FaceBitSet& regionForShrink )
{
    const auto boundaryRegions = MR::findLeftBoundary( topology, regionForShrink );
    MR::VertBitSet vertsOnBoundary( topology.lastValidVert() + 1 );
    for ( const auto& br : boundaryRegions )
    {
        for ( auto edgeId : br )
        {
            // give edge origin point
            vertsOnBoundary.set( topology.org( edgeId ), true );
        }
    }
    return vertsOnBoundary;
}

} // namespace Geometry
namespace
{

MR::FaceBitSet calculateProjectedRegion( const MR::Mesh& mesh, MR::FaceBitSet* projectedRegion, MR::VertId v )
{
    MR::VertBitSet vbs( mesh.topology.lastValidVert() + 1 );
    vbs.set( v, true );
    MR::expand( mesh.topology, vbs, 1 );
    MR::FaceBitSet regionForProjection;

    return ( projectedRegion ) ? ( *projectedRegion & MR::getIncidentFaces( mesh.topology, vbs ) )
                               : MR::getIncidentFaces( mesh.topology, vbs );
}

// The mesh of the object in the basis: its own when the transformation is trivial, else a copy made in transformed,
// which the caller keeps for as long as it reads the result.
const MR::Mesh& sMeshInBasis(
    const MR::ObjectMesh& obj, const Geometry::BasisType basisType, std::optional<MR::Mesh>& transformed )
{
    const MR::AffineXf3f xf = basisType == Geometry::BasisType::World ? obj.worldXf()
        : basisType == Geometry::BasisType::Parent                    ? obj.xf()
                                                                      : MR::AffineXf3f{};
    if ( Geometry::isTrivialTransformation( xf ) )
        return *obj.meshPtr();
    transformed.emplace( *obj.meshPtr() );
    transformed->transform( xf ); // invalidateCaches() inside
    return *transformed;
}

} // namespace

namespace Geometry
{

// Checks if a transformation (xf , AffineXf3f ) is trivial
bool isTrivialTransformation( const MR::AffineXf3f& xf )
{
    MR::AffineXf3f zeroxf;
    return xf == zeroxf;
}

const std::shared_ptr<MR::Mesh>& getMeshInBasisTransform( MR::ObjectMesh* obj, BasisType basisType )
{
    switch ( basisType )
    {
    case Geometry::BasisType::World:
        return getWorldBasisMeshTransform( obj );
        break;
    case Geometry::BasisType::Parent:
        return getParentBasisMeshTransform( obj );
        break;
    case Geometry::BasisType::Local:
        return obj->varMesh();
        break;
    default:
        return obj->varMesh();
        break;
    }
}

// in case of mesh now in a world coordinates (means have trivial worldXf) return original shared_ptr,
// else transform object entire mesh to world basis and return it
const std::shared_ptr<MR::Mesh>& getWorldBasisMeshTransform( MR::ObjectMesh* reference )
{
    if ( !isTrivialTransformation( reference->worldXf() ) )
    {
        reference->varMesh()->transform( reference->worldXf() ); // invalidateCaches() inside
        MR::AffineXf3f zero;
        reference->setWorldXf( zero );
        reference->setDirtyFlags( MR::DIRTY_MESH );
    }
    return reference->varMesh();
}

// in case of mesh now in a local coordinates (means have trivial xf) return original shared_ptr,
// else transform object entire mesh to world basis and return it
const std::shared_ptr<MR::Mesh>& getParentBasisMeshTransform( MR::ObjectMesh* reference )
{
    if ( !isTrivialTransformation( reference->xf() ) )
    {
        reference->varMesh()->transform( reference->xf() ); // invalidateCaches() inside
        MR::AffineXf3f zero;
        reference->setXf( zero );
        reference->setDirtyFlags( MR::DIRTY_MESH );
    }
    return reference->varMesh();
}

// Attraction targetMesh to referenceMesh
// project 'vertsOnReferenceForAttraction' of referenceMesh  from  onto   projectedRegionOnTarget region  of  targetMesh
// for find best vert in target Mesh. Then project back to projectedRegionOnReference region of referenceMesh  for
// laplacian each "sampling" vert will be used. affectedVert is a verts on targetMesh which laplacian will move.
void ApplyLaplacianAttraction(
    const MR::Mesh& referenceMesh, MR::Mesh& targetMesh, const MR::VertBitSet& vertsOnReferenceForAttraction,
    const MR::VertBitSet& affectedVert, int samplingRate,
    MR::FaceBitSet* projectedRegionOnReference /*= ( MR::FaceBitSet* ) nullptr*/,
    MR::FaceBitSet* projectedRegionOnTarget /*= ( MR::FaceBitSet* ) nullptr*/ )
{
    auto laplacian = std::make_unique<MR::Laplacian>( targetMesh );
    laplacian->init( affectedVert, MR::EdgeWeights::Unit );

    assert( samplingRate > 0 );
    struct VertToFix
    {
        size_t count = 0;
        MR::Vector3f coord;
    };
    std::unordered_map<MR::VertId, VertToFix> verstForFix;

    MR::VertBitSet blockedFaces( targetMesh.topology.lastValidVert() + 1 );

    auto currentVert = 0;
    // laplacian_->fixVertex changes mesh immediately. So not possible to do fixVertex and project it in one loop
    for ( auto v : vertsOnReferenceForAttraction )
    {
        if ( currentVert % samplingRate == 0 )
        {
            auto vertOnCrown = referenceMesh.points[v];
            const auto vid = getBestVertexCorrespondingToPoint( targetMesh, vertOnCrown, projectedRegionOnTarget );

            if ( !vid )
                continue;

            auto regionForProjection = calculateProjectedRegion( referenceMesh, projectedRegionOnReference, v );
            auto pointOnCrown = referenceMesh.projectPoint(
                targetMesh.points[*vid], std::numeric_limits<float>::max(), &regionForProjection );

            if ( pointOnCrown )
            {
                if ( blockedFaces.test( *vid ) == false )
                {
                    verstForFix[*vid].coord = verstForFix[*vid].coord + pointOnCrown.proj.point;
                    verstForFix[*vid].count = verstForFix[*vid].count + 1;
                    blockedFaces.set( *vid, true );
                }
            }
        }
        ++currentVert;
    }

    Logs::trace( "ApplyLaplacianAttraction vtfix.size={}", verstForFix.size() );

    for ( const auto& fix : verstForFix )
        laplacian->fixVertex( fix.first, fix.second.coord / static_cast<float>( fix.second.count ) );

    if ( verstForFix.size() > 0 )
        laplacian->apply();

    Logs::trace( "ApplyLaplacianAttraction done" );
}

// if fullCrown apply laplacian for full crown, over vice only for boundary.
// Core implementation that accepts a pre-computed face region on the reference mesh.
void laplacianAttraction(
    const MR::ObjectMesh* reference, MR::ObjectMesh* target, const MR::VertBitSet& affectedVert,
    const MR::FaceBitSet& referenceFaceRegion, int sampling, BasisType basisType, laplacianAttractionType type )
{
    Logs::trace(
        "laplacianAttraction reference.name# {}. target.name# {} type {}", reference->name(), target->name(),
        magic_enum::enum_name( type ) );

    std::optional<MR::Mesh> transformedReference;
    const MR::Mesh& referenceMesh = sMeshInBasis( *reference, basisType, transformedReference );
    const auto& targetMesh = getMeshInBasisTransform( target, basisType );

    MR::VertBitSet boundedVerts;

    switch ( type )
    {
    case Geometry::laplacianAttractionType::FullMesh:
        {
            boundedVerts = getIncidentVerts( referenceMesh.topology, referenceFaceRegion );
            MR::FaceBitSet faceRegion = referenceFaceRegion;
            ApplyLaplacianAttraction( referenceMesh, *targetMesh, boundedVerts, affectedVert, sampling, &faceRegion );
            break;
        }
    case Geometry::laplacianAttractionType::Boundary:
        boundedVerts = getVertexOnBoundary( referenceMesh.topology, referenceFaceRegion );
        ApplyLaplacianAttraction( referenceMesh, *targetMesh, boundedVerts, affectedVert, sampling, nullptr );
        break;

    default:
        break;
    }
}

// Backward-compatible overload: computes shrinkFromBoundary internally and delegates.
void laplacianAttraction(
    const MR::ObjectMesh* reference, MR::ObjectMesh* target, const MR::VertBitSet& affectedVert,
    int shrinkFromBoundaryHops, int sampling, BasisType basisType, laplacianAttractionType type )
{
    // the topology is the same in any basis, so the mesh is read as it is
    const MR::MeshTopology& referenceTopology = reference->meshPtr()->topology;
    const MR::FaceBitSet fbs = GeometryUtils::shrinkFromBoundary( referenceTopology, shrinkFromBoundaryHops );
    laplacianAttraction( reference, target, affectedVert, fbs, sampling, basisType, type );
}

void laplacianAttractionBoundary(
    const MR::ObjectMesh* reference, MR::ObjectMesh* target, const MR::VertBitSet& affectedVert,
    const MR::FaceBitSet& referenceFaceRegion, int sampling, BasisType basisType )
{
    laplacianAttraction(
        reference, target, affectedVert, referenceFaceRegion, sampling, basisType, laplacianAttractionType::Boundary );
}

void laplacianAttractionBoundary(
    const MR::ObjectMesh* reference, MR::ObjectMesh* target, const MR::VertBitSet& affectedVert, int shrinkFromBoundary,
    int sampling, BasisType basisType )
{
    laplacianAttraction(
        reference, target, affectedVert, shrinkFromBoundary, sampling, basisType, laplacianAttractionType::Boundary );
}

void laplacianAttractionFullMesh(
    const MR::ObjectMesh* reference, MR::ObjectMesh* target, const MR::VertBitSet& affectedVert,
    const MR::FaceBitSet& referenceFaceRegion, int sampling, BasisType basisType )
{
    laplacianAttraction(
        reference, target, affectedVert, referenceFaceRegion, sampling, basisType, laplacianAttractionType::FullMesh );
}

void laplacianAttractionFullMesh(
    const MR::ObjectMesh* reference, MR::ObjectMesh* target, const MR::VertBitSet& affectedVert, int shrinkFromBoundary,
    int sampling, BasisType basisType )
{
    laplacianAttraction(
        reference, target, affectedVert, shrinkFromBoundary, sampling, basisType, laplacianAttractionType::FullMesh );
}

void laplacianAttractionTopPoint(
    MR::ObjectMesh* reference, MR::ObjectMesh* target, const MR::Vector3f& worldDirestion, BasisType basisType )
{
    std::optional<MR::Mesh> transformedReference;
    const MR::Mesh& referenceMesh = sMeshInBasis( *reference, basisType, transformedReference );
    const auto& targetMesh = getMeshInBasisTransform( target, basisType );

    auto referenceDM = MR::findDirMax( worldDirestion, referenceMesh );
    auto targetDM = MR::findDirMax( worldDirestion, *targetMesh );

    auto targetAntiPoint = MR::findDirMax( -worldDirestion, *targetMesh );
    MR::VertBitSet antiPointVBS( targetMesh->topology.lastValidVert() + 1 );
    antiPointVBS.set( targetAntiPoint, true );
    auto laplacian_ = std::make_unique<MR::Laplacian>( *targetMesh );
    laplacian_->init( targetMesh->topology.getValidVerts() - antiPointVBS, MR::EdgeWeights::Unit );
    laplacian_->fixVertex(
        targetDM,
        targetMesh->points[targetDM] +
            MR::dot( ( referenceMesh.points[referenceDM] - targetMesh->points[targetDM] ), worldDirestion ) *
                worldDirestion.normalized() );
    laplacian_->apply();
}

BoundedPoints getMeshBoundedPointProjectPoint(
    const MR::Mesh& meshFrom, const MR::Mesh& meshTo, const float maxDistance )
{
    BoundedPoints boundedPoints;
    boundedPoints.resize( meshFrom.points.size() );

    meshAABBTreeForceRecalculate( meshTo );

    MR::BitSetParallelFor(
        meshFrom.topology.getValidVerts(),
        [&]( const MR::VertId v )
        {
            MR::PointOnFace pof;
            if ( meshTo.projectPoint( meshFrom.points[v], pof, maxDistance * maxDistance ) )
                boundedPoints[v].emplace( pof );
        } );
    return boundedPoints;
}

BoundedPoints getMeshBoundedPointIntersectRay(
    const MR::Mesh& meshFrom, const MR::Mesh& meshTo, const float maxDistance )
{
    BoundedPoints boundedPoints;
    boundedPoints.resize( meshFrom.points.size() );

    const MR::VertNormals normalsFrom = MR::computePerVertNormals( meshFrom );
    const MR::FaceNormals normalsTo = MR::computePerFaceNormals( meshTo );

    auto checkFrontAndBackNormal = [&]( bool isFront, const MR::Vector3f& normal1, const MR::Vector3f& normal2 ) -> bool
    {
        if ( isFront )
            return MR::dot( normal1, normal2 ) > 0; // must be +- collinear
        else
            return MR::dot( normal1, normal2 ) < 0; // must be +- non-collinear
    };

    meshAABBTreeForceRecalculate( meshTo );

    MR::BitSetParallelFor(
        meshFrom.topology.getValidVerts(),
        [&]( const MR::VertId v )
        {
            constexpr float rayStartPoint = 0.0f;
            const MR::Vector3f& currentPoint = meshFrom.points[v];

            const MR::Line3f frontRay{ currentPoint, normalsFrom[v] };
            const auto frontRayRes = MR::rayMeshIntersect( meshTo, frontRay, rayStartPoint, maxDistance );
            bool isFrontRayResGood = frontRayRes.operator bool();

            const MR::Line3f backRay{ currentPoint, -normalsFrom[v] };
            const auto backRayRes = MR::rayMeshIntersect( meshTo, backRay, rayStartPoint, maxDistance );
            bool isBackRayResGood = backRayRes.operator bool();

            if ( isFrontRayResGood )
                isFrontRayResGood = checkFrontAndBackNormal( true, normalsFrom[v], normalsTo[frontRayRes.proj.face] );

            if ( isBackRayResGood )
                isBackRayResGood = checkFrontAndBackNormal( false, -normalsFrom[v], normalsTo[backRayRes.proj.face] );

            if ( isFrontRayResGood && isBackRayResGood )
            {
                const auto res =
                    ( frontRayRes.distanceAlongLine > backRayRes.distanceAlongLine ) ? backRayRes : frontRayRes;
                boundedPoints[v].emplace( res.proj );
            }
            else
            {
                if ( isFrontRayResGood )
                    boundedPoints[v].emplace( frontRayRes.proj );
                if ( isBackRayResGood )
                    boundedPoints[v].emplace( backRayRes.proj );
            }
        } );
    return boundedPoints;
}

BoundedPointsResults getMeshBoundedPointsVertBitSet(
    const MR::Mesh& meshTo, const MR::Mesh& meshFrom, const float maxDistance, const bool useIntersectRay,
    std::vector<std::pair<MR::Vector3f, MR::Vector3f>>* points /* = nullptr*/ )
{
    const auto boundedPoints = ( useIntersectRay ) ? getMeshBoundedPointIntersectRay( meshFrom, meshTo, maxDistance )
                                                   : getMeshBoundedPointProjectPoint( meshFrom, meshTo, maxDistance );

    BoundedPointsResults boundedPointsResults;
    size_t count = 0;
    if ( points != nullptr )
        points->clear();

    MR::VertBitSet& boundedVertBitSet = boundedPointsResults.boundedVerts;
    boundedVertBitSet.resize( boundedPoints.size() + 1 );
    for ( auto i = 0; i < boundedPoints.size(); ++i )
    {
        const auto& bp = boundedPoints[i];
        if ( bp.has_value() )
        {
            boundedVertBitSet.set( static_cast<MR::VertId>( i ), true );
            const auto pointFrom = ( meshFrom.points.data()[i] );
            const auto pointTo = ( bp.value().point );

            if ( points != nullptr )
                points->emplace_back( std::make_pair( pointFrom, pointTo ) );

            boundedPointsResults.averageDistance =
                boundedPointsResults.averageDistance + ( pointFrom - pointTo ).length();
            ++count;
        }
    }
    if ( count > 0 )
        boundedPointsResults.averageDistance = boundedPointsResults.averageDistance / static_cast<float>( count );
    return boundedPointsResults;
};

// Core implementation that accepts a pre-computed face region on the reference mesh.
bool projectPointObjectTransformationWithIntersectRayControll(
    const MR::ObjectMesh* reference, MR::ObjectMesh* target, const ProjectPointObjectTransformationParams& par,
    BasisType basisType, const MR::FaceBitSet& referenceFaceRegion )
{
    // create a new mesh
    std::optional<MR::Mesh> transformedReference;
    const MR::Mesh& origReferenceMesh = sMeshInBasis( *reference, basisType, transformedReference );
    MR::Mesh shrinkedReferenceMesh;
    shrinkedReferenceMesh.addMeshPart( MR::MeshPart( origReferenceMesh, &referenceFaceRegion ) );
    const auto masterXF = basisType == BasisType::World ? reference->worldXf()
        : basisType == BasisType::Parent                ? reference->xf()
                                                        : MR::AffineXf3f{};
    shrinkedReferenceMesh.transform( masterXF );

    const auto& targetMesh = getMeshInBasisTransform( target, basisType );

    const auto boundedPointsIR = getMeshBoundedPointIntersectRay( *targetMesh, shrinkedReferenceMesh, par.maxDistance );
    BoundedPoints boundedPoints = ( par.useIntersectRayForProjecton )
        ? boundedPointsIR
        : getMeshBoundedPointProjectPoint( *targetMesh, shrinkedReferenceMesh, par.maxDistance );

    // Run throw all projected points and replace it to scan

    // Use only points with positive intersect ray.
    // relax points which was not projected many times
    MR::VertBitSet vbsOfUnprojectedPoints;
    vbsOfUnprojectedPoints.resize( targetMesh->topology.lastValidVert() + 1, false );

    for ( auto i = 0; i < boundedPoints.size(); ++i )
    {
        const auto& bp = boundedPoints[i];
        if ( boundedPointsIR[i].has_value() )
        {
            MR::VertId v( i );
            if ( bp.has_value() )
            {
                // project point
                targetMesh->points[v] = bp.value().point;
            }
            else
                vbsOfUnprojectedPoints.set( v, true );
        }
    }

    // relax unprojected points
    MR::relax(
        *targetMesh,
        MLHELPERS_ADJUST(
            MR::MeshRelaxParams{}, _.iterations = par.unprojectedPointsRelaxHops, _.region = &vbsOfUnprojectedPoints ) );

    return true;
}

// Backward-compatible overload: computes shrinkFromBoundary internally and delegates.
bool projectPointObjectTransformationWithIntersectRayControll(
    const MR::ObjectMesh* reference, MR::ObjectMesh* target, const ProjectPointObjectTransformationParams& par,
    BasisType basisType )
{
    // the topology is the same in any basis, so the mesh is read as it is
    const MR::MeshTopology& referenceTopology = reference->meshPtr()->topology;
    const MR::FaceBitSet fbs = GeometryUtils::shrinkFromBoundary( referenceTopology, par.shrinkFromBoundaryHops );
    return projectPointObjectTransformationWithIntersectRayControll( reference, target, par, basisType, fbs );
}

namespace
{
// Get intersection area and deepest point. in case of no intersection it return a minimal distance and closest point
// TODO: Current implementation are simple, but not very optimized
MeshIntersectionResult getIntersections(
    const MR::Mesh& mesh_from, const MR::Mesh& mesh_to, const MR::VertBitSet* vbs_from = nullptr,
    const float max_distance = std::numeric_limits<float>::max() )
{
    MeshIntersectionResult res;
    std::vector<std::optional<float>> distance = perVertSignedDistances( mesh_from, mesh_to, max_distance );
    res.crossingRegion.resize( distance.size(), false );
    res.deepestPoint = static_cast<MR::VertId>( distance.size() + 1 );
    res.minDist = std::numeric_limits<float>::max();

    for ( auto i = 0; i < distance.size(); ++i )
    {
        auto v = static_cast<MR::VertId>( i );
        if ( distance[i].has_value() )
        {
            // Check that vertices on both teeth are valid (to move)
            if ( ( vbs_from == nullptr ) || ( vbs_from->test( v ) ) )
            {
                if ( distance[i].value() < res.minDist )
                {
                    res.deepestPoint = v;
                    res.minDist = distance[i].value();
                }
                if ( ( distance[i].value() < 0.0f ) )
                {
                    res.crossingRegion.set( v, true );
                }
            }
        }
    }
    return res;
}
} // namespace

// return a vector of signed distances for each `meshFrom` vert.
std::vector<std::optional<float>> perVertSignedDistances(
    const MR::Mesh& meshFrom, const MR::Mesh& meshTo, const float maxDistance /*= std::numeric_limits<float>::max()*/,
    const MR::VertBitSet* regionFromVertBitSet /* = nullptr */ )
{
    std::vector<std::optional<float>> resultedSignedDistanses;
    const auto numParts = meshFrom.points.size();
    resultedSignedDistanses.resize( meshFrom.points.size(), std::optional<float>{} );
    tbb::parallel_for(
        tbb::blocked_range<size_t>( 0, numParts, 1 ),
        [&]( const tbb::blocked_range<size_t>& range )
        {
            for ( size_t i = range.begin(); i != range.end(); ++i )
            {
                const auto v = MR::VertId( i );
                if ( ( regionFromVertBitSet == nullptr ) || ( regionFromVertBitSet->test( v ) ) )
                    resultedSignedDistanses[i] = meshTo.signedDistance( meshFrom.points[v], maxDistance );
            }
        } );
    return resultedSignedDistanses;
}

// return a minimal distance between mesh
float findTwoObjectsIntersections(
    const MR::ObjectMesh* object1, const MR::ObjectMesh* object2, MeshIntersectionResult& intersection1with2,
    MeshIntersectionResult& intersection2with1, const MR::VertBitSet& regionObj1, const MR::VertBitSet& regionObj2 )
{
    const auto& mesh1 = *( object1->meshPtr() );
    const auto& mesh2 = *( object2->meshPtr() );

    const auto fbs1 = getIncidentFaces( mesh1.topology, regionObj1 );
    const auto fbs2 = getIncidentFaces( mesh2.topology, regionObj2 );

    const MR::MeshPart meshPart1( mesh1, &fbs1 );
    const MR::MeshPart meshPart2( mesh2, &fbs2 );

    const auto res = MR::findSignedDistance( meshPart1, meshPart2 );

    if ( res.signedDist < 0.0f )
    {
        tbb::parallel_for(
            tbb::blocked_range<size_t>( 0, 2, 1 ),
            [&]( const tbb::blocked_range<size_t>& range )
            {
                for ( size_t i = range.begin(); i != range.end(); ++i )
                {
                    if ( i == 0 )
                    {
                        intersection1with2 = getIntersections( mesh1, mesh2, &regionObj1 );
                    }
                    if ( i == 1 )
                    {
                        intersection2with1 = getIntersections( mesh2, mesh1, &regionObj2 );
                    }
                }
            } );
    }
    else
    {
        intersection1with2.crossingRegion.resize( mesh1.topology.lastValidVert() + 1, false );
        intersection2with1.crossingRegion.resize( mesh2.topology.lastValidVert() + 1, false );
    }

    auto deepestPoint1with2 = getBestVertexCorrespondingToPoint( mesh1, res.a.proj.point );
    auto deepestPoint2with1 = getBestVertexCorrespondingToPoint( mesh2, res.b.proj.point );

    if ( ( !deepestPoint1with2 ) || ( !deepestPoint2with1 ) )
        return std::numeric_limits<float>::max();

    intersection1with2.deepestPoint = *deepestPoint1with2;
    intersection2with1.deepestPoint = *deepestPoint2with1;

    intersection1with2.minDist = res.signedDist;
    intersection2with1.minDist = res.signedDist;

    return res.signedDist;
}

// Returns affine transform that scales geometry only along the given axis.
// center is a fixed point of the transform.
// axisDir does not need to be normalized.
// scale > 1 stretches along the axis.
// 0 < scale < 1 compresses along the axis.
// scale < 0 mirrors along the axis and scales.
MR::AffineXf3f rescaleMeshOneDimension(
    const MR::Mesh& mesh, const MR::Vector3f& center, const MR::Vector3f& axisDir, float scale )
{
    (void)mesh;

    if ( axisDir.lengthSq() <= 0.0f )
        return MR::AffineXf3f();

    const MR::Vector3f axis = axisDir.normalized();

    const MR::Matrix3f rotToX = MR::Matrix3f::rotation( axis, MR::Vector3f::plusX() );
    const MR::Matrix3f scaleX = MR::Matrix3f::scale( scale, 1.0f, 1.0f );
    const MR::Matrix3f linear = rotToX.inverse() * scaleX * rotToX;

    return MR::AffineXf3f::xfAround( linear, center );
}

float getMeshPartSizeAlongAxis( const MR::MeshPart& mp, const MR::Vector3f& axisDir )
{
    if ( axisDir.lengthSq() <= 0.0f )
        return 0.0f;

    const MR::Vector3f axis = axisDir.normalized();

    const MR::VertId vPos = MR::findDirMax( axis, mp );
    const MR::VertId vNeg = MR::findDirMax( -axis, mp );

    if ( !vPos.valid() || !vNeg.valid() )
        return 0.0f;

    return MR::dot( mp.mesh.points[vPos] - mp.mesh.points[vNeg], axis );
}

}; // namespace Geometry
