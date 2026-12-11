#include "DentalGeometry/GingivaBase.h"

#include <gtest/gtest.h>

namespace
{

const std::vector<GingivaBase::RingLayout> cLayouts = []
{
    std::vector<GingivaBase::RingLayout> layouts;
    for ( const int toothCount : { 2, 5, 14 } )
        for ( const MR::Vector2i marginGridResolution : { MR::Vector2i( 6, 6 ), MR::Vector2i( 4, 9 ) } )
            for ( const int gapResolution : { 3, 6 } )
                layouts.push_back(
                    { .toothCount = toothCount,
                      .marginGridResolution = marginGridResolution,
                      .teethGapGridXResolution = gapResolution } );
    // jaw-corner sides of two slices each, nothing between their corners
    layouts.push_back(
        { .toothCount = 2, .marginGridResolution = MR::Vector2i( 2, 2 ), .teethGapGridXResolution = 3 } );
    return layouts;
}();

} // namespace

// getGridPointsFromContour lays the four sides one after another, each sharing its first point with the side before
TEST( SmileInspectorTests_GingivaBase, SidesOfTheRingCloseItWhereTheGridPutsThem )
{
    for ( const GingivaBase::RingLayout& layout : cLayouts )
    {
        const int sideSize = layout.marginGridResolution.y;
        EXPECT_EQ( layout.backStart(), ( layout.numFrontVerts() - 1 ) + ( sideSize - 1 ) );
        const int leftSideStart = layout.backStart() + layout.numFrontVerts() - 1;
        EXPECT_EQ( leftSideStart + sideSize - 1, layout.ringSize() ) << layout.toothCount << " teeth";
    }
}

// the back side runs right to left, so its slice k lies behind the front slice numFrontVerts - 1 - k
TEST( SmileInspectorTests_GingivaBase, BackSlicesAreMarkedAsTheFrontSlicesInFrontOfThem )
{
    for ( const GingivaBase::RingLayout& layout : cLayouts )
    {
        const int frontSize = layout.numFrontVerts();
        const int backStartOnTheGrid = ( frontSize - 1 ) + ( layout.marginGridResolution.y - 1 );
        for ( int frontIdx = 0; frontIdx < frontSize; ++frontIdx )
            ASSERT_EQ(
                layout.isMarginSlice( frontIdx ),
                layout.isMarginSlice( backStartOnTheGrid + frontSize - 1 - frontIdx ) )
                << layout.toothCount << " teeth, front slice " << frontIdx;
    }
}

TEST( SmileInspectorTests_GingivaBase, GapSlicesEaseTheProfileTowardsTheStraightWay )
{
    const GingivaBase::ProfileRatios marginProfile{
        .firstDepthRatio = 0.1f, .firstOffsetRatio = 0.2f, .secondDepthRatio = 0.5f, .secondOffsetRatio = 0.3f };

    const GingivaBase::ProfileRatios marginSlice = GingivaBase::profileOfSlice( marginProfile, 0.f, true );
    EXPECT_EQ( marginSlice.firstOffsetRatio, marginProfile.firstOffsetRatio );
    EXPECT_EQ( marginSlice.secondDepthRatio, marginProfile.secondDepthRatio );

    const GingivaBase::ProfileRatios straightGap = GingivaBase::profileOfSlice( marginProfile, 0.f, false );
    EXPECT_FLOAT_EQ( straightGap.firstDepthRatio, 1.f / 3.f );
    EXPECT_EQ( straightGap.firstOffsetRatio, 0.f );
    EXPECT_FLOAT_EQ( straightGap.secondDepthRatio, 2.f / 3.f );
    EXPECT_EQ( straightGap.secondOffsetRatio, 0.f );

    const GingivaBase::ProfileRatios halfwayGap = GingivaBase::profileOfSlice( marginProfile, 0.5f, false );
    EXPECT_FLOAT_EQ( halfwayGap.firstOffsetRatio, 0.1f );
    EXPECT_FLOAT_EQ( halfwayGap.secondDepthRatio, ( 2.f / 3.f + 0.5f ) / 2.f );
}

TEST( SmileInspectorTests_GingivaBase, ProfileControlsBulgeOutwardsByTheirShareOfTheHeight )
{
    const GingivaBase::ProfileRatios profile{
        .firstDepthRatio = 0.25f, .firstOffsetRatio = 0.1f, .secondDepthRatio = 0.75f, .secondOffsetRatio = 0.2f };
    const auto [firstControl, secondControl] = GingivaBase::makeProfileControls(
        MR::Vector3f( 0.f, 0.f, 0.f ), MR::Vector3f( 0.f, 0.f, -8.f ), MR::Vector3f( 1.f, 0.f, 0.f ), profile );

    EXPECT_NEAR( firstControl.z, -2.f, 1e-6f );
    EXPECT_NEAR( firstControl.x, 0.8f, 1e-6f );
    EXPECT_NEAR( secondControl.z, -6.f, 1e-6f );
    EXPECT_NEAR( secondControl.x, 1.6f, 1e-6f );
}
