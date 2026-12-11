#include "DentalBoolean.h"

#include "DataModel/PrintableModel.h"
#include "DataModel/TeethTransforms.h"

#include "Geometry/GeometryDumper.h"
#include "Geometry/PartialOffsetHealing.h"

#include "MRMesh/MRBall.h"
#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRBox.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRIntersectionContour.h"
#include "MRMesh/MRMeshBoolean.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshCollidePrecise.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRRegionBoundary.h"

#include <atomic>
#include <optional>
#include <string_view>

namespace DentalBoolean
{

namespace
{

// the faces of every piece the cut left of a component smaller than maxShare of its largest piece, holding no kept
// vertex
MR::FaceBitSet findPiecesCutOff(
    const MR::Mesh& mesh, const MR::Face2RegionMap& componentOfFace, const int numComponents,
    const HealBadRegionWithCutAndFillParams& params, const MR::VertBitSet* keptVerts )
{
    const auto [pieceOfFace, numPieces] =
        MR::MeshComponents::getAllComponentsMap( MR::MeshPart( mesh ), params.largestComponentIncidence );
    const MR::FaceBitSet& faces = mesh.topology.getValidFaces();
    std::vector<double> pieceArea( numPieces, 0.0 );
    std::vector<int> componentOfPiece( numPieces, -1 );
    std::vector<bool> pieceIsKept( numPieces, false );
    for ( const MR::FaceId f : faces )
    {
        const int piece = int( pieceOfFace[f] );
        pieceArea[piece] += mesh.dblArea( f );
        componentOfPiece[piece] = int( componentOfFace[f] );
        if ( keptVerts && !pieceIsKept[piece] )
            for ( const MR::VertId v : mesh.topology.getTriVerts( f ) )
                if ( v < keptVerts->size() && keptVerts->test( v ) )
                    pieceIsKept[piece] = true;
    }
    std::vector<int> largestPiece( numComponents, -1 );
    for ( int piece = 0; piece < numPieces; ++piece )
        if ( int& largest = largestPiece[componentOfPiece[piece]];
             largest < 0 || pieceArea[piece] > pieceArea[largest] )
            largest = piece;

    std::vector<bool> pieceIsDropped( numPieces, false );
    int numDropped = 0;
    for ( int piece = 0; piece < numPieces; ++piece )
    {
        const int largest = largestPiece[componentOfPiece[piece]];
        if ( piece != largest && !pieceIsKept[piece] &&
             pieceArea[piece] < params.dropCutOffPiecesBelow * pieceArea[largest] )
        {
            pieceIsDropped[piece] = true;
            ++numDropped;
        }
    }
    MR::FaceBitSet cutOff( faces.size() );
    if ( numDropped == 0 )
        return cutOff;
    for ( const MR::FaceId f : faces )
        if ( pieceIsDropped[int( pieceOfFace[f] )] )
            cutOff.set( f );
    Logs::warn(
        "Cut and fill: {} pieces it cut off their components dropped, {} faces, {:.2f} mm^2", numDropped,
        cutOff.count(), mesh.area( cutOff ) );
    return cutOff;
}

} // namespace

HealBadRegionWithCutAndFillResult healBadRegionWithCutAndFill(
    MR::Mesh& mesh, const MR::FaceBitSet& problemRegion, const HealBadRegionWithCutAndFillParams& params,
    const MR::VertBitSet* keptVerts /*= nullptr*/ )
{
    GEOMETRY_DUMPER( true );

    DUMP_MESH( mesh, "01_Original_healBadRegionWithCutAndFill" );

    HealBadRegionWithCutAndFillResult res;
    res.inputRegion = problemRegion;

    if ( problemRegion.none() )
        return res;

    // Step 1.
    // Expand the region to make the repair area more stable.
    res.expandedRegion = problemRegion;
    if ( params.expandHops > 0 )
        MR::expand( mesh.topology, res.expandedRegion, params.expandHops );

    std::pair<MR::Face2RegionMap, int> componentsBeforeCut;
    if ( !params.keepOnlyLargestComponent && params.dropCutOffPiecesBelow > 0.f )
        componentsBeforeCut =
            MR::MeshComponents::getAllComponentsMap( MR::MeshPart( mesh ), params.largestComponentIncidence );

    // Step 2.
    // Remove the selected region.
    if ( params.useDelRegionKeepBd )
        MR::delRegionKeepBd( mesh, res.expandedRegion, params.keepLoneHoles );
    else
        mesh.deleteFaces( res.expandedRegion );

    res.removedRegion = res.expandedRegion;

    DUMP_MESH( mesh, "02_AfterDelete_healBadRegionWithCutAndFill" );

    // Step 3.
    // Keep only the largest connected component if requested.
    if ( params.keepOnlyLargestComponent )
    {
        MR::FaceBitSet largestRegion = MR::MeshComponents::getLargestComponent(
            MR::MeshPart( mesh ), params.largestComponentIncidence, nullptr, params.largestComponentMinArea );

        res.largestComponentRegion = largestRegion;

        MR::FaceBitSet facesToDelete = mesh.topology.getValidFaces();
        facesToDelete -= largestRegion;

        if ( facesToDelete.any() )
            mesh.deleteFaces( facesToDelete );
    }
    else
    {
        if ( params.dropCutOffPiecesBelow > 0.f )
            mesh.deleteFaces(
                findPiecesCutOff( mesh, componentsBeforeCut.first, componentsBeforeCut.second, params, keptVerts ) );
        res.largestComponentRegion = mesh.topology.getValidFaces();
    }

    // Step 4.
    // Fill all remaining holes.
    if ( params.fillAllHoles )
    {
        const auto holeEdges = mesh.topology.findHoleRepresentiveEdges();
        for ( MR::EdgeId e : holeEdges )
        {
            MR::fillHole( mesh, e, params.fillHoleParams );
            ++res.numFilledHoles;
        }
    }

    DUMP_MESH( mesh, "03_AfterFilling_healBadRegionWithCutAndFill" );

    return res;
}

namespace
{

MR::FaceBitSet findSelfIntersectionsTouching(
    const MR::Mesh& mesh, const MR::FaceBitSet& seedFaces, const MR::ProgressCallback& cb )
{
    MR::FaceBitSet selfIntersections;
    if ( seedFaces.none() )
        return selfIntersections;

    if ( const auto selfCollidingFaces = MR::findSelfCollidingTrianglesBS( MR::MeshPart{ mesh }, cb ) )
    {
        const MR::FaceBitSet seedsOnSelfIntersections = seedFaces & *selfCollidingFaces;
        if ( seedsOnSelfIntersections.any() )
        {
            selfIntersections = MR::MeshComponents::getComponents(
                MR::MeshPart{ mesh, &*selfCollidingFaces }, seedsOnSelfIntersections,
                MR::MeshComponents::FaceIncidence::PerEdge );
        }
    }
    return selfIntersections;
}

// The faces of `mesh` around the vertices of `otherMesh` it winds around neither 0 nor 1 times.
MR::FaceBitSet findFacesAroundPocketedVerts(
    const MR::Mesh& mesh, const MR::Mesh& otherMesh, const MR::AffineXf3f& otherToMesh, const float radius )
{
    const MR::VertBitSet& otherVerts = otherMesh.topology.getValidVerts();
    MR::VertBitSet pocketedVerts( otherVerts.size() );
    MR::BitSetParallelFor(
        otherVerts,
        [&]( const MR::VertId v )
        {
            const float windingNumber = mesh.calcFastWindingNumber( otherToMesh( otherMesh.points[v] ) );
            if ( windingNumber < -0.5f || windingNumber > 1.5f )
                pocketedVerts.set( v );
        } );

    MR::FaceBitSet facesAround( mesh.topology.faceSize() );
    for ( const MR::VertId v : pocketedVerts )
        MR::findTrisInBall(
            mesh, MR::Ball3f{ otherToMesh( otherMesh.points[v] ), radius * radius },
            [&]( const MR::MeshProjectionResult& found, MR::Ball3f& )
            {
                facesAround.set( found.proj.face );
                return MR::Processing::Continue;
            } );
    return facesAround;
}

// The self-intersecting faces of `mesh` whose centres lie within `distance` of `otherMesh`.
MR::FaceBitSet findSelfIntersectionsNear(
    const MR::Mesh& mesh, const MR::Mesh& otherMesh, const MR::AffineXf3f& otherToMesh, const float distance )
{
    MR::FaceBitSet nearFaces;
    const auto selfCollidingFaces = MR::findSelfCollidingTrianglesBS( MR::MeshPart{ mesh } );
    if ( !selfCollidingFaces || selfCollidingFaces->none() )
        return nearFaces;
    nearFaces.resize( mesh.topology.faceSize() );
    MR::BitSetParallelFor(
        *selfCollidingFaces,
        [&]( const MR::FaceId f )
        {
            if ( MR::findProjection( mesh.triCenter( f ), otherMesh, distance * distance, &otherToMesh ).valid() )
                nearFaces.set( f );
        } );
    return nearFaces;
}

// the plane of the face is enough: the precise search has already found the crossing inside the face
MR::Vector3f findCrossingPoint(
    const MR::Mesh& meshA, const MR::Mesh& meshB, const MR::AffineXf3f& b2a, const MR::VarEdgeTri& crossing )
{
    const bool edgeOfA = crossing.isEdgeATriB();
    const MR::Mesh& edgeMesh = edgeOfA ? meshA : meshB;
    const MR::AffineXf3f edgeToA = edgeOfA ? MR::AffineXf3f{} : b2a;
    const MR::AffineXf3f triToA = edgeOfA ? b2a : MR::AffineXf3f{};
    const MR::Vector3f edgeStart = edgeToA( edgeMesh.orgPnt( crossing.edge ) );
    const MR::Vector3f edgeEnd = edgeToA( edgeMesh.destPnt( crossing.edge ) );
    MR::Vector3f triPoints[3];
    ( edgeOfA ? meshB : meshA ).getTriPoints( crossing.tri(), triPoints );
    for ( MR::Vector3f& triPoint : triPoints )
        triPoint = triToA( triPoint );
    const MR::Vector3f triNormal = MR::cross( triPoints[1] - triPoints[0], triPoints[2] - triPoints[0] );
    const float startHeight = MR::dot( triNormal, edgeStart - triPoints[0] );
    const float heightDrop = startHeight - MR::dot( triNormal, edgeEnd - triPoints[0] );
    return heightDrop != 0.f ? MR::lerp( edgeStart, edgeEnd, startHeight / heightDrop ) : edgeStart;
}

// the box grows crossing by crossing, so a main contour of hundreds of crossings is given up within its first few
bool isClosedContourSmallerThan(
    const MR::Mesh& meshA, const MR::Mesh& meshB, const MR::AffineXf3f& b2a, const MR::ContinuousContour& contour,
    const float maxExtent )
{
    if ( !MR::isClosed( contour ) )
        return false;
    MR::Box3f box;
    bool smaller = true;
    for ( size_t i = 0; i < contour.size() && smaller; ++i )
    {
        box.include( findCrossingPoint( meshA, meshB, b2a, contour[i] ) );
        smaller = box.diagonal() < maxExtent;
    }
    return smaller;
}

void markFacesAlongContour(
    const MR::MeshTopology& topologyA, const MR::MeshTopology& topologyB, const MR::ContinuousContour& contour,
    BooleanProblemFaces& faces )
{
    for ( const MR::VarEdgeTri& crossing : contour )
    {
        const bool edgeOfA = crossing.isEdgeATriB();
        const MR::MeshTopology& edgeTopology = edgeOfA ? topologyA : topologyB;
        MR::FaceBitSet& facesOfEdgeInput = edgeOfA ? faces.problemA : faces.problemB;
        MR::FaceBitSet& facesOfTriInput = edgeOfA ? faces.problemB : faces.problemA;
        for ( const MR::FaceId f : { edgeTopology.left( crossing.edge ), edgeTopology.right( crossing.edge ) } )
            if ( f )
                facesOfEdgeInput.set( f );
        facesOfTriInput.set( crossing.tri() );
    }
}

} // namespace

MeshHealedCallback followHealing( DataModel::PrintableModelRegions& regions )
{
    return [&regions]( const MR::Mesh&, const MR::Mesh&, const MR::FaceMap& newToOldFaces )
    {
        regions.update( [&newToOldFaces]( MR::FaceBitSet& region )
                        { region = PartialOffsetHealing::mapToHealedFaces( region, newToOldFaces ); } );
    };
}

MeshHealedCallback followHealing( MR::FaceBitSet& faces )
{
    return [&faces]( const MR::Mesh&, const MR::Mesh&, const MR::FaceMap& newToOldFaces )
    {
        faces = PartialOffsetHealing::mapToHealedFaces( faces, newToOldFaces );
    };
}

BooleanProblemFaces getSelfIntersectionsNearOtherInput(
    const MR::Mesh& meshA, const MR::Mesh& meshB, const MR::AffineXf3f* rigidB2A, const float distance )
{
    const MR::AffineXf3f b2a = rigidB2A ? *rigidB2A : MR::AffineXf3f{};
    return {
        findSelfIntersectionsNear( meshA, meshB, b2a, distance ),
        findSelfIntersectionsNear( meshB, meshA, b2a.inverse(), distance ) };
}

BooleanProblemFaces getFacesAlongSmallContours(
    const MR::Mesh& meshA, const MR::Mesh& meshB, const MR::AffineXf3f* rigidB2A, const float maxExtent )
{
    BooleanProblemFaces faces{
        MR::FaceBitSet( meshA.topology.faceSize() ), MR::FaceBitSet( meshB.topology.faceSize() ) };
    const MR::CoordinateConverters converters = MR::getVectorConverters( meshA, meshB, rigidB2A );
    const MR::ContinuousContours contours = MR::orderIntersectionContours(
        meshA.topology, meshB.topology, MR::findCollidingEdgeTrisPrecise( meshA, meshB, converters.toInt, rigidB2A ) );
    const MR::AffineXf3f b2a = rigidB2A ? *rigidB2A : MR::AffineXf3f{};
    for ( const MR::ContinuousContour& contour : contours )
        if ( isClosedContourSmallerThan( meshA, meshB, b2a, contour, maxExtent ) )
            markFacesAlongContour( meshA.topology, meshB.topology, contour, faces );
    return faces;
}

BooleanProblemFaces getBooleanProblemFaces(
    const MR::Mesh& meshA, const MR::Mesh& meshB, const MR::BooleanResult& br, const MR::AffineXf3f* rigidB2A,
    bool includeSelfIntersections, MR::ProgressCallback cb /*= {}*/ )
{
    BooleanProblemFaces res;

    // We do not add meshABadContourFaces or meshBBadContourFaces
    // to the result because they are not necessarily the source
    // of the problem. They are only damaged regions produced by
    // the failed boolean contour construction.

    // Step 1.
    // Use damaged faces on A as a seed and find colliding faces on B.
    if ( br.meshABadContourFaces.any() )
    {
        MR::MeshPart damagedA{ meshA, &br.meshABadContourFaces };
        MR::MeshPart wholeB{ meshB };

        auto [affectedA, causeB] = MR::findCollidingTriangleBitsets( damagedA, wholeB, rigidB2A );
        (void)affectedA;

        res.problemB |= causeB;
    }

    // Step 2.
    // Use damaged faces on B as a seed and find colliding faces on A.
    if ( br.meshBBadContourFaces.any() )
    {
        MR::MeshPart wholeA{ meshA };
        MR::MeshPart damagedB{ meshB, &br.meshBBadContourFaces };

        auto [causeA, affectedB] = MR::findCollidingTriangleBitsets( wholeA, damagedB, rigidB2A );
        (void)affectedB;

        res.problemA |= causeA;
    }

    // Step 3.
    // Optionally extend the detected problem regions with only those
    // self-intersection connected components that are linked to the
    // already detected problem faces.
    //
    // This is much more local than adding all self-colliding faces
    // from the whole mesh.

    if ( includeSelfIntersections )
    {
        res.problemA |= findSelfIntersectionsTouching( meshA, res.problemA, cb );
        res.problemB |= findSelfIntersectionsTouching( meshB, res.problemB, cb );
    }

    // Step 4. If steps 1-3 found nothing, the self-intersections where the inputs cross are still a cause to heal.
    if ( includeSelfIntersections && res.problemA.none() && res.problemB.none() )
    {
        const auto [facesOfACutByB, facesOfBCutByA] =
            MR::findCollidingTriangleBitsets( MR::MeshPart{ meshA }, MR::MeshPart{ meshB }, rigidB2A );
        res.problemA = findSelfIntersectionsTouching( meshA, facesOfACutByB, cb );
        res.problemB = findSelfIntersectionsTouching( meshB, facesOfBCutByA, cb );
    }

    return res;
}

BooleanProblemFaces getInsideOutPocketFaces(
    const MR::Mesh& meshA, const MR::Mesh& meshB, const MR::AffineXf3f* rigidB2A, const float radius )
{
    const MR::AffineXf3f b2a = rigidB2A ? *rigidB2A : MR::AffineXf3f{};
    BooleanProblemFaces res;
    res.problemA = findFacesAroundPocketedVerts( meshA, meshB, b2a, radius );
    res.problemB = findFacesAroundPocketedVerts( meshB, meshA, b2a.inverse(), radius );
    res.problemA |= findSelfIntersectionsTouching( meshA, res.problemA, {} );
    res.problemB |= findSelfIntersectionsTouching( meshB, res.problemB, {} );
    return res;
}

namespace
{

struct HealStep
{
    MR::FaceMap newToOldFaces;
    MR::VertMap oldToNewVerts;
    int expandHops = 0;
};

// a cut and fill keeps the ids of the faces and vertices it leaves and gives its fill new ones
HealStep mapKeptElements( const MR::FaceBitSet& facesBefore, const MR::VertBitSet& vertsBefore, const MR::Mesh& mesh )
{
    HealStep step{ MR::FaceMap( mesh.topology.faceSize() ), MR::VertMap( vertsBefore.size() ), 0 };
    for ( const MR::FaceId f : mesh.topology.getValidFaces() )
        if ( f < facesBefore.size() && facesBefore.test( f ) )
            step.newToOldFaces[f] = f;
    for ( const MR::VertId v : vertsBefore )
        if ( mesh.topology.hasVert( v ) )
            step.oldToNewVerts[v] = v;
    return step;
}

HealStep cutAndFill(
    MR::Mesh& mesh, const MR::FaceBitSet& problemFaces, const MeshHealingParams& params, const int extraExpandHops,
    const MR::VertBitSet* keptVerts )
{
    const MR::FaceBitSet facesBefore = mesh.topology.getValidFaces();
    const MR::VertBitSet vertsBefore = mesh.topology.getValidVerts();
    auto localParams = params.cutAndFillParams;
    localParams.expandHops += extraExpandHops;
    healBadRegionWithCutAndFill( mesh, problemFaces, localParams, keptVerts );
    HealStep step = mapKeptElements( facesBefore, vertsBefore, mesh );
    step.expandHops = localParams.expandHops;
    return step;
}

std::optional<HealStep> coverByPartialOffset(
    MR::Mesh& mesh, const MR::FaceBitSet& problemFaces, const MeshHealingParams& params, const int extraExpandHops,
    const MR::VertBitSet* keptVerts )
{
    auto partialOffsetParams = params.partialOffsetParams;
    partialOffsetParams.expandHops += extraExpandHops;
    auto healed = PartialOffsetHealing::healByPartialOffset( mesh, problemFaces, partialOffsetParams, keptVerts );
    if ( !healed )
    {
        Logs::warn( "{}; the region is cut and filled instead", healed.error() );
        return std::nullopt;
    }
    mesh = std::move( healed->mesh );
    return HealStep{ std::move( healed->newToOldFaces ), std::move( healed->oldToNewVerts ), healed->expandHops };
}

std::optional<HealStep> healMeshByMethod(
    MR::Mesh& mesh, const MR::FaceBitSet& problemFaces, const MeshHealingParams& params, const int extraExpandHops,
    const MR::VertBitSet* keptVerts )
{
    std::optional<HealStep> step;
    if ( problemFaces.any() && params.method == MeshHealingMethod::PartialOffset )
        step = coverByPartialOffset( mesh, problemFaces, params, extraExpandHops, keptVerts );
    if ( problemFaces.any() && !step )
        step = cutAndFill( mesh, problemFaces, params, extraExpandHops, keptVerts );
    return step;
}

// a cover leaves a bump over the region, so it is laid only where a cut and fill did not let the boolean through
MeshHealingParams healingOfIteration( const MeshHealingParams& params, const int healingIter )
{
    MeshHealingParams iterationParams = params;
    if ( healingIter == 0 )
        iterationParams.method = MeshHealingMethod::CutAndFill;
    return iterationParams;
}

struct HealedInput
{
    MR::Mesh mesh;
    MR::FaceMap toInputFaces;
    MR::VertMap fromInputVerts;

