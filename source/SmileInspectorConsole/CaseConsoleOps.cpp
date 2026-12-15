#include "CaseConsoleOps.h"

#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/CaseValidation.h"
#include "DataModelUtils/RevisionsUtils.h"
#include "DataModelUtils/ToothChartUtils.h"

#include "DentalGeometry/StagingCollisionResolve.h"
#include "DentalGeometry/StagingCollisions.h"
#include "DentalGeometry/StagingConstructivePlanner.h"
#include "DentalGeometry/TeethContacts.h"

#include "DataModel/JawPair.h"
#include "DataModel/JawType.h"
#include "DataModel/OriginalScan.h"
#include "DataModel/StagingStrategies.h"
#include "DataModel/TeethContact.h"
#include "DataModel/ToothChart.h"
#include "DataModel/ToothStages.h"
#include "DataModel/ToothStagesUtils.h"

#include "Geometry/GeometryDumper.h"
#include "Geometry/MeshFixingUtils.h"
#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/ObjectsNonSolidTransformation.h"
#include "Geometry/PointCloudUtils.h"
#include "Geometry/PolylineUtils.h"
#include "Geometry/TrimlineUtils.h"
#include "Geometry/VectorUtils.h"

#include "Utils/CaseType.h"
#include "Utils/FileIO.h"
#include "Utils/StringUtils.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRFillContour.h"
#include "MRMesh/MRLinesSave.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshFixer.h"
#include "MRMesh/MRMeshLoad.h"
#include "MRMesh/MRMeshPart.h"
#include "MRMesh/MRMeshSave.h"
#include "MRMesh/MRObjectLoad.h"
#include "MRMesh/MRPointCloud.h"
#include "MRMesh/MRPointsLoad.h"
#include "MRMesh/MRPointsSave.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRQuaternion.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRTunnelDetector.h"

#include <fmt/format.h>
#include <json/value.h>
#include <tbb/parallel_for.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <chrono>
#include <climits>
#include <cmath>
#include <optional>
#include <regex>

namespace
{

// Signals addTeethFromDirectory to fall back to sCrownFacesFromSignedDistanceToJaw.
constexpr char kToothNotInsideGingivaHoleErr[] = "TOOTH_NOT_INSIDE_GINGIVA_HOLE";

constexpr char INVALID_CASE_NAME_CHARACTERS[] = "\\/:*?\"<>|";

constexpr int kCrownExpandShrinkHops = 2;
constexpr float kSignedDistEps = 1e-5f;
constexpr float kTransferCrownToJawMaxDist = 500.f;
constexpr size_t kMinGingivaHoleEdges = 8;
constexpr float kTrimlineShortestPathLenLim = 1e9f;

constexpr float kToothBasisMinDirSq = 1e-12f;

// Max outward hops to find the nearest present neighbor; 7 = full quadrant span (8 positions). The loop still stops at
// the quadrant boundary when `sMesialArchNeighbor` / `sDistalArchNeighbor` return nullopt.
constexpr int kMaxNeighborHops = 7;

constexpr float kLandmarkZeroEpsSq = 1e-12f;
constexpr float kLandmarkMinDirSq = 1e-12f;
constexpr float kLandmarkHugeCoord = 1e2f;

// Xf from `transformJawPairToDefaultFacialOcclusalAxis` (premise +Z/+Y), applied to teeth loaded after that step.
std::optional<MR::AffineXf3f> g_occlusalFacialTeethAlignXf;

struct GingivaHolePick
{
    MR::EdgeLoop loop;
    MR::Vector3f holeCOM;
};

struct MainRevisionCalculationResult
{
    int mainIdx = -1;
    int nonIdentityFinalCount = -1;
};

/// `CaseMetadata::comment` := folder name one level above the case directory (`getCasePath()`).
void sSetCaseCommentToParentOfCaseFolder()
{
    const std::filesystem::path& caseDir = DataModel::Case::instance().getCasePath();
    if ( caseDir.empty() )
        return;
    const std::filesystem::path parent = caseDir.parent_path();
    if ( parent.empty() )
        return;
    const auto folderName = parent.filename();
    if ( folderName.empty() )
        return;
    DataModel::Case::instance().setComment( MR::utf8string( folderName ) );
}

MR::Expected<void> sValidateCaseName( const std::string& caseName )
{
    if ( caseName.empty() )
        return MR::unexpected( std::string( "Case name is empty." ) );
    if ( caseName.find_first_of( INVALID_CASE_NAME_CHARACTERS ) != std::string::npos )
        return MR::unexpected(
            fmt::format( "Case name contains invalid characters (forbidden: {})", INVALID_CASE_NAME_CHARACTERS ) );
    return {};
}

// Picks the gingiva hole loop whose COM lies inside the watertight tooth (winding via `Mesh::isOutside`), ties broken
// by COM-to-tooth-center distance; fallback to nearest hole if none inside. `loops` is precomputed by the caller.
MR::Expected<GingivaHolePick> sFindGingivaHoleContainingTooth(
    const MR::Mesh& gingivaMesh, const MR::Mesh& toothMesh, const std::vector<MR::EdgeLoop>& loops )
{
    if ( loops.size() < 2 )
        return MR::unexpected(
            std::string( "GingivaScan has no inner holes (expected outer boundary and at least one tooth hole)." ) );

    const MR::Vector3f toothCenter = toothMesh.findCenterFromBBox();

    size_t bestHole = size_t( -1 );
    float bestDistSq = FLT_MAX;
    MR::Vector3f bestHoleCOM{};

    size_t fallbackHole = size_t( -1 );
    float fallbackDistSq = FLT_MAX;
    MR::Vector3f fallbackHoleCOM{};

    for ( size_t i = 0; i < loops.size(); ++i )
    {
        if ( loops[i].size() < kMinGingivaHoleEdges )
            continue;

        MR::Vector3f holeCOM{};
        for ( MR::EdgeId e : loops[i] )
            holeCOM += gingivaMesh.points[gingivaMesh.topology.org( e )];
        holeCOM /= float( loops[i].size() );

        const float dSq = ( toothCenter - holeCOM ).lengthSq();

        if ( dSq < fallbackDistSq )
        {
            fallbackDistSq = dSq;
            fallbackHole = i;
            fallbackHoleCOM = holeCOM;
        }

        if ( toothMesh.isOutside( holeCOM ) )
            continue;

        if ( dSq < bestDistSq )
        {
            bestDistSq = dSq;
            bestHole = i;
            bestHoleCOM = holeCOM;
        }
    }

    if ( bestHole != size_t( -1 ) )
        return GingivaHolePick{ loops[bestHole], bestHoleCOM };

    if ( fallbackHole == size_t( -1 ) )
        return MR::unexpected( std::string( kToothNotInsideGingivaHoleErr ) );

    Logs::info(
        "findGingivaHoleContainingTooth: no hole COM inside tooth; fallback to nearest hole by distance (dist={:.3f}).",
        std::sqrt( fallbackDistSq ) );
    return GingivaHolePick{ loops[fallbackHole], fallbackHoleCOM };
}

// Adaptive stride targets ~max(10, N/10) key points along the hole boundary. `projectPoint` tolerance is 4 mm^2
// (~2 mm) to tolerate sulcus gaps that would otherwise drop samples and cluster `keyVerts` on one side of the tooth.
MR::Expected<MR::EdgeLoop> sToothEdgeLoopFromGingivaHoleBoundary(
    const MR::Mesh& toothMesh, const MR::Mesh& gingivaMesh, const MR::EdgeLoop& holeLoop )
{
    const std::vector<MR::VertId> holeVertsOrdered = PolylineUtils::edgeLoopVertsOrdered( gingivaMesh, holeLoop );
    const size_t targetCount = std::max<size_t>( 10, holeVertsOrdered.size() / 10 );
    const size_t stride = std::max<size_t>( 1, holeVertsOrdered.size() / targetCount );
    std::vector<MR::VertId> keyVerts;
    keyVerts.reserve( targetCount + 2 );
    for ( size_t i = 0; i < holeVertsOrdered.size(); i += stride )
    {
        const MR::Vector3f& p = gingivaMesh.points[holeVertsOrdered[i]];
        if ( auto pr = toothMesh.projectPoint( p, 4.f ) )
        {
            const MR::VertId vTooth = toothMesh.getClosestVertex( pr.proj );
            if ( keyVerts.empty() || keyVerts.back() != vTooth )
                keyVerts.push_back( vTooth );
        }
    }

    Logs::info(
        "toothEdgeLoopFromGingivaHoleBoundary: keyVerts={} / holeVerts={} (stride={})", keyVerts.size(),
        holeVertsOrdered.size(), stride );

    if ( keyVerts.size() < 3 )
        return MR::unexpected(
            std::string( "Not enough tooth key vertices from gingiva hole (projectPoint/getClosestVertex)." ) );

    MR::EdgeLoop toothLoop =
        TrimlineUtils::getShortestEdgePath( toothMesh, keyVerts, kTrimlineShortestPathLenLim, true );
    if ( toothLoop.empty() )
        return MR::unexpected( std::string( "Could not build closed EdgeLoop on tooth from gingiva hole samples." ) );
    return toothLoop;
}

// Gingiva hole containing tooth (winding test) -> EdgeLoop on tooth -> fillContourLeft -> occlusal side.
// Caller must prebuild gingivaMesh AABB tree and `gingivaLoops` (once per jaw); this function prebuilds only toothMesh.
MR::Expected<MR::FaceBitSet> sCrownFacesFromGingivaHoleRibbon(
    const MR::Mesh& toothMesh, const MR::Mesh& gingivaMesh, const std::vector<MR::EdgeLoop>& gingivaLoops )
{
    Geometry::meshAABBTreeForceRecalculate( toothMesh );

    auto holePick = sFindGingivaHoleContainingTooth( gingivaMesh, toothMesh, gingivaLoops );
    if ( !holePick )
    {
        if ( holePick.error() == kToothNotInsideGingivaHoleErr )
            Logs::info(
                "crownFacesFromGingivaHoleRibbon: no gingiva hole contains tooth; "
                "falling back to signed-distance crown detection." );
        else
            Logs::warn(
                "crownFacesFromGingivaHoleRibbon: findGingivaHoleContainingTooth failed: {}", holePick.error() );
        return MR::unexpected( holePick.error() );
    }

    // Reverse so fillContourLeft (below) fills the occlusal/crown side, not the root side.
    MR::reverse( holePick->loop );

    auto toothLoopRes = sToothEdgeLoopFromGingivaHoleBoundary( toothMesh, gingivaMesh, holePick->loop );
    if ( !toothLoopRes )
    {
        Logs::warn(
            "crownFacesFromGingivaHoleRibbon: toothEdgeLoopFromGingivaHoleBoundary failed: {}", toothLoopRes.error() );
        return MR::unexpected( toothLoopRes.error() );
    }
    const MR::EdgeLoop& toothLoop = *toothLoopRes;

    MR::FaceBitSet crownFaces = MR::fillContourLeft( toothMesh.topology, toothLoop );
    crownFaces &= toothMesh.topology.getValidFaces();
    if ( crownFaces.none() )
        return MR::unexpected( std::string( "fillContourLeft produced no faces for tooth trim loop." ) );
    return crownFaces;
}

// Crown = tooth verts with signed distance to closed JawScan > 0 (outside scan volume); incident faces ->
// expand/shrink -> largest component (cf. MatchTeethPlugin). Caller prebuilds jawMesh AABB tree; this prebuilds
// toothMesh. (Crown-cleanup unification with MatchTeeth/Segmentation: see final-pos-ml.md TODO.)
MR::Expected<MR::FaceBitSet> sCrownFacesFromSignedDistanceToJaw( const MR::Mesh& toothMesh, const MR::Mesh& jawMesh )
{
    Geometry::meshAABBTreeForceRecalculate( toothMesh );
    const std::vector<std::optional<float>> sdist =
        Geometry::perVertSignedDistances( toothMesh, jawMesh, 1.f, nullptr );

    MR::VertBitSet crownVerts( toothMesh.topology.lastValidVert() + 1, false );
    MR::BitSetParallelFor(
        toothMesh.topology.getValidVerts(),
        [&]( MR::VertId v )
        {
            const size_t i = size_t( v );
            // perVertSignedDistances indexes by VertId( i ); mesh must be packed (we call pack() after load).
            if ( i < sdist.size() && sdist[i] && *sdist[i] > kSignedDistEps )
                crownVerts.set( v, true );
        } );
    if ( crownVerts.count() == 0 )
        return MR::unexpected(
            std::string( "No tooth vertices with positive signed distance to JawScan (crown outside scan volume)." ) );

    MR::FaceBitSet faces = MR::getIncidentFaces( toothMesh.topology, crownVerts );
    faces &= toothMesh.topology.getValidFaces();
    MR::expand( toothMesh.topology, faces, kCrownExpandShrinkHops );
    MR::shrink( toothMesh.topology, faces, kCrownExpandShrinkHops );
    faces &= toothMesh.topology.getValidFaces();
    faces = MR::MeshComponents::getLargestComponent( { toothMesh, &faces } );
    if ( faces.none() )
        return MR::unexpected( std::string( "Crown face region empty after expand/shrink/largest component." ) );
    return faces;
}

// Map tooth crown faces onto JawScan (centers -> projectPoint), then same expand/shrink/largest component on the jaw
// mesh (cf. SegmentationPlugin::separateTeeth_: Crown mesh = MeshPart( jawScan, bitset )).
MR::Expected<MR::FaceBitSet> sJawCrownFacesFromToothCrownRegion(
    const MR::Mesh& toothMesh, const MR::Mesh& jawMesh, const MR::FaceBitSet& toothCrownFaces )
{
    MR::FaceBitSet onJaw =
        GeometryUtils::transferBitSet( toothMesh, jawMesh, toothCrownFaces, kTransferCrownToJawMaxDist );
    onJaw &= jawMesh.topology.getValidFaces();
    if ( onJaw.none() )
        return MR::unexpected(
            std::string( "transferBitSet produced no JawScan faces (check mesh alignment / max distance)." ) );
    MR::expand( jawMesh.topology, onJaw, kCrownExpandShrinkHops );
    MR::shrink( jawMesh.topology, onJaw, kCrownExpandShrinkHops );
    onJaw &= jawMesh.topology.getValidFaces();
    MR::FaceBitSet largest = MR::MeshComponents::getLargestComponent( { jawMesh, &onJaw } );
    if ( largest.none() )
        return MR::unexpected( std::string( "Largest JawScan crown component is empty after expand/shrink." ) );
    return largest;
}

MR::Vector3f sToothCrownRegionPointsCenter( const DataModel::Tooth& tooth )
{
    if ( const auto& cf = tooth.getCrownFaces(); cf && !cf->none() )
        return GeometryUtils::getMeshPartCenter(
            MR::MeshPart( *tooth.meshPtr(), &*cf ), GeometryUtils::MeshCenterType::Points );
    return tooth.meshPtr()->findCenterFromPoints();
}

// Not delegated to `getNextToothPresentedId`/`getPrevToothPresentedId`: those go in universal-index order, but mesial
// (toward midline) is quadrant-relative and has no single global direction - hence the per-quadrant switch.
// `step`=N returns the tooth N positions toward mesial in the same quadrant; nullopt if it crosses the boundary.
std::optional<ToothID> sMesialArchNeighbor( const ToothID& tid, const int step = 1 )
{
    if ( !tid.isValid() || tid.bitIndex() != 0 || step <= 0 )
        return std::nullopt;
    const int ti = tid.toothIndex();
    int newTi = -1;
    switch ( tid.quadrant() )
    {
    case JawQuadrant::UpperRight:
        newTi = ti + step;
        if ( newTi > 7 )
            return std::nullopt;
        break;
    case JawQuadrant::UpperLeft:
        newTi = ti - step;
        if ( newTi < 8 )
            return std::nullopt;
        break;
    case JawQuadrant::LowerLeft:
        newTi = ti + step;
        if ( newTi > 23 )
            return std::nullopt;
        break;
    case JawQuadrant::LowerRight:
        newTi = ti - step;
        if ( newTi < 24 )
            return std::nullopt;
        break;
    default:
        return std::nullopt;
    }
    return ToothID::fromIndex( newTi );
}

std::optional<ToothID> sDistalArchNeighbor( const ToothID& tid, const int step = 1 )
{
    if ( !tid.isValid() || tid.bitIndex() != 0 || step <= 0 )
        return std::nullopt;
    const int ti = tid.toothIndex();
    int newTi = -1;
    switch ( tid.quadrant() )
    {
    case JawQuadrant::UpperRight:
        newTi = ti - step;
        if ( newTi < 0 )
            return std::nullopt;
        break;
    case JawQuadrant::UpperLeft:
        newTi = ti + step;
        if ( newTi > 15 )
            return std::nullopt;
        break;
    case JawQuadrant::LowerLeft:
        newTi = ti - step;
        if ( newTi < 16 )
            return std::nullopt;
        break;
    case JawQuadrant::LowerRight:
        newTi = ti + step;
        if ( newTi > 31 )
            return std::nullopt;
        break;
    default:
        return std::nullopt;
    }
    return ToothID::fromIndex( newTi );
}

/// Unit vector toward mesial along the arch, from the nearest-present mesial and distal neighbors in the same quadrant
/// (each weighted `1/hops`, so the closer neighbor dominates while the farther adds symmetric two-sided sampling).
/// Steps outward past gaps; returns zero vector only when no present neighbor exists within the cap on either side.
MR::Vector3f sWeightedMesialUnitFromNeighborCenters(
    const ToothID& tid, const std::unordered_map<ToothID, MR::Vector3f, std::hash<ToothID>>& crownCentersByTooth )
{
    const auto itSelf = crownCentersByTooth.find( tid );
    if ( itSelf == crownCentersByTooth.end() )
        return {};
    const MR::Vector3f& p0 = itSelf->second;

    MR::Vector3f sum{};

    for ( int step = 1; step <= kMaxNeighborHops; ++step )
    {
        const auto cand = sMesialArchNeighbor( tid, step );
        if ( !cand )
            break; // walked past the quadrant boundary
        const auto it = crownCentersByTooth.find( *cand );
        if ( it == crownCentersByTooth.end() )
            continue; // gap - keep stepping outward
        const MR::Vector3f towardMesial = it->second - p0;
        if ( towardMesial.lengthSq() >= kToothBasisMinDirSq )
            sum += towardMesial.normalized() / float( step );
        break;
    }
    for ( int step = 1; step <= kMaxNeighborHops; ++step )
    {
        const auto cand = sDistalArchNeighbor( tid, step );
        if ( !cand )
            break;
        const auto it = crownCentersByTooth.find( *cand );
        if ( it == crownCentersByTooth.end() )
            continue;
        const MR::Vector3f towardMesial = p0 - it->second;
        if ( towardMesial.lengthSq() >= kToothBasisMinDirSq )
            sum += towardMesial.normalized() / float( step );
        break;
    }

    if ( sum.lengthSq() < kToothBasisMinDirSq )
        return {};
    return sum.normalized();
}

MR::Vector3f sOcclusalUnitFromCrownFaceAverageNormal(
    const DataModel::Tooth& tooth, const MR::Vector3f& jawOcclusalUnit )
{
    const auto& cf = tooth.getCrownFaces();
    if ( !cf || cf->none() || !tooth.meshPtr() )
        return jawOcclusalUnit;

    const MR::Vector3d areaDir = tooth.meshPtr()->dirArea( &*cf );
    if ( areaDir.lengthSq() < double( kToothBasisMinDirSq ) )
        return jawOcclusalUnit;

    MR::Vector3f n = static_cast<MR::Vector3f>( areaDir );
    if ( MR::dot( n, jawOcclusalUnit ) < 0.f )
        n = -n;
    return n.normalized();
}

// Tooth::updateBuccalDirection_() reprojects buccal as cross(occlusal, cross(buccal, occlusal)), which preserves the
// intended buccal only when it is already perpendicular to occlusal - hence this check.
void sWarnIfToothBasisNotOrthonormal( const DataModel::Tooth& tooth )
{
    const MR::Vector3f o = tooth.getOcclusalDirection();
    const MR::Vector3f b = tooth.getBuccalDirection();
    constexpr float kEps = 1e-2f;
    const float d = std::fabs( MR::dot( b, o ) );
    if ( d > kEps )
        Logs::error(
            "Tooth FDI {}: occlusal/buccal not orthogonal after basis setup (|dot|={}).", tooth.getToothID().fdi(), d );
    if ( std::fabs( o.lengthSq() - 1.f ) > kEps || std::fabs( b.lengthSq() - 1.f ) > kEps )
        Logs::error(
            "Tooth FDI {}: non-unit occlusal/buccal (|o|^2={}, |b|^2={}).", tooth.getToothID().fdi(), o.lengthSq(),
            b.lengthSq() );
}

// Origin = crown center; occlusal = jaw-aligned crown-face normal; buccal = occlusal x weighted mesial arch dir, sign
// hinted by `origin - archCrownCentroid` (only a hint: as primary dir the centroid gave wrong buccals - the U02 bug).
void sApplyToothBasisFromCrownsOnJawPair( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !jawPair )
        return;

    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        const auto crowns = DataModel::getCrowns( jawPair, jawType );
        if ( crowns.empty() )
            continue;

