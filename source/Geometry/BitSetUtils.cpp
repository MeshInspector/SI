#include "BitSetUtils.h"

namespace BitSetUtils
{

void convertFaceFaceToFaceBitSets(
    const std::vector<MR::FaceFace>& facePairs, MR::FaceBitSet* bitSetA, MR::FaceBitSet* bitSetB )
{
    for ( const auto& facePair : facePairs )
    {
        if ( bitSetA )
            bitSetA->set( facePair.aFace, true );
        if ( bitSetB )
            bitSetB->set( facePair.bFace, true );
    }
}

// EK: methods need some optimizations
MR::UndirectedEdgeBitSet getUndirectedEdgeBitSet( const MR::EdgeBitSet& ebs )
{
    MR::UndirectedEdgeBitSet uebs;
    for ( const MR::EdgeId e : ebs )
        uebs.autoResizeSet( e.undirected() );
    return uebs;
}

MR::EdgeBitSet getEdgeBitSet( const MR::UndirectedEdgeBitSet& uebs )
{
    MR::EdgeBitSet ebs;
    for ( const MR::UndirectedEdgeId ue : uebs )
    {
        const MR::EdgeId e{ ue };
        ebs.autoResizeSet( e );
        ebs.autoResizeSet( e.sym() );
    }
    return ebs;
}

MR::VertId getAnyRegionVertex( const MR::Mesh& mesh, const MR::FaceBitSet& region )
{
    const MR::FaceId f = region.find_first();
    if ( !f )
        return {};

    MR::VertId verts[3];
    mesh.topology.getTriVerts( f, verts );
    return verts[0];
}

} // namespace BitSetUtils
