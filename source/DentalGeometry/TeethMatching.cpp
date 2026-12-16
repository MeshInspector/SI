#include "TeethMatching.h"

#include "CreateArch.h"
#include "ToothBasisTransformation.h"

#include "DataModel/Arch.h"
#include "DataModel/CaseObjects.h"
#include "DataModel/Library.h"
#include "DataModel/TeethTransforms.h"

#include "Geometry/FixSelfIntersections.h"
#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/ObjectsNonSolidTransformation.h"

#include "Utils/FatalErrors.h"
#include "Utils/JsonReflections.h"

#include "MRMesh/MRDirMax.h"
#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRFillHoleNicely.h"
#include "MRMesh/MRLaplacian.h"
#include "MRMesh/MRMatrix3Decompose.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshIntersect.h"
#include "MRMesh/MRMeshRelax.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRingIterator.h"

#include <tbb/parallel_for.h>
#include <tbb/parallel_for_each.h>

#include <atomic>
#include <mutex>

namespace
{

constexpr float cMinimalDistanceForForceCorrection = -0.005f; // a distance less than detection limit.

struct BoundingBoxFace
{
    MR::Vector3f faceCenter, faceDiagonal;
};

BoundingBoxFace sGetMostAlignedFace( MR::Box3f box, MR::Vector3f direction )
{
    BoundingBoxFace res;
    // Calculate the dot product of the direction with each face normal
    float dotProducts[6];
    dotProducts[0] = MR::dot( direction, MR::Vector3f( 1, 0, 0 ) ); // +X face
    dotProducts[1] = MR::dot( direction, MR::Vector3f( -1, 0, 0 ) ); // -X face
    dotProducts[2] = MR::dot( direction, MR::Vector3f( 0, 1, 0 ) ); // +Y face
    dotProducts[3] = MR::dot( direction, MR::Vector3f( 0, -1, 0 ) ); // -Y face
    dotProducts[4] = MR::dot( direction, MR::Vector3f( 0, 0, 1 ) ); // +Z face
    dotProducts[5] = MR::dot( direction, MR::Vector3f( 0, 0, -1 ) ); // -Z face

    // Find the face with the maximum dot product
    int maxIndex = 0;
    float maxDotProduct = dotProducts[0];
    for ( int i = 1; i < 6; i++ )
    {
        if ( dotProducts[i] > maxDotProduct )
        {
            maxIndex = i;
            maxDotProduct = dotProducts[i];
        }
    }

    // Calculate the face center and diagonal
    switch ( maxIndex )
    {
    case 0: // +X face
        res.faceCenter = MR::Vector3f( box.max.x, ( box.min.y + box.max.y ) / 2, ( box.min.z + box.max.z ) / 2 );
        res.faceDiagonal = MR::Vector3f( 0, box.max.y - box.min.y, box.max.z - box.min.z );
        break;
    case 1: // -X face
        res.faceCenter = MR::Vector3f( box.min.x, ( box.min.y + box.max.y ) / 2, ( box.min.z + box.max.z ) / 2 );
        res.faceDiagonal = MR::Vector3f( 0, box.max.y - box.min.y, box.max.z - box.min.z );
        break;
    case 2: // +Y face
        res.faceCenter = MR::Vector3f( ( box.min.x + box.max.x ) / 2, box.max.y, ( box.min.z + box.max.z ) / 2 );
        res.faceDiagonal = MR::Vector3f( box.max.x - box.min.x, 0, box.max.z - box.min.z );
        break;
    case 3: // -Y face
        res.faceCenter = MR::Vector3f( ( box.min.x + box.max.x ) / 2, box.min.y, ( box.min.z + box.max.z ) / 2 );
        res.faceDiagonal = MR::Vector3f( box.max.x - box.min.x, 0, box.max.z - box.min.z );
        break;
    case 4: // +Z face
        res.faceCenter = MR::Vector3f( ( box.min.x + box.max.x ) / 2, ( box.min.y + box.max.y ) / 2, box.max.z );
        res.faceDiagonal = MR::Vector3f( box.max.x - box.min.x, box.max.y - box.min.y, 0 );
        break;
    case 5: // -Z face
        res.faceCenter = MR::Vector3f( ( box.min.x + box.max.x ) / 2, ( box.min.y + box.max.y ) / 2, box.min.z );
        res.faceDiagonal = MR::Vector3f( box.max.x - box.min.x, box.max.y - box.min.y, 0 );
        break;
    }
    return res;
}

BoundingBoxFace sGetMostAlignedFace( MR::ObjectMesh* oMesh, MR::Vector3f localDirection )
{
    const auto& boundingBox = oMesh->getBoundingBox();
    const auto& localBasisMostAlignedFace = sGetMostAlignedFace( boundingBox, localDirection );
    return localBasisMostAlignedFace;
}

MR::VertBitSet sCalculateToothCrownBoundedVerts(
    const std::shared_ptr<DataModel::Crown>& crown, const std::shared_ptr<DataModel::Tooth>& tooth,
    struct CrownDetectionParams& params )
{
    const MR::Mesh& crownMesh = *crown->meshPtr();
    const MR::Mesh& toothMesh = *tooth->meshPtr();

    const MR::VertBitSet vertsByIntersectRay =
        Geometry::getMeshBoundedPointsVertBitSet( crownMesh, toothMesh, params.maxDistanceForIntersectRay, true )
            .boundedVerts;

    const MR::VertBitSet vertsByProjection =
        Geometry::getMeshBoundedPointsVertBitSet( crownMesh, toothMesh, params.maxDistanceForProjectPoint, false )
            .boundedVerts;

