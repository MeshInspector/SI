#include "DentalGeometry/GingivaBase.h"
#include "DentalGeometry/RealGingiva/BaseRing.h"

#include "MRMesh/MRConstants.h"

#include <gtest/gtest.h>

namespace
{

constexpr int cArchToothCount = 7;
constexpr float cBaseLevel = -10.f;
const std::array<int, cArchToothCount> cArchFdis{ 13, 12, 11, 21, 22, 23, 24 };

// Seven teeth along a parabolic arch in the plane z = 0, left to right seen from +z, the front towards +y.
DataModel::BaseRingLayout makeArchLayout()
{
    DataModel::BaseRingLayout layout;
    for ( int toothIdx = 0; toothIdx < cArchToothCount; ++toothIdx )
    {
        const float centerX = -21.f + 7.f * float( toothIdx );
        layout.teethAlongArch.push_back( ToothID::fromFdi( cArchFdis[toothIdx] ) );
        layout.zeroStageToothCenters.emplace_back( centerX, -0.04f * centerX * centerX, 0.f );
    }
    layout.occlusalDir = MR::Vector3f::plusZ();
    layout.occlusalShift = cBaseLevel;
    layout.width = 4.f;
    layout.marginGridResolution = MR::Vector2i( 6, 6 );
    layout.teethGapGridXResolution = 6;
    const GingivaBase::RingLayout ringLayout{
        .toothCount = cArchToothCount,
        .marginGridResolution = layout.marginGridResolution,
        .teethGapGridXResolution = layout.teethGapGridXResolution };
    // evenly spaced, so the base ring is too: it takes nothing else from its top
    const int ringSize = ringLayout.ringSize();
    for ( int slice = 0; slice < ringSize; ++slice )
    {
        const float angle = 2.f * MR::PI_F * float( slice ) / float( ringSize );
        layout.ringTopPoints.emplace_back( 30.f * std::cos( angle ), 30.f * std::sin( angle ), 0.f );
    }
    return layout;
}

DentalContainer<MR::AffineXf3f> makeToothXfs( const MR::AffineXf3f& xf )
{
    DentalContainer<MR::AffineXf3f> toothXfs;
    for ( const int fdi : cArchFdis )
        toothXfs[ToothID::fromFdi( fdi )] = xf;
    return toothXfs;
}

float findBackmostY( const std::vector<MR::Vector3f>& ring )
{
    float backmostY = FLT_MAX;
    for ( const MR::Vector3f& slicePoint : ring )
        backmostY = std::min( backmostY, slicePoint.y );
    return backmostY;
}

float findBackmostBaseY( const float lingualShift, const float terminalTaperedShift )
{
    DataModel::BaseRingLayout layout = makeArchLayout();
    layout.lingualShift = lingualShift;
    layout.terminalTaperedShift = terminalTaperedShift;
    const auto unmovedXfs = makeToothXfs( {} );
    return findBackmostY( RealGingiva::layOutBaseRing( layout, unmovedXfs, unmovedXfs ) );
}

void expectRingMovedBy(
    const std::vector<MR::Vector3f>& movedRing, const std::vector<MR::Vector3f>& ring, const MR::Vector3f& move,
    const float tolerance )
{
    ASSERT_EQ( movedRing.size(), ring.size() );
    for ( size_t slice = 0; slice < ring.size(); ++slice )
        EXPECT_NEAR( ( movedRing[slice] - ring[slice] - move ).length(), 0.f, tolerance ) << "slice " << slice;
}

} // namespace

TEST( SmileInspectorTests_RealGingivaBaseRing, ToothLeftWhereItWasLaysTheZeroStageRingOutExactly )
{
    const DataModel::BaseRingLayout layout = makeArchLayout();
    const auto unmovedXfs = makeToothXfs( {} );
    const std::vector<MR::Vector3f> ring = RealGingiva::layOutBaseRing( layout, unmovedXfs, unmovedXfs );
    ASSERT_EQ( ring.size(), layout.ringTopPoints.size() );
    for ( const MR::Vector3f& slicePoint : ring )
        EXPECT_NEAR( slicePoint.z, cBaseLevel, 1e-5f );

    // a transform whose inverse rounds: carried there and back a centre would land a little off itself
    const auto zeroStageXfs = makeToothXfs(
        MR::AffineXf3f(
            MR::Matrix3f::rotation( MR::Vector3f( 0.3f, 0.7f, 0.2f ).normalized(), 0.37f ),
            MR::Vector3f( 0.3f, -1.1f, 2.7f ) ) );
    EXPECT_EQ( RealGingiva::layOutBaseRing( layout, zeroStageXfs, zeroStageXfs ), ring );
}

