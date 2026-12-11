#include "NightguardGenerator.h"

#include "Geometry/MeshGeometryUtils.h"
// #pragma optimize( "", off )

namespace Geometry
{

namespace Nightguard
{
GEOMETRY_API EstimatePlaneOtput EstimatePlane( const EstimatePlaneInput& input )
{
    auto& low = *input.lowerJawScan;
    auto& upp = *input.upperJawScan;

    MR::FaceBitSet lowerFbs( low.topology.getValidFaces().size() );
    for ( const auto& unit : input.lowerUnits )
    {
        if ( unit.crownPart.count() )
        {
            lowerFbs |= unit.crownPart;
        }
    }
    MR::FaceBitSet upperFbs( upp.topology.getValidFaces().size() );
    for ( const auto& unit : input.upperUnits )
    {
        if ( unit.crownPart.count() )
        {
            upperFbs |= unit.crownPart;
        }
    }

    const auto lowerTop = GeometryUtils::getTopPoint( input.occlusalDirection, { low, &lowerFbs } );
    auto uppOcclusal = input.upperXfToLower.inverse().A * ( -input.occlusalDirection );
    const auto upperTop = GeometryUtils::getTopPoint( uppOcclusal, { upp, &upperFbs } );

    float originVal = MR::dot( input.origin, input.occlusalDirection );

    float lowerTopShift = MR::dot( lowerTop, input.occlusalDirection );
    float upperTopShift = MR::dot( upperTop, input.occlusalDirection );

    upperTopShift = lowerTopShift + 2.f * input.thickness - upperTopShift;

    auto planepos = lowerTopShift + input.thickness - originVal;
    return { planepos, upperTopShift };
}

} // namespace Nightguard
} // namespace Geometry
