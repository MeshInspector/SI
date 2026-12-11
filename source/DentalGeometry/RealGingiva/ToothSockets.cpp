#include "ToothSockets.h"

#include "CrownPatches.h"
#include "ZeroStageBuilder.h"

#include "Geometry/DisplacementSmoother.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRMeshRelax.h"
#include "MRMesh/MRParallelFor.h"
#include "MRMesh/MRPositionVertsSmoothly.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRSurfaceDistance.h"

#include <algorithm>
#include <cfloat>

namespace
{

struct ToothDistances
{
    ToothID tooth;
    MR::VertScalars distances; // FLT_MAX beyond the radius
};

MR::VertScalars computeRingDistances(
    const MR::Mesh& zeroStageMesh, const MR::FaceBitSet& patch, const float radius, const MR::VertBitSet& collarVerts )
{
    const MR::MeshTopology& topology = zeroStageMesh.topology;
    const MR::VertBitSet ringVerts = MR::getIncidentVerts( topology, patch ) - MR::getInnerVerts( topology, patch );
    return MR::computeSurfaceDistances( zeroStageMesh, ringVerts, radius, &collarVerts );
}

// by the sum over the corners, so that the faces across a papilla go to one side or the other and none is left between
std::optional<size_t> findNearestTooth(
    const std::vector<ToothDistances>& toothDistances, const MR::ThreeVertIds& faceVerts, const float radius )
{
    std::optional<size_t> nearestTooth;
    float nearestCornerDistanceSum = FLT_MAX;
    for ( size_t i = 0; i < toothDistances.size(); ++i )
    {
        const MR::VertScalars& distances = toothDistances[i].distances;
        const float farthestCorner =
            std::max( { distances[faceVerts[0]], distances[faceVerts[1]], distances[faceVerts[2]] } );
        if ( farthestCorner > radius )
            continue;
        const float cornerDistanceSum = distances[faceVerts[0]] + distances[faceVerts[1]] + distances[faceVerts[2]];
        if ( cornerDistanceSum < nearestCornerDistanceSum )
        {
            nearestCornerDistanceSum = cornerDistanceSum;
            nearestTooth = i;
        }
    }
    return nearestTooth;
}

// every face goes to the socket of the nearest tooth whose distances reach all its corners, or to none
void claimNearestFaces(
    const MR::MeshTopology& topology, const MR::FaceBitSet& faces, const std::vector<ToothDistances>& toothDistances,
    const float radius, DentalContainer<MR::FaceBitSet>& sockets )
{
    MR::Vector<int, MR::FaceId> nearestTeeth( topology.faceSize(), -1 );
    MR::BitSetParallelFor(
        faces,
        [&]( const MR::FaceId f )
        {
            if ( const auto nearestTooth = findNearestTooth( toothDistances, topology.getTriVerts( f ), radius ) )
                nearestTeeth[f] = int( *nearestTooth );
        } );
    for ( const MR::FaceId f : faces )
    {
        if ( nearestTeeth[f] >= 0 )
            sockets[toothDistances[nearestTeeth[f]].tooth].autoResizeSet( f );
    }
}

float smoothstep( const float fraction )
{
    const float clamped = std::clamp( fraction, 0.f, 1.f );
    return clamped * clamped * ( 3.f - 2.f * clamped );
}

} // namespace