    return vertsByIntersectRay | vertsByProjection;
}

// Laplacian unable to work  with full mesh. So for teeth laplacian deformer we need at least one stable point.
MR::VertBitSet sGetValidVertWithoutRootPoint( const DataModel::Tooth* toothLibrary )
{
    // calculates a point for fix
    const auto toothRootPoint = MR::findDirMax( -toothLibrary->getOcclusalDirection(), *toothLibrary->meshPtr() );
    auto affectedVerts = toothLibrary->meshPtr()->topology.getValidVerts();
    affectedVerts.set( toothRootPoint, false );
    return affectedVerts;
}

float sCalculateOneDimensionalRescaleFactor(
    const MR::Mesh& sourceMesh, const MR::Mesh& targetMesh, const MR::Vector3f& axisDir,
    float targetToSourceMultiplier )
{
    const float sourceSize = Geometry::getMeshPartSizeAlongAxis( sourceMesh, axisDir );
    const float targetSize = Geometry::getMeshPartSizeAlongAxis( targetMesh, axisDir );

    if ( sourceSize <= 0.0f || targetSize <= 0.0f )
        return 1.0f;

    return ( targetSize / sourceSize ) * targetToSourceMultiplier;
}

int sGetBasisAxisIndexForGivenDirection( const MR::Vector3f& dir )
{
    constexpr float threshold = 0.98f;
    for ( int i = 0; i < 3; ++i )
    {
        if ( std::abs( dir[i] ) > threshold )
            return i;
    }
    return -1;
}

// ipVerstFreeFromCrownTooth -- This is a region on the tooth located in the inaccessible to the IP scanner area
// between the teeth. Therefore, these vertices are simply taken from the library tooth. But there is no actual data
// on the scan, therefore (formally) they are completely artificial. Therefore, these are the vertices that can be
// moved to regulate the IP contacts.
MR::VertBitSet sPrepareVertBitSetForInterproximalContactFix(
    DataModel::Tooth* tooth, DataModel::Crown* crown, const InterproximalAreaDetectionParams& params, bool force )
{
    MR::VertBitSet ipVerstFreeFromCrownTooth;
    // In force mode we do not protect crown and use full mesh for resolve IP contact.
    if ( force )
    {
        ipVerstFreeFromCrownTooth = tooth->meshPtr()->topology.getValidVerts();
    }
    else
    {
        const MR::Mesh& crownMesh = *crown->meshPtr();
        const MR::Mesh& toothMesh = *tooth->meshPtr();

        const MR::VertBitSet intersectRayRegion =
            Geometry::getMeshBoundedPointsVertBitSet( crownMesh, toothMesh, params.maxDistanceForIntersectRay, true )
                .boundedVerts;
        const MR::VertBitSet projectPointRegion =
            Geometry::getMeshBoundedPointsVertBitSet( crownMesh, toothMesh, params.maxDistanceForProjectPoint, false )
                .boundedVerts;

        ipVerstFreeFromCrownTooth = intersectRayRegion | projectPointRegion;

        MR::shrink( toothMesh.topology, ipVerstFreeFromCrownTooth, params.ipRegionShrinkSize );

        ipVerstFreeFromCrownTooth = ipVerstFreeFromCrownTooth.flip() & toothMesh.topology.getValidVerts();
    }

    // tooth->selectFaces( getIncidentFaces( toothMesh.topology, ipVerstFreeFromCrownTooth ) );
    return ipVerstFreeFromCrownTooth;
}

void sInterproximalIntersectionCorrectionUsingRelax(
    DataModel::Tooth* tooth, int relaxHops, const Geometry::MeshIntersectionResult& intersection,
    const MR::VertBitSet& ipVerstFreeFromCrownTooth )
{
    MR::VertBitSet ipRegionForRelaxObj = intersection.crossingRegion & ipVerstFreeFromCrownTooth;

    relax(
        *tooth->varMesh(),
        MLHELPERS_ADJUST(
                        MR::MeshRelaxParams{}, _.iterations  = relaxHops,
                        _.region = &ipRegionForRelaxObj ) );

    tooth->varMesh()->invalidateCaches();
}

void sPostFixIntersectionIPRegionBoundarySmooth(
    DataModel::Tooth* tooth, const MR::VertBitSet& movedRegion,
    const PostFixIntersectionIPRegionBoundarySmoothParams& params )
{
    if ( !tooth || !params.enabled )
        return;

    if ( movedRegion.none() )
        return;

    auto toothMesh = tooth->varMesh();
    if ( !toothMesh )
        return;

    const auto& topology = toothMesh->topology;

    auto movedRegionInnerRegionFBS = MR::getInnerFaces( topology, movedRegion );
    MR::VertBitSet boundaryRegion = Geometry::getVertexOnBoundary( topology, movedRegionInnerRegionFBS );
    if ( boundaryRegion.none() )
        return;

    MR::VertBitSet smoothRegion = boundaryRegion;

    if ( params.expandHops > 0 )
        MR::expand( topology, smoothRegion, params.expandHops );

    smoothRegion &= topology.getValidVerts();

    if ( smoothRegion.none() )
        return;

    if ( params.keepVolume )
    {
        MR::relaxKeepVolume(
            *toothMesh,
            MLHELPERS_ADJUST(
                MR::MeshRelaxParams{},
                _.iterations = params.relaxIterations,
                _.region = &smoothRegion,
                _.hardSmoothTetrahedrons = params.hardSmoothTetrahedrons ) );
    }
    else
    {
        MR::relax(
            *toothMesh,
            MLHELPERS_ADJUST(
                MR::MeshRelaxParams{},
                _.iterations = params.relaxIterations,
                _.region = &smoothRegion,
                _.hardSmoothTetrahedrons = params.hardSmoothTetrahedrons ) );
    }

    toothMesh->invalidateCaches();
}

void sTwoTeethInterproximalIntersectionCorrectionUsingRelax(
    DataModel::Tooth* tooth1, DataModel::Tooth* tooth2, int maxLoops, int relaxHops,
    const Geometry::MeshIntersectionResult& intersection12, const Geometry::MeshIntersectionResult& intersection21,
    const MR::VertBitSet& ipVerstFreeFromCrownTooth1, const MR::VertBitSet& ipVerstFreeFromCrownTooth2 )
{
    for ( auto i = 0; i < maxLoops; ++i )
    {
        // Possible TODO. Following main login better to check minimal distance less than
        // `cMinimalDistanceForForceCorrection`, but it is not so fast as just check CollidingTriangles
        const auto collision = MR::findCollidingTriangles( *tooth1->meshPtr(), *tooth2->meshPtr() );
        if ( collision.size() > 0 )
        {
            sInterproximalIntersectionCorrectionUsingRelax(
                tooth1, relaxHops, intersection12, ipVerstFreeFromCrownTooth1 );
            sInterproximalIntersectionCorrectionUsingRelax(
                tooth2, relaxHops, intersection21, ipVerstFreeFromCrownTooth2 );
        }
    }
}

void sInterproximalIntersectionCorrectionUsingLaplacian(
    DataModel::Tooth* tooth, MR::VertBitSet ipRegionForLaplacianObj1, const MR::VertBitSet ipVerstFreeFromCrownTooth1,
    const Geometry::MeshIntersectionResult& intersection12, bool bothContactsNonMovable, int stage,
    const MR::Vector3f& middlePoint, const MR::Vector3f& ipDirection,
    const InterproximalIntersectionLaplacianParams& params )
{
    // Then use laplacian to set up two closest point into the same position, the effect must be pretty minimal
    ipRegionForLaplacianObj1.set( intersection12.deepestPoint, true );

    MR::dilateRegion( *tooth->meshPtr(), ipRegionForLaplacianObj1, params.laplacianIPAdjustDilateMM );

    MR::expand( tooth->meshPtr()->topology, ipRegionForLaplacianObj1, params.laplacianIPAdjustExpandHops );

    ipRegionForLaplacianObj1 = ( ipRegionForLaplacianObj1 & ipVerstFreeFromCrownTooth1 );

    if ( bothContactsNonMovable )
    {
        auto obligatoryRegion1 = intersection12.crossingRegion;
        expand( tooth->meshPtr()->topology, obligatoryRegion1, 1 );
        ipRegionForLaplacianObj1 = ( ipRegionForLaplacianObj1 & ipVerstFreeFromCrownTooth1 ) | obligatoryRegion1;
    }

#if 0
    //  TODO Remove debug
    tooth->selectFaces( getIncidentFaces( tooth->meshPtr()->topology, ipRegionForLaplacianObj1 ) );
#endif

    // Preparing and apply laplacian for both objects
    std::unique_ptr<MR::Laplacian> laplacian1;
    laplacian1 = std::make_unique<MR::Laplacian>( *tooth->varMesh() );
    laplacian1->init( ipRegionForLaplacianObj1, MR::EdgeWeights::Unit );

    // In case of positive distance artificially creating an intersection and then fix it again. It turns out
    // much more anatomically.
    if ( ( intersection12.minDist < 0.0f ) || ( stage != 0 ) )
    {
        laplacian1->fixVertex( intersection12.deepestPoint, middlePoint );
    }
    else
    {
        // Create an artificial intersection which will be fix in a next stage
        // For exceed an area of a contact spot.
        // Use it for more less significant IP contact only.
        float artificialIntersectionForPositiveContacts =
            ( intersection12.deepestPoint > params.maxDistanceForUseArtificialIntersection )
            ? params.artificialIntersectionForPositiveContacts
            : 0.0f;

        laplacian1->fixVertex(
            intersection12.deepestPoint, middlePoint - ipDirection * artificialIntersectionForPositiveContacts );
    }
    laplacian1->apply();
}

} // namespace

namespace Matching
{

// the arch of each jaw through its teeth on the initial stage, drawn as the settings say, put into the case
void addTeethArches( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !jawPair )
        return;
    const int initialStage = DataModel::StageController::instance().getInitial().index;
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        const auto arch =
            TeethArch::getArchForm( jawPair, jawType, DataModel::getTeeth( jawPair, jawType ), initialStage );
        if ( !arch )
            continue;
        auto archObj = std::make_shared<DataModel::Arch>();
        archObj->setName( jawType == JawType::Lower ? "Lower arch" : "Upper arch" );
        archObj->setLineWidth( MLHelpers::getConfig<float, "technical.Arch.width">() );
        archObj->setVisualizeProperty( false, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
        archObj->setFrontColor( MR::Color( MLHelpers::getConfig<MR::Color, "technical.Arch.color">() ), false );
        archObj->setArchForm( arch );
        DataModel::addArch( jawPair, archObj, jawType );
    }
}

