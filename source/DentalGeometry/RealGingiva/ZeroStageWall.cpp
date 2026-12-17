#include "ZeroStageWall.h"

#include "BaseRing.h"
#include "RootClearance.h"

#include "DentalGeometry/GenerateGingiva.h"
#include "DentalGeometry/GingivaBase.h"

#include "Geometry/ContourUtils.h"

#include "MRMesh/MR2to3.h"
#include "MRMesh/MRMapEdge.h"
#include "MRMesh/MRMeshDecimate.h"
#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRMeshMetrics.h"
#include "MRMesh/MRParallelFor.h"
#include "MRMesh/MRPlane3.h"
#include "MRMesh/MRPointCloud.h"
#include "MRMesh/MRPointsProject.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRingIterator.h"

#include <algorithm>
#include <array>
#include <utility>

namespace
{

float smoothStep( const float x )
{
    const float clamped = std::clamp( x, 0.f, 1.f );
    return clamped * clamped * ( 3.f - 2.f * clamped );
}

// Across the boundary at the vertex, in the surface's own plane, away from the surface.
MR::Vector3f surfaceRunPastBoundary(
    const MR::Mesh& mesh, const MR::VertId v, const MR::VertId prevVert, const MR::VertId nextVert )
{
    const MR::Vector3f& point = mesh.points[v];
    MR::Vector3f across = MR::cross( mesh.points[nextVert] - mesh.points[prevVert], mesh.normal( v ) );
    MR::Vector3f inwards;
    for ( const MR::EdgeId e : MR::orgRing( mesh.topology, v ) )
        inwards += mesh.points[mesh.topology.dest( e )] - point;
    if ( MR::dot( across, inwards ) > 0.f )
        across = -across;
    return across.normalized();
}

// Averaged by length, not by neighbours: the trimline's vertices are unevenly spaced, and a turn shows as a rib.
std::vector<MR::Vector3f> averageAlongRing(
    const MR::Mesh& mesh, const std::vector<MR::VertId>& ringVerts, const std::vector<MR::Vector3f>& vectors,
    const float radius )
{
    const size_t ringSize = ringVerts.size();
    if ( radius <= 0.f || ringSize < 3 )
        return vectors;
    std::vector<float> stepLength( ringSize );
    for ( size_t i = 0; i < ringSize; ++i )
        stepLength[i] = ( mesh.points[ringVerts[( i + 1 ) % ringSize]] - mesh.points[ringVerts[i]] ).length();

    std::vector<MR::Vector3f> averaged( ringSize );
    MR::ParallelFor(
        averaged,
        [&]( const size_t i )
        {
            MR::Vector3f sum = vectors[i];
            float weightSum = 1.f;
            for ( const int side : { 1, -1 } )
            {
                float walked = 0.f;
                size_t at = i;
                for ( size_t step = 1; step < ringSize; ++step )
                {
                    walked += side > 0 ? stepLength[at] : stepLength[( at + ringSize - 1 ) % ringSize];
                    if ( walked >= radius )
                        break;
                    at = ( at + ringSize + side ) % ringSize;
                    sum += vectors[at] * ( 1.f - walked / radius );
                    weightSum += 1.f - walked / radius;
                }
            }
            averaged[i] = sum / weightSum;
        } );
    return averaged;
}

// The fake gingiva's guide curve from margin to base, by the ratios of its preset, as Hermite tangents of that Bezier.
std::pair<MR::Vector3f, MR::Vector3f> fakeProfileTangents(
    const MR::Vector3f& top, const MR::Vector3f& bottom, const MR::Vector3f& outwards,
    const DentalUtils::GingivaGeneratorParams& fakeGingivaParams )
{
    const auto [firstControl, secondControl] =
        GingivaBase::makeProfileControls( top, bottom, outwards, DentalUtils::makeMarginProfile( fakeGingivaParams ) );
    return { ( firstControl - top ) * 3.f, ( bottom - secondControl ) * 3.f };
}

// A top tangent dropping over 5 column heights bends the column under the base ring.
void limitTopTangentDrop(
    const MR::Mesh& mesh, const std::vector<MR::VertId>& boundaryVerts, const std::vector<MR::Vector3f>& bottomRing,
    const MR::Vector3f& up, std::vector<MR::Vector3f>& topTangents )
{
    constexpr float cMaxDropPerColumnHeight = 4.f;
    for ( size_t i = 0; i < boundaryVerts.size(); ++i )
    {
        const float columnHeight = std::max( MR::dot( mesh.points[boundaryVerts[i]] - bottomRing[i], up ), 0.f );
        const float excessDrop = -MR::dot( topTangents[i], up ) - cMaxDropPerColumnHeight * columnHeight;
        if ( excessDrop > 0.f )
            topTangents[i] += up * excessDrop;
    }
}

// The scan's own run past its edge, turning near a margin into the fake gingiva's profile so it leaves the tooth alike.
GingivaWallBuilder::ColumnTangents computeWallTangents(
    const MR::Mesh& mesh, const std::vector<MR::VertId>& boundaryVerts, const std::vector<MR::Vector3f>& bottomRing,
    const MR::VertBitSet& marginSeeds, const DentalUtils::GingivaGeneratorParams& fakeGingivaParams,
    const RealGingiva::WallShapeParams& params )
{
    const size_t ringSize = boundaryVerts.size();
    const MR::Vector3f up = fakeGingivaParams.occlusalDirection.normalized();
    const float blendWidth = std::max( params.emergenceBlendWidth, 1e-3f );

    MR::PointCloud marginCloud;
    for ( const MR::VertId v : marginSeeds )
        if ( mesh.topology.hasVert( v ) )
            marginCloud.addPoint( mesh.points[v] );

    GingivaWallBuilder::ColumnTangents tangents;
    tangents.top.resize( ringSize );
    tangents.bottom.resize( ringSize );
    MR::ParallelFor(
        size_t( 0 ), ringSize,
        [&]( const size_t i )
        {
            const MR::VertId v = boundaryVerts[i];
            const MR::Vector3f& top = mesh.points[v];
            const MR::Vector3f chord = bottomRing[i] - top;
            const MR::Vector3f surfaceRun = surfaceRunPastBoundary(
                mesh, v, boundaryVerts[( i + ringSize - 1 ) % ringSize], boundaryVerts[( i + 1 ) % ringSize] );

            MR::Vector3f outwards = surfaceRun - up * MR::dot( surfaceRun, up );
            if ( outwards.lengthSq() < 1e-6f )
                outwards = chord - up * MR::dot( chord, up );
            const auto [fakeTop, fakeBottom] =
                fakeProfileTangents( top, bottomRing[i], outwards.normalized(), fakeGingivaParams );
            const MR::Vector3f scanTop = surfaceRun * ( chord.length() * params.tangentScale );

            const MR::PointsProjectionResult toMargin =
                MR::findProjectionOnPoints( top, marginCloud, blendWidth * blendWidth );
            const float atMargin = toMargin.vId ? 1.f - smoothStep( std::sqrt( toMargin.distSq ) / blendWidth ) : 0.f;
            tangents.top[i] = scanTop * ( 1.f - atMargin ) + fakeTop * atMargin;
            tangents.bottom[i] = chord * ( 1.f - atMargin ) + fakeBottom * atMargin;
        } );

    tangents.top = averageAlongRing( mesh, boundaryVerts, tangents.top, params.tangentSmoothRadius );
    tangents.bottom = averageAlongRing( mesh, boundaryVerts, tangents.bottom, params.tangentSmoothRadius );
    limitTopTangentDrop( mesh, boundaryVerts, bottomRing, up, tangents.top );
    return tangents;
}

struct ToothCenter
{
    ToothID tooth;
    MR::Vector3f center;
};

std::vector<MR::Vector3f> centersOf( const std::vector<ToothCenter>& teeth )
{
    std::vector<MR::Vector3f> centers( teeth.size() );
    for ( size_t i = 0; i < teeth.size(); ++i )
        centers[i] = teeth[i].center;
    return centers;
}

// In the order of the tooth numbers, which is the order the fake gingiva gets its margins in.
std::vector<ToothCenter> collectToothCenters(
    const DentalContainer<MR::Contour3f>& toothMargins, const DentalContainer<MR::AffineXf3f>& toothXfs )
{
    std::vector<ToothCenter> centers;
    for ( const auto margin : toothMargins )
        if ( margin.value().size() >= 4 && toothXfs.index()[margin.id()] )
            centers.push_back(
                { margin.id(), toothXfs[margin.id()]( ContourUtils::getClosedContourCenter( margin.value() ) ) } );
    return centers;
}

// As the fake gingiva orders its margins, which the base ring follows.
std::vector<ToothCenter> orderToothCentersAlongArch(
    const std::vector<ToothCenter>& centers, const IArchForm* arch, const ArchPointOrdering ordering )
{
    ArchPointOrdering effectiveOrdering = ArchPointOrdering::ByToothIndex;
    std::vector<ToothCenter> orderedCenters;
    for ( const auto& [archOrderKey, index] :
          DentalUtils::orderCentersAlongArch( centersOf( centers ), arch, ordering, effectiveOrdering ) )
        orderedCenters.push_back( centers[index] );
    if ( effectiveOrdering != ordering )
        Logs::info(
            "Zero stage gingiva: the teeth go along the arch by {}", magic_enum::enum_name( effectiveOrdering ) );
    return orderedCenters;
}

// The four corners the base grid is laid out between: buccal and lingual of the first and last tooth.
std::array<int, 4> findTrimlinePivots(
    const MR::Contour3f& contour, const MR::AffineXf3f& toOccPlaneXf,
    const std::vector<GingivaBase::ToothAnchor>& teethAlongArch )
{
    MR::Contour2f contourInPlane( contour.size() );
    for ( size_t i = 0; i < contour.size(); ++i )
        contourInPlane[i] = MR::to2dim( toOccPlaneXf( contour[i] ) );
    return GingivaBase::findArchPivots(
        MR::Polyline2( { contourInPlane } ), MR::to2dim( toOccPlaneXf( teethAlongArch.front().center ) ),
        MR::to2dim( toOccPlaneXf.A * teethAlongArch.front().buccalDir ),
        MR::to2dim( toOccPlaneXf( teethAlongArch.back().center ) ),
        MR::to2dim( toOccPlaneXf.A * teethAlongArch.back().buccalDir ) );
}

struct BottomRing
{
    std::vector<MR::Vector3f> points; // one per boundary vertex
    std::vector<bool> onSlice; // the column put exactly on a slice of the base ring, the one nearest to it
};

void snapNearestColumnsOntoSlices(
    const std::vector<int>& sideVerts, const std::vector<float>& slicePositions, const int firstSlice,
    const int sideSliceCount, const std::vector<MR::Vector3f>& baseRing, BottomRing& bottomRing )
{
    size_t nearestIdx = 0;
    for ( int sideSlice = 0; sideSlice < sideSliceCount; ++sideSlice )
    {
        while ( nearestIdx + 1 < sideVerts.size() &&
                std::abs( slicePositions[nearestIdx + 1] - float( sideSlice ) ) <=
                    std::abs( slicePositions[nearestIdx] - float( sideSlice ) ) )
            ++nearestIdx;
        const int column = sideVerts[nearestIdx];
        if ( std::abs( slicePositions[nearestIdx] - float( sideSlice ) ) > 0.5f || bottomRing.onSlice[column] )
            continue;
        bottomRing.points[column] = baseRing[( firstSlice + sideSlice ) % baseRing.size()];
        bottomRing.onSlice[column] = true;
    }
}

// Read at the per-side arc-length fraction getGridPointsFromContour sampled the trimline at, so the wall cannot fold.
BottomRing mapBaseRingOntoBoundary(
    const MR::Contour3f& boundaryContour, const std::array<int, 4>& pivots, const std::vector<MR::Vector3f>& baseRing,
    const GingivaBase::RingLayout& layout )
{
    const int boundaryVertCount = (int)boundaryContour.size() - 1;
    const int gridSize = (int)baseRing.size();
    const MR::Vector2i resolution = layout.gridResolution();
    if ( boundaryVertCount < 4 || gridSize != layout.ringSize() )
        return {};

    // a cut may leave an edge of no length, and two boundary vertices at one arc length would make a wall face of none
    constexpr float cMinArcStep = 1e-3f;
    BottomRing bottomRing{ std::vector<MR::Vector3f>( boundaryVertCount ), std::vector<bool>( boundaryVertCount ) };
    int gridShift = 0;
    for ( int side = 0; side < 4; ++side )
    {
        const int sideGridCount = resolution[side % 2] - 1;
        const int endIdx = pivots[( side + 1 ) % 4];

        std::vector<int> sideVerts;
        std::vector<float> arcLengths{ 0.f };
        for ( int j = pivots[side]; j != endIdx; j = ( j + 1 ) % boundaryVertCount )
        {
            sideVerts.push_back( j );
            arcLengths.push_back(
                arcLengths.back() +
                std::max(
                    MR::distance( boundaryContour[j], boundaryContour[( j + 1 ) % boundaryVertCount] ), cMinArcStep ) );
        }
        const float sideLength = arcLengths.back();

        std::vector<float> slicePositions( sideVerts.size() );
        for ( size_t i = 0; i < sideVerts.size(); ++i )
        {
            slicePositions[i] = ( sideLength > 0.f ? arcLengths[i] / sideLength : 0.f ) * float( sideGridCount );
            const int lower = std::clamp( int( slicePositions[i] ), 0, sideGridCount - 1 );
            bottomRing.points[sideVerts[i]] = MR::lerp(
                baseRing[gridShift + lower], baseRing[( gridShift + lower + 1 ) % gridSize],
                slicePositions[i] - float( lower ) );
        }
        snapNearestColumnsOntoSlices( sideVerts, slicePositions, gridShift, sideGridCount, baseRing, bottomRing );
        gridShift += sideGridCount;
    }
    return bottomRing;
}

MR::Contour3f makeClosedContour( const MR::Mesh& mesh, const std::vector<MR::VertId>& loopVerts )
{
    MR::Contour3f contour( loopVerts.size() + 1 );
    for ( size_t i = 0; i < loopVerts.size(); ++i )
        contour[i] = mesh.points[loopVerts[i]];
    contour.back() = contour.front();
    return contour;
}

int forwardOffset( const int fromIndex, const int toIndex, const int contourSize )
{
    return ( ( toIndex - fromIndex ) % contourSize + contourSize ) % contourSize;
}

// True when walking the contour forwards from pivot 0 meets pivots 1, 2 and 3 in that order.
bool pivotsRunForward( const std::array<int, 4>& pivots, const int contourSize )
{
    if ( contourSize < 4 )
        return false;
    const int toPivot1 = forwardOffset( pivots[0], pivots[1], contourSize );
    const int toPivot2 = forwardOffset( pivots[0], pivots[2], contourSize );
    const int toPivot3 = forwardOffset( pivots[0], pivots[3], contourSize );
    return toPivot1 > 0 && toPivot1 < toPivot2 && toPivot2 < toPivot3;
}

// The boundary loop oriented the way the base grid walks it, with the four pivots of the grid on it.
MR::Expected<std::array<int, 4>> orientBoundaryAlongPivots(
    const MR::Mesh& mesh, std::vector<MR::VertId>& boundaryVerts, MR::Contour3f& trimlineContour,
    const MR::AffineXf3f& toOccPlaneXf, const std::vector<GingivaBase::ToothAnchor>& teethAlongArch )
{
    trimlineContour = makeClosedContour( mesh, boundaryVerts );
    std::array<int, 4> pivots = findTrimlinePivots( trimlineContour, toOccPlaneXf, teethAlongArch );
    if ( pivotsRunForward( pivots, (int)boundaryVerts.size() ) )
        return pivots;
    std::reverse( boundaryVerts.begin(), boundaryVerts.end() );
    trimlineContour = makeClosedContour( mesh, boundaryVerts );
    pivots = findTrimlinePivots( trimlineContour, toOccPlaneXf, teethAlongArch );
    if ( !pivotsRunForward( pivots, (int)boundaryVerts.size() ) )
        return MR::unexpected( "Arch pivots are not in order along the trimline in either direction" );
    return pivots;
}

struct BottomRingLayout
{
    MR::AffineXf3f toOccPlaneXf;
    std::vector<ToothCenter> teethAlongArch;
    std::vector<GingivaBase::ToothAnchor> anchorsAlongArch;
    MR::Contour3f trimlineContour;
    std::array<int, 4> pivots{};
    bool keepTerminalTeethUnshifted = false;
    GingivaBase::RingLayout ringLayout;
    DataModel::BaseRingLayout baseRing; // without the automatic shift
    const DentalContainer<MR::AffineXf3f>* toothXfs = nullptr;
};

MR::Expected<BottomRingLayout> layOutBottomRing(
    const RealGingiva::ZeroStageWallInput& input, const MR::Mesh& mesh, std::vector<MR::VertId>& boundaryVerts )
{
    BottomRingLayout layout;
    // the plane of the fake gingiva's base, tilted as its bottom is
    const MR::AffineXf3f fromOccPlaneXf = GingivaBase::makeFromOccPlaneXf(
        input.fakeGingivaParams.occlusalDirection, input.fakeGingivaParams.occlusalPlanePoint );
    layout.toOccPlaneXf = fromOccPlaneXf.inverse();

    layout.teethAlongArch = orderToothCentersAlongArch(
        collectToothCenters( input.toothMargins, input.toothXfs ), input.arch, input.toothOrdering );
    if ( layout.teethAlongArch.size() < 2 )
        return MR::unexpected(
            fmt::format(
                "Zero stage gingiva needs at least two margin contours, got {}", layout.teethAlongArch.size() ) );
    std::vector<MR::Vector3f> orderedCenters = centersOf( layout.teethAlongArch );
    layout.anchorsAlongArch = GingivaBase::makeToothAnchors( orderedCenters, layout.toOccPlaneXf, fromOccPlaneXf );

    const auto pivots = orientBoundaryAlongPivots(
        mesh, boundaryVerts, layout.trimlineContour, layout.toOccPlaneXf, layout.anchorsAlongArch );
    if ( !pivots )
        return MR::unexpected( pivots.error() );
    layout.pivots = *pivots;

    const GingivaBase::Params baseParams = DentalUtils::makeBaseParams( input.fakeGingivaParams, false );
    layout.keepTerminalTeethUnshifted = input.params.keepTerminalTeethUnshifted;
    layout.ringLayout = GingivaBase::RingLayout::make(
        int( layout.anchorsAlongArch.size() ), baseParams.marginGridResolution, baseParams.teethGapGridXResolution );
    DataModel::BaseRingLayout& baseRing = layout.baseRing;
    baseRing.ringTopPoints = GingivaBase::getGridPointsFromContour(
        layout.trimlineContour, layout.pivots.data(), layout.ringLayout.gridResolution() );
    if ( baseRing.ringTopPoints.size() != size_t( layout.ringLayout.ringSize() ) )
        return MR::unexpected( fmt::format( "Trimline grid came out with {} points", baseRing.ringTopPoints.size() ) );
    for ( const ToothCenter& toothCenter : layout.teethAlongArch )
        baseRing.teethAlongArch.push_back( toothCenter.tooth );
    baseRing.zeroStageToothCenters = std::move( orderedCenters );
    baseRing.occlusalDir = input.fakeGingivaParams.occlusalDirection;
    baseRing.occlusalPlanePoint = input.fakeGingivaParams.occlusalPlanePoint;
    baseRing.occlusalShift = baseParams.occlusalShift;
    baseRing.width = baseParams.width;
    baseRing.lingualShift = baseParams.lingualShift;
    baseRing.marginGridResolution = baseParams.marginGridResolution;
    baseRing.teethGapGridXResolution = baseParams.teethGapGridXResolution;
    layout.toothXfs = &input.toothXfs;
    return layout;
}

DataModel::BaseRingLayout shiftBaseRing( const BottomRingLayout& layout, const float automaticShift )
{
    DataModel::BaseRingLayout baseRing = layout.baseRing;
    if ( layout.keepTerminalTeethUnshifted )
        baseRing.terminalTaperedShift = automaticShift;
    else
        baseRing.lingualShift += automaticShift;
    // laid out by the function each stage lays it out with, so the stages find the zero stage's ring exactly
    baseRing.zeroStageRing = RealGingiva::layOutBaseRing( baseRing, *layout.toothXfs, *layout.toothXfs );
    return baseRing;
}

// The ring the wall descends to: the fake gingiva's base shifted further, one point per boundary vertex.
MR::Expected<BottomRing> spreadBaseRingOverTrimline(
    const BottomRingLayout& layout, const DataModel::BaseRingLayout& baseRing )
{
    if ( baseRing.zeroStageRing.size() != baseRing.ringTopPoints.size() )
        return MR::unexpected(
            fmt::format(
                "Base ring of {} points against a trimline grid of {}", baseRing.zeroStageRing.size(),
                baseRing.ringTopPoints.size() ) );
    BottomRing bottomRing =
        mapBaseRingOntoBoundary( layout.trimlineContour, layout.pivots, baseRing.zeroStageRing, layout.ringLayout );
    if ( bottomRing.points.size() + 1 != layout.trimlineContour.size() )
        return MR::unexpected( "Failed to spread the base ring over the trimline" );
    return bottomRing;
}

// The incisors and the canines, where a base that misses the cut shows the sharpest step.
constexpr int cLastFrontToothNumber = 3;
constexpr float cAutomaticShiftStep = 0.25f;

struct FrontTrimline
{
    std::vector<size_t> buccalIdxs;
    std::vector<size_t> lingualIdxs;
};

bool liesBetweenPivots( const size_t idx, const int fromPivot, const int toPivot, const int contourSize )
{
    return forwardOffset( fromPivot, int( idx ), contourSize ) < forwardOffset( fromPivot, toPivot, contourSize );
}

FrontTrimline collectFrontTrimline( const BottomRingLayout& layout )
{
    std::vector<MR::Vector2f> centersInPlane;
    for ( const MR::Vector3f& center : centersOf( layout.teethAlongArch ) )
        centersInPlane.push_back( MR::to2dim( layout.toOccPlaneXf( center ) ) );
    const int contourSize = int( layout.trimlineContour.size() ) - 1;
    FrontTrimline front;
    for ( size_t idx = 0; idx < size_t( contourSize ); ++idx )
    {
        const MR::Vector2f pointInPlane = MR::to2dim( layout.toOccPlaneXf( layout.trimlineContour[idx] ) );
        size_t nearestTooth = 0;
        for ( size_t i = 1; i < centersInPlane.size(); ++i )
            if ( ( centersInPlane[i] - pointInPlane ).lengthSq() <
                 ( centersInPlane[nearestTooth] - pointInPlane ).lengthSq() )
                nearestTooth = i;
        if ( layout.teethAlongArch[nearestTooth].tooth.number() > cLastFrontToothNumber )
            continue;
        if ( liesBetweenPivots( idx, layout.pivots[0], layout.pivots[1], contourSize ) )
            front.buccalIdxs.push_back( idx );
        else if ( liesBetweenPivots( idx, layout.pivots[2], layout.pivots[3], contourSize ) )
            front.lingualIdxs.push_back( idx );
    }
    return front;
}

std::vector<MR::Vector3f> collectScanRuns(
    const MR::Mesh& mesh, const std::vector<MR::VertId>& boundaryVerts, const std::vector<size_t>& trimlineIdxs )
{
    const size_t ringSize = boundaryVerts.size();
    std::vector<MR::Vector3f> scanRuns( trimlineIdxs.size() );
    for ( size_t k = 0; k < trimlineIdxs.size(); ++k )
    {
        const size_t idx = trimlineIdxs[k];
        scanRuns[k] = surfaceRunPastBoundary(
            mesh, boundaryVerts[idx], boundaryVerts[( idx + ringSize - 1 ) % ringSize],
            boundaryVerts[( idx + 1 ) % ringSize] );
    }
    return scanRuns;
}

float measureTurnFromScan(
    const std::vector<MR::Vector3f>& bottomRing, const MR::Contour3f& trimlineContour,
    const std::vector<size_t>& trimlineIdxs, const std::vector<MR::Vector3f>& scanRuns )
{
    if ( trimlineIdxs.empty() )
        return 0.f;
    float turnSum = 0.f;
    for ( size_t k = 0; k < trimlineIdxs.size(); ++k )
    {
        const size_t idx = trimlineIdxs[k];
        const float cosine = MR::dot( ( bottomRing[idx] - trimlineContour[idx] ).normalized(), scanRuns[k] );
        turnSum += std::acos( std::clamp( cosine, -1.f, 1.f ) );
    }
    return turnSum / float( trimlineIdxs.size() );
}

// the buccal and the lingual side count alike, however long the cut runs on either
float fitAutomaticBaseShift(
    const BottomRingLayout& layout, const MR::Mesh& mesh, const std::vector<MR::VertId>& boundaryVerts,
    const float reach )
{
    const FrontTrimline front = collectFrontTrimline( layout );
    // with only the terminal teeth there, they fade the whole shift out
    const bool shiftMovesNothing = layout.keepTerminalTeethUnshifted && layout.anchorsAlongArch.size() <= 2;
    if ( front.buccalIdxs.empty() || front.lingualIdxs.empty() || reach <= 0.f || shiftMovesNothing )
        return 0.f;
    const std::vector<MR::Vector3f> buccalScanRuns = collectScanRuns( mesh, boundaryVerts, front.buccalIdxs );
    const std::vector<MR::Vector3f> lingualScanRuns = collectScanRuns( mesh, boundaryVerts, front.lingualIdxs );

    const float jawShift = layout.baseRing.lingualShift;
    const int stepCount = int( std::floor( reach / cAutomaticShiftStep ) );
    std::optional<float> jawShiftTurn;
    float bestShift = 0.f;
    float bestTurn = FLT_MAX;
    // from the jaw's own shift outwards, so a tie keeps the smaller change
    for ( int step = 0; step <= 2 * stepCount; ++step )
    {
        const float extraShift = float( ( step + 1 ) / 2 ) * cAutomaticShiftStep * ( step % 2 == 0 ? 1.f : -1.f );
        const auto bottomRing = spreadBaseRingOverTrimline( layout, shiftBaseRing( layout, extraShift ) );
        if ( !bottomRing )
            continue;
        const float turn =
            measureTurnFromScan( bottomRing->points, layout.trimlineContour, front.buccalIdxs, buccalScanRuns ) +
            measureTurnFromScan( bottomRing->points, layout.trimlineContour, front.lingualIdxs, lingualScanRuns );
        if ( step == 0 )
            jawShiftTurn = turn;
        if ( turn < bestTurn )
        {
            bestTurn = turn;
            bestShift = extraShift;
        }
    }
    Logs::info(
        "Zero stage gingiva: the base goes {:.2f} mm further lingually than the jaw's {:.2f} mm, where the wall carries "
        "on the scan at the front best (turn {:.3f} rad, {:.3f} at the jaw's own; {} buccal and {} lingual trimline "
        "vertices)",
        bestShift, jawShift, bestTurn, jawShiftTurn.value_or( -1.f ), front.buccalIdxs.size(),
        front.lingualIdxs.size() );
    return bestShift;
}

// the wall builder puts each bottom vertex exactly where its column's bottom point is
MR::VertBitSet findSliceVerts(
    const MR::Mesh& mesh, const MR::UndirectedEdgeBitSet& ringEdges, const BottomRing& bottomRing )
{
    std::vector<MR::Vector3f> slicePoints;
    for ( size_t column = 0; column < bottomRing.points.size(); ++column )
        if ( bottomRing.onSlice[column] )
            slicePoints.push_back( bottomRing.points[column] );
    MR::VertBitSet sliceVerts( mesh.topology.vertSize() );
    for ( const MR::VertId v : MR::getIncidentVerts( mesh.topology, ringEdges ) )
    {
        // columns past a cut edge of no length share a slice point; both held would keep a ring edge of none
        const auto slicePointIt = std::ranges::find( slicePoints, mesh.points[v] );
        if ( slicePointIt == slicePoints.end() )
            continue;
        sliceVerts.set( v );
        slicePoints.erase( slicePointIt );
    }
    if ( !slicePoints.empty() )
        Logs::warn(
            "Zero stage gingiva: {} slices of the base ring found no vertex of their own, the ring is cut short there",
            slicePoints.size() );
    return sliceVerts;
}

void packWall( MR::Mesh& mesh, GingivaWallBuilder::WallResult& wall )
{
    MR::FaceMap oldToNewFaces;
    MR::VertMap oldToNewVerts;
    MR::WholeEdgeMap oldToNewEdges;
    mesh.pack( &oldToNewFaces, &oldToNewVerts, &oldToNewEdges );
    wall.wall = wall.wall.getMapping( oldToNewFaces, mesh.topology.faceSize() );
    wall.bottom = wall.bottom.getMapping( oldToNewFaces, mesh.topology.faceSize() );
    wall.bottomBoundary = MR::mapEdges( oldToNewEdges, wall.bottomBoundary );
}

constexpr float cAnyRingCollapseError = 1e3f; // mm, more than any collapse along the ring moves the wall

// one column per boundary vertex leaves the base ring as fine as the cut; the fake gingiva's has a vertex per slice
void coarsenBaseRing( MR::Mesh& mesh, GingivaWallBuilder::WallResult& wall, MR::VertBitSet sliceVerts )
{
    const size_t ringVertCount = wall.bottomBoundary.count();
    mesh.topology.deleteFaces( wall.bottom );
    MR::UndirectedEdgeBitSet ringEdges = wall.bottomBoundary;
    MR::DecimateSettings settings;
    // an edge between two held vertices is priced at FLT_MAX, which only a limit below it refuses
    settings.maxError = cAnyRingCollapseError;
    // the wall faces a collapse widens are decimated afresh right after
    settings.maxTriangleAspectRatio = FLT_MAX;
    settings.region = &wall.wall;
    settings.edgesToCollapse = &ringEdges;
    settings.touchBdVerts = false;
    settings.bdVerts = &sliceVerts;
    // between two slices the ring is straight: a vertex of it put on its neighbour keeps it so
    settings.adjustCollapse = [&mesh, &sliceVerts]( const MR::UndirectedEdgeId ue, float&, MR::Vector3f& collapsePos )
    {
        collapsePos = sliceVerts.test( mesh.topology.dest( ue ) ) ? mesh.destPnt( ue ) : mesh.orgPnt( ue );
    };
    MR::decimateMesh( mesh, settings );

    wall.bottom.clear();
    wall.bottomBoundary.clear();
    const std::vector<MR::EdgeId> holeEdges = mesh.topology.findHoleRepresentiveEdges();
    if ( holeEdges.size() != 1 )
    {
        Logs::error(
            "Zero stage gingiva: {} holes left where the bottom was, the base ring stays unclosed", holeEdges.size() );
        return;
    }
    MR::FillHoleParams fillParams;
    fillParams.metric = MR::getPlaneFillMetric( mesh, holeEdges.front() );
    fillParams.outNewFaces = &wall.bottom;
    for ( const MR::EdgeId e : MR::trackRightBoundaryLoop( mesh.topology, holeEdges.front() ) )
        wall.bottomBoundary.autoResizeSet( e.undirected() );
    MR::fillHole( mesh, holeEdges.front(), fillParams );
    packWall( mesh, wall );
    Logs::info(
        "Zero stage gingiva: the base ring coarsened from {} to {} vertices, against {} slices", ringVertCount,
        wall.bottomBoundary.count(), sliceVerts.count() );
}

// The wall's interior decimated towards the given edge length; the trimline and the base ring keep every vertex.
void coarsenWall(
    MR::Mesh& mesh, GingivaWallBuilder::WallResult& wall, const RealGingiva::WallShapeParams& params,
    const float scanEdgeLength )
{
    if ( params.edgeLengthRatio <= 0.f )
        return;
    const int wallFaceCount = int( wall.wall.count() );
    MR::DecimateSettings settings;
    settings.maxError = params.decimationMaxError;
    settings.maxEdgeLenAfterCollapse = params.edgeLengthRatio * scanEdgeLength;
    settings.region = &wall.wall;
    // the edge of the region is no boundary to the decimation unless named: without this it eats the base ring
    MR::VertBitSet seamVerts = MR::getIncidentVerts( mesh.topology, wall.wall ) &
        MR::getIncidentVerts( mesh.topology, mesh.topology.getValidFaces() - wall.wall );
    settings.touchBdVerts = false;
    settings.bdVerts = &seamVerts;
    MR::decimateMesh( mesh, settings );
    packWall( mesh, wall );
    Logs::info(
        "Zero stage gingiva: the wall decimated from {} to {} faces, edges up to {:.2f} mm", wallFaceCount,
        wall.wall.count(), settings.maxEdgeLenAfterCollapse );
}

// The curve and the smoothing of a wall standing next to a low one still dip a little under the base ring.
void raiseWallOntoBase( MR::Mesh& mesh, const MR::FaceBitSet& wallFaces, const MR::Plane3f& basePlane )
{
    for ( const MR::VertId v : MR::getIncidentVerts( mesh.topology, wallFaces ) )
        if ( const float heightAboveBase = basePlane.distance( mesh.points[v] ); heightAboveBase < 0.f )
            mesh.points[v] -= basePlane.n * heightAboveBase;
    mesh.invalidateCaches();
}

void keepOffRoots(
    MR::Mesh& mesh, MR::FaceBitSet& wallFaces, const DentalContainer<const MR::Mesh*>& toothMeshes,
    const DentalContainer<MR::AffineXf3f>& toothXfs, const RealGingiva::WallRootClearanceParams& params )
{
    const int wallFaceCount = int( wallFaces.count() );
    const RealGingiva::RootClearanceStats stats =
        RealGingiva::keepWallClearOfRoots( mesh, wallFaces, toothMeshes, toothXfs, params );
    if ( stats.intrudedVertCount == 0 )
        return;
    Logs::info(
        "Zero stage gingiva: {} wall vertices came closer to a root than {:.2f} mm, the worst by {:.2f} mm; the wall "
        "split from {} to {} faces, after the push {} still are, the worst by {:.2f} mm",
        stats.intrudedVertCount, params.minClearance, stats.worstMissingBefore, wallFaceCount, wallFaces.count(),
        stats.remainingVertCount, stats.worstMissingAfter );
}

} // namespace

