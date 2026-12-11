#include "ZeroStageTopology.h"

#include "MRMesh/MRConstants.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshFixer.h"
#include "MRMesh/MRRingIterator.h"

#include <array>

namespace
{

enum class Region : uint8_t
{
    Scan,
    Collar,
    Patch,
    Interproximal,
    Wall,
    Bottom,
    Count
};

constexpr std::array<const char*, size_t( Region::Count )> cRegionNames{ "scan",          "collar", "patch",
                                                                         "interproximal", "wall",   "bottom" };

std::vector<Region> labelFaces( const MR::MeshTopology& topology, const DataModel::RealGingivaMarkup& markup )
{
    std::vector<Region> regions( topology.faceSize(), Region::Scan );
    const DataModel::GingivaRegions& exportRegions = markup.exportRegions;
    for ( const MR::FaceId f : topology.getValidFaces() )
    {
        if ( MR::contains( exportRegions.interproximal, f ) )
            regions[f] = Region::Interproximal;
        else if ( MR::contains( exportRegions.wall, f ) )
            regions[f] = Region::Wall;
        else if ( MR::contains( exportRegions.bottom, f ) )
            regions[f] = Region::Bottom;
        else if ( MR::contains( markup.deformable, f ) )
            regions[f] = Region::Collar;
    }
    for ( const auto patch : markup.underTooth )
        for ( const MR::FaceId f : *patch& topology.getValidFaces() )
            regions[f] = Region::Patch;
    return regions;
}

std::string nameRegions( const Region oneRegion, const Region otherRegion )
{
    if ( oneRegion == otherRegion )
        return cRegionNames[size_t( oneRegion )];
    const auto [first, second] = std::minmax( oneRegion, otherRegion );
    return fmt::format( "{}/{}", cRegionNames[size_t( first )], cRegionNames[size_t( second )] );
}

std::string nameVertRegions( const MR::MeshTopology& topology, const std::vector<Region>& regions, const MR::VertId v )
{
    std::optional<Region> firstRegion;
    std::optional<Region> otherRegion;
    for ( const MR::EdgeId e : MR::orgRing( topology, v ) )
    {
        const MR::FaceId f = topology.left( e );
        if ( !f )
            continue;
        if ( !firstRegion )
            firstRegion = regions[f];
        else if ( regions[f] != *firstRegion && !otherRegion )
            otherRegion = regions[f];
    }
    if ( !firstRegion )
        return "lone";
    return nameRegions( *firstRegion, otherRegion.value_or( *firstRegion ) );
}

void countCrossings(
    const MR::Mesh& mesh, const std::vector<Region>& regions, RealGingiva::ZeroStageTopology& topology )
{
    const auto pairs = MR::findSelfCollidingTriangles( mesh );
    if ( !pairs )
        return;
    MR::FaceBitSet crossingFaces;
    for ( const MR::FaceFace& pair : *pairs )
    {
        ++topology.crossingPairsByRegions[nameRegions( regions[pair.aFace], regions[pair.bFace] )];
        crossingFaces.autoResizeSet( pair.aFace );
        crossingFaces.autoResizeSet( pair.bFace );
    }
    topology.selfIntersectingFaceCount = crossingFaces.count();
}

void countSpikes(
    const MR::Mesh& mesh, const std::vector<Region>& regions, const float minSpikeSumAngleDeg,
    RealGingiva::ZeroStageTopology& topology )
{
    const auto spikeTips = mesh.findSpikeVertices( minSpikeSumAngleDeg * MR::PI_F / 180.f );
    if ( !spikeTips )
        return;
    for ( const MR::VertId v : *spikeTips )
        ++topology.spikeTipsByRegion[nameVertRegions( mesh.topology, regions, v )];
}

// the base meets the wall at a sharp angle by design wherever the wall leans in
bool isWallMeetingBottom( const Region oneRegion, const Region otherRegion )
{
    return ( oneRegion == Region::Wall && otherRegion == Region::Bottom ) ||
        ( oneRegion == Region::Bottom && otherRegion == Region::Wall );
}

void countFoldedEdges(
    const MR::Mesh& mesh, const std::vector<Region>& regions, RealGingiva::ZeroStageTopology& topology )
{
    for ( MR::UndirectedEdgeId ue( 0 ); ue < mesh.topology.undirectedEdgeSize(); ++ue )
    {
        const MR::FaceId left = mesh.topology.left( ue );
        const MR::FaceId right = mesh.topology.right( ue );
        if ( !left || !right || isWallMeetingBottom( regions[left], regions[right] ) )
            continue;
        if ( mesh.dihedralAngleCos( ue ) < RealGingiva::cFoldedEdgeAngleCos )
            ++topology.foldedEdgesByRegion[nameRegions( regions[left], regions[right] )];
    }
}

size_t sumCounts( const std::map<std::string, size_t>& counts )
{
    size_t sum = 0;
    for ( const auto& [name, count] : counts )
        sum += count;
    return sum;
}

std::string describeCounts( const std::map<std::string, size_t>& counts )
{
    if ( counts.empty() )
        return "none";
    std::string description = fmt::format( "{} (", sumCounts( counts ) );
    for ( const auto& [name, count] : counts )
        description += fmt::format( "{}{} {}", description.back() == '(' ? "" : ", ", count, name );
    return description + ")";
}

} // namespace

namespace RealGingiva
{

bool ZeroStageTopology::hasProblems() const
{
    return holeCount > 0 || componentCount > 1 || degenerateFaceCount > 0 || selfIntersectingFaceCount > 0 ||
        !spikeTipsByRegion.empty() || !foldedEdgesByRegion.empty();
}

ZeroStageTopology inspectZeroStageTopology(
    const MR::Mesh& mesh, const DataModel::RealGingivaMarkup& markup, const float minSpikeSumAngleDeg )
{
    ZeroStageTopology topology;
    topology.holeCount = int( mesh.topology.findNumHoles() );
    topology.componentCount = MR::MeshComponents::getNumComponents( mesh );
    if ( const auto degenerateFaces = MR::findDegenerateFaces( mesh, RealGingiva::cDegenerateAspectRatio ) )
        topology.degenerateFaceCount = degenerateFaces->count();
    const std::vector<Region> regions = labelFaces( mesh.topology, markup );
    countCrossings( mesh, regions, topology );
    countSpikes( mesh, regions, minSpikeSumAngleDeg, topology );
    countFoldedEdges( mesh, regions, topology );
    return topology;
}

std::string describeZeroStageTopology( const ZeroStageTopology& topology )
{
    return fmt::format(
        "{} holes, {} components, {} faces thinner than 1:{:.0f}; self-intersecting faces {}, crossing pairs {}; "
        "spike tips {}; edges folded sharper than {:.0f} degrees {}",
        topology.holeCount, topology.componentCount, topology.degenerateFaceCount, cDegenerateAspectRatio,
        topology.selfIntersectingFaceCount, describeCounts( topology.crossingPairsByRegions ),
        describeCounts( topology.spikeTipsByRegion ), cFoldedEdgeAngleDeg,
        describeCounts( topology.foldedEdgesByRegion ) );
}

void logZeroStageTopology(
    const MR::Mesh& mesh, const DataModel::RealGingivaMarkup& markup, const float minSpikeSumAngleDeg )
{
    const ZeroStageTopology topology = inspectZeroStageTopology( mesh, markup, minSpikeSumAngleDeg );
    if ( topology.hasProblems() )
        Logs::warn( "Zero stage gingiva topology: {}", describeZeroStageTopology( topology ) );
    else
        Logs::info( "Zero stage gingiva topology: no problems found" );
}

} // namespace RealGingiva