bool isMatched( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !DataModel::hasTeeth( jawPair ) )
        return false;

    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair ) )
    {
        if ( !tooth->isMatchedToLibraryTooth() )
            return false;
    }
    return true;
}

bool hasArchForEachJaw( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( jawPair )
    {
        for ( const auto jawType : DataModel::getJawTypes( jawPair ) )
        {
            if ( !DataModel::getArch( jawPair, jawType ) )
            {
                return false;
            }
        }
        return true;
    }
    return false;
}

TeethMatcher::TeethMatcher( std::shared_ptr<DataModel::JawPair> jawPair, MatchingToolMethodsParams params )
  : jawPair_( std::move( jawPair ) ), params_( std::move( params ) )
{}

void TeethMatcher::run( const Action action, const ToothID& tid )
{
    switch ( action )
    {
    case Action::resetTooth:
        resetTooth( tid );
        return;
    case Action::occlusalBoundingBoxFaceMatch:
        occlusalBoundingBoxFaceMatch( tid );
        return;
    case Action::registration:
        registration( tid );
        return;
    case Action::rescale:
        rescale( tid );
        return;
    case Action::rescaleBuccalDistal:
        rescaleBuccalDistal( tid );
        return;
    case Action::rescaleBuccalLingual:
        rescaleBuccalLingual( tid );
        return;
    case Action::rescaleMesialDistal:
        rescaleMesialDistal( tid );
        return;
    case Action::laplacianFullCrownDeformation:
        laplacianFullCrownDeformation( tid );
        return;
    case Action::laplacianBoundaryDeformation:
        laplacianBoundaryDeformation( tid );
        return;
    case Action::laplacianTopOcclusalToothPointDeformation:
        laplacianTopocclusalToothPointDeformation( tid );
        return;
    case Action::projectPointTransformation:
        perPointsTransformation( tid, false );
        return;
    case Action::intersectRayTransformation:
        perPointsTransformation( tid, true );
        return;
    case Action::calculateToothCrown:
        calculateAndSetTeethCrowns( tid );
        return;
    case Action::relaxBoundaryRegion:
        relaxTooth( tid, params_.relaxBoundaryRegionParams );
        return;
    case Action::relaxBoundaryRegionRootPart:
        relaxTooth( tid, params_.relaxBoundaryRegionRootPartParams );
        return;
    case Action::relaxToothStrong:
        relaxTooth( tid, params_.relaxStrongParams );
        return;
    case Action::relaxToothSoft:
        relaxTooth( tid, params_.relaxSoftParams );
        return;
    case Action::relaxToothKeepVolumeStrong:
        relaxTooth( tid, params_.relaxKeepVolumeStrongParams );
        return;
    case Action::relaxToothKeepVolumeSoft:
        relaxTooth( tid, params_.relaxKeepVolumeSoftParams );
        return;
    case Action::fixSelfIntersections:
        fixSelfIntersections( tid );
        return;
    case Action::fixSpikes:
        fixSpikes( tid );
        return;
    case Action::fixCreases:
        fixCreases( tid );
        return;
    case Action::fixAllTopologicalProblems:
        fixAllTopologicalProblems( tid );
        return;
    case Action::_count:
        break;
    }
    MLHelpers::fatalError( "Matching: unknown action" );
}

bool TeethMatcher::runOnTeeth(
    const Action action, const JawType jawType, const bool parallel, const std::function<bool()>& keepGoing,
    const std::function<void()>& onToothDone )
{
    std::atomic<bool> skipped = false;
    const auto doTooth = [&]( const ToothID tid )
    {
        if ( keepGoing && !keepGoing() )
        {
            skipped = true;
            Logs::warn(
                "Matching: action {} skipped for tooth {}: stopped", magic_enum::enum_name( action ), tid.fdi() );
            return;
        }
        if ( !tid.isValid() )
            return;
        run( action, tid );
        DataModel::getTooth( jawPair_, tid )->setDirtyFlags( MR::DIRTY_ALL );
        if ( onToothDone )
            onToothDone();
    };
    const auto tids = DataModel::getTeethIds( jawPair_, jawType );
    if ( parallel )
        tbb::parallel_for_each( tids.begin(), tids.end(), doTooth );
    else
        for ( const ToothID tid : tids )
            doTooth( tid );
    return !skipped;
}

bool TeethMatcher::runSteps( const Steps& steps, const MR::ProgressCallback& progress )
{
    const size_t total = steps.size() * DataModel::getTeeth( jawPair_ ).count();
    std::atomic<size_t> done = 0;
    std::atomic<bool> stopped = false;
    std::mutex progressMutex;
    for ( const auto& step : steps )
    {
        if ( stopped )
            return false;
        Logs::info(
            "Matching action : {} -> {}", done.load(),
            MLHelpers::JsonReflection::serializeObject( step.action ).toStyledString() );
        runOnTeeth(
            step.action, JawType::Unknown, true, [&stopped]() { return !stopped; },
            [&]()
            {
                if ( !progress )
                    return;
                std::lock_guard lock( progressMutex );
                if ( !progress( float( ++done ) / float( total ) ) )
                    stopped = true;
            } );
    }
    return !stopped;
}

TeethMatcher::NeighbourFixResult TeethMatcher::fixNeighbourIntersections( const MR::ProgressCallback& progress )
{
    NeighbourFixResult result;
    const auto& teeth = DataModel::getTeethIds( jawPair_ );
    if ( teeth.count() < 2 )
        return result;
    const size_t total = DataModel::getTeeth( jawPair_ ).count() - 1;
    size_t done = 0;
    for ( auto it = std::next( teeth.begin() ); it != teeth.end(); ++it )
    {
        // asked before each pair: a cancel fixes nothing more
        if ( progress && !progress( float( done ) / float( total ) ) )
        {
            result.canceled = true;
            return result;
        }
        const ToothID tid1 = *it, tid2 = *std::prev( it );
        if ( tid1.isUpper() == tid2.isUpper() )
        {
            constexpr bool autoMode = true, forceResolve = false;
            result.fixed = fixIntersections( tid1, tid2, autoMode, forceResolve ) && result.fixed;
        }
        ++done;
    }
    return result;
}

MR::VertBitSet TeethMatcher::getMarginRegionOnToothByToothScan( const ToothID tid, bool onRootPartOnly )
{
    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    const auto& crown = DataModel::getCrown( jawPair_, tid );

    auto& meshFrom = *( crown->meshPtr() );
    auto& meshTo = *( tooth->meshPtr() );

    const auto* concaveParams = params_.marginRegionOnToothByToothScanParams.useBoundaryConcaveFaces
        ? &params_.boundaryConcaveFacesParams
        : nullptr;
    MR::FaceBitSet shrinkedFromBoundaryRegion = GeometryUtils::getMeshBoundaryRegion(
        meshFrom, params_.marginRegionOnToothByToothScanParams.crownBoundarySizeInTriangles, concaveParams );

    const auto& bv = Geometry::getVertexOnBoundary( meshFrom.topology, shrinkedFromBoundaryRegion );
    MR::VertBitSet borderVBS( meshTo.topology.lastValidVert() + 1, false );
    for ( auto v : bv )
    {
        auto vv = Geometry::getBestVertexCorrespondingToPoint( meshTo, meshFrom.points[v] );
        if ( vv )
            borderVBS.set( *vv, true );
    }

    auto borderExpandedWithCrown = borderVBS;
    MR::dilateRegion(
        meshTo, borderExpandedWithCrown,
        params_.marginRegionOnToothByToothScanParams.crownProjectionOnToothDilateDistanceWithCrown );

    auto crownBitSetVBS = sCalculateToothCrownBoundedVerts( crown, tooth, params_.crownDetectionParams );
    MR::shrink( meshTo.topology, crownBitSetVBS );
    borderVBS = borderExpandedWithCrown;
    if ( onRootPartOnly )
    {
        auto borderExpandedWithoutCrown = borderVBS;
        MR::dilateRegion(
            meshTo, borderExpandedWithoutCrown,
            params_.marginRegionOnToothByToothScanParams.crownProjectionOnToothDilateDistanceWithoutCrown );
        borderExpandedWithoutCrown = borderExpandedWithoutCrown - crownBitSetVBS;

        borderVBS = borderExpandedWithoutCrown | borderExpandedWithCrown;

        borderVBS = borderVBS - crownBitSetVBS;
    }

    return borderVBS;
}