namespace RealGingiva
{

MR::Plane3f makeBasePlane( const DentalUtils::GingivaGeneratorParams& fakeGingivaParams )
{
    const MR::Vector3f up = fakeGingivaParams.occlusalDirection.normalized();
    return MR::Plane3f::fromDirAndPt(
        up, fakeGingivaParams.occlusalPlanePoint + up * fakeGingivaParams.baseOcclusalShift );
}

MR::Expected<StoodWall> standWall( MR::Mesh& mesh, const MR::VertBitSet& marginSeeds, const ZeroStageWallInput& input )
{
    const float scanEdgeLength = mesh.averageEdgeLength();
    auto boundaryVerts = GingivaWallBuilder::getSingleBoundaryVertsOrdered( mesh );
    if ( !boundaryVerts )
        return MR::unexpected( boundaryVerts.error() );
    const auto layout = layOutBottomRing( input, mesh, *boundaryVerts );
    if ( !layout )
        return MR::unexpected( layout.error() );
    StoodWall stood;
    stood.automaticBaseShift = input.automaticBaseShift
        ? *input.automaticBaseShift
        : fitAutomaticBaseShift( *layout, mesh, *boundaryVerts, input.params.automaticBaseShiftReach );
    stood.baseRing = shiftBaseRing( *layout, stood.automaticBaseShift );
    const auto bottomRing = spreadBaseRingOverTrimline( *layout, stood.baseRing );
    if ( !bottomRing )
        return MR::unexpected( bottomRing.error() );
    const GingivaWallBuilder::ColumnTangents wallTangents = computeWallTangents(
        mesh, *boundaryVerts, bottomRing->points, marginSeeds, input.fakeGingivaParams, input.params );
    auto wall = GingivaWallBuilder::appendWallToBottomRing(
        mesh, *boundaryVerts, bottomRing->points, input.params.grid, wallTangents );
    if ( !wall )
        return MR::unexpected( wall.error() );
    stood.wall = std::move( *wall );
    coarsenBaseRing( mesh, stood.wall, findSliceVerts( mesh, stood.wall.bottomBoundary, *bottomRing ) );
    coarsenWall( mesh, stood.wall, input.params, scanEdgeLength );
    if ( input.toothMeshes && input.params.rootClearance.enabled )
        keepOffRoots( mesh, stood.wall.wall, *input.toothMeshes, input.toothXfs, input.params.rootClearance );
    raiseWallOntoBase( mesh, stood.wall.wall, makeBasePlane( input.fakeGingivaParams ) );
    return stood;
}

} // namespace RealGingiva
