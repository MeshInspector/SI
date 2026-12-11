#include "FillerUtils.h"

#include "CaseExport.h"
#include "DentalBoolean.h"
#include "DentalUtils.h"
#include "FillerGeneration.h"
#include "ManualFillerGeom.h"
#include "PrintableModelUtils.h"

#include "DataModel/Filler.h"
#include "DataModel/FillerData.h"
#include "DataModel/Fillers.h"
#include "DataModel/PrintableModel.h"

#include "Geometry/FixSelfIntersections.h"
#include "Geometry/GeometryDumper.h"
#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/VectorUtils.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRConvexHull.h"
#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRFillContours2D.h"
#include "MRMesh/MRIntersection.h"
#include "MRMesh/MRLaplacian.h"
#include "MRMesh/MRMeshBoolean.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshDecimate.h"
#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRMeshIntersect.h"
#include "MRMesh/MRMeshMeshDistance.h"
#include "MRMesh/MRMeshNormals.h"
#include "MRMesh/MRMeshRelax.h"
#include "MRMesh/MRMeshSubdivide.h"
#include "MRMesh/MRMeshTrimWithPlane.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRPolylineRelax.h"
#include "MRMesh/MRPositionVertsSmoothly.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRUniteManyMeshes.h"

#include <unordered_map>
#include <unordered_set>

