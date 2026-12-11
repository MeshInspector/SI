#include "ContourUtils.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRVector3.h"

namespace ContourUtils
{

void relaxContour( MR::Contour3f& contour, const int influence /*= 1*/ )
{
    contour = getRelaxedContour( contour, influence );
}

MR::Contour3f getRelaxedContour( const MR::Contour3f& contour, const int influence /*= 1*/ )
{
    const size_t contourSize = contour.size();

    MR::Contour3f relaxedContour;
    relaxedContour.reserve( contourSize );

    for ( size_t i = 0; i < contourSize; ++i )
    {
        MR::Vector3f relaxedPoint = contour[i];

        for ( size_t j = 1; j <= influence; ++j )
        {
            const size_t prevId = ( contourSize + i - j ) % contourSize;
            const size_t nextId = ( contourSize + i + j ) % contourSize;
            relaxedPoint += ( contour[prevId] + contour[nextId] );
        }

        relaxedPoint /= float( 2 * influence + 1 );
        relaxedContour.emplace_back( std::move( relaxedPoint ) );
    }

    return relaxedContour;
}

void projectContourOnMesh( MR::Contour3f& contour, const MR::Mesh& mesh )
{
    for ( MR::Vector3f& pt : contour )
        if ( auto projRes = mesh.projectPoint( pt ) )
            pt = projRes.proj.point;
}

MR::Contour3f edgePathToContour( const MR::Mesh& mesh, const MR::EdgePath& edgePath )
{
    MR::Contour3f contour;
    contour.reserve( edgePath.size() );
    for ( const MR::EdgeId e : edgePath )
        contour.emplace_back( mesh.orgPnt( e ) );

    return contour;
}

MR::Vector3f getCenterFromPoints( const MR::Contour3f& contour )
{
    MR::Vector3f c;
    if ( !contour.empty() )
    {
        for ( auto& p : contour )
        {
            c += p;
        }

        c *= 1.f / contour.size();
    }

    return c;
}

MR::Vector3f getClosedContourCenter( const MR::Contour3f& contour )
{
    const bool repeatsFirst = contour.size() > 1 && contour.front() == contour.back();
    const size_t pointCount = repeatsFirst ? contour.size() - 1 : contour.size();
    if ( pointCount == 0 )
        return {};
    MR::Vector3f sum;
    for ( size_t i = 0; i < pointCount; ++i )
        sum += contour[i];
    return sum / float( pointCount );
}

} // namespace ContourUtils