bool TeethMatcher::rescaleOneAxis(
    const ToothID& tid, const MR::Vector3f axisDir, const OneDimensionalRescaleParams& params )
{
    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    const auto& crown = DataModel::getCrown( jawPair_, tid );
    if ( !tooth || !crown )
        return false;

    if ( params.transform )
        getParentBasisMeshTransform( tooth.get() );

    const float scaleFactor = sCalculateOneDimensionalRescaleFactor(
        *tooth->meshPtr(), *crown->meshPtr(), axisDir, params.targetToSourceMultiplier );

    const MR::Vector3f center = tooth->getOrigin();
    const MR::AffineXf3f scaleXf = Geometry::rescaleMeshOneDimension( *tooth->meshPtr(), center, axisDir, scaleFactor );

    tooth->setXf( scaleXf * tooth->xf() );

    if ( params.transform )
        getParentBasisMeshTransform( tooth.get() );

    return true;
};

bool TeethMatcher::rescaleBuccalLingual( const ToothID& tid )
{
    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    if ( !tooth )
        return false;
    return rescaleOneAxis( tid, tooth->getBuccalDirection(), params_.rescaleBuccalLingualParams );
}

bool TeethMatcher::rescaleMesialDistal( const ToothID& tid )
{
    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    if ( !tooth )
        return false;
    return rescaleOneAxis( tid, tooth->getMesialDirection(), params_.rescaleMesialDistalParams );
}

bool TeethMatcher::rescale( const ToothID& tid )
{
    constexpr bool needRescale = true;
    return registration( tid, needRescale, params_.rescale );
}

bool TeethMatcher::rescaleBuccalDistal( const ToothID& tid )
{
    constexpr bool needRescale = true;
    const auto& params = params_.rescaleBucalDistal;

    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    if ( !tooth )
        return false;
    else if ( params.transform )
        getParentBasisMeshTransform( tooth.get() );

    MR::AffineXf3f registrationXf = getRegistrationXfBuccalDistalScalingOnly( tid, needRescale, params );

    if ( registrationXf == MR::AffineXf3f() )
        return false;

    tooth->setXf( registrationXf );

    if ( params.transform )
        getParentBasisMeshTransform( tooth.get() );

    return true;
}

bool TeethMatcher::occlusalBoundingBoxFaceMatch( const ToothID& tid )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: Tooth id invalid in occlusalBoundingBoxFaceMatch" );
        assert( false );
        return false;
    }

    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    const auto& crown = DataModel::getCrown( jawPair_, tid );

    if ( !tooth || !crown )
    {
        Logs::error( "Matching :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    const auto& jawOcclDir = DataModel::getJawOcclusalDirectionLocal( jawPair_, tid.jawType() );

    getParentBasisMeshTransform( tooth.get() ); // transform tooth mesh.
    auto toothBBOcclFace = sGetMostAlignedFace( tooth.get(), jawOcclDir );
    const auto& crownBBOcclFace = sGetMostAlignedFace( crown.get(), jawOcclDir );

    float scaleFactor = 1.0f;
    MR::AffineXf3f scaleXf;
    if ( params_.occlusalBoundingBoxFaceMatch.rescale && false )
    {
        scaleFactor = crownBBOcclFace.faceDiagonal.length() / toothBBOcclFace.faceDiagonal.length();
        scaleXf = MR::AffineXf3f::linear( MR::Matrix3f::scale( scaleFactor ) );
        tooth->setXf( scaleXf * tooth->xf() );
        getParentBasisMeshTransform( tooth.get() ); // transform tooth mesh.
        toothBBOcclFace = sGetMostAlignedFace( tooth.get(), jawOcclDir ); // update occlusal face after transformation
        Logs::info(
            "Matching :: occlusalBoundingBoxFaceMatch :: rescale tooth tid:{} scaleFactor:{}", tid.fdi(), scaleFactor );
    }

    MR::AffineXf3f translationXf =
        MR::AffineXf3f::translation( crownBBOcclFace.faceCenter - toothBBOcclFace.faceCenter );
    tooth->setXf( translationXf * tooth->xf() );
    getParentBasisMeshTransform( tooth.get() ); // transform tooth mesh.
    Logs::info(
        "Matching :: occlusalBoundingBoxFaceMatch :: translate tooth tid:{} distance:{}", tid.fdi(),
        translationXf.b.length() );

    return true;
}

bool TeethMatcher::registration( const ToothID& tid )
{
    constexpr bool needRescale = false;
    return registration( tid, needRescale, params_.registration );
}

MR::AffineXf3f TeethMatcher::getRegistrationXf( const ToothID& tid, bool needRescale, const RegistrationParams& params )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: getRegistrationXf :: Tooth id invalid tid: {}", tid.fdi() );
        assert( false );
        return MR::AffineXf3f();
    }

    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    const auto& crown = DataModel::getCrown( jawPair_, tid );

    if ( !tooth || !crown )
    {
        Logs::error( "Matching :: getRegistrationXf :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return MR::AffineXf3f();
    }

    MR::ICPProperties icpProp;
    icpProp.iterLimit = params.maxIteration;
    icpProp.cosThreshold = params.cosThreshold;
    icpProp.distThresholdSq = params.ICP_matchTwoObjectsMaxDistance * params.ICP_matchTwoObjectsMaxDistance;
    icpProp.method = params.method;
    icpProp.icpMode = params.enableRotationInFit ? MR::ICPMode::AnyRigidXf : MR::ICPMode::TranslationOnly;
    icpProp.farDistFactor = params.farDistFactor;
    icpProp.exitVal = params.exitVal;
    icpProp.mutualClosest = params.mutualPoints;

    const MR::Mesh& toothMesh = *tooth->meshPtr();
    const MR::Mesh& crownMesh = *crown->meshPtr();

    if ( needRescale )
        icpProp.icpMode = MR::ICPMode::RigidScale;

    const MR::FaceBitSet& crownBitSet =
        tooth->getCrownFaces() ? *tooth->getCrownFaces() : toothMesh.topology.getValidFaces();
    const MR::MeshPart toothCrownPart( toothMesh, &crownBitSet );

    auto icp = std::make_unique<MR::ICP>(
        crownMesh, toothCrownPart, crown->xf(), tooth->xf(), crownMesh.topology.getValidVerts(),
        toothMesh.topology.getValidVerts() );

    icp->setParams( icpProp );

    return icp->calculateTransformation().inverse();
}

MR::AffineXf3f TeethMatcher::getRegistrationXfBuccalDistalScalingOnly(
    const ToothID& tid, bool needRescale, const RegistrationParams& params )
{
    MR::AffineXf3f xf = getRegistrationXf( tid, needRescale, params );

    if ( xf == MR::AffineXf3f() )
        return xf;

    // Get the occlusion direction
    MR::Vector3f occlusalDirection = *jawPair_->getGlobalOcclusalDirection();

    // Rotation and scaling decomposition
    MR::Matrix3f rotation, scaling;
    MR::decomposeMatrix3( xf.A, rotation, scaling );

    // Remove scaling in occlusion direction
    int occlusalAxisIndex = sGetBasisAxisIndexForGivenDirection( occlusalDirection );
    if ( occlusalAxisIndex >= 0 && occlusalAxisIndex < 3 )
        scaling[occlusalAxisIndex][occlusalAxisIndex] = 1.0f;

    // Form a new transformation without scaling along the occlusion axis
    return MR::AffineXf3f( rotation * scaling, xf.b );
}

