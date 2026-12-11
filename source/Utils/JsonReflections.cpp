#include "JsonReflections.h"

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MRColor.h"

#include <boost/dynamic_bitset/dynamic_bitset.hpp>

namespace MR
{

std::pair<std::size_t, std::string> adl_toSerializableFormat( std::nullptr_t, const BitSet& object )
{
    boost::dynamic_bitset<BitSet::block_type> bitset;
    bitset.resize( object.size() );
    from_block_range( object.bits().begin(), object.bits().end(), bitset );

    return adl_toSerializableFormat( MLHelpers::JsonReflection::FlagsParam<MLHelpers::JsonReflection::none>{}, bitset );
}

void adl_fromSerializableFormat( std::nullptr_t, BitSet& object, const std::pair<std::size_t, std::string>& proxy )
{
    boost::dynamic_bitset<BitSet::block_type> bitset;
    adl_fromSerializableFormat(
        MLHelpers::JsonReflection::FlagsParam<MLHelpers::JsonReflection::none>{}, bitset, proxy );

    BitSet::Blocks bitsetBlocks;
    bitsetBlocks.reserve( bitset.num_blocks() );
    to_block_range( bitset, std::back_inserter( bitsetBlocks ) );

    object = BitSet::fromBlocks( std::move( bitsetBlocks ) );
}

std::vector<uint8_t> adl_toSerializableFormat( std::nullptr_t, const MR::Color& object )
{
    std::vector<uint8_t> rgba;
    rgba.push_back( object.r );
    rgba.push_back( object.g );
    rgba.push_back( object.b );
    if ( object.a != 255 )
        rgba.push_back( object.a );
    return rgba;
}

void adl_fromSerializableFormat( std::nullptr_t, MR::Color& object, const std::vector<uint8_t>& proxy )
{
    object = MR::Color{};
    if ( proxy.size() >= 3 )
    {
        object.r = proxy[0];
        object.g = proxy[1];
        object.b = proxy[2];
    }
    if ( proxy.size() == 4 )
        object.a = proxy[3];
}

} // namespace MR
