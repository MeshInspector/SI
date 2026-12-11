#include "ReplaceRoot.h"

#include "GeometryDumper.h"
#include "MeshFixingUtils.h"
#include "MeshGeometryUtils.h"

#include "Utils/Logs.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRBox.h"
#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MRExtractIsolines.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRMeshMeshDistance.h"
#include "MRMesh/MRMeshRelax.h"
#include "MRMesh/MRMeshSubdivide.h"
#include "MRMesh/MRPlane3.h"
#include "MRMesh/MRPositionVertsSmoothly.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRingIterator.h"
#include "MRMesh/MRSurfacePath.h"
#include "MRVoxels/MRBoolean.h"

#include <fmt/ranges.h>

// #pragma optimize( "", off )

namespace CBCT
{

namespace
{

// Level of the farthest point along dir; with dir = -occlusalDirection that is the root apex, so the
// difference of two levels is the length the root gained or lost on a step. An empty region has none.
float apicalLevel( const MR::Mesh& mesh, const MR::Vector3f& dir, const MR::FaceBitSet* region = nullptr )
{
    const MR::VertId v = GeometryUtils::getTopVert( dir, { mesh, region } );
    return v ? MR::dot( dir, mesh.points[v] ) : 0.f;
}

struct CtToothComponent
{
    MR::FaceBitSet faces;
    bool crossesCrown = false;
    float distanceToCrown = 0.f;
    double volume = 0.;
};

// The one crossing the crown wins; among several crossing it the largest, with none of them the nearest
bool isBetterCtToothComponent( const CtToothComponent& candidate, const CtToothComponent& other )
{
    if ( candidate.crossesCrown != other.crossesCrown )
        return candidate.crossesCrown;
    if ( candidate.crossesCrown )
        return candidate.volume > other.volume;
    return candidate.distanceToCrown < other.distanceToCrown;
}

CtToothComponent describeCtToothComponent( const ReplaceRootData& rrd, MR::FaceBitSet componentFaces )
{
    const MR::MeshPart componentPart{ rrd.ctTooth, &componentFaces };
    const MR::MeshPart crownPart{ rrd.toothMesh, &rrd.toothCrownFaces };
    CtToothComponent component;
    component.crossesCrown = !MR::findCollidingTriangles( componentPart, crownPart, nullptr, true ).empty();
    if ( !component.crossesCrown )
        component.distanceToCrown = std::sqrt( MR::findDistance( componentPart, crownPart ).distSq );
    component.volume = rrd.ctTooth.volume( &componentFaces );
    component.faces = std::move( componentFaces );
    return component;
}

// AI CBCT can give the number of a tooth to a separate blob as well, beside a neighbour's apex
std::optional<MR::Mesh> selectCtToothComponent( const ReplaceRootData& rrd )
{
    std::vector<MR::FaceBitSet> componentsFaces = MR::MeshComponents::getAllComponents( rrd.ctTooth );
    if ( componentsFaces.size() < 2 )
        return std::nullopt;

    std::vector<CtToothComponent> components;
    for ( MR::FaceBitSet& componentFaces : componentsFaces )
        components.push_back( describeCtToothComponent( rrd, std::move( componentFaces ) ) );
    std::ranges::sort( components, isBetterCtToothComponent );

    std::vector<std::string> componentsReport;
    for ( const CtToothComponent& component : components )
        componentsReport.push_back(
            fmt::format(
                "{:.0f} mm3 {}", component.volume,
                component.crossesCrown ? std::string( "crossing the crown" )
                                       : fmt::format( "{:.2f} mm from the crown", component.distanceToCrown ) ) );
    Logs::info(
        "ReplaceRoot fdi {}: CT tooth of {} components, kept the first of [{}]", rrd.fdi, components.size(),
        fmt::join( componentsReport, "; " ) );

    return rrd.ctTooth.cloneRegion( components.front().faces );
}

// AI CBCT segmentation can lose the cusp of an erupting tooth, leaving the CT tooth below the crown it belongs to;
// it is then cut lower, where its section is as long as the crown border, and the stitch bridges the gap
std::optional<MR::Plane3f> findCtToothCutBelowCrown(
    const ReplaceRootData& rrd, const MR::Mesh& ctTooth, const MR::Mesh& crownMesh, float ctTopLevel, float ctApexLevel,
    float gapBelowCrown )
{
    if ( gapBelowCrown > rrd.params.maxCtToothGapBelowCrown )
    {
        Logs::warn(
            "ReplaceRoot fdi {}: the CT tooth lies {:.2f} mm below the crown, more than {:.2f} mm a gap may be bridged",
            rrd.fdi, gapBelowCrown, rrd.params.maxCtToothGapBelowCrown );
        return std::nullopt;
    }

    float crownBorderLength = 0.f;
    for ( const MR::EdgeLoop& border : MR::findLeftBoundary( crownMesh.topology ) )
        crownBorderLength = std::max( crownBorderLength, float( MR::calcPathLength( border, crownMesh ) ) );

    const MR::Vector3f rootDir = -rrd.occlusalDirection;
    const float deepestCutLevel = ( ctTopLevel + ctApexLevel ) / 2;
    const float step = GeometryUtils::getAverageEdgeLength( ctTooth );
    if ( !( step > 0.f ) )
    {
        Logs::warn( "ReplaceRoot fdi {}: the CT tooth has no edges to step its sections by", rrd.fdi );
        return std::nullopt;
    }

    std::optional<MR::Plane3f> cut;
    float cutSectionLength = 0.f;
    for ( float level = ctTopLevel + step; level <= deepestCutLevel; level += step )
    {
        const MR::Plane3f plane( rootDir, level );
        float sectionLength = 0.f;
        for ( const MR::SurfacePath& section : MR::extractPlaneSections( ctTooth, plane ) )
            sectionLength = std::max( sectionLength, MR::surfacePathLength( ctTooth, section ) );
        if ( sectionLength > cutSectionLength )
        {
            cut = plane;
            cutSectionLength = sectionLength;
        }
        if ( sectionLength >= crownBorderLength )
            break;
    }

    if ( !cut )
    {
        Logs::warn( "ReplaceRoot fdi {}: found no section to cut the CT tooth below the crown", rrd.fdi );
        return std::nullopt;
    }
    Logs::info(
        "ReplaceRoot fdi {}: the CT tooth lies {:.2f} mm below the crown, cut {:.2f} mm below its top with a section "
        "of {:.2f} mm for the crown border of {:.2f} mm",
        rrd.fdi, gapBelowCrown, cut->d - ctTopLevel, cutSectionLength, crownBorderLength );
    return cut;
}

} // namespace

void meshToVoxelMaxDeriv( const ReplaceRootData& rrd, MR::Mesh& joinedMesh, const MR::VertBitSet& stitchVerts )
{
    if ( rrd.vdbVolume )
    {
        // Improve mesh with voxels data
        MR::Mesh meshCopy = joinedMesh;

        // Unfortunately function goes over all points
        const auto mayBeCorrectedPoints = MR::moveMeshToVoxelMaxDeriv(
            meshCopy, rrd.worldXfTooth, *rrd.vdbVolume, rrd.worldXfvoxels, rrd.moveMeshToVoxelMaxDerivSettings );

        if ( mayBeCorrectedPoints.has_value() )
        {
            // I want to correct only smoothed part
            const MR::VertBitSet toCorrectVBV = stitchVerts & mayBeCorrectedPoints.value();

            for ( const auto& v : toCorrectVBV )
                joinedMesh.points[v] = meshCopy.points[v];

            joinedMesh.invalidateCaches();

            MR::VertBitSet transitionAreaVBV = toCorrectVBV;
            MR::expand( joinedMesh.topology, transitionAreaVBV );
            transitionAreaVBV -= toCorrectVBV;
            MR::expand( joinedMesh.topology, transitionAreaVBV );

            MR::MeshRelaxParams relaxParams;
            relaxParams.region = &transitionAreaVBV;
            MR::relax( joinedMesh, relaxParams );
        }
    }
}

MR::FaceBitSet calcOutsideLargestPart(
    const MR::Mesh& bone, const MR::Mesh& tooth, const MR::AffineXf3f& xfToothToBone, bool hideInitialRootsPenetration )
{
    const auto& verts = tooth.topology.getValidVerts();
    MR::VertBitSet crownVerts( verts.size() );
    for ( const auto& v : verts )
    {
        auto p = tooth.points[v];
        p = xfToothToBone( p );
        if ( auto projRes = bone.projectPoint( p ) )
        {
            if ( bone.isOutsideByProjNorm( p, projRes ) )
            {
                crownVerts.set( v );
            }
        }
    }
    if ( !hideInitialRootsPenetration )
        crownVerts = MR::MeshComponents::getLargestComponentVerts( tooth, &crownVerts );
    MR::FaceBitSet crownPart = MR::getIncidentFaces( tooth.topology, crownVerts );
    return crownPart;
}

MR::FaceBitSet checkRootIntersection(
    const MR::Mesh& bone, const MR::Mesh& tooth, const MR::AffineXf3f& xfToothToBone, const MR::FaceBitSet& crownPart,
    float limitDist )
{
    MR::FaceBitSet crownPartExt = crownPart;
    MR::dilateRegion( tooth, crownPartExt, limitDist );

    auto collidingTries = MR::findCollidingTriangleBitsets( bone, tooth, &xfToothToBone ).second;
    collidingTries -= crownPartExt;

    return collidingTries;
}

// Relax mesh, but prevent move points inside
// move points only outside
void relaxOutside( MR::Mesh& joinedMesh, const MR::VertBitSet& smoothVerts, int iter )
{
    joinedMesh.invalidateCaches();
    const MR::MeshTopology& topology = joinedMesh.topology;
    MR::VertBitSet smoothVertsExt = smoothVerts;
    MR::expand( topology, smoothVertsExt );
    MR::VertBitSet smoothVertsExt2 = smoothVertsExt;
    MR::expand( topology, smoothVertsExt2 );
    MR::VertCoords& field = joinedMesh.points;
    MR::VertCoords newField;
    for ( int i = 0; i < iter; ++i )
    {
        MR::VertCoords normals( joinedMesh.points.size() );

        // Calc normals
        MR::BitSetParallelFor(
            smoothVertsExt2, [&]( MR::VertId v ) { normals[v] = joinedMesh.normal( v ); }, MR::ProgressCallback{} );

        // Smooth normals
        MR::VertCoords temp_normals = normals;
        if ( MR::BitSetParallelFor(
                 smoothVertsExt,
                 [&]( MR::VertId v )
                 {
                     auto e0 = topology.edgeWithOrg( v );
                     if ( !e0.valid() )
                         return;
                     MR::Vector3f sum;
                     bool hasNormalsInTheRing = false;
                     for ( auto e : MR::orgRing( topology, e0 ) )
                     {
                         sum += normals[topology.dest( e )];
                         hasNormalsInTheRing = true;
                     }
                     if ( hasNormalsInTheRing )
                     {
                         temp_normals[v] = sum.normalized();
                     }
                 },
                 MR::ProgressCallback{} ) )
            normals = std::move( temp_normals );

        newField = field;
        if ( !MR::BitSetParallelFor(
                 smoothVerts,
                 [&]( MR::VertId v )
                 {
                     const auto& p = field[v];
                     const auto n = normals[v];
                     auto e0 = topology.edgeWithOrg( v );
                     if ( !e0.valid() )
                         return;
                     MR::Vector3f sum;
                     int sumWeight = 0;
                     for ( auto e : MR::orgRing( topology, e0 ) )
                     {
                         const auto dst = topology.dest( e );
                         const auto ringPoint = field[dst];
                         // SP:: use only ringPoint above current
                         if ( MR::dot( n, ( ringPoint - p ) ) > 0.f )
                         {
                             sum += ringPoint;
                             sumWeight++;
                         }
                     }
                     if ( sumWeight > 1 )
                     {
                         auto& np = newField[v];
                         auto pushForce = sum / float( sumWeight ) - np;
                         float projectionOnNormal = MR::dot( pushForce, n );
                         pushForce = projectionOnNormal * n;
                         np += pushForce;
                     }
                 },
                 MR::ProgressCallback{} ) )
        {
            return;
        }
        field.swap( newField );
    }
}

void relaxKeepVolume( MR::Mesh& joinedMesh, const MR::VertBitSet& smoothVerts, int iter )
{
    joinedMesh.invalidateCaches();
    const MR::MeshTopology& topology = joinedMesh.topology;
    MR::VertBitSet smoothVertsExt = smoothVerts;
    MR::expand( topology, smoothVertsExt );
    MR::VertBitSet smoothVertsExt2 = smoothVertsExt;
    MR::expand( topology, smoothVertsExt2 );
    MR::VertCoords& field = joinedMesh.points;
    MR::VertCoords newField;
    MR::Vector3f zeroVector;
    for ( int i = 0; i < iter; ++i )
    {
        MR::VertCoords normals( joinedMesh.points.size() );

        // Calc normals
        MR::BitSetParallelFor(
            smoothVertsExt2, [&]( MR::VertId v ) { normals[v] = joinedMesh.normal( v ); }, MR::ProgressCallback{} );

        // Smooth normals
        MR::VertCoords temp_normals = normals;
        if ( MR::BitSetParallelFor(
                 smoothVertsExt,
                 [&]( MR::VertId v )
                 {
                     auto e0 = topology.edgeWithOrg( v );
                     if ( !e0.valid() )
                         return;
                     MR::Vector3f sum;
                     bool sumWeight = false;
                     for ( auto e : MR::orgRing( topology, e0 ) )
                     {
                         sum += normals[topology.dest( e )];
                         sumWeight = true;
                     }
                     if ( sumWeight )
                     {
                         sum = sum.normalized();
                         if ( sum != zeroVector )
                             temp_normals[v] = sum;
                     }
                 },
                 MR::ProgressCallback{} ) )
            normals = std::move( temp_normals );

        newField = field;
        std::atomic_int changed = 0;
        std::atomic<float> projectionOnNormalSum = 0.f;
        MR::BitSetParallelFor(
            smoothVerts,
            [&]( MR::VertId v )
            {
                const auto n = normals[v];
                auto e0 = topology.edgeWithOrg( v );
                if ( !e0.valid() )
                    return;
                MR::Vector3f sum;
                int sumWeight = 0;
                for ( auto e : MR::orgRing( topology, e0 ) )
                {
                    const auto dst = topology.dest( e );
                    const auto ringPoint = field[dst];
                    sum += ringPoint;
                    sumWeight++;
                }
                if ( sumWeight )
                {
                    auto& p = newField[v];
                    auto pushForce = sum / float( sumWeight ) - p;
                    projectionOnNormalSum += MR::dot( pushForce, n );
                    p += pushForce;
                    changed++;
                }
            },
            MR::ProgressCallback{} );
        if ( changed )
        {
            const float projectionOnNormalAve = projectionOnNormalSum / float( changed );
            if ( !MR::BitSetParallelFor(
                     smoothVerts,
                     [&]( MR::VertId v )
                     {
                         auto& p = newField[v];
                         const auto n = normals[v];
                         p -= projectionOnNormalAve * n;
                     },
                     MR::ProgressCallback{} ) )
            {
                return;
            }
        }
        field.swap( newField );
    }
}

std::optional<MR::Mesh> replaceRootSimple(
    const ReplaceRootData& rrd, const MR::Mesh& ctTooth, MR::VertBitSet* outSmoothVerts = nullptr )
{
    const MR::MeshPart crownPart{ rrd.toothMesh, &rrd.toothCrownFaces };
    auto topRootPoint = GeometryUtils::getTopPoint( -rrd.occlusalDirection, { rrd.toothMesh, &rrd.toothCrownFaces } );
    MR::Plane3f plane = MR::Plane3f::fromDirAndPt( -rrd.occlusalDirection, topRootPoint );

    const float crownApexLevel = MR::dot( -rrd.occlusalDirection, topRootPoint );

    MR::FaceBitSet toothRootFaces = GeometryUtils::getFacesAbovePlane( ctTooth, plane );
    const size_t abovePlaneFaces = toothRootFaces.count();
    const size_t abovePlaneComponents =
        abovePlaneFaces ? MR::MeshComponents::getNumComponents( { ctTooth, &toothRootFaces } ) : 0;
    const float abovePlaneApex = apicalLevel( ctTooth, -rrd.occlusalDirection, &toothRootFaces );
    toothRootFaces = MR::MeshComponents::getLargestComponent( { ctTooth, &toothRootFaces } );
    Logs::info(
        "ReplaceRoot fdi {}: source {} faces, {} above the crown plane in {} components, largest kept {} faces; "
        "root length {:.2f} -> {:.2f} mm",
        rrd.fdi, ctTooth.topology.getValidFaces().count(), abovePlaneFaces, abovePlaneComponents,
        toothRootFaces.count(), abovePlaneApex - crownApexLevel,
        apicalLevel( ctTooth, -rrd.occlusalDirection, &toothRootFaces ) - crownApexLevel );

    // Levels along the root direction; less crownApexLevel, negative is towards the occlusal side of the crown plane
    const float crownTipLevel = -apicalLevel( rrd.toothMesh, rrd.occlusalDirection, &rrd.toothCrownFaces );
    const float ctTopLevel = -apicalLevel( ctTooth, rrd.occlusalDirection );
    const float ctApexLevel = apicalLevel( ctTooth, -rrd.occlusalDirection );
    const MR::Vector3f centersOffset =
        ctTooth.computeBoundingBox().center() - rrd.toothMesh.computeBoundingBox( &rrd.toothCrownFaces ).center();
    const MR::Vector3f lateralOffset =
        centersOffset - MR::dot( centersOffset, rrd.occlusalDirection ) * rrd.occlusalDirection;
    const bool crownPlaneMissesCtTooth = abovePlaneFaces == ctTooth.topology.getValidFaces().count();
    const std::string distanceToCrown = crownPlaneMissesCtTooth
        ? fmt::format( "{:.2f} mm", std::sqrt( MR::findDistance( { ctTooth }, crownPart ).distSq ) )
        : std::string( "crossed by the crown plane" );
    Logs::info(
        "ReplaceRoot fdi {}: crown tip {:.2f}, CT tooth top {:.2f}, CT apex {:.2f} mm from the crown plane; crown "
        "{} faces, CT tooth lateral offset from the crown {:.2f} mm, CT tooth to crown distance {}",
        rrd.fdi, crownTipLevel - crownApexLevel, ctTopLevel - crownApexLevel, ctApexLevel - crownApexLevel,
        rrd.toothCrownFaces.count(), lateralOffset.length(), distanceToCrown );

    // We use deleteFaces to avoid crown bitset update
    auto joinedMesh = rrd.toothMesh;
    joinedMesh.deleteFaces( joinedMesh.topology.getValidFaces() - rrd.toothCrownFaces );

    // Only a root with no border of its own, which the stitch below cannot take, is cut again
    if ( crownPlaneMissesCtTooth && MR::findLeftBoundary( ctTooth.topology, toothRootFaces ).empty() )
    {
        const std::optional<MR::Plane3f> cut =
            findCtToothCutBelowCrown( rrd, ctTooth, joinedMesh, ctTopLevel, ctApexLevel, ctTopLevel - crownApexLevel );
        if ( !cut )
            return std::nullopt;
        const MR::FaceBitSet belowCutFaces = GeometryUtils::getFacesAbovePlane( ctTooth, *cut );
        toothRootFaces = MR::MeshComponents::getLargestComponent( { ctTooth, &belowCutFaces } );
    }

    joinedMesh.addMeshPart( { ctTooth, &toothRootFaces } );

    MR::FaceBitSet stitchFaces;
    if ( !GeometryUtils::stitchBorder( joinedMesh, &stitchFaces ) )
    {
        Logs::error( "Stitch Border failed while replace lib root for {}", rrd.fdi );
        return std::nullopt;
    }

    float averageEdgeLength = rrd.params.averageEdgeLengthMultiplyCoefficientForSubdivideAndVoxelOperations *
        GeometryUtils::getAverageEdgeLength( rrd.toothMesh );
    MR::SubdivideSettings subdivideParams;
    subdivideParams.maxEdgeLen = averageEdgeLength;
    subdivideParams.maxEdgeSplits = INT_MAX;
    subdivideParams.region = &stitchFaces;

    MR::subdivideMesh( joinedMesh, subdivideParams );

    MR::VertBitSet smoothVerts = MR::getIncidentVerts( joinedMesh.topology, stitchFaces );
    MR::expand( joinedMesh.topology, smoothVerts, rrd.params.stitchVertsExpansionForRelax );

    MR::MeshRelaxParams relaxParams;
    relaxParams.iterations = rrd.params.stitchVertsRelaxIteration;
    relaxParams.force = rrd.params.stitchVertsRelaxForce;
    relaxParams.region = &smoothVerts;
    MR::relax( joinedMesh, relaxParams );

    if ( outSmoothVerts )
    {
        *outSmoothVerts = smoothVerts;
    }
    return joinedMesh;
}

std::optional<MR::Mesh> inflate( const ReplaceRootData& rrd, MR::Mesh& joinedMesh, MR::VertBitSet* outSmoothVerts )
{
    auto notCrownFaces = joinedMesh.topology.getValidFaces() - rrd.toothCrownFaces;
    auto notCrownVerts = MR::getIncidentVerts( joinedMesh.topology, notCrownFaces );
    MR::shrink( joinedMesh.topology, notCrownVerts );
    relaxOutside( joinedMesh, notCrownVerts, rrd.params.relaxInflateIterations );

    const float apexBeforeVoxels = apicalLevel( joinedMesh, -rrd.occlusalDirection );

    // SP:: fix Self-Intersections
    MR::MeshVoxelsConverter convert;
    float averageEdgeLength = GeometryUtils::getAverageEdgeLength( rrd.toothMesh );
    convert.voxelSize =
        rrd.params.averageEdgeLengthMultiplyCoefficientForSubdivideAndVoxelOperations * averageEdgeLength;
    auto gridA = convert( joinedMesh );
    joinedMesh = convert( gridA );
    const float apexAfterVoxels = apicalLevel( joinedMesh, -rrd.occlusalDirection );
    const size_t componentsAfterVoxels = MR::MeshComponents::getNumComponents( joinedMesh );
    const size_t droppedFaces = MeshFixingUtils::removeComponentsExceptLargest( joinedMesh );
    Logs::info(
        "ReplaceRoot fdi {}: inflate with voxel size {:.3f} mm (average edge {:.3f} mm) shortened the root by "
        "{:.2f} mm, then {} components, {} faces dropped, shortened by {:.2f} mm more",
        rrd.fdi, convert.voxelSize, averageEdgeLength, apexBeforeVoxels - apexAfterVoxels, componentsAfterVoxels,
        droppedFaces, apexAfterVoxels - apicalLevel( joinedMesh, -rrd.occlusalDirection ) );

    // SP:: Replace again and return new mesh with stil the same crown part
    return replaceRootSimple( rrd, joinedMesh, outSmoothVerts );
}

std::optional<MR::Mesh> replaceRoot( const ReplaceRootData& rrd )
{
    auto startTime = std::chrono::high_resolution_clock::now();

    const std::optional<MR::Mesh> selectedCtComponent = selectCtToothComponent( rrd );
    const MR::Mesh& ctTooth = selectedCtComponent ? *selectedCtComponent : rrd.ctTooth;

    MR::VertBitSet stitchVerts;
    MR::Mesh joinedMesh;
    if ( auto optJoinedMesh = replaceRootSimple( rrd, ctTooth, &stitchVerts ) )
        joinedMesh = std::move( optJoinedMesh.value() );
    else
    {
        Logs::error( "Failed first replace ct root for {}", rrd.fdi );
        return {};
    }

    auto generalTime = std::chrono::high_resolution_clock::now();
    auto generalDuration = generalTime - startTime;
    float generalDurationSec = generalDuration.count() * 1e-9f;

    if ( rrd.params.relaxInflateIterations )
    {
        if ( auto optJoinedMesh = inflate( rrd, joinedMesh, &stitchVerts ) )
            joinedMesh = std::move( optJoinedMesh.value() );
        else
            Logs::warn( "Failed Second replace ct root for {}", rrd.fdi );
    }

    auto notCrownFaces = joinedMesh.topology.getValidFaces() - rrd.toothCrownFaces;
    auto notCrownVerts = MR::getIncidentVerts( joinedMesh.topology, notCrownFaces );
    MR::shrink( joinedMesh.topology, notCrownVerts );
    relaxKeepVolume( joinedMesh, notCrownVerts, rrd.params.relaxKeepVolumeIterations );

    // SP:: Smooth border
    auto crownBoundaryVerts = joinedMesh.topology.findBdVerts( &notCrownFaces );
    MR::expand( joinedMesh.topology, crownBoundaryVerts, rrd.params.crownBoundaryVertsExpansionForRelax );
    MR::MeshRelaxParams relaxParams;
    relaxParams.iterations = rrd.params.crownBoundaryVertsRelaxIteration;
    relaxParams.force = rrd.params.crownBoundaryVertsRelaxForce;
    relaxParams.region = &crownBoundaryVerts;
    MR::relax( joinedMesh, relaxParams );

    auto specialRelaxTime = std::chrono::high_resolution_clock::now();
    auto specialRelaxDuration = specialRelaxTime - generalTime;
    float specialRelaxDurationSec = specialRelaxDuration.count() * 1e-9f;

    Logs::trace(
        "FDI = {}; Gen = {}; Relax = {}; Total = {}", rrd.fdi, generalDurationSec, specialRelaxDurationSec,
        generalDurationSec + specialRelaxDurationSec );

    meshToVoxelMaxDeriv( rrd, joinedMesh, stitchVerts );

    const float crownApexLevel = MR::dot(
        -rrd.occlusalDirection,
        GeometryUtils::getTopPoint( -rrd.occlusalDirection, { rrd.toothMesh, &rrd.toothCrownFaces } ) );
    Logs::info(
        "ReplaceRoot fdi {}: root length below the crown: source {:.2f}, result {:.2f}, replaced {:.2f} mm", rrd.fdi,
        apicalLevel( ctTooth, -rrd.occlusalDirection ) - crownApexLevel,
        apicalLevel( joinedMesh, -rrd.occlusalDirection ) - crownApexLevel,
        apicalLevel( rrd.toothMesh, -rrd.occlusalDirection ) - crownApexLevel );

    joinedMesh.invalidateCaches();
    return std::move( joinedMesh );
}

} // namespace CBCT
