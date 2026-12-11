#include "MeshRepair.h"

#include "Utils/Logs.h"

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MRBox.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRFixSelfIntersections.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRMeshFixer.h"
#include "MRMesh/MRProgressCallback.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRStringConvert.h"
#include "MRMesh/MRTunnelDetector.h"

#include <algorithm>

namespace
{

constexpr float cSmallComponentAreaPercent = 0.2f;
constexpr float cDisorientationCoverRatio = 0.5f;
constexpr float cTunnelLengthPerTolerance = 10.0f; // loop of this length surrounds handle about 3 * tolerance thick
constexpr float cDegenerateAspectRatio = 1e3f;
constexpr float cShortEdgePerTolerance = 1e-2f;

float sMinComponentArea( const MR::Mesh& mesh )
{
    return cSmallComponentAreaPercent * float( mesh.area() ) * 1e-2f;
}

MR::Expected<MR::FaceBitSet> sLargeComponents(
    const MR::Mesh& mesh, const MR::ProgressCallback& progress, const float from, const float to, int* outNumSmall )
{
    const auto [componentsMap, numComponents] = MR::MeshComponents::getAllComponentsMap( mesh );
    if ( !MR::reportProgress( progress, from ) )
        return MR::unexpectedOperationCanceled();
    const float minArea = sMinComponentArea( mesh );
    if ( !MR::reportProgress( progress, to ) )
        return MR::unexpectedOperationCanceled();
    auto [largeComponents, numLarge] =
        MR::MeshComponents::getLargeByAreaRegions( mesh, componentsMap, numComponents, minArea );
    if ( outNumSmall )
        *outNumSmall = numComponents - numLarge;
    return std::move( largeComponents );
}

MR::Expected<MR::FaceBitSet> sDisorientedComponents(
    const MR::Mesh& mesh, const MR::MeshComponents::FaceIncidence incidence, const MR::ProgressCallback& progress,
    const float expandTo, int* outNumComponents )
{
    MR::FindDisorientationParams params;
    params.cb = MR::subprogress( progress, 0.0f, 0.5f );
    const auto disoriented = MR::findDisorientedFaces( mesh, params );
    if ( !disoriented )
        return MR::unexpected( disoriented.error() );

    MR::MeshComponents::ExpandToComponentsParams expandParams;
    expandParams.incidence = incidence;
    expandParams.coverRatio = cDisorientationCoverRatio;
    expandParams.cb = MR::subprogress( progress, 0.5f, expandTo );
    expandParams.optOutNumComponents = outNumComponents;
    return MR::MeshComponents::expandToComponents( mesh, *disoriented, expandParams );
}

MR::Expected<MR::FaceBitSet> sTunnelFaces(
    const MR::Mesh& mesh, const float tolerance, const MR::ProgressCallback& progress )
{
    MR::DetectTunnelSettings settings;
    settings.maxTunnelLength = cTunnelLengthPerTolerance * tolerance;
    settings.buildCoLoops = true;
    settings.filterEquivalentCoLoops = false;
    settings.progress = progress;
    return MR::detectTunnelFaces( mesh, settings );
}

} // namespace