TEST( SmileInspectorTests_RealGingivaBaseRing, RingGoesAcrossItsPlaneWithTheTeethMovedTogether )
{
    const DataModel::BaseRingLayout layout = makeArchLayout();
    const auto unmovedXfs = makeToothXfs( {} );
    const std::vector<MR::Vector3f> ring = RealGingiva::layOutBaseRing( layout, unmovedXfs, unmovedXfs );

    const std::vector<MR::Vector3f> movedRing = RealGingiva::layOutBaseRing(
        layout, unmovedXfs, makeToothXfs( MR::AffineXf3f::translation( { 3.f, 1.f, 2.f } ) ) );
    expectRingMovedBy( movedRing, ring, { 3.f, 1.f, 0.f }, 1e-3f );
}

TEST( SmileInspectorTests_RealGingivaBaseRing, MissingToothKeepsItsSlicesAndGoesWithItsNeighbours )
{
    const DataModel::BaseRingLayout layout = makeArchLayout();
    const auto unmovedXfs = makeToothXfs( {} );
    const std::vector<MR::Vector3f> ring = RealGingiva::layOutBaseRing( layout, unmovedXfs, unmovedXfs );
    const MR::Vector3f move( 2.f, -1.f, 0.f );

    // a terminal tooth has a neighbour on one side only, and goes with that one
    for ( const size_t missingIdx : { size_t( 3 ), size_t( 0 ), size_t( cArchToothCount - 1 ) } )
    {
        SCOPED_TRACE( missingIdx );
        DentalContainer<MR::AffineXf3f> stageXfs = makeToothXfs( MR::AffineXf3f::translation( move ) );
        stageXfs.remove( layout.teethAlongArch[missingIdx] );
        expectRingMovedBy( RealGingiva::layOutBaseRing( layout, unmovedXfs, stageXfs ), ring, move, 1e-3f );
    }

    // between two neighbours it stands where the mean of their moves puts it
    DentalContainer<MR::AffineXf3f> stageXfs = unmovedXfs;
    stageXfs[layout.teethAlongArch[2]] = MR::AffineXf3f::translation( { 2.f, 0.f, 0.f } );
    DentalContainer<MR::AffineXf3f> meanMovedXfs = stageXfs;
    stageXfs.remove( layout.teethAlongArch[3] );
    meanMovedXfs[layout.teethAlongArch[3]] = MR::AffineXf3f::translation( { 1.f, 0.f, 0.f } );
    expectRingMovedBy(
        RealGingiva::layOutBaseRing( layout, unmovedXfs, stageXfs ),
        RealGingiva::layOutBaseRing( layout, unmovedXfs, meanMovedXfs ), {}, 1e-4f );
}

TEST( SmileInspectorTests_RealGingivaBaseRing, TaperedShiftLeavesTheTerminalTeethAndTheBaseBehindThem )
{
    const float unshiftedBackmostY = findBackmostBaseY( 0.f, 0.f );

    // the shift goes against the mean buccal direction, which is towards the front: the whole base moves back
    EXPECT_NEAR( findBackmostBaseY( 3.f, 0.f ), unshiftedBackmostY - 3.f, 0.3f );
    // the terminal teeth stay where they are, and the base behind them with them, however far the rest goes
    EXPECT_NEAR( findBackmostBaseY( 0.f, 3.f ), unshiftedBackmostY, 0.3f );
    EXPECT_NEAR( findBackmostBaseY( 0.f, 8.f ), unshiftedBackmostY, 0.3f );
    // the shift that is not tapered still moves them
    EXPECT_NEAR( findBackmostBaseY( 1.f, 3.f ), unshiftedBackmostY - 1.f, 0.3f );
}