    explicit HealedInput( const MR::Mesh& input )
      : mesh( input ), toInputFaces( input.topology.faceSize() ), fromInputVerts( input.topology.vertSize() )
    {
        for ( const MR::FaceId f : input.topology.getValidFaces() )
            toInputFaces[f] = f;
        for ( const MR::VertId v : input.topology.getValidVerts() )
            fromInputVerts[v] = v;
    }

    void add( const HealStep& step )
    {
        MR::FaceMap composedFaces( step.newToOldFaces.size() );
        for ( MR::FaceId f( 0 ); f < step.newToOldFaces.size(); ++f )
            if ( const MR::FaceId previousFace = step.newToOldFaces[f];
                 previousFace && previousFace < toInputFaces.size() )
                composedFaces[f] = toInputFaces[previousFace];
        toInputFaces = std::move( composedFaces );
        for ( MR::VertId& v : fromInputVerts )
            v = v && v < step.oldToNewVerts.size() ? step.oldToNewVerts[v] : MR::VertId{};
    }
};

// the widening the heal took; nullopt when nothing was healed
std::optional<int> heal(
    std::optional<HealedInput>& healed, const MR::Mesh& input, const MR::FaceBitSet& problemFaces,
    const MeshHealingParams& params, const int extraExpandHops, const MR::FaceBitSet* keptInputFaces )
{
    std::optional<int> appliedExpandHops;
    if ( problemFaces.none() )
        return appliedExpandHops;
    if ( !healed )
        healed.emplace( input );
    const MR::VertBitSet keptVerts = keptInputFaces
        ? MR::getIncidentVerts(
              healed->mesh.topology, PartialOffsetHealing::mapToHealedFaces( *keptInputFaces, healed->toInputFaces ) )
        : MR::VertBitSet{};
    const auto step = healMeshByMethod( healed->mesh, problemFaces, params, extraExpandHops, &keptVerts );
    if ( step )
    {
        healed->add( *step );
        appliedExpandHops = step->expandHops;
    }
    return appliedExpandHops;
}

// a fill or a cover face comes from no input face, so it is given the one it lies over
void mapFilledFaces( const MR::Mesh& inputMesh, HealedInput& healed )
{
    PartialOffsetHealing::mapUnmappedFacesByProjection( healed.mesh, MR::MeshPart( inputMesh ), healed.toInputFaces );
}

// for a caller that tracks no healing of this input, the mapper speaks of the input's own faces and vertices
void mapToInput( MR::BooleanResultMapper::Maps& maps, const HealedInput& healed )
{
    for ( MR::FaceId& origin : maps.cut2origin )
        origin = origin && origin < healed.toInputFaces.size() ? healed.toInputFaces[origin] : MR::FaceId{};
    MR::VertMap inputToResultVerts( healed.fromInputVerts.size() );
    for ( MR::VertId v( 0 ); v < healed.fromInputVerts.size(); ++v )
        if ( const MR::VertId healedVert = healed.fromInputVerts[v];
             healedVert && healedVert < maps.old2newVerts.size() )
            inputToResultVerts[v] = maps.old2newVerts[healedVert];
    maps.old2newVerts = std::move( inputToResultVerts );
    maps.old2newEdges = {}; // the heal renumbered them, and no edge of the input is followed through it
}

void reportHealed(
    const MR::Mesh& input, HealedInput& healed, const MeshHealedCallback& onHealed, MR::BooleanResultMapper* mapper,
    const MR::BooleanResultMapper::MapObject object )
{
    mapFilledFaces( input, healed );
    if ( onHealed )
        onHealed( input, healed.mesh, healed.toInputFaces );
    else if ( mapper )
        mapToInput( mapper->maps[int( object )], healed );
}

std::string describeBooleanInput(
    const MR::Mesh& mesh, const MR::FaceBitSet& badContourFaces, const MR::FaceBitSet& facesCutByOtherInput )
{
    size_t selfCollidingFaceCount = 0;
    size_t selfCollidingFaceOnContourCount = 0;
    if ( const auto selfCollidingFaces = MR::findSelfCollidingTrianglesBS( MR::MeshPart{ mesh } ) )
    {
        selfCollidingFaceCount = selfCollidingFaces->count();
        selfCollidingFaceOnContourCount = ( *selfCollidingFaces & facesCutByOtherInput ).count();
    }
    return fmt::format(
        "{} faces, {} components, {} holes, {} self-colliding faces ({} on the contour with the other input), {} bad "
        "contour faces",
        mesh.topology.numValidFaces(), MR::MeshComponents::getAllComponentsMap( MR::MeshPart{ mesh } ).second,
        mesh.topology.findNumHoles(), selfCollidingFaceCount, selfCollidingFaceOnContourCount,
        badContourFaces.count() );
}

// With SI_DEBUG_FOLDER set, both inputs are dumped there with their bad contour faces selected
// With SI_DEBUG_FOLDER set, both inputs are dumped there, B in the space of A, with the given faces selected
void dumpInputs(
    const MR::Mesh& meshA, const MR::Mesh& meshB, const MR::AffineXf3f* rigidB2A, const std::string& postfix,
    const MR::FaceBitSet& selectedA, const MR::FaceBitSet& selectedB )
{
    if ( !GeometryDumper::dumpFolderDefined() )
        return;
    GEOMETRY_DUMPER( true );
    MR::Mesh meshBInSpaceOfA = meshB;
    if ( rigidB2A )
        meshBInSpaceOfA.transform( *rigidB2A );
    DUMP_MESH_WITH_SELECTION( meshA, postfix, &selectedA );
    DUMP_MESH_WITH_SELECTION( meshBInSpaceOfA, postfix, &selectedB );
}

void reportBooleanFailure(
    const MR::Mesh& meshA, const MR::Mesh& meshB, const MR::BooleanResult& booleanResult,
    const MR::AffineXf3f* rigidB2A, const int attempt )
{
    static std::atomic_int failureCounter = 0;
    const int failureIndex = ++failureCounter;

    const auto [facesOfACutByB, facesOfBCutByA] =
        MR::findCollidingTriangleBitsets( MR::MeshPart{ meshA }, MR::MeshPart{ meshB }, rigidB2A );
    Logs::warn(
        "Boolean failure #{}, attempt {}: mesh A: {}; mesh B: {}", failureIndex, attempt,
        describeBooleanInput( meshA, booleanResult.meshABadContourFaces, facesOfACutByB ),
        describeBooleanInput( meshB, booleanResult.meshBBadContourFaces, facesOfBCutByA ) );
    dumpInputs(
        meshA, meshB, rigidB2A, fmt::format( "failure{:03}_attempt{}", failureIndex, attempt ),
        booleanResult.meshABadContourFaces, booleanResult.meshBBadContourFaces );
}

void reportHealingFaces(
    const MR::Mesh& meshA, const MR::Mesh& meshB, const BooleanProblemFaces& foundFaces, const MR::AffineXf3f* rigidB2A,
    const std::string_view what, const std::string_view dumpName, const int attempt )
{
    if ( foundFaces.problemA.none() && foundFaces.problemB.none() )
    {
        Logs::debug( "dentalBooleanWithMeshHealing: no {}", what );
        return;
    }
    static std::atomic_int reportCounter = 0;
    Logs::info(
        "dentalBooleanWithMeshHealing: {} faces of A and {} of B: {}", foundFaces.problemA.count(),
        foundFaces.problemB.count(), what );
    dumpInputs(
        meshA, meshB, rigidB2A, fmt::format( "{}{:03}_attempt{}", dumpName, ++reportCounter, attempt ),
        foundFaces.problemA, foundFaces.problemB );
}

// Last-chance fallback for dentalBooleanWithMeshHealing: for a failed Union op, try to produce a
// valid result via fakeBooleanAsAddPart. Returns the original failed `booleanResult` if the fallback
// is disabled, not applicable (non-Union), or itself fails.
// IMPORTANT: this receives the ORIGINAL meshA/meshB, not the in-loop healed copies. Failed heal
// iterations can leave the working copies with missing pieces (delete + fillHole around the problem
// region), and feeding that into the fallback would lose those pieces forever.
MR::BooleanResult tryFakeBooleanFallback(
    MR::BooleanResult booleanResult, const MR::Mesh& meshA, const MR::Mesh& meshB, MR::BooleanOperation operation,
    const MR::AffineXf3f* rigidB2A, MR::BooleanResultMapper* mapper, const DentalBooleanWithMeshHealingParams& params )
{
    if ( !params.useFakeBooleanAsAddPartOnFailure )
        return booleanResult;
    if ( operation != MR::BooleanOperation::Union )
        return booleanResult;

    Logs::warn(
        "dentalBooleanWithMeshHealing: falling back to fakeBooleanAsAddPart after Union failure. Original error: {}",
        booleanResult.errorString );

    auto fakeRes = fakeBooleanAsAddPart( meshA, meshB, rigidB2A, mapper );
    if ( !fakeRes )
    {
        Logs::error( "fakeBooleanAsAddPart fallback failed: {}", fakeRes.error() );
        return booleanResult;
    }

    booleanResult.mesh = std::move( *fakeRes );
    booleanResult.errorString.clear();
    return booleanResult;
}

} // namespace

MR::BooleanResult dentalBooleanWithMeshHealing(
    const MR::Mesh& meshA, const MR::Mesh& meshB, MR::BooleanOperation operation,
    const MR::AffineXf3f* rigidB2A /*= nullptr*/, MR::BooleanResultMapper* mapper /*= nullptr*/,
    MR::ProgressCallback cb /*= {}*/, const DentalBooleanWithMeshHealingParams& paramsIn /*= {}*/,
    DentalBooleanWithMeshHealingDebugInfo* debugInfo /*= nullptr*/, const MeshHealedCallback& onMeshAHealed /*= {}*/,
    const MeshHealedCallback& onMeshBHealed /*= {}*/, const MR::FaceBitSet* keptFacesOfA /*= nullptr*/ )
{
    MR::BooleanResult booleanResult;

    // If either input already has multiple connected components (typically because a prior
    // fakeBooleanAsAddPart fallback in this pipeline welded on a separate piece), the default
    // heal policy `keepOnlyLargestComponent = true` would wipe every non-largest component on
    // heal — effectively deleting the previously-appended teeth/fillers as a side effect of
    // any future heal iteration. Detect multi-component input and disable the flag locally.
    DentalBooleanWithMeshHealingParams params = paramsIn;
    {
        const int numCompA = MR::MeshComponents::getAllComponentsMap( meshA ).second;
        const int numCompB = MR::MeshComponents::getAllComponentsMap( meshB ).second;
        if ( ( numCompA > 1 || numCompB > 1 ) && params.meshHealing.cutAndFillParams.keepOnlyLargestComponent )
        {
            Logs::warn(
                "dentalBooleanWithMeshHealing: input has multiple components (A={}, B={}); "
                "overriding meshHealing.keepOnlyLargestComponent=false to preserve all components during heal; only small "
                "pieces a cut separates from a component are dropped.",
                numCompA, numCompB );
            params.meshHealing.cutAndFillParams.keepOnlyLargestComponent = false;
        }
    }

    // Work on copies only.
    // Original input meshes must stay unchanged if healing fails — and so that the fake-boolean
    // fallback below can start from the ORIGINAL inputs, not from meshes already mutilated by
    // partial heal attempts.
    std::optional<HealedInput> healedA;
    std::optional<HealedInput> healedB;
    // a cover is united with what it heals: subtracted, B would cut deeper than it was made to
    MeshHealingParams healingOfB = params.meshHealing;
    if ( operation == MR::BooleanOperation::DifferenceAB )
        healingOfB.method = MeshHealingMethod::CutAndFill;

    for ( int healingIter = 0;; ++healingIter )
    {
        if ( debugInfo )
            ++debugInfo->numBooleanCalls;

        const MR::Mesh& currentA = healedA ? healedA->mesh : meshA;
        const MR::Mesh& currentB = healedB ? healedB->mesh : meshB;
        booleanResult = MR::boolean( currentA, currentB, operation, rigidB2A, mapper, cb );
        if ( booleanResult.valid() )
        {
            Logs::debug( "MR::boolean succeeded after {} healing iteration(s)", healingIter );
            if ( healedA )
                reportHealed( meshA, *healedA, onMeshAHealed, mapper, MR::BooleanResultMapper::MapObject::A );
            if ( healedB )
                reportHealed( meshB, *healedB, onMeshBHealed, mapper, MR::BooleanResultMapper::MapObject::B );
            return booleanResult;
        }
        if ( booleanResult.errorString == MR::stringOperationCanceled() )
            return booleanResult;

        Logs::warn( "MR::boolean failed at attempt {} with error: {}", healingIter + 1, booleanResult.errorString );
        reportBooleanFailure( currentA, currentB, booleanResult, rigidB2A, healingIter + 1 );

        if ( healingIter >= params.maxHealingIterations )
        {
            Logs::error(
                "dentalBooleanWithMeshHealing failed after {} boolean attempt(s) and {} healing iteration(s). Last error: {}",
                healingIter + 1, healingIter, booleanResult.errorString );
            break;
        }

        BooleanProblemFaces problemFaces =
            getBooleanProblemFaces( currentA, currentB, booleanResult, rigidB2A, params.includeSelfIntersections, cb );
        // "Cannot separate mesh B": a vertex of one input sits in a pocket of the other turned inside out, off every
        // contour
        if ( problemFaces.problemA.none() && problemFaces.problemB.none() && params.insideOutPocketRadius > 0.f )
        {
            problemFaces = getInsideOutPocketFaces( currentA, currentB, rigidB2A, params.insideOutPocketRadius );
            Logs::info(
                "dentalBooleanWithMeshHealing: no problem on the contours, {} faces of A and {} of B around inside-out "
                "pockets",
                problemFaces.problemA.count(), problemFaces.problemB.count() );
        }
        // a fold of one input lying against the other, off every contour, can keep the boolean from telling the sides
        if ( problemFaces.problemA.none() && problemFaces.problemB.none() && params.nearSelfIntersectionDistance > 0.f )
        {
            problemFaces =
                getSelfIntersectionsNearOtherInput( currentA, currentB, rigidB2A, params.nearSelfIntersectionDistance );
            reportHealingFaces(
                currentA, currentB, problemFaces, rigidB2A,
                fmt::format(
                    "self-intersecting faces within {:.2f} mm of the other input",
                    params.nearSelfIntersectionDistance ),
                "nearSelfIntersections", healingIter + 1 );
        }
        // a few sliver or folded faces barely touching the other input cut a tiny closed contour of their own
        if ( problemFaces.problemA.none() && problemFaces.problemB.none() && params.smallContourExtent > 0.f )
        {
            problemFaces = getFacesAlongSmallContours( currentA, currentB, rigidB2A, params.smallContourExtent );
            reportHealingFaces(
                currentA, currentB, problemFaces, rigidB2A,
                fmt::format(
                    "faces along closed intersection contours less than {:.2f} mm across", params.smallContourExtent ),
                "smallContours", healingIter + 1 );
        }

        const bool hasProblemA = problemFaces.problemA.any();
        const bool hasProblemB = problemFaces.problemB.any();

        if ( params.stopIfNoProblemsDetected && !hasProblemA && !hasProblemB )
        {
            Logs::error(
                "MR::boolean failed, but no healable problem faces were detected on either mesh. Aborting after {} healing iteration(s). Last error: {}",
                healingIter, booleanResult.errorString );
            break;
        }

        MeshHealingIterationInfo iterationInfo;
        iterationInfo.problemA = problemFaces.problemA;
        iterationInfo.problemB = problemFaces.problemB;

        const int extraExpandHops = healingIter * params.expandHopsStep;

        if ( hasProblemA )
        {
            const auto appliedExpandHops = heal(
                healedA, meshA, problemFaces.problemA, healingOfIteration( params.meshHealing, healingIter ),
                extraExpandHops, keptFacesOfA );
            iterationInfo.healedA = appliedExpandHops.has_value();
            iterationInfo.appliedExpandHopsA = appliedExpandHops.value_or( 0 );
        }

        if ( hasProblemB )
        {
            const auto appliedExpandHops = heal(
                healedB, meshB, problemFaces.problemB, healingOfIteration( healingOfB, healingIter ), extraExpandHops,
                nullptr );
            iterationInfo.healedB = appliedExpandHops.has_value();
            iterationInfo.appliedExpandHopsB = appliedExpandHops.value_or( 0 );
        }

        if ( debugInfo )
        {
            ++debugInfo->numHealingIterations;
            debugInfo->iterations.push_back( std::move( iterationInfo ) );
        }

        Logs::info(
            "Healing iteration {}. Problems detected: meshA={}, meshB={}. Applied expand: meshA={}, meshB={}",
            healingIter + 1, hasProblemA, hasProblemB, iterationInfo.appliedExpandHopsA,
            iterationInfo.appliedExpandHopsB );

        if ( !iterationInfo.healedA && !iterationInfo.healedB )
        {
            Logs::error(
                "MR::boolean failed, problem faces were detected, but no healing was applied on either mesh. Aborting. Last error: {}",
                booleanResult.errorString );
            break;
        }
    }

    return tryFakeBooleanFallback( std::move( booleanResult ), meshA, meshB, operation, rigidB2A, mapper, params );
}

MR::Expected<MR::Mesh> fakeBooleanAsAddPart(
    const MR::Mesh& meshA, const MR::Mesh& meshB, const MR::AffineXf3f* rigidB2A /*= nullptr*/,
    MR::BooleanResultMapper* mapper /*= nullptr*/ )
{
    MR::Mesh result = meshA;

    // Append meshB (optionally transformed) at the tail of result's face list as a separate
    // connected component. addMesh guarantees new faces/verts land strictly at the tail.
    MR::FaceMap fromBToResult;
    MR::VertMap vertsFromBToResult;
    MR::WholeEdgeMap edgesFromBToResult;
    if ( rigidB2A )
    {
        MR::Mesh meshBTransformed = meshB;
        meshBTransformed.transform( *rigidB2A );
        result.addMesh( meshBTransformed, &fromBToResult, &vertsFromBToResult, &edgesFromBToResult );
    }
    else
    {
        result.addMesh( meshB, &fromBToResult, &vertsFromBToResult, &edgesFromBToResult );
    }

    if ( mapper )
    {
        const size_t resultFaceCount = result.topology.faceSize();

        auto& mapsA = mapper->maps[(int)MR::BooleanResultMapper::MapObject::A];
        mapsA = {};
        mapsA.cut2origin.resize( resultFaceCount );
        mapsA.cut2newFaces.resize( resultFaceCount );
        for ( const MR::FaceId f : meshA.topology.getValidFaces() )
        {
            mapsA.cut2origin[f] = f;
            mapsA.cut2newFaces[f] = f;
        }
        mapsA.old2newVerts.resize( meshA.topology.vertSize() );
        for ( const MR::VertId v : meshA.topology.getValidVerts() )
            mapsA.old2newVerts[v] = v;
        mapsA.old2newEdges.resize( meshA.topology.undirectedEdgeSize() );
        for ( const MR::UndirectedEdgeId ue : meshA.topology.findNotLoneUndirectedEdges() )
            mapsA.old2newEdges[ue] = MR::EdgeId( ue );

        auto& mapsB = mapper->maps[(int)MR::BooleanResultMapper::MapObject::B];
        mapsB = {};
        mapsB.old2newVerts = std::move( vertsFromBToResult );
        mapsB.old2newEdges = std::move( edgesFromBToResult );

        mapsB.cut2origin.resize( resultFaceCount );
        mapsB.cut2newFaces.resize( resultFaceCount );

        const size_t bSize = meshB.topology.faceSize();
        for ( MR::FaceId srcB( 0 ); int( srcB ) < int( bSize ); ++srcB )
        {
            if ( !meshB.topology.hasFace( srcB ) )
                continue;
            if ( size_t( srcB ) >= fromBToResult.size() )
                continue;
            const MR::FaceId dst = fromBToResult[srcB];
            if ( !dst.valid() )
                continue;
            mapsB.cut2origin[dst] = srcB;
            mapsB.cut2newFaces[dst] = dst;
        }
    }

    const auto [_, numComps] = MR::MeshComponents::getAllComponentsMap( result );
    Logs::info(
        "fakeBooleanAsAddPart: appended B. A valid faces: {}, B valid faces: {}, "
        "result valid faces: {}, result components: {}",
        meshA.topology.getValidFaces().count(), meshB.topology.getValidFaces().count(),
        result.topology.getValidFaces().count(), numComps );

    return result;
}

} // namespace DentalBoolean
