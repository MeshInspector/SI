#include "TerminalToothCap.h"

#include "Geometry/ArchFormApproximation.h"
#include "Geometry/CubicCurve.h"
#include "Geometry/MeshGeometryUtils.h"

#include "MRMesh/MRMarkedContour.h"
#include "MRMesh/MRMesh.h"

namespace
{

// The last tooth of one side and the frame of the arch there.
struct TerminalFrame
{
    ToothID tooth;
    MR::Vector3f ringCenter;
    MR::Vector3f archPoint;
    MR::Vector3f distalDir; // along the arch, away from the other teeth
    MR::Vector3f buccalDir; // across the arch, outwards
    MR::Vector3f occlusalDir;
    float ringRadius = 0.f;
};

TerminalFrame makeTerminalFrame(
    const MR::Mesh& scanMesh, const MR::VertBitSet& ring, const ToothID tooth, const IArchForm& arch,
    const float archCoord, const bool atArchStart )
{
    TerminalFrame frame;
    frame.tooth = tooth;
    frame.ringCenter = GeometryUtils::getMassCenter( scanMesh, &ring );
    frame.archPoint = arch( archCoord );
    const MR::Vector3f tangent = arch.tangentNorm( archCoord );
    frame.distalDir = atArchStart ? -tangent : tangent;
    frame.buccalDir = arch.outerOrthoNorm( archCoord );
    frame.occlusalDir = arch.getBasePlane().n.normalized();
    for ( const MR::VertId v : ring )
        frame.ringRadius = std::max( frame.ringRadius, ( scanMesh.points[v] - frame.ringCenter ).length() );
    return frame;
}

// nothing when there is no run or more than one
std::optional<size_t> findOnlyCyclicRunStart( const std::vector<bool>& inRun )
{
    const size_t count = inRun.size();
    std::optional<size_t> runStart;
    for ( size_t i = 0; i < count; ++i )
    {
        if ( !inRun[i] || inRun[( i + count - 1 ) % count] )
            continue;
        if ( runStart )
            return {};
        runStart = i;
    }
    return runStart;
}

// empty unless the margin crosses the middle of the tooth exactly twice
MR::Contour3f distalMarginRun( const MR::Contour3f& margin, const TerminalFrame& frame, const float offset )
{
    MR::Contour3f points = margin;
    if ( points.size() > 1 && points.front() == points.back() )
        points.pop_back();
    const size_t count = points.size();
    if ( count < 4 )
        return {};

    std::vector<float> behind( count );
    std::vector<bool> isBehind( count );
    for ( size_t i = 0; i < count; ++i )
    {
        behind[i] = MR::dot( points[i] - frame.ringCenter, frame.distalDir );
        isBehind[i] = behind[i] > 0.f;
    }

    const std::optional<size_t> foundRunStart = findOnlyCyclicRunStart( isBehind );
    if ( !foundRunStart )
        return {};
    const size_t runStart = *foundRunStart;

    // the run, with the crossings of the middle on either end
    MR::Contour3f run;
    const size_t beforeRun = ( runStart + count - 1 ) % count;
    run.push_back(
        MR::lerp( points[beforeRun], points[runStart], behind[beforeRun] / ( behind[beforeRun] - behind[runStart] ) ) );
    size_t at = runStart;
    while ( behind[at] > 0.f )
    {
        run.push_back( points[at] );
        at = ( at + 1 ) % count;
    }
    const size_t lastInRun = ( at + count - 1 ) % count;
    run.push_back( MR::lerp( points[lastInRun], points[at], behind[lastInRun] / ( behind[lastInRun] - behind[at] ) ) );

    if ( MR::dot( run.front() - frame.ringCenter, frame.buccalDir ) <
         MR::dot( run.back() - frame.ringCenter, frame.buccalDir ) )
        std::ranges::reverse( run );

    const MR::Vector3f marginCenter = std::accumulate( points.begin(), points.end(), MR::Vector3f{} ) / float( count );
    for ( MR::Vector3f& point : run )
    {
        const MR::Vector3f fromCenter = point - marginCenter;
        const MR::Vector3f outwards = fromCenter - frame.occlusalDir * MR::dot( fromCenter, frame.occlusalDir );
        if ( outwards.lengthSq() > 1e-12f )
            point += outwards.normalized() * offset;
    }
    return run;
}

// of the ring points on the `outward` side of the origin, the one that strays least along `across`
std::optional<MR::Vector3f> findRingPointTowards(
    const MR::Mesh& scanMesh, const MR::VertBitSet& ring, const MR::Vector3f& origin, const MR::Vector3f& outward,
    const MR::Vector3f& across )
{
    std::optional<MR::Vector3f> ringPoint;
    float leastStray = FLT_MAX;
    for ( const MR::VertId v : ring )
    {
        const MR::Vector3f fromOrigin = scanMesh.points[v] - origin;
        if ( MR::dot( fromOrigin, outward ) <= 0.f )
            continue;
        const float stray = std::abs( MR::dot( fromOrigin, across ) );
        if ( stray >= leastStray )
            continue;
        leastStray = stray;
        ringPoint = scanMesh.points[v];
    }
    return ringPoint;
}

// two cubic segments that run along the arch at the buccal and lingual points and across it at the distal one
MR::Contour3f sampleTerminalCap(
    const MR::Vector3f& buccalPoint, const MR::Vector3f& distalPoint, const MR::Vector3f& lingualPoint,
    const TerminalFrame& frame, const float spacing )
{
    const float buccalChord = ( distalPoint - buccalPoint ).length();
    const float lingualChord = ( lingualPoint - distalPoint ).length();
    const MR::Vector3f buccalStartTangent = frame.distalDir * buccalChord;
    const MR::Vector3f buccalEndTangent = -frame.buccalDir * buccalChord;
    const MR::Vector3f lingualStartTangent = -frame.buccalDir * lingualChord;
    const MR::Vector3f lingualEndTangent = -frame.distalDir * lingualChord;

    MR::Contour3f capPoints;
    const int buccalSteps = std::max( 2, int( std::ceil( buccalChord / spacing ) ) );
    for ( int step = 0; step < buccalSteps; ++step )
        capPoints.push_back(
            AnalyticalCurves::cubicCurveAt(
                buccalPoint, buccalStartTangent, distalPoint, buccalEndTangent,
                float( step ) / float( buccalSteps ) ) );
    const int lingualSteps = std::max( 2, int( std::ceil( lingualChord / spacing ) ) );
    for ( int step = 0; step <= lingualSteps; ++step )
        capPoints.push_back(
            AnalyticalCurves::cubicCurveAt(
                distalPoint, lingualStartTangent, lingualPoint, lingualEndTangent,
                float( step ) / float( lingualSteps ) ) );
    return capPoints;
}

// the fallback when the tooth's own margin is not to be had
MR::Contour3f splineCapAroundRing(
    const MR::Mesh& scanMesh, const MR::VertBitSet& ring, const TerminalFrame& frame,
    const RealGingiva::TerminalCapParams& params )
{
    const auto buccalPoint = findRingPointTowards( scanMesh, ring, frame.ringCenter, frame.buccalDir, frame.distalDir );
    const auto lingualPoint =
        findRingPointTowards( scanMesh, ring, frame.ringCenter, -frame.buccalDir, frame.distalDir );
    const auto distalPoint = findRingPointTowards( scanMesh, ring, frame.archPoint, frame.distalDir, frame.buccalDir );
    if ( !buccalPoint || !lingualPoint || !distalPoint )
    {
        Logs::warn(
            "Terminal tooth cap: the ring of tooth {} has no buccal, lingual or distal side", toString( frame.tooth ) );
        return {};
    }
    return sampleTerminalCap(
        *buccalPoint + frame.buccalDir * params.toothOffset, *distalPoint + frame.distalDir * params.toothOffset,
        *lingualPoint - frame.buccalDir * params.toothOffset, frame, params.pointSpacing );
}

} // namespace