bool TeethMatcher::registration( const ToothID& tid, bool needRescale, const RegistrationParams& params )
{
    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    if ( !tooth )
        return false;
    else if ( params.transform )
        getParentBasisMeshTransform( tooth.get() );

    MR::AffineXf3f registrationXf = getRegistrationXf( tid, needRescale, params );

    if ( registrationXf == MR::AffineXf3f() )
        return false;

    tooth->setXf( registrationXf );

    if ( params.transform )
        getParentBasisMeshTransform( tooth.get() );

    return true;
}

bool TeethMatcher::laplacianTopocclusalToothPointDeformation( const ToothID& tid )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: laplacianTopocclusalToothPointDeformation :: Tooth id invalid tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    auto tooth = DataModel::getTooth( jawPair_, tid ).get();
    const auto crown = DataModel::getCrown( jawPair_, tid ).get();

    if ( !tooth || !crown )
    {
        Logs::error(
            "Matching :: laplacianTopocclusalToothPointDeformation :: Unable to get tooth or crown tid: {}",
            tid.fdi() );
        assert( false );
        return false;
    }

    const auto& upDirection = tooth->getOcclusalDirection();
    Geometry::laplacianAttractionTopPoint( crown, tooth, upDirection, Geometry::BasisType::Parent );

    tooth->setDirtyFlags( MR::DIRTY_ALL );

    return true;
}

