#pragma once
#include "exports.h"

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MRBooleanOperation.h"
#include "MRMesh/MRFaceFace.h"
#include "MRMesh/MRMesh.h"

namespace BitSetUtils
{

// FaceBitSets must have enough size to perform set operation.
GEOMETRY_API void convertFaceFaceToFaceBitSets(
    const std::vector<MR::FaceFace>& facePairs, MR::FaceBitSet* bitSetA, MR::FaceBitSet* bitSetB );

GEOMETRY_API MR::UndirectedEdgeBitSet getUndirectedEdgeBitSet( const MR::EdgeBitSet& ebs );

GEOMETRY_API MR::EdgeBitSet getEdgeBitSet( const MR::UndirectedEdgeBitSet& uebs );

GEOMETRY_API MR::VertId getAnyRegionVertex( const MR::Mesh& mesh, const MR::FaceBitSet& region );

template <typename BS>
concept HasMapForBitSet =
    requires( BS& bs, const MR::BooleanResultMapper& mapper, MR::BooleanResultMapper::MapObject mapObjType ) {
        { mapper.map( bs, mapObjType ) } -> std::convertible_to<BS>;
    };

template <typename BS>
inline void updateBitSetAfterBoolean(
    BS& bs, const MR::BooleanResultMapper& mapper, const MR::BooleanResultMapper::MapObject mapObjType )
{
    static_assert( HasMapForBitSet<BS>, "No MR::BooleanResultMapper::map() method for such a bitset type." );

    if ( bs.any() )
        bs = mapper.map( bs, mapObjType );
}

template <typename... BS>
inline void updateBitSetsAfterBoolean(
    const MR::BooleanResultMapper& mapper, MR::BooleanResultMapper::MapObject mapObjectType, BS&... bss )
{
    ( updateBitSetAfterBoolean( bss, mapper, mapObjectType ), ... );
}

template <typename Lambda, typename... BS>
inline void updateBitSetsWithLambda( Lambda&& lambda, BS&... bss )
{
    ( lambda( bss ), ... );
}

} // namespace BitSetUtils
