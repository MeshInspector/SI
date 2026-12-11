#include "Geometry/MLSegmentation/MLSegmentationLearningUtils.h"

#include <algorithm>

namespace Geometry::MLSegmentation::Learning
{

MR::Image renderLabelImage(
    const MR::Vector<MR::FaceId, MR::PixelId>& pixelFaces, const std::vector<MR::FaceBitSet>& regions,
    const std::vector<MR::Color>& regionColors, const MR::Vector2i& resolution, MR::Color background )
{
    std::vector<MR::Color> pixels( size_t( resolution.x ) * resolution.y, background );

    if ( !regions.empty() )
    {
        MR::Vector<MR::Color, MR::FaceId> faceColors;
        faceColors.resize( regions.front().size(), background );
        for ( size_t k = 0; k < regions.size(); ++k )
        {
            const MR::Color color = k < regionColors.size() ? regionColors[k] : background;
            for ( const MR::FaceId f : regions[k] )
                faceColors[f] = color;
        }

        const size_t pixelCount = std::min( pixels.size(), pixelFaces.size() );
        for ( size_t i = 0; i < pixelCount; ++i )
        {
            const MR::FaceId f = pixelFaces[MR::PixelId( int( i ) )];
            if ( f && f < faceColors.endId() )
                pixels[i] = faceColors[f];
        }
    }

    return MR::Image{ std::move( pixels ), resolution };
}

} // namespace Geometry::MLSegmentation::Learning