namespace RealGingiva
{

bool isBehindTerminalTooth( const TerminalCap& cap, const MR::Vector3f& point )
{
    const MR::Vector3f fromCenter = point - cap.ringCenter;
    return MR::dot( fromCenter, cap.distalDir ) > 0.f && fromCenter.length() < cap.reach;
}

std::optional<TerminalCap> makeTerminalCap(
    const MR::Mesh& scanMesh, const MR::VertBitSet& ring, const ToothID tooth, const IArchForm& arch,
    const float archCoord, const bool atArchStart, const MR::Contour3f* toothMargin, const TerminalCapParams& params )
{
    const TerminalFrame frame = makeTerminalFrame( scanMesh, ring, tooth, arch, archCoord, atArchStart );
    MR::Contour3f capPolyline =
        toothMargin ? distalMarginRun( *toothMargin, frame, params.toothOffset ) : MR::Contour3f{};
    if ( capPolyline.empty() )
    {
        Logs::warn(
            "Terminal tooth cap: no margin of tooth {} crosses its middle twice, the cap goes round its ring instead",
            toString( tooth ) );
        capPolyline = splineCapAroundRing( scanMesh, ring, frame, params );
    }

    std::optional<TerminalCap> cap;
    if ( !capPolyline.empty() )
        cap = TerminalCap{
            .tooth = tooth,
            .ringCenter = frame.ringCenter,
            .distalDir = frame.distalDir,
            .buccalDir = frame.buccalDir,
            .reach = frame.ringRadius + params.reachBeyondRing,
            .points = MR::resample( MR::markedFirstLast( std::move( capPolyline ) ), params.pointSpacing ).contour };
    return cap;
}

bool spliceTerminalCap(
    std::vector<MR::VertId>& keyVerts, const MR::Mesh& scanMesh, const TerminalCap& cap,
    std::vector<MR::VertId> capVerts, const float endClearance )
{
    const size_t keyCount = keyVerts.size();
    std::vector<bool> behind( keyCount );
    for ( size_t i = 0; i < keyCount; ++i )
        behind[i] = isBehindTerminalTooth( cap, scanMesh.points[keyVerts[i]] );

    const std::optional<size_t> runStart = findOnlyCyclicRunStart( behind );
    if ( !runStart || capVerts.empty() )
        return false;

    // walked from the first point after the run, so the kept points end at the one just before it
    size_t firstKept = *runStart;
    while ( behind[firstKept] )
        firstKept = ( firstKept + 1 ) % keyCount;
    std::vector<MR::VertId> splicedVerts;
    for ( size_t step = 0; step < keyCount; ++step )
    {
        const size_t i = ( firstKept + step ) % keyCount;
        if ( !behind[i] )
            splicedVerts.push_back( keyVerts[i] );
    }

    const MR::Vector3f& lastKept = scanMesh.points[splicedVerts.back()];
    if ( ( scanMesh.points[capVerts.back()] - lastKept ).lengthSq() <
         ( scanMesh.points[capVerts.front()] - lastKept ).lengthSq() )
        std::ranges::reverse( capVerts );
    const float clearanceSq = endClearance * endClearance;
    while ( splicedVerts.size() > 1 &&
            ( scanMesh.points[splicedVerts.back()] - scanMesh.points[capVerts.front()] ).lengthSq() < clearanceSq )
        splicedVerts.pop_back();
    while ( splicedVerts.size() > 1 &&
            ( scanMesh.points[splicedVerts.front()] - scanMesh.points[capVerts.back()] ).lengthSq() < clearanceSq )
        splicedVerts.erase( splicedVerts.begin() );
    splicedVerts.insert( splicedVerts.end(), capVerts.begin(), capVerts.end() );

    const auto repeated = std::ranges::unique( splicedVerts );
    splicedVerts.erase( repeated.begin(), repeated.end() );
    if ( splicedVerts.size() > 1 && splicedVerts.front() == splicedVerts.back() )
        splicedVerts.pop_back();
    keyVerts = std::move( splicedVerts );
    return true;
}

} // namespace RealGingiva
