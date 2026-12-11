#include "DentalMeshGeometryUtils.h"

#include "Utils/Logs.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRDirMax.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRRegionBoundary.h"

namespace DentalGeometryUtils
{

MR::Vector3f findMostBuccalToothPoint(
    const MR::Mesh& toothMesh, const MR::FaceBitSet& crownPart, const MR::Vector3f& occlusal,
    const MR::Vector3f& buccal )
{
    MR::Vector3f apicalBuccalDirection = ( buccal - occlusal ).normalized();
    MR::Vector3f c;
    int num = 0;
    for ( const auto t : crownPart )
    {
        auto p = toothMesh.triCenter( t );
        auto n = toothMesh.normal( t );
        if ( MR::dot( n, buccal ) > 0.f && MR::dot( n, apicalBuccalDirection ) > 0.f )
        {
            c += p;
            num++;
        }
    }
    c /= float( num );
    if ( auto projRes = toothMesh.projectPoint( c ) )
    {
        c = projRes.proj.point;
    }
    return c;
};

} // namespace DentalGeometryUtils