namespace
{

struct AnatomicFillerParams : public DentalGeneration::FillerParams
{
    float verticalMargin;
    float horizontalMargin;
    int pointsCount;
    CaseExport::FillerTransforms fillerTransforms;
    CaseExport::FillerProfileProjectionParams profileProjection;
};

MR::Mesh prepareTooth( const DentalGeneration::ToothData& tooth )
{
    MR::Mesh toothCopy = *tooth.mesh;

    MR::DecimateSettings decSettings;
    auto faces = toothCopy.topology.getValidFaces();
    decSettings.maxError = 1.f;
    decSettings.maxDeletedFaces = (int)( faces.count() * 0.95f ); // allow delete up to 95% faces
    decSettings.region = &faces;
    decSettings.maxTriangleAspectRatio = 10.f;
    MR::decimateMesh( toothCopy, decSettings );

    toothCopy.transform( tooth.xf );

    return toothCopy;
}

// the centres are of whole teeth, roots included: their vertical offset would tilt the sections off the crowns
MR::Vector3f toothToToothVector(
    const MR::Vector3f& center1, const MR::Vector3f& center2, const MR::Vector3f& occlusalDir )
{
    const MR::Vector3f between = center2 - center1;
    const MR::Vector3f alongArch = VectorUtils::normalComponentOfTo( between, occlusalDir );
    return VectorUtils::isDegenerateLength( alongArch ) ? between : alongArch;
}

void smoothContour( std::vector<MR::Vector3f>& contour )
{
    for ( int i = 2; i < contour.size() - 2; ++i )
    {
        contour[i] = ( contour[i - 2] + contour[i - 1] + contour[i + 1] + contour[i + 2] ) / 4.f;
    }
}

// The tooth is projected in its own coordinates so its cached aabb-tree is reused instead of being rebuilt
// for a transformed copy on every filler.
struct ToothProjection
{
    const MR::Mesh& mesh;
    MR::AffineXf3f fromWorld;
    MR::AffineXf3f toWorld;
    MR::Vector3f crossSectionNormal; // in tooth coordinates; a pulled point may move only inside this cross section
};

ToothProjection makeToothProjection( const DentalGeneration::ToothData& tooth, const MR::Vector3f& crossSectionNormal )
{
    const MR::AffineXf3f fromWorld = tooth.xf.inverse();
    return { *tooth.mesh, fromWorld, tooth.xf, fromWorld.linearOnly( crossSectionNormal ) };
}

bool isPointInsideTooth( const MR::Vector3f& point, const ToothProjection& tooth )
{
    const MR::Vector3f toothPoint = tooth.fromWorld( point );
    const auto projection = tooth.mesh.projectPoint( toothPoint );
    return projection && tooth.mesh.signedDistance( toothPoint, projection ) < 0.0f;
}

// A profile point hanging outside the tooth is pulled onto the tooth surface, keeping its cross section.
MR::Vector3f pullPointOntoTooth(
    const MR::Vector3f& point, const ToothProjection& tooth,
    const CaseExport::FillerProfileProjectionParams& projectionParams )
{
    const MR::Vector3f toothPoint = tooth.fromWorld( point );
    const auto projection = tooth.mesh.projectPoint( toothPoint, MR::sqr( projectionParams.maxProjectionDistance ) );
    if ( !projection )
        return point;

    if ( tooth.mesh.signedDistance( toothPoint, projection ) <= projectionParams.maxProtrusion )
        return point;

    const MR::Vector3f insetPoint =
        projection.proj.point - tooth.mesh.normal( projection.proj.face ) * projectionParams.surfaceInset;
    const MR::Plane3f crossSection = MR::Plane3f::fromDirAndPt( tooth.crossSectionNormal, toothPoint );
    return tooth.toWorld( crossSection.project( insetPoint ) );
}

std::vector<bool> pullContourOntoTooth(
    std::vector<MR::Vector3f>& contour, const ToothProjection& tooth,
    const CaseExport::FillerProfileProjectionParams& projectionParams )
{
    std::vector<bool> pulled( contour.size(), false );
    for ( size_t i = 0; i < contour.size(); ++i )
    {
        const MR::Vector3f pulledPoint = pullPointOntoTooth( contour[i], tooth, projectionParams );
        pulled[i] = pulledPoint != contour[i];
        contour[i] = pulledPoint;
    }
    return pulled;
}

// Relaxes the joins around the pulled points. The pulled points themselves are left alone, otherwise the relax
// would push them back out of the tooth and undo the very correction this pass has just made.
void smoothPulledContourPoints(
    std::vector<MR::Vector3f>& contour, const std::vector<bool>& pulled,
    const CaseExport::FillerProfileProjectionParams& projectionParams )
{
    // the contour comes closed by a duplicated last point, the polyline closes it by an edge instead
    const int uniquePointCount = int( contour.size() ) - 1;
    if ( uniquePointCount < 3 || projectionParams.contourSmoothingIterations < 1 )
        return;

    MR::VertBitSet toSmooth( uniquePointCount );
    for ( int i = 0; i < uniquePointCount; ++i )
    {
        if ( !pulled[i] )
            continue;
        for ( int shift = -projectionParams.contourSmoothingMargin; shift <= projectionParams.contourSmoothingMargin;
              ++shift )
            toSmooth.set( MR::VertId( ( ( i + shift ) % uniquePointCount + uniquePointCount ) % uniquePointCount ) );
    }
    for ( int i = 0; i < uniquePointCount; ++i )
    {
        if ( pulled[i] )
            toSmooth.reset( MR::VertId( i ) );
    }
    if ( toSmooth.none() )
        return;

    MR::Polyline3 contourPolyline;
    contourPolyline.addFromPoints( contour.data(), uniquePointCount, true );
    MR::relax( contourPolyline, { .iterations = projectionParams.contourSmoothingIterations, .region = &toSmooth } );

    for ( int i = 0; i < uniquePointCount; ++i )
        contour[i] = contourPolyline.points[MR::VertId( i )];
    contour.back() = contour.front();
}

std::vector<MR::Vector3f> transformContour(
    const std::vector<MR::Vector3f>& contour, const MR::Plane3f& plane, const MR::Plane3f& oppositePlane,
    const MR::Vector3f& occlusalDir, const MR::Vector3f& toSecondContourDir,
    const CaseExport::FillerTransforms& fillerTransforms )
{
    if ( contour.empty() )
        return {};
    const auto occlusalDirNorm = occlusalDir.normalized();
    const auto heightAxis = ( occlusalDirNorm - plane.n * MR::dot( occlusalDirNorm, plane.n ) ).normalized();
    const auto widthAxis = MR::cross( heightAxis, plane.n ).normalized();
    const auto planeOrigin = plane.n * plane.d;

    std::vector<MR::Vector2f> contour2d;
    contour2d.reserve( contour.size() );
    for ( const auto& p : contour )
    {
        const auto moved = p - planeOrigin;
        contour2d.push_back( { MR::dot( moved, widthAxis ), MR::dot( moved, heightAxis ) } );
    }

    float minX = contour2d.front().x, maxX = contour2d.front().x;
    float minY = contour2d.front().y, maxY = contour2d.front().y;
    for ( const auto& p : contour2d )
    {
        minX = std::min( minX, p.x );
        maxX = std::max( maxX, p.x );
        minY = std::min( minY, p.y );
        maxY = std::max( maxY, p.y );
    }

    const auto center2d = MR::Vector2f{ ( minX + maxX ) * 0.5f, ( minY + maxY ) * 0.5f };
    const float centredMinY = minY - center2d.y;
    const float centredMaxY = maxY - center2d.y;

    const auto planesIntersectionOpt = MR::intersection( plane, oppositePlane );
    std::optional<MR::Line2f> secondPlaneBorder;
    float center2dCrossSecondPlaneBorder = 0.0f;

    if ( planesIntersectionOpt )
    {
        MR::Vector3f interPoint3d = planesIntersectionOpt->p - planeOrigin;
        MR::Vector2f interPoint2d = { MR::dot( interPoint3d, widthAxis ), MR::dot( interPoint3d, heightAxis ) };

        MR::Vector3f lineDir3d = planesIntersectionOpt->d;
        MR::Vector2f lineDir2d = { MR::dot( lineDir3d, widthAxis ), MR::dot( lineDir3d, heightAxis ) };

        secondPlaneBorder = MR::Line2f( interPoint2d, lineDir2d.normalized() );
        center2dCrossSecondPlaneBorder = MR::cross( center2d - secondPlaneBorder->p, secondPlaneBorder->d );
    }

    for ( auto& p : contour2d )
    {
        p -= center2d;
        float widthScale = 1.0f;
        if ( p.y <= 0.0f )
        {
            const float t = ( centredMinY < 0.0f ) ? p.y / centredMinY : 1.0f;
            widthScale =
                t * fillerTransforms.rootHorisontalScale + ( 1.0f - t ) * fillerTransforms.marginHorisontalScale;
        }
        else
        {
            const float t = ( centredMaxY > 0.0f ) ? p.y / centredMaxY : 1.0f;
            widthScale =
                t * fillerTransforms.crownHorisontalScale + ( 1.0f - t ) * fillerTransforms.marginHorisontalScale;
        }

        p.x *= widthScale;
        p.y = centredMinY + ( p.y - centredMinY ) * fillerTransforms.verticalScale;
        p += center2d;

        // Contour should not be intersected with second contour plane
        if ( secondPlaneBorder )
        {
            const float pCrossSecondPlaneBorder = MR::cross( p - secondPlaneBorder->p, secondPlaneBorder->d );
            const bool sameSide = ( center2dCrossSecondPlaneBorder * pCrossSecondPlaneBorder ) > 0;
            if ( !sameSide )
            {
                const auto toBorder = secondPlaneBorder->project( p ) - p;
                p += toBorder + toBorder.normalized() * 1e-3f;
            }
        }
    }

    std::vector<MR::Vector3f> contour3dNew;
    contour3dNew.reserve( contour2d.size() );
    const auto shift = toSecondContourDir * ( 1.0f - fillerTransforms.lengthScale ) * 0.5f + planeOrigin;
    for ( const auto& p2d : contour2d )
    {
        contour3dNew.push_back( shift + p2d.x * widthAxis + p2d.y * heightAxis );
    }

    return contour3dNew;
}

MR::Mesh getContourMesh(
    const MR::Mesh& planeMesh, MR::Mesh& toothMesh, const MR::Plane3f& plane, const MR::Plane3f& oppositePlane,
    const MR::AffineXf3f& basis, const MR::AffineXf3f& xf, const AnatomicFillerParams& params,
    const MR::Vector3f& occlusalDir, const MR::Vector3f& toSecondContourDir, const DentalGeneration::ToothData& tooth )
{
    auto bToA = MR::AffineXf3f{};
    auto converters = MR::getVectorConverters( planeMesh, toothMesh, &bToA );
    auto intersections = MR::findCollidingEdgeTrisPrecise( planeMesh, toothMesh, converters.toInt, &bToA );
    auto contours = MR::orderIntersectionContours( planeMesh.topology, toothMesh.topology, intersections );
    std::vector<MR::Vector3f> contour;
    for ( auto edge : contours[0] )
        if ( !edge.isEdgeATriB() )
            contour.push_back( plane.project( toothMesh.orgPnt( edge.edge ) ) );

    MR::AffineXf3f toWorld = xf * basis;
    toothMesh.transform( toWorld.inverse() );

    MR::AffineXf3f scaleXf{};
    auto bbox = toothMesh.getBoundingBox();
    float horizontalSize = bbox.size().y / 2.f;
    float verticalSize = bbox.size().z / 2.f;
    if ( horizontalSize > params.horizontalMargin && verticalSize > params.verticalMargin )
    {
        float horizontalScale = ( horizontalSize - params.horizontalMargin ) / horizontalSize;
        float verticalScale = ( verticalSize - params.verticalMargin ) / verticalSize;

        scaleXf = toWorld *
            MR::AffineXf3f::xfAround(
                      MR::Matrix3f::scale( horizontalScale, horizontalScale, verticalScale ), MR::Vector3f{} ) *
            toWorld.inverse();
    }

    toothMesh.transform( toWorld );

    float maxDist = params.horizontalMargin + params.verticalMargin;
    float maxDistSq = maxDist * maxDist;
    auto center = basis( MR::Vector3f{} );
    std::vector<MR::Vector3f> newContour;
    newContour.reserve( params.pointsCount );

    float ratio = (float)contour.size() / (float)params.pointsCount;
    int remainCount = params.pointsCount;

    for ( int i = 0; i < contour.size(); ++i )
    {
        if ( remainCount == 0 || (float)( contour.size() - i ) / (float)remainCount > ratio )
            continue;
        newContour.push_back( contour[i] );
        remainCount--;
    }

    contour = newContour;

    for ( auto& point : contour )
    {
        point = scaleXf( point );

        if ( auto res = toothMesh.projectPoint( point, maxDistSq ) )
        {
            auto dir = res.proj.point - point;
            auto len = dir.length();
            auto pointDir = res.proj.point - center;
            bool vertical = std::fabs( MR::dot( params.occlusalDir, pointDir.normalized() ) ) > 0.5f;
            float controlLen = vertical ? params.verticalMargin : params.horizontalMargin;
            auto normal = toothMesh.normal( res.proj.face );
            if ( MR::dot( dir, normal ) < 0.f )
            {
                point += ( len + controlLen ) * dir.normalized();
            }
            else
            {
                point -= ( controlLen - len ) * dir.normalized();
            }
        }
    }

    smoothContour( contour );
    contour.push_back( contour.front() );

    // occlusalDir should be transformed as tooth mesh
    contour = transformContour(
        contour, plane, oppositePlane, xf.linearOnly( occlusalDir ), toSecondContourDir, params.fillerTransforms );

    if ( params.profileProjection.mode == CaseExport::FillerProfileProjectionMode::InitialContour )
    {
        // the full resolution tooth, not the decimated copy the section is cut from: the protrusion
        // thresholds are a tenth of the decimation error
        const ToothProjection realTooth = makeToothProjection( tooth, plane.n );
        smoothPulledContourPoints(
            contour, pullContourOntoTooth( contour, realTooth, params.profileProjection ), params.profileProjection );
    }

    MR::Mesh mesh;
    auto e = mesh.addSeparateContours( std::vector<std::vector<MR::Vector3f>>{ std::vector<MR::Vector3f>{ contour } } );
    MR::fillHole( mesh, e, {} );
    return mesh;
}

// MR::boolean may report success with a result that is not a part of A at all, inverted and stretched along B;
// a difference never leaves A, so its result is empty or fits into A's box with a positive volume no larger than A's.
bool isDifferenceWithinA( const MR::Mesh& a, const MR::Mesh& difference )
{
    if ( difference.topology.numValidFaces() == 0 )
        return true;

    const float volume = float( difference.volume() );
    if ( !( volume > 0.0f ) || volume > float( a.volume() ) * 1.001f )
        return false;

    return a.getBoundingBox().expanded( MR::Vector3f::diagonal( 0.01f ) ).contains( difference.getBoundingBox() );
}

MR::Expected<MR::Mesh> healFillerCached(
    const MR::Mesh& filler, const DentalGeneration::ToothData& tooth1, const DentalGeneration::ToothData& tooth2,
    const MR::Vector3f& occlusalDir1, const MR::Vector3f& occlusalDir2, const MR::Mesh& cashedTooth1,
    const MR::Mesh& cashedTooth2, const CaseExport::FillerParams& options )
{
    auto cuttedFiller = filler;

    auto subtractTeethShape = [&]( const DentalGeneration::ToothData& toothData, const MR::Mesh& toothSurface,
                                   const MR::Vector3f& occlusalDir, const float& angle )
    {
        auto incisalBitset = DentalUtils::getToothOcclusalRegion( toothData, occlusalDir, angle );
        MR::Mesh incisalSurface = toothData.mesh->cloneRegion( incisalBitset );
        incisalSurface.transform( toothData.xf );

        auto oppositeSurface = incisalSurface;
        oppositeSurface.transform(
            MR::AffineXf3f::translation(
                toothData.xf.linearOnly( occlusalDir ).normalized() * toothSurface.getBoundingBox().size().length() ) );
        auto cutter = incisalSurface;
        cutter.addMesh( oppositeSurface );
        cutter = MR::makeConvexHull( cutter );

        auto boolRes = MR::boolean( cuttedFiller, cutter, MR::BooleanOperation::DifferenceAB );
        if ( !boolRes )
        {
            Logs::warn( "Filler occlusal cut skipped: {}", boolRes.errorString );
            return;
        }
        if ( !isDifferenceWithinA( cuttedFiller, boolRes.mesh ) )
        {
            Logs::warn( "Filler occlusal cut skipped: the boolean left a body outside the filler" );
            return;
        }
        cuttedFiller = std::move( boolRes.mesh );
    };
    subtractTeethShape( tooth1, cashedTooth1, occlusalDir1, options.occlusalSurfaceDetectionTolerance_ );
    subtractTeethShape( tooth2, cashedTooth2, occlusalDir2, options.occlusalSurfaceDetectionTolerance_ );

    return cuttedFiller;
}

MR::Expected<MR::Mesh> makeLowProfileContoursAnatomicFillerCashed(
    const DentalGeneration::ToothData& tooth1, const DentalGeneration::ToothData& tooth2,
    const MR::Vector3f& occlusalDir1, const MR::Vector3f& occlusalDir2, const AnatomicFillerParams& params,
    std::optional<MR::Mesh> cachedTooth, const CaseExport::FillerParams& options )
{
    MR::Mesh filler;
    const auto center1 = tooth1.xf( tooth1.mesh->getBoundingBox().center() );
    const auto center2 = tooth2.xf( tooth2.mesh->getBoundingBox().center() );
    const auto alongArch = toothToToothVector( center1, center2, params.occlusalDir );
    const auto dir = alongArch.normalized();

    auto planeMesh1 = GeometryUtils::makeCircle( center1, -dir, tooth1.mesh->getBoundingBox().diagonal(), 100 );
    auto planeMesh2 = GeometryUtils::makeCircle( center2, dir, tooth2.mesh->getBoundingBox().diagonal(), 100 );

    MR::Mesh toothCopy1;
    if ( cachedTooth )
        toothCopy1 = std::move( *cachedTooth );
    else
        toothCopy1 = prepareTooth( tooth1 );
    MR::Mesh toothCopy2 = prepareTooth( tooth2 );
    auto plane1 = MR::Plane3f::fromDirAndPt( -dir, center1 );
    auto plane2 = MR::Plane3f::fromDirAndPt( dir, center2 );

    auto makeNonincisalSurface = []( const DentalGeneration::ToothData& toothData, const MR::AffineXf3f& xf,
                                     const MR::Vector3f& occlusalDir, const float angle )
    {
        MR::Mesh nonIncisalSurface;
        auto incisalBitset = DentalUtils::getToothOcclusalRegion( toothData, occlusalDir, angle );
        auto incisalSurface = MR::makeConvexHull( toothData.mesh->cloneRegion( incisalBitset ) );
        auto boolRes = MR::boolean( *toothData.mesh, incisalSurface, MR::BooleanOperation::DifferenceAB );
        if ( boolRes )
            nonIncisalSurface = boolRes.mesh;
        else
            nonIncisalSurface = *toothData.mesh;
        nonIncisalSurface.transform( xf );
        return nonIncisalSurface;
    };
    auto nonIncisalSurface1 =
        makeNonincisalSurface( tooth1, tooth1.xf, occlusalDir1, options.occlusalSurfaceDetectionTolerance_ );
    auto nonIncisalSurface2 =
        makeNonincisalSurface( tooth2, tooth2.xf, occlusalDir2, options.occlusalSurfaceDetectionTolerance_ );

    filler = getContourMesh(
        planeMesh1, nonIncisalSurface1, plane1, plane2, tooth1.basis, tooth1.xf, params, occlusalDir1, alongArch,
        tooth1 );
    filler.addMesh( getContourMesh(
        planeMesh2, nonIncisalSurface2, plane2, plane1, tooth2.basis, tooth2.xf, params, occlusalDir2, -alongArch,
        tooth2 ) );

    auto holes = filler.topology.findHoleRepresentiveEdges();
    assert( holes.size() == 2 );

    auto edge1 = holes[0];
    auto edge2 = holes[1];

    MR::stitchHoles( filler, edge1, edge2, { MR::getVerticalStitchMetric( filler, dir ) } );
    filler = MR::makeConvexHull( filler );
    cachedTooth = std::move( toothCopy2 );
    return filler;
}

MR::Expected<MR::Mesh> makeContoursAnatomicFillerCached(
    const DentalGeneration::ToothData& tooth1, const DentalGeneration::ToothData& tooth2,
    const MR::Vector3f& occlusalDir1, const MR::Vector3f& occlusalDir2, const AnatomicFillerParams& params,
    std::optional<MR::Mesh> cachedTooth )
{
    MR::Mesh filler;
    const auto center1 = tooth1.xf( tooth1.mesh->getBoundingBox().center() );
    const auto center2 = tooth2.xf( tooth2.mesh->getBoundingBox().center() );
    const auto alongArch = toothToToothVector( center1, center2, params.occlusalDir );
    const auto dir = alongArch.normalized();

    auto planeMesh1 = GeometryUtils::makeCircle( center1, -dir, tooth1.mesh->getBoundingBox().diagonal(), 100 );
    auto planeMesh2 = GeometryUtils::makeCircle( center2, dir, tooth2.mesh->getBoundingBox().diagonal(), 100 );

    MR::Mesh toothCopy1;
    if ( cachedTooth )
        toothCopy1 = std::move( *cachedTooth );
    else
        toothCopy1 = prepareTooth( tooth1 );
    MR::Mesh toothCopy2 = prepareTooth( tooth2 );
    auto plane1 = MR::Plane3f::fromDirAndPt( -dir, center1 );
    auto plane2 = MR::Plane3f::fromDirAndPt( dir, center2 );

    filler = getContourMesh(
        planeMesh1, toothCopy1, plane1, plane2, tooth1.basis, tooth1.xf, params, occlusalDir1, alongArch, tooth1 );
    filler.addMesh( getContourMesh(
        planeMesh2, toothCopy2, plane2, plane1, tooth2.basis, tooth2.xf, params, occlusalDir2, -alongArch, tooth2 ) );

    bool useConvexBuildMethod = MLHelpers::getConfig<bool, "technical.Export.UseConvexToBuildSolidModel">();
    if ( useConvexBuildMethod )
    {
        filler = MR::makeConvexHull( filler );
    }
    else
    {
        auto holes = filler.topology.findHoleRepresentiveEdges();
        assert( holes.size() == 2 );

        auto edge1 = holes[0];
        auto edge2 = holes[1];

        MR::stitchHoles( filler, edge1, edge2, { MR::getVerticalStitchMetric( filler, dir ) } );
    }

    cachedTooth = std::move( toothCopy2 );
    return filler;
}

MR::Expected<MR::Mesh> makeConvexAnatomicFillerCashed(
    const DentalGeneration::ToothData& tooth1, const DentalGeneration::ToothData& tooth2,
    const MR::Vector3f& occlusalDir1, const MR::Vector3f& occlusalDir2, const AnatomicFillerParams& params,
    std::optional<MR::Mesh> cachedTooth )
{
    MR::Mesh filler;
    const auto center1 = tooth1.xf( tooth1.mesh->getBoundingBox().center() );
    const auto center2 = tooth2.xf( tooth2.mesh->getBoundingBox().center() );
    const auto alongArch = toothToToothVector( center1, center2, params.occlusalDir );
    const auto dir = alongArch.normalized();

    auto planeMesh1 = GeometryUtils::makeCircle( center1, -dir, tooth1.mesh->getBoundingBox().diagonal(), 100 );
    auto planeMesh2 = GeometryUtils::makeCircle( center2, dir, tooth2.mesh->getBoundingBox().diagonal(), 100 );

    MR::Mesh toothCopy1;
    if ( cachedTooth )
        toothCopy1 = std::move( *cachedTooth );
    else
    {
        toothCopy1 = MR::makeConvexHull( prepareTooth( tooth1 ) );
    }
    MR::Mesh toothCopy2 = MR::makeConvexHull( prepareTooth( tooth2 ) );
    auto plane1 = MR::Plane3f::fromDirAndPt( -dir, center1 );
    auto plane2 = MR::Plane3f::fromDirAndPt( dir, center2 );

    filler = getContourMesh(
        planeMesh1, toothCopy1, plane1, plane2, tooth1.basis, tooth1.xf, params, occlusalDir1, alongArch, tooth1 );
    filler.addMesh( getContourMesh(
        planeMesh2, toothCopy2, plane2, plane1, tooth2.basis, tooth2.xf, params, occlusalDir2, -alongArch, tooth2 ) );

    bool useConvexBuildMethod = MLHelpers::getConfig<bool, "technical.Export.UseConvexToBuildSolidModel">();
    if ( useConvexBuildMethod )
    {
        filler = MR::makeConvexHull( filler );
    }
    else
    {
        auto holes = filler.topology.findHoleRepresentiveEdges();

        assert( holes.size() == 2 );

        auto edge1 = holes[0];
        auto edge2 = holes[1];

        MR::stitchHoles( filler, edge1, edge2, { MR::getVerticalStitchMetric( filler, dir ) } );
    }

    cachedTooth = std::move( toothCopy2 );
    return filler;
}

struct FillerSectionVerts
{
    MR::VertBitSet nearTooth1;
    MR::VertBitSet nearTooth2;
};

// The sections of a filler are the two ends of its body along the axis between the teeth; the band width keeps
// the correction away from the middle of the wall, which has to stay in the air to fill the embrasure.
FillerSectionVerts findFillerSectionVerts(
    const MR::Mesh& filler, const MR::Vector3f& toothToToothDir, const float sectionBandWidth )
{
    const auto& validVerts = filler.topology.getValidVerts();
    float minAlongDir = FLT_MAX;
    float maxAlongDir = -FLT_MAX;
    for ( const auto v : validVerts )
    {
        const float alongDir = MR::dot( filler.points[v], toothToToothDir );
        minAlongDir = std::min( minAlongDir, alongDir );
        maxAlongDir = std::max( maxAlongDir, alongDir );
    }

    FillerSectionVerts sectionVerts{
        MR::VertBitSet( filler.topology.vertSize() ), MR::VertBitSet( filler.topology.vertSize() ) };
    for ( const auto v : validVerts )
    {
        const float alongDir = MR::dot( filler.points[v], toothToToothDir );
        if ( alongDir < minAlongDir + sectionBandWidth )
            sectionVerts.nearTooth1.set( v );
        else if ( alongDir > maxAlongDir - sectionBandWidth )
            sectionVerts.nearTooth2.set( v );
    }
    return sectionVerts;
}

// Cotan weights are negative on obtuse triangles, so a badly shaped filler can make the solution blow up.
// The pull is the only thing forcing the solve, so no vertex has a reason to travel much farther than it.
bool isDeformedFillerSane(
    const MR::Mesh& filler, const MR::VertCoords& deformedPoints, const float maxPullShift,
    const float allowedShiftToPullRatio )
{
    const float maxAllowedShiftSq = MR::sqr( maxPullShift * allowedShiftToPullRatio );
    for ( const auto v : filler.topology.getValidVerts() )
    {
        const MR::Vector3f shift = deformedPoints[v] - filler.points[v];
        if ( !shift.isFinite() || shift.lengthSq() > maxAllowedShiftSq )
            return false;
    }
    return true;
}

struct PulledFillerSections
{
    MR::VertCoords points;
    MR::VertBitSet pulledVerts;
    MR::VertBitSet wallVerts; // the part of the filler standing in the air, the only one free to be deformed
};

PulledFillerSections pullFillerSections(
    const MR::Mesh& filler, const DentalGeneration::ToothData& tooth1, const DentalGeneration::ToothData& tooth2,
    const MR::Vector3f& toothToToothDir, const CaseExport::FillerProfileProjectionParams& projectionParams )
{
    const FillerSectionVerts sectionVerts =
        findFillerSectionVerts( filler, toothToToothDir, projectionParams.sectionBandWidth );
    const ToothProjection toothProjection1 = makeToothProjection( tooth1, toothToToothDir );
    const ToothProjection toothProjection2 = makeToothProjection( tooth2, toothToToothDir );

    PulledFillerSections pulled{
        filler.points, MR::VertBitSet( filler.topology.vertSize() ), filler.topology.getValidVerts() };

    // the projections dominate this pass, so the per-vertex verdicts are gathered into plain arrays in parallel
    // and folded into the bitsets afterwards
    MR::Vector<char, MR::VertId> isBuried( filler.topology.vertSize(), 0 );
    MR::Vector<char, MR::VertId> isPulled( filler.topology.vertSize(), 0 );
    MR::BitSetParallelFor(
        filler.topology.getValidVerts(),
        [&]( MR::VertId v )
        {
            const MR::Vector3f& point = filler.points[v];
            isBuried[v] =
                isPointInsideTooth( point, toothProjection1 ) || isPointInsideTooth( point, toothProjection2 );

            const ToothProjection* sectionTooth = nullptr;
            if ( sectionVerts.nearTooth1.test( v ) )
                sectionTooth = &toothProjection1;
            else if ( sectionVerts.nearTooth2.test( v ) )
                sectionTooth = &toothProjection2;
            if ( !sectionTooth )
                return;

            const MR::Vector3f pulledPoint = pullPointOntoTooth( point, *sectionTooth, projectionParams );
            if ( pulledPoint == point )
                return;
            pulled.points[v] = pulledPoint;
            isPulled[v] = true;
        } );

    for ( const auto v : filler.topology.getValidVerts() )
    {
        if ( isBuried[v] )
            pulled.wallVerts.reset( v );
        if ( isPulled[v] )
            pulled.pulledVerts.set( v );
    }

    return pulled;
}

// Pulls the protruding sections of the finished filler onto their teeth in one solve, so the laplacian carries
// the shift over the wall and the two sides stay a single smooth surface.
void pullFillerSectionsOntoTeeth(
    MR::Mesh& filler, const DentalGeneration::ToothData& tooth1, const DentalGeneration::ToothData& tooth2,
    const MR::Vector3f& occlusalDir, const CaseExport::FillerProfileProjectionParams& projectionParams )
{
    const auto center1 = tooth1.xf( tooth1.mesh->getBoundingBox().center() );
    const auto center2 = tooth2.xf( tooth2.mesh->getBoundingBox().center() );
    const auto toothToToothDir = toothToToothVector( center1, center2, occlusalDir ).normalized();

    PulledFillerSections pulled = pullFillerSections( filler, tooth1, tooth2, toothToToothDir, projectionParams );
    if ( pulled.pulledVerts.none() )
        return;

    // the deformation is confined to the wall, so the parts buried in the teeth keep holding the filler in place
    MR::VertBitSet laplacianRegion = pulled.pulledVerts;
    MR::expand( filler.topology, laplacianRegion, projectionParams.smoothingHops );
    laplacianRegion &= pulled.wallVerts;
    laplacianRegion |= pulled.pulledVerts;

    // the laplacian needs a fixed vertex in every component it touches; a detached piece left by the occlusal
    // heal can be covered whole, and dropping just that piece keeps the solve for the rest of the filler
    MR::MeshComponents::excludeFullySelectedComponents( filler, laplacianRegion );

    float maxPullShift = 0.0f;
    for ( const auto v : pulled.pulledVerts )
        maxPullShift = std::max( maxPullShift, ( pulled.points[v] - filler.points[v] ).length() );

    MR::VertCoords deformedPoints;
    if ( laplacianRegion.none() )
    {
        deformedPoints = std::move( pulled.points );
    }
    else
    {
        deformedPoints = filler.points;
        MR::Laplacian laplacian( filler.topology, deformedPoints );
        laplacian.init( laplacianRegion, MR::EdgeWeights::Cotan, MR::VertexMass::NeiArea );
        for ( const auto v : pulled.pulledVerts& laplacianRegion )
            laplacian.fixVertex( v, pulled.points[v] );
        laplacian.apply();

        if ( !isDeformedFillerSane( filler, deformedPoints, maxPullShift, projectionParams.allowedShiftToPullRatio ) )
        {
            Logs::warn( "Filler profile projection: the laplacian blew up, the protruding points are snapped instead" );
            deformedPoints = std::move( pulled.points );
        }
        else
        {
            // a component the solve had to drop still gets its correction, just snapped instead of smoothed
            for ( const auto v : pulled.pulledVerts - laplacianRegion )
                deformedPoints[v] = pulled.points[v];
        }
    }

    filler.points = std::move( deformedPoints );
    filler.invalidateCaches();
}

void smoothAnatomicFiller( MR::Mesh& filler )
{
    auto faces = filler.topology.getValidFaces();
    MR::SubdivideSettings subSettings;
    subSettings.maxEdgeLen = MLHelpers::getConfig<float, "technical.Export.SmoothFillerParams.SubdivideEdgeLen">();
    subSettings.maxEdgeSplits = MLHelpers::getConfig<int, "technical.Export.SmoothFillerParams.SubdivideEdgeSplits">();
    subSettings.region = &faces;
    subSettings.maxDeviationAfterFlip = 0.1f;
    subSettings.smoothMode = false;
    MR::subdivideMesh( filler, subSettings );
    filler.invalidateCaches();
    auto verts = filler.topology.getValidVerts();
    MR::MeshRelaxParams relaxParams;
    relaxParams.region = &verts;
    relaxParams.iterations = MLHelpers::getConfig<int, "technical.Export.SmoothFillerParams.RelaxIterationsCount">();
    MR::relax( filler, relaxParams );
}

MR::Expected<std::vector<MR::Mesh>> makeAllAnatomicFillers(
    const std::vector<DentalGeneration::ToothData>& teeth, const std::vector<MR::Vector3f> occlusalDirections,
    const DentalGeneration::FillerParams& params, const CaseExport::FillerTransforms& fillerTransforms,
    const CaseExport::FillerParams& options )
{
    if ( teeth.size() != occlusalDirections.size() )
        Logs::error( "teeth and occlusal directions mismatches" );
    std::vector<MR::Mesh> res( teeth.size() - 1 );
    std::optional<MR::Mesh> cachedTooth;
    for ( int i = 0; i < teeth.size() - 1; ++i )
    {
        AnatomicFillerParams localParams = { params };
        localParams.progress = MR::subprogress(
            params.progress, float( i ) / ( teeth.size() - 1 ), float( i + 1 ) / ( teeth.size() - 1 ) );
        localParams.verticalMargin = MLHelpers::getConfig<float, "technical.Export.Fillers.VerticalMargin">();
        localParams.horizontalMargin = MLHelpers::getConfig<float, "technical.Export.Fillers.HorizontalMargin">();
        localParams.pointsCount = MLHelpers::getConfig<int, "technical.Export.Fillers.PointsCount">();
        localParams.fillerTransforms = fillerTransforms;
        localParams.profileProjection = options.profileProjection_;

        MR::Expected<MR::Mesh> fillerMesh;
        auto cachedToothPrevious = cachedTooth;
        if ( options.generationMode_ == CaseExport::FillerGenerationMode::Contours )
        {
            fillerMesh = makeContoursAnatomicFillerCached(
                teeth[i], teeth[i + 1], occlusalDirections[i], occlusalDirections[i + 1], localParams, cachedTooth );
        }
        else if ( options.generationMode_ == CaseExport::FillerGenerationMode::LowProfileContours )
        {
            fillerMesh = makeLowProfileContoursAnatomicFillerCashed(
                teeth[i], teeth[i + 1], occlusalDirections[i], occlusalDirections[i + 1], localParams, cachedTooth,
                options );
        }
        else if ( options.generationMode_ == CaseExport::FillerGenerationMode::ConvexHull )
        {
            fillerMesh = makeConvexAnatomicFillerCashed(
                teeth[i], teeth[i + 1], occlusalDirections[i], occlusalDirections[i + 1], localParams, cachedTooth );
        }
        if ( !fillerMesh.has_value() )
            return MR::unexpected( fillerMesh.error() );
        res[i] = std::move( *fillerMesh );

        if ( options.fixOcclusalSurfaceOverlap_ )
        {
            auto fillerRes = healFillerCached(
                res[i], teeth[i], teeth[i + 1], occlusalDirections[i], occlusalDirections[i + 1],
                cachedToothPrevious.has_value() ? cachedToothPrevious.value() : *teeth[i].mesh,
                cachedTooth.has_value() ? cachedTooth.value() : *teeth[i + 1].mesh, options );

            if ( !fillerRes.has_value() )
                return MR::unexpected( fillerRes.error() );
            res[i] = std::move( *fillerRes );
        }

        smoothAnatomicFiller( res[i] );

        // after the subdivision the wall has enough vertices for the laplacian, and no relax follows to undo the pull
        if ( options.profileProjection_.mode == CaseExport::FillerProfileProjectionMode::BuiltFillerSections )
            pullFillerSectionsOntoTeeth(
                res[i], teeth[i], teeth[i + 1], params.occlusalDir, options.profileProjection_ );

        if ( options.relaxSelfIntersections_ )
        {
            const auto& relaxParams = MLHelpers::getConfig<
                FixSelfIntersections::RelaxSelfIntersectionsParams,
                "technical.Export.FillersHealer.RelaxSelfIntersectionsParams">();
            FixSelfIntersections::relaxSelfIntersections( res[i], relaxParams );
        }
    }
    return res;
}

} // namespace