        std::unordered_map<ToothID, MR::Vector3f, std::hash<ToothID>> crownCentersByTooth;

        MR::Vector3f sumCenters{};
        int crownCount = 0;
        for ( const std::shared_ptr<DataModel::Crown>& crown : crowns )
        {
            if ( !crown )
                continue;
            auto tooth = DataModel::getTooth( jawPair, crown->getToothID() );
            if ( !tooth || !tooth->meshPtr() )
                continue;
            const MR::Vector3f c = sToothCrownRegionPointsCenter( *tooth );
            crownCentersByTooth.emplace( crown->getToothID(), c );
            sumCenters += c;
            ++crownCount;
        }
        if ( crownCount == 0 )
            continue;

        const MR::Vector3f archCrownCentroid = sumCenters / float( crownCount );
        const MR::Vector3f jawOcclusalUnit = DataModel::getJawOcclusalDirectionLocal( jawPair, jawType ).normalized();

        for ( const std::shared_ptr<DataModel::Crown>& crown : crowns )
        {
            if ( !crown )
                continue;
            auto tooth = DataModel::getTooth( jawPair, crown->getToothID() );
            if ( !tooth || !tooth->meshPtr() )
                continue;

            const MR::Vector3f origin = sToothCrownRegionPointsCenter( *tooth );
            const MR::Vector3f occlusal = sOcclusalUnitFromCrownFaceAverageNormal( *tooth, jawOcclusalUnit );

            MR::Vector3f buccalCandidate = MR::cross(
                occlusal, sWeightedMesialUnitFromNeighborCenters( crown->getToothID(), crownCentersByTooth ) );
            if ( buccalCandidate.lengthSq() < kToothBasisMinDirSq )
            {
                // No neighbor within `kMaxNeighborHops`: project jaw facial onto occlusal plane. Imperfect for
                // posteriors, but only reached for truly isolated teeth where nothing better is derivable.
                const MR::Vector3f facial = DataModel::getJawFacialDirectionLocal( jawPair, jawType ).normalized();
                buccalCandidate = VectorUtils::normalComponentOfTo( facial, occlusal );
            }
            if ( buccalCandidate.lengthSq() < kToothBasisMinDirSq )
            {
                const MR::Vector3f facial = DataModel::getJawFacialDirectionLocal( jawPair, jawType ).normalized();
                buccalCandidate = MR::cross( occlusal, facial );
            }
            if ( buccalCandidate.lengthSq() < kToothBasisMinDirSq )
            {
                Logs::warn(
                    "Tooth FDI {}: could not resolve buccal perp occlusal (mesial arch / facial).",
                    tooth->getToothID().fdi() );
                continue;
            }

            MR::Vector3f buccal = buccalCandidate.normalized();
            const MR::Vector3f rawTowardArch = origin - archCrownCentroid;
            const MR::Vector3f wantBuccalHint = VectorUtils::normalComponentOfTo( rawTowardArch, occlusal );
            if ( wantBuccalHint.lengthSq() >= kToothBasisMinDirSq &&
                 MR::dot( buccal, wantBuccalHint.normalized() ) < 0.f )
            {
                buccal = -buccal;
            }

            tooth->setOcclusalDirection( occlusal );
            tooth->setBuccalDirection( buccal );
            tooth->setOrigin( origin );
            sWarnIfToothBasisNotOrthonormal( *tooth );
        }
    }
}

/// Clean/heal a library tooth mesh (expected closed solid: root + crown). Each step runs only if its defect is found;
/// packs only when something was repaired, then validates via `findSelfCollidingTrianglesBS`.
void sPrepareToothMesh( MR::Mesh& toothMesh, const std::string& logContext )
{
    constexpr float kTunnelMaxLength = 1.f;
    constexpr size_t kExpandTunnelHops = 1;
    constexpr float kDegenerateTriAspectRatio = 1.e+30f;
    constexpr int kSelfIntersectionHealHops = 3;
    constexpr int kSelfIntersectionHealSteps = 2;
    constexpr int kSelfIntersectionFallbackHops = 2;

    if ( GeometryUtils::isEmpty( toothMesh ) )
    {
        Logs::error( "Tooth mesh is empty ({})", logContext );
        return;
    }

    bool repaired = false;

    // 1. Topology cleanup first (multi-hole vertex dup, multiple-edge fix): these break later hole/tunnel fill.
    if ( MR::duplicateMultiHoleVertices( toothMesh ) > 0 )
        repaired = true;
    if ( const auto maybeMulti = MR::findMultipleEdges( toothMesh.topology ) )
    {
        if ( !maybeMulti->empty() )
        {
            Logs::warn( "Tooth mesh has {} multiple-edge group(s); fixing ({})", maybeMulti->size(), logContext );
            MR::fixMultipleEdges( toothMesh );
            repaired = true;
        }
    }
    else
        Logs::error( "findMultipleEdges failed for {}: {}", logContext, maybeMulti.error() );

    // 2. Keep only the largest component (the topology fix above can split off new islands).
    if ( const size_t compCount = MR::MeshComponents::getNumComponents( toothMesh ); compCount > 1 )
    {
        Logs::warn( "Tooth mesh has {} disjoint components; keeping largest ({})", compCount, logContext );
        MeshFixingUtils::removeComponentsExceptLargest( toothMesh );
        repaired = true;
    }

    // If the kept component is fully inverted, its signed volume is negative.
    if ( toothMesh.volume() < 0.0 )
    {
        Logs::warn( "Tooth mesh has negative volume; flipping orientation ({})", logContext );
        toothMesh.topology.flipOrientation();
        repaired = true;
    }

    // 3. Fill holes. Input tooth includes root, so a watertight solid is expected.
    if ( const auto holeCycles = MR::findLeftBoundary( toothMesh.topology ); !holeCycles.empty() )
    {
        Logs::warn( "Tooth mesh has {} boundary hole(s); filling ({})", holeCycles.size(), logContext );
        MeshFixingUtils::fillAllHolesComplexWithAvgEdgeSize( toothMesh, /* exceptLargest = */ false );
        repaired = true;
    }

    // 4. Fix tunnels.
    MR::DetectTunnelSettings tunnelParams;
    tunnelParams.maxTunnelLength = kTunnelMaxLength;
    if ( const auto maybeTunnelFaces = MR::detectTunnelFaces( toothMesh, tunnelParams ) )
    {
        if ( maybeTunnelFaces->any() )
        {
            Logs::warn( "Tooth mesh has {} tunnel face(s); fixing ({})", maybeTunnelFaces->count(), logContext );
            MeshFixingUtils::fixTunnels( toothMesh, kTunnelMaxLength, kExpandTunnelHops, false );
            // Tunnel delete+fill can leave tiny detached shells.
            MeshFixingUtils::removeComponentsExceptLargest( toothMesh );
            repaired = true;
        }
    }
    else
        Logs::error( "detectTunnelFaces failed for {}: {}", logContext, maybeTunnelFaces.error() );

    // 5. Heal self-intersections (checked after tunnel fix, since fixTunnels can introduce them).
    const MR::FaceBitSet initialSelfis = MeshFixingUtils::findSelfIntersections( toothMesh );
    if ( initialSelfis.any() )
    {
        Logs::warn(
            "Tooth mesh has {} self-intersecting triangle(s); healing ({})", initialSelfis.count(), logContext );
        MR::FaceBitSet selfRegion = initialSelfis;
        (void)MeshFixingUtils::healFaces(
            toothMesh, selfRegion, kSelfIntersectionHealHops, kSelfIntersectionHealSteps );
        repaired = true;

        // 6. Fallback if self-intersections persist: expand + deleteFaces + fillHoles + keep largest.
        const MR::FaceBitSet remainingSelfis = MeshFixingUtils::findSelfIntersections( toothMesh );
        if ( remainingSelfis.any() )
        {
            Logs::warn(
                "Tooth mesh still has {} self-intersecting triangle(s) after healFaces; applying fallback ({})",
                remainingSelfis.count(), logContext );
            MeshFixingUtils::selfInterSectionsRemoveAndFill(
                toothMesh, remainingSelfis, kSelfIntersectionFallbackHops );
            MeshFixingUtils::removeComponentsExceptLargest( toothMesh );
        }
    }

    // 7. Fix degenerate triangles.
    if ( const auto degNow = MR::findDegenerateFaces( toothMesh, kDegenerateTriAspectRatio ) )
    {
        if ( degNow->any() )
        {
            Logs::warn( "Tooth mesh has {} degenerate triangle(s); fixing ({})", degNow->count(), logContext );
            MR::FixMeshDegeneraciesParams degParams;
            degParams.mode = MR::FixMeshDegeneraciesParams::Mode::Decimate;
            if ( const float diag = toothMesh.computeBoundingBox().diagonal(); diag > 0.f )
                degParams.maxDeviation = 1e-5f * diag;
            if ( const auto fixDeg = MR::fixMeshDegeneracies( toothMesh, degParams ); fixDeg )
                repaired = true;
            else
                Logs::error( "fixMeshDegeneracies failed for {}: {}", logContext, fixDeg.error() );
        }
    }
    else
        Logs::error( "findDegenerateFaces failed for {}: {}", logContext, degNow.error() );

    if ( repaired )
        toothMesh.pack();

    if ( const auto selfAfter = MR::findSelfCollidingTrianglesBS( toothMesh ); !selfAfter )
        Logs::error( "Post-repair self-collision check failed for {}: {}", logContext, selfAfter.error() );
    else if ( selfAfter->any() )
        Logs::warn(
            "Tooth mesh still has {} self-intersecting triangle(s) after repair ({})", selfAfter->count(), logContext );
}