namespace MeshRepair
{

MR::Expected<int> countSmallComponents( const MR::Mesh& mesh, const MR::ProgressCallback& progress )
{
    if ( !MR::reportProgress( progress, 0.0f ) )
        return MR::unexpectedOperationCanceled();
    int numSmall = 0;
    const auto large = sLargeComponents( mesh, progress, 0.4f, 0.5f, &numSmall );
    if ( !large )
        return MR::unexpected( large.error() );
    if ( !MR::reportProgress( progress, 1.0f ) )
        return MR::unexpectedOperationCanceled();
    return numSmall;
}

MR::Expected<void> removeSmallComponents( MR::Mesh& mesh, const MR::ProgressCallback& progress )
{
    if ( !MR::reportProgress( progress, 0.0f ) )
        return MR::unexpectedOperationCanceled();
    const auto large = sLargeComponents( mesh, progress, 0.35f, 0.4f, nullptr );
    if ( !large )
        return MR::unexpected( large.error() );
    if ( !MR::reportProgress( progress, 0.75f ) )
        return MR::unexpectedOperationCanceled();

    mesh.topology.deleteFaces( mesh.topology.getValidFaces() - *large );
    mesh.invalidateCaches();

    if ( !MR::reportProgress( progress, 1.0f ) )
        return MR::unexpectedOperationCanceled();
    return {};
}

MR::Expected<int> countSmallHoles( const MR::Mesh& mesh, const MR::ProgressCallback& progress )
{
    const float maxPerimeter = MR::roundToPrecision( mesh.computeBoundingBox().diagonal() / 3.0f, 3 );
    const auto holes = MR::findRightBoundary( mesh.topology );
    if ( !MR::reportProgress( progress, 0.8f ) )
        return MR::unexpectedOperationCanceled();
    const auto numSmall = std::count_if(
        holes.begin(), holes.end(),
        [&]( const MR::EdgeLoop& hole )
        {
            float length = 0.0f;
            for ( const MR::EdgeId e : hole )
                length += mesh.edgeLength( e );
            return length <= maxPerimeter;
        } );
    if ( !MR::reportProgress( progress, 1.0f ) )
        return MR::unexpectedOperationCanceled();
    return int( numSmall );
}

MR::Expected<int> countDisorientedComponents( const MR::Mesh& mesh, const MR::ProgressCallback& progress )
{
    int numComponents = 0;
    // counted per edge, fixed per vertex: components joined by vertex count apart, fixed together
    const auto components = sDisorientedComponents( mesh, MR::MeshComponents::PerEdge, progress, 1.0f, &numComponents );
    if ( !components )
        return MR::unexpected( components.error() );
    return numComponents;
}

MR::Expected<void> fixDisorientations( MR::Mesh& mesh, const MR::ProgressCallback& progress )
{
    const auto components = sDisorientedComponents( mesh, MR::MeshComponents::PerVertex, progress, 0.95f, nullptr );
    if ( !components )
        return MR::unexpected( components.error() );

    const auto edges = MR::getIncidentEdges( mesh.topology, *components );
    mesh.topology.flipOrientation( &edges );
    mesh.invalidateCaches( false );

    if ( !MR::reportProgress( progress, 1.0f ) )
        return MR::unexpectedOperationCanceled();
    return {};
}

MR::Expected<int> countSmallTunnelFaces(
    const MR::Mesh& mesh, const float tolerance, const MR::ProgressCallback& progress )
{
    const auto faces = sTunnelFaces( mesh, tolerance, progress );
    if ( !faces )
        return MR::unexpected( faces.error() );
    return int( faces->count() );
}

MR::Expected<void> fillSmallTunnels( MR::Mesh& mesh, const float tolerance, const MR::ProgressCallback& progress )
{
    if ( !MR::reportProgress( progress, 0.0f ) )
        return MR::unexpectedOperationCanceled();
    const auto tunnelFaces = sTunnelFaces( mesh, tolerance, MR::subprogress( progress, 0.0f, 0.2f ) );
    if ( !tunnelFaces )
        return MR::unexpected( tunnelFaces.error() );
    if ( !MR::reportProgress( progress, 0.2f ) )
        return MR::unexpectedOperationCanceled();

    const auto& topology = mesh.topology;
    auto fixFaces = *tunnelFaces;
    MR::expand( topology, fixFaces );
    mesh.topology.deleteFaces( *tunnelFaces );
    mesh.invalidateCaches();

    const auto newHoles = topology.findHoleRepresentiveEdges();
    const MR::FillHoleParams params;
    const auto fillProgress = MR::subprogress( progress, 0.2f, 1.0f );
    for ( size_t i = 0; i < newHoles.size(); ++i )
    {
        const auto border = newHoles[i];
        const auto leftFace = topology.left( border );
        const auto rightFace = topology.right( border );
        if ( ( leftFace.valid() && fixFaces.test( leftFace ) ) || ( rightFace.valid() && fixFaces.test( rightFace ) ) )
            MR::fillHole( mesh, border, params );
        if ( !MR::reportProgress( fillProgress, ( i + 1.f ) / newHoles.size() ) )
            return MR::unexpectedOperationCanceled();
    }
    return {};
}

MR::Expected<int> countSelfIntersectingFaces( const MR::Mesh& mesh, const MR::ProgressCallback& progress )
{
    const auto faces = MR::SelfIntersections::getFaces( mesh, true, progress );
    if ( !faces )
        return MR::unexpected( faces.error() );
    return int( faces->count() );
}

MR::Expected<void> fixSelfIntersections(
    MR::Mesh& mesh, const RepairTry repairTry, const MR::ProgressCallback& progress )
{
    if ( mesh.topology.numValidFaces() == 0 )
        return {}; // emptied by previous fixes
    MR::ProgressCallback cb = progress;
    if ( repairTry.first )
    {
        MR::SelfIntersections::Settings booleanSettings;
        booleanSettings.method = MR::SelfIntersections::Settings::Method::SelfBoolean;
        booleanSettings.perComponent = true;
        booleanSettings.callback = MR::subprogress( cb, 0.0f, 0.5f );
        const auto res = MR::SelfIntersections::fix( mesh, booleanSettings );
        if ( !res )
        {
            if ( res.error() == MR::stringOperationCanceled() )
                return res;
            // mesh unchanged, Cut And Fill below still runs
            Logs::warn( "Initial Self-Boolean failed: {}", res.error() );
        }
        cb = MR::subprogress( cb, 0.5f, 1.0f );
    }
    MR::SelfIntersections::Settings settings;
    settings.touchIsIntersection = true;
    settings.method = MR::SelfIntersections::Settings::Method::CutAndFill;
    settings.relaxIterations = 2;
    settings.maxExpand = 1;
    settings.mimicPatch = false;
    settings.callback = cb;
    return MR::SelfIntersections::fix( mesh, settings );
}

MR::Expected<int> countDegenerateFaces( const MR::Mesh& mesh, const MR::ProgressCallback& progress )
{
    const auto faces = MR::findDegenerateFaces( mesh, cDegenerateAspectRatio, progress );
    if ( !faces )
        return MR::unexpected( faces.error() );
    return int( faces->count() );
}

MR::Expected<int> countMultipleEdges( const MR::Mesh& mesh, const MR::ProgressCallback& progress )
{
    const auto edges = MR::findMultipleEdges( mesh.topology, progress );
    if ( !edges )
        return MR::unexpected( edges.error() );
    return int( edges->size() );
}

MR::Expected<int> countShortEdges( const MR::Mesh& mesh, const float tolerance, const MR::ProgressCallback& progress )
{
    const auto edges = MR::findShortEdges( mesh, cShortEdgePerTolerance * tolerance, progress );
    if ( !edges )
        return MR::unexpected( edges.error() );
    return int( edges->count() );
}

MR::Expected<void> fixDegeneracies(
    MR::Mesh& mesh, const float tolerance, const RepairTry repairTry, const MR::ProgressCallback& progress )
{
    if ( !MR::reportProgress( progress, 0.0f ) )
        return MR::unexpectedOperationCanceled();
    MR::fixMultipleEdges( mesh );
    if ( !MR::reportProgress( progress, 0.1f ) )
        return MR::unexpectedOperationCanceled();

    const float shortEdge = cShortEdgePerTolerance * tolerance;
    MR::FixMeshDegeneraciesParams params;
    params.maxDeviation = 10 * shortEdge;
    params.tinyEdgeLength = shortEdge;
    params.criticalTriAspectRatio = cDegenerateAspectRatio;
    params.mode =
        repairTry.last ? MR::FixMeshDegeneraciesParams::Mode::RemeshPatch : MR::FixMeshDegeneraciesParams::Mode::Remesh;
    params.mimicPatch = false;
    params.cb = MR::subprogress( progress, 0.1f, 1.0f );
    return MR::fixMeshDegeneracies( mesh, params );
}

} // namespace MeshRepair