namespace CaseExport
{

// Function from chat GPT as is
std::vector<std::vector<ToothID>> buildUniqueFillerPaths(
    const std::vector<std::pair<ToothID, ToothID>>& requestedFillers )
{
    auto edgeKey = []( int a, int b ) -> long long
    {
        if ( a > b )
            std::swap( a, b );
        return ( static_cast<long long>( a ) << 32 ) | static_cast<unsigned>( b );
    };

    // adjacency
    std::unordered_map<int, std::vector<int>> adj;
    for ( const auto& [toothA, toothB] : requestedFillers )
    {
        const int a = toothA.index();
        const int b = toothB.index();
        adj[a].push_back( b );
        adj[b].push_back( a );
    }

    // mark used edges by 64-bit normalized key
    std::unordered_set<long long> used;

    std::vector<std::vector<ToothID>> result;

    for ( const auto& [u, nbrs] : adj )
    {
        for ( int v : nbrs )
        {
            long long ek = edgeKey( u, v );
            if ( used.count( ek ) )
                continue;

            // start a new path with edge (u,v)
            std::vector<int> path;
            path.push_back( u );
            path.push_back( v );
            used.insert( ek );

            // extend forward from v
            int prev = u, cur = v;
            while ( true )
            {
                bool extended = false;
                for ( int nb : adj[cur] )
                {
                    long long ek2 = edgeKey( cur, nb );
                    if ( nb != prev && !used.count( ek2 ) )
                    {
                        path.push_back( nb );
                        used.insert( ek2 );
                        prev = cur;
                        cur = nb;
                        extended = true;
                        break;
                    }
                }
                if ( !extended )
                    break;
            }

            // extend backward from u
            prev = v;
            cur = u;
            while ( true )
            {
                bool extended = false;
                for ( int nb : adj[cur] )
                {
                    long long ek2 = edgeKey( cur, nb );
                    if ( nb != prev && !used.count( ek2 ) )
                    {
                        path.insert( path.begin(), nb );
                        used.insert( ek2 );
                        prev = cur;
                        cur = nb;
                        extended = true;
                        break;
                    }
                }
                if ( !extended )
                    break;
            }

            // convert back to ToothID
            std::vector<ToothID> toothPath;
            toothPath.reserve( path.size() );
            for ( int idx : path )
                toothPath.push_back( ToothID::fromIndex( idx ) );
            result.push_back( std::move( toothPath ) );
        }
    }

    return result;
}

} // namespace CaseExport

