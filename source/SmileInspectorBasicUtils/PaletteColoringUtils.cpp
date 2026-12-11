#include "PaletteColoringUtils.h"

#include "MRMesh/MRColor.h"
#include "MRPch/MRFmt.h"
#include "MRViewer/MRPalette.h"

namespace PaletteColoringUtils
{

std::shared_ptr<MR::Palette> initPalette(
    const MR::Color& lowValueColor, const MR::Color& topValueColor, float limit, const int discretizationLevel )
{
    std::vector<MR::Color> paletteColors( discretizationLevel );
    std::vector<MR::Palette::Label> paletteLabels( discretizationLevel );
    for ( int idx = 0; idx < discretizationLevel; ++idx )
    {
        const float idxF = float( idx ) / float( discretizationLevel );
        const MR::Color color = lowValueColor * ( 1.f - idxF ) + topValueColor * idxF;
        paletteColors[idx] = color; // *0.5f + MR::Color::white() * 0.5f;
        paletteLabels[idx] = MR::Palette::Label( idxF, fmt::format( "{:.2f}", ( idxF - 0.5f ) * 2.f * limit ) );
    }
    std::shared_ptr<MR::Palette> palette = std::make_shared<MR::Palette>( paletteColors );
    palette->setCustomLabels( paletteLabels );

    return palette;
}

} // namespace PaletteColoringUtils