bool sLandmarkVecIsZero( const MR::Vector3f& v )
{
    return v.lengthSq() < kLandmarkZeroEpsSq;
}

/// Any |x|,|y|,|z| above threshold => treat landmark as missing (zero vector).
bool sLandmarkHasHugeCoord( const MR::Vector3f& v )
{
    return std::fabs( v.x ) > kLandmarkHugeCoord || std::fabs( v.y ) > kLandmarkHugeCoord ||
        std::fabs( v.z ) > kLandmarkHugeCoord;
}

/// Parses a tooth key as Universal 1-32 ONLY (nullopt otherwise). FDI is rejected because keys 11-32 are ambiguous
/// (valid as both Universal and FDI); the FDI 33-48 fallback in `applyStagingFromJson` is unreachable via this filter.
std::optional<ToothID> sToothIdFromMeshLibStyleJsonKey( const std::string& toothKey )
{
    int keyNum = 0;
    try
    {
        keyNum = std::stoi( toothKey );
    }
    catch ( ... )
    {
        return std::nullopt;
    }

    // Universal only (1-32); our JSON keys are all Universal. FDI rejected: 11-32 are ambiguous (e.g. "18").
    if ( keyNum >= 1 && keyNum <= 32 )
    {
        const ToothID tid = ToothID::fromUniversal( keyNum );
        if ( !tid.isValid() )
            return std::nullopt;
        return tid;
    }
    return std::nullopt;
}

MR::Expected<void> sUpdateToothBasesWithLandmarksData(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid, const std::array<MR::Vector3f, 7>& lm,
    const std::string& logSource )
{
    const std::filesystem::path logPath( logSource );
    const std::string logShort = logPath.empty() ? logSource : MR::utf8string( logPath.filename() );

    if ( !tid.isValid() )
        return MR::unexpected( fmt::format( "Invalid tooth id in landmarks source {}.", logShort ) );

    auto tooth = DataModel::getTooth( jawPair, tid );
    if ( !tooth )
    {
        Logs::warn(
            "Landmarks U{} (FDI {}): no tooth in active jaw pair, skip {}.", tid.universal(), tid.fdi(), logShort );
        return {};
    }

    const MR::Vector3f& newOrigin = tooth->getOrigin();
    const MR::Vector3f& initOcclusal = tooth->getOcclusalDirection();
    const MR::Vector3f& initBuccal = tooth->getBuccalDirection();

    MR::Vector3f newOcclusal = initOcclusal;
    MR::Vector3f newBuccal = initBuccal;

    bool isOcclusalUpdated = false;
    bool isBuccalUpdated = false;

    if ( !sLandmarkVecIsZero( lm[3] ) )
    {
        const MR::Vector3f rawOcclusal = newOrigin - lm[3];
        if ( sLandmarkVecIsZero( rawOcclusal ) )
            return MR::unexpected(
                fmt::format(
                    "Landmarks U{} (FDI {}): degenerate occlusal (origin equals landmark[3]).", tid.universal(),
                    tid.fdi() ) );
        newOcclusal = rawOcclusal;
        isOcclusalUpdated = true;
    }
    else
    {
        Logs::warn( "Landmarks U{} (FDI {}): zero landmark[3].", tid.universal(), tid.fdi() );

        const MR::Mesh& toothMesh = *tooth->meshPtr();
        const MR::Vector3f bottomPoint = GeometryUtils::getTopPoint( -initOcclusal, toothMesh );

        // Per-tooth occlusal (origin - bottom point) is preferred over the jaw-wide occlusal direction.
        const MR::Vector3f rawOcclusal = newOrigin - bottomPoint;
        if ( sLandmarkVecIsZero( rawOcclusal ) )
        {
            Logs::warn(
                "Landmarks U{} (FDI {}): degenerate occlusal (origin equals bottomPoint).", tid.universal(),
                tid.fdi() );
        }
        else if ( MR::dot( rawOcclusal, initOcclusal ) <= 0 )
        {
            Logs::warn(
                "Landmarks U{} (FDI {}): weird occlusal (rawOcclusal is opposite to initOcclusal).", tid.universal(),
                tid.fdi() );
        }
        else
        {
            newOcclusal = rawOcclusal;
            isOcclusalUpdated = true;
        }
    }

    if ( !sLandmarkVecIsZero( lm[4] ) && !sLandmarkVecIsZero( lm[5] ) )
    {
        const MR::Vector3f rawBuccal = lm[5] - lm[4];
        if ( sLandmarkVecIsZero( rawBuccal ) )
        {
            Logs::warn(
                "Landmarks U{} (FDI {}): degenerate buccal (landmark[5] equals landmark[4]).", tid.universal(),
                tid.fdi() );
        }
        else if ( MR::dot( rawBuccal, initBuccal ) <= 0 )
        {
            Logs::warn(
                "Landmarks U{} (FDI {}): weird buccal (rawBuccal is opposite to initBuccal).", tid.universal(),
                tid.fdi() );
        }
        else
        {
            newBuccal = rawBuccal;
            isBuccalUpdated = true;
        }
    }
    else
    {
        Logs::info( "Landmarks U{} (FDI {}): zero landmark[4] or landmark[5].", tid.universal(), tid.fdi() );
    }

    if ( isOcclusalUpdated )
    {
        newOcclusal = newOcclusal.normalized();
        newBuccal = VectorUtils::normalComponentOfTo( newBuccal, newOcclusal );
        if ( newBuccal.lengthSq() < kLandmarkMinDirSq )
            return MR::unexpected(
                fmt::format(
                    "Landmarks U{} (FDI {}): (at least occlusal was updated) buccal parallel to occlusal after projection.",
                    tid.universal(), tid.fdi() ) );
        newBuccal = newBuccal.normalized();
    }
    else if ( isBuccalUpdated )
    {
        newBuccal = newBuccal.normalized();
        newOcclusal = VectorUtils::normalComponentOfTo( newOcclusal, newBuccal );
        if ( newOcclusal.lengthSq() < kLandmarkMinDirSq )
            return MR::unexpected(
                fmt::format(
                    "Landmarks U{} (FDI {}): (buccal was updated, occlusal wasn't) occlusal parallel to buccal after "
                    "projection.",
                    tid.universal(), tid.fdi() ) );
        newOcclusal = newOcclusal.normalized();
    }

    if ( isOcclusalUpdated || isBuccalUpdated )
    {
        tooth->setOcclusalDirection( newOcclusal );
        tooth->setBuccalDirection( newBuccal );
    }
    sWarnIfToothBasisNotOrthonormal( *tooth );

    Logs::info( "applied landmarks U{} (FDI {}) from {}", tid.universal(), tid.fdi(), logShort );
    return {};
}

bool sJsonMemberNameIsStageUnderscorePrefixKey( const std::string& name )
{
    // Case-insensitive `starts_with("stage_")` + require at least one char after the prefix.
    static constexpr std::string_view kPrefix = "stage_";
    if ( name.size() <= kPrefix.size() )
        return false;
    for ( size_t i = 0; i < kPrefix.size(); ++i )
    {
        if ( std::tolower( static_cast<unsigned char>( name[i] ) ) != static_cast<unsigned char>( kPrefix[i] ) )
            return false;
    }
    return true;
}

/// Staging keys understood like `DataModel::parseStagingStageKeyToIndex` (`Stage_01`... or decimal `"0"`...).
bool sJsonMemberNameIsParsableStagingStageKey( const std::string& name )
{
    if ( sJsonMemberNameIsStageUnderscorePrefixKey( name ) )
        return true;
    if ( name.empty() )
        return false;
    for ( unsigned char c : name )
    {
        if ( !std::isdigit( c ) )
            return false;
    }
    return true;
}

/// Shape expected by `DataModel::applyStagingFromJson` / `parseTransformFromJson` for one stage value.
bool sJsonValueIsMeshLibAffineTransformShape( const Json::Value& v )
{
    return v.isObject() && ( v.isMember( "XF" ) || ( v.isMember( "A" ) && v.isMember( "b" ) ) );
}

/// Affine for one stage: direct `XF` / `A`+`b`, or nested `transform.*` (quaternion siblings ignored). One code path
/// for validation and for `sNormalizeRevisionStagingForApply`.
std::optional<Json::Value> sMeshLibTransformJsonFromRevisionStageBlob( const Json::Value& stageBlob )
{
    if ( !stageBlob.isObject() )
        return std::nullopt;
    if ( sJsonValueIsMeshLibAffineTransformShape( stageBlob ) )
        return stageBlob;
    if ( stageBlob.isMember( "transform" ) && stageBlob["transform"].isObject() &&
         sJsonValueIsMeshLibAffineTransformShape( stageBlob["transform"] ) )
        return stageBlob["transform"];
    return std::nullopt;
}

/// Every parsable staging key must have a usable affine; at least one key must map to pipeline index 0 (initial).
bool sRevisionStagingSubtreeMeshLibCompatible( const Json::Value& staging )
{
    if ( !staging.isObject() )
        return false;
    bool anyStage = false;
    bool hasInitialStageIndex = false;
    for ( const auto& name : staging.getMemberNames() )
    {
        if ( !sJsonMemberNameIsParsableStagingStageKey( name ) )
            continue;
        const auto stageIdx = DataModel::parseStagingStageKeyToIndex( name );
        if ( !stageIdx )
            return false;
        anyStage = true;
        if ( !sMeshLibTransformJsonFromRevisionStageBlob( staging[name] ) )
            return false;
        if ( *stageIdx == 0 )
            hasInitialStageIndex = true;
    }
    return anyStage && hasInitialStageIndex;
}

/// Per-stage values must be objects `applyStagingFromJson` can feed to `parseTransformFromJson` (strip quaternion
/// wrapper).
Json::Value sNormalizeRevisionStagingForApply( const Json::Value& staging )
{
    Json::Value out( Json::objectValue );
    for ( const auto& name : staging.getMemberNames() )
    {
        if ( !sJsonMemberNameIsParsableStagingStageKey( name ) || !DataModel::parseStagingStageKeyToIndex( name ) )
            continue;
        if ( auto xf = sMeshLibTransformJsonFromRevisionStageBlob( staging[name] ) )
            out[name] = *xf;
    }
    return out;
}

/// Builds the `applyStagingFromJson` root: Universal 1-32 tooth keys whose `staging` stage keys all have a usable
/// affine and include index 0. Ignores `matrix_a`/`matrix_b` and per-stage quaternion siblings.
Json::Value sMeshLibStagingRootFromRevisionTeeth( const Json::Value& revisionObj )
{
    Json::Value root( Json::objectValue );
    if ( !revisionObj.isObject() )
        return root;

    for ( const auto& toothKey : revisionObj.getMemberNames() )
    {
        const auto& tooth = revisionObj[toothKey];
        if ( !tooth.isObject() )
            continue;
        if ( !sToothIdFromMeshLibStyleJsonKey( toothKey ) )
            continue;

        // `sRevisionStagingSubtreeMeshLibCompatible` already requires a parsable stage key with usable affine at index
        // 0.
        Json::Value perTooth( Json::objectValue );
        if ( tooth.isMember( "staging" ) && sRevisionStagingSubtreeMeshLibCompatible( tooth["staging"] ) )
            perTooth = sNormalizeRevisionStagingForApply( tooth["staging"] );

        if ( perTooth.isObject() && !perTooth.getMemberNames().empty() )
            root[toothKey] = std::move( perTooth );
    }
    return root;
}

/// True if some tooth carries NON-EMPTY `staging` we failed to parse (distinguishes a stage-less revision -> identity
/// from a malformed one -> error). Empty/absent `staging` is a legitimate no-movement setup and does NOT count.
bool sRevisionHasUnparseableNonEmptyStaging( const Json::Value& revisionObj )
{
    if ( !revisionObj.isObject() )
        return false;
    for ( const auto& toothKey : revisionObj.getMemberNames() )
    {
        const Json::Value& tooth = revisionObj[toothKey];
        if ( !tooth.isObject() || !tooth.isMember( "staging" ) )
            continue;
        // Mirror the importer's key filter (Universal 1-32): staging under a skipped key is never applied, so junk
        // there must not hard-fail the whole import.
        if ( !sToothIdFromMeshLibStyleJsonKey( toothKey ) )
            continue;
        const Json::Value& staging = tooth["staging"];
        if ( staging.isObject() && !staging.getMemberNames().empty() &&
             !sRevisionStagingSubtreeMeshLibCompatible( staging ) )
            return true;
    }
    return false;
}