namespace
{

MR::Plane3f sGetFillerCuttingPlane(
    const DataModel::PrintableModel& initPrintableModel, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const StageAndJaw& stageAndJaw )
{
    const MR::AffineXf3f toModelMeshXf = initPrintableModel.xf().inverse();
    return CaseExport::getExportObjectCuttingPlane(
        *initPrintableModel.meshPtr(), initPrintableModel.getRegions().bottom,
        toModelMeshXf.linearOnly( DataModel::getJawOcclusalDirectionLocal( jawPair, stageAndJaw.jawType ) ) );
}

// to avoid protrusion from the bottom side of the printable model
void sCutFillerMeshWithPlane(
    MR::Mesh& fillerMesh, const DataModel::PrintableModel& initPrintableModel, const MR::Plane3f& planeToCut,
    const StageAndJaw& stageAndJaw )
{
    const MR::AffineXf3f toModelMeshXf = initPrintableModel.xf().inverse();

    fillerMesh.transform( toModelMeshXf );

    const MR::Vector3f fillerBottomPoint = GeometryUtils::getTopPoint( -planeToCut.n, fillerMesh );
    if ( planeToCut.distance( fillerBottomPoint ) < 0.f )
    {
        MR::Mesh initFillerMesh = fillerMesh; // backup copy

        MR::TrimWithPlaneParams trimParams;
        trimParams.plane = planeToCut;
        MR::trimWithPlane( fillerMesh, trimParams );

        const std::vector<MR::EdgeId> holesEdges = fillerMesh.topology.findHoleRepresentiveEdges();
        if ( auto maybeFillRes = MR::fillContours2D( fillerMesh, holesEdges ); !maybeFillRes )
        {
            const std::string errorStr = fmt::format(
                "Failed to fill holes after trim fillers with plane on {}: {}", toString( stageAndJaw ),
                maybeFillRes.error() );
            Logs::error( "{}", errorStr );
            fillerMesh = std::move( initFillerMesh ); // fallback
        }
    }

    fillerMesh.transform( toModelMeshXf.inverse() ); // back
}

float sFillerToToothMaxGap()
{
    return MLHelpers::getConfig<float, "technical.Export.FillerToToothMaxGap">();
}

// a filler fills the space between teeth, so a component of it that reaches none is gingiva, not filler
void dropFillerComponentsAwayFromTeeth( const MR::Mesh& modelMesh, DataModel::PrintableModelRegions& regions )
{
    MR::FaceBitSet toothFaces;
    for ( const auto& crownIt : regions.crowns )
        toothFaces |= *crownIt;
    for ( const auto& attachmentIt : regions.attachments )
        toothFaces |= *attachmentIt;

    if ( toothFaces.none() || regions.fillers.none() )
        return;

    // the tooth region reaches only a little past the margin line, the filler may meet the tooth below it
    const float maxGap = sFillerToToothMaxGap();
    const auto fillerComponents = MR::MeshComponents::getAllComponents( { modelMesh, &regions.fillers } );
    const MR::FaceBitSet allFillers = regions.fillers;
    const MR::MeshPart teethPart{ modelMesh, &toothFaces };
    MR::FaceBitSet nearTeeth = toothFaces;
    MR::dilateRegion( modelMesh, nearTeeth, maxGap );

    for ( const auto& component : fillerComponents )
    {
        if ( ( component & nearTeeth ).any() )
            continue;
        // a filler the boolean failed to unite is appended as a mesh component of its own, no surface leads to it
        const bool appendedApart =
            ( MR::MeshComponents::getComponent( { modelMesh }, component.find_first() ) - allFillers ).none();
        if ( appendedApart &&
             MR::findDistance( { modelMesh, &component }, teethPart, nullptr, MR::sqr( maxGap ) ).distSq <
                 MR::sqr( maxGap ) )
            continue;

        regions.fillers -= component;
        Logs::warn(
            "Filler component of {} faces stays farther than {} mm from every tooth on the printable model, dropped from the fillers region",
            component.count(), maxGap );
    }
}

} // namespace

