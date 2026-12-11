#include "VectorUtils.h"

namespace VectorUtils
{

MR::Vector3f alongComponentOfTo( const MR::Vector3f& of, const MR::Vector3f& to )
{
    const float lengthSqTo = to.lengthSq();
    if ( lengthSqTo <= 100.f * std::numeric_limits<float>::min() )
        return {};

    return ( MR::dot( of, to ) / lengthSqTo ) * to;
}

MR::Vector3f normalComponentOfTo( const MR::Vector3f& of, const MR::Vector3f& to )
{
    return of - alongComponentOfTo( of, to );
}

std::pair<size_t, MR::Vector3f> getTopPoint( const std::vector<MR::Vector3f>& pts, const MR::Vector3f& dir )
{
    MR::Vector3f topPt;

    size_t topId = SIZE_MAX;
    float maxDot = -FLT_MAX;
    for ( size_t i = 0; i < pts.size(); ++i )
    {
        const MR::Vector3f& pt = pts[i];
        if ( const float dot = MR::dot( pt, dir ); dot > maxDot )
        {
            maxDot = dot;
            topId = i;
            topPt = pt;
        }
    }

    return { topId, topPt };
}

} // namespace VectorUtils
