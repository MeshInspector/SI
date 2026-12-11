#include "BaseRing.h"

#include "DentalGeometry/GingivaBase.h"

#include <optional>

namespace
{

using ToothMoves = std::vector<std::optional<MR::Vector3f>>;

ToothMoves measureToothMoves(
    const DataModel::BaseRingLayout& layout, const DentalContainer<MR::AffineXf3f>& zeroStageToothXfs,
    const DentalContainer<MR::AffineXf3f>& toothXfs )
{
    ToothMoves toothMoves( layout.teethAlongArch.size() );
    for ( size_t i = 0; i < toothMoves.size(); ++i )
    {
        const ToothID tooth = layout.teethAlongArch[i];
        if ( !toothXfs.index()[tooth] )
            continue;
        const MR::Vector3f& zeroStageCenter = layout.zeroStageToothCenters[i];
        // a tooth left where it was moves by exactly nothing, so the zero stage lays out its own ring bit for bit
        const bool movedOffZeroStage = zeroStageToothXfs.index()[tooth] && zeroStageToothXfs[tooth] != toothXfs[tooth];
        toothMoves[i] = movedOffZeroStage
            ? toothXfs[tooth]( zeroStageToothXfs[tooth].inverse()( zeroStageCenter ) ) - zeroStageCenter
            : MR::Vector3f{};
    }
    return toothMoves;
}

std::optional<MR::Vector3f> findNearestStageMove( const ToothMoves& stageMoves, const size_t toothIdx, const int step )
{
    std::optional<MR::Vector3f> nearestMove;
    for ( ptrdiff_t neighbourIdx = ptrdiff_t( toothIdx ) + step;
          !nearestMove && neighbourIdx >= 0 && neighbourIdx < ptrdiff_t( stageMoves.size() ); neighbourIdx += step )
        nearestMove = stageMoves[neighbourIdx];
    return nearestMove;
}

// a tooth the stage lacks moves by the mean of its nearest neighbours on the stage, the base keeping a slice per tooth
void fillMissingToothMoves( ToothMoves& toothMoves )
{
    const ToothMoves stageMoves = toothMoves;
    for ( size_t toothIdx = 0; toothIdx < toothMoves.size(); ++toothIdx )
    {
        if ( stageMoves[toothIdx] )
            continue;
        MR::Vector3f moveSum;
        int neighbourCount = 0;
        for ( const int step : { -1, 1 } )
        {
            if ( const auto neighbourMove = findNearestStageMove( stageMoves, toothIdx, step ) )
            {
                moveSum += *neighbourMove;
                ++neighbourCount;
            }
        }
        toothMoves[toothIdx] = neighbourCount > 0 ? moveSum / float( neighbourCount ) : MR::Vector3f{};
    }
}

} // namespace

namespace RealGingiva
{

std::vector<MR::Vector3f> layOutBaseRing(
    const DataModel::BaseRingLayout& layout, const DentalContainer<MR::AffineXf3f>& zeroStageToothXfs,
    const DentalContainer<MR::AffineXf3f>& toothXfs )
{
    const size_t toothCount = layout.teethAlongArch.size();
    if ( layout.zeroStageToothCenters.size() != toothCount )
    {
        Logs::error(
            "Real gingiva base ring: {} teeth against {} tooth centres", toothCount,
            layout.zeroStageToothCenters.size() );
        return {};
    }
    ToothMoves toothMoves = measureToothMoves( layout, zeroStageToothXfs, toothXfs );
    fillMissingToothMoves( toothMoves );
    std::vector<MR::Vector3f> toothCenters( toothCount );
    for ( size_t i = 0; i < toothCount; ++i )
        toothCenters[i] = layout.zeroStageToothCenters[i] + *toothMoves[i];

    const MR::AffineXf3f fromOccPlaneXf =
        GingivaBase::makeFromOccPlaneXf( layout.occlusalDir, layout.occlusalPlanePoint );
    const MR::AffineXf3f toOccPlaneXf = fromOccPlaneXf.inverse();
    const GingivaBase::Params baseParams{
        .occlusalShift = layout.occlusalShift,
        .width = layout.width,
        .lingualShift = layout.lingualShift,
        .terminalTaperedShift = layout.terminalTaperedShift,
        .marginGridResolution = layout.marginGridResolution,
        .teethGapGridXResolution = layout.teethGapGridXResolution };
    return GingivaBase::buildBaseRing(
        GingivaBase::makeToothAnchors( toothCenters, toOccPlaneXf, fromOccPlaneXf ), layout.ringTopPoints, {},
        baseParams, toOccPlaneXf, fromOccPlaneXf );
}

} // namespace RealGingiva