MR::Expected<std::vector<std::pair<int, std::string>>> sSortedRevisionEntries( const Json::Value& bundle )
{
    static const std::regex kRevRe( R"(^Revision_(\d+)$)", std::regex_constants::icase );
    std::vector<std::pair<int, std::string>> tmp;
    if ( !bundle.isObject() )
        return MR::unexpected( std::string( "revisions JSON: expected object at root." ) );

    for ( const auto& name : bundle.getMemberNames() )
    {
        std::smatch m;
        if ( !std::regex_match( name, m, kRevRe ) )
            continue;
        try
        {
            const int n = std::stoi( m[1].str() );
            if ( n < 1 )
            {
                return MR::unexpected(
                    fmt::format(
                        "revisions JSON: key '{}' must use a 1-based setup index (Revision_1, Revision_01, ...).",
                        name ) );
            }
            tmp.push_back( { n, name } );
        }
        catch ( ... )
        {
            return MR::unexpected( fmt::format( "revisions JSON: invalid revision index in key '{}'.", name ) );
        }
    }
    if ( tmp.empty() )
        return MR::unexpected( std::string( "revisions JSON: no Revision_NN keys at root." ) );

    std::sort( tmp.begin(), tmp.end(), []( const auto& a, const auto& b ) { return a.first < b.first; } );
    for ( size_t i = 1; i < tmp.size(); ++i )
    {
        if ( tmp[i].first == tmp[i - 1].first )
        {
            return MR::unexpected(
                fmt::format(
                    "revisions JSON: duplicate setup number {} (keys '{}' and '{}').", tmp[i].first, tmp[i - 1].second,
                    tmp[i].second ) );
        }
    }
    return tmp;
}

/// 1-based setup index from `status_block.statuses[]`: "approved by doctor" wins, else first "accepted for performing"
/// (ASCII case-insensitive).
std::optional<int> sMainRevisionNumFromStatusBlock( const Json::Value& bundle )
{
    if ( !bundle.isObject() || !bundle.isMember( "status_block" ) || !bundle["status_block"].isObject() )
        return std::nullopt;
    const Json::Value& sb = bundle["status_block"];
    if ( !sb.isMember( "statuses" ) || !sb["statuses"].isArray() )
        return std::nullopt;

    const Json::Value& arr = sb["statuses"];
    static constexpr const char* kApproved = "approved by doctor";
    static constexpr const char* kAccepted = "accepted for performing";

    std::optional<int> acceptedIdx;
    for ( Json::ArrayIndex i = 0; i < arr.size(); ++i )
    {
        if ( !arr[i].isString() )
            continue;
        std::string cell = Utils::Strings::trimAscii( arr[i].asString() );
        if ( cell.empty() )
            continue;
        Utils::Strings::toLowerAsciiInPlace( cell );
        if ( cell.find( kApproved ) != std::string::npos )
            return static_cast<int>( i ) + 1;
        if ( !acceptedIdx && cell.find( kAccepted ) != std::string::npos )
            acceptedIdx = static_cast<int>( i ) + 1;
    }
    return acceptedIdx;
}

Json::Value sIdentityStagingRootForJawPair( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    Json::Value root( Json::objectValue );
    const Json::Value idXf = DataModel::makeIdentityMeshLibTransformJson();
    for ( const ToothID tid : DataModel::getTeethIds( jawPair, JawType::Unknown ) )
    {
        Json::Value perTooth( Json::objectValue );
        perTooth["Stage_01"] = idXf;
        root[fmt::format( "{}", tid.universal() )] = std::move( perTooth );
    }
    return root;
}

MR::Expected<MainRevisionCalculationResult> sCalculateMainRevision()
{
    if ( !DataModel::isCaseOpened() )
        return MR::unexpected( std::string( "No case is open." ) );

    const int jpCount = DataModel::getJawPairCount();
    if ( jpCount < 1 )
        return MR::unexpected( std::string( "Cannot calculate main revision: case has no jaw pairs." ) );

    MainRevisionCalculationResult result;
    for ( int i = 0; i < jpCount; ++i )
    {
        const std::shared_ptr<DataModel::JawPair>& jp = DataModel::getJawPair( i );
        if ( !jp )
        {
            Logs::warn( "setup {} (jaw pair index {}) is null while picking main revision.", i + 1, i );
            continue;
        }

        int nonIdentityFinalCount = 0;
        int totalPresentedTeeth = 0;
        int nonCloseFinalVsInitialCount = 0;
        int maxStagesCountOnSetup = 0;
        for ( const std::shared_ptr<DataModel::Tooth>& tooth :
              DataModel::getTeethPresented( jp, INT_MAX, JawType::Unknown ) )
        {
            if ( !tooth )
                continue;
            ++totalPresentedTeeth;
            maxStagesCountOnSetup = std::max( maxStagesCountOnSetup, tooth->getStages().count() );
            if ( !XfUtils::closeEnough(
                     tooth->getStages().getFinalXf(), MR::AffineXf3f{}, DataModel::ToothStages::COMBINED_XF_EPSILON ) )
                ++nonIdentityFinalCount;
            if ( !XfUtils::closeEnough(
                     tooth->getStages().getFinalXf(), tooth->getStages().getInitialXf(),
                     DataModel::ToothStages::COMBINED_XF_EPSILON ) )
                ++nonCloseFinalVsInitialCount;
        }

        Logs::info(
            "setup {} (jaw pair index {}) has {} / {} teeth with non-closeEnough FinalPos XF (vs identity).", i + 1, i,
            nonIdentityFinalCount, totalPresentedTeeth );

        if ( totalPresentedTeeth == 0 )
        {
            Logs::warn( "setup {} has no presented teeth and is excluded from main setup pick.", i + 1 );
            continue;
        }

        const bool twoStageOnlySetup = ( totalPresentedTeeth > 0 && maxStagesCountOnSetup == 2 );
        if ( twoStageOnlySetup )
        {
            if ( nonCloseFinalVsInitialCount > 0 )
            {
                Logs::warn(
                    "setup {} has only 2 staging stages (initial/final) and is excluded from main setup pick; "
                    "for {} / {} teeth final XF differs from initial XF.",
                    i + 1, nonCloseFinalVsInitialCount, totalPresentedTeeth );
            }
            else
            {
                Logs::info(
                    "setup {} has only 2 staging stages (initial/final) and is excluded from main setup pick.", i + 1 );
            }
            continue;
        }

        if ( nonIdentityFinalCount > result.nonIdentityFinalCount )
        {
            result.nonIdentityFinalCount = nonIdentityFinalCount;
            result.mainIdx = i;
        }
    }

    if ( result.mainIdx < 0 )
    {
        return MR::unexpected(
            std::string(
                "Failed to pick main setup by FinalPos transforms (all setups are excluded as 2-stage or unavailable)." ) );
    }

    return result;
}

void sDetectAndMarkExtractedTeethOnMainRevision(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int mainRevisionOneBased )
{
    if ( !jawPair )
        return;
    constexpr float kWarnIfSignedDistBelow = -0.5f;
    constexpr float kExtractIfSignedDistBelow = -1.0f;
    const float kIdentityAEpsilon = DataModel::ToothStages::COMBINED_XF_EPSILON;

    // A ~ identity (translation `b` ignored): compare finalXf with `{ Matrix3f{}, finalXf.b }` via `closeEnough`.
    const auto hasIdentityFinalA = [&]( const std::shared_ptr<DataModel::Tooth>& tooth ) -> bool
    {
        if ( !tooth )
            return false;
        const MR::AffineXf3f& finalXf = tooth->getStages().getFinalXf();
        return XfUtils::closeEnough( finalXf, MR::AffineXf3f{ MR::Matrix3f{}, finalXf.b }, kIdentityAEpsilon );
    };

    std::unordered_set<ToothID> toExtract;

    // Pass 1: adjacent final-pose penetration. Warn < -0.5 mm; at < -1.0 mm mark the (single) A~I tooth Extracted.
    // Both A~I -> ambiguous, skip both.
    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        for ( const std::shared_ptr<DataModel::Tooth>& tooth :
              DataModel::getTeethPresented( jawPair, INT_MAX, jawType ) )
        {
            if ( !tooth )
                continue;
            const ToothID tid = tooth->getToothID();
            const ToothID nextId = DataModel::getNextToothPresentedId( jawPair, tid, INT_MAX );
            // `getNextToothPresentedId` crosses jaws (U16 -> U17), so a same-jaw guard is required.
            if ( !nextId.isValid() || nextId.jawType() != tid.jawType() )
                continue;
            const auto nextTooth = DataModel::getTooth( jawPair, nextId );
            if ( !nextTooth )
                continue;

            // Same path as the IP-label UI, but reporting the geometry itself, with no stripped enamel counted in
            const auto contact = TeethContacts::ContactMeasurer::ofGeometry()(
                tooth, nextTooth, tooth->getStages().getFinalXf(), nextTooth->getStages().getFinalXf() );
            if ( !contact )
                continue;
            const float signedDist = contact->distance;
            if ( signedDist >= kWarnIfSignedDistBelow )
                continue;

            Logs::warn(
                "main revision {} - teeth U{} (FDI {}) and U{} (FDI {}) mesh signed distance {:.3f} (warn if < {:.1f}).",
                mainRevisionOneBased, tid.universal(), tid.fdi(), nextId.universal(), nextId.fdi(), signedDist,
                kWarnIfSignedDistBelow );

            if ( signedDist >= kExtractIfSignedDistBelow )
                continue;

            const bool aIdentFirst = hasIdentityFinalA( tooth );
            const bool aIdentSecond = hasIdentityFinalA( nextTooth );
            if ( aIdentFirst && !aIdentSecond )
            {
                toExtract.insert( tid );
                Logs::warn(
                    "main revision {} - tooth U{} (FDI {}) marked Extracted (A~I; penetrates U{} (FDI {}) at "
                    "signed distance {:.3f} < {:.1f}).",
                    mainRevisionOneBased, tid.universal(), tid.fdi(), nextId.universal(), nextId.fdi(), signedDist,
                    kExtractIfSignedDistBelow );
            }
            else if ( !aIdentFirst && aIdentSecond )
            {
                toExtract.insert( nextId );
                Logs::warn(
                    "main revision {} - tooth U{} (FDI {}) marked Extracted (A~I; penetrates U{} (FDI {}) at "
                    "signed distance {:.3f} < {:.1f}).",
                    mainRevisionOneBased, nextId.universal(), nextId.fdi(), tid.universal(), tid.fdi(), signedDist,
                    kExtractIfSignedDistBelow );
            }
            else if ( aIdentFirst && aIdentSecond )
            {
                Logs::info(
                    "main revision {} - both adjacent teeth U{} (FDI {}) and U{} (FDI {}) have A~I while "
                    "penetrating (signed distance {:.3f} < {:.1f}); neither marked as Extracted (ambiguous).",
                    mainRevisionOneBased, tid.universal(), tid.fdi(), nextId.universal(), nextId.fdi(), signedDist,
                    kExtractIfSignedDistBelow );
            }
        }
    }

    // Pass 2: third molars (universal 1/16/17/32). Mark Extracted if its A~I and the single same-jaw neighbor's A is
    // not ~I (even without penetration).
    for ( const int thirdMolarUniversal : { 1, 16, 17, 32 } )
    {
        const ToothID tid = ToothID::fromUniversal( thirdMolarUniversal );
        if ( !tid.isValid() || !DataModel::isToothPresented( jawPair, tid, INT_MAX ) )
            continue;
        const auto tooth = DataModel::getTooth( jawPair, tid );
        if ( !tooth || !hasIdentityFinalA( tooth ) )
            continue;

        // End-of-arch: only one of prev/next is valid in the same jaw.
        ToothID neighborId = DataModel::getNextToothPresentedId( jawPair, tid, INT_MAX );
        if ( !neighborId.isValid() || neighborId.jawType() != tid.jawType() )
            neighborId = DataModel::getPrevToothPresentedId( jawPair, tid, INT_MAX );
        if ( !neighborId.isValid() || neighborId.jawType() != tid.jawType() )
            continue;

        const auto neighborTooth = DataModel::getTooth( jawPair, neighborId );
        if ( !neighborTooth )
            continue;
        if ( hasIdentityFinalA( neighborTooth ) )
            continue;

        if ( toExtract.insert( tid ).second )
        {
            Logs::warn(
                "main revision {} - third molar U{} (FDI {}) marked Extracted (A~I; neighbor U{} (FDI {}) has normal A).",
                mainRevisionOneBased, tid.universal(), tid.fdi(), neighborId.universal(), neighborId.fdi() );
        }
    }

    for ( const ToothID tid : toExtract )
        DataModel::setToothStatus( jawPair, tid, ToothChartStatus::Extracted );

    Logs::info(
        "main revision {} - marked {} tooth(teeth) as Extracted on this jaw pair.", mainRevisionOneBased,
        toExtract.size() );
}

Json::Value sCollisionsJson( const std::vector<StagingCollisions::StageCollision>& collisions )
{
    Json::Value array( Json::arrayValue );
    for ( const auto& collision : collisions )
    {
        Json::Value item( Json::objectValue );
        item["Stage"] = collision.stage;
        item["Tooth"] = collision.toothPair.toothId.fdi();
        item["NextTooth"] = collision.toothPair.nextToothId.fdi();
        item["SignedDistance"] = collision.signedDistance;
        item["Depth"] = collision.depth;
        array.append( item );
    }
    return array;
}

void sApplySimpleStrategyToBothJaws( const StagingStrategies::StagingSpeed speed )
{
    const auto& activeJawPair = DataModel::getActiveJawPair();
    StagingStrategies::CommonStrategyParams params;
    params.speed = speed;
    StagingStrategies::applySimpleStrategy( activeJawPair, JawType::Upper, params );
    StagingStrategies::applySimpleStrategy( activeJawPair, JawType::Lower, params );
    // a re-applied strategy moves the final stage, which may leave an extraction scheduled past the end of the plan
    ToothChartUtils::correctExtractedOnStageTeethStatus(
        activeJawPair, DataModel::StageController::instance().getFinal().index );
}

void sApplyDistalizationToBothJaws( const int fraction )
{
    const auto& activeJawPair = DataModel::getActiveJawPair();
    StagingStrategies::DistalizationStrategyParams params;
    params.fraction = fraction;
    StagingStrategies::applyDistalizationStrategy( activeJawPair, JawType::Upper, params );
    StagingStrategies::applyDistalizationStrategy( activeJawPair, JawType::Lower, params );
    // a re-applied strategy moves the final stage, which may leave an extraction scheduled past the end of the plan
    ToothChartUtils::correctExtractedOnStageTeethStatus(
        activeJawPair, DataModel::StageController::instance().getFinal().index );
}