bool TeethMatcher::laplacianFullCrownDeformation( const ToothID& tid )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: laplacianFullCrownDeformation :: Tooth id invalid tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    auto tooth = DataModel::getTooth( jawPair_, tid ).get();
    const auto crown = DataModel::getCrown( jawPair_, tid ).get();

    if ( !tooth || !crown )
    {
        Logs::error( "Matching :: laplacianFullCrownDeformation :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    const auto* concaveParams =
        params_.laplacianFullCrownParams.useBoundaryConcaveFaces ? &params_.boundaryConcaveFacesParams : nullptr;
    const auto crownBoundary = GeometryUtils::getMeshBoundaryRegion(
        *crown->meshPtr(), params_.laplacianFullCrownParams.shrinkFromBoundary, concaveParams );

    Geometry::laplacianAttractionFullMesh(
        crown, tooth, sGetValidVertWithoutRootPoint( tooth ), crownBoundary, params_.laplacianFullCrownParams.sampling,
        Geometry::BasisType::Parent );

    tooth->setDirtyFlags( MR::DIRTY_ALL );

    return true;
}

bool TeethMatcher::laplacianBoundaryDeformation( const ToothID tid )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: laplacianFullCrownDeformation :: Tooth id invalid tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    auto tooth = DataModel::getTooth( jawPair_, tid ).get();
    const auto crown = DataModel::getCrown( jawPair_, tid ).get();

    if ( !tooth || !crown )
    {
        Logs::error( "Matching :: laplacianFullCrownDeformation :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    const auto* concaveParams =
        params_.laplacianBoundaryParams.useBoundaryConcaveFaces ? &params_.boundaryConcaveFacesParams : nullptr;
    const auto crownBoundary = GeometryUtils::getMeshBoundaryRegion(
        *crown->meshPtr(), params_.laplacianBoundaryParams.shrinkFromBoundary, concaveParams );

    Geometry::laplacianAttractionBoundary(
        crown, tooth, sGetValidVertWithoutRootPoint( tooth ), crownBoundary, params_.laplacianBoundaryParams.sampling,
        Geometry::BasisType::Parent );

    tooth->setDirtyFlags( MR::DIRTY_ALL );

    return true;
}

bool TeethMatcher::removeToothFromCase( const ToothID& tid )
{
    Logs::debug( "Remove from tooth from case. fdi:{}", tid.fdi() );
    DataModel::removeTooth( jawPair_, tid );
    return true;
}

std::vector<ToothID> TeethMatcher::crownsWithoutLibraryTooth(
    const JawType jawType, const std::shared_ptr<DataModel::Library>& library ) const
{
    std::vector<ToothID> missing;
    for ( const std::shared_ptr<DataModel::Crown>& crown : DataModel::getCrowns( jawPair_, jawType ) )
        if ( !DataModel::getTooth( library, crown->getToothID() ) )
            missing.push_back( crown->getToothID() );
    return missing;
}

MR::Expected<void> TeethMatcher::loadTeethFromLibrary(
    const JawType jawType, const std::shared_ptr<DataModel::Library>& library )
{
    if ( !library )
        return MR::unexpected( std::string( "Matching: no teeth library" ) );
    // checked before any is copied: a jaw is not left with part of its teeth
    if ( const auto missing = crownsWithoutLibraryTooth( jawType, library ); !missing.empty() )
        return MR::unexpected(
            fmt::format( "Matching: the teeth library has no tooth {}", toString( missing.front() ) ) );

    for ( const std::shared_ptr<DataModel::Crown>& crown : DataModel::getCrowns( jawPair_, jawType ) )
    {
        const auto tid = crown->getToothID();
        const auto& libTooth = DataModel::getTooth( library, tid );
        libTooth->setAncillary( false );

        Logs::info( "Copy library tooth to case. fdi:{}", tid.fdi() );
        DataModel::addTooth( jawPair_, std::dynamic_pointer_cast<DataModel::Tooth>( libTooth->clone() ) );
        alignJawPair( tid, libTooth );
    }
    return {};
}

MR::FaceBitSet TeethMatcher::calculateToothCrownFaces( const ToothID tid )
{
    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    const auto& crown = DataModel::getCrown( jawPair_, tid );

    if ( !tooth || !crown )
    {
        Logs::error( "Matching :: calculateTeethCrowns :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return {};
    }

    const MR::Mesh& toothMesh = *tooth->meshPtr();

    // true, if open, i.e., valid
    auto openMeshCheck = [&toothMesh, &tid]( const MR::FaceBitSet& crownFaces, std::string_view when ) -> bool
    {
        MR::Mesh crownMesh;
        crownMesh.addMeshPart( { toothMesh, &crownFaces } );
        if ( crownMesh.topology.isClosed() )
        {
            Logs::error( "Closed crown area defined after {} for tooth #{}.", when, toString( tid ) );
            return false;
        }
        return true;
    };

    const int expandValue = params_.crownDetectionParams.ipRegionFillExpand;
    const int shrinkValue = params_.crownDetectionParams.ipRegionFillShrink;

    const MR::VertBitSet crownVerts = sCalculateToothCrownBoundedVerts( crown, tooth, params_.crownDetectionParams );
    // impossible to be closed initially
    MR::FaceBitSet crownRegion = MR::getIncidentFaces( toothMesh.topology, crownVerts );
    crownRegion &= toothMesh.topology.getValidFaces(); // validify
    MR::FaceBitSet crownRegionBackup = crownRegion;

    bool fallbackNeededAfterExpand = false; // very unlikely here
    MR::expand( toothMesh.topology, crownRegion, expandValue );
    if ( openMeshCheck( crownRegion, "1st expand" ) )
    {
        crownRegionBackup = crownRegion; // valid
    }
    else
    {
        crownRegion = crownRegionBackup; // fallback
        fallbackNeededAfterExpand = true;
    }

    // sometimes we have more (than one) holes in the crown-faces bitset (e.g. SI-1962, UR7)
    // so it might be useful to "fill" small ones (keeping the largest one)
    // it's best to do it in-between expand-shrink procedure
    // the result bitset might be closed if there is a tunnel on the mesh (also very unlikely)
    GeometryUtils::floodFillHolesExceptLargestInsideRegion( toothMesh, crownRegion );
    if ( openMeshCheck( crownRegion, "flood filling holes" ) )
    {
        crownRegionBackup = crownRegion; // valid
    }
    else
    {
        crownRegion = crownRegionBackup; // fallback
    }

    if ( !fallbackNeededAfterExpand )
    {
        MR::shrink( toothMesh.topology, crownRegion, shrinkValue );

        { // 2nd improvement to get a better border (for further margin generation)
            MR::expand( toothMesh.topology, crownRegion, expandValue );
            if ( openMeshCheck( crownRegion, "2nd expand" ) )
            {
                // EK: intentionally using expand-value for not to make difference at more than one row of triangles
                MR::shrink( toothMesh.topology, crownRegion, expandValue );
            }
            else
            {
                crownRegion = crownRegionBackup; // fallback
            }
        }
    }

    return crownRegion;
}

bool TeethMatcher::calculateAndSetTeethCrowns( const ToothID tid )
{
    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    tooth->setCrownFaces( calculateToothCrownFaces( tid ) );
    return true;
}

bool TeethMatcher::alignJawPair( const ToothID tid, const std::shared_ptr<DataModel::Tooth>& libTooth )
{
    const auto& tooth = DataModel::getTooth( jawPair_, tid );

    if ( tooth && libTooth )
    {
        tooth->setWorldXf( libTooth->worldXf() );
    }
    else
    {
        Logs::warn( "Failed to align case and library O/F directions, requested fdi:{}", tid.fdi() );
        return false;
    }

    return true;
}

bool TeethMatcher::removeAllTeethFromCase()
{
    Logs::info( "Matching :: remove all teeth from case" );
    bool isRealRemove = false;
    for ( auto type : { JawType::Upper, JawType::Lower } )
    {
        auto objTeeth = DataModel::getTeethTree( jawPair_, type );
        if ( objTeeth )
        {
            objTeeth->detachFromParent();
            isRealRemove = true;
        }
    }
    return isRealRemove;
}

bool fixSelfIntersectionsOnTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid,
    const FixSelfIntersections::RelaxSelfIntersectionsParams& fixSelfIntersectionsParams )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: relaxTooth :: Tooth id invalid tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    auto tooth = DataModel::getTooth( jawPair, tid ).get();

    if ( !tooth )
    {
        Logs::error( "Matching :: relaxTooth :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    FixSelfIntersections::relaxSelfIntersections( *tooth->varMesh(), fixSelfIntersectionsParams );
    tooth->setDirtyFlags( MR::DIRTY_ALL );

    return true;
}

bool TeethMatcher::fixSelfIntersections( const ToothID& tid )
{
    return fixSelfIntersectionsOnTooth( jawPair_, tid, params_.fixSelfIntersectionsParams );
}

bool fixSpikesOnTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid,
    const FixSelfIntersections::RelaxSpikesParams& fixSpikeParams )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: relaxTooth :: Tooth id invalid tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    auto tooth = DataModel::getTooth( jawPair, tid ).get();

    if ( !tooth )
    {
        Logs::error( "Matching :: relaxTooth :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    FixSelfIntersections::relaxSpikes( tooth->varMesh().get(), fixSpikeParams );
    tooth->setDirtyFlags( MR::DIRTY_MESH );

    return true;
}

bool TeethMatcher::fixSpikes( const ToothID& tid )
{
    return fixSpikesOnTooth( jawPair_, tid, params_.fixSpikeParams );
}

bool fixCreasesOnTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid,
    const FixSelfIntersections::RelaxCreasesParams& fixCreasesParams )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: relaxTooth :: Tooth id invalid tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    auto tooth = DataModel::getTooth( jawPair, tid ).get();

    if ( !tooth )
    {
        Logs::error( "Matching :: relaxTooth :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    FixSelfIntersections::relaxCreases( tooth->varMesh().get(), fixCreasesParams );
    tooth->setDirtyFlags( MR::DIRTY_MESH );

    return true;
}

bool TeethMatcher::fixCreases( const ToothID& tid )
{
    return fixCreasesOnTooth( jawPair_, tid, params_.fixCreasesParams );
}

bool fixAllTopologicalProblemsOnTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid,
    const MatchingToolMethodsParams& methodsParams )
{
    bool result = true;
    result = fixSelfIntersectionsOnTooth( jawPair, tid, methodsParams.fixSelfIntersectionsParams ) && result;
    result = fixSpikesOnTooth( jawPair, tid, methodsParams.fixSpikeParams ) && result;
    result = fixCreasesOnTooth( jawPair, tid, methodsParams.fixCreasesParams ) && result;
    return result;
}

bool TeethMatcher::fixAllTopologicalProblems( const ToothID& tid )
{
    bool result = true;
    result = fixSelfIntersections( tid ) && result;
    result = fixSpikes( tid ) && result;
    result = fixCreases( tid ) && result;

    return result;
}

bool TeethMatcher::resetTooth( const ToothID& tid )
{
    const auto& library = library_;

    if ( !library )
    {
        Logs::error( "Matching: reset of tooth {}: no teeth library", toString( tid ) );
        return false;
    }
    auto tooth = DataModel::getTooth( jawPair_, tid );
    const auto libTooth = DataModel::getTooth( library, tid );
    if ( tooth && libTooth )
    {
        auto newTooth = std::dynamic_pointer_cast<DataModel::Tooth>( libTooth->cloneTree() );
        DataModel::addTooth( jawPair_, newTooth );
        alignJawPair( tid, libTooth );
        run( Action::occlusalBoundingBoxFaceMatch, tid );
    }
    else
        return false;

    return true;
}

bool TeethMatcher::relaxTooth( const ToothID& tid, const RelaxToothParams& relaxToothParams )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: relaxTooth :: Tooth id invalid tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    auto tooth = DataModel::getTooth( jawPair_, tid ).get();

    if ( !tooth )
    {
        Logs::error( "Matching :: relaxTooth :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    MR::VertBitSet relaxRegion;
    switch ( relaxToothParams.regionType )
    {
    case RelaxToothParams::UsedRegion::FullMesh:
        relaxRegion = sGetValidVertWithoutRootPoint( tooth );
        break;
    case RelaxToothParams::UsedRegion::FullCrownBoundary:
        relaxRegion = getMarginRegionOnToothByToothScan( tooth->getToothID(), false );
        break;
    case RelaxToothParams::UsedRegion::CrownBoundaryOnRoot:
        relaxRegion = getMarginRegionOnToothByToothScan( tooth->getToothID(), true );
        break;
    default:
        break;
    }

    if ( relaxToothParams.keepVolume )
        MR::relaxKeepVolume(
            *tooth->varMesh(),
            MLHELPERS_ADJUST(
            MR::MeshRelaxParams{}, _.iterations = relaxToothParams.relaxCount, _.region =
    &relaxRegion ) );
    else
        MR::relax(
            *tooth->varMesh(),
            MLHELPERS_ADJUST( MR::MeshRelaxParams{}, _.iterations =
    relaxToothParams.relaxCount, _.region = &relaxRegion ) );

    tooth->setDirtyFlags( MR::DIRTY_ALL );
    return true;
}

bool TeethMatcher::perPointsTransformation( const ToothID tid, bool useIntersectRay )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: projectPointTransformation :: Tooth id invalid tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    auto tooth = DataModel::getTooth( jawPair_, tid ).get();
    const auto crown = DataModel::getCrown( jawPair_, tid ).get();

    if ( !tooth || !crown )
    {
        Logs::error( "Matching :: projectPointTransformation :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    const auto& projectionTransformationParams = useIntersectRay ? params_.intersectRayObjectTransformationParams
                                                                 : params_.projectPointObjectTransformationParams;

    const auto* concaveParams =
        projectionTransformationParams.useBoundaryConcaveFaces ? &params_.boundaryConcaveFacesParams : nullptr;
    const auto crownBoundary = GeometryUtils::getMeshBoundaryRegion(
        *crown->meshPtr(), projectionTransformationParams.shrinkFromBoundaryHops, concaveParams );

    Geometry::projectPointObjectTransformationWithIntersectRayControll(
        crown, tooth, projectionTransformationParams, Geometry::BasisType::Parent, crownBoundary );

    tooth->setDirtyFlags( MR::DIRTY_ALL );

    return true;
}

void TeethMatcher::createToothObj(
    std::shared_ptr<MR::Mesh> toothMesh, const std::shared_ptr<DataModel::Crown>& crown,
    const MR::Vector3f& occlusalDir, const std::shared_ptr<DataModel::JawScan>& jaw )
{
    std::shared_ptr<DataModel::Tooth> toothObj = std::make_shared<DataModel::Tooth>();
    toothObj->setMesh( toothMesh );
    std::ostringstream nameStr;
    nameStr << "Tooth " << crown->getToothID().fdi();
    toothObj->setName( nameStr.str() );
    toothObj->setToothID( crown->getToothID() );
    toothObj->setVisible( true );
    toothObj->setOcclusalDirection( occlusalDir );
    auto center = toothMesh->getBoundingBox().center();
    auto jawCenter = jaw->meshPtr()->getBoundingBox().center();
    auto occlusalPlane = MR::Plane3f::fromDirAndPt( occlusalDir, { 0, 0, 0 } );
    auto buccalDir = ( occlusalPlane.project( center ) - occlusalPlane.project( jawCenter ) ).normalized();
    toothObj->setBuccalDirection( buccalDir );
    DataModel::addTooth( jawPair_, toothObj );
}

std::shared_ptr<MR::Mesh> TeethMatcher::createRootForCrown(
    const std::shared_ptr<DataModel::Crown>& crown, const MR::Vector3f& occlusalDir )
{
    const auto& toothMesh = std::make_shared<MR::Mesh>( *crown->meshPtr() );

    auto holes = toothMesh->topology.findHoleRepresentiveEdges();

    // find largest hole
    std::sort(
        holes.begin(), holes.end(),
        [&]( const auto& a, const auto& b ) { return toothMesh->holePerimeter( a ) > toothMesh->holePerimeter( b ); } );

    auto edge = holes[0];

    if ( !edge.valid() || toothMesh->topology.left( edge ).valid() )
        assert( false );

    MR::FillHoleNicelySettings settings{
        .triangulateParams =
            { .metric = MR::getComplexFillMetric( *toothMesh, edge ),
              .multipleEdgesResolveMode = MR::FillHoleParams::MultipleEdgesResolveMode::Strong,
              .maxPolygonSubdivisions = 20 },
        .triangulateOnly = false,
        .subdivideSettings = { .maxEdgeLen = 0, .maxEdgeSplits = 20'000 },
        .smoothCurvature = true,
        .smoothSettings = { .edgeWeights = MR::EdgeWeights::Cotan },
    };
    const auto& newFaces = MR::fillHoleNicely( *toothMesh, edge, settings );

    auto laplacian = std::make_shared<MR::Laplacian>( *toothMesh );
    laplacian->init( MR::getInnerVerts( toothMesh->topology, newFaces ), MR::EdgeWeights::Cotan );

    MR::VertBitSet boundaryVertIdsOnPick = MR::VertBitSet( toothMesh->topology.vertSize() );
    MR::VertCoords boundaryCoordsOnPick = MR::VertCoords( toothMesh->topology.vertSize() );
    const std::vector<MR::EdgeLoop> res = MR::findLeftBoundary( toothMesh->topology, newFaces );
    for ( const MR::EdgeLoop& eloop : res )
    {
        for ( MR::EdgeId e : eloop )
        {
            const MR::VertId v = toothMesh->topology.dest( e );
            boundaryVertIdsOnPick.set( v );
            boundaryCoordsOnPick[v] = toothMesh->points[v];
        }
    }

    for ( const MR::VertId v : boundaryVertIdsOnPick )
    {
        laplacian->fixVertex( v, boundaryCoordsOnPick[v] );
    }

    auto center = toothMesh->getBoundingBox().center();
    auto mir = MR::rayMeshIntersect( *toothMesh, MR::Line3f{ center, -occlusalDir } );

    if ( mir )
    {
        auto vert = toothMesh->getClosestVertex( mir.mtp( toothMesh->topology ) );
        auto initPos = toothMesh->points[vert];
        laplacian->fixVertex( vert, initPos - occlusalDir * 4.f );
        laplacian->apply();
    }

    return toothMesh;
}

bool fixIntersectionsForContact(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid1, const ToothID& tid2,
    const FixInterproximalIntersectionParams& fixInterproximalIntersectionParams, const bool autoMode /*= false*/,
    const bool force /*= false*/ )
{
    Logs::debug( "MatchTeethPlugin :: fixIntersections  tid1: {}.  tid2: {}. ", tid1.fdi(), tid2.fdi() );

    if ( !tid1.isValid() || !tid2.isValid() )
    {
        Logs::warn( "Matching :: fixIntersections :: Tooth id invalid tid1: {} or tid2:{}.", tid1.fdi(), tid2.fdi() );
        assert( false );
        return false;
    }

    auto tooth1 = DataModel::getTooth( jawPair, tid1 ).get();
    auto tooth2 = DataModel::getTooth( jawPair, tid2 ).get();
    auto crown1 = DataModel::getCrown( jawPair, tid1 ).get();
    auto crown2 = DataModel::getCrown( jawPair, tid2 ).get();
    if ( !tooth1 || !tooth2 || !crown1 || !crown2 )
    {
        Logs::error(
            "Matching :: fixIntersections :: Unable to get tooth or crown  tid1: {} or tid2: {}",
            tooth1->getToothID().fdi(), tooth2->getToothID().fdi() );
        assert( false );
        return false;
    }

    const auto& tooth1Mesh = getParentBasisMeshTransform( tooth1 );
    const auto& tooth2Mesh = getParentBasisMeshTransform( tooth2 );

    Geometry::MeshIntersectionResult intersection12, intersection21;

    // ipVerstFreeFromCrownTooth -- This is a region on the tooth located in the inaccessible to the IP scanner area
    // between the teeth. Therefore, these vertices are simply taken from the library tooth. But there is no actual
    // data on the scan, therefore (formally) they are completely artificial. Therefore, these are the vertices that
    // can be moved to regulate the IP contacts.

    auto ipVerstFreeFromCrownTooth1 = sPrepareVertBitSetForInterproximalContactFix(
        tooth1, crown1, fixInterproximalIntersectionParams.interproximalAreaDetectionParams, force );

    auto ipVerstFreeFromCrownTooth2 = sPrepareVertBitSetForInterproximalContactFix(
        tooth2, crown2, fixInterproximalIntersectionParams.interproximalAreaDetectionParams, force );

    // If contact < 0 then artificially create teeth intersection.
    constexpr int stageMax = 2;
    for ( auto stage = 0; stage < stageMax; ++stage )
    {
        // min_dist could be positive and negative. It is not a module  |d|. It is a real d
        auto ipDistanceMinimal = Geometry::findTwoObjectsIntersections(
            tooth1, tooth2, intersection12, intersection21, ipVerstFreeFromCrownTooth1, ipVerstFreeFromCrownTooth2 );
        if ( ( ipDistanceMinimal < fixInterproximalIntersectionParams.maximumDistanceForAutoFixIntersection ) ||
             ( autoMode == false ) )
        {
            // Laplacian bitset are the same for positive and negative regions
            MR::VertBitSet ipRegionForLaplacianObj1 = intersection12.crossingRegion & ipVerstFreeFromCrownTooth1;
            MR::VertBitSet ipRegionForLaplacianObj2 = intersection21.crossingRegion & ipVerstFreeFromCrownTooth2;

            // Correct region using expand Shrink Filter
            GeometryUtils::expandShrink(
                tooth1->meshPtr()->topology, ipRegionForLaplacianObj1,
                fixInterproximalIntersectionParams.expandShinkHopsForIPArea );
            GeometryUtils::expandShrink(
                tooth2->meshPtr()->topology, ipRegionForLaplacianObj2,
                fixInterproximalIntersectionParams.expandShinkHopsForIPArea );

#if 0
            MR::FaceBitSet f1, f2;
            f1 = MR::getIncidentFaces( tooth1->meshPtr()->topology, ipRegionForLaplacianObj1 );
            f2 = MR::getIncidentFaces( tooth2->meshPtr()->topology, ipRegionForLaplacianObj2 );
            tooth1->selectFaces( f1 );
            tooth2->selectFaces( f2 );
#endif

            // Relax region a bit before laplacian
            MR::relax(
                             *tooth1->varMesh(),
                             MLHELPERS_ADJUST( MR::MeshRelaxParams{}, _.iterations =
                 fixInterproximalIntersectionParams.relaxHopsBeforeLaplacian, _.region =
                 &ipRegionForLaplacianObj1, _.hardSmoothTetrahedrons =
                 fixInterproximalIntersectionParams.hardSmoothTetrahedrons ) );
            MR::relax(
                             *tooth2->varMesh(),
                             MLHELPERS_ADJUST( MR::MeshRelaxParams{}, _.iterations =
                 fixInterproximalIntersectionParams.relaxHopsBeforeLaplacian, _.region =
                 &ipRegionForLaplacianObj2, _.hardSmoothTetrahedrons =
                fixInterproximalIntersectionParams.hardSmoothTetrahedrons ) );

            // Calculate middlePoint for current contact. If for one of toot midPoint is places on a locked area use
            // another tooth only.
            auto middlePoint =
                ( tooth1Mesh->points[intersection12.deepestPoint] + tooth2Mesh->points[intersection21.deepestPoint] ) /
                2.0f;

            //  check if the movable part of one tooth is in contact with the fixed part of the other
            if ( ( ipVerstFreeFromCrownTooth1.test( intersection12.deepestPoint ) ) &&
                 ( !( ipVerstFreeFromCrownTooth2.test( intersection21.deepestPoint ) ) ) )
            {
                middlePoint = tooth2Mesh->points[intersection21.deepestPoint];
            }

            if ( !( ipVerstFreeFromCrownTooth1.test( intersection12.deepestPoint ) ) &&
                 ( ( ipVerstFreeFromCrownTooth2.test( intersection21.deepestPoint ) ) ) )
            {
                middlePoint = tooth2Mesh->points[intersection21.deepestPoint];
            }

            auto ipContactDirection =
                ( tooth1Mesh->points[intersection12.deepestPoint] - tooth2Mesh->points[intersection21.deepestPoint] )
                    .normalized();

            // in case of bosh left and right tooth crossing by non movable regions expand ipVerstFreeFromCrownTooth
            // regions
            bool bothContactsNonMovable =
                ( !( ipVerstFreeFromCrownTooth1.test( intersection12.deepestPoint ) ) &&
                  ( !( ipVerstFreeFromCrownTooth2.test( intersection21.deepestPoint ) ) ) );

            // ------------------- Laplacian fix --------------
            sInterproximalIntersectionCorrectionUsingLaplacian(
                tooth1, ipRegionForLaplacianObj1, ipVerstFreeFromCrownTooth1, intersection12, bothContactsNonMovable,
                stage, middlePoint, ipContactDirection,
                fixInterproximalIntersectionParams.interproximalIntersectionLaplacianParams );

            sInterproximalIntersectionCorrectionUsingLaplacian(
                tooth2, ipRegionForLaplacianObj2, ipVerstFreeFromCrownTooth2, intersection21, bothContactsNonMovable,
                stage, middlePoint, -ipContactDirection,
                fixInterproximalIntersectionParams.interproximalIntersectionLaplacianParams );

            // Relax intersected teeth regions.
            if ( ipDistanceMinimal < cMinimalDistanceForForceCorrection )
            {
                sTwoTeethInterproximalIntersectionCorrectionUsingRelax(
                    tooth1, tooth2, fixInterproximalIntersectionParams.relaxLoops,
                    fixInterproximalIntersectionParams.relaxHops, intersection12, intersection21,
                    ipVerstFreeFromCrownTooth1, ipVerstFreeFromCrownTooth2 );

                ipDistanceMinimal = Geometry::findTwoObjectsIntersections(
                    tooth1, tooth2, intersection12, intersection21, ipVerstFreeFromCrownTooth1,
                    ipVerstFreeFromCrownTooth2 );
                ipRegionForLaplacianObj1 = intersection12.crossingRegion;
                ipRegionForLaplacianObj2 = intersection21.crossingRegion;

                if ( ( ipDistanceMinimal < cMinimalDistanceForForceCorrection ) && ( stage == stageMax - 1 ) )
                {
                    // expand ipVerstFreeFromCrownTooth and try to fix intersection using relax one more time
                    for ( auto forceFixIpExpandHops = 0;
                          forceFixIpExpandHops < fixInterproximalIntersectionParams.forceFixIpMaxExpandHops;
                          ++forceFixIpExpandHops )
                    {
                        MR::expand( tooth1->meshPtr()->topology, ipVerstFreeFromCrownTooth1 );
                        MR::expand( tooth2->meshPtr()->topology, ipVerstFreeFromCrownTooth2 );
                        MR::expand( tooth1->meshPtr()->topology, intersection12.crossingRegion );
                        MR::expand( tooth2->meshPtr()->topology, intersection21.crossingRegion );

                        sTwoTeethInterproximalIntersectionCorrectionUsingRelax(
                            tooth1, tooth2, fixInterproximalIntersectionParams.relaxLoops,
                            fixInterproximalIntersectionParams.relaxHops, intersection12, intersection21,
                            ipVerstFreeFromCrownTooth1, ipVerstFreeFromCrownTooth2 );
                    }
                }
            }
        }
    }

    auto ipDistanceMinimal = Geometry::findTwoObjectsIntersections(
        tooth1, tooth2, intersection12, intersection21, ipVerstFreeFromCrownTooth1, ipVerstFreeFromCrownTooth2 );

    // Apply boundary smoothing once using the up-to-date crossing region.
    // Calling it here (rather than inside sTwoTeethInterproximalIntersectionCorrectionUsingRelax) ensures:
    //  - it runs exactly once regardless of how many relax/expand iterations were needed,
    //  - it operates on the actual post-fix contact region, not the stale pre-fix one.
    sPostFixIntersectionIPRegionBoundarySmooth(
        tooth1, intersection12.crossingRegion,
        fixInterproximalIntersectionParams.postFixIntersectionIPRegionBoundarySmoothParams );
    sPostFixIntersectionIPRegionBoundarySmooth(
        tooth2, intersection21.crossingRegion,
        fixInterproximalIntersectionParams.postFixIntersectionIPRegionBoundarySmoothParams );

    Logs::info(
        "MatchTeeth :: FixIntersections :: tid1: {} tid2: {} intersection: {}", tid1.fdi(), tid2.fdi(),
        ipDistanceMinimal );

    return true;
}

bool TeethMatcher::fixIntersections(
    const ToothID& tid1, const ToothID& tid2, const bool autoMode /*= false*/, const bool force /*= false*/ )
{
    // Crete data for fixSelfIntersection

    auto retVal =
        fixIntersectionsForContact( jawPair_, tid1, tid2, params_.fixInterproximalIntersectionParams, autoMode, force );

    // ---------------- Fix self-intersections ----------
    retVal = fixAllTopologicalProblems( tid1 ) && retVal;
    retVal = fixAllTopologicalProblems( tid2 ) && retVal;

    return retVal;
}

} // namespace Matching
