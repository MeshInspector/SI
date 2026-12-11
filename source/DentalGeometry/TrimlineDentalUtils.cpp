#include "TrimlineDentalUtils.h"

#include "CreateArch.h"
#include "CrowdingDetection.h"

#include "DataModel/Filler.h"
#include "DataModel/Fillers.h"
#include "DataModel/PrintableModel.h"

#include "Geometry/ArchFormApproximation.h"
#include "Geometry/ContourUtils.h"
#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/TrimlineUtils.h"
#include "Geometry/VectorUtils.h"

#include "MRMesh/MRBestFit.h"
#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRDirMax.h"
#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMeshBoolean.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshIntersect.h"
#include "MRMesh/MRPointCloud.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRSurfacePath.h"

// #pragma optimize( "", off )

namespace
{

MR::FaceBitSet buildLocalFaceRegionAroundFace( const MR::Mesh& mesh, const MR::FaceId seedFace, const int faceHops )
{
    MR::FaceBitSet region = MR::expand( mesh.topology, seedFace, faceHops );
    return region;
}

float computeNextProjectionDistanceSq(
    const float minProjectionDistanceSq, const float prevProjectionDistanceSq, const float growCoeffSq )
{
    return std::max( minProjectionDistanceSq, prevProjectionDistanceSq * growCoeffSq );
}

std::optional<MR::MeshProjectionResult> findProjectionWithFallback(
    const MR::Vector3f& point, const MR::MeshPart& meshPart, const float upDistLimitSq )
{
    const auto limitedProj = MR::findProjection( point, meshPart, upDistLimitSq );
    if ( limitedProj )
        return limitedProj;

    const auto fallbackProj = MR::findProjection( point, meshPart );
    if ( fallbackProj )
        return fallbackProj;

    return std::nullopt;
}

std::optional<MR::MeshProjectionResult> projectPointLocally(
    const MR::Mesh& mesh, const MR::Vector3f& point, const MR::MeshTriPoint& seedMtp,
    const MR::FaceBitSet& allowedRegion, const int localFaceHops, const float upDistLimitSq )
{
    const MR::FaceId face = mesh.topology.left( seedMtp.e );
    if ( !face.valid() )
        return std::nullopt;

    MR::FaceBitSet localFaces = buildLocalFaceRegionAroundFace( mesh, face, localFaceHops );
    localFaces &= allowedRegion;
    if ( localFaces.none() )
        return std::nullopt;

    const MR::MeshPart localPart{ mesh, &localFaces };
    return findProjectionWithFallback( point, localPart, upDistLimitSq );
}

MR::Expected<MR::MarkedContour3f> projectSplineSequentiallyToMesh(
    const MR::MarkedContour3f& splineContour, const MR::Mesh& mesh, const MR::FaceBitSet& allowedRegion,
    int localFaceHops )
{
    if ( splineContour.contour.empty() )
        return MR::unexpected( "projectSplineSequentiallyToMesh: empty contour" );

    const float minProjectionDistance =
        MLHelpers::getConfig<float, "technical.Trimline.ProjectionParams.minProjectionDistance">();
    const float projectionDistanceGrowCoeff =
        MLHelpers::getConfig<float, "technical.Trimline.ProjectionParams.previousDistanceGrowCoeff">();
    const float projectionDistanceGrowCoeffSq = projectionDistanceGrowCoeff * projectionDistanceGrowCoeff;
    MR::MarkedContour3f result = splineContour;
    const MR::MeshPart allowedMeshPart{ mesh, &allowedRegion };

    auto minProjectionDistanceSq = minProjectionDistance * minProjectionDistance;
    auto firstProj = findProjectionWithFallback( result.contour.front(), allowedMeshPart, minProjectionDistanceSq );

    if ( !firstProj )
    {
        return MR::unexpected(
            fmt::format(
                "projectSplineSequentiallyToMesh: failed to project first point ({}, {}, {})", result.contour.front().x,
                result.contour.front().y, result.contour.front().z ) );
    }

    result.contour.front() = firstProj->proj.point;
    MR::MeshTriPoint prevProjectedMtp = firstProj->mtp( mesh.topology );
    auto currentProjectionDistanceSq = firstProj->distSq;

    for ( size_t i = 1; i < result.contour.size(); ++i )
    {
        const MR::Vector3f& originalPoint = result.contour[i];
        const float requestedProjectionDistanceSq = computeNextProjectionDistanceSq(
            minProjectionDistanceSq, currentProjectionDistanceSq, projectionDistanceGrowCoeffSq );

        if ( auto localProj = projectPointLocally(
                 mesh, originalPoint, prevProjectedMtp, allowedRegion, localFaceHops, requestedProjectionDistanceSq ) )
        {
            result.contour[i] = localProj->proj.point;
            prevProjectedMtp = localProj->mtp( mesh.topology );
            currentProjectionDistanceSq = localProj->distSq;
            continue;
        }

        const auto globalProj =
            findProjectionWithFallback( originalPoint, allowedMeshPart, requestedProjectionDistanceSq );

        if ( globalProj )
        {
            result.contour[i] = globalProj->proj.point;
            prevProjectedMtp = globalProj->mtp( mesh.topology );
            currentProjectionDistanceSq = globalProj->distSq;

            Logs::warn(
                "projectSplineSequentiallyToMesh: local projection failed for point {}, fallback to global projection",
                i );
        }
        else
        {
            Logs::error(
                "projectSplineSequentiallyToMesh: failed to project point {} ({}, {}, {})", i, originalPoint.x,
                originalPoint.y, originalPoint.z );
        }
    }

    return result;
}

} // namespace

namespace
{
std::pair<MR::Vector3f, MR::Vector3f> placePointsAlongSurfacePath(
    const MR::Mesh& pmMesh, const MR::Vector3f& p1, const MR::Vector3f& p2, const MR::FaceBitSet& allowedRegion )
{
    MR::Vector3f point1 = p1 + ( p2 - p1 ) / 3.f;
    MR::Vector3f point2 = p1 + ( p2 - p1 ) * 2.f / 3.f;

    auto meshProjectionResult1 = MR::findProjection( p1, MR::MeshPart{ pmMesh, &allowedRegion } );
    auto meshProjectionResult2 = MR::findProjection( p2, MR::MeshPart{ pmMesh, &allowedRegion } );
    if ( meshProjectionResult1 && meshProjectionResult2 )
    {
        auto expectedResultWithError = MR::computeSurfacePath(
            pmMesh, meshProjectionResult1.mtp( pmMesh.topology ), meshProjectionResult2.mtp( pmMesh.topology ) );
        if ( expectedResultWithError.has_value() )
        {
            const MR::SurfacePath surfacePath = expectedResultWithError.value();
            if ( !surfacePath.empty() )
            {
                const float wholePathLength = MR::surfacePathLength( pmMesh, surfacePath );

                float currentLength = 0.f;
                MR::Vector3f prevPoint = pmMesh.edgePoint( surfacePath[0] );
                bool firstPointFound = false;
                for ( const MR::EdgePoint& ep : surfacePath )
                {
                    const MR::Vector3f currentPoint = pmMesh.edgePoint( ep );
                    currentLength += ( currentPoint - prevPoint ).length();
                    prevPoint = currentPoint;

                    if ( !firstPointFound && currentLength >= wholePathLength / 3.f )
                    {
                        point1 = currentPoint;
                        firstPointFound = true;
                    }

                    if ( currentLength >= wholePathLength * 2.f / 3.f )
                    {
                        point2 = currentPoint;
                        break;
                    }
                }
            }
        }
    }

    return std::make_pair( point1, point2 );
}
} // namespace

namespace ArchMeshUtils
{
struct FourDirsForTrimline
{
    MR::Vector3f dirFront;
    MR::Vector3f dirBack;
    MR::Vector3f dirOut;
    MR::Vector3f dirIn;
};
struct SixVertsForTrimline
{
    MR::VertId vOutFront;
    MR::VertId vInFront;
    MR::VertId vOutBack;
    MR::VertId vInBack;
    MR::VertId vFront;
    MR::VertId vBack;
};
SixVertsForTrimline computeSixVertsForTrimline(
    const MR::MeshVertPart& mvp, const FourDirsForTrimline& fd, const MR::Plane3f& plane, const float k )
{
    SixVertsForTrimline result;

    const MR::Vector3f center = GeometryUtils::getMassCenter( mvp.mesh, mvp.region );
    const MR::Vector3f dirOutFront = ( k * fd.dirFront + fd.dirOut ).normalized();
    const MR::Vector3f dirInFront = ( k * fd.dirFront + fd.dirIn ).normalized();
    const MR::Vector3f dirOutBack = ( k * fd.dirBack + fd.dirOut ).normalized();
    const MR::Vector3f dirInBack = ( k * fd.dirBack + fd.dirIn ).normalized();

    result.vOutFront = GeometryUtils::findClosestVertToDirectedRayInPlane( { center, dirOutFront }, mvp, plane );
    result.vInFront = GeometryUtils::findClosestVertToDirectedRayInPlane( { center, dirInFront }, mvp, plane );
    result.vOutBack = GeometryUtils::findClosestVertToDirectedRayInPlane( { center, dirOutBack }, mvp, plane );
    result.vInBack = GeometryUtils::findClosestVertToDirectedRayInPlane( { center, dirInBack }, mvp, plane );
    result.vFront = GeometryUtils::findClosestVertToDirectedRayInPlane( { center, fd.dirFront }, mvp, plane );
    result.vBack = GeometryUtils::findClosestVertToDirectedRayInPlane( { center, fd.dirBack }, mvp, plane );

    return result;
}
} // namespace ArchMeshUtils