void sApplyStagingToBothJaws( const SmileInspectorConsole::StagingForCollisionReport staging )
{
    if ( staging == SmileInspectorConsole::StagingForCollisionReport::SimpleAverageSpeed )
        sApplySimpleStrategyToBothJaws( StagingStrategies::StagingSpeed::Average );
    else if ( staging == SmileInspectorConsole::StagingForCollisionReport::SimpleMaximumSpeed )
        sApplySimpleStrategyToBothJaws( StagingStrategies::StagingSpeed::Maximum );
    else if ( staging == SmileInspectorConsole::StagingForCollisionReport::DistalizationHalf )
        sApplyDistalizationToBothJaws( 2 );
    else if ( staging == SmileInspectorConsole::StagingForCollisionReport::DistalizationThird )
        sApplyDistalizationToBothJaws( 3 );
}

const char* sStagingName( const SmileInspectorConsole::StagingForCollisionReport staging )
{
    switch ( staging )
    {
    case SmileInspectorConsole::StagingForCollisionReport::SimpleAverageSpeed:
        return "SimpleAverageSpeed";
    case SmileInspectorConsole::StagingForCollisionReport::SimpleMaximumSpeed:
        return "SimpleMaximumSpeed";
    case SmileInspectorConsole::StagingForCollisionReport::DistalizationHalf:
        return "DistalizationHalf";
    case SmileInspectorConsole::StagingForCollisionReport::DistalizationThird:
        return "DistalizationThird";
    default:
        return "KeepCaseStaging";
    }
}

float sTotalPlannedIPR( const DataModel::JawPair& jawPair )
{
    float total = 0.f;
    for ( const auto& [toothPair, iprByStage] : jawPair.getIPR() )
    {
        for ( const auto& [stage, value] : iprByStage )
        {
            total += value;
        }
    }
    return total;
}

Json::Value sFinalPositionJson( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    std::vector<StagingCollisions::StageCollision> collisions;
    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        StagingCollisions::DetectParams detectParams;
        detectParams.jawType = jawType;
        const auto jawCollisions = StagingCollisions::detectFinalPositionCollisions( jawPair, detectParams );
        collisions.insert( collisions.end(), jawCollisions.begin(), jawCollisions.end() );
    }

    float maxDepth = 0.f;
    for ( const auto& collision : collisions )
    {
        maxDepth = std::max( maxDepth, collision.depth );
    }

    Json::Value json( Json::objectValue );
    json["CollisionCount"] = static_cast<int>( collisions.size() );
    json["MaxDepth"] = maxDepth;
    json["Collisions"] = sCollisionsJson( collisions );
    return json;
}

// Stage, origin and type of every key point, and whether it repeats the pose of the one before it.
Json::Value sKeyPointsOfEveryTooth( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    Json::Value teethJson( Json::objectValue );
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair ) )
    {
        Json::Value toothJson( Json::arrayValue );
        const MR::AffineXf3f* previousXf = nullptr;
        for ( const auto& [stage, keyPoint] : tooth->getStages() )
        {
            Json::Value item( Json::objectValue );
            item["Stage"] = stage;
            item["Origin"] = static_cast<int>( keyPoint.origin );
            item["Type"] = static_cast<int>( keyPoint.type );
            item["SameAsPrevious"] = previousXf &&
                XfUtils::closeEnough( *previousXf, keyPoint.xf, DataModel::ToothStages::COMBINED_XF_EPSILON );
            previousXf = &keyPoint.xf;
            toothJson.append( item );
        }
        teethJson[fmt::format( "{}", tooth->getToothID().fdi() )] = toothJson;
    }
    return teethJson;
}

Json::Value sRunResolveAndReport(
    const std::shared_ptr<DataModel::JawPair>& activeJawPair,
    const SmileInspectorConsole::StagingForCollisionReport staging,
    const SmileInspectorConsole::CollisionResolveOptions& options )
{
    const float totalIPRBefore = sTotalPlannedIPR( *activeJawPair );
    Json::Value resolveJson( Json::objectValue );
    int stagesSpentByPlanner = 0;
    int problemTeethBeforePlanner = -1;
    float maxDepthBeforePlanner = 0.f;
    if ( options.pipeline )
    {
        const auto configured = StagingCollisionResolve::configuredResolveParams();
        StagingConstructivePlanner::PlanParams planParams;
        planParams.jawType = options.jawType;
        // the planner takes only its share of the budget, so the resolver still has stages to finish the job with
        planParams.maxExtraStages = std::min( configured.maxExtraStages, configured.plannerStageShare );
        const auto planReport = StagingConstructivePlanner::rebuildStagingStageByStage( activeJawPair, planParams );
        stagesSpentByPlanner = planReport.addedStageCount;
        problemTeethBeforePlanner = planReport.problemToothCountBefore;
        maxDepthBeforePlanner = planReport.maxDepthBefore;
        resolveJson["Method"] = "pipeline";
        resolveJson["PlannerTeethAfter"] = planReport.problemToothCountAfter;
        resolveJson["PlannerStages"] = stagesSpentByPlanner;
        resolveJson["PlannerKeptOriginal"] = planReport.keptOriginalPlan;
    }
    if ( options.constructive )
    {
        StagingConstructivePlanner::PlanParams planParams;
        planParams.jawType = options.jawType;
        planParams.maxExtraStages = StagingCollisionResolve::configuredResolveParams().maxExtraStages;
        const auto planReport = StagingConstructivePlanner::rebuildStagingStageByStage( activeJawPair, planParams );
        resolveJson["Method"] = "constructive";
        resolveJson["MaxExtraStages"] = planParams.maxExtraStages;
        resolveJson["ProblemTeethBefore"] = planReport.problemToothCountBefore;
        resolveJson["ProblemTeethAfter"] = planReport.problemToothCountAfter;
        resolveJson["MaxDepthBefore"] = planReport.maxDepthBefore;
        resolveJson["MaxDepthAfter"] = planReport.maxDepthAfter;
        resolveJson["AddedStages"] = planReport.addedStageCount;
        resolveJson["Waits"] = planReport.waitCount;
        resolveJson["SlowSteps"] = planReport.slowStepCount;
        resolveJson["KeptOriginalPlan"] = planReport.keptOriginalPlan;
        resolveJson["SkippedOnFinalPosition"] = planReport.skippedOnFinalPosition;
        resolveJson["SkippedOnInitialPosition"] = planReport.skippedOnInitialPosition;
        resolveJson["CollisionCountBefore"] = 0;
        resolveJson["CollisionCountAfter"] = 0;
        resolveJson["AppliedChanges"] = planReport.waitCount + planReport.slowStepCount;
    }
    else
    {
        auto resolveParams = StagingCollisionResolve::configuredResolveParams();
        resolveParams.jawType = options.jawType;
        resolveParams.maxExtraStages = std::max( 0, resolveParams.maxExtraStages - stagesSpentByPlanner );
        // --cancel-after is how the Cancel button of the progress dialog is measured without a running application
        const auto startedAt = std::chrono::steady_clock::now();
        std::optional<std::chrono::steady_clock::time_point> cancelRequestedAt;
        auto lastAskedAt = startedAt;
        int longestGapMs = 0;
        StagingCollisionResolve::ResolveProgressCallback progressCallback;
        if ( options.cancelAfterSeconds )
        {
            progressCallback = [&]( float, const StagingCollisionResolve::ResolveProgress& )
            {
                const auto now = std::chrono::steady_clock::now();
                // the gap between two asks is how long a pressed Cancel button would wait to be noticed
                longestGapMs = std::max(
                    longestGapMs,
                    static_cast<int>(
                        std::chrono::duration_cast<std::chrono::milliseconds>( now - lastAskedAt ).count() ) );
                lastAskedAt = now;
                if ( std::chrono::duration<float>( now - startedAt ).count() < *options.cancelAfterSeconds )
                {
                    return true;
                }
                if ( !cancelRequestedAt )
                {
                    cancelRequestedAt = now;
                }
                return false;
            };
        }
        const auto resolveReport = options.bestOfBoth
            ? StagingCollisionResolve::resolveStageCollisionsBestOfThree(
                  activeJawPair, resolveParams, progressCallback )
            : StagingCollisionResolve::resolveStageCollisions( activeJawPair, resolveParams, progressCallback );
        if ( options.cancelAfterSeconds )
        {
            resolveJson["ProgressGapMaxMs"] = longestGapMs;
        }
        if ( options.iprRelief && !resolveReport.unresolved.empty() )
        {
            const auto reliefPlan = StagingCollisionResolve::planIPRRelief(
                activeJawPair, resolveReport.unresolved, resolveParams.maxIPRPerContact, resolveParams.iprStep );
            // what the button does: re-applying the strategy is how the plan before the resolve is put back
            sApplyStagingToBothJaws( staging );
            const auto retryReport =
                StagingCollisionResolve::resolveWithAddedIPR( activeJawPair, resolveParams, reliefPlan );

            Json::Value reliefStepsJson( Json::arrayValue );
            for ( const auto& step : reliefPlan.steps )
            {
                Json::Value item( Json::objectValue );
                item["Tooth"] = step.toothPair.toothId.fdi();
                item["NextTooth"] = step.toothPair.nextToothId.fdi();
                item["Stage"] = step.stage;
                item["Value"] = step.value;
                reliefStepsJson.append( item );
            }
            resolveJson["IPRReliefSteps"] = reliefStepsJson;
            resolveJson["IPRReliefContacts"] = static_cast<int>( reliefPlan.steps.size() );
            resolveJson["IPRReliefTotalMm"] = reliefPlan.totalValue;
            resolveJson["IPRReliefShortOfNeed"] = reliefPlan.shortOfNeedCount;
            resolveJson["ProblemTeethAfterIPRRelief"] = retryReport.problemToothCountAfter;
            resolveJson["AddedStagesAfterIPRRelief"] = retryReport.addedStageCount;
            resolveJson["MaxDepthAfterIPRRelief"] = retryReport.maxDepthAfter;
        }
        if ( cancelRequestedAt )
        {
            resolveJson["Canceled"] = resolveReport.canceled;
            resolveJson["CancelLatencyMs"] =
                static_cast<int>( std::chrono::duration_cast<std::chrono::milliseconds>(
                                      std::chrono::steady_clock::now() - *cancelRequestedAt )
                                      .count() );
        }
        resolveJson["Winner"] = StagingCollisionResolve::toString( resolveReport.winner );
        resolveJson["MaxExtraStages"] = resolveParams.maxExtraStages;
        resolveJson["CollisionCountBefore"] = resolveReport.collisionCountBefore;
        resolveJson["CollisionCountAfter"] = resolveReport.collisionCountAfter;
        resolveJson["MaxDepthBefore"] = resolveReport.maxDepthBefore;
        resolveJson["MaxDepthAfter"] = resolveReport.maxDepthAfter;
        resolveJson["AppliedChanges"] = resolveReport.steps.applied;
        resolveJson["AdvancedArrivals"] = resolveReport.steps.advancedArrivals;
        resolveJson["DelayedArrivals"] = resolveReport.steps.delayedArrivals;
        resolveJson["Holds"] = resolveReport.steps.holds;
        resolveJson["LengthenedForHold"] = resolveReport.steps.lengthenedForHold;
        resolveJson["AddedStages"] = resolveReport.addedStageCount + stagesSpentByPlanner;
        resolveJson["SkippedOnFinalPosition"] = resolveReport.skippedOnFinalPosition;
        resolveJson["SkippedOnInitialPosition"] = resolveReport.skippedOnInitialPosition;
        resolveJson["ProblemTeethBefore"] =
            problemTeethBeforePlanner >= 0 ? problemTeethBeforePlanner : resolveReport.problemToothCountBefore;
        resolveJson["ProblemTeethAfter"] = resolveReport.problemToothCountAfter;
        if ( problemTeethBeforePlanner >= 0 )
        {
            resolveJson["MaxDepthBefore"] = maxDepthBeforePlanner;
        }
    }

    resolveJson["TotalIPRBefore"] = totalIPRBefore;
    resolveJson["TotalIPRAfter"] = sTotalPlannedIPR( *activeJawPair );
    resolveJson["KeyPoints"] = sKeyPointsOfEveryTooth( activeJawPair );
    return resolveJson;
}

} // namespace

