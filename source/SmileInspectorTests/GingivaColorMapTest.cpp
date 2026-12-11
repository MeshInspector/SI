#include "DentalGeometry/ColorizeGum.h"

#include "DataModel/DentalBitset.h"
#include "DataModel/DentalContainer.h"
#include "DataModel/Tooth.h"
#include "DataModel/ToothId.h"

#include "MRMesh/MRCube.h"
#include "MRMesh/MRMesh.h"

#include <gtest/gtest.h>

namespace
{

const DentalBitset cTeethIds = DentalBitset::fromFdiVector( { 11, 12, 13, 14 } );
constexpr float cToothSpacing = 8.f;

std::shared_ptr<DataModel::Tooth> makeCubeTooth( const ToothID id )
{
    MR::Mesh mesh = MR::makeCube( MR::Vector3f::diagonal( 4.f ), MR::Vector3f::diagonal( -2.f ) );
    auto tooth = std::make_shared<DataModel::Tooth>();
    tooth->setToothID( id );
    tooth->setMesh( std::make_shared<MR::Mesh>( std::move( mesh ) ) );
    return tooth;
}

// the teeth in a row along x, one every cToothSpacing
DentalContainer<MR::AffineXf3f> makeRowXfs()
{
    DentalContainer<MR::AffineXf3f> toothXfs;
    float toothX = 0.f;
    for ( const ToothID id : cTeethIds )
    {
        toothXfs[id] = MR::AffineXf3f::translation( { toothX, 0.f, 0.f } );
        toothX += cToothSpacing;
    }
    return toothXfs;
}

// a flat gingiva under the row of teeth, wide enough for every tooth's reach
MR::VertCoords makeGumPoints()
{
    MR::VertCoords gumPoints;
    for ( float x = -12.f; x <= 50.f; x += 0.5f )
        for ( float y = -10.f; y <= 10.f; y += 0.5f )
            gumPoints.push_back( { x, y, -3.f } );
    return gumPoints;
}

} // namespace

TEST( SmileInspectorTests_GingivaColorMap, RecolouringWhatMovedMatchesAFullRecolouring )
{
    DentalContainer<std::shared_ptr<DataModel::Tooth>> teeth;
    for ( const ToothID id : cTeethIds )
        teeth[id] = makeCubeTooth( id );
    const MR::VertCoords gumPoints = makeGumPoints();
    const MR::VertBitSet gumVerts( gumPoints.size(), true );
    const ColorGumParams params;

    const DentalContainer<MR::AffineXf3f> xfsBefore = makeRowXfs();
    // the first tooth jumps past the far end of the row, beside a tooth that is not its neighbour
    const ToothID movedTooth = ToothID::fromFdi( 11 );
    DentalContainer<MR::AffineXf3f> xfsAfter = xfsBefore;
    xfsAfter[movedTooth] = MR::AffineXf3f::translation( { 4.f * cToothSpacing - 1.f, 0.f, 0.f } );

    const auto colorsBefore =
        getColorMap( gumPoints, gumVerts, JawType::Upper, teeth, xfsBefore, teeth.index(), {}, params );
    const auto colorsAfter =
        getColorMap( gumPoints, gumVerts, JawType::Upper, teeth, xfsAfter, teeth.index(), {}, params );
    ASSERT_NE( colorsBefore, colorsAfter );

    DentalBitset movedTeeth;
    movedTeeth.insert( movedTooth );
    const auto recolouredWhatMoved = getColorMap(
        gumPoints, gumVerts, JawType::Upper, teeth, xfsAfter, movedTeeth, colorsBefore, params, &xfsBefore );
    EXPECT_EQ( recolouredWhatMoved, colorsAfter );

    // without where the tooth stood before, the gingiva it left keeps the colour of a tooth nearby
    const auto recolouredAroundNewPlaceOnly =
        getColorMap( gumPoints, gumVerts, JawType::Upper, teeth, xfsAfter, movedTeeth, colorsBefore, params );
    EXPECT_NE( recolouredAroundNewPlaceOnly, colorsAfter );
}
