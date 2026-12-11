#include "Geometry/MLSegmentation/MLAutoSegmentation.h"

#include "MRMesh/MRDistanceMap.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMatrix3.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRMeshTriPoint.h"

#include <algorithm>

namespace Geometry::MLSegmentation
{

std::vector<MR::FaceBitSet> computePartRegions(
    const MR::Mesh& scan, const std::vector<MR::Mesh>& parts, int closeHops )
{
    const size_t faceSize = scan.topology.faceSize();

    constexpr float maxDistSq = 1.f; // 1 mm, squared

    std::vector<MR::FaceBitSet> cores( parts.size(), MR::FaceBitSet( faceSize ) );
    for ( size_t k = 0; k < parts.size(); ++k )
        for ( const MR::VertId v : parts[k].topology.getValidVerts() )
        {
            const auto proj = MR::findProjection( parts[k].points[v], scan, maxDistSq );
            if ( proj.valid() )
                cores[k].set( proj.proj.face );
        }

    std::vector<MR::FaceBitSet> regions( parts.size(), MR::FaceBitSet( faceSize ) );
    MR::FaceBitSet assigned( faceSize );

    const auto assign = [&]( const MR::FaceBitSet& faces, MR::FaceBitSet& region )
    {
        for ( const MR::FaceId f : faces )
            if ( !assigned.test( f ) )
            {
                region.set( f );
                assigned.set( f );
            }
    };

    for ( size_t k = 0; k < parts.size(); ++k )
        assign( cores[k], regions[k] );
    for ( size_t k = 0; k < parts.size(); ++k )
    {
        MR::FaceBitSet filled = cores[k];
        MR::expand( scan.topology, filled, closeHops );
        MR::shrink( scan.topology, filled, closeHops );
        assign( filled, regions[k] );
    }

    return regions;
}

MR::MeshToDistanceMapParams makeOcclusalProjection(
    const MR::Mesh& mesh, const MR::Vector3f& viewDir, const MR::Vector3f& up, const MR::Vector2i& resolution )
{
    const MR::Vector3f z = viewDir.normalized();
    const MR::Vector3f y = ( up - MR::dot( up, z ) * z ).normalized();
    const MR::Vector3f x = MR::cross( y, z );

    const MR::Matrix3f rotation( x, y, z );
    return MR::MeshToDistanceMapParams( rotation, resolution, mesh );
}

ProjectedScan projectScanOcclusal( const MR::Mesh& mesh, const MR::MeshToDistanceMapParams& params )
{
    std::vector<MR::MeshTriPoint> samples;
    const MR::DistanceMap distanceMap = MR::computeDistanceMap( mesh, params, {}, &samples );

    ProjectedScan out;
    out.heightMap = MR::convertDistanceMapToImage( distanceMap );

    const size_t pixelCount = size_t( params.resolution.x ) * params.resolution.y;
    out.pixelFaces.resize( pixelCount );
    for ( size_t i = 0; i < pixelCount; ++i )
    {
        if ( !distanceMap.isValid( i ) )
            continue;
        const MR::FaceId f = mesh.topology.left( samples[i].e );
        if ( f )
            out.pixelFaces[MR::PixelId( int( i ) )] = f;
    }
    return out;
}

std::vector<MR::FaceBitSet> decodeLabelsToRegions(
    const MR::Mesh& mesh, const MR::Vector<MR::FaceId, MR::PixelId>& pixelFaces, const MR::Image& labels,
    const std::function<int( MR::Color )>& classify, int classCount )
{
    std::vector<MR::FaceBitSet> regions( classCount, MR::FaceBitSet( mesh.topology.faceSize() ) );
    MR::FaceBitSet assigned( mesh.topology.faceSize() );

    const size_t pixelCount = std::min( pixelFaces.size(), labels.pixels.size() );
    for ( size_t i = 0; i < pixelCount; ++i )
    {
        const MR::FaceId f = pixelFaces[MR::PixelId( int( i ) )];
        if ( !f || assigned.test( f ) )
            continue;
        const int cls = classify( labels.pixels[i] );
        if ( cls < 1 || cls > classCount )
            continue;
        regions[cls - 1].set( f );
        assigned.set( f );
    }

    return regions;
}

} // namespace Geometry::MLSegmentation