namespace SmileInspectorConsole
{

MR::Expected<void> addTeethFromDirectory( const std::optional<std::filesystem::path>& teethDir )
{
    if ( !teethDir || teethDir->empty() )
        return {};

    if ( !std::filesystem::is_directory( *teethDir ) )
        return MR::unexpected( fmt::format( "--teeth is not a directory: {}", MR::utf8string( *teethDir ) ) );

    if ( !DataModel::isCaseOpened() )
        return MR::unexpected( std::string( "No case is open." ) );

    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return MR::unexpected( std::string( "No active jaw pair." ) );

    const std::optional<MR::AffineXf3f> teethWorldAlignXf = g_occlusalFacialTeethAlignXf;
    g_occlusalFacialTeethAlignXf.reset();

    struct Entry
    {
        int universal;
        std::filesystem::path path;
    };
    std::vector<Entry> entries;
    static const std::regex kToothRe( R"(tooth_(\d+))", std::regex_constants::icase );

    for ( const auto& dirEnt : std::filesystem::directory_iterator( *teethDir ) )
    {
        if ( !dirEnt.is_regular_file() )
            continue;
        const std::string fname = dirEnt.path().filename().string();
        if ( fname.starts_with( '.' ) ) // skip hidden / macOS metadata files
            continue;
        std::smatch m;
        if ( !std::regex_search( fname, m, kToothRe ) )
            continue;
        int universal = 0;
        try
        {
            universal = std::stoi( m[1].str() );
        }
        catch ( const std::exception& )
        {
            return MR::unexpected(
                fmt::format(
                    "Failed to parse universal tooth number in {}.", MR::utf8string( dirEnt.path().filename() ) ) );
        }
        entries.push_back( { universal, dirEnt.path() } );
    }

    // Sort by universal number (not filename: lexicographic puts "tooth_10" before "tooth_2"); order affects
    // `overlapWithOthers` trimming on the JawScan.
    std::sort(
        entries.begin(), entries.end(), []( const Entry& a, const Entry& b ) { return a.universal < b.universal; } );

    MR::FaceBitSet crownFacesUsedOnUpperJaw;
    MR::FaceBitSet crownFacesUsedOnLowerJaw;
    if ( const auto upperScan = DataModel::getJawScan( jawPair, JawType::Upper ) )
        for ( MR::FaceBitSet part : upperScan->getTeethArea() )
            crownFacesUsedOnUpperJaw |= part;
    if ( const auto lowerScan = DataModel::getJawScan( jawPair, JawType::Lower ) )
        for ( MR::FaceBitSet part : lowerScan->getTeethArea() )
            crownFacesUsedOnLowerJaw |= part;

    // Prebuild shared jaw/gingiva AABB trees and gingiva boundary loops once per jaw, before the parallel per-tooth
    // loop - otherwise a lazy getAABBTree would build inside a TBB context, and `findLeftBoundary` would rerun per
    // tooth.
    std::array<std::vector<MR::EdgeLoop>, 2> gingivaLoopsByJaw;
    for ( const JawType jt : { JawType::Upper, JawType::Lower } )
    {
        if ( const auto js = DataModel::getJawScan( jawPair, jt ); js && js->meshPtr() )
            Geometry::meshAABBTreeForceRecalculate( *js->meshPtr() );
        if ( const auto gs = DataModel::getGingivaScan( jawPair, jt ); gs && gs->meshPtr() )
        {
            Geometry::meshAABBTreeForceRecalculate( *gs->meshPtr() );
            gingivaLoopsByJaw[size_t( jt )] = MR::findLeftBoundary( gs->meshPtr()->topology );
        }
    }

    // Stage 1 (parallel): load + `sPrepareToothMesh` + compute crown FaceBitSet; touches only thread-local or read-only
    // shared state (prebuilt AABB trees, `gingivaLoopsByJaw`).
    // Stage 2 (sequential): trim overlap with already-processed crowns, add Tooth/Crown, update per-jaw accumulators -
    // sequential because `crownFacesUsedOn{Upper,Lower}Jaw` and `getTeethArea()` are read-modify-write across entries.
    struct PreparedTooth
    {
        ToothID tid;
        JawType jt{};
        std::shared_ptr<MR::Mesh> toothMesh;
        std::shared_ptr<DataModel::Tooth> tooth;
        MR::FaceBitSet crownOnTooth;
        std::string error; // non-empty => abort stage 2
    };
    std::vector<PreparedTooth> prepared( entries.size() );

    tbb::parallel_for(
        size_t( 0 ), entries.size(),
        [&]( size_t i )
        {
            const Entry& e = entries[i];
            PreparedTooth& out = prepared[i];

            if ( e.universal < 1 || e.universal > 32 )
            {
                out.error = fmt::format(
                    "Invalid universal tooth number {} in file {} (expected 1-32).", e.universal,
                    MR::utf8string( e.path.filename() ) );
                return;
            }

            const ToothID tid = ToothID::fromUniversal( e.universal );
            if ( !tid.isValid() )
            {
                out.error = fmt::format( "Invalid ToothID for universal {}.", e.universal );
                return;
            }

            const JawType jt = tid.jawType();
            const auto jawScan = DataModel::getJawScan( jawPair, jt );
            if ( !jawScan || !jawScan->meshPtr() )
            {
                out.error = fmt::format(
                    "No JawScan for {} jaw (tooth U{} (FDI {})).", toString( jt ), e.universal, tid.fdi() );
                return;
            }

            auto meshOpt = MR::MeshLoad::fromAnySupportedFormat( e.path, {} );
            if ( !meshOpt.has_value() )
            {
                out.error = fmt::format( "Failed to load tooth mesh: {}", MR::utf8string( e.path ) );
                return;
            }
            meshOpt->pack();
            auto toothMesh = std::make_shared<MR::Mesh>( std::move( *meshOpt ) );
            if ( teethWorldAlignXf )
                toothMesh->transform( *teethWorldAlignXf );

            sPrepareToothMesh(
                *toothMesh,
                fmt::format( "U{} (FDI {}) ({})", e.universal, tid.fdi(), MR::utf8string( e.path.filename() ) ) );

            auto tooth = std::make_shared<DataModel::Tooth>();
            tooth->setToothID( tid );
            tooth->setName( fmt::format( "Tooth {}", tid.fdi() ) );
            tooth->setMesh( toothMesh );

            const MR::Mesh& jawRef = *jawScan->meshPtr();
            MR::Expected<MR::FaceBitSet> crownOnToothRes;
            if ( const auto gingivaScan = DataModel::getGingivaScan( jawPair, jt );
                 gingivaScan && gingivaScan->meshPtr() )
            {
                crownOnToothRes = sCrownFacesFromGingivaHoleRibbon(
                    *toothMesh, *gingivaScan->meshPtr(), gingivaLoopsByJaw[size_t( jt )] );
                if ( !crownOnToothRes && crownOnToothRes.error() == kToothNotInsideGingivaHoleErr )
                    crownOnToothRes = sCrownFacesFromSignedDistanceToJaw( *toothMesh, jawRef );
            }
            else
                crownOnToothRes = sCrownFacesFromSignedDistanceToJaw( *toothMesh, jawRef );
            if ( !crownOnToothRes )
            {
                out.error = fmt::format( "Tooth U{} (FDI {}): {}", e.universal, tid.fdi(), crownOnToothRes.error() );
                return;
            }

            MR::FaceBitSet crownOnTooth = std::move( *crownOnToothRes );
            crownOnTooth = MR::MeshComponents::getLargestComponent( { *toothMesh, &crownOnTooth } );
            if ( crownOnTooth.none() )
            {
                out.error = fmt::format(
                    "Tooth U{} (FDI {}): crown faces empty after restricting to a single connected component.",
                    e.universal, tid.fdi() );
                return;
            }

            const MR::EdgeLoops crownHoles = MR::findRightBoundary( toothMesh->topology, crownOnTooth );
            if ( crownHoles.empty() )
            {
                out.error = fmt::format(
                    "Tooth U{} (FDI {}): crown region boundary has no loops (expected one opening / single contour).",
                    e.universal, tid.fdi() );
                return;
            }
            if ( crownHoles.size() > 1 )
                Logs::warn(
                    "Tooth U{} (FDI {}): crown region has {} boundary loops (expected 1).", e.universal, tid.fdi(),
                    crownHoles.size() );

            tooth->setCrownFaces( crownOnTooth );

            out.tid = tid;
            out.jt = jt;
            out.toothMesh = std::move( toothMesh );
            out.tooth = std::move( tooth );
            out.crownOnTooth = std::move( crownOnTooth );
        } );

    for ( size_t i = 0; i < entries.size(); ++i )
    {
        const Entry& e = entries[i];
        const PreparedTooth& p = prepared[i];
        if ( !p.error.empty() )
            return MR::unexpected( p.error );

        const ToothID tid = p.tid;
        const JawType jt = p.jt;
        const auto jawScan = DataModel::getJawScan( jawPair, jt );
        const MR::Mesh& jawRef = *jawScan->meshPtr();
        const std::shared_ptr<MR::Mesh>& toothMesh = p.toothMesh;
        const std::shared_ptr<DataModel::Tooth>& tooth = p.tooth;
        const MR::FaceBitSet& crownOnTooth = p.crownOnTooth;

        auto jawCrownFacesRes = sJawCrownFacesFromToothCrownRegion( *toothMesh, jawRef, crownOnTooth );
        if ( !jawCrownFacesRes )
            return MR::unexpected(
                fmt::format( "Tooth U{} (FDI {}): {}", e.universal, tid.fdi(), jawCrownFacesRes.error() ) );
        MR::FaceBitSet jawCrownFaces = std::move( *jawCrownFacesRes );

        MR::FaceBitSet& usedOnThisJaw = ( jt == JawType::Upper ) ? crownFacesUsedOnUpperJaw : crownFacesUsedOnLowerJaw;
        const auto& teethAreaOnJaw = jawScan->getTeethArea();
        const bool hadTeethArea = teethAreaOnJaw.index()[tid];
        MR::FaceBitSet previousTeethAreaRegion;
        if ( hadTeethArea )
            previousTeethAreaRegion = teethAreaOnJaw[tid];

        // Faces assigned to other teeth on this JawScan (excluding this tooth's previous region, which gets replaced).
        MR::FaceBitSet occupiedByOtherTeeth = usedOnThisJaw;
        if ( hadTeethArea )
            occupiedByOtherTeeth -= previousTeethAreaRegion;

        // Region is already a single component; re-run largest-component only if overlap trim disconnected it.
        const MR::FaceBitSet overlapWithOthers = jawCrownFaces & occupiedByOtherTeeth;
        if ( overlapWithOthers.any() )
        {
            Logs::debug(
                "Tooth U{} (FDI {}): trimmed {} JawScan faces that overlapped other teeth crown regions.", e.universal,
                tid.fdi(), overlapWithOthers.count() );
            jawCrownFaces -= overlapWithOthers;
            if ( jawCrownFaces.none() )
                return MR::unexpected(
                    fmt::format(
                        "Tooth U{} (FDI {}): JawScan crown region empty after removing overlap with other crowns.",
                        e.universal, tid.fdi() ) );
            jawCrownFaces = MR::MeshComponents::getLargestComponent( { jawRef, &jawCrownFaces } );
            if ( jawCrownFaces.none() )
                return MR::unexpected(
                    fmt::format(
                        "Tooth U{} (FDI {}): largest JawScan component empty after overlap trim.", e.universal,
                        tid.fdi() ) );
        }

        // Crown mesh is ONLY a JawScan submesh (FaceBitSet on jawRef.topology); the full library tooth mesh +
        // crownFaces stay on Tooth and are never passed to Crown::setMesh.
        auto crownMesh = std::make_shared<MR::Mesh>();
        crownMesh->addMeshPart( MR::MeshPart( jawRef, &jawCrownFaces ) );
        crownMesh->pack();

        // Same field order as SegmentationPlugin::separateTeeth_: mesh, tooth id, name, visibility, then addCrown.
        auto crown = std::make_shared<DataModel::Crown>();
        crown->setMesh( crownMesh );
        crown->setToothID( tid );
        crown->setName( fmt::format( "Crown {}", tid.fdi() ) );
        crown->setVisible( true );

        if ( !DataModel::addTooth( jawPair, tooth ) )
            return MR::unexpected(
                fmt::format( "Failed to add Tooth for universal {} (FDI {}).", e.universal, tid.fdi() ) );
        if ( !DataModel::addCrown( jawPair, crown ) )
            return MR::unexpected(
                fmt::format( "Failed to add Crown for universal {} (FDI {}).", e.universal, tid.fdi() ) );
        if ( !DataModel::getCrown( jawPair, tid ) )
            return MR::unexpected(
                fmt::format(
                    "Internal: Crown not found after addCrown for universal {} (FDI {}).", e.universal, tid.fdi() ) );

        jawPair->getToothChartRef().setStatus( tid, ToothChartStatus::Exist );

        if ( hadTeethArea )
            usedOnThisJaw -= previousTeethAreaRegion;
        usedOnThisJaw |= jawCrownFaces;
        DentalContainer<MR::FaceBitSet> teethArea = jawScan->getTeethArea();
        teethArea[tid] = std::move( jawCrownFaces );
        jawScan->setTeethArea( teethArea );

        Logs::info(
            "loaded tooth U{} (FDI {}) from {}", e.universal, tid.fdi(),
            MR::utf8string( std::filesystem::absolute( e.path ) ) );
    }

    if ( entries.empty() )
        Logs::warn(
            "No files matching tooth_<N> in name under {}.", MR::utf8string( std::filesystem::absolute( *teethDir ) ) );
    else
        sApplyToothBasisFromCrownsOnJawPair( jawPair );

    return {};
}

MR::Expected<void> addLandmarksFromDirectory( const std::optional<std::filesystem::path>& landmarksDir )
{
    if ( !landmarksDir || landmarksDir->empty() )
        return {};

    if ( !std::filesystem::is_directory( *landmarksDir ) )
        return MR::unexpected(
            fmt::format( "Landmarks path is not a directory: {}", MR::utf8string( *landmarksDir ) ) );

    if ( !DataModel::isCaseOpened() )
        return MR::unexpected( std::string( "No case is open." ) );

    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return MR::unexpected( std::string( "No active jaw pair." ) );

    struct Entry
    {
        int universal;
        std::filesystem::path path;
    };
    std::vector<Entry> entries;
    static const std::regex kLandmarksRe( R"(Landmarks_(\d+))", std::regex_constants::icase );

    for ( const auto& dirEnt : std::filesystem::directory_iterator( *landmarksDir ) )
    {
        if ( !dirEnt.is_regular_file() )
            continue;
        const std::string fname = dirEnt.path().filename().string();
        if ( fname.starts_with( '.' ) ) // skip hidden / macOS metadata files
            continue;
        std::smatch m;
        if ( !std::regex_search( fname, m, kLandmarksRe ) )
            continue;
        int universal = 0;
        try
        {
            universal = std::stoi( m[1].str() );
        }
        catch ( const std::exception& )
        {
            return MR::unexpected(
                fmt::format(
                    "Failed to parse universal tooth number in {}.", MR::utf8string( dirEnt.path().filename() ) ) );
        }
        entries.push_back( { universal, dirEnt.path() } );
    }

    for ( const Entry& e : entries )
    {
        if ( e.universal < 1 || e.universal > 32 )
            return MR::unexpected(
                fmt::format(
                    "Invalid universal tooth number {} in file {} (expected 1-32).", e.universal,
                    MR::utf8string( e.path.filename() ) ) );

        const ToothID tid = ToothID::fromUniversal( e.universal );
        if ( !tid.isValid() )
            return MR::unexpected( fmt::format( "Invalid ToothID for universal {}.", e.universal ) );

        auto cloudRes = MR::PointsLoad::fromAnySupportedFormat( e.path, {} );
        if ( !cloudRes )
            return MR::unexpected( fmt::format( "Failed to load landmarks: {}", cloudRes.error() ) );

        const MR::PointCloud& pc = *cloudRes;
        std::array<MR::Vector3f, 7> lm{};
        size_t n = 0;
        for ( MR::VertId v : pc.validPoints )
        {
            if ( n >= 7 )
                break;
            lm[n++] = pc.points[v];
        }
        if ( n < 7 )
            return MR::unexpected(
                fmt::format(
                    "Landmarks U{} (FDI {}): need 7 valid coordinate lines in {} (found {}).", e.universal, tid.fdi(),
                    MR::utf8string( e.path ), n ) );

        if ( auto r = sUpdateToothBasesWithLandmarksData( jawPair, tid, lm, MR::utf8string( e.path ) ); !r )
            return r;
    }

    if ( entries.empty() )
        Logs::warn(
            "No files matching Landmarks_<N> in name under {}.",
            MR::utf8string( std::filesystem::absolute( *landmarksDir ) ) );

    return {};
}

MR::Expected<void> addLandmarksFromPath( const std::optional<std::filesystem::path>& landmarksPath )
{
    if ( !landmarksPath || landmarksPath->empty() )
        return {};

    if ( !std::filesystem::is_regular_file( *landmarksPath ) )
    {
        Logs::warn(
            "Landmarks file not found or not a regular file (skip landmarks): {}.", MR::utf8string( *landmarksPath ) );
        return {};
    }

    if ( !DataModel::isCaseOpened() )
        return MR::unexpected( std::string( "No case is open." ) );

    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return MR::unexpected( std::string( "No active jaw pair." ) );

    const auto jsonRes = MR::deserializeJsonValue( *landmarksPath );
    if ( !jsonRes )
        return MR::unexpected( fmt::format( "Failed to parse landmarks JSON: {}", jsonRes.error() ) );

    const Json::Value& root = jsonRes.value();
    if ( !root.isObject() )
        return MR::unexpected( std::string( "Landmarks JSON: expected object at root." ) );

    int applied = 0;
    for ( const auto& toothKey : root.getMemberNames() )
    {
        const auto tidOpt = sToothIdFromMeshLibStyleJsonKey( toothKey );
        if ( !tidOpt )
        {
            Logs::warn(
                "Landmarks JSON: skipping tooth key '{}' (not Universal 1-32; FDI is not accepted).", toothKey );
            continue;
        }

        const Json::Value& arr = root[toothKey];
        if ( !arr.isArray() || static_cast<int>( arr.size() ) < 7 )
        {
            return MR::unexpected(
                fmt::format(
                    "Landmarks JSON: tooth {} (FDI {}) must be an array of at least 7 points in {}.", toothKey,
                    tidOpt->fdi(), MR::utf8string( *landmarksPath ) ) );
        }

        std::array<MR::Vector3f, 7> lm{};
        for ( int i = 0; i < 7; ++i )
        {
            const Json::Value& pt = arr[i];
            if ( !pt.isObject() || !pt["x"].isNumeric() || !pt["y"].isNumeric() || !pt["z"].isNumeric() )
                return MR::unexpected(
                    fmt::format(
                        "Landmarks JSON: tooth {} (FDI {}) point[{}] must be object with numeric x,y,z in {}.",
                        toothKey, tidOpt->fdi(), i, MR::utf8string( *landmarksPath ) ) );
            lm[i] = { pt["x"].asFloat(), pt["y"].asFloat(), pt["z"].asFloat() };
            if ( sLandmarkHasHugeCoord( lm[i] ) )
                lm[i] = {};
        }

        if ( auto r = sUpdateToothBasesWithLandmarksData(
                 jawPair, *tidOpt, lm, MR::utf8string( std::filesystem::absolute( *landmarksPath ) ) );
             !r )
            return r;
        ++applied;
    }

    if ( applied == 0 )
        Logs::warn( "No valid landmark entries in {}.", MR::utf8string( std::filesystem::absolute( *landmarksPath ) ) );

    return {};
}

MR::Expected<void> createNewCaseLocal(
    const std::filesystem::path& outDir, const std::string& caseName,
    const std::optional<std::filesystem::path>& upperScan, const std::optional<std::filesystem::path>& lowerScan,
    const std::string& patientFirstName, const std::string& patientLastName, const std::string& doctorFirstName,
    const std::string& doctorLastName )
{
    if ( patientFirstName.empty() || patientLastName.empty() )
        return MR::unexpected( std::string( "Patient first and last name are required." ) );

    if ( auto v = sValidateCaseName( caseName ); !v )
        return v;

    const bool wantUpper = upperScan && !upperScan->empty();
    const bool wantLower = lowerScan && !lowerScan->empty();
    if ( !wantUpper && !wantLower )
        return MR::unexpected(
            std::string( "Provide at least one of --upper-scan or --lower-scan with a mesh file path." ) );

    // Resolve treatment presets before prepareScans (fail fast on config without loading meshes).
    std::string treatmentPlanStrategy = DataModel::readDefaultStageRestrictionsPreset();
    const auto presetNames = DataModel::readStageRestrictionPresetNames();
    if ( std::find( presetNames.begin(), presetNames.end(), treatmentPlanStrategy ) == presetNames.end() )
    {
        return MR::unexpected(
            fmt::format(
                "Wrong default stage restrictions preset {}; available: [{}]", treatmentPlanStrategy,
                std::accumulate(
                    presetNames.begin(), presetNames.end(), std::string(),
                    []( std::string a, const std::string& b ) { return a.empty() ? b : a + ", " + b; } ) ) );
    }

    auto treatmentRestrictionsRes = DataModel::readTreatmentRestrictions( "Normal" );
    if ( !treatmentRestrictionsRes )
        return MR::unexpected( treatmentRestrictionsRes.error() );

    auto stageRestrictionsRes = DataModel::readStageRestrictions( treatmentPlanStrategy );
    if ( !stageRestrictionsRes )
        return MR::unexpected( stageRestrictionsRes.error() );

    auto defaultToothChart = MLHelpers::getConfig<DataModel::ToothChart, "personal.DefaultToothChart">();
    const bool keepOriginalScansInCase = MLHelpers::getConfig<bool, "technical.NewCase.keepOriginalScansInCase">();

    std::error_code ec;
    std::filesystem::create_directories( outDir, ec );
    if ( ec )
        return MR::unexpected( fmt::format( "Cannot create output directory: {}", ec.message() ) );

    const std::filesystem::path upperPath = wantUpper ? *upperScan : std::filesystem::path{};
    const std::filesystem::path lowerPath = wantLower ? *lowerScan : std::filesystem::path{};

    const auto& cleanUpSettings = CaseManagement::getInitialScansCleanUpSettingsDefault();
    constexpr Utils::CaseType caseType = Utils::CaseType::Orthodontical;

    auto prepared = CaseManagement::prepareScans(
        caseType, upperPath, lowerPath, cleanUpSettings.applyByDefault, cleanUpSettings, {} );
    if ( !prepared )
        return MR::unexpected( prepared.error() );

    DataModel::CaseMetadata caseMetadata;
    caseMetadata.caseName = caseName;
    caseMetadata.caseType = Utils::CaseType::Orthodontical;
    caseMetadata.doctorFirstName = doctorFirstName;
    caseMetadata.doctorLastName = doctorLastName;
    caseMetadata.patientFirstName = patientFirstName;
    caseMetadata.patientLastName = patientLastName;

    // createCaseFromScans( ..., treatmentRestrictions, stageRestrictions ) - same order as NewCasePlugin.
    if ( !CaseManagement::createCaseFromScans(
             caseName, std::move( caseMetadata ), prepared.value(), std::move( defaultToothChart ),
             keepOriginalScansInCase, treatmentPlanStrategy, std::move( treatmentRestrictionsRes.value() ),
             std::move( stageRestrictionsRes.value() ) ) )
        return MR::unexpected( std::string( "Failed to create case from scans (createCaseFromScans)." ) );

    DataModel::Case::instance().setCaseFolder( std::filesystem::absolute( outDir ) );
    sSetCaseCommentToParentOfCaseFolder();

    const std::filesystem::path savePath = outDir / DataModel::Case::instance().getCaseFileName();
    const auto saved = DataModel::Case::instance().save( savePath, {} );
    if ( !saved )
        return MR::unexpected( saved.error() );

    DataModel::signal()( Event::Type::CaseOpened );
    g_occlusalFacialTeethAlignXf.reset();

    Logs::info( "Saved new case: {}", MR::utf8string( std::filesystem::absolute( savePath ) ) );
    return {};
}

MR::Expected<void> openCaseSync( const std::filesystem::path& casePath )
{
    if ( !std::filesystem::is_regular_file( casePath ) )
        return MR::unexpected( std::string( "Case path is not a file." ) );

    // the console opens a case on its own main thread, with no viewer to hand the attaching over to
    if ( const auto res = CaseManagement::openCaseSync(
             std::filesystem::absolute( casePath ), DataModel::CaseFileType::Default, /*openCaseLocally=*/true,
             Threading::MainThread::inPlace(), /*sendSignal=*/true );
         !res )
        return res;

    g_occlusalFacialTeethAlignXf.reset();
    return {};
}

MR::Expected<void> resetCaseToNewLocalState( const std::filesystem::path& casePath )
{
    if ( auto r = openCaseSync( casePath ); !r )
        return r;

    if ( DataModel::getJawPairCount() < 1 )
        return MR::unexpected( std::string( "Case has no jaw pairs." ) );

    DataModel::switchJawPair( 0 );
    auto& caseInst = DataModel::Case::instance();

    while ( DataModel::getJawPairCount() > 1 )
    {
        const int last = DataModel::getJawPairCount() - 1;
        caseInst.deleteJawPair( last );
    }

    const auto jp = DataModel::getJawPair( 0 );
    if ( !jp )
        return MR::unexpected( std::string( "Missing jaw pair 0." ) );

    caseInst.setMainJawPairUid( jp->getUid() );
    DataModel::switchJawPair( 0 );

    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
        CaseValidation::deleteCrownsAndRelationObjectsForFacialOcclusalSetup( jp, jawType );

    const auto jawTypes = DataModel::getJawTypes( jp );
    if ( jawTypes.empty() )
        return MR::unexpected( std::string( "Reset: jaw pair 0 has no Jaw objects (corrupt or empty case)." ) );

    bool allJawsHaveOriginal = true;
    for ( const auto jawType : jawTypes )
    {
        const auto js = DataModel::getJawScan( jp, jawType );
        const auto orig = DataModel::getOriginalScan( jp, jawType );
        if ( !js || !orig || !orig->meshPtr() )
        {
            allJawsHaveOriginal = false;
            break;
        }
    }

    if ( allJawsHaveOriginal )
    {
        for ( const auto jawType : jawTypes )
        {
            const auto orig = DataModel::getOriginalScan( jp, jawType );
            const auto js = DataModel::getJawScan( jp, jawType );
            if ( !orig || !js )
                continue;
            if ( const MR::Mesh* srcMesh = orig->meshPtr() )
            {
                auto copy = std::make_shared<MR::Mesh>( *srcMesh );
                copy->pack();
                js->setMesh( std::move( copy ) );
            }
            // the jaw scan is the loaded mesh again, so nothing is baked: the alignment below adds its xf anew
            orig->resetXf();
        }
        jp->clearGlobalFacialOcclusalAxes();
        setupOcclusalFacial();
    }
    else
    {
        Logs::warn(
            "Console -reset: not every jaw has OriginalScan (see technical.NewCase.keepOriginalScansInCase); "
            "global axes / meshes are left as after OcclusalFacialSetup-style cleanup (no full raw-scan re-align)." );
    }

    jp->setIPR( {} );
    jp->clearVirtualBite();
    jp->setPathToCBCTData( {} );
    jp->setCBCTDataNameOnServer( {} );
#ifndef VIEWER_ONLY
    jp->setSkull( nullptr );
#endif
    jp->setParentJawPairUid( {} );
    jp->setRevisionName( DataModel::getRevisionNamePrefix() + "1" );
    jp->setRevisionStatus( DataModel::RevisionStatus::None );
    jp->setRevisionCanBeUnlocked( true );
    jp->lockRevision( false );

    return saveOpenedCaseLocally();
}

void setupOcclusalFacial()
{
    if ( !DataModel::isCaseOpened() )
        return;

    // Same as OcclusalFacialSetupPlugin::apply_: `transformJawPairToDefaultFacialOcclusalAxis` -> config globals.
    // Headless premise on initial world axes: occlusal = +Y, facial = +Z (orthogonal).
    constexpr MR::Vector3f kCenter{ 0.f, 0.f, 0.f };
    const MR::Vector3f facialAxis = MR::Vector3f::plusZ();
    const MR::Vector3f occlusalAxis = MR::Vector3f::plusY();

    g_occlusalFacialTeethAlignXf.reset();
    const auto activeJawPair = DataModel::getActiveJawPair();

    for ( int i = 0; i < DataModel::getJawPairCount(); ++i )
    {
        const auto& jawPair = DataModel::getJawPair( i );
        if ( !jawPair )
            continue;
        if ( jawPair->getGlobalFacialDirection() && jawPair->getGlobalOcclusalDirection() )
            continue;

        const auto appliedXf =
            DataModel::transformJawPairToDefaultFacialOcclusalAxis( jawPair, facialAxis, occlusalAxis, kCenter );
        if ( !appliedXf )
        {
            Logs::error( "default occlusal/facial is not applied to jaw pair {}: {}", i, appliedXf.error() );
            continue;
        }
        if ( jawPair == activeJawPair )
            g_occlusalFacialTeethAlignXf = *appliedXf;
        Logs::info(
            "default occlusal/facial (as OcclusalFacialSetup apply): initial facial=+Z, occlusal=+Y, center=0, jaw pair {}.",
            i );
    }
}

MR::Expected<void> addGingivaScans(
    const std::optional<std::filesystem::path>& pathToUpperGingiva,
    const std::optional<std::filesystem::path>& pathToLowerGingiva )
{
    const bool wantUpper = pathToUpperGingiva && !pathToUpperGingiva->empty();
    const bool wantLower = pathToLowerGingiva && !pathToLowerGingiva->empty();
    if ( !wantUpper && !wantLower )
        return {};

    if ( !DataModel::isCaseOpened() )
        return MR::unexpected( std::string( "No case is open." ) );

    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return MR::unexpected( std::string( "No active jaw pair." ) );

    auto tryOne = [&]( JawType jawType, const std::optional<std::filesystem::path>& path ) -> MR::Expected<void>
    {
        if ( !path || path->empty() )
            return {};
        if ( !std::filesystem::is_regular_file( *path ) )
            return MR::unexpected( fmt::format( "Gingiva mesh not found: {}", MR::utf8string( *path ) ) );
        if ( DataModel::getGingivaScan( jawPair, jawType ) )
        {
            Logs::info( "Skip {} gingiva: GingivaScan already in case.", toString( jawType ) );
            return {};
        }
        if ( !DataModel::getJaw( jawPair, jawType ) )
            return MR::unexpected( fmt::format( "No {} jaw in case; cannot attach gingiva.", toString( jawType ) ) );

        auto meshOpt = MR::MeshLoad::fromAnySupportedFormat( *path, {} );
        if ( !meshOpt.has_value() )
            return MR::unexpected( fmt::format( "Failed to load gingiva mesh: {}", MR::utf8string( *path ) ) );
        meshOpt->pack();

        if ( !DataModel::addGingivaScan( jawPair, jawType, DataModel::makeGingivaScan( std::move( *meshOpt ) ) ) )
            return MR::unexpected( fmt::format( "Failed to add {} GingivaScan.", toString( jawType ) ) );

        Logs::info(
            "Added {} gingiva from {}", toString( jawType ), MR::utf8string( std::filesystem::absolute( *path ) ) );
        return {};
    };

    if ( auto r = tryOne( JawType::Upper, pathToUpperGingiva ); !r )
        return r;
    return tryOne( JawType::Lower, pathToLowerGingiva );
}

MR::Expected<void> saveOpenedCaseLocally()
{
    if ( !DataModel::isCaseOpened() )
        return MR::unexpected( std::string( "No case is open." ) );

    sSetCaseCommentToParentOfCaseFolder();

    auto path = DataModel::Case::instance().getCasePath() / DataModel::Case::instance().getCaseFileName();
    const auto saved = DataModel::Case::instance().save( path, {} );
    if ( !saved )
        return MR::unexpected( saved.error() );

    Logs::info( "Saved case: {}", MR::utf8string( std::filesystem::absolute( path ) ) );
    return {};
}

void activateMainJawPairForConsoleOpen()
{
    if ( !DataModel::isCaseOpened() || DataModel::getJawPairCount() < 1 )
        return;
    const int mainIdx = DataModel::Case::instance().getMainJawPairIndex();
    if ( mainIdx >= 0 && mainIdx < DataModel::getJawPairCount() )
    {
        DataModel::switchJawPair( mainIdx );
        Logs::info( "active jaw pair set to main setup (index {}).", mainIdx );
    }
}

// Call exactly once per open-case: a second call would see teeth already marked Extracted filtered out by
// `getTeethPresented`, shifting the non-identity-final-XF count and possibly picking a different main setup.
MR::Expected<void> updateMainRevision()
{
    auto calc = sCalculateMainRevision();
    if ( !calc )
        return MR::unexpected( calc.error() );
    const int bestMainIdx = calc->mainIdx;

    const std::shared_ptr<DataModel::JawPair>& mainJp = DataModel::getJawPair( bestMainIdx );
    if ( !mainJp )
        return MR::unexpected( fmt::format( "Cannot set main setup: jaw pair index {} is invalid.", bestMainIdx ) );

    const int mainRevNum = bestMainIdx + 1;
    DataModel::Case::instance().setMainJawPairUid( mainJp->getUid() );
    DataModel::switchJawPair( bestMainIdx );
    Logs::info( "main setup is revision {} (jaw pair index {}, UID {}).", mainRevNum, bestMainIdx, mainJp->getUid() );
    sDetectAndMarkExtractedTeethOnMainRevision( mainJp, mainRevNum );
    return {};
}

MR::Expected<void> addRevision()
{
    if ( !DataModel::isCaseOpened() )
        return MR::unexpected( std::string( "No case is open." ) );

    const int n = DataModel::getJawPairCount();
    if ( n < 1 )
        return MR::unexpected( std::string( "No jaw pairs in case." ) );

    // Always clone jaw pair 0 (default / main in typical cases).
    const auto& sourceJp = DataModel::getJawPair( 0 );
    if ( !sourceJp )
        return MR::unexpected( std::string( "Invalid jaw pair at index 0." ) );

    const auto cloned = DataModel::cloneRevisionByParentUid( sourceJp->getUid(), {}, true );
    if ( !cloned )
        return MR::unexpected( cloned.error() );

    ( *cloned )->setVisible( true );

    const int idx = DataModel::getJawPairIndex( *cloned );
    if ( idx < 0 )
        return MR::unexpected( std::string( "Cloned jaw pair not found after insert." ) );

    DataModel::switchJawPair( idx );
    return {};
}

MR::Expected<void> addStagingFromRevisionsBundle( const std::filesystem::path& revisionsJsonPath )
{
    if ( revisionsJsonPath.empty() )
        return MR::unexpected( std::string( "Revisions JSON path is empty." ) );

    if ( !std::filesystem::is_regular_file( revisionsJsonPath ) )
        return MR::unexpected( fmt::format( "Revisions JSON not found: {}", MR::utf8string( revisionsJsonPath ) ) );

    if ( !DataModel::isCaseOpened() )
        return MR::unexpected( std::string( "No case is open." ) );

    const auto jsonRes = MR::deserializeJsonValue( revisionsJsonPath );
    if ( !jsonRes )
        return MR::unexpected( fmt::format( "Failed to parse revisions JSON: {}", jsonRes.error() ) );

    const Json::Value& bundle = jsonRes.value();
    const std::string revisionsJsonAbsPath = MR::utf8string( std::filesystem::absolute( revisionsJsonPath ) );
    auto entriesExp = sSortedRevisionEntries( bundle );
    if ( !entriesExp )
        return MR::unexpected( entriesExp.error() );

    const int maxRev = entriesExp->back().first;

    // `entriesExp` is sorted with no duplicates, so a linear walk in lockstep with the `revNum` loop replaces a map
    // lookup.
    auto entryIt = entriesExp->begin();

    const int jawPairsBefore = DataModel::getJawPairCount();
    if ( jawPairsBefore != 1 )
    {
        return MR::unexpected(
            fmt::format(
                "revisions JSON: case must have exactly one jaw pair (default setup) before --revisions; have {}.",
                jawPairsBefore ) );
    }

    while ( DataModel::getJawPairCount() < maxRev )
    {
        if ( auto r = addRevision(); !r )
            return r;
    }

    const int clonesAdded = DataModel::getJawPairCount() - jawPairsBefore;
    if ( clonesAdded > 0 )
    {
        Logs::info(
            "revisions JSON - {} extra setup(s) cloned from jaw pair 0 ({} total).", clonesAdded,
            DataModel::getJawPairCount() );
    }

    int mainIdx = DataModel::Case::instance().getMainJawPairIndex();
    if ( mainIdx < 0 || mainIdx >= DataModel::getJawPairCount() )
    {
        Logs::warn(
            "case main setup index {} is out of range [0, {}); fallback to setup 1 (index 0) before applying "
            "revisions JSON.",
            mainIdx, DataModel::getJawPairCount() );
        mainIdx = 0;
    }
    DataModel::switchJawPair( mainIdx );

    for ( int revNum = 1; revNum <= maxRev; ++revNum )
    {
        DataModel::switchJawPair( revNum - 1 );
        const auto& jawPair = DataModel::getActiveJawPair();
        if ( !jawPair )
            return MR::unexpected( fmt::format( "No jaw pair at index {} (setup {}).", revNum - 1, revNum ) );

        while ( entryIt != entriesExp->end() && entryIt->first < revNum )
            ++entryIt;

        Json::Value stagingRoot;
        if ( entryIt != entriesExp->end() && entryIt->first == revNum )
        {
            const std::string& revKey = entryIt->second;
            const Json::Value& revisionNode = bundle[revKey];
            if ( !revisionNode.isObject() )
                return MR::unexpected( fmt::format( "revisions JSON: {} is not an object.", revKey ) );
            stagingRoot = sMeshLibStagingRootFromRevisionTeeth( revisionNode );
            if ( stagingRoot.getMemberNames().empty() )
            {
                // All-empty `staging` (e.g. initial Revision_01) is a legitimate no-movement setup -> identity; only
                // fail if some tooth has NON-empty staging we could not parse (else we'd drop real movement).
                if ( sRevisionHasUnparseableNonEmptyStaging( revisionNode ) )
                    return MR::unexpected(
                        fmt::format(
                            "revisions JSON: {} has non-empty per-tooth staging that could not be parsed (malformed block).",
                            revKey ) );
                stagingRoot = sIdentityStagingRootForJawPair( jawPair );
            }
        }
        else
            stagingRoot = sIdentityStagingRootForJawPair( jawPair );

        if ( auto r = DataModel::applyStagingFromJson(
                 jawPair, stagingRoot, JawType::Unknown, DataModel::ToothStages::NO_STAGING_NAME );
             !r )
        {
            return MR::unexpected(
                fmt::format(
                    "Failed to apply staging for setup {} (jaw pair index {}): {}", revNum, revNum - 1, r.error() ) );
        }

        Logs::info(
            "applied staging for setup {} ({}) from {}", revNum, jawPair->getRevisionName(), revisionsJsonAbsPath );
    }

    const int jpCount = DataModel::getJawPairCount();
    auto calc = sCalculateMainRevision();
    if ( !calc )
        return MR::unexpected( std::string( "revisions JSON: " ) + calc.error() );
    const int bestMainIdx = calc->mainIdx;

    const int mainRevNum = bestMainIdx + 1;
    if ( auto fromStatus = sMainRevisionNumFromStatusBlock( bundle ) )
    {
        if ( *fromStatus >= 1 && *fromStatus <= jpCount )
        {
            if ( *fromStatus == mainRevNum )
            {
                Logs::info( "status_block suggested setup {} and it matches FinalPos-based main setup.", *fromStatus );
            }
            else
            {
                Logs::info(
                    "status_block suggested setup {}, but FinalPos-based main setup is {}.", *fromStatus,
                    bestMainIdx + 1 );
            }
        }
        else
        {
            Logs::warn(
                "status_block suggested setup {} is out of range (have {} setups); ignored for main setup pick.",
                *fromStatus, jpCount );
        }
    }
    else
    {
        Logs::info( "status_block has no main setup marker; using FinalPos-based main setup {}.", mainRevNum );
    }

    const int newMainIdx = bestMainIdx;
    const std::shared_ptr<DataModel::JawPair>& mainJp = DataModel::getJawPair( newMainIdx );
    if ( !mainJp )
        return MR::unexpected(
            fmt::format( "revisions JSON: cannot set main setup: jaw pair index {} is invalid.", newMainIdx ) );

    DataModel::Case::instance().setMainJawPairUid( mainJp->getUid() );
    DataModel::switchJawPair( newMainIdx );
    Logs::info( "main setup is revision {} (jaw pair index {}, UID {}).", mainRevNum, newMainIdx, mainJp->getUid() );
    sDetectAndMarkExtractedTeethOnMainRevision( mainJp, mainRevNum );
    return {};
}

MR::Expected<void> writeStagingCollisionReport(
    const std::filesystem::path& casePath, const std::filesystem::path& outputFolder, StagingForCollisionReport staging,
    const std::optional<CollisionResolveOptions>& resolve )
{
    const auto& activeJawPair = DataModel::getActiveJawPair();
    if ( !activeJawPair )
        return MR::unexpected( std::string( "collision report: no active jaw pair in the opened case." ) );

    sApplyStagingToBothJaws( staging );

    Json::Value root( Json::objectValue );
    root["Case"] = casePath.stem().string();
    root["Staging"] = sStagingName( staging );
    root["Threshold"] = StagingCollisions::collisionThreshold();
    // measured before the search, since a search that adds stages would otherwise be judged against its own result
    root["FinalPosition"] = sFinalPositionJson( activeJawPair );

    root["Resolved"] = resolve.has_value();
    root["KeyPointsBefore"] = sKeyPointsOfEveryTooth( activeJawPair );
    if ( resolve )
    {
        root["Resolve"] = sRunResolveAndReport( activeJawPair, staging, *resolve );
        if ( resolve->again )
        {
            // the plan the first run left is kept as it is, which is what a second press starts from
            CollisionResolveOptions secondPress = *resolve;
            secondPress.again = false;
            secondPress.iprRelief = false;
            root["ResolveAgain"] = sRunResolveAndReport( activeJawPair, staging, secondPress );
        }
    }

    Json::Value jaws( Json::arrayValue );
    int totalCollisionCount = 0;
    float totalMaxDepth = 0.f;
    std::set<DataModel::ToothPairId> collidingPairs;
    std::set<std::pair<JawType, int>> stagesWithCollisions;

    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        StagingCollisions::DetectParams detectParams;
        detectParams.jawType = jawType;
        const auto collisions = StagingCollisions::detectStageCollisions( activeJawPair, detectParams );

        float maxDepth = 0.f;
        for ( const auto& collision : collisions )
        {
            maxDepth = std::max( maxDepth, collision.depth );
            collidingPairs.insert( collision.toothPair );
            stagesWithCollisions.insert( { jawType, collision.stage } );
        }
        totalCollisionCount += static_cast<int>( collisions.size() );
        totalMaxDepth = std::max( totalMaxDepth, maxDepth );

        Json::Value jaw( Json::objectValue );
        jaw["Jaw"] = toString( jawType );
        jaw["StageCount"] = DataModel::StageController::instance().count( jawType );
        jaw["CollisionCount"] = static_cast<int>( collisions.size() );
        jaw["MaxDepth"] = maxDepth;
        jaw["Collisions"] = sCollisionsJson( collisions );
        jaws.append( jaw );
    }
    root["Jaws"] = jaws;