namespace RealGingiva
{

DentalContainer<MR::FaceBitSet> computeToothSockets(
    const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup, const float radius )
{
    const MR::MeshTopology& topology = zeroStageMesh.topology;
    DentalContainer<MR::FaceBitSet> sockets;
    std::vector<ToothDistances> ringDistances;
    for ( const auto patch : markup.underTooth )
    {
        if ( patch->none() )
            continue;
        sockets[patch.id()] = *patch;
        ringDistances.push_back( { patch.id(), {} } );
    }
    if ( ringDistances.empty() || radius <= 0.f )
        return sockets;

    const MR::FaceBitSet collarFaces = markup.deformable - unionOfPatches( markup.underTooth );
    // over the collar alone: a path across a neighbour's patch would hand the collar beyond it to that neighbour
    const MR::VertBitSet collarVerts = MR::getIncidentVerts( topology, collarFaces );
    MR::ParallelFor(
        ringDistances,
        [&]( const size_t i )
        {
            ringDistances[i].distances =
                computeRingDistances( zeroStageMesh, markup.underTooth[ringDistances[i].tooth], radius, collarVerts );
        } );

    claimNearestFaces( topology, collarFaces, ringDistances, radius, sockets );
    return sockets;
}

DentalContainer<MR::FaceBitSet> findToothSockets(
    const MR::Mesh& zeroStageMesh, const DataModel::RealGingivaMarkup& markup )
{
    // a build that knew no sockets drops them when it saves the case, and the markup alone gives them back
    if ( !markup.toothSockets.empty() || markup.underTooth.empty() )
        return markup.toothSockets;
    return computeToothSockets( zeroStageMesh, markup, loadZeroStageParams().socketRadius );
}

DentalContainer<MR::FaceBitSet> extendSocketsOntoWall(
    const MR::Mesh& zeroStageMesh, DentalContainer<MR::FaceBitSet> sockets, const MR::FaceBitSet& wallFaces,
    const float reach )
{
    const MR::MeshTopology& topology = zeroStageMesh.topology;
    const MR::VertBitSet wallVerts = MR::getIncidentVerts( topology, wallFaces );
    std::vector<ToothDistances> cutLineDistances;
    for ( const auto socket : sockets )
        cutLineDistances.push_back( { socket.id(), {} } );
    if ( cutLineDistances.empty() || reach <= 0.f || wallFaces.none() )
        return sockets;

    // over the wall alone, as the sockets are measured over the collar alone
    MR::ParallelFor(
        cutLineDistances,
        [&]( const size_t i )
        {
            const MR::FaceBitSet& socket = sockets[cutLineDistances[i].tooth];
            const MR::VertBitSet cutLineVerts = MR::getIncidentVerts( topology, socket ) & wallVerts;
            cutLineDistances[i].distances = cutLineVerts.any()
                ? MR::computeSurfaceDistances( zeroStageMesh, cutLineVerts, reach, &wallVerts )
                : MR::VertScalars( topology.vertSize(), FLT_MAX );
        } );
    claimNearestFaces( topology, wallFaces, cutLineDistances, reach, sockets );
    return sockets;
}

SocketSmoother::SocketSmoother(
    const MR::Mesh& zeroStageMesh, std::shared_ptr<const MR::MeshTopology> topology, const MR::FaceBitSet& socketFaces,
    const SocketSmoothingParams& params )
  : topology_( std::move( topology ) ), freeVerts_( MR::getInnerVerts( *topology_, socketFaces ) ),
    relaxIterations_( params.relaxIterations )
{
    if ( freeVerts_.none() )
        return;
    // held at the rim alone: a smooth rim would carry the papilla that stays over the socket
    membrane_ = std::make_unique<GeometryUtils::DisplacementSmoother>( topology_, freeVerts_ );
    originPoints_.resize( zeroStageMesh.points.size() );

    const MR::VertBitSet socketVerts = MR::getIncidentVerts( *topology_, socketFaces );
    const MR::VertScalars keptDistances = params.blendWidth > 0.f
        ? MR::computeSurfaceDistances( zeroStageMesh, socketVerts - freeVerts_, params.blendWidth, &socketVerts )
        : MR::VertScalars{};
    blendWeights_.resize( zeroStageMesh.points.size(), 1.f );
    if ( !keptDistances.empty() )
        for ( const MR::VertId v : freeVerts_ )
            blendWeights_[v] = smoothstep( keptDistances[v] / params.blendWidth );
}

SocketSmoother::~SocketSmoother() = default;

void SocketSmoother::apply( MR::VertCoords& points ) const
{
    if ( !membrane_ )
        return;
    MR::VertCoords smoothedPoints = points;
    membrane_->apply( originPoints_, smoothedPoints );
    if ( relaxIterations_ > 0 )
    {
        MR::MeshRelaxParams relaxParams;
        relaxParams.iterations = relaxIterations_;
        relaxParams.region = &freeVerts_;
        MR::relax( *topology_, smoothedPoints, relaxParams );
    }
    MR::BitSetParallelFor(
        freeVerts_, [&]( const MR::VertId v ) { points[v] += blendWeights_[v] * ( smoothedPoints[v] - points[v] ); } );
}

} // namespace RealGingiva