namespace CaseExport
{
std::optional<std::vector<DataModel::FillerGeometry>> generateFillers(
    const std::shared_ptr<DataModel::PrintableModel> initPrintableModel,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const MR::ProgressCallback progressCallback, const FillerTransforms& fillerTransforms,
    const FillerParams& fillerParams, const std::vector<std::pair<ToothID, ToothID>>& requestedFillers )
{
    if ( !initPrintableModel || initPrintableModel->hasFillers() )
    {
        return std::nullopt;
    }

    std::vector<DataModel::FillerGeometry> fillers; // result

    const auto teeth = getTeethPresentedForExport( jawPair, stageAndJaw.stageIndex, stageAndJaw.jawType );
    if ( const int teethCount = teeth.count(); teethCount < 2 )
    {
        Logs::error(
            "Not enough teeth to generate fillers for {}; expected at least 2, found {}", toString( stageAndJaw ),
            teethCount );
        return fillers; // 1 tooth = empty fillers object but not an error
    }

    const MR::Plane3f planeToCut = sGetFillerCuttingPlane( *initPrintableModel, jawPair, stageAndJaw );

    const std::vector<std::vector<ToothID>> teethChains = buildUniqueFillerPaths( requestedFillers );
    int processedChain = 0;

    for ( const auto& teethChain : teethChains )
    {
        std::vector<DentalGeneration::ToothData> teethData;
        for ( const auto& tid : teethChain )
        {
            const auto& tooth = teeth[tid];
            assert( tooth );
            DentalGeneration::ToothData toothData{
                .mesh = tooth->sharedMesh(),
                .basis =
                    { MR::Matrix3f::fromColumns(
                          tooth->getMesialDirection(), tooth->getBuccalDirection(), tooth->getOcclusalDirection() ),
                      tooth->meshPtr()->findCenterFromFaces() },
                .xf = DataModel::calcToothStageTransform( jawPair, tid, stageAndJaw.stageIndex ) };
            teethData.push_back( toothData );
        }

        DentalGeneration::FillerParams params;
        params.occlusalDir = DataModel::getJawOcclusalDirectionLocal( jawPair, stageAndJaw.jawType );
        params.progress = MR::subprogress( progressCallback, processedChain++, teethChains.size() );

        std::vector<MR::Vector3f> occlusalDirections;
        for ( const auto& tid : teethChain )
        {
            const auto& tooth = teeth[tid];
            occlusalDirections.push_back( tooth->getOcclusalDirection() );
        }
        auto maybeFillerMeshes =
            makeAllAnatomicFillers( teethData, occlusalDirections, params, fillerTransforms, fillerParams );

        if ( !maybeFillerMeshes )
        {
            Logs::error(
                "Failed to generate fillers for {}; error: {}", toString( stageAndJaw ), maybeFillerMeshes.error() );
            return std::nullopt;
        }

        std::vector<MR::Mesh> fillerMeshes = std::move( *maybeFillerMeshes );

        if ( teethChain.size() <= fillerMeshes.size() )
        {
            Logs::error(
                "Wrong number of fillers generated for {}; expected max {} fillers, found {}", toString( stageAndJaw ),
                teeth.count() - 1, fillerMeshes.size() );
            return std::nullopt;
        }

        // EK: we want to cut all fillers here because they can be non-merged to the PM automatically
        for ( MR::Mesh& fillerMesh : fillerMeshes )
        {
            sCutFillerMeshWithPlane( fillerMesh, *initPrintableModel, planeToCut, stageAndJaw );
        }

        // the i-th filler stands between the i-th tooth of the chain and the next one
        for ( int i = 0; i < fillerMeshes.size(); ++i )
            fillers.push_back(
                { .mesh = std::move( fillerMeshes[i] ), .first = teethChain[i], .second = teethChain[i + 1] } );
    }

    return fillers;
}

std::vector<DataModel::FillerGeometry> generateManualFillers(
    const std::shared_ptr<DataModel::PrintableModel> initPrintableModel,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const MR::ProgressCallback progressCallback )
{
    if ( !initPrintableModel || initPrintableModel->hasFillers() )
    {
        return {};
    }

    std::vector<DataModel::FillerGeometry> fillers; // result

    const MR::Plane3f planeToCut = sGetFillerCuttingPlane( *initPrintableModel, jawPair, stageAndJaw );

    auto jaw = DataModel::getJaw( jawPair, stageAndJaw.jawType );
    std::vector<std::shared_ptr<DataModel::FillerData>> fillerDataObjs = DataModel::getFillerDataObjects( jaw );
    for ( auto& fillerData : fillerDataObjs )
    {
        MR::ProgressCallback subProgressCallback =
            MR::subprogress( progressCallback, &fillerData - &fillerDataObjs.front(), fillerDataObjs.size() );
        if ( fillerData->data.stagesRange.stageStart <= stageAndJaw.stageIndex &&
             stageAndJaw.stageIndex <= fillerData->data.stagesRange.stageEnd )
        {
            MR::Mesh fillerMesh = makeManualFillerMesh( *fillerData, stageAndJaw.stageIndex );
            sCutFillerMeshWithPlane( fillerMesh, *initPrintableModel, planeToCut, stageAndJaw );

            auto [id1, id2] = fillerData->getToothPairId();
            fillers.push_back( { .mesh = std::move( fillerMesh ), .first = id1, .second = id2, .manual = true } );
        }
    }

    return fillers;
}

ManualFillersInfo generateManualFillersInfo(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw )
{
    ManualFillersInfo info;
    auto jaw = DataModel::getJaw( jawPair, stageAndJaw.jawType );
    std::vector<std::shared_ptr<DataModel::FillerData>> fillerDataObjs = DataModel::getFillerDataObjects( jaw );

    for ( auto& fillerData : fillerDataObjs )
    {
        if ( fillerData->data.stagesRange.stageStart <= stageAndJaw.stageIndex &&
             stageAndJaw.stageIndex <= fillerData->data.stagesRange.stageEnd )
        {
            auto [id1, id2] = fillerData->getToothPairId();

            info.emplace_back(
                fillerData->data.sideA, fillerData->data.sideB, fillerData->data.sideI,
                std::pair<ToothID, ToothID>{ id1, id2 } );
        }
    }

    return info;
}

std::optional<DataModel::PrintableModelExtension> mergeFillersWithPrintableModel(
    const std::shared_ptr<DataModel::PrintableModel> initPrintableModel,
    const std::shared_ptr<DataModel::JawPair>& /*jawPair*/, const std::shared_ptr<DataModel::Fillers> initFillers,
    const StageAndJaw& stageAndJaw, const MR::ProgressCallback progressCallback )
{
    if ( !initPrintableModel || initPrintableModel->hasFillers() )
    {
        return std::nullopt;
    }

    if ( initFillers )
    {
        std::vector<std::shared_ptr<MR::Mesh>> fillersMeshHolder;
        std::vector<const MR::Mesh*> fillersMeshes;
        std::vector<const MR::Mesh*> cleanFillersMeshes;
        std::vector<std::pair<std::string, const MR::Mesh*>> selfIntersectingFillers;
        for ( const auto& filler : initFillers->children() )
        {
            if ( const auto fillerObj = std::dynamic_pointer_cast<DataModel::Filler>( filler );
                 fillerObj && fillerObj->meshPtr() )
            {
                const auto& fillersRelaxSelfIntersectionsParams = MLHelpers::getConfig<
                    FixSelfIntersections::RelaxSelfIntersectionsParams,
                    "technical.Export.FillersHealer.RelaxSelfIntersectionsParams">();
                auto copyFillerMesh = std::make_shared<MR::Mesh>( *fillerObj->meshPtr() );
                if ( FixSelfIntersections::relaxSelfIntersections(
                         *copyFillerMesh, fillersRelaxSelfIntersectionsParams ) )
                    cleanFillersMeshes.push_back( copyFillerMesh.get() );
                else
                    selfIntersectingFillers.emplace_back( fillerObj->name(), copyFillerMesh.get() );
                fillersMeshHolder.push_back( copyFillerMesh );
                fillersMeshes.push_back( copyFillerMesh.get() );
            }
        }

        if ( !fillersMeshes.empty() )
        {
            const bool canRetry = !selfIntersectingFillers.empty() && !cleanFillersMeshes.empty();
            auto maybeFillersMesh = MR::uniteManyMeshes(
                fillersMeshes,
                { .progressCb = canRetry ? MR::subprogress( progressCallback, 0.f, 0.5f ) : progressCallback } );
            // a filler still crossing itself can fail the union of all: the clean ones are united first, and each
            // of the others joins them only if its own union succeeds
            if ( !maybeFillersMesh && canRetry && maybeFillersMesh.error() != MR::stringOperationCanceled() )
            {
                Logs::warn(
                    "Failed to merge fillers' meshes; for {}, error: {}; merging them again, the self-intersecting "
                    "ones one by one",
                    toString( stageAndJaw ), maybeFillersMesh.error() );
                maybeFillersMesh = MR::uniteManyMeshes(
                    cleanFillersMeshes, { .progressCb = MR::subprogress( progressCallback, 0.5f, 1.f ) } );
                for ( const auto& [name, mesh] : selfIntersectingFillers )
                {
                    if ( !maybeFillersMesh )
                        break;
                    if ( auto withFiller = MR::uniteManyMeshes( { &*maybeFillersMesh, mesh } ) )
                        maybeFillersMesh = std::move( withFiller );
                    else
                        Logs::warn(
                            "Filler {} left out of the merge for {}, error: {}", name, toString( stageAndJaw ),
                            withFiller.error() );
                }
            }
            if ( maybeFillersMesh )
            {
                MR::Mesh fillersMesh = std::move( *maybeFillersMesh );
                const MR::AffineXf3f toModelMeshXf = initPrintableModel->xf().inverse();
                const MR::Mesh& initModelMesh = *initPrintableModel->meshPtr();
                DataModel::PrintableModelRegions finalModelRegions = initPrintableModel->getRegions(); // init
                MR::BooleanResultMapper mapper;

                auto dentalBooleanParams = MLHelpers::getConfig<
                    DentalBoolean::DentalBooleanWithMeshHealingParams,
                    "technical.PrintableModelGenerator.DentalBooleanWithMeshHealingParams">();

                const DentalBoolean::MeshHealedCallback updateInitModelRegionsAfterHealing =
                    DentalBoolean::followHealing( finalModelRegions );

                if ( auto boolRes = DentalBoolean::dentalBooleanWithMeshHealing(
                         initModelMesh, fillersMesh, MR::BooleanOperation::Union, &toModelMeshXf, &mapper, {},
                         dentalBooleanParams, {}, updateInitModelRegionsAfterHealing, {}, &finalModelRegions.bottom ) )
                {
                    MR::Mesh finalModelMesh = std::move( boolRes.mesh );

                    finalModelRegions.update( mapper, MR::BooleanResultMapper::MapObject::A );
                    finalModelRegions.fillers |=
                        mapper.map( fillersMesh.topology.getValidFaces(), MR::BooleanResultMapper::MapObject::B );
                    dropFillerComponentsAwayFromTeeth( finalModelMesh, finalModelRegions );

                    // the regions mapped through the booleans are exact, no carrying by proximity is needed
                    return DataModel::PrintableModelExtension{
                        .mesh = std::move( finalModelMesh ),
                        .regions = std::move( finalModelRegions ),
                        .addsFillers = true };
                }
                else
                {
                    Logs::error(
                        "Failed to merge printable model with fillers; for {}, error: {}", toString( stageAndJaw ),
                        boolRes.errorString );
                }
            }
            else
            {
                Logs::error(
                    "Failed to merge fillers' meshes; for {}, error: {}", toString( stageAndJaw ),
                    maybeFillersMesh.error() );
            }
        }
    }

    return std::nullopt;
}

} // namespace CaseExport