namespace TrimlineExportUtils
{

MR::Expected<std::vector<MR::Vector3f>> findLongestIntersection(
    const MR::Mesh& gingivaMesh, const MR::Mesh& tooth, const MR::AffineXf3f& gingivaXf = {},
    const MR::AffineXf3f& toothXf = {} )
{
    const MR::AffineXf3f xf = gingivaXf.inverse() * toothXf;
    const auto intersections = MR::findIntersectionContours( gingivaMesh, tooth, &xf );

    if ( intersections.empty() )
    {
        return MR::unexpected( "No intersection between tooth and gingiva" );
    }

    std::vector<MR::Vector3f> points;
    float maxLength = 0.0f;

    for ( const auto& intersection : intersections )
    {
        if ( intersection.size() < 3 )
        {
            continue;
        }
        float length = ( intersection.front() - intersection.back() ).length();
        for ( int i = 0; i < intersection.size() - 1; ++i )
        {
            length += ( intersection[i] - intersection[i + 1] ).length();
        }
        if ( length < maxLength )
        {
            continue;
        }

        points = intersection;
        maxLength = length;
    }

    if ( points.size() < 3 )
    {
        return MR::unexpected( "All intersections between tooth and gingiva have not enought points" );
    }

    return points;
};

MR::Expected<MR::MeshTriPoint> findMostPointInDirection(
    const MR::Vector3f& direction, const std::vector<MR::Vector3f>& points, const MR::Mesh& gingivaWithTeethMesh,
    const MR::FaceBitSet& allowedRegion )
{
    if ( points.empty() )
    {
        return MR::unexpected( fmt::format( "Points set is empty" ) );
    }
    auto it = std::max_element(
        points.begin(), points.end(), [&direction]( const MR::Vector3f& a, const MR::Vector3f& b )
        { return MR::dot( a, direction ) < MR::dot( b, direction ); } );
    if ( auto closestPoint = MR::findProjection( *it, MR::MeshPart{ gingivaWithTeethMesh, &allowedRegion } ) )
    {
        return closestPoint.mtp( gingivaWithTeethMesh.topology );
    }
    return MR::unexpected( fmt::format( "Failed to find meshTriPoint on mesh" ) );
};

MR::Expected<std::vector<MR::MeshTriPoint>> makeMinimalTrimline(
    const DentalContainer<std::shared_ptr<MR::Mesh>>& teeth,
    const DentalContainer<MR::Matrix3f>& teethBasis, // x - mesial, y - buccal, z - occlusal
    const MR::Mesh& gingivaMesh, const MR::Mesh& gingivaWithTeethMesh, const float backSidePointVerticalShift,
    const MR::FaceBitSet& allowedRegion )
{
    std::vector<MR::MeshTriPoint> forwardDirectionPoints;
    std::vector<MR::MeshTriPoint> backwardDirectionPoints;

    const auto& firstTooth = *( *teeth.begin() );
    const auto& lastTooth = *( *teeth.rangeReversed().begin() );

    for ( const auto& tooth : teeth )
    {
        const auto mesialDir = teethBasis[tooth.id()].x;
        const auto buccalDir = teethBasis[tooth.id()].y;
        const auto occlusalDir = teethBasis[tooth.id()].z;

        MR::Expected<std::vector<MR::Vector3f>> pointsExp = findLongestIntersection( gingivaMesh, **tooth );
        if ( !pointsExp )
        {
            return MR::unexpected(
                fmt::format(
                    "Failed to find tooth and gingiva intersection; tid: {}, error: {}", toString( tooth.id() ),
                    pointsExp.error() ) );
        }
        std::vector<MR::Vector3f> points = *pointsExp;

        if ( *tooth == firstTooth )
        {
            const MR::Vector3f searchDir = ToothID::needFlipMesialDistal( tooth.id() ) ? mesialDir : -mesialDir;
            const auto pointExp = findMostPointInDirection( searchDir, points, gingivaWithTeethMesh, allowedRegion );
            if ( !pointExp )
            {
                return MR::unexpected(
                    fmt::format(
                        "Failed to find first most mesial tooth to gingiva intersection point; tid: {}, error: {}",
                        toString( tooth.id() ), pointExp.error() ) );
            }

            const auto searchPoint =
                gingivaWithTeethMesh.triPoint( *pointExp ) + occlusalDir * backSidePointVerticalShift;
            const auto shiftedPointOpt =
                MR::findProjection( searchPoint, MR::MeshPart{ gingivaWithTeethMesh, &allowedRegion } );
            if ( !shiftedPointOpt )
            {
                return MR::unexpected(
                    fmt::format(
                        "Failed to find shifted first most mesial tooth to gingiva intersection point; tid: {}",
                        toString( tooth.id() ) ) );
            }
            forwardDirectionPoints.push_back( shiftedPointOpt.mtp( gingivaWithTeethMesh.topology ) );
        }

        {
            const auto pointExp = findMostPointInDirection( buccalDir, points, gingivaWithTeethMesh, allowedRegion );
            if ( !pointExp )
            {
                return MR::unexpected(
                    fmt::format(
                        "Failed to find most buccal tooth to gingiva intersection point; tid: {}, error: {}",
                        toString( tooth.id() ), pointExp.error() ) );
            }
            forwardDirectionPoints.push_back( *pointExp );
        }

        if ( *tooth == lastTooth )
        {
            const MR::Vector3f searchDir = ToothID::needFlipMesialDistal( tooth.id() ) ? -mesialDir : mesialDir;
            const auto pointExp = findMostPointInDirection( searchDir, points, gingivaWithTeethMesh, allowedRegion );
            if ( !pointExp )
            {
                return MR::unexpected(
                    fmt::format(
                        "Failed to find last most mesial tooth to gingiva intersection point; tid: {}, error: {}",
                        toString( tooth.id() ), pointExp.error() ) );
            }
            const auto searchPoint =
                gingivaWithTeethMesh.triPoint( *pointExp ) + occlusalDir * backSidePointVerticalShift;
            const auto shiftedPointOpt =
                MR::findProjection( searchPoint, MR::MeshPart{ gingivaWithTeethMesh, &allowedRegion } );
            if ( !shiftedPointOpt )
            {
                return MR::unexpected(
                    fmt::format(
                        "Failed to find shifted last most mesial tooth to gingiva intersection point; tid: {}",
                        toString( tooth.id() ) ) );
            }
            forwardDirectionPoints.push_back( shiftedPointOpt.mtp( gingivaWithTeethMesh.topology ) );
        }

        {
            const auto pointExp = findMostPointInDirection( -buccalDir, points, gingivaWithTeethMesh, allowedRegion );
            if ( !pointExp )
            {
                return MR::unexpected(
                    fmt::format(
                        "Failed to find least buccal tooth to gingiva intersection point; tid: {}, error: {}",
                        toString( tooth.id() ), pointExp.error() ) );
            }
            backwardDirectionPoints.push_back( *pointExp );
        }
    }

    std::reverse( backwardDirectionPoints.begin(), backwardDirectionPoints.end() );
    std::copy(
        backwardDirectionPoints.begin(), backwardDirectionPoints.end(), std::back_inserter( forwardDirectionPoints ) );
    std::reverse( forwardDirectionPoints.begin(), forwardDirectionPoints.end() );
    forwardDirectionPoints.push_back( forwardDirectionPoints.front() );

    return forwardDirectionPoints;
}

// Scalloped trimline utils
namespace
{

// Build a Bezier3 arch from tooth meshes via the unified TeethArch::buildDualArchParams
// preprocessor. Tooth centres come from each mesh's bounding-box centre.
std::shared_ptr<IArchForm> computeBezierArchForTrimline( const DentalContainer<std::shared_ptr<MR::Mesh>>& teeth )
{
    if ( teeth.empty() )
        return {};
    DentalContainer<MR::Vector3f> centers;
    for ( const auto& it : teeth )
        centers[it.id()] = ( *it )->findCenterFromBBox();
    const auto jawType = teeth.begin().id().jawType();
    return createBezier3Arch( TeethArch::buildDualArchParams( DataModel::getActiveJawPair(), jawType, centers ) );
}

// On gingiva with teeth mesh, compute verts close to teeth (i.e., VertBitSet's for teeth area),
DentalContainer<MR::VertBitSet> computeTeethAreaVertsByTeethDiff(
    const DentalContainer<std::shared_ptr<MR::Mesh>>& teeth, const MR::Mesh& gingivaWithTeethMesh,
    const DentalContainer<std::optional<MR::FaceBitSet>>& crownParts )
{
    DentalContainer<MR::VertBitSet> vbsTeethAreaBd;
    const float drLim = MLHelpers::getConfig<
        float,
        "technical.Trimline.ScallopedTrimlineBuildParams.ByGingivaTeethBoundaryBuildParams.meshesVertsMathcingDistanceLim">();
    const int shrinkHops = MLHelpers::getConfig<
        int,
        "technical.Trimline.ScallopedTrimlineBuildParams.ByGingivaTeethBoundaryBuildParams.shrinkStepsForCrownBoundary">();
    for ( const auto& it : teeth )
    {
        // a tooth without an explicit crown region is treated as a crown as a whole
        const MR::FaceBitSet& crownFaces =
            crownParts[it.id()] ? *crownParts[it.id()] : ( *it )->topology.getValidFaces();
        const MR::VertBitSet crownPartVerts = MR::getIncidentVerts( ( *it )->topology, crownFaces );
        MR::VertBitSet crownPartShrinkedVerts = crownPartVerts;
        MR::shrink( ( *it )->topology, crownPartShrinkedVerts, shrinkHops );
        const MR::VertBitSet crownPartBdVerts = crownPartVerts - crownPartShrinkedVerts;
        vbsTeethAreaBd[it.id()] = GeometryUtils::findVertsCloseTo(
            gingivaWithTeethMesh.points, gingivaWithTeethMesh.topology.getValidVerts(), ( *it )->points,
            crownPartBdVerts, drLim );
    }

    return vbsTeethAreaBd;
}

std::pair<MR::VertBitSet, MR::VertBitSet> splitByLine(
    const MR::Mesh& gingivaWithTeethMesh, const MR::Line3f& lineFromCenterBucDir, const MR::VertBitSet& toothAreaBd )
{
    const float tx = MR::dot( lineFromCenterBucDir.d, lineFromCenterBucDir.p );
    MR::VertBitSet vbsOut( gingivaWithTeethMesh.topology.vertSize() );
    MR::VertBitSet vbsIn( gingivaWithTeethMesh.topology.vertSize() );
    for ( const MR::VertId v : toothAreaBd )
    {
        const MR::Vector3f& pt = gingivaWithTeethMesh.points[v];
        const float txv = MR::dot( lineFromCenterBucDir.d, pt );
        if ( txv > tx )
            vbsOut.set( v );
        else
            vbsIn.set( v );
    }

    return { vbsIn, vbsOut };
}

MR::VertPair getMidVertByBuccalDir(
    const MR::Mesh& gingivaWithTeethMesh, const MR::Line3f& lineFromCenterBucDir, const MR::VertBitSet& toothAreaBd )
{
    const auto& [vbsIn, vbsOut] = splitByLine( gingivaWithTeethMesh, lineFromCenterBucDir, toothAreaBd );
    assert( vbsOut.any() );
    assert( vbsIn.any() );

    const auto distanceSqToLine = [&]( MR::VertId v ) -> float
    {
        const MR::Vector3f& pt = gingivaWithTeethMesh.points[v];
        return ( pt - lineFromCenterBucDir.project( pt ) ).lengthSq();
    };
    const MR::VertId vOutMid = *std::ranges::min_element( vbsOut, {}, distanceSqToLine );
    const MR::VertId vInMid = *std::ranges::min_element( vbsIn, {}, distanceSqToLine );

    return { vOutMid, vInMid };
}

struct ToothContourBoundaryVerts
{
    MR::VertId vFrontOut;
    MR::VertId vFrontIn;
    MR::VertId vMidOut;
    MR::VertId vMidIn;
    MR::VertId vBackOut;
    MR::VertId vBackIn;
    MR::VertId vFront;
    MR::VertId vBack;
};
// Find tooth area contour's verts, constituting trimline
ToothContourBoundaryVerts computeToothBdVerts(
    const MR::Mesh& gingivaWithTeethMesh, const MR::VertBitSet& toothAreaBd, const std::shared_ptr<IArchForm>& arch,
    const MR::Matrix3f& toothBasis )
{
    // * == vertices from, we want get a (ToothContourBoundaryVerts)result having 8 different vertices
    //
    //      tOut <-----> tIn
    //                            tMin
    //            vBack             .
    //              *              / \
    //   vBackOut *   * vBackIn     |
    //   vMidOut *     * vMidIn     |
    //  vFrontOut *   * vFrontIn    |
    //              *              \ /
    //            vFront            `
    //                            tMax
    //
    assert( toothAreaBd.count() > 8 );

    const MR::Vector3f c = GeometryUtils::getMassCenter( gingivaWithTeethMesh, &toothAreaBd );
    const float t = arch->getClosestPoint( c );
    const MR::Vector3f dirOuter = arch->outerOrthoNorm( t );
    const MR::Vector3f dirTangent = arch->tangentNorm( t );
    const float tx = MR::dot( dirOuter, c );

    struct FilteringParams
    {
        float tMin;
        float tMax;
        float dt;
        float txIn;
        float txOut;
        float dTxExclude;
    };
    const auto computeFilteringParams =
        [&arch, &dirTangent, &gingivaWithTeethMesh, &toothAreaBd,
         &dirOuter]( const float epsRelativeT, const float epsRelativeTxExclude ) -> FilteringParams
    {
        float tMin, tMax, dt;
        float txIn, txOut, dtxExlude;
        {
            const MR::VertId vMin = MR::findDirMax( -dirTangent, { gingivaWithTeethMesh, &toothAreaBd } );
            const MR::VertId vMax = MR::findDirMax( dirTangent, { gingivaWithTeethMesh, &toothAreaBd } );
            assert( vMin.valid() );
            assert( vMax.valid() );

            tMin = arch->getClosestPoint( gingivaWithTeethMesh.points[vMin] );
            tMax = arch->getClosestPoint( gingivaWithTeethMesh.points[vMax] );
            assert( tMax > tMin );

            dt = ( tMax - tMin ) * epsRelativeT;
        }
        {
            const MR::VertId vIn = MR::findDirMax( -dirOuter, { gingivaWithTeethMesh, &toothAreaBd } );
            const MR::VertId vOut = MR::findDirMax( dirOuter, { gingivaWithTeethMesh, &toothAreaBd } );
            assert( vIn.valid() );
            assert( vOut.valid() );

            txIn = MR::dot( dirOuter, gingivaWithTeethMesh.points[vIn] );
            txOut = MR::dot( dirOuter, gingivaWithTeethMesh.points[vOut] );
            assert( txOut > txIn );

            dtxExlude = ( txOut - txIn ) * epsRelativeTxExclude;
        }

        return { tMin, tMax, dt, txIn, txOut, dtxExlude };
    };

    struct ToothBoundaryFourBitsets
    {
        MR::VertBitSet vbsFrontOut;
        MR::VertBitSet vbsFrontIn;
        MR::VertBitSet vbsBackOut;
        MR::VertBitSet vbsBackIn;
    };
    // For some specific FilteringParams, compute filtered ToothBoundaryFourBitsets
    const auto computeToothBoundaryFourBitsets =
        [&gingivaWithTeethMesh, &toothAreaBd, &arch, &dirOuter,
         &tx]( const FilteringParams& filteringValues ) -> ToothBoundaryFourBitsets
    {
        MR::VertBitSet vbsFrontOut( gingivaWithTeethMesh.topology.vertSize() );
        MR::VertBitSet vbsFrontIn( gingivaWithTeethMesh.topology.vertSize() );
        MR::VertBitSet vbsBackOut( gingivaWithTeethMesh.topology.vertSize() );
        MR::VertBitSet vbsBackIn( gingivaWithTeethMesh.topology.vertSize() );
        for ( const MR::VertId v : toothAreaBd )
        {
            const MR::Vector3f& pt = gingivaWithTeethMesh.points[v];
            const float tv = arch->getClosestPoint( pt );
            const float txv = MR::dot( dirOuter, pt );
            if ( filteringValues.tMax - filteringValues.dt < tv )
            {
                if ( txv > tx + filteringValues.dTxExclude )
                    vbsFrontOut.set( v );
                else if ( txv < tx - filteringValues.dTxExclude )
                    vbsFrontIn.set( v );
            }
            else if ( tv < filteringValues.tMin + filteringValues.dt )
            {
                if ( txv > tx + filteringValues.dTxExclude )
                    vbsBackOut.set( v );
                else if ( txv < tx - filteringValues.dTxExclude )
                    vbsBackIn.set( v );
            }
        }
        return { vbsFrontOut, vbsFrontIn, vbsBackOut, vbsBackIn };
    };

    // Iterate starting from strict FilteringParams going to more freedom
    // (Using lambda here is reasonable, because we catch previously defined lambdas,
    // who in turn catch passed params and previously computed values)
    const auto getFilteredToothBoundaryFourBitsets = [&computeFilteringParams,
                                                      &computeToothBoundaryFourBitsets]() -> ToothBoundaryFourBitsets
    {
        const float epsRelativeTStart = MLHelpers::getConfig<
            float,
            "technical.Trimline.ScallopedTrimlineBuildParams.ByGingivaTeethBoundaryBuildParams.epsRelativeTStart">();
        const float epsRelativeTxExcludeStart = MLHelpers::getConfig<
            float,
            "technical.Trimline.ScallopedTrimlineBuildParams.ByGingivaTeethBoundaryBuildParams.epsRelativeTxExcludeStart">();
        const int maxIteration = MLHelpers::getConfig<
            int, "technical.Trimline.ScallopedTrimlineBuildParams.ByGingivaTeethBoundaryBuildParams.maxIteration">();

        Logs::trace( "  epsRelativeTStart {}", epsRelativeTStart );
        Logs::trace( "  epsRelativeTxExcludeStart {}", epsRelativeTxExcludeStart );
        Logs::trace( "  maxIteration {}", maxIteration );

        for ( int iteration = 0; iteration < maxIteration; ++iteration )
        {
            const float epsRelativeT = epsRelativeTStart + 0.05f * float( iteration );
            const float epsRelativeTxExclude = epsRelativeTxExcludeStart - 0.05f * float( iteration );
            const FilteringParams filteringValues = computeFilteringParams( epsRelativeT, epsRelativeTxExclude );
            const ToothBoundaryFourBitsets filteredBitsets = computeToothBoundaryFourBitsets( filteringValues );

            bool allBitsetRelevant = true;
            allBitsetRelevant &= filteredBitsets.vbsBackOut.any();
            allBitsetRelevant &= filteredBitsets.vbsBackIn.any();
            allBitsetRelevant &= filteredBitsets.vbsFrontOut.any();
            allBitsetRelevant &= filteredBitsets.vbsFrontIn.any();
            if ( allBitsetRelevant || iteration == maxIteration - 1 )
            {
                return filteredBitsets;
            }
        }

        assert( false );
        return {};
    };

    const ToothBoundaryFourBitsets filteredBitsets = getFilteredToothBoundaryFourBitsets();

    const MR::VertId vOutBack = MR::findDirMax( -dirOuter, { gingivaWithTeethMesh, &filteredBitsets.vbsBackOut } );
    const MR::VertId vInBack = MR::findDirMax( dirOuter, { gingivaWithTeethMesh, &filteredBitsets.vbsBackIn } );
    const MR::VertId vOutFront = MR::findDirMax( -dirOuter, { gingivaWithTeethMesh, &filteredBitsets.vbsFrontOut } );
    const MR::VertId vInFront = MR::findDirMax( dirOuter, { gingivaWithTeethMesh, &filteredBitsets.vbsFrontIn } );
    const MR::VertId vFront = MR::findDirMax( -arch->tangentNorm( t ), { gingivaWithTeethMesh, &toothAreaBd } );
    const MR::VertId vBack = MR::findDirMax( arch->tangentNorm( t ), { gingivaWithTeethMesh, &toothAreaBd } );
    const auto [vOutMid, vInMid] = getMidVertByBuccalDir( gingivaWithTeethMesh, { c, toothBasis.y }, toothAreaBd );

    assert( vOutMid.valid() );
    assert( vInMid.valid() );

    return { vOutFront, vInFront, vOutMid, vInMid, vOutBack, vInBack, vFront, vBack };
}

// Util: here in one place it is possible to set/unset an assert or fatalError (good for dev), for intermediate points
void vertToPoint( std::vector<MR::Vector3f>& points, const MR::VertId v, const MR::VertCoords& verts )
{
    if ( v.valid() )
    {
        points.push_back( verts[v] );
    }
    else
    {
        Logs::error( "vertToPoint got invalid vert" );
        assert( false );
    }
}

std::optional<MR::Vector3f> vertToPoint( const MR::VertId v, const MR::VertCoords& verts )
{
    std::optional<MR::Vector3f> point;
    if ( v.valid() )
    {
        point = verts[v];
    }
    else
    {
        Logs::error( "vertToPoint got invalid vert" );
        assert( false );
    }

    return point;
}

// Util: here in one place it is possible to set/unset an assert or fatalError (good for dev), for artificial back
// points
void termVertToPoints(
    std::vector<MR::Vector3f>& points, const MR::VertCoords& verts, const MR::VertId v, const MR::Vector3f& occDir,
    const float backSidePointVerticalShift )
{
    if ( v.valid() )
    {
        const auto searchPoint = verts[v] + occDir * backSidePointVerticalShift;
        points.push_back( searchPoint );
    }
    else
    {
        Logs::error( "termVertToPoints got invalid vert." );
        assert( false );
    }
}

std::pair<std::vector<MR::Vector3f>, std::vector<MR::Vector3f>> computeFwdBwdDirections(
    const DentalContainer<std::shared_ptr<MR::Mesh>>& teeth, const DentalContainer<MR::Matrix3f>& teethBasis,
    const MR::Mesh& gingivaWithTeethMesh, const float backSidePointVerticalShift,
    const std::shared_ptr<IArchForm>& arch, const DentalContainer<MR::VertBitSet>& vbsTeethAreaBd )
{
    std::vector<MR::Vector3f> forwardDirectionPoints;
    std::vector<MR::Vector3f> backwardDirectionPoints;

    const auto& firstToothId = ( *teeth.begin() ).id();
    const auto& lastToothId = ( *teeth.rangeReversed().begin() ).id();

    for ( const auto& tooth : teeth )
    {
        const auto vertsTrimlineMarkup =
            computeToothBdVerts( gingivaWithTeethMesh, vbsTeethAreaBd[tooth.id()], arch, teethBasis[tooth.id()] );

        if ( tooth.id() != firstToothId )
        {
            vertToPoint( forwardDirectionPoints, vertsTrimlineMarkup.vBackOut, gingivaWithTeethMesh.points );
            vertToPoint( backwardDirectionPoints, vertsTrimlineMarkup.vBackIn, gingivaWithTeethMesh.points );
        }
        else
        {
            termVertToPoints(
                forwardDirectionPoints, gingivaWithTeethMesh.points, vertsTrimlineMarkup.vFront,
                teethBasis[tooth.id()].z, backSidePointVerticalShift );
        }

        vertToPoint( forwardDirectionPoints, vertsTrimlineMarkup.vMidOut, gingivaWithTeethMesh.points );
        vertToPoint( backwardDirectionPoints, vertsTrimlineMarkup.vMidIn, gingivaWithTeethMesh.points );

        if ( tooth.id() != lastToothId )
        {
            vertToPoint( forwardDirectionPoints, vertsTrimlineMarkup.vFrontOut, gingivaWithTeethMesh.points );
            vertToPoint( backwardDirectionPoints, vertsTrimlineMarkup.vFrontIn, gingivaWithTeethMesh.points );
        }
        else
        {
            termVertToPoints(
                backwardDirectionPoints, gingivaWithTeethMesh.points, vertsTrimlineMarkup.vBack,
                teethBasis[tooth.id()].z, backSidePointVerticalShift );
        }
    }

    return { forwardDirectionPoints, backwardDirectionPoints };
}

std::pair<std::vector<MR::Vector3f>, std::vector<MR::Vector3f>> computeFwdBwdDirectionsByDirs(
    const DentalContainer<std::shared_ptr<MR::Mesh>>& teeth, const DentalContainer<MR::Matrix3f>& teethBasis,
    const MR::Mesh& gingivaWithTeethMesh, const float backSidePointVerticalShift,
    const std::shared_ptr<IArchForm>& arch, const DentalContainer<MR::VertBitSet>& vbsTeethAreaBd )
{
    std::vector<MR::Vector3f> forwardDirectionPoints;
    std::vector<MR::Vector3f> backwardDirectionPoints;

    const auto& firstToothId = ( *teeth.begin() ).id();
    const auto& lastToothId = ( *teeth.rangeReversed().begin() ).id();
    for ( auto it = teeth.begin(); it != teeth.end(); ++it )
    {
        const MR::Vector3f center = GeometryUtils::getMassCenter( gingivaWithTeethMesh, &vbsTeethAreaBd[it.id()] );
        const float tCenter = arch->getClosestPoint( center );

        MR::Vector3f dirToNext;
        MR::Vector3f dirToPrev;
        if ( it.id() != firstToothId )
        {
            dirToPrev = -arch->tangentNorm( tCenter );

            const auto tidPrev = std::prev( it );
            const MR::Vector3f centerPrev =
                GeometryUtils::getMassCenter( gingivaWithTeethMesh, &vbsTeethAreaBd[tidPrev.id()] );
            dirToPrev = ( centerPrev - center ).normalized();
        }
        else
        {
            dirToPrev = -arch->tangentNorm( tCenter );
        }

        if ( it.id() != lastToothId )
        {
            dirToNext = arch->tangentNorm( tCenter );

            const auto tidNext = std::next( it );
            const MR::Vector3f centerNext =
                GeometryUtils::getMassCenter( gingivaWithTeethMesh, &vbsTeethAreaBd[tidNext.id()] );
            dirToNext = ( centerNext - center ).normalized();
        }
        else
        {
            dirToNext = arch->tangentNorm( tCenter );
        }

        const MR::Vector3f dirInArch = MR::cross( arch->getBasePlane().n, dirToNext - dirToPrev ).normalized();
        const MR::Vector3f bucDir = teethBasis[it.id()].y.normalized();
        // If angle between buccal dir and arch inner normal too large, some of these directions is hardly precise;
        // we better use arch normal direction here. If they are alignned well, we can use buccal direction as more
        // specific for a tooth
        const float cosMinLim = MLHelpers::getConfig<
            float,
            "technical.Trimline.ScallopedTrimlineBuildParams.ByGingivaTeethBoundaryBuildParams.directionsAlignmentCosineMinLim">();
        const float cosBucArchNorm = MR::dot( dirInArch, bucDir );
        const MR::Vector3f dirOutAve = cosBucArchNorm < cosMinLim ? -bucDir : -dirInArch;
        const MR::Vector3f dirInAve = -dirOutAve;

        // The more this coeff, the deeper points go into black triangles
        const float k = MLHelpers::getConfig<
            float,
            "technical.Trimline.ScallopedTrimlineBuildParams.ByGingivaTeethBoundaryBuildParams.alongArchPointsExtentionCoeff">();
        const ArchMeshUtils::FourDirsForTrimline fd = { dirToNext, dirToPrev, dirOutAve, dirInAve };
        const MR::MeshVertPart mvp = { gingivaWithTeethMesh, &vbsTeethAreaBd[it.id()] };
        const ArchMeshUtils::SixVertsForTrimline sv =
            ArchMeshUtils::computeSixVertsForTrimline( mvp, fd, arch->getBasePlane(), k );

        MR::VertBitSet vbsMidOut( gingivaWithTeethMesh.topology.vertSize() );
        MR::VertBitSet vbsMidIn( gingivaWithTeethMesh.topology.vertSize() );
        {
            const float dtEps = MLHelpers::getConfig<
                float,
                "technical.Trimline.ScallopedTrimlineBuildParams.ByGingivaTeethBoundaryBuildParams.midPointsFraction">();

            const float tMaxOut = arch->getClosestPoint( gingivaWithTeethMesh.points[sv.vOutFront] );
            const float tMaxIn = arch->getClosestPoint( gingivaWithTeethMesh.points[sv.vInFront] );
            const float tMinOut = arch->getClosestPoint( gingivaWithTeethMesh.points[sv.vOutBack] );
            const float tMinIn = arch->getClosestPoint( gingivaWithTeethMesh.points[sv.vInBack] );
            const float dtOut = ( tMaxOut - tMinOut ) * dtEps;
            const float dtIn = ( tMaxIn - tMinIn ) * dtEps;
            const float tx = MR::dot( center, dirOutAve );
            for ( const MR::VertId v : vbsTeethAreaBd[it.id()] )
            {
                const float tv = arch->getClosestPoint( gingivaWithTeethMesh.points[v] );
                const float txv = MR::dot( gingivaWithTeethMesh.points[v], dirOutAve );
                if ( txv > tx && tMinOut + dtOut < tv && tv < tMaxOut - dtOut )
                {
                    vbsMidOut.set( v );
                }
                else if ( txv < tx && tMinIn + dtIn < tv && tv < tMaxIn - dtIn )
                {
                    vbsMidIn.set( v );
                }
            }
        }
        assert( vbsMidOut.any() );
        assert( vbsMidIn.any() );
        const MR::VertId vOut = MR::findDirMax( dirOutAve, { gingivaWithTeethMesh, &vbsMidOut } );
        const MR::VertId vIn = MR::findDirMax( dirInAve, { gingivaWithTeethMesh, &vbsMidIn } );

        if ( it.id() != firstToothId )
        {
            vertToPoint( forwardDirectionPoints, sv.vOutBack, gingivaWithTeethMesh.points );
            vertToPoint( backwardDirectionPoints, sv.vInBack, gingivaWithTeethMesh.points );
        }
        else
        {
            termVertToPoints(
                forwardDirectionPoints, gingivaWithTeethMesh.points, sv.vBack, teethBasis[it.id()].z,
                backSidePointVerticalShift );
        }

        vertToPoint( forwardDirectionPoints, vOut, gingivaWithTeethMesh.points );
        vertToPoint( backwardDirectionPoints, vIn, gingivaWithTeethMesh.points );

        if ( it.id() != lastToothId )
        {
            vertToPoint( forwardDirectionPoints, sv.vOutFront, gingivaWithTeethMesh.points );
            vertToPoint( backwardDirectionPoints, sv.vInFront, gingivaWithTeethMesh.points );
        }
        else
        {
            termVertToPoints(
                backwardDirectionPoints, gingivaWithTeethMesh.points, sv.vFront, teethBasis[it.id()].z,
                backSidePointVerticalShift );
        }
    }

    return { forwardDirectionPoints, backwardDirectionPoints };
}

// Collect all points of a trimline into a closed contour.
// Trimline is ordered in a such way so teeth faces are on its left,
// i.e. cutMeshByContour( gingivaWithTeethMesh, trimline ) returns inner part of a trimline
MR::Expected<std::vector<MR::MeshTriPoint>> collectPoints(
    const MR::Mesh& gingivaWithTeethMesh, const MR::Contour3f& forwardDirectionPoints,
    const MR::Contour3f& backwardDirectionPoints, const MR::FaceBitSet& allowedRegion )
{
    if ( forwardDirectionPoints.empty() && backwardDirectionPoints.empty() )
        return MR::unexpected( "collectPoints: empty input" );

    std::vector<MR::MeshTriPoint> mtps;
    mtps.reserve( forwardDirectionPoints.size() + backwardDirectionPoints.size() + 1 );

    for ( auto it = forwardDirectionPoints.rbegin(); it != forwardDirectionPoints.rend(); ++it )
    {
        if ( const auto mtpRes = MR::findProjection( *it, MR::MeshPart{ gingivaWithTeethMesh, &allowedRegion } ) )
        {
            mtps.push_back( mtpRes.mtp( gingivaWithTeethMesh.topology ) );
        }
    }
    for ( auto it = backwardDirectionPoints.begin(); it != backwardDirectionPoints.end(); ++it )
    {
        if ( const auto mtpRes = MR::findProjection( *it, MR::MeshPart{ gingivaWithTeethMesh, &allowedRegion } ) )
        {
            mtps.push_back( mtpRes.mtp( gingivaWithTeethMesh.topology ) );
        }
    }

    if ( mtps.empty() )
    {
        // All projections failed (likely because allowedRegion is empty or all candidate points
        // are too far from the mesh). Returning an empty result without this guard would cause
        // mtps.front() below to be UB and downstream setTrimline() to crash on a sentinel MTP.
        return MR::unexpected( "collectPoints: every candidate point failed to project onto the mesh" );
    }

    mtps.push_back( mtps.front() );

    return mtps;
}

} // namespace

// Compute user-controlled points of a trimline for merged fillers
MR::Expected<std::vector<MR::MeshTriPoint>> makeMinimalTrimlineFeaturedByGingivaTeethBoundary(
    const DentalContainer<std::shared_ptr<MR::Mesh>>& teeth,
    const DentalContainer<MR::Matrix3f>& teethBasis, // x - mesial, y - buccal, z - occlusal,
    const MR::Mesh& gingivaWithTeethMesh, const float backSidePointVerticalShift,
    const POINT_COMPUTE_METHOD pointsComputeMethod, const DentalContainer<std::optional<MR::FaceBitSet>>& crownParts,
    const MR::FaceBitSet& allowedRegion, const std::optional<DentalContainer<MR::FaceBitSet>>& precalculatedTeethFaces )
{
    const std::shared_ptr<IArchForm> arch = computeBezierArchForTrimline( teeth );
    if ( !arch )
        return MR::unexpected( "Trimline: too few teeth to approximate the arch" );

    DentalContainer<MR::VertBitSet> vbsTeethAreaBd;
    if ( precalculatedTeethFaces.has_value() )
    {
        MR::VertBitSet allTeethVerts;
        for ( const auto& it : precalculatedTeethFaces.value() )
            allTeethVerts |= MR::getIncidentVerts( gingivaWithTeethMesh.topology, it );
        MR::VertBitSet allTeethVertsShrinked = allTeethVerts;
        MR::shrink( gingivaWithTeethMesh.topology, allTeethVertsShrinked, 1 );
        const MR::VertBitSet allTeethVertsBd = allTeethVerts - allTeethVertsShrinked;

        for ( const auto& it : precalculatedTeethFaces.value() )
        {
            vbsTeethAreaBd[it.id()] = allTeethVertsBd & MR::getIncidentVerts( gingivaWithTeethMesh.topology, it );
        }
    }
    else
    {
        // On gingiva with teeth, find verts which are on boundary of a gingiva and teeth only
        vbsTeethAreaBd = computeTeethAreaVertsByTeethDiff( teeth, gingivaWithTeethMesh, crownParts );
    }

    // Compute points of a trimline
    MR::Contour3f forwardDirectionPoints, backwardDirectionPoints;
    if ( pointsComputeMethod == POINT_COMPUTE_METHOD::BLACK_TRIANGLES )
    {
        std::tie( forwardDirectionPoints, backwardDirectionPoints ) = computeFwdBwdDirections(
            teeth, teethBasis, gingivaWithTeethMesh, backSidePointVerticalShift, arch, vbsTeethAreaBd );
    }
    else if ( pointsComputeMethod == POINT_COMPUTE_METHOD::DIRECTIONS )
    {
        std::tie( forwardDirectionPoints, backwardDirectionPoints ) = computeFwdBwdDirectionsByDirs(
            teeth, teethBasis, gingivaWithTeethMesh, backSidePointVerticalShift, arch, vbsTeethAreaBd );
    }
    assert( !forwardDirectionPoints.empty() );
    assert( !backwardDirectionPoints.empty() );

    // Collect computed points into properly ordered trimline
    const auto result =
        collectPoints( gingivaWithTeethMesh, forwardDirectionPoints, backwardDirectionPoints, allowedRegion );

    return result;
}

namespace // makeMinimalTrimlineFeaturedByTeeth
{

DentalContainer<MR::FaceBitSet> computeTeethFacesCrossingGingiva(
    const MR::Mesh& gingivaMesh, const MR::Mesh& gingivaWithTeethMesh,
    const DentalContainer<std::shared_ptr<MR::Mesh>>& teeth )
{
    const float signedDistanceThreshold = MLHelpers::getConfig<
        float,
        "technical.Trimline.ScallopedTrimlineBuildParams.ByGingivaTeethBoundaryBuildParams.vertsInsideGingivaWithTeethSignDistThreshold">();
    const float upDistLimitSq = MLHelpers::getConfig<
        float,
        "technical.Trimline.ScallopedTrimlineBuildParams.ByGingivaTeethBoundaryBuildParams.vertsInsideGingivaWithTeethUpDistLimitSq">();

    DentalContainer<MR::FaceBitSet> teethFacesCollidingGingiva;

    for ( const auto& t : teeth )
    {
        teethFacesCollidingGingiva[t.id()] = MR::findCollidingTriangleBitsets( **t, gingivaMesh ).first;

        // Filter out those faces which are gingivaWithTeeth i.e. are inside fillers
        MR::BitSetParallelForAll(
            teethFacesCollidingGingiva[t.id()],
            [&]( const MR::FaceId f )
            {
                const MR::Vector3f toothPoint = ( *t )->triCenter( f );
                const auto sdRes = MR::findSignedDistance( toothPoint, gingivaWithTeethMesh, upDistLimitSq );
                if ( !sdRes || sdRes->dist < signedDistanceThreshold )
                {
                    teethFacesCollidingGingiva[t.id()].set( f, false );
                }
            } );
    }

    return teethFacesCollidingGingiva;
}

std::pair<std::vector<MR::Vector3f>, std::vector<MR::Vector3f>> computeFwdBwdDirectionsByDirsOnTeeth(
    const DentalContainer<std::shared_ptr<MR::Mesh>>& teeth, const DentalContainer<MR::Matrix3f>& teethBasis,
    const MR::Mesh& gingivaWithTeethMesh, const float backSidePointVerticalShift,
    const std::shared_ptr<IArchForm>& arch, const DentalContainer<MR::VertBitSet>& vbsTeethAreaBd,
    const DentalContainer<MR::FaceBitSet> teethFacesCollidingGingiva )
{
    std::vector<MR::Vector3f> forwardDirectionPoints;
    std::vector<MR::Vector3f> backwardDirectionPoints;

    const auto& firstToothId = ( *teeth.begin() ).id();
    const auto& lastToothId = ( *teeth.rangeReversed().begin() ).id();
    for ( auto it = teeth.begin(); it != teeth.end(); ++it )
    {
        const MR::Vector3f center = GeometryUtils::getMassCenter( gingivaWithTeethMesh, &vbsTeethAreaBd[it.id()] );
        const float tCenter = arch->getClosestPoint( center );

        MR::Vector3f dirToNext;
        MR::Vector3f dirToPrev;
        if ( it.id() != firstToothId )
        {
            const auto tidPrev = std::prev( it );
            const MR::Vector3f centerPrev =
                GeometryUtils::getMassCenter( gingivaWithTeethMesh, &vbsTeethAreaBd[tidPrev.id()] );
            dirToPrev = ( centerPrev - center ).normalized();
        }
        else
        {
            dirToPrev = -arch->tangentNorm( tCenter );
        }

        if ( it.id() != lastToothId )
        {
            const auto tidNext = std::next( it );
            const MR::Vector3f centerNext =
                GeometryUtils::getMassCenter( gingivaWithTeethMesh, &vbsTeethAreaBd[tidNext.id()] );
            dirToNext = ( centerNext - center ).normalized();
        }
        else
        {
            dirToNext = arch->tangentNorm( tCenter );
        }

        const MR::Vector3f dirInArch = MR::cross( arch->getBasePlane().n, dirToNext - dirToPrev ).normalized();
        const MR::Vector3f bucDir = teethBasis[it.id()].y.normalized();
        // If angle between buccal dir and arch inner normal too large, some of these directions is hardly precise;
        // we better use arch normal direction here. If they are alignned well, we can use buccal direction as more
        // specific for a tooth
        const float cosMinLim = MLHelpers::getConfig<
            float,
            "technical.Trimline.ScallopedTrimlineBuildParams.ByGingivaTeethBoundaryBuildParams.directionsAlignmentCosineMinLim">();
        const float cosBucArchNorm = MR::dot( dirInArch, bucDir );
        const MR::Vector3f dirOutAve = cosBucArchNorm < cosMinLim ? -bucDir : -dirInArch;
        const MR::Vector3f dirInAve = -dirOutAve;

        // The more this coeff, the deeper points go into black triangles
        const float k = MLHelpers::getConfig<
            float,
            "technical.Trimline.ScallopedTrimlineBuildParams.ByGingivaTeethBoundaryBuildParams.alongArchPointsExtentionCoeff">();

        const ArchMeshUtils::FourDirsForTrimline fd = { dirToNext, dirToPrev, dirOutAve, dirInAve };

        const MR::VertBitSet teethVertsCollidingGingiva =
            MR::getIncidentVerts( ( **it )->topology, teethFacesCollidingGingiva[it.id()] );
        const MR::MeshVertPart mvp{ ***it, &teethVertsCollidingGingiva };
        const ArchMeshUtils::SixVertsForTrimline sv =
            ArchMeshUtils::computeSixVertsForTrimline( mvp, fd, arch->getBasePlane(), k );

        MR::FaceBitSet fbsMidOut( ( **it )->topology.faceSize() );
        MR::FaceBitSet fbsMidIn( ( **it )->topology.faceSize() );
        {
            const float dtEps = MLHelpers::getConfig<
                float,
                "technical.Trimline.ScallopedTrimlineBuildParams.ByGingivaTeethBoundaryBuildParams.midPointsFraction">();

            const float tMaxOut = arch->getClosestPoint( ( **it )->points[sv.vOutFront] );
            const float tMaxIn = arch->getClosestPoint( ( **it )->points[sv.vInFront] );
            const float tMinOut = arch->getClosestPoint( ( **it )->points[sv.vOutBack] );
            const float tMinIn = arch->getClosestPoint( ( **it )->points[sv.vInBack] );
            const float dtOut = ( tMaxOut - tMinOut ) * dtEps;
            const float dtIn = ( tMaxIn - tMinIn ) * dtEps;
            const float tx = MR::dot( center, dirOutAve );
            for ( const MR::FaceId f : teethFacesCollidingGingiva[it.id()] )
            {
                const MR::Vector3f pt = ( **it )->triCenter( f );
                const float tv = arch->getClosestPoint( pt );
                const float txv = MR::dot( pt, dirOutAve );
                if ( txv > tx && tMinOut + dtOut < tv && tv < tMaxOut - dtOut )
                {
                    fbsMidOut.set( f );
                }
                else if ( txv < tx && tMinIn + dtIn < tv && tv < tMaxIn - dtIn )
                {
                    fbsMidIn.set( f );
                }
            }
        }
        assert( fbsMidOut.any() );
        assert( fbsMidIn.any() );
        const MR::VertId vOut = MR::findDirMax( dirOutAve, { ***it, &fbsMidOut } );
        const MR::VertId vIn = MR::findDirMax( dirInAve, { ***it, &fbsMidIn } );

        if ( it.id() != firstToothId )
        {
            vertToPoint( forwardDirectionPoints, sv.vOutBack, ( **it )->points );
            vertToPoint( backwardDirectionPoints, sv.vInBack, ( **it )->points );
        }
        else
        {
            termVertToPoints(
                forwardDirectionPoints, ( **it )->points, sv.vBack, teethBasis[it.id()].z, backSidePointVerticalShift );
        }

        vertToPoint( forwardDirectionPoints, vOut, ( **it )->points );
        vertToPoint( backwardDirectionPoints, vIn, ( **it )->points );

        if ( it.id() != lastToothId )
        {
            vertToPoint( forwardDirectionPoints, sv.vOutFront, ( **it )->points );
            vertToPoint( backwardDirectionPoints, sv.vInFront, ( **it )->points );
        }
        else
        {
            termVertToPoints(
                backwardDirectionPoints, ( **it )->points, sv.vFront, teethBasis[it.id()].z,
                backSidePointVerticalShift );
        }
    }

    return { forwardDirectionPoints, backwardDirectionPoints };
}

} // namespace

MR::Expected<std::vector<MR::MeshTriPoint>> makeMinimalTrimlineFeaturedByTeeth(
    const DentalContainer<std::shared_ptr<MR::Mesh>>& teeth,
    const DentalContainer<MR::Matrix3f>& teethBasis, // x - mesial, y - buccal, z - occlusal,
    const MR::Mesh& gingivaMesh, const MR::Mesh& gingivaWithTeethMesh, const float backSidePointVerticalShift,
    const DentalContainer<std::optional<MR::FaceBitSet>>& crownParts, const MR::FaceBitSet& allowedRegion )
{
    const std::shared_ptr<IArchForm> arch = computeBezierArchForTrimline( teeth );
    if ( !arch )
        return MR::unexpected( "Trimline: too few teeth to approximate the arch" );

    // On gingiva with teeth, find verts which are on boundary of a gingiva and teeth only
    const DentalContainer<MR::VertBitSet> vbsTeethAreaBd =
        computeTeethAreaVertsByTeethDiff( teeth, gingivaWithTeethMesh, crownParts );

    // Compute teeth faces colliding gingiva which are not inside gingivaWithTeeth (and fillers)
    const DentalContainer<MR::FaceBitSet> teethFacesCollidingGingiva =
        computeTeethFacesCrossingGingiva( gingivaMesh, gingivaWithTeethMesh, teeth );

    MR::Contour3f forwardDirectionPoints, backwardDirectionPoints;
    {
        std::tie( forwardDirectionPoints, backwardDirectionPoints ) = computeFwdBwdDirectionsByDirsOnTeeth(
            teeth, teethBasis, gingivaWithTeethMesh, backSidePointVerticalShift, arch, vbsTeethAreaBd,
            teethFacesCollidingGingiva );
    }

    // Collect computed points into properly ordered trimline
    const auto result =
        collectPoints( gingivaWithTeethMesh, forwardDirectionPoints, backwardDirectionPoints, allowedRegion );

    return result;
}

// makeMinimalTrimlineFeaturedByMarkedPrintableModel utils
namespace
{

// Diagnostics for trimline outerOrthoNorm misalignment at the arch apex (FDI 11/21).
// Each helper guards its own extra computation behind a trace-level check; sanity warnings
// are computed cheaply from already-known values and emitted unconditionally.
void logTrimlineArchContext(
    const std::shared_ptr<IArchForm>& arch, const ToothID tid, const float t, const MR::Vector3f& center )
{
    if ( !Logs::isLevelEnabled( spdlog::level::trace ) )
        return;

    const MR::Vector3f curveAtT = ( *arch )( t );
    const MR::Vector3f offset = curveAtT - center;
    Logs::trace(
        "[Trimline][arch] fdi={} t={} center=({},{},{}) curveAtT=({},{},{}) "
        "offset=({},{},{}) |offset|={}",
        tid.fdi(), t, center.x, center.y, center.z, curveAtT.x, curveAtT.y, curveAtT.z, offset.x, offset.y, offset.z,
        offset.length() );
}

void logTrimlineMiddleDiagnostics(
    const ToothID tid, const MR::Vector3f& center, const MR::Vector3f& outDir, const MR::Vector3f& bucDir,
    const MR::Vector3f& occlDir, const std::size_t bdN, const std::size_t bdBucN, const std::size_t bdLinN,
    const MR::VertId vMiddleBuccal, const MR::VertId vMiddleLingual, const std::optional<MR::Vector3f>& buccalMiddle,
    const std::optional<MR::Vector3f>& lingualMiddle )
{
    const int fdi = tid.fdi();
    const bool traceEnabled = Logs::isLevelEnabled( spdlog::level::trace );

    if ( traceEnabled )
    {
        Logs::trace(
            "[Trimline][middle] fdi={} center=({},{},{}) outDir=({},{},{}) bucDir=({},{},{}) "
            "occlDir=({},{},{}) bdN={} bdBucN={} bdLinN={} vBuc={} vLin={}",
            fdi, center.x, center.y, center.z, outDir.x, outDir.y, outDir.z, bucDir.x, bucDir.y, bucDir.z, occlDir.x,
            occlDir.y, occlDir.z, bdN, bdBucN, bdLinN, (int)vMiddleBuccal, (int)vMiddleLingual );
    }

    if ( bdBucN == 0 )
        Logs::warn(
            "[Trimline][middle] fdi={} buccal filter is EMPTY (cosThr=0.9 vs +outDir) - "
            "outDir may be misaligned with tooth basis",
            fdi );
    if ( bdLinN == 0 )
        Logs::warn(
            "[Trimline][middle] fdi={} lingual filter is EMPTY (cosThr=0.9 vs -outDir) - "
            "outDir may be misaligned with tooth basis",
            fdi );

    if ( buccalMiddle && lingualMiddle )
    {
        const float bucDot = MR::dot( *buccalMiddle - center, bucDir );
        const float linDot = MR::dot( *lingualMiddle - center, bucDir );
        const float bucDotOut = MR::dot( *buccalMiddle - center, outDir );
        const float linDotOut = MR::dot( *lingualMiddle - center, outDir );
        if ( traceEnabled )
        {
            Logs::trace(
                "[Trimline][middle] fdi={} bucDot(bucDir)={} linDot(bucDir)={} "
                "bucDot(outDir)={} linDot(outDir)={} (expect lin<0<buc)",
                fdi, bucDot, linDot, bucDotOut, linDotOut );
        }
        if ( linDot > 0.f )
            Logs::warn( "[Trimline][middle] fdi={} LINGUAL middle on BUCCAL side (vs bucDir)! linDot={}", fdi, linDot );
        if ( bucDot < 0.f )
            Logs::warn( "[Trimline][middle] fdi={} BUCCAL middle on LINGUAL side (vs bucDir)! bucDot={}", fdi, bucDot );
        if ( linDotOut > 0.f )
            Logs::warn(
                "[Trimline][middle] fdi={} LINGUAL middle on OUT side of arch (vs outDir)! "
                "linDot(outDir)={}",
                fdi, linDotOut );
    }
}

void logTrimlineInterproximalDiagnostics(
    const ToothID tidCur, const ToothID tidNext, const MR::Vector3f& center, const MR::Vector3f& bucDir,
    const MR::Vector3f& outDir, const std::pair<MR::Vector3f, MR::Vector3f>* bucIp,
    const std::pair<MR::Vector3f, MR::Vector3f>* linIp )
{
    const int fdiCur = tidCur.fdi();
    const int fdiNext = tidNext.fdi();
    const bool traceEnabled = Logs::isLevelEnabled( spdlog::level::trace );

    if ( bucIp )
    {
        const float d1 = MR::dot( bucIp->first - center, bucDir );
        const float d2 = MR::dot( bucIp->second - center, bucDir );
        const float d1o = MR::dot( bucIp->first - center, outDir );
        const float d2o = MR::dot( bucIp->second - center, outDir );
        if ( traceEnabled )
        {
            Logs::trace(
                "[Trimline][ip] fdi={}->{} buc: p1=({},{},{}) p2=({},{},{}) "
                "d1(bucDir)={} d2(bucDir)={} d1(outDir)={} d2(outDir)={}",
                fdiCur, fdiNext, bucIp->first.x, bucIp->first.y, bucIp->first.z, bucIp->second.x, bucIp->second.y,
                bucIp->second.z, d1, d2, d1o, d2o );
        }
        if ( d1 < 0.f || d2 < 0.f )
            Logs::warn(
                "[Trimline][ip] fdi={}->{} BUCCAL interproximal on LINGUAL side! d1={} d2={}", fdiCur, fdiNext, d1,
                d2 );
    }
    if ( linIp )
    {
        const float d1 = MR::dot( linIp->first - center, bucDir );
        const float d2 = MR::dot( linIp->second - center, bucDir );
        const float d1o = MR::dot( linIp->first - center, outDir );
        const float d2o = MR::dot( linIp->second - center, outDir );
        if ( traceEnabled )
        {
            Logs::trace(
                "[Trimline][ip] fdi={}->{} lin: p1=({},{},{}) p2=({},{},{}) "
                "d1(bucDir)={} d2(bucDir)={} d1(outDir)={} d2(outDir)={}",
                fdiCur, fdiNext, linIp->first.x, linIp->first.y, linIp->first.z, linIp->second.x, linIp->second.y,
                linIp->second.z, d1, d2, d1o, d2o );
        }
        if ( d1 > 0.f || d2 > 0.f )
            Logs::warn(
                "[Trimline][ip] fdi={}->{} LINGUAL interproximal on BUCCAL side! d1={} d2={}", fdiCur, fdiNext, d1,
                d2 );
        if ( d1o > 0.f || d2o > 0.f )
            Logs::warn(
                "[Trimline][ip] fdi={}->{} LINGUAL interproximal on OUT side of arch! "
                "d1(outDir)={} d2(outDir)={}",
                fdiCur, fdiNext, d1o, d2o );
    }
}

DentalContainer<MR::VertBitSet> computeTeethAreasCleanBorders(
    const MR::Mesh& printableModelMesh, const DentalContainer<MR::FaceBitSet>& teethAreas )
{
    // (!) Here, we can get vertices on a top part of a tooth because of the bridge between teeth
    // occured after boolean operation (boolean affects bridged teeth)
    DentalContainer<MR::VertBitSet> teethAreasBorders;

    MR::FaceBitSet allTeethFaces;

    for ( const auto& it : teethAreas )
    {
        allTeethFaces |= it;

        const MR::VertBitSet vbsBig = MR::getIncidentVerts( printableModelMesh.topology, *it );
        MR::VertBitSet vbsSmall = vbsBig;
        MR::shrink( printableModelMesh.topology, vbsSmall );
        teethAreasBorders[it.id()] = vbsBig - vbsSmall;
    }

    // Gum vertices + gum/teeth border vertices (to exclude teeth inner vertices)
    const MR::FaceBitSet gingivaNonTeethFaces = printableModelMesh.topology.getValidFaces() - allTeethFaces;
    const MR::VertBitSet gingivaNonTeethVerts =
        MR::getIncidentVerts( printableModelMesh.topology, gingivaNonTeethFaces );

    for ( const auto& it : teethAreasBorders )
    {
        teethAreasBorders[it.id()] = teethAreasBorders[it.id()] & gingivaNonTeethVerts;
    }

    return teethAreasBorders;
}

// Build a BSpline arch from already-projected boundary centres (in DentalContainer iteration
// order) via the unified TeethArch::buildDualArchParams preprocessor.
std::shared_ptr<IArchForm> computeBSplineArchFromBoundaryCenters( const DentalContainer<MR::Vector3f>& centers )
{
    if ( centers.empty() )
        return {};
    const auto jawType = centers.begin().id().jawType();
    return createArch(
        ArchType::BSpline, TeethArch::buildDualArchParams( DataModel::getActiveJawPair(), jawType, centers ) );
}

// Verts a crown boundary gives up because a filler, not gingiva, is what it faces there.
MR::VertBitSet collectFillerVerts( const MR::Mesh& mesh, const MR::FaceBitSet& fillersFaces )
{
    MR::VertBitSet fillerVerts = MR::getIncidentVerts( mesh.topology, fillersFaces );
    Logs::debug( "[Trimline][fillers] {} faces, {} verts", fillersFaces.count(), fillerVerts.count() );
    return fillerVerts;
}

// Filter vertices of a bitset "vbs": remove those verts,
// which are too close (distance < drLimMin) to verts of "vbsTo" bitset
MR::VertBitSet filterByDistanceToBitset(
    const MR::VertBitSet& vbs, const MR::Mesh& mesh, const MR::VertBitSet& vbsTo, const float drLimMin )
{
    return vbs - GeometryUtils::findVertsCloseTo( mesh.points, vbs, mesh.points, vbsTo, drLimMin );
}

// Remove verts of "vbs" with too large angle between direction from center to them and direction "_dir"
// (ignoring component _compExclude, i.e. in-plane angle)
MR::VertBitSet filterByMaxAngle(
    const MR::VertBitSet& vbs, const MR::Mesh& mesh, const MR::Vector3f& _dir, const MR::Vector3f& center,
    const float cosineThreshold, const MR::Vector3f& _compExclude )
{
    MR::VertBitSet result = vbs;

    const MR::Vector3f cExN = _compExclude.normalized();
    const MR::Vector3f dir = ( _dir - MR::dot( _dir, cExN ) * cExN ).normalized();
    for ( const MR::VertId v : vbs )
    {
        const MR::Vector3f& pt = mesh.points[v];
        const MR::Vector3f _dirPt = ( pt - center ).normalized();
        const MR::Vector3f dirPt = ( _dirPt - MR::dot( _dirPt, cExN ) * cExN ).normalized();
        const float cosAngleAbs = MR::dot( dirPt, dir );
        if ( cosAngleAbs < cosineThreshold )
            result.set( v, false );
    }

    return result;
}

// mm^2: an in-plane direction shorter than a tenth of a millimetre is cancellation noise
constexpr float cMinInPlaneDirLengthSq = 0.01f;

// ByProjection ranks by distance*cos, so it favours far verts; ByAngle ignores distance
enum class VertRanking
{
    ByProjection,
    ByAngle
};

// For a direction "dir", find in a bitset "vbs" vertex
// best matching the direction to that vert from center, as chosen by "ranking"
// (ignoring component _compExclude, i.e. in-plane angle)
MR::VertId findClosestVertByAngle(
    const MR::VertBitSet& vbs, const MR::Mesh& mesh, const MR::Vector3f& _dir, const MR::Vector3f center,
    const MR::Vector3f& _normExlude, const VertRanking ranking = VertRanking::ByProjection )
{
    const MR::Vector3f cExN = _normExlude.normalized();
    const MR::Vector3f dir = ( _dir - MR::dot( _dir, cExN ) * cExN ).normalized();

    if ( vbs.none() )
    {
        Logs::warn( "findClosestVertByAngle: nothing left to search in, no vertex returned" );
        return {};
    }

    const auto angleWithDir = [&]( const MR::VertId v ) -> float
    {
        const MR::Vector3f& pt = mesh.points[v];
        const MR::Vector3f _dr = pt - center;
        const MR::Vector3f dr = _dr - MR::dot( _dr, cExN ) * cExN;
        if ( ranking == VertRanking::ByAngle )
        {
            // A vert on the center's own axis has no in-plane direction, only normalized noise.
            return dr.lengthSq() < cMinInPlaneDirLengthSq ? -1.f : MR::dot( dr.normalized(), dir );
        }
        return MR::dot( dr, dir );
    };
    return *std::ranges::max_element( vbs, {}, angleWithDir );
}

// Narrowest the anchor sector may get, so a small requested angle still admits real vertices.
constexpr float cMinAnchorSectorHalfAngle = 15.f * MR::PI_F / 180.f;

// Cosine bound of the sector a neighbour anchor is searched in, off the direction asked for.
float anchorSectorCosLim( const float requestedAngleRad, const float configuredCosLim )
{
    const float configuredHalfAngle = std::acos( std::clamp( configuredCosLim, -1.f, 1.f ) );
    // Any wider and the sector reaches back over the middle point, anchoring distal of it.
    const float notPastTheMiddle = std::min( configuredHalfAngle, requestedAngleRad );
    // Any narrower and a small requested angle leaves no margin vertex inside the sector.
    const float wideEnoughToHitMargin = std::max( notPastTheMiddle, cMinAnchorSectorHalfAngle );
    return std::cos( wideEnoughToHitMargin );
}

// Replacement anchor for a neighbour of a skipped tooth: the margin vertex sitting `angleRad`
// away from that neighbour's own middle point, rotated about the occlusal axis toward the gap the
// skipped tooth left. Found with the same helpers the middle and interproximal points use, so it
// behaves like the rest of the trimline rather than like a separate construction.
struct NeighbourAnchor
{
    MR::Vector3f point;
    float angleOffMiddle = 0.f; // as achieved, which the sector may cut short of the requested one
};

// Replacement anchors for the neighbours of a skipped tooth, indexed by the NEIGHBOUR:
// `incoming` faces the skipped tooth before it, `outgoing` the one after.
struct NeighbourAngleAnchors
{
    std::optional<MR::Vector3f> incoming;
    std::optional<MR::Vector3f> outgoing;
};

// What one traversal gives the anchoring: the middle points to measure from, and where results go.
struct NeighbourAnchorTraversal
{
    const DentalContainer<MR::Vector3f>& middlePoints;
    DentalContainer<NeighbourAngleAnchors>& anchors;
};

std::optional<NeighbourAnchor> findNeighbourAnchorByAngle(
    const MR::Mesh& pmMesh, const MR::VertBitSet& neighbourBd, const MR::Vector3f& neighbourCenter,
    const MR::Vector3f& middlePoint, const MR::Vector3f& skippedCenter, const MR::Vector3f& occDir,
    const float angleRad, const float cosLim )
{
    const MR::Vector3f middleDir = VectorUtils::normalComponentOfTo( middlePoint - neighbourCenter, occDir );
    const MR::Vector3f towardGap = VectorUtils::normalComponentOfTo( skippedCenter - neighbourCenter, occDir );
    if ( middleDir.lengthSq() < cMinInPlaneDirLengthSq || towardGap.lengthSq() < cMinInPlaneDirLengthSq )
        return {};

    const MR::Vector3f middleDirUnit = middleDir.normalized();
    const MR::Vector3f towardGapUnit = towardGap.normalized();
    const MR::Vector3f rotatedOneWay = MR::Matrix3f::rotation( occDir, angleRad ) * middleDirUnit;
    const MR::Vector3f rotatedOtherWay = MR::Matrix3f::rotation( occDir, -angleRad ) * middleDirUnit;
    // The occlusal axis points opposite ways on the two jaws and the neighbour can sit on either
    // side of the gap, so the sign is picked by which rotation ends up facing the gap.
    const MR::Vector3f targetDir = MR::dot( rotatedOneWay, towardGapUnit ) >= MR::dot( rotatedOtherWay, towardGapUnit )
        ? rotatedOneWay
        : rotatedOtherWay;

    // The side is bounded by the middle point, not by the arch normal, which a crowded front tilts.
    const MR::VertBitSet sideBd = filterByMaxAngle( neighbourBd, pmMesh, middleDirUnit, neighbourCenter, 0.f, occDir );
    const float sectorCosLim = anchorSectorCosLim( angleRad, cosLim );
    const MR::VertBitSet sectorBd =
        filterByMaxAngle( sideBd, pmMesh, targetDir, neighbourCenter, sectorCosLim, occDir );
    if ( sectorBd.none() )
        return {};

    const auto anchorPoint = vertToPoint(
        findClosestVertByAngle( sectorBd, pmMesh, targetDir, neighbourCenter, occDir, VertRanking::ByAngle ),
        pmMesh.points );
    if ( !anchorPoint )
        return {};

    const MR::Vector3f anchorDir = VectorUtils::normalComponentOfTo( *anchorPoint - neighbourCenter, occDir );
    return NeighbourAnchor{ *anchorPoint, MR::angle( anchorDir, middleDir ) };
}

// Anchors one neighbour of a skipped tooth for one traversal. A neighbour whose middle point on
// that side is missing has nothing to measure the angle from, and keeps the previous behaviour.
void applyNeighbourAngleAnchor(
    const MR::Mesh& pmMesh, const DentalContainer<MR::VertBitSet>& teethBds,
    const DentalContainer<MR::Vector3f>& teethBdsCenters, const MR::Vector3f& occDir, const float angleRad,
    const float cosLim, const ToothID skippedId, const ToothID neighbourId, const bool towardNext,
    const NeighbourAnchorTraversal& traversal )
{
    if ( !teethBdsCenters.index()[neighbourId] || !traversal.middlePoints.index()[neighbourId] )
        return;

    const auto anchor = findNeighbourAnchorByAngle(
        pmMesh, teethBds[neighbourId], teethBdsCenters[neighbourId], traversal.middlePoints[neighbourId],
        teethBdsCenters[skippedId], occDir, angleRad, cosLim );
    if ( !anchor )
    {
        // Leaving it out keeps the pre-feature behaviour for this gap, unlike an arbitrary point.
        Logs::warn(
            "[Trimline][angleAnchor] fdi={} skipped, no anchor within the sector on fdi={} -- left out",
            skippedId.fdi(), neighbourId.fdi() );
        return;
    }

    if ( towardNext )
        traversal.anchors[neighbourId].outgoing = anchor->point;
    else
        traversal.anchors[neighbourId].incoming = anchor->point;
    Logs::info(
        "[Trimline][angleAnchor] fdi={} skipped, fdi={} anchored {:.1f}deg off its middle, {:.1f}deg requested",
        skippedId.fdi(), neighbourId.fdi(), anchor->angleOffMiddle * 180.f / MR::PI_F, angleRad * 180.f / MR::PI_F );
}

} // namespace

// For a tooth, find vertices:
//           /\ direction to next tooth, arch coordinate increases
//           |
//           |
//         vFront            // only for last by arch tooth
//   vFrontOut  vFrontIn     // except last
// vMiddleOut    vMiddleIn   // for all teeth
//   vBackOut   vBackIn      // except first
//          vBack            // only for first by arch tooth
//           |
//           |
//           \/ direction to previoust tooth, arch coordinate decreases
MR::Expected<std::vector<MR::MeshTriPoint>> makeMinimalTrimlineFeaturedByMarkedPrintableModel(
    const MR::Mesh& pmMesh, const float backSidePointVerticalShift, const DentalContainer<MR::FaceBitSet>& teethAreas,
    const MR::FaceBitSet fillersFaces, const DentalContainer<MR::Matrix3f>& teethBasis,
    const MR::FaceBitSet& allowedRegion )
{
    const float drLimNeigh = MLHelpers::getConfig<
        float,
        "technical.Trimline.ScallopedTrimlineBuildParams.ByGingivaTeethBoundaryBuildParams.minDistanceToNeigh">();
    const float angleLimCoeff = MLHelpers::getConfig<
        float,
        "technical.Trimline.ScallopedTrimlineBuildParams.ByGingivaTeethBoundaryBuildParams.angleSectorThreshold">();
    const float cosLim = cos( MR::PI_F * angleLimCoeff );

    const MR::VertBitSet fillerVerts = collectFillerVerts( pmMesh, fillersFaces );

    const auto vbsTeethBds = computeTeethAreasCleanBorders( pmMesh, teethAreas );
    DentalContainer<MR::Vector3f> teethBdsCenters;
    for ( const auto& bd : vbsTeethBds )
    {
        const MR::Vector3f teethBdCenter = GeometryUtils::getMassCenter( pmMesh, &( *bd ) );
        teethBdsCenters[bd.id()] = teethBdCenter;
    }

    const auto arch = computeBSplineArchFromBoundaryCenters( teethBdsCenters );
    // Without an arch the whole build would run on a zero occlusal direction, i.e. on NaNs.
    if ( !arch )
        return MR::unexpected( "Trimline: too few teeth to approximate the arch" );

    const MR::Vector3f occDirGlob = arch->getBasePlane().n.normalized();
    for ( const auto& it : teethBdsCenters )
    {
        teethBdsCenters[it.id()] = arch->getBasePlane().project( teethBdsCenters[it.id()] );
    }

    std::vector<MR::Vector3f> forwardDirectionPoints;
    std::vector<MR::Vector3f> backwardDirectionPoints;

    const auto tidFirst = vbsTeethBds.index().firstId();
    const auto tidLast = vbsTeethBds.index().lastId();
    for ( auto it = vbsTeethBds.begin(); it != vbsTeethBds.end(); ++it )
    {
        const MR::Vector3f& center = arch->getBasePlane().project( teethBdsCenters[it.id()] );
        const float t = arch->getClosestPoint( center );
        logTrimlineArchContext( arch, it.id(), t, center );
        const MR::Vector3f outDir = arch->outerOrthoNorm( t );
        const MR::Vector3f tanDir = arch->tangentNorm( t );
        const MR::Line3f crossLine( center, outDir );
        const MR::Vector3f& _bucDir = teethBasis[it.id()].y.normalized();
        const MR::Vector3f bucDir = _bucDir - MR::dot( _bucDir, occDirGlob ) * occDirGlob;

        MR::VertBitSet vbsBd = *it - fillerVerts;
        if ( it.id() != tidFirst )
        {
            const auto prevId = std::prev( it ).id();
            const MR::VertBitSet& prevBd = vbsTeethBds[prevId];
            vbsBd = filterByDistanceToBitset( vbsBd, pmMesh, prevBd, drLimNeigh );
        }
        if ( it.id() != tidLast )
        {
            const auto nextId = std::next( it ).id();
            const MR::VertBitSet& nextBd = vbsTeethBds[nextId];
            vbsBd = filterByDistanceToBitset( vbsBd, pmMesh, nextBd, drLimNeigh );
        }

        MR::VertId vOut;
        MR::VertId vIn;
        MR::VertId vFront;
        MR::VertId vBack;
        MR::VertId vBackOut;
        MR::VertId vFrontOut;
        MR::VertId vBackIn;
        MR::VertId vFrontIn;

        // Outer Middle + Inner Middle
        {
            const MR::VertBitSet vbsBdOut = filterByMaxAngle( vbsBd, pmMesh, outDir, center, 0.9f, occDirGlob );
            const MR::VertBitSet vbsBdIn = filterByMaxAngle( vbsBd, pmMesh, -outDir, center, 0.9f, occDirGlob );
            vOut = findClosestVertByAngle( vbsBdOut, pmMesh, bucDir, center, occDirGlob );
            // Lingual subset lives in the -outDir hemisphere; its mesiodistal centre is the vertex
            // maximally aligned with -bucDir (into the tongue), not bucDir (toward the cheek).
            vIn = findClosestVertByAngle( vbsBdIn, pmMesh, -bucDir, center, occDirGlob );
        }

        MR::VertBitSet vbsBack;
        MR::VertBitSet vbsFront;
        // Outer Front + Outer Back
        {
            if ( it.id() != tidFirst )
            {
                const auto prevId = std::prev( it ).id();
                const MR::Vector3f& prevCenter = arch->getBasePlane().project( teethBdsCenters[prevId] );
                const MR::Vector3f prevDir = ( prevCenter - center ).normalized();
                vbsBack = filterByMaxAngle( vbsBd, pmMesh, prevDir, center, 0.f, occDirGlob );
                const MR::Vector3f dirOutBack = -MR::cross( occDirGlob, prevDir );
                const MR::VertBitSet vbsBackOut =
                    filterByMaxAngle( vbsBack, pmMesh, dirOutBack, center, cosLim, occDirGlob );
                vBackOut = findClosestVertByAngle( vbsBackOut, pmMesh, prevDir, center, occDirGlob );
            }
            if ( it.id() != tidLast )
            {
                const auto nextId = std::next( it ).id();
                const MR::Vector3f& nextCenter = arch->getBasePlane().project( teethBdsCenters[nextId] );
                const MR::Vector3f nextDir = ( nextCenter - center ).normalized();
                vbsFront = filterByMaxAngle( vbsBd, pmMesh, nextDir, center, 0.f, occDirGlob );
                const MR::Vector3f dirOutFront = MR::cross( occDirGlob, nextDir );
                const MR::VertBitSet vbsFrontOut =
                    filterByMaxAngle( vbsFront, pmMesh, dirOutFront, center, cosLim, occDirGlob );
                vFrontOut = findClosestVertByAngle( vbsFrontOut, pmMesh, nextDir, center, occDirGlob );
            }
        }

        // Back + Front
        {
            if ( it.id() == tidFirst )
            {
                vBack = findClosestVertByAngle( *it, pmMesh, -tanDir, center, occDirGlob );
            }
            if ( it.id() == tidLast )
            {
                vFront = findClosestVertByAngle( *it, pmMesh, tanDir, center, occDirGlob );
            }
        }

        // Inner Front + Inner Back
        {
            if ( it.id() != tidFirst )
            {
                const auto prevId = std::prev( it ).id();
                const MR::Vector3f& prevCenter = arch->getBasePlane().project( teethBdsCenters[prevId] );
                const MR::Vector3f prevDir = ( prevCenter - center ).normalized();
                const MR::Vector3f dirInBack = MR::cross( occDirGlob, prevDir );
                assert( vbsBack.any() );
                const MR::VertBitSet vbsBackIn =
                    filterByMaxAngle( vbsBack, pmMesh, dirInBack, center, cosLim, occDirGlob );
                vBackIn = findClosestVertByAngle( vbsBackIn, pmMesh, prevDir, center, occDirGlob );
            }
            if ( it.id() != tidLast )
            {
                const auto nextId = std::next( it ).id();
                const MR::Vector3f& nextCenter = arch->getBasePlane().project( teethBdsCenters[nextId] );
                const MR::Vector3f nextDir = ( nextCenter - center ).normalized();
                const MR::Vector3f dirInFront = -MR::cross( occDirGlob, nextDir );
                assert( vbsFront.any() );
                const MR::VertBitSet vbsFrontIn =
                    filterByMaxAngle( vbsFront, pmMesh, dirInFront, center, cosLim, occDirGlob );
                vFrontIn = findClosestVertByAngle( vbsFrontIn, pmMesh, nextDir, center, occDirGlob );
            }
        }

        // Append points by found (valid only) vertices
        {
            if ( it.id() != tidFirst )
            {
                vertToPoint( forwardDirectionPoints, vBackOut, pmMesh.points );
                vertToPoint( backwardDirectionPoints, vBackIn, pmMesh.points );
            }
            else
            {
                termVertToPoints(
                    forwardDirectionPoints, pmMesh.points, vBack, teethBasis[it.id()].z, backSidePointVerticalShift );
            }

            vertToPoint( forwardDirectionPoints, vOut, pmMesh.points );
            vertToPoint( backwardDirectionPoints, vIn, pmMesh.points );

            if ( it.id() != tidLast )
            {
                vertToPoint( forwardDirectionPoints, vFrontOut, pmMesh.points );
                vertToPoint( backwardDirectionPoints, vFrontIn, pmMesh.points );
            }
            else
            {
                termVertToPoints(
                    backwardDirectionPoints, pmMesh.points, vFront, teethBasis[it.id()].z, backSidePointVerticalShift );
            }
        }
    }

    // Collect computed points into properly ordered trimline
    const auto result = collectPoints( pmMesh, forwardDirectionPoints, backwardDirectionPoints, allowedRegion );
    return result;
}

MR::Expected<std::vector<MR::MeshTriPoint>> makeParametrisedScallopedTrimline(
    const MR::Mesh& pmMesh, const float backSidePointVerticalShift, const DentalContainer<MR::FaceBitSet>& teethAreas,
    const MR::FaceBitSet& fillersFaces, const DentalContainer<MR::Matrix3f>& teethBasis,
    const DataModel::ScallopedTrimlineParams& trimlineParams, const MR::FaceBitSet& allowedRegion )
{
    const float drLimNeigh = MLHelpers::getConfig<
        float,
        "technical.Trimline.ScallopedTrimlineBuildParams.ByGingivaTeethBoundaryBuildParams.minDistanceToNeigh">();
    const float angleLimCoeff = MLHelpers::getConfig<
        float,
        "technical.Trimline.ScallopedTrimlineBuildParams.ByGingivaTeethBoundaryBuildParams.angleSectorThreshold">();
    const float cosLim = cos( MR::PI_F * angleLimCoeff );

    const MR::VertBitSet fillerVerts = collectFillerVerts( pmMesh, fillersFaces );

    const auto vbsTeethBds = computeTeethAreasCleanBorders( pmMesh, teethAreas );
    DentalContainer<MR::Vector3f> teethBdsCenters;
    for ( const auto& bd : vbsTeethBds )
    {
        const MR::Vector3f teethBdCenter = GeometryUtils::getMassCenter( pmMesh, &( *bd ) );
        teethBdsCenters[bd.id()] = teethBdCenter;
    }

    const auto arch = computeBSplineArchFromBoundaryCenters( teethBdsCenters );
    // Without an arch the whole build would run on a zero occlusal direction, i.e. on NaNs.
    if ( !arch )
        return MR::unexpected( "Trimline: too few teeth to approximate the arch" );

    const MR::Vector3f occDirGlob = arch->getBasePlane().n.normalized();
    for ( const auto& it : teethBdsCenters )
    {
        teethBdsCenters[it.id()] = arch->getBasePlane().project( teethBdsCenters[it.id()] );
    }

    std::vector<MR::Vector3f> forwardDirectionPoints;
    std::vector<MR::Vector3f> backwardDirectionPoints;

    const auto tidFirst = vbsTeethBds.index().firstId();
    const auto tidLast = vbsTeethBds.index().lastId();

    DentalContainer<MR::VertBitSet> vbsTeethBdsFiltered;
    for ( auto it = vbsTeethBds.begin(); it != vbsTeethBds.end(); ++it )
    {
        const ToothID tid = it.id();
        MR::VertBitSet vbsBd = *it - fillerVerts;

        if ( tid != tidFirst )
        {
            const auto prevId = std::prev( it ).id();
            const MR::VertBitSet& prevBd = vbsTeethBds[prevId];
            vbsBd = filterByDistanceToBitset( vbsBd, pmMesh, prevBd, drLimNeigh );
        }
        if ( tid != tidLast )
        {
            const auto nextId = std::next( it ).id();
            const MR::VertBitSet& nextBd = vbsTeethBds[nextId];
            vbsBd = filterByDistanceToBitset( vbsBd, pmMesh, nextBd, drLimNeigh );
        }

        vbsTeethBdsFiltered[tid] = vbsBd;
    }

    const auto& crowdingDetection = trimlineParams.crowdingDetection;
    const auto& crowdingTrimline = trimlineParams.crowdingTrimline;

    // compute middle points (buccal and lingual)
    DentalContainer<MR::Vector3f> buccalMiddlePoints;
    DentalContainer<MR::Vector3f> lingualMiddlePoints;
    // Before the occlusal shift below, whose in-plane part can turn a tilted tooth's point over.
    DentalContainer<MR::Vector3f> buccalMiddlePointsPreShift;
    DentalContainer<MR::Vector3f> lingualMiddlePointsPreShift;
    DentalContainer<MR::Vector3f> outDirByTid;
    for ( auto it = vbsTeethBdsFiltered.begin(); it != vbsTeethBdsFiltered.end(); ++it )
    {
        const ToothID tid = it.id();
        const MR::Vector3f& center = arch->getBasePlane().project( teethBdsCenters[tid] );
        const float t = arch->getClosestPoint( center );
        logTrimlineArchContext( arch, tid, t, center );
        const MR::Vector3f outDir = arch->outerOrthoNorm( t );
        const MR::Vector3f _bucDir = teethBasis[tid].y.normalized();
        const MR::Vector3f bucDir = _bucDir - MR::dot( _bucDir, occDirGlob ) * occDirGlob;
        const MR::Vector3f _occlDir = teethBasis[tid].z.normalized();

        outDirByTid[tid] = outDir;
        const MR::Line3f crossLine( center, outDir );

        MR::VertBitSet vbsBd = *it;

        MR::VertId vMiddleBuccal;
        MR::VertId vMiddleLingual;

        std::optional<MR::Vector3f> buccalMiddlePoint;
        std::optional<MR::Vector3f> lingualMiddlePoint;

        const MR::VertBitSet vbsBdBuccal = filterByMaxAngle( vbsBd, pmMesh, outDir, center, 0.9f, occDirGlob );
        const MR::VertBitSet vbsBdLingual = filterByMaxAngle( vbsBd, pmMesh, -outDir, center, 0.9f, occDirGlob );
        vMiddleBuccal = findClosestVertByAngle( vbsBdBuccal, pmMesh, bucDir, center, occDirGlob );
        // Lingual subset lives in the -outDir hemisphere; its mesiodistal centre is the vertex
        // maximally aligned with -bucDir (into the tongue), not bucDir (toward the cheek).
        vMiddleLingual = findClosestVertByAngle( vbsBdLingual, pmMesh, -bucDir, center, occDirGlob );

        buccalMiddlePoint = vertToPoint( vMiddleBuccal, pmMesh.points );
        lingualMiddlePoint = vertToPoint( vMiddleLingual, pmMesh.points );

        const MR::Vector3f topOcclusalPoint = GeometryUtils::getTopPoint( occDirGlob, { pmMesh, &teethAreas[tid] } );

        if ( buccalMiddlePoint.has_value() )
        {
            MR::Vector3f dirAlongOcclusal =
                VectorUtils::alongComponentOfTo( topOcclusalPoint - buccalMiddlePoint.value(), _occlDir );

            float offset = 0.f;
            if ( trimlineParams.toothMiddleOffsetsBuccal.index()[tid] )
            {
                offset = trimlineParams.toothMiddleOffsetsBuccal[tid];
                const float toothHeight = dirAlongOcclusal.length();
                offset = std::clamp( offset, -toothHeight, toothHeight );
            }

            buccalMiddlePointsPreShift[tid] = buccalMiddlePoint.value();
            buccalMiddlePoint = buccalMiddlePoint.value() + dirAlongOcclusal.normalized() * offset;
            buccalMiddlePoints[tid] = buccalMiddlePoint.value();
        }

        if ( lingualMiddlePoint.has_value() )
        {
            MR::Vector3f dirAlongOcclusal =
                VectorUtils::alongComponentOfTo( topOcclusalPoint - lingualMiddlePoint.value(), _occlDir );

            float offset = 0.f;
            if ( trimlineParams.toothMiddleOffsetsLingual.index()[tid] )
            {
                offset = trimlineParams.toothMiddleOffsetsLingual[tid];
                const float toothHeight = dirAlongOcclusal.length();
                offset = std::clamp( offset, -toothHeight, toothHeight );
            }

            lingualMiddlePointsPreShift[tid] = lingualMiddlePoint.value();
            lingualMiddlePoint = lingualMiddlePoint.value() + dirAlongOcclusal.normalized() * offset;
            lingualMiddlePoints[tid] = lingualMiddlePoint.value();
        }

        logTrimlineMiddleDiagnostics(
            tid, center, outDir, bucDir, _occlDir, vbsBd.count(), vbsBdBuccal.count(), vbsBdLingual.count(),
            vMiddleBuccal, vMiddleLingual,
            buccalMiddlePoints.index()[tid] ? std::optional<MR::Vector3f>{ buccalMiddlePoints[tid] } : std::nullopt,
            lingualMiddlePoints.index()[tid] ? std::optional<MR::Vector3f>{ lingualMiddlePoints[tid] } : std::nullopt );
    }

    // Crowding-cases support: two triggers, OR-combined per side -- (a) a missing middle vertex,
    // which leaves the path nothing to anchor to, and (b) the shared angle-based protrusion test.
    DentalBitset skipBuccal;
    DentalBitset skipLingual;

    // (a) data-integrity skip. Gated by the same switch as (b): a skipped side also drops the
    // tooth's interproximal points and the neighbours' anchors across it, so with the feature off
    // a missing middle has to behave as it did before -- that point simply not being emitted.
    if ( crowdingTrimline.skipProtrudingTeeth )
    {
        for ( auto it = vbsTeethBdsFiltered.begin(); it != vbsTeethBdsFiltered.end(); ++it )
        {
            const ToothID tid = it.id();
            if ( !buccalMiddlePoints.index()[tid] )
            {
                skipBuccal.insert( tid );
                Logs::info( "[Trimline][skip] fdi={} buccal middle missing -> auto-skip", tid.fdi() );
            }
            if ( !lingualMiddlePoints.index()[tid] )
            {
                skipLingual.insert( tid );
                Logs::info( "[Trimline][skip] fdi={} lingual middle missing -> auto-skip", tid.fdi() );
            }
        }
    }

    // (b) fed with boundary CENTERS, not the buccal/lingual middles: a center survives when one
    // side's middle was auto-skipped by (a), so the tooth still gets a usable protrusion angle.
    if ( crowdingTrimline.skipProtrudingTeeth )
    {
        std::vector<ToothID> teethOrder;
        std::vector<SI::ToothCrowdingInput> crowdingInputs;
        for ( auto it = vbsTeethBdsFiltered.begin(); it != vbsTeethBdsFiltered.end(); ++it )
        {
            const ToothID tid = it.id();
            teethOrder.push_back( tid );
            SI::ToothCrowdingInput& input = crowdingInputs.emplace_back();
            input.label = tid.fdi();
            // already projected onto the arch base plane, whose normal is the occlusal direction
            if ( teethBdsCenters.index()[tid] )
                input.center = teethBdsCenters[tid];
            if ( outDirByTid.index()[tid] )
                input.outwardDir = outDirByTid[tid];
        }

        const auto results = SI::detectCrowdedToothSides( crowdingInputs, crowdingDetection, "Trimline][crowding" );

        for ( size_t i = 0; i < results.size(); ++i )
        {
            const ToothID tid = teethOrder[i];
            const SI::ToothCrowdingResult& result = results[i];
            // the detector logs the per-tooth angles itself
            if ( result.status != SI::CrowdingStatus::Evaluated )
                continue;

            if ( result.skipBuccal && !skipBuccal[tid] )
            {
                skipBuccal.insert( tid );
                Logs::info( "[Trimline][skip] fdi={} buccal middle skipped (protrusion test)", tid.fdi() );
            }
            if ( result.skipLingual && !skipLingual[tid] )
            {
                skipLingual.insert( tid );
                Logs::info( "[Trimline][skip] fdi={} lingual middle skipped (protrusion test)", tid.fdi() );
            }
        }
    }

    DentalContainer<NeighbourAngleAnchors> angleAnchorsBuccal;
    DentalContainer<NeighbourAngleAnchors> angleAnchorsLingual;
    if ( crowdingTrimline.skipProtrudingTeeth && crowdingTrimline.anchorNeighbourIpByAngle )
    {
        const float anchorAngle = crowdingTrimline.neighbourAnchorAngle;
        for ( auto it = vbsTeethBdsFiltered.begin(); it != vbsTeethBdsFiltered.end(); ++it )
        {
            const ToothID tid = it.id();
            if ( tid == tidFirst || tid == tidLast )
                continue;
            if ( !skipBuccal[tid] && !skipLingual[tid] )
                continue;
            if ( !teethBdsCenters.index()[tid] )
                continue;

            const ToothID prevId = std::prev( it ).id();
            const ToothID nextId = std::next( it ).id();

            if ( skipBuccal[tid] )
            {
                const NeighbourAnchorTraversal buccal{ buccalMiddlePointsPreShift, angleAnchorsBuccal };
                applyNeighbourAngleAnchor(
                    pmMesh, vbsTeethBdsFiltered, teethBdsCenters, occDirGlob, anchorAngle, cosLim, tid, prevId, true,
                    buccal );
                applyNeighbourAngleAnchor(
                    pmMesh, vbsTeethBdsFiltered, teethBdsCenters, occDirGlob, anchorAngle, cosLim, tid, nextId, false,
                    buccal );
            }
            if ( skipLingual[tid] )
            {
                const NeighbourAnchorTraversal lingual{ lingualMiddlePointsPreShift, angleAnchorsLingual };
                applyNeighbourAngleAnchor(
                    pmMesh, vbsTeethBdsFiltered, teethBdsCenters, occDirGlob, anchorAngle, cosLim, tid, prevId, true,
                    lingual );
                applyNeighbourAngleAnchor(
                    pmMesh, vbsTeethBdsFiltered, teethBdsCenters, occDirGlob, anchorAngle, cosLim, tid, nextId, false,
                    lingual );
            }
        }
    }

    // compute interproximal points
    DentalContainer<std::pair<MR::Vector3f, MR::Vector3f>> buccalInterproximalPoints;
    DentalContainer<std::pair<MR::Vector3f, MR::Vector3f>> lingualInterproximalPoints;
    for ( auto it = vbsTeethBdsFiltered.begin(); it != vbsTeethBdsFiltered.end(); ++it )
    {
        const ToothID tid = it.id();
        const MR::Vector3f& center = arch->getBasePlane().project( teethBdsCenters[tid] );

        if ( tid != tidLast )
        {
            const ToothID nextId = std::next( it ).id();
            MR::VertBitSet vbsBd = *it;
            MR::VertBitSet nextVbsBd = *std::next( it );

            std::optional<float> maybeIpBuccalOffset = trimlineParams.interproximalOffsetsBuccal.index()[tid]
                ? trimlineParams.interproximalOffsetsBuccal[tid]
                : std::nullopt;
            if ( maybeIpBuccalOffset.has_value() )
            {
                if ( buccalMiddlePoints.index()[tid] && buccalMiddlePoints.index()[nextId] )
                {
                    MR::Vector3f p1 = buccalMiddlePoints[tid];
                    MR::Vector3f p2 = buccalMiddlePoints[nextId];
                    p1 += occDirGlob * maybeIpBuccalOffset.value();
                    p2 += occDirGlob * maybeIpBuccalOffset.value();

                    auto [point1, point2] = placePointsAlongSurfacePath( pmMesh, p1, p2, allowedRegion );
                    buccalInterproximalPoints[tid] = std::make_pair( point1, point2 );
                }
            }
            else
            {
                // compute the same way as in makeMinimalTrimlineFeaturedByMarkedPrintableModel
                MR::VertBitSet vbsBack;
                MR::VertBitSet vbsFront;

                MR::VertId vFirstPoint;
                MR::VertId vSecondPoint;

                const MR::Vector3f& nextCenter = arch->getBasePlane().project( teethBdsCenters[nextId] );
                const MR::Vector3f nextDir = ( nextCenter - center ).normalized();
                const MR::Vector3f dirOutFront = MR::cross( occDirGlob, nextDir );

                {
                    vbsFront = filterByMaxAngle( vbsBd, pmMesh, nextDir, center, 0.f, occDirGlob );
                    const MR::VertBitSet vbsFrontOut =
                        filterByMaxAngle( vbsFront, pmMesh, dirOutFront, center, cosLim, occDirGlob );
                    vFirstPoint = findClosestVertByAngle( vbsFrontOut, pmMesh, nextDir, center, occDirGlob );
                }

                {
                    vbsFront = filterByMaxAngle( nextVbsBd, pmMesh, -nextDir, nextCenter, 0.f, occDirGlob );
                    const MR::VertBitSet vbsFrontOut =
                        filterByMaxAngle( vbsFront, pmMesh, dirOutFront, nextCenter, cosLim, occDirGlob );
                    vSecondPoint = findClosestVertByAngle( vbsFrontOut, pmMesh, -nextDir, nextCenter, occDirGlob );
                }

                // Only commit the buccal interproximal pair when both endpoint vertices are valid;
                // otherwise leave the slot empty (storing a (0,0,0) sentinel pollutes the trimline).
                const auto pt1 = vertToPoint( vFirstPoint, pmMesh.points );
                const auto pt2 = vertToPoint( vSecondPoint, pmMesh.points );
                if ( pt1 && pt2 )
                    buccalInterproximalPoints[tid] = std::make_pair( *pt1, *pt2 );
            }

            std::optional<float> maybeIpLingualOffset = trimlineParams.interproximalOffsetsLingual.index()[tid]
                ? trimlineParams.interproximalOffsetsLingual[tid]
                : std::nullopt;
            if ( maybeIpLingualOffset.has_value() )
            {
                if ( lingualMiddlePoints.index()[tid] && lingualMiddlePoints.index()[nextId] )
                {
                    MR::Vector3f p1 = lingualMiddlePoints[tid];
                    MR::Vector3f p2 = lingualMiddlePoints[nextId];
                    p1 += occDirGlob * maybeIpLingualOffset.value();
                    p2 += occDirGlob * maybeIpLingualOffset.value();

                    auto [point1, point2] = placePointsAlongSurfacePath( pmMesh, p1, p2, allowedRegion );
                    lingualInterproximalPoints[tid] = std::make_pair( point1, point2 );
                }
            }
            else
            {
                // compute the same way as in makeMinimalTrimlineFeaturedByMarkedPrintableModel
                MR::VertBitSet vbsBack;
                MR::VertBitSet vbsFront;

                MR::VertId vFirstPoint;
                MR::VertId vSecondPoint;

                const MR::Vector3f& nextCenter = arch->getBasePlane().project( teethBdsCenters[nextId] );
                const MR::Vector3f nextDir = ( nextCenter - center ).normalized();
                const MR::Vector3f dirOutFront = -MR::cross( occDirGlob, nextDir );

                {
                    vbsFront = filterByMaxAngle( vbsBd, pmMesh, nextDir, center, 0.f, occDirGlob );
                    const MR::VertBitSet vbsFrontOut =
                        filterByMaxAngle( vbsFront, pmMesh, dirOutFront, center, cosLim, occDirGlob );
                    vFirstPoint = findClosestVertByAngle( vbsFrontOut, pmMesh, nextDir, center, occDirGlob );
                }

                {
                    vbsFront = filterByMaxAngle( nextVbsBd, pmMesh, -nextDir, nextCenter, 0.f, occDirGlob );
                    const MR::VertBitSet vbsFrontOut =
                        filterByMaxAngle( vbsFront, pmMesh, dirOutFront, nextCenter, cosLim, occDirGlob );
                    vSecondPoint = findClosestVertByAngle( vbsFrontOut, pmMesh, -nextDir, nextCenter, occDirGlob );
                }

                // Only commit the lingual interproximal pair when both endpoint vertices are valid;
                // otherwise leave the slot empty (storing a (0,0,0) sentinel pollutes the trimline).
                const auto pt1 = vertToPoint( vFirstPoint, pmMesh.points );
                const auto pt2 = vertToPoint( vSecondPoint, pmMesh.points );
                if ( pt1 && pt2 )
                    lingualInterproximalPoints[tid] = std::make_pair( *pt1, *pt2 );
            }
        }

        const float t = arch->getClosestPoint( center );
        const MR::Vector3f outDir = arch->outerOrthoNorm( t );
        const MR::Vector3f tanDir = arch->tangentNorm( t );
        const MR::Line3f crossLine( center, outDir );
        const MR::Vector3f _bucDir = teethBasis[tid].y.normalized();
        const MR::Vector3f bucDir = _bucDir - MR::dot( _bucDir, occDirGlob ) * occDirGlob;

        if ( tid != tidLast )
        {
            const ToothID nextId = std::next( it ).id();
            logTrimlineInterproximalDiagnostics(
                tid, nextId, center, bucDir, outDir,
                buccalInterproximalPoints.index()[tid] ? &buccalInterproximalPoints[tid] : nullptr,
                lingualInterproximalPoints.index()[tid] ? &lingualInterproximalPoints[tid] : nullptr );
        }

        // Back + Front for edge teeth
        MR::VertId vFront;
        MR::VertId vBack;
        {
            if ( tid == tidFirst )
            {
                vBack = findClosestVertByAngle( *it, pmMesh, -tanDir, center, occDirGlob );
            }
            if ( tid == tidLast )
            {
                vFront = findClosestVertByAngle( *it, pmMesh, tanDir, center, occDirGlob );
            }
        }

        // Append found points in right order. Skip middle/IP contributions for teeth flagged
        // as strongly protruding (crowding-cases support).
        {
            const bool dropBuc = skipBuccal[tid];
            const bool dropLin = skipLingual[tid];
            // When preserveIpAcrossSkippedTooth is on, an IP anchored at THIS tooth survives even
            // if the OTHER endpoint tooth is skipped (the IP point itself sits ~1/3 of the way
            // toward the skipped tooth and is still on the gingival contour around our tooth).
            const bool preserveIpAcross = crowdingTrimline.preserveIpAcrossSkippedTooth;

            if ( tid != tidFirst )
            {
                const auto prevId = std::prev( it ).id();
                const bool prevDropBuc = skipBuccal[prevId];
                const bool prevDropLin = skipLingual[prevId];
                // Incoming IP (between prev and curr): .second is anchored at curr. When prev was
                // skipped and the angle-anchor option is on, that anchor is replaced rather than dropped.
                const auto& angleIncomingBuccal =
                    angleAnchorsBuccal.index()[tid] ? angleAnchorsBuccal[tid].incoming : std::optional<MR::Vector3f>{};
                const auto& angleIncomingLingual = angleAnchorsLingual.index()[tid] ? angleAnchorsLingual[tid].incoming
                                                                                    : std::optional<MR::Vector3f>{};

                if ( !dropBuc && angleIncomingBuccal )
                {
                    forwardDirectionPoints.push_back( *angleIncomingBuccal );
                    Logs::debug(
                        "[Trimline][angleAnchor] fdi={} buccal incoming anchor across skipped fdi={}", tid.fdi(),
                        prevId.fdi() );
                }
                else if (
                    !dropBuc && ( preserveIpAcross || !prevDropBuc ) && buccalInterproximalPoints.index()[prevId] )
                {
                    forwardDirectionPoints.push_back( buccalInterproximalPoints[prevId].second );
                    if ( prevDropBuc )
                        Logs::debug(
                            "[Trimline][preserveIp] fdi={} buccal incoming IP across skipped fdi={} EMITTED", tid.fdi(),
                            prevId.fdi() );
                }
                else if ( !dropBuc && prevDropBuc )
                {
                    Logs::debug(
                        "[Trimline][preserveIp] fdi={} buccal incoming IP across skipped fdi={} DROPPED "
                        "(preserveIpAcross={}, ipPresent={})",
                        tid.fdi(), prevId.fdi(), preserveIpAcross, buccalInterproximalPoints.index()[prevId] );
                }

                if ( !dropLin && angleIncomingLingual )
                {
                    backwardDirectionPoints.push_back( *angleIncomingLingual );
                    Logs::debug(
                        "[Trimline][angleAnchor] fdi={} lingual incoming anchor across skipped fdi={}", tid.fdi(),
                        prevId.fdi() );
                }
                else if (
                    !dropLin && ( preserveIpAcross || !prevDropLin ) && lingualInterproximalPoints.index()[prevId] )
                {
                    backwardDirectionPoints.push_back( lingualInterproximalPoints[prevId].second );
                    if ( prevDropLin )
                        Logs::debug(
                            "[Trimline][preserveIp] fdi={} lingual incoming IP across skipped fdi={} EMITTED",
                            tid.fdi(), prevId.fdi() );
                }
                else if ( !dropLin && prevDropLin )
                {
                    Logs::debug(
                        "[Trimline][preserveIp] fdi={} lingual incoming IP across skipped fdi={} DROPPED "
                        "(preserveIpAcross={}, ipPresent={})",
                        tid.fdi(), prevId.fdi(), preserveIpAcross, lingualInterproximalPoints.index()[prevId] );
                }
            }
            else
            {
                float backSidePointOffset = backSidePointVerticalShift;
                for ( const std::pair<JawQuadrant, float>& offset : trimlineParams.lastToothOffsets )
                {
                    auto& [quadrant, offsetValue] = offset;
                    if ( quadrant == tid.quadrant() )
                    {
                        backSidePointOffset = offsetValue;
                        break;
                    }
                }

                termVertToPoints(
                    forwardDirectionPoints, pmMesh.points, vBack, teethBasis[tid].z, backSidePointOffset );
            }

            if ( !dropBuc && buccalMiddlePoints.index()[tid] )
            {
                forwardDirectionPoints.push_back( buccalMiddlePoints[tid] );
            }

            if ( !dropLin && lingualMiddlePoints.index()[tid] )
            {
                backwardDirectionPoints.push_back( lingualMiddlePoints[tid] );
            }

            if ( tid != tidLast )
            {
                const auto nextId = std::next( it ).id();
                const bool nextDropBuc = skipBuccal[nextId];
                const bool nextDropLin = skipLingual[nextId];
                // Outgoing IP (between curr and next): .first is anchored at curr, and is likewise
                // replaced by the angle anchor when next was skipped.
                const auto& angleOutgoingBuccal =
                    angleAnchorsBuccal.index()[tid] ? angleAnchorsBuccal[tid].outgoing : std::optional<MR::Vector3f>{};
                const auto& angleOutgoingLingual = angleAnchorsLingual.index()[tid] ? angleAnchorsLingual[tid].outgoing
                                                                                    : std::optional<MR::Vector3f>{};

                if ( !dropBuc && angleOutgoingBuccal )
                {
                    forwardDirectionPoints.push_back( *angleOutgoingBuccal );
                    Logs::debug(
                        "[Trimline][angleAnchor] fdi={} buccal outgoing anchor across skipped fdi={}", tid.fdi(),
                        nextId.fdi() );
                }
                else if ( !dropBuc && ( preserveIpAcross || !nextDropBuc ) && buccalInterproximalPoints.index()[tid] )
                {
                    forwardDirectionPoints.push_back( buccalInterproximalPoints[tid].first );
                    if ( nextDropBuc )
                        Logs::debug(
                            "[Trimline][preserveIp] fdi={} buccal outgoing IP across skipped fdi={} EMITTED", tid.fdi(),
                            nextId.fdi() );
                }
                else if ( !dropBuc && nextDropBuc )
                {
                    Logs::debug(
                        "[Trimline][preserveIp] fdi={} buccal outgoing IP across skipped fdi={} DROPPED "
                        "(preserveIpAcross={}, ipPresent={})",
                        tid.fdi(), nextId.fdi(), preserveIpAcross, buccalInterproximalPoints.index()[tid] );
                }

                if ( !dropLin && angleOutgoingLingual )
                {
                    backwardDirectionPoints.push_back( *angleOutgoingLingual );
                    Logs::debug(
                        "[Trimline][angleAnchor] fdi={} lingual outgoing anchor across skipped fdi={}", tid.fdi(),
                        nextId.fdi() );
                }
                else if ( !dropLin && ( preserveIpAcross || !nextDropLin ) && lingualInterproximalPoints.index()[tid] )
                {
                    backwardDirectionPoints.push_back( lingualInterproximalPoints[tid].first );
                    if ( nextDropLin )
                        Logs::debug(
                            "[Trimline][preserveIp] fdi={} lingual outgoing IP across skipped fdi={} EMITTED",
                            tid.fdi(), nextId.fdi() );
                }
                else if ( !dropLin && nextDropLin )
                {
                    Logs::debug(
                        "[Trimline][preserveIp] fdi={} lingual outgoing IP across skipped fdi={} DROPPED "
                        "(preserveIpAcross={}, ipPresent={})",
                        tid.fdi(), nextId.fdi(), preserveIpAcross, lingualInterproximalPoints.index()[tid] );
                }
            }
            else
            {
                float backSidePointOffset = backSidePointVerticalShift;
                for ( const std::pair<JawQuadrant, float>& offset : trimlineParams.lastToothOffsets )
                {
                    auto& [quadrant, offsetValue] = offset;
                    if ( quadrant == tid.quadrant() )
                    {
                        backSidePointOffset = offsetValue;
                        break;
                    }
                }

                termVertToPoints(
                    forwardDirectionPoints, pmMesh.points, vFront, teethBasis[tid].z, backSidePointOffset );
            }
        }
    }

    // Collect computed points into properly ordered trimline
    const auto result = collectPoints( pmMesh, forwardDirectionPoints, backwardDirectionPoints, allowedRegion );
    return result;
}

MR::Expected<MR::Polyline3> makeExportedTrimlineBySurfacePath(
    const std::vector<MR::MeshTriPoint>& trimlineKeyVerts, const MR::Mesh& mesh )
{
    const MR::SurfacePath trimlineAsSurfacePath =
        TrimlineUtils::getShortestPath( mesh, trimlineKeyVerts, MR::FaceBitSet(), true );
    const int contourPointsDivider = MLHelpers::getConfig<int, "technical.Export.Aligners.ContourPointsDivider">();

    if ( trimlineAsSurfacePath.empty() )
    {
        return MR::unexpected( "Failed to build ShortestPath for points (in makeExportedTrimlineBySurfacePath)" );
    }

    MR::Contour3f trimlineAsContour;
    trimlineAsContour.reserve( trimlineAsSurfacePath.size() );

    if ( contourPointsDivider > 1 )
    {
        int pathIndex = 0;
        for ( const auto& p : trimlineAsSurfacePath )
        {
            if ( ( pathIndex++ % contourPointsDivider ) == 0 || p == trimlineAsSurfacePath.back() )
            {
                trimlineAsContour.push_back( mesh.triPoint( p ) );
            }
        }
    }
    else
    {
        for ( const auto& pt : trimlineAsSurfacePath )
        {
            trimlineAsContour.push_back( mesh.triPoint( pt ) );
        }
    }

    MR::Polyline3 trimlineAsPolyline;
    trimlineAsPolyline.addFromPoints( trimlineAsContour.data(), trimlineAsContour.size() );
    return trimlineAsPolyline;
}

// SI-3539: when allowedRegion comes back empty (e.g. hollow + healed PM where regions.inner ends up
// covering all valid faces), fall back to projecting onto the whole mesh so trimline normals can
// still be computed. Trimline points sit on the outer surface, so findProjection naturally picks an
// outer face — the inside TPMS surface is at least one wall thickness away.
static MR::MeshPart makeNormalsProjectionMeshPart_(
    const MR::Mesh& mesh, const MR::FaceBitSet& allowedRegion, const char* contextName )
{
    if ( allowedRegion.any() )
        return MR::MeshPart{ mesh, &allowedRegion };

    Logs::warn(
        "{}: allowedRegion is empty (validFaces={}); falling back to projection onto the whole mesh.", contextName,
        mesh.topology.getValidFaces().count() );
    return MR::MeshPart{ mesh };
}

MR::Expected<MR::PointCloud> computeTrimlineNormals(
    const MR::Mesh& printableModel, const MR::Polyline3& trimline, const MR::FaceBitSet& allowedRegion,
    const int normalAveragingHops )
{
    const MR::Contours<MR::Vector3f> contours = trimline.contours();
    if ( contours.empty() || contours.front().empty() )
    {
        return MR::unexpected( "Incorrect trimline contours" );
    }

    const MR::MeshPart meshPart =
        makeNormalsProjectionMeshPart_( printableModel, allowedRegion, "computeTrimlineNormals" );

    MR::PointCloud trimlinePointsWithNormals;
    for ( const auto& pt : contours.front() )
    {
        const auto projRes = MR::findProjection( pt, meshPart );
        if ( !projRes )
        {
            Logs::error(
                "Failed to project point computeTrimlineNormals allowedRegion.count()={}", allowedRegion.count() );
            return MR::unexpected( "Failed to project point" );
        }

        const MR::Vector3f n =
            GeometryUtils::getAverageSurfaceNormal( printableModel, projRes.proj.face, normalAveragingHops );

        trimlinePointsWithNormals.addPoint( projRes.proj.point, n );
    }

    return trimlinePointsWithNormals;
}

MR::Expected<MR::PointCloud> computeTrimlineNormalsWithInterpolation(
    const MR::Mesh& printableModel, const MR::MarkedContour3f& markedPolyline, const MR::FaceBitSet& allowedRegion,
    const int normalAveragingHops )
{
    if ( markedPolyline.contour.empty() || !markedPolyline.firstLastMarked() )
    {
        return MR::unexpected( "Incorrect trimline contours" );
    }

    const MR::MeshPart meshPart =
        makeNormalsProjectionMeshPart_( printableModel, allowedRegion, "computeTrimlineNormalsWithInterpolation" );

    MR::PointCloud trimlinePointsWithNormals;
    std::map<size_t, MR::Vector3f> keyNormals;
    for ( size_t i = 0; i < markedPolyline.contour.size(); ++i )
    {
        const auto& pt = markedPolyline.contour[i];
        if ( markedPolyline.marks.test( MR::VertId( i ) ) )
        {
            const auto projRes = MR::findProjection( pt, meshPart );
            if ( !projRes )
            {
                Logs::error(
                    "Failed to project point computeTrimlineNormals computeTrimlineNormalsWithInterpolation.count()={}",
                    allowedRegion.count() );
                return MR::unexpected( "Failed to project point" );
            }

            const MR::Vector3f n =
                GeometryUtils::getAverageSurfaceNormal( printableModel, projRes.proj.face, normalAveragingHops );

            keyNormals[i] = n;
        }
    }

    // the first and the last points are marked, so every other point lies between two key normals
    auto leftKey = keyNormals.cbegin();
    for ( auto rightKey = std::next( leftKey ); rightKey != keyNormals.cend(); leftKey = rightKey++ )
    {
        const float span = float( rightKey->first - leftKey->first );
        for ( size_t i = leftKey->first; i < rightKey->first; ++i )
            trimlinePointsWithNormals.addPoint(
                markedPolyline.contour[i],
                MR::lerp( leftKey->second, rightKey->second, float( i - leftKey->first ) / span ) );
    }
    trimlinePointsWithNormals.addPoint( markedPolyline.contour.back(), keyNormals.crbegin()->second );

    return trimlinePointsWithNormals;
}

MR::MarkedContour3f makeExportedTrimlineBySpline(
    const MR::Contour3f& trimlineKeyPoints, const MR::Mesh& mesh, const MR::FaceBitSet& allowedRegion,
    const bool projectOntoMesh )
{
    const float splineSamplingStep =
        MLHelpers::getConfig<float, "technical.Export.TrimlineOptions.SplineSamplingStep">();
    const float splineControlStability =
        MLHelpers::getConfig<float, "technical.Export.TrimlineOptions.SplineControlStability">();

    MR::SplineSettings ss;
    ss.samplingStep = splineSamplingStep;
    ss.controlStability = splineControlStability;
    MR::MarkedContour3f splineContour = MR::makeSpline( trimlineKeyPoints, ss );

    if ( projectOntoMesh )
    {
        const int localFaceHops =
            MLHelpers::getConfig<int, "technical.Export.TrimlineOptions.LocalProjectionFaceHops">();

        const auto projectedExp = projectSplineSequentiallyToMesh( splineContour, mesh, allowedRegion, localFaceHops );
        if ( projectedExp )
        {
            splineContour = *projectedExp;
        }
        else
        {
            Logs::error(
                "makeExportedTrimlineBySpline: sequential local projection failed, error: {}", projectedExp.error() );
        }
    }

    return splineContour;
}

MR::MarkedContour3f makeExportedTrimlineBySpline(
    const std::vector<MR::MeshTriPoint>& trimlineKeyVerts, const MR::Mesh& mesh, const MR::FaceBitSet& allowedRegion,
    const bool projectOntoMesh )
{
    MR::Contour3f trimlineKeyPoints;
    trimlineKeyPoints.reserve( trimlineKeyVerts.size() );
    for ( const auto& mtp : trimlineKeyVerts )
    {
        trimlineKeyPoints.push_back( mesh.triPoint( mtp ) );
    }

    return makeExportedTrimlineBySpline( trimlineKeyPoints, mesh, allowedRegion, projectOntoMesh );
}

MR::FaceBitSet getPrintableModelAllowedRegionForTrimline(
    const std::shared_ptr<DataModel::PrintableModel>& printableModel )
{
    return printableModel->getAllowedRegionForTrimline();
}

namespace
{

int wrapIndex( int index, int size )
{
    if ( size <= 0 )
        return 0;

    index %= size;
    if ( index < 0 )
        index += size;
    return index;
}

} // namespace

void smoothContourNormalsMovingAverage( MR::PointCloud& contourWithNormals, int windowSize )
{
    if ( windowSize <= 1 )
        return;

    if ( ( windowSize % 2 ) == 0 )
        ++windowSize;

    const int radius = windowSize / 2;

    std::vector<MR::VertId> validIds;
    validIds.reserve( contourWithNormals.validPoints.count() );
    for ( const MR::VertId v : contourWithNormals.validPoints )
    {
        validIds.push_back( v );
    }

    const int n = int( validIds.size() );
    if ( n == 0 )
        return;

    std::vector<MR::Vector3f> smoothedNormals( n );

    tbb::parallel_for(
        tbb::blocked_range<int>( 0, n ),
        [&]( const tbb::blocked_range<int>& range )
        {
            for ( int i = range.begin(); i < range.end(); ++i )
            {
                MR::Vector3f sum;
                for ( int k = -radius; k <= radius; ++k )
                {
                    const int wrapped = wrapIndex( i + k, n );
                    const MR::VertId v = validIds[wrapped];
                    sum += contourWithNormals.normals[v];
                }

                if ( sum.lengthSq() > 0.0f )
                    smoothedNormals[i] = sum.normalized();
                else
                    smoothedNormals[i] = contourWithNormals.normals[validIds[i]];
            }
        } );

    for ( int i = 0; i < n; ++i )
    {
        contourWithNormals.normals[validIds[i]] = smoothedNormals[i];
    }
}

void limitTrimlineNormalsByOcclusalDirection(
    MR::PointCloud& trimlineWithNormals, const MR::Vector3f& occlusalDirection,
    const TrimlineNormalAngleLimits& limits )
{
    if ( !limits.enabled )
        return;

    if ( trimlineWithNormals.normals.empty() )
        return;

    const float minAngleRad = degToRad( limits.minAngleDeg );
    const float maxAngleRad = degToRad( limits.maxAngleDeg );

    MR::Vector3f axis = occlusalDirection.normalized();
    constexpr float occlusalDirectionLengthSqLimit = 1e-12f;
    if ( axis.lengthSq() < occlusalDirectionLengthSqLimit )
    {
        Logs::error( "Bad occlusial vector in limitTrimlineNormalsByOcclusalDirection, length is {}", axis.lengthSq() );
        return;
    }
    auto clampNormal = [&]( const MR::Vector3f& n ) -> MR::Vector3f
    {
        // Clamp range for dot product to keep acos numerically stable
        constexpr float dotProductClampMin = -1.0f;
        constexpr float dotProductClampMax = 1.0f;

        // Threshold to detect near-zero perpendicular component (degenerate case)
        constexpr float perpendicularLengthEpsilon = 1e-8f;

        // Threshold to avoid choosing an axis that is almost parallel
        // 1 / sqrt(3) ~= 0.577 ensures a sufficiently different direction
        constexpr float axisParallelAvoidanceThreshold = 0.577f;

        const MR::Vector3f normalizedNormal = n.normalized();
        const MR::Vector3f normalizedAxis = axis.normalized();

        float dotProduct = dot( normalizedNormal, normalizedAxis );
        dotProduct = std::clamp( dotProduct, dotProductClampMin, dotProductClampMax );

        const float angleBetweenNormalAndAxis = std::acos( dotProduct );

        // If already within allowed angular range, return as is
        if ( angleBetweenNormalAndAxis >= minAngleRad && angleBetweenNormalAndAxis <= maxAngleRad )
            return normalizedNormal;

        // Select closest valid boundary angle
        const float targetAngle = std::clamp( angleBetweenNormalAndAxis, minAngleRad, maxAngleRad );

        // Decompose normal into parallel and perpendicular components relative to axis
        const MR::Vector3f projectionOnAxis = normalizedAxis * dotProduct;

        MR::Vector3f perpendicularComponent = normalizedNormal - projectionOnAxis;

        float perpendicularLength = perpendicularComponent.length();

        if ( perpendicularLength < perpendicularLengthEpsilon )
        {
            // Handle degenerate case when normal is almost parallel to axis
            // Choose a fallback axis that is sufficiently non-parallel
            MR::Vector3f fallbackOrthogonalAxis = std::abs( normalizedAxis.x ) < axisParallelAvoidanceThreshold
                ? MR::Vector3f::plusX()
                : std::abs( normalizedAxis.y ) < axisParallelAvoidanceThreshold ? MR::Vector3f::plusY()
                                                                                : MR::Vector3f::plusZ();

            perpendicularComponent = cross( normalizedAxis, fallbackOrthogonalAxis ).normalized();
        }
        else
        {
            // Normalize perpendicular component
            perpendicularComponent /= perpendicularLength;
        }

        // Reconstruct vector with clamped angle relative to axis
        return std::cos( targetAngle ) * normalizedAxis + std::sin( targetAngle ) * perpendicularComponent;
    };

    const auto& validPoints = trimlineWithNormals.validPoints;

    for ( auto v : validPoints )
    {
        trimlineWithNormals.normals[v] = clampNormal( trimlineWithNormals.normals[v] );
    }
}

} // namespace TrimlineExportUtils
