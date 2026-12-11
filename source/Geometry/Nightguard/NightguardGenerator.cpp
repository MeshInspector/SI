#include "NightguardGenerator.h"

#include "Geometry/AngleUtils.h"
#include "Geometry/DividedTrimLine.h"
#include "Geometry/GeometryDumper.h"
#include "Geometry/MeshFixingUtils.h"
#include "Geometry/MeshGeometryUtils.h"

#include "Utils/Logs.h"

#include "MRMesh/MRBestFit.h"
#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRBox.h"
#include "MRMesh/MRConvexHull.h"
#include "MRMesh/MRMeshBoolean.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRMeshMeshDistance.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRMeshRelax.h"
#include "MRMesh/MRMeshSubdivide.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRVoxels/MRBoolean.h"
#include "MRVoxels/MRFixUndercuts.h"
#include "MRVoxels/MROffset.h"

namespace
{
const int minTrimlineLenght = 3;
const float almostOne = .9f;
const float cTouchTolerance = .01f;
const float cMaxImprintProjectionDistance = 2.f;
} // namespace

namespace Geometry
{

namespace Nightguard
{

void resampleTrimline( std::vector<MR::Vector3f>& trimline, size_t targetNum )
{
    size_t length = trimline.size();
    if ( length < minTrimlineLenght || length < targetNum )
    {
        return;
    }
    if ( trimline.front() == trimline.back() )
        trimline.pop_back();

    size_t takeEach = length / targetNum;
    std::vector<MR::Vector3f> result;
    result.push_back( trimline.front() );
    for ( size_t i = 0; i < length - 1; i++ )
    {
        if ( i % takeEach == 0 )
            result.push_back( trimline[i] );
    }
    result.push_back( trimline.front() );
    trimline = std::move( result );
}

std::vector<MR::MeshTriPoint> detectTrimline(
    const GeneratorInput& input, MR::FaceBitSet crownPart, const MR::Mesh& draft )
{
    const MR::Mesh& scan = *input.scan;
    MR::EdgeLoops edgeLoops = MR::findLeftBoundary( scan.topology, crownPart );
    if ( edgeLoops.size() != 1 )
    {
        Logs::error( "Mesh has {} boundaries. One expected.", edgeLoops.size() );
        return {};
    }
    MR::EdgeLoop edges = edgeLoops.front();
    if ( edges.size() < minTrimlineLenght )
    {
        Logs::error( "Mesh boundary has {} edges.", edges.size() );
        return {};
    }

    std::vector<MR::MeshTriPoint> contour;
    for ( const auto& e : edges )
    {
        MR::MeshTriPoint mtp( scan.topology, scan.topology.org( e ) );
        contour.push_back( mtp );
    }
    if ( contour.size() )
    {
        contour.push_back( contour[0] );
    }

    if ( !GeometryUtils::smoothContourOnMesh( scan, contour ) )
    {
        Logs::info( "Failed to smooth points contour {}", contour.size() );
    }

    std::vector<MR::Vector3f> points;
    points.reserve( contour.size() );
    for ( auto& mtp : contour )
    {
        points.push_back( scan.triPoint( mtp ) );
    }

    const auto& [buccalBitSet, lingualBitSet] =
        Geometry::extractDividedTrimLine( points, input.occlusalDirection, input.facialDirection ).verts;

    MR::PointAccumulator accumulator;
    for ( auto& unit : input.units )
        if ( unit.crownPart.count() > 0 )
            accumulator.addPoint( scan.computeBoundingBox( &unit.crownPart ).center() );

    MR::Plane3f plane = accumulator.getBestPlanef();
    plane = plane.normalized();
    if ( MR::dot( plane.n, input.occlusalDirection ) < 0.f )
        plane = -plane;

    plane.d -= input.settings.apicalPlaneShiftForFrontTrimlinePoints;

    for ( size_t i : buccalBitSet )
    {
        auto& p = points[i];
        auto p_dir = p - input.origin;
        float dot = MR::dot( p_dir, input.facialDirection );
        if ( dot > 0.f )
            if ( plane.distance( p ) < 0.f )
            {
                p = plane.project( p );
            }
    }

    resampleTrimline( points, input.settings.trimLinePointsNumber );
    {
        const MR::VertBitSet& allDraftVerts = draft.topology.getValidVerts();
        MR::VertBitSet draftVertsAboveScan( allDraftVerts.size() );
        float ignoreDistanceForDraftPartAboveScan =
            std::min( input.settings.ignoreDistanceForDraftPartAboveScan, input.settings.thickness * almostOne );
        const float ignoreDistanceForDraftPartAboveScanSq =
            ignoreDistanceForDraftPartAboveScan * ignoreDistanceForDraftPartAboveScan;
        for ( const auto& i : allDraftVerts )
        {
            auto& p = draft.points[i];

            if ( auto projRes = scan.projectPoint( p ) )
            {
                if ( projRes.distSq < ignoreDistanceForDraftPartAboveScanSq )
                {
                    continue;
                }
                if ( scan.isOutsideByProjNorm( p, projRes ) )
                {
                    draftVertsAboveScan.set( i );
                }
            }
        }
        MR::FaceBitSet draftPartAboveScan = MR::getInnerFaces( draft.topology, draftVertsAboveScan );
        MR::shrink( draft.topology, draftPartAboveScan, input.settings.expandShrinkLarge );
        GeometryUtils::expandShrink( draft.topology, draftPartAboveScan, input.settings.expandShrink );

        std::vector<MR::MeshTriPoint> trimline;
        for ( size_t i = 0; i < points.size(); i++ )
        {
            auto& p = points[i];
            MR::MeshProjectionResult meshProjRes = draft.projectPoint( p, FLT_MAX, &draftPartAboveScan );
            if ( meshProjRes )
            {
                trimline.push_back( meshProjRes.mtp( draft.topology ) );
            }
        }
        if ( GeometryUtils::smoothContourOnMesh(
                 { draft, &draftPartAboveScan }, trimline, { input.settings.smoothTrimlineIterations, 1, 1 } ) )
        {
            Logs::info( "Detected {} points contour", trimline.size() );
            return trimline;
        }
    }

    Logs::error( "Failed to detect Trim Line" );
    return {};
}

MR::Mesh pureConnector( const GeneratorInput& input )
{
    const MR::Mesh& scan = *input.scan;
    MR::Mesh connectors;
    MR::FaceBitSet crownsFaces;
    size_t length = input.units.size();
    size_t prevIdx = 0;
    for ( size_t i = 1; i < length; i++ )
    {
        const auto& prev = input.units[prevIdx];
        if ( !prev.crownPart.count() )
        {
            continue;
        }
        const auto& next = input.units[i];
        if ( !next.crownPart.count() )
        {
            continue;
        }

        MR::Mesh connector;
        connector.addMeshPart( { scan, &prev.crownPart } );
        connector.addMeshPart( { scan, &next.crownPart } );

        MR::Mesh convexHull = MR::makeConvexHull( connector );
        connectors.addMesh( convexHull );
        prevIdx = i;
    }
    MR::MeshVoxelsConverter convert;
    convert.voxelSize = input.settings.voxelSizeProportion;
    auto gridA = convert( connectors );
    connectors = convert( gridA );
    GEOMETRY_DUMPER( false )
    DUMP_MESH( connectors, "re_converted_" );
    return connectors;
}

MR::Mesh fixUndercutsAndStepInside(
    const GeneratorInput& input, const MR::Mesh& pure_connectors, float connectorsBottomExtension, float stepOffset )
{
    auto connectors = pure_connectors;
    constexpr bool fixUndercuts = true;
    if ( fixUndercuts )
        if ( connectors.topology.getValidFaces().count() > 0 )
        {
            MR::Vector3f upDirection = input.occlusalDirection;

            MR::FixUndercuts::FindParams findParams;
            findParams.upDirection = upDirection;
            findParams.wallAngle = degToRad( input.settings.removeUndercutsWallAngle );

            MR::FixUndercuts::FixParams fixParams;
            fixParams.findParameters = findParams;
            fixParams.bottomExtension = connectorsBottomExtension;
            fixParams.voxelSize = input.settings.removeUndercutsOnConnevtorVoxelSize;

            if ( !MR::FixUndercuts::fix( connectors, fixParams ) )
                Logs::error( "Failed to fix undercuts" );
        }
    const float stepOffsetMininumLimit = .3f;
    if ( std::fabs( stepOffset ) > stepOffsetMininumLimit )
    {
        MR::OffsetParameters offsetParameters;
        offsetParameters.voxelSize = input.settings.voxelSizeConnectorsOffset;
        if ( auto stepIn = MR::offsetMesh( connectors, -stepOffset, offsetParameters ) )
        {
            auto largestComponent = MR::MeshComponents::getLargestComponent( { stepIn.value() } );
            MR::Mesh m;
            m.addMeshPart( { stepIn.value(), &largestComponent } );
            connectors = std::move( m );
        }
    }
    return connectors;
}

MR::FaceBitSet detectCrownPart( const GeneratorInput& input, const MR::Mesh& connectors )
{
    GEOMETRY_DUMPER( false )
    const MR::Mesh& scan = *input.scan;
    DUMP_MESH( scan );

    MR::FaceBitSet crownsAll;
    for ( auto& unit : input.units )
        crownsAll |= unit.crownPart;
    crownsAll.resize( scan.topology.faceSize() );

    MR::FaceBitSet fbs( scan.topology.faceSize() );
    for ( const auto& p : connectors.points )
        if ( auto projRes = scan.projectPoint( p ) )
            fbs.set( projRes.proj.face );

    // MR::shrink( scan.topology, fbs, input.settings.expandShrink );

    fbs |= crownsAll;
    GeometryUtils::expandShrink( scan.topology, fbs, input.settings.expandShrinkLarge );
    MR::MeshPart expShirinkPart( scan, &fbs );
    DUMP_MESH_PART( expShirinkPart );
    fbs = MR::MeshComponents::getLargestComponent( { scan, &fbs } );

    {
        // SP::TODO Shrink terminal crowns
        auto crownsAllExpanded = crownsAll;
        MR::expand( scan.topology, crownsAllExpanded, input.settings.expandShrink );
        auto connections = fbs - crownsAllExpanded;
        MR::shrink( scan.topology, fbs );
        fbs |= connections;
        GeometryUtils::expandShrink( scan.topology, fbs, input.settings.expandShrink );
        fbs = MR::MeshComponents::getLargestComponent( { scan, &fbs } );

        auto excludeFbs = scan.topology.findBdFaces();
        MR::expand( scan.topology, excludeFbs, input.settings.expandShrink );
        fbs -= excludeFbs;
    }

    GeometryUtils::expandShrink( scan.topology, fbs, input.settings.expandShrink );

    constexpr bool extendLingualSide = true;
    if ( extendLingualSide )
    {
        MR::Mesh crowns;
        crowns.addMeshPart( { scan, &fbs } );
        const auto& [buccalBoundarySideBitSet, lingualBoundarySideBitSet] =
            Geometry::extractDividedBoundary( crowns, input.occlusalDirection, input.facialDirection );

        MR::FaceBitSet extentionFaces( scan.topology.faceSize() );
        for ( const auto& l : lingualBoundarySideBitSet )
        {
            auto p_dir = crowns.points[l] - input.origin;
            float dot = MR::dot( p_dir, input.facialDirection );
            if ( dot > 0.f )
            {
                if ( auto projRes = scan.projectPoint( crowns.points[l] ) )
                {
                    extentionFaces.set( projRes.proj.face );
                }
            }
        }
        MR::expand( scan.topology, extentionFaces, input.settings.expandShrink );
        fbs |= extentionFaces;
        GeometryUtils::expandShrink( scan.topology, fbs, input.settings.expandShrink );
        fbs = MR::MeshComponents::getLargestComponent( { scan, &fbs } );
    }

    return fbs;
}

MR::Vector3f origin( const GeneratorInput& input )
{
    const MR::Mesh& scan = *input.scan;
    MR::PointAccumulator accumulator;

    for ( auto& unit : input.units )
        if ( unit.crownPart.count() > 0 )
        {
            const auto& top = GeometryUtils::getTopPoint( input.occlusalDirection, { scan, &unit.crownPart } );
            accumulator.addPoint( top );
        }

    MR::Plane3f plane = accumulator.getBestPlanef();
    return plane.project( input.origin );
}

std::shared_ptr<MR::Mesh> generateDraft(
    const GeneratorInput& input, /*out*/ MR::FaceBitSet& scanCrownPart, float connectorsBottomExtension = 0.f )
{
    float finalOffsetValue = input.settings.finalDraftOffsetValue;
    MR::Mesh pure_connectors = pureConnector( input );
    scanCrownPart = detectCrownPart( input, pure_connectors );
    MR::Mesh connectors = fixUndercutsAndStepInside(
        input, pure_connectors, connectorsBottomExtension,
        input.settings.connectorWithToothOutsideLevelDiff + finalOffsetValue - input.settings.thickness );

    MR::Mesh crowns;
    crowns.addMeshPart( { *input.scan, &scanCrownPart } );
    MR::OffsetParameters offsetParameters;
    float initOffsetValue = input.settings.thickness - finalOffsetValue;
    if ( initOffsetValue < finalOffsetValue )
    {
        initOffsetValue = finalOffsetValue;
    }
    const float voxelSizeMinLimit = .4f;
    offsetParameters.voxelSize = std::min( voxelSizeMinLimit, input.settings.voxelSizeProportion * initOffsetValue );
    auto stepOut = MR::offsetMesh( crowns, initOffsetValue, offsetParameters ).value();
    stepOut.addMesh( connectors );

    offsetParameters.voxelSize = input.settings.voxelSizeProportion * finalOffsetValue;
    auto draft = std::make_shared<MR::Mesh>( MR::offsetMesh( stepOut, finalOffsetValue, offsetParameters ).value() );
    return draft;
}

std::vector<MR::MeshTriPoint> reProjectOntoNewDraft( const std::vector<MR::Vector3f>& trimline, const MR::Mesh& draft )
{
    std::vector<MR::MeshTriPoint> result;
    for ( const auto& p : trimline )
    {
        if ( auto projRes = draft.projectPoint( p ) )
            result.push_back( projRes.mtp( draft.topology ) );
    }
    return result;
}

PrepareData Prepare( const GeneratorInput& input )
{
    MR::FaceBitSet crownPart;
    auto draft = generateDraft( input, crownPart );

    std::vector<MR::MeshTriPoint> outTrimline;
    if ( input.trimline.size() )
        outTrimline = reProjectOntoNewDraft( input.trimline, *draft );
    else
        outTrimline = detectTrimline( input, crownPart, *draft );

    return { draft, outTrimline, origin( input ) };
}

MR::Mesh scanSphericalSmooth( const GeneratorInput& input, const MR::MeshPart& mp )
{
    const MR::Vector3f& occlusalDirection = input.occlusalDirection;
    float val = input.settings.scanSphericalSmoothRadius;
    float cementGap = input.settings.cementGap;

    MR::Mesh m;
    m.addMeshPart( mp );
    std::vector<MR::EdgeLoop> cycles = MR::findLeftBoundary( m.topology );
    if ( cycles.empty() )
    {
        Logs::error( "Incorrect input data, hole expected" );
        return {};
    }

    MR::buildBottom(
        m, cycles.front().front().sym(), occlusalDirection, input.settings.scanSphericalSmoothBuildBottom );

    GeometryUtils::fillMeshHole( m );
    MR::OffsetParameters offsetParameters;

    offsetParameters.voxelSize = input.settings.voxelSizeProportion * val;
    auto stepOut = MR::offsetMesh( m, val, offsetParameters ).value();
    auto stepBack = MR::offsetMesh( stepOut, -val, offsetParameters ).value();

    // SP::Cement gap might be applied here (to scan by normals)
    auto verts = m.topology.getValidVerts();
    for ( const auto& v : verts )
    {
        auto& p = m.points[v];
        auto n = m.normal( v );
        p += cementGap * n;
    }
    m.addMesh( stepBack );

    MR::MeshVoxelsConverter convert;
    convert.voxelSize = input.settings.scanSphericalSmoothFixSIVoxelSize;
    auto gridA = convert( m );
    m = convert( gridA );

    return m;
}

MR::Mesh fixSeams( const MR::Mesh& m, float radius, float voxelSizeProportion )
{
    MR::OffsetParameters offsetParameters;
    offsetParameters.voxelSize = voxelSizeProportion * radius;
    auto stepOut = MR::offsetMesh( m, -radius, offsetParameters ).value();
    return MR::offsetMesh( stepOut, radius, offsetParameters ).value();
}

void adjustDraftByPlane( MR::Mesh& draft, const MR::Plane3f& plane, const GeneratorInput& input )
{
    GEOMETRY_DUMPER( false )
    std::vector<MR::MeshTriPoint> outerTrimline = reProjectOntoNewDraft( input.trimline, draft );
    MR::FaceBitSet insideFaces;
    auto outerPartCut = GeometryUtils::cutMeshByClosedTrimLine( draft, outerTrimline, &insideFaces );
    DUMP_MESH( draft );

    MR::FaceBitSet boundaryFaces = draft.topology.findBdFaces( &insideFaces );
    MR::expand( draft.topology, boundaryFaces, input.settings.expandShrink );
    GeometryUtils::expandShrink( draft.topology, boundaryFaces, input.settings.expandShrink );
    MR::expand( draft.topology, boundaryFaces, input.settings.expandShrink );
    MR::FaceBitSet pullFaces = insideFaces - boundaryFaces;

    {
        // SP:: filter pull faces
        MR::FaceBitSet pullFacesFiltered( pullFaces.size() );
        auto outsidePlaneNormal = plane.n.normalized();
        if ( MR::dot( outsidePlaneNormal, input.occlusalDirection ) < 0.f )
        {
            outsidePlaneNormal = -outsidePlaneNormal;
        }

        for ( const auto& f : pullFaces )
        {
            auto n = draft.normal( f );
            if ( MR::dot( outsidePlaneNormal, n ) > 0.f )
            {
                pullFacesFiltered.set( f, true );
            }
        }
        GeometryUtils::expandShrink( draft.topology, pullFacesFiltered, input.settings.expandShrink );
        pullFaces = std::move( pullFacesFiltered );
    }

    MR::VertBitSet pullVerts = MR::getIncidentVerts( draft.topology, pullFaces );
    MR::VertBitSet nearMidPlaneVerts( pullVerts.size() );

    auto midPlaneNorm = MR::cross( input.occlusalDirection, input.facialDirection ).normalized();
    for ( const auto& v : pullVerts )
    {
        auto& p = draft.points[v];
        p = plane.project( p );
        auto dir = p - input.origin;
        if ( std::fabs( MR::dot( midPlaneNorm, dir ) ) < input.settings.supportHalfWidthFromMidPlane )
        {
            nearMidPlaneVerts.set( v );
        }
    }
    DUMP_MESH( draft );
    if ( input.settings.addSupport )
    {
        float maxDist = 0.f;
        float minDist = FLT_MAX;
        MR::Vector3f origin;
        for ( const auto& v : nearMidPlaneVerts )
        {
            auto& p = draft.points[v];
            auto dir = p - input.origin;
            float dist = MR::dot( input.facialDirection, dir );
            if ( minDist > dist )
            {
                minDist = dist;
            }
            if ( maxDist < dist )
            {
                maxDist = dist;
                origin = p;
            }
        }
        // project origin to midplane
        auto dirO = origin - input.origin;
        float distToMidPlane = MR::dot( midPlaneNorm, dirO );
        origin -= distToMidPlane * midPlaneNorm;
        auto pointToMoveSecondHalf =
            origin - ( input.settings.supportLenghtInside + maxDist - minDist ) * input.facialDirection;

        float halfWidth = ( maxDist - minDist ) / 2.f;
        for ( const auto& v : nearMidPlaneVerts )
        {
            auto& p = draft.points[v];
            auto dir = p - origin;
            float onFacialProj = MR::dot( input.facialDirection, dir ); // should be negative
            if ( onFacialProj > -halfWidth )
                p += onFacialProj * input.facialDirection;
            else
                p = pointToMoveSecondHalf;
        }
        DUMP_MESH( draft, "withSupport" );
    }
    draft = fixSeams( draft, input.settings.fixSeamsOnDraftRadiusWhenPullToPlane, input.settings.voxelSizeProportion );
    MeshFixingUtils::removeComponentsExceptLargest( draft );
}

MR::AffineXf3f touchAntagonist( const MR::Mesh& nightguard, const GeneratorInput& input )
{
    const MR::Vector3f direction = input.occlusalDirection.normalized();
    MR::AffineXf3f xf = input.antagonistXf;
    for ( int i = 0; i < input.settings.antagonistTouchIterations; ++i )
    {
        const auto distance = MR::findSignedDistance( nightguard, *input.antagonistScan, &xf );
        if ( !distance.a || !distance.b )
        {
            Logs::warn( "Antagonist imprints: no distance from the antagonist to the nightguard" );
            return xf;
        }
        xf = MR::AffineXf3f::translation( -distance.signedDist * direction ) * xf;
    }
    const float remaining = MR::findSignedDistance( nightguard, *input.antagonistScan, &xf ).signedDist;
    if ( std::fabs( remaining ) > cTouchTolerance )
        Logs::warn(
            "Antagonist imprints: the antagonist does not touch the nightguard after {} iterations, distance {} mm",
            input.settings.antagonistTouchIterations, remaining );
    return xf;
}

void pressInRegion( MR::Mesh& nightguard, const MR::VertBitSet& regionVerts, const GeneratorSettings& settings )
{
    MR::FaceBitSet imprintFaces = MR::getInnerFaces( nightguard.topology, regionVerts );
    GeometryUtils::expandShrink( nightguard.topology, imprintFaces, settings.antagonistImprintsExpandShrink );
    const MR::VertBitSet imprintVerts = MR::getIncidentVerts( nightguard.topology, imprintFaces );
    Logs::info( "Antagonist imprints: {} vertices pressed in", imprintVerts.count() );

    MR::Vector<MR::Vector3f, MR::VertId> normals( nightguard.points.size() );
    MR::BitSetParallelFor( imprintVerts, [&]( MR::VertId v ) { normals[v] = nightguard.normal( v ); } );
    MR::BitSetParallelFor(
        imprintVerts, [&]( MR::VertId v ) { nightguard.points[v] -= settings.antagonistImprintsDepth * normals[v]; } );
    nightguard.invalidateCaches();

    MR::VertBitSet boundaryVerts = MR::getRegionBoundaryVerts( nightguard.topology, imprintFaces );
    MR::expand( nightguard.topology, boundaryVerts, settings.antagonistImprintsBoundaryExpand );
    MR::MeshRelaxParams relaxParams;
    relaxParams.iterations = settings.antagonistImprintsBoundaryRelaxIterations;
    relaxParams.region = &boundaryVerts;
    MR::relax( nightguard, relaxParams );
}

void pressInAntagonistImprints( MR::Mesh& nightguard, const GeneratorInput& input, const MR::AffineXf3f& antagonistXf )
{
    const auto& settings = input.settings;
    const MR::Mesh& antagonist = *input.antagonistScan;
    const float distanceSq = settings.antagonistImprintsDistance * settings.antagonistImprintsDistance;

    MR::VertBitSet closeVerts( nightguard.points.size() );
    MR::BitSetParallelFor(
        nightguard.topology.getValidVerts(),
        [&]( MR::VertId v )
        {
            if ( MR::findProjection( nightguard.points[v], antagonist, distanceSq, &antagonistXf ).valid() )
                closeVerts.set( v );
        } );
    pressInRegion( nightguard, closeVerts, settings );
}

void pressInAdvancedAntagonistImprints(
    MR::Mesh& nightguard, const GeneratorInput& input, const MR::AffineXf3f& antagonistXf )
{
    const auto& settings = input.settings;
    const MR::Mesh& antagonist = *input.antagonistScan;
    const float distanceSq = settings.antagonistImprintsDistance * settings.antagonistImprintsDistance;

    const MR::AffineXf3f scanToAntagonist = input.antagonistBiteXf.inverse();
    MR::VertBitSet contactVerts( antagonist.points.size() );
    MR::BitSetParallelFor(
        antagonist.topology.getValidVerts(),
        [&]( MR::VertId v )
        {
            if ( MR::findProjection( antagonist.points[v], *input.scan, distanceSq, &scanToAntagonist ).valid() )
                contactVerts.set( v );
        } );
    if ( contactVerts.none() )
    {
        Logs::warn( "Antagonist imprints: the antagonist has no contacts with the scan in the bite" );
        return;
    }

    MR::Vector<MR::FaceId, MR::VertId> projectedFaces( antagonist.points.size() );
    MR::BitSetParallelFor(
        contactVerts,
        [&]( MR::VertId v )
        {
            projectedFaces[v] = MR::findProjection(
                                    antagonistXf( antagonist.points[v] ), nightguard,
                                    cMaxImprintProjectionDistance * cMaxImprintProjectionDistance )
                                    .proj.face;
        } );

    MR::VertBitSet projectedVerts( nightguard.points.size() );
    for ( const auto v : contactVerts )
        if ( const auto f = projectedFaces[v] )
            for ( const auto projectedVert : nightguard.topology.getTriVerts( f ) )
                projectedVerts.set( projectedVert );
    pressInRegion( nightguard, projectedVerts, settings );
}

void addAntagonistImprints( MR::Mesh& nightguard, const GeneratorInput& input )
{
    const MR::AffineXf3f antagonistXf = touchAntagonist( nightguard, input );
    switch ( input.settings.antagonistImprintsMethod )
    {
    case ImprintsMethod::PressIn:
        pressInAntagonistImprints( nightguard, input, antagonistXf );
        break;
    case ImprintsMethod::PressInAdvanced:
        pressInAdvancedAntagonistImprints( nightguard, input, antagonistXf );
        break;
    }
}

ConstructorOutput constructorInternal( const GeneratorInput& input, std::shared_ptr<MR::Plane3f> plane )
{
    if ( input.trimline.empty() )
    {
        Logs::error( "Trimline is empty" );
        return {};
    }
    GEOMETRY_DUMPER( false )

    MR::FaceBitSet crownsAll;
    auto outerPart = generateDraft( input, crownsAll, input.settings.connectorsBottomExtensionWhenConstruct );
    MeshFixingUtils::removeComponentsExceptLargest( *outerPart );
    if ( plane )
    {
        adjustDraftByPlane( *outerPart, *plane, input );
    }
    std::vector<MR::MeshTriPoint> outerTrimline = reProjectOntoNewDraft( input.trimline, *outerPart );
    if ( !outerTrimline.size() )
    {
        Logs::error( "Unable to re-Project outer Trimline Onto New Draft" );
        return {};
    }
    DUMP_MESH( *outerPart );
    const MR::Mesh& scan = *input.scan;
    auto crownsAllExpanded = crownsAll;
    MR::expand( scan.topology, crownsAllExpanded, input.settings.expandShrinkLarge );

    MR::Mesh expandedScanPart;
    expandedScanPart.addMeshPart( { scan, &crownsAllExpanded } );
    MR::Mesh pure_connectors = pureConnector( input );
    MR::Mesh connectors =
        fixUndercutsAndStepInside( input, pure_connectors, 0.f, input.settings.connectorWithToothOutsideLevelDiff );
    expandedScanPart.addMesh( connectors );
    DUMP_MESH( expandedScanPart );
    auto innerSurface = scanSphericalSmooth( input, expandedScanPart );
    DUMP_MESH( innerSurface );

    MeshFixingUtils::removeComponentsExceptLargest( innerSurface );
    std::vector<MR::MeshTriPoint> innerTrimline = reProjectOntoNewDraft( input.trimline, innerSurface );
    if ( !innerTrimline.size() )
    {
        Logs::error( "Unable to reProject innerTrimline OntoNewDraft" );
        return {};
    }

    if ( !GeometryUtils::smoothContourOnMesh( innerSurface, innerTrimline ) )
    {
        Logs::info( "Failed to smooth points contour {}", innerTrimline.size() );
    }

    auto innerPartCut = GeometryUtils::cutMeshByClosedTrimLine( innerSurface, innerTrimline );
    DUMP_MESH( innerPartCut );
    auto outerPartCut = GeometryUtils::cutMeshByClosedTrimLine( *outerPart, outerTrimline );
    DUMP_MESH( outerPartCut );

    auto resultCut = outerPartCut;
    resultCut.addMeshPart( innerPartCut, true );
    DUMP_MESH( resultCut );
    MR::FaceBitSet stitchFaces;
    if ( !GeometryUtils::stitchBorder( resultCut, &stitchFaces ) )
    {
        Logs::error( "Stitch Border failed while replace Border" );
        return {};
    }
#ifndef EMSCRIPTEN
    const auto& resultCutStitched = resultCut;
    DUMP_MESH( resultCutStitched );
#endif // !EMSCRIPTEN

    auto resultFixSeams =
        fixSeams( resultCut, input.settings.fixSeamsOnDraftRadiusFinal, input.settings.voxelSizeProportion );
    DUMP_MESH( resultFixSeams );
    if ( MR::BooleanResult booleanResultAfterCutByProtectionGap =
             MR::boolean( resultFixSeams, innerSurface, MR::BooleanOperation::DifferenceAB ) )
    {
        DUMP_MESH( booleanResultAfterCutByProtectionGap.mesh );
        resultFixSeams = std::move( booleanResultAfterCutByProtectionGap.mesh );
    }
    if ( !plane && input.settings.antagonistImprints && input.antagonistScan )
    {
        addAntagonistImprints( resultFixSeams, input );
        DUMP_MESH( resultFixSeams, "withImprints" );
    }
    return { std::make_shared<MR::Mesh>( resultFixSeams ) };
}

ConstructorOutput Constructor( const GeneratorInput& input, std::shared_ptr<MR::Plane3f> plane )
{
    return constructorInternal( input, plane );
}

} // namespace Nightguard
} // namespace Geometry