    Json::Value summary( Json::objectValue );
    summary["CollisionCount"] = totalCollisionCount;
    summary["MaxDepth"] = totalMaxDepth;
    summary["CollidingPairCount"] = static_cast<int>( collidingPairs.size() );
    summary["StagesWithCollisionCount"] = static_cast<int>( stagesWithCollisions.size() );
    root["Summary"] = summary;

    std::error_code ec;
    std::filesystem::create_directories( outputFolder, ec );
    const std::filesystem::path reportPath = outputFolder / ( casePath.stem().string() + "-collisions.json" );
    if ( !Utils::FileIO::saveUTF8JsonToFile( root, reportPath ) )
        return MR::unexpected( fmt::format( "collision report: failed to write {}.", MR::utf8string( reportPath ) ) );

    Logs::info(
        "collision report: {} collisions (max depth {:.3f} mm) over {} colliding pairs, wrote {}", totalCollisionCount,
        totalMaxDepth, collidingPairs.size(), MR::utf8string( reportPath ) );
    return {};
}

MR::Expected<std::vector<std::filesystem::path>> zipCases( const std::filesystem::path& root )
{
    std::vector<std::filesystem::path> cases;
    std::error_code ec;
    for ( std::filesystem::directory_iterator it( root, ec ); !ec && it != std::filesystem::directory_iterator();
          it.increment( ec ) )
    {
        auto ext = PathUtils::pathToString( it->path().extension() );
        std::transform(
            ext.begin(), ext.end(), ext.begin(), []( unsigned char c ) { return char( std::tolower( c ) ); } );
        // entry whose state cannot be read is no case
        std::error_code entryEc;
        const auto name = PathUtils::pathToString( it->path().filename() );
        if ( ext == ".zip" && !name.starts_with( '.' ) && it->is_regular_file( entryEc ) )
            cases.push_back( it->path() );
    }
    if ( ec )
        return MR::unexpected( "cannot read --cases-root " + PathUtils::pathToString( root ) + ": " + ec.message() );
    if ( cases.empty() )
        Logs::warn( "No .zip case files in {}", PathUtils::pathToString( root ) );
    std::sort( cases.begin(), cases.end() );
    return cases;
}

} // namespace SmileInspectorConsole
