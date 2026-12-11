#include "InitialTrimline.h"

#include "DentalGeometry/GingivaGeneration.h"

#include "DataModel/Arch.h"
#include "DataModel/CaseObjects.h"
#include "DataModel/GingivaScan.h"
#include "DataModel/ToothStagesUtils.h"

#include "Geometry/AngleUtils.h"
#include "Geometry/ArchFormApproximation.h"
#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/TrimlineUtils.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MRExtractIsolines.h"
#include "MRMesh/MRFilterCreaseEdges.h"
#include "MRMesh/MRMarkedContour.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRSurfaceDistance.h"
#include "MRMesh/MRSurfacePath.h"

#include <tbb/parallel_invoke.h>

namespace
{

// mm; an offset of zero would ask for the isoline of the margin itself, which has no crossing to extract
constexpr float cMinOffset = 1e-3f;
// Where along the arch a vertex stands only has to tell teeth apart, far coarser than the default search.
constexpr float cArchCoordTolerance = 1e-3f;
// mm; the shortest scan edge the snapping of points to the scan's vertices is scaled by
constexpr float cMinScanEdgeLength = 0.05f;
// mm the distances from the margins are taken over at least, so an offset of 0 still finds the line beside them
constexpr float cMinDistanceRange = 1.f;
// scan edges a key point behind a terminal tooth may stand off its ring at the least
constexpr float cCapReachEdges = 3.f;

// the gingiva scan copies the jaw scan's vertices but not their numbering, so the points are what links the two
using ToothOfPoint = MR::HashMap<MR::Vector3f, ToothID>;

ToothOfPoint mapCrownBordersByPoint(
    const MR::Mesh& jawScanMesh, const DentalContainer<MR::FaceBitSet>& toothAreasOnScan )
{
    // where a crown reaches the scan's edge, that stretch of its border is the rim, not a margin
    const MR::VertBitSet jawScanRimVerts = jawScanMesh.topology.findBdVerts();
    ToothOfPoint toothOfPoint;
    for ( const auto toothArea : toothAreasOnScan )
        for ( const MR::VertId v : MR::getBoundaryVerts( jawScanMesh.topology, &toothArea.value() ) - jawScanRimVerts )
            toothOfPoint.emplace( jawScanMesh.points[v], toothArea.id() );
    return toothOfPoint;
}

struct ScanBoundary
{
    MR::VertBitSet marginVerts; // the crowns' holes
    MR::VertBitSet rimVerts; // the scan's own edge
};

// vertex by vertex, not hole by hole: touching crowns leave one hole, which behind a last molar runs into the rim
ScanBoundary splitScanBoundary(
    const MR::Mesh& gingivaScanMesh, const MR::VertBitSet& scanBoundaryVerts, const ToothOfPoint& toothOfPoint,
    DentalContainer<MR::VertBitSet>& toothMarginVerts )
{
    const size_t vertCount = gingivaScanMesh.topology.vertSize();
    ScanBoundary scanBoundary{ .marginVerts = MR::VertBitSet( vertCount ), .rimVerts = MR::VertBitSet( vertCount ) };
    for ( const MR::VertId v : scanBoundaryVerts )
    {
        const auto toothIt = toothOfPoint.find( gingivaScanMesh.points[v] );
        if ( toothIt == toothOfPoint.end() )
        {
            scanBoundary.rimVerts.set( v );
            continue;
        }
        toothMarginVerts[toothIt->second].autoResizeSet( v );
        scanBoundary.marginVerts.set( v );
    }
    for ( auto ring : toothMarginVerts )
        ring->resize( vertCount );
    return scanBoundary;
}

// where the gingiva of a solid scan turns down the wall of its base, standing for the rim the scan has not got
MR::VertBitSet findBaseEdgeVerts(
    const MR::Mesh& gingivaScanMesh, const MR::VertBitSet& marginVerts,
    const RealGingiva::InitialTrimlineParams& params )
{
    MR::UndirectedEdgeBitSet baseEdges = gingivaScanMesh.findCreaseEdges( degToRad( params.baseEdgeAngleDeg ) );
    MR::filterCreaseEdges( gingivaScanMesh, baseEdges, params.minBaseEdgeLength );
    return MR::getIncidentVerts( gingivaScanMesh.topology, baseEdges ) - marginVerts;
}

// the faces all of whose vertices may carry a key point: off the scan's edges, crown rings included, and its islands
MR::FaceBitSet findLineFaces(
    const MR::MeshTopology& topology, const MR::VertBitSet& scanBoundaryVerts, const MR::VertBitSet& forbiddenVerts )
{
    return topology.getValidFaces() - MR::getIncidentFaces( topology, scanBoundaryVerts | forbiddenVerts );
}

// the line vertex nearest where the point projects onto the scan, no further off than two scan edges
MR::VertId findLineVertNear(
    const MR::Mesh& mesh, const MR::Vector3f& point, const MR::FaceBitSet& lineFaces, const float scanEdgeLength )
{
    const MR::MeshProjectionResult onScan = MR::findProjection( point, mesh );
    return onScan ? GeometryUtils::findClosestVertOnFaces( mesh, onScan.proj.point, lineFaces, 2.f * scanEdgeLength )
                  : MR::VertId{};
}

// points with no line vertex near them are skipped, and so is a vertex that repeats its neighbour
std::vector<MR::VertId> snapToLineVerts(
    const MR::Mesh& mesh, const MR::Contour3f& points, const MR::FaceBitSet& lineFaces, const float scanEdgeLength )
{
    std::vector<MR::VertId> lineVerts;
    for ( const MR::Vector3f& point : points )
    {
        const MR::VertId v = findLineVertNear( mesh, point, lineFaces, scanEdgeLength );
        if ( v && ( lineVerts.empty() || lineVerts.back() != v ) )
            lineVerts.push_back( v );
    }
    return lineVerts;
}

MR::Contour3f resamplePolyline( const MR::Contour3f& polyline, const float spacing )
{
    return MR::resample( MR::markedFirstLast( polyline ), spacing ).contour;
}

struct ToothAlongArch
{
    ToothID tooth;
    float archCoord = 0.f;
    float offset = 0.f; // mm the line keeps from this tooth
    MR::Vector3f ringCenter; // of the tooth's crown ring on the scan
};

// terminalToothOffset at either end of the arch, marginOffset from terminalTransitionTeeth + 1 teeth in, linear between
std::optional<std::vector<ToothAlongArch>> orderTeethAlongArch(
    const MR::Mesh& mesh, const DentalContainer<MR::VertBitSet>& toothMarginVerts, const IArchForm& arch,
    const RealGingiva::InitialTrimlineParams& params )
{
    std::vector<ToothID> ringTeeth;
    std::vector<MR::Vector3f> ringCenters;
    for ( const auto ring : toothMarginVerts )
    {
        ringTeeth.push_back( ring.id() );
        ringCenters.push_back( GeometryUtils::getMassCenter( mesh, &ring.value() ) );
    }
    const auto ringsAlongArch = ArchUtils::orderPointsAlongArch( arch, ringCenters );
    if ( !ringsAlongArch )
        return std::nullopt;

    std::vector<ToothAlongArch> teeth;
    teeth.reserve( ringsAlongArch->size() );
    const float transitionSteps = float( std::max( params.terminalTransitionTeeth, 0 ) + 1 );
    for ( size_t i = 0; i < ringsAlongArch->size(); ++i )
    {
        const auto [archCoord, ringIndex] = ( *ringsAlongArch )[i];
        const float teethFromEnd = float( std::min( i, ringsAlongArch->size() - 1 - i ) );
        const float weight = std::min( teethFromEnd / transitionSteps, 1.f );
        teeth.push_back(
            { .tooth = ringTeeth[ringIndex],
              .archCoord = archCoord,
              .offset = params.terminalToothOffset + ( params.marginOffset - params.terminalToothOffset ) * weight,
              .ringCenter = ringCenters[ringIndex] } );
    }
    return teeth;
}

struct OffsetKnot
{
    float archCoord = 0.f;
    float offset = 0.f; // mm the line keeps from the margins here
};

// beyond the end knots the end knot's own offset holds
float offsetAtArchCoord( const std::vector<OffsetKnot>& knots, const float archCoord )
{
    if ( archCoord <= knots.front().archCoord )
        return knots.front().offset;
    if ( archCoord >= knots.back().archCoord )
        return knots.back().offset;
    const auto next = std::ranges::upper_bound( knots, archCoord, {}, &OffsetKnot::archCoord );
    const auto prev = std::prev( next );
    const float span = next->archCoord - prev->archCoord;
    const float weight = span > 0.f ? ( archCoord - prev->archCoord ) / span : 0.f;
    return prev->offset + ( next->offset - prev->offset ) * weight;
}

std::vector<MR::TerminalVertex> toTerminalVerts( const MR::VertBitSet& ring )
{
    std::vector<MR::TerminalVertex> terminalVerts;
    for ( const MR::VertId v : ring )
        terminalVerts.push_back( { .v = v } );
    return terminalVerts;
}

// a bridge along the rim would make the scan's edge a margin, and the band would be cut at it
MR::EdgeMetric offRimEdgeLengthMetric( const MR::Mesh& mesh, const MR::VertBitSet& rimVerts )
{
    return [&mesh, &rimVerts]( const MR::EdgeId e )
    {
        const bool touchesRim = rimVerts.test( mesh.topology.org( e ) ) || rimVerts.test( mesh.topology.dest( e ) );
        return touchesRim ? FLT_MAX : mesh.edgeLength( e );
    };
}

struct GapBridges
{
    MR::VertBitSet verts; // the paths across the gaps, which the offset is measured from as from the margins
    std::vector<OffsetKnot> gapEndKnots; // two per bridged gap, at its ends
};

// a gap wider than the offsets beside it can part the isoline, leaving a lone tooth past it a loop of its own
GapBridges findGapBridges(
    const MR::Mesh& mesh, const ScanBoundary& scanBoundary, const DentalContainer<MR::VertBitSet>& toothMarginVerts,
    const std::vector<ToothAlongArch>& teethAlongArch, const IArchForm& arch )
{
    GapBridges gapBridges{ .verts = MR::VertBitSet( mesh.topology.vertSize() ) };
    const MR::EdgeMetric bridgeMetric = offRimEdgeLengthMetric( mesh, scanBoundary.rimVerts );
    for ( size_t i = 0; i + 1 < teethAlongArch.size(); ++i )
    {
        const ToothAlongArch& tooth = teethAlongArch[i];
        const ToothAlongArch& nextTooth = teethAlongArch[i + 1];
        const std::vector<MR::TerminalVertex> ringVerts = toTerminalVerts( toothMarginVerts[tooth.tooth] );
        const std::vector<MR::TerminalVertex> nextRingVerts = toTerminalVerts( toothMarginVerts[nextTooth.tooth] );
        MR::VertId gapStartVert;
        MR::VertId gapEndVert;
        const MR::EdgePath gapPath = MR::buildSmallestMetricPathBiDir(
            mesh.topology, bridgeMetric, ringVerts.data(), int( ringVerts.size() ), nextRingVerts.data(),
            int( nextRingVerts.size() ), &gapStartVert, &gapEndVert );
        if ( gapPath.empty() )
        {
            Logs::warn(
                "Initial trimline: no way between teeth {} and {} off the scan's edge, the gap is left unbridged",
                toString( tooth.tooth ), toString( nextTooth.tooth ) );
            continue;
        }
        // the smaller offset, not their sum: the band may also narrow to the middle between the margins and the rim
        if ( MR::calcPathMetric( gapPath, bridgeMetric ) <= std::min( tooth.offset, nextTooth.offset ) )
            continue;
        for ( const MR::EdgeId e : gapPath )
        {
            gapBridges.verts.set( mesh.topology.org( e ) );
            gapBridges.verts.set( mesh.topology.dest( e ) );
        }
        // the larger offset holds over the gap, so the ramp to a terminal tooth past it runs over that tooth alone
        const float gapOffset = std::max( tooth.offset, nextTooth.offset );
        const float gapStartCoord = std::clamp(
            arch.getClosestPoint( mesh.points[gapStartVert], nullptr, cArchCoordTolerance ), tooth.archCoord,
            nextTooth.archCoord );
        const float gapEndCoord = std::clamp(
            arch.getClosestPoint( mesh.points[gapEndVert], nullptr, cArchCoordTolerance ), gapStartCoord,
            nextTooth.archCoord );
        gapBridges.gapEndKnots.push_back( { .archCoord = gapStartCoord, .offset = gapOffset } );
        gapBridges.gapEndKnots.push_back( { .archCoord = gapEndCoord, .offset = gapOffset } );
    }
    return gapBridges;
}

std::vector<OffsetKnot> buildOffsetKnots(
    const std::vector<ToothAlongArch>& teethAlongArch, const std::vector<OffsetKnot>& gapEndKnots )
{
    std::vector<OffsetKnot> knots = gapEndKnots;
    for ( const ToothAlongArch& tooth : teethAlongArch )
        knots.push_back( { .archCoord = tooth.archCoord, .offset = tooth.offset } );
    std::ranges::stable_sort( knots, {}, &OffsetKnot::archCoord );
    return knots;
}

// 0 on a crown margin, 1 where the cut belongs; a band narrower than twice the offset is cut at its middle
MR::VertScalars computeBandField(
    const MR::Mesh& mesh, const ScanBoundary& scanBoundary, const MR::VertBitSet& gapBridgeVerts,
    const IArchForm* terminalTeethArch, const std::vector<OffsetKnot>& offsetKnots,
    const RealGingiva::InitialTrimlineParams& params )
{
    // the field crosses 1 within the largest offset of a margin, so farther distances are never needed
    const float largestOffset = std::max( params.marginOffset, params.terminalToothOffset );
    MR::VertScalars distToMargins;
    MR::VertScalars distToRim( mesh.topology.vertSize(), FLT_MAX );
    tbb::parallel_invoke(
        [&]()
        {
            distToMargins = MR::computeSurfaceDistances(
                mesh, scanBoundary.marginVerts | gapBridgeVerts, std::max( 2.f * largestOffset, cMinDistanceRange ) );
        },
        [&]()
        {
            if ( scanBoundary.rimVerts.any() )
                distToRim = MR::computeSurfaceDistances(
                    mesh, scanBoundary.rimVerts, std::max( 3.f * largestOffset, cMinDistanceRange ) );
        } );

    MR::VertScalars bandField( mesh.topology.vertSize(), FLT_MAX );
    MR::BitSetParallelFor(
        mesh.topology.getValidVerts(),
        [&]( const MR::VertId v )
        {
            if ( distToMargins[v] >= FLT_MAX )
                return;
            const bool offsetVaries = terminalTeethArch && distToMargins[v] <= largestOffset;
            const float offset = offsetVaries
                ? offsetAtArchCoord(
                      offsetKnots, terminalTeethArch->getClosestPoint( mesh.points[v], nullptr, cArchCoordTolerance ) )
                : params.marginOffset;
            // a solid scan with no base edge found has distToRim at FLT_MAX, so the offset alone bounds the band
            const float halfBand = 0.5f * ( distToMargins[v] + distToRim[v] );
            bandField[v] = distToMargins[v] / std::max( std::min( offset, halfBand ), cMinOffset );
        } );
    return bandField;
}

struct Isoline
{
    MR::Contour3f points;
    float length = 0.f;
};

// the longest isoline the field offers is the one round all the crowns
std::optional<Isoline> findLongestIsoline( const MR::Mesh& mesh, const MR::VertScalars& bandField )
{
    const MR::IsoLines isolines = MR::extractIsolines( mesh.topology, bandField, 1.f );
    const MR::SurfacePath* longestIsoline = nullptr;
    float longestLength = 0.f;
    for ( const MR::SurfacePath& isoline : isolines )
    {
        const float length = MR::surfacePathLength( mesh, isoline );
        if ( length > longestLength )
        {
            longestLength = length;
            longestIsoline = &isoline;
        }
    }
    Logs::info(
        "Initial trimline: the field offers {} lines, the longest is {:.1f} mm", isolines.size(), longestLength );
    std::optional<Isoline> longest;
    if ( longestIsoline )
        longest = Isoline{ .points = MR::surfacePathToContour3f( mesh, *longestIsoline ), .length = longestLength };
    return longest;
}

struct LineSnapping
{
    const MR::FaceBitSet& lineFaces;
    float scanEdgeLength = 0.f;
    float keyPointSpacing = 0.f;
};

MR::Vector3f pointAtLength(
    const MR::Contour3f& polyline, const std::vector<float>& lengthTo, const size_t segmentEnd, const float length )
{
    const float segmentLength = lengthTo[segmentEnd] - lengthTo[segmentEnd - 1];
    const float segmentShare = segmentLength > 0.f ? ( length - lengthTo[segmentEnd - 1] ) / segmentLength : 0.f;
    return MR::lerp( polyline[segmentEnd - 1], polyline[segmentEnd], segmentShare );
}

std::vector<float> cumulativeLengths( const MR::Contour3f& polyline )
{
    std::vector<float> lengthTo( polyline.size(), 0.f );
    for ( size_t i = 1; i < polyline.size(); ++i )
        lengthTo[i] = lengthTo[i - 1] + ( polyline[i] - polyline[i - 1] ).length();
    return lengthTo;
}

// a closed line as a polyline ending where it starts
struct ClosedLine
{
    MR::Contour3f points;
    std::vector<float> lengthTo;

    float length() const { return lengthTo.empty() ? 0.f : lengthTo.back(); }
};

ClosedLine makeClosedLine( const MR::Contour3f& points )
{
    ClosedLine line{ .points = points };
    if ( !points.empty() && points.front() != points.back() )
        line.points.push_back( points.front() );
    line.lengthTo = cumulativeLengths( line.points );
    return line;
}

// lengthAlong is taken round the loop
MR::Vector3f pointAlongClosedLine( const ClosedLine& line, const float lengthAlong )
{
    float lengthInLoop = std::fmod( lengthAlong, line.length() );
    if ( lengthInLoop < 0.f )
        lengthInLoop += line.length();
    const size_t segmentEnd = std::clamp<size_t>(
        size_t( std::ranges::upper_bound( line.lengthTo, lengthInLoop ) - line.lengthTo.begin() ), 1,
        line.points.size() - 1 );
    return pointAtLength( line.points, line.lengthTo, segmentEnd, lengthInLoop );
}

// mm beyond the offset that the line may cross a tooth's plane from the tooth's ring centre: half a molar, with room
constexpr float cToothReach = 10.f;
// mm; anchors closer along the line than this, or than cAnchorSpacingEdges scan edges, are one
constexpr float cMinAnchorSpacing = 1.f;
constexpr float cAnchorSpacingEdges = 4.f;
// mm; the least spacing of the points spread between anchors far apart
constexpr float cMinFillSpacing = 2.f;

// a plane across the arch the line is anchored at, one key point on its outer side and one on its inner side
struct AnchorPlane
{
    MR::Vector3f origin;
    MR::Vector3f normal;
    MR::Vector3f outward; // away from the arch's middle
};

struct LineAnchor
{
    float lengthAlong = 0.f;
    MR::Vector3f point;
};

// Across each tooth's middle, but a capped terminal one's, and across its contacts when two points per tooth are asked.
std::vector<AnchorPlane> makeAnchorPlanes(
    const std::vector<ToothAlongArch>& teethAlongArch, const IArchForm& arch, const int keyPointsPerTooth,
    const bool terminalTeethCapped )
{
    std::vector<AnchorPlane> planes;
    for ( size_t i = 0; i < teethAlongArch.size(); ++i )
    {
        const ToothAlongArch& tooth = teethAlongArch[i];
        // the middle of a terminal tooth is where its cap is spliced in, which would take or leave the anchor by turns
        const bool isTerminalTooth = i == 0 || i + 1 == teethAlongArch.size();
        if ( !( terminalTeethCapped && isTerminalTooth ) )
            planes.push_back(
                { .origin = tooth.ringCenter,
                  .normal = arch.tangentNorm( tooth.archCoord ),
                  .outward = arch.outerOrthoNorm( tooth.archCoord ) } );
        if ( keyPointsPerTooth < 2 || i + 1 == teethAlongArch.size() )
            continue;
        const ToothAlongArch& nextTooth = teethAlongArch[i + 1];
        const MR::Vector3f toNextTooth = nextTooth.ringCenter - tooth.ringCenter;
        if ( toNextTooth.lengthSq() <= 0.f )
            continue;
        planes.push_back(
            { .origin = 0.5f * ( tooth.ringCenter + nextTooth.ringCenter ),
              .normal = toNextTooth.normalized(),
              .outward = arch.outerOrthoNorm( 0.5f * ( tooth.archCoord + nextTooth.archCoord ) ) } );
    }
    return planes;
}

// the nearest crossing on either side, as the plane also crosses the line across the arch, far from the tooth
void addNearestCrossings(
    const ClosedLine& line, const AnchorPlane& plane, const float reach, std::vector<LineAnchor>& anchors )
{
    std::array<std::optional<LineAnchor>, 2> nearestOnSide;
    std::array<float, 2> nearestDistance{ reach, reach };
    for ( size_t i = 1; i < line.points.size(); ++i )
    {
        const float startHeight = MR::dot( plane.normal, line.points[i - 1] - plane.origin );
        const float endHeight = MR::dot( plane.normal, line.points[i] - plane.origin );
        if ( ( startHeight < 0.f ) == ( endHeight < 0.f ) )
            continue;
        const float share = startHeight / ( startHeight - endHeight );
        const MR::Vector3f crossing = MR::lerp( line.points[i - 1], line.points[i], share );
        const float distance = ( crossing - plane.origin ).length();
        const size_t side = MR::dot( plane.outward, crossing - plane.origin ) >= 0.f ? 0 : 1;
        if ( distance >= nearestDistance[side] )
            continue;
        nearestDistance[side] = distance;
        nearestOnSide[side] =
            LineAnchor{ .lengthAlong = std::lerp( line.lengthTo[i - 1], line.lengthTo[i], share ), .point = crossing };
    }
    for ( const std::optional<LineAnchor>& anchor : nearestOnSide )
        if ( anchor )
            anchors.push_back( *anchor );
}

// in the order of the line; the last one is kept off the first round the loop too
std::vector<LineAnchor> sortAnchorsAlongLine(
    std::vector<LineAnchor> anchors, const float lineLength, const float minAnchorSpacing )
{
    std::ranges::sort( anchors, {}, &LineAnchor::lengthAlong );
    std::vector<LineAnchor> keptAnchors;
    for ( const LineAnchor& anchor : anchors )
        if ( keptAnchors.empty() || anchor.lengthAlong - keptAnchors.back().lengthAlong >= minAnchorSpacing )
            keptAnchors.push_back( anchor );
    if ( keptAnchors.size() > 1 &&
         keptAnchors.front().lengthAlong + lineLength - keptAnchors.back().lengthAlong < minAnchorSpacing )
        keptAnchors.pop_back();
    return keptAnchors;
}

float medianOf( std::vector<float> values )
{
    const auto middle = values.begin() + values.size() / 2;
    std::ranges::nth_element( values, middle );
    return *middle;
}

struct AnchoredKeyPoints
{
    MR::Contour3f points;
    float spacing = 0.f; // mm along the line between neighbouring key points, as a rule
};

// Points where the line crosses the teeth, kept to them as it moves; a long stretch gets more spread evenly over it.
std::optional<AnchoredKeyPoints> anchorKeyPointsToTeeth(
    const MR::Contour3f& isoline, const std::vector<ToothAlongArch>& teethAlongArch, const IArchForm& arch,
    const RealGingiva::InitialTrimlineParams& params, const bool terminalTeethCapped, const float scanEdgeLength )
{
    const ClosedLine line = makeClosedLine( isoline );
    if ( line.points.size() < 3 || line.length() <= 0.f )
        return std::nullopt;
    const float reach = std::max( params.marginOffset, params.terminalToothOffset ) + cToothReach;
    std::vector<LineAnchor> crossings;
    for ( const AnchorPlane& plane :
          makeAnchorPlanes( teethAlongArch, arch, params.keyPointsPerTooth, terminalTeethCapped ) )
        addNearestCrossings( line, plane, reach, crossings );
    const std::vector<LineAnchor> anchors = sortAnchorsAlongLine(
        std::move( crossings ), line.length(), std::max( cMinAnchorSpacing, cAnchorSpacingEdges * scanEdgeLength ) );
    if ( anchors.size() < 3 )
        return std::nullopt;

    std::vector<float> gaps( anchors.size() );
    for ( size_t i = 0; i + 1 < anchors.size(); ++i )
        gaps[i] = anchors[i + 1].lengthAlong - anchors[i].lengthAlong;
    gaps.back() = anchors.front().lengthAlong + line.length() - anchors.back().lengthAlong;
    AnchoredKeyPoints keyPoints{ .spacing = std::max( medianOf( gaps ), cMinFillSpacing ) };
    for ( size_t i = 0; i < anchors.size(); ++i )
    {
        keyPoints.points.push_back( anchors[i].point );
        const int filledCount = int( std::round( gaps[i] / keyPoints.spacing ) ) - 1;
        for ( int k = 1; k <= filledCount; ++k )
            keyPoints.points.push_back( pointAlongClosedLine(
                line, anchors[i].lengthAlong + gaps[i] * float( k ) / float( filledCount + 1 ) ) );
    }
    Logs::info(
        "Initial trimline: {} key points anchored to {} teeth, {} more between them", anchors.size(),
        teethAlongArch.size(), keyPoints.points.size() - anchors.size() );
    return keyPoints;
}

// empty when the polyline is no longer than the two cuts together
MR::Contour3f cutPolylineEnds( const MR::Contour3f& polyline, const float cutLength )
{
    if ( cutLength <= 0.f || polyline.size() < 2 )
        return polyline;
    const std::vector<float> lengthTo = cumulativeLengths( polyline );
    const float keptFinish = lengthTo.back() - cutLength;

    MR::Contour3f keptPolyline;
    if ( keptFinish <= cutLength )
        return keptPolyline;
    for ( size_t i = 1; i < polyline.size(); ++i )
    {
        if ( lengthTo[i] <= cutLength )
            continue;
        if ( keptPolyline.empty() )
            keptPolyline.push_back( pointAtLength( polyline, lengthTo, i, cutLength ) );
        if ( lengthTo[i] >= keptFinish )
        {
            keptPolyline.push_back( pointAtLength( polyline, lengthTo, i, keptFinish ) );
            break;
        }
        keptPolyline.push_back( polyline[i] );
    }
    return keptPolyline;
}

MR::VertBitSet closeLineBehindTerminalTeeth(
    RealGingiva::InitialTrimline& trimline, const MR::Mesh& mesh, const std::vector<ToothAlongArch>& teethAlongArch,
    const IArchForm& arch, const RealGingiva::ToothMarginGetter& terminalToothMargin,
    const RealGingiva::InitialTrimlineParams& params, const LineSnapping& snapping )
{
    MR::VertBitSet capKeyVerts( mesh.topology.vertSize() );
    const RealGingiva::TerminalCapParams capParams{
        .toothOffset = params.terminalToothOffset,
        // as far out as a key point the scan gave behind the tooth could stand, a few edges off the ring at offset 0
        .reachBeyondRing = 2.f * std::max( params.marginOffset, cCapReachEdges * snapping.scanEdgeLength ),
        .pointSpacing = snapping.scanEdgeLength };
    for ( const bool atArchStart : { true, false } )
    {
        const ToothAlongArch& terminal = atArchStart ? teethAlongArch.front() : teethAlongArch.back();
        const MR::Contour3f toothMargin = terminalToothMargin ? terminalToothMargin( terminal.tooth ) : MR::Contour3f{};
        auto cap = RealGingiva::makeTerminalCap(
            mesh, trimline.marginVerts[terminal.tooth], terminal.tooth, arch, terminal.archCoord, atArchStart,
            toothMargin.empty() ? nullptr : &toothMargin, capParams );
        if ( !cap )
            continue;
        std::vector<MR::VertId> capVerts = snapToLineVerts(
            mesh, resamplePolyline( cutPolylineEnds( cap->points, params.capEndCut ), snapping.keyPointSpacing ),
            snapping.lineFaces, snapping.scanEdgeLength );
        MR::VertBitSet thisCapKeyVerts( mesh.topology.vertSize() );
        for ( const MR::VertId v : capVerts )
            thisCapKeyVerts.set( v );
        if ( capVerts.size() >= 2 &&
             RealGingiva::spliceTerminalCap( trimline.keyVerts, mesh, *cap, std::move( capVerts ), params.capEndCut ) )
            capKeyVerts |= thisCapKeyVerts;
        else
            Logs::warn(
                "Initial trimline: the line behind terminal tooth {} is left as the scan gives it",
                toString( terminal.tooth ) );
        trimline.terminalCaps.push_back( std::move( *cap ) );
    }
    return capKeyVerts;
}

// The tooth's margin as the fake gingiva finds it on the tooth mesh, placed where the zero stage has the tooth.
DentalContainer<MR::Contour3f> calcZeroStageToothMargins(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    DentalContainer<MR::Contour3f> margins =
        SI::calculateMargins( DataModel::getTeeth( jawPair, jawType, DataModel::ExactToothType::Any ) );
    for ( auto margin : margins )
    {
        const MR::AffineXf3f toothXf = DataModel::calcToothStageTransform( jawPair, margin.id(), 0 );
        for ( MR::Vector3f& point : *margin )
            point = toothXf( point );
    }
    return margins;
}

std::vector<MR::VertId> findKeyVertsAt(
    const MR::Mesh& gingivaScanMesh, const std::vector<MR::Vector3f>& keyPoints, const MR::VertBitSet& forbiddenVerts )
{
    const MR::MeshTopology& topology = gingivaScanMesh.topology;
    // every vertex of an allowed face is allowed, so the closest vertex of a projection is too
    const MR::FaceBitSet allowedFaces = topology.getValidFaces() - MR::getIncidentFaces( topology, forbiddenVerts );
    std::vector<MR::VertId> keyVerts;
    keyVerts.reserve( keyPoints.size() );
    for ( const MR::Vector3f& keyPoint : keyPoints )
    {
        const MR::MeshProjectionResult projection = gingivaScanMesh.projectPoint( keyPoint, FLT_MAX, &allowedFaces );
        if ( !projection )
            continue;
        const MR::VertId keyVert = gingivaScanMesh.getClosestVertex( projection.mtp( gingivaScanMesh.topology ) );
        if ( keyVerts.empty() || keyVerts.back() != keyVert )
            keyVerts.push_back( keyVert );
    }
    if ( keyVerts.size() > 1 && keyVerts.front() == keyVerts.back() )
        keyVerts.pop_back();
    return keyVerts;
}

} // namespace

namespace RealGingiva
{

MR::Expected<InitialTrimline> buildInitialTrimline(
    const MR::Mesh& gingivaScanMesh, const MR::Mesh& jawScanMesh,
    const DentalContainer<MR::FaceBitSet>& toothAreasOnScan, const IArchForm* arch,
    const ToothMarginGetter& terminalToothMargin, const InitialTrimlineParams& params )
{
    // Step 1: tell the crown holes of the scan from its outer rim
    const ToothOfPoint toothOfPoint = mapCrownBordersByPoint( jawScanMesh, toothAreasOnScan );
    if ( toothOfPoint.empty() )
        return MR::unexpected( "The jaw scan carries no crown regions to tell the gingiva scan's holes apart" );

    const MR::MeshTopology& topology = gingivaScanMesh.topology;
    InitialTrimline result{ .params = params };
    const MR::VertBitSet scanBoundaryVerts = topology.findBdVerts();
    ScanBoundary scanBoundary =
        splitScanBoundary( gingivaScanMesh, scanBoundaryVerts, toothOfPoint, result.marginVerts );
    if ( result.marginVerts.empty() )
        return MR::unexpected( "No hole of the gingiva scan matches a crown region of the jaw scan" );
    if ( scanBoundary.rimVerts.none() )
    {
        scanBoundary.rimVerts = findBaseEdgeVerts( gingivaScanMesh, scanBoundary.marginVerts, params );
        Logs::info(
            "Initial trimline: the gingiva scan is solid, {} vertices of its base edge stand for its rim",
            scanBoundary.rimVerts.count() );
    }

    // Step 2: bar the islands, not the rim, which would bar the one-triangle way behind a last molar
    const MR::FaceBitSet islandFaces =
        topology.getValidFaces() - MR::MeshComponents::getLargestComponent( gingivaScanMesh );
    result.forbiddenVerts = MR::getIncidentVerts( topology, islandFaces );

    // Step 3: order the teeth along the arch to find the gaps and the terminal teeth
    std::optional<std::vector<ToothAlongArch>> teethAlongArch;
    if ( arch && result.marginVerts.count() >= 2 )
        teethAlongArch = orderTeethAlongArch( gingivaScanMesh, result.marginVerts, *arch, params );
    if ( params.terminalTooth && !teethAlongArch )
        Logs::warn( "Initial trimline: no arch or fewer than two teeth, the terminal teeth get no treatment" );
    const bool treatTerminalTeeth = params.terminalTooth && teethAlongArch;

    // Step 4: the line is the longest isoline of the offset from the crowns and the bridges across the gaps
    const GapBridges gapBridges = teethAlongArch
        ? findGapBridges( gingivaScanMesh, scanBoundary, result.marginVerts, *teethAlongArch, *arch )
        : GapBridges{ .verts = MR::VertBitSet( topology.vertSize() ) };
    const MR::VertScalars bandField = computeBandField(
        gingivaScanMesh, scanBoundary, gapBridges.verts, treatTerminalTeeth ? arch : nullptr,
        treatTerminalTeeth ? buildOffsetKnots( *teethAlongArch, gapBridges.gapEndKnots ) : std::vector<OffsetKnot>{},
        params );
    const std::optional<Isoline> trimlineIsoline = findLongestIsoline( gingivaScanMesh, bandField );
    if ( !trimlineIsoline )
    {
        Logs::error( "Initial trimline: no line runs around the crowns of the gingiva scan" );
        return result; // the rings are still worth handing back: the line can be drawn by hand
    }

    // Step 5: key points at the teeth or evenly, snapped to vertices clear of the rim and the islands
    const float scanEdgeLength = std::max( gingivaScanMesh.averageEdgeLength(), cMinScanEdgeLength );
    std::optional<AnchoredKeyPoints> anchoredKeyPoints;
    if ( teethAlongArch && params.keyPointsPerTooth > 0 )
        anchoredKeyPoints = anchorKeyPointsToTeeth(
            trimlineIsoline->points, *teethAlongArch, *arch, params, treatTerminalTeeth, scanEdgeLength );
    const MR::FaceBitSet lineFaces = findLineFaces( topology, scanBoundaryVerts, result.forbiddenVerts );
    const LineSnapping snapping{
        .lineFaces = lineFaces,
        .scanEdgeLength = scanEdgeLength,
        .keyPointSpacing = anchoredKeyPoints
            ? anchoredKeyPoints->spacing
            : trimlineIsoline->length / float( std::max<size_t>( params.controllersAmount, 3 ) ) };
    result.keyVerts = snapToLineVerts(
        gingivaScanMesh,
        anchoredKeyPoints ? anchoredKeyPoints->points
                          : resamplePolyline( trimlineIsoline->points, snapping.keyPointSpacing ),
        lineFaces, snapping.scanEdgeLength );
    if ( result.keyVerts.size() > 1 && result.keyVerts.front() == result.keyVerts.back() )
        result.keyVerts.pop_back();
    // Step 6: drop the spikes
    TrimlineUtils::dropSharpTurns(
        result.keyVerts, gingivaScanMesh, params.minTurnAngleDeg, result.keyVerts.size() / 4 );

    // Step 7: close the line behind the terminal teeth; after step 6, as the cap's turns are the tooth's own
    if ( treatTerminalTeeth && result.keyVerts.size() >= 3 )
    {
        const MR::VertBitSet capKeyVerts = closeLineBehindTerminalTeeth(
            result, gingivaScanMesh, *teethAlongArch, *arch, terminalToothMargin, params, snapping );
        // Step 8: the spikes where the line passes into a cap and back, which step 6 never saw
        if ( params.dropSharpTurnsAtCaps && capKeyVerts.any() )
        {
            const size_t droppedCount = TrimlineUtils::dropSharpTurnsBesideFixed(
                result.keyVerts, capKeyVerts, gingivaScanMesh, params.minTurnAngleDeg, result.keyVerts.size() / 4 );
            Logs::info(
                "Initial trimline: {} key points dropped where the line meets the terminal caps", droppedCount );
        }
    }

    if ( result.keyVerts.size() < 3 )
    {
        Logs::error( "Initial trimline: the line came out with {} points", result.keyVerts.size() );
        result.keyVerts.clear();
    }
    Logs::info(
        "Initial trimline: gingiva scan of {} faces, {} crown rings against {} rim verts, {} key points",
        topology.numValidFaces(), result.marginVerts.count(), scanBoundary.rimVerts.count(), result.keyVerts.size() );
    return result;
}

MR::Expected<TrimlineSources> collectTrimlineSources(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    const auto jawScan = DataModel::getJawScan( jawPair, jawType );
    const auto gingivaScan = DataModel::getGingivaScan( jawPair, jawType );
    if ( !jawScan || !jawScan->meshPtr() || !gingivaScan || !gingivaScan->meshPtr() )
        return MR::unexpected(
            fmt::format( "The {} jaw has no gingiva scan to lay the line on", toString( jawType ) ) );
    const auto arch = DataModel::getArch( jawPair, jawType );
    // the scans, the arch and the teeth share the jaw's frame: a scan object's own xf is never set
    return TrimlineSources{
        .gingivaScanMesh = gingivaScan->sharedMesh(),
        .jawScanMesh = jawScan->sharedMesh(),
        .toothAreasOnScan = jawScan->getTeethArea(),
        .archForm = arch ? arch->getArchForm() : nullptr,
        .zeroStageToothMargins = calcZeroStageToothMargins( jawPair, jawType ) };
}

MR::Expected<InitialTrimline> buildInitialTrimline(
    const TrimlineSources& sources, const InitialTrimlineParams& params )
{
    const ToothMarginGetter terminalToothMargin = [&sources]( const ToothID toothId )
    {
        return sources.zeroStageToothMargins.index()[toothId] ? sources.zeroStageToothMargins[toothId]
                                                              : MR::Contour3f{};
    };
    return buildInitialTrimline(
        *sources.gingivaScanMesh, *sources.jawScanMesh, sources.toothAreasOnScan, sources.archForm.get(),
        terminalToothMargin, params );
}

MR::Expected<InitialTrimline> buildInitialTrimline(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const InitialTrimlineParams& params )
{
    auto sources = collectTrimlineSources( jawPair, jawType );
    if ( !sources )
        return MR::unexpected( std::move( sources.error() ) );
    return buildInitialTrimline( *sources, params );
}

MR::Expected<InitialTrimline> restoreTrimline(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DataModel::RealGingivaTrimline& savedTrimline )
{
    auto trimline = buildInitialTrimline( jawPair, jawType, savedTrimline.params );
    if ( !trimline )
        return trimline;
    const auto gingivaScan = DataModel::getGingivaScan( jawPair, jawType );
    if ( !restoreKeyVerts( *gingivaScan->meshPtr(), savedTrimline, *trimline ) )
        Logs::warn(
            "Real gingiva of the {} jaw: the saved line points are not left on the scan, the automatic line is laid "
            "out instead",
            toString( jawType ) );
    return trimline;
}

bool restoreKeyVerts(
    const MR::Mesh& gingivaScanMesh, const DataModel::RealGingivaTrimline& savedTrimline, InitialTrimline& trimline )
{
    if ( savedTrimline.params != trimline.params )
        return false;
    std::vector<MR::VertId> savedKeyVerts =
        findKeyVertsAt( gingivaScanMesh, savedTrimline.keyPoints, trimline.forbiddenVerts );
    if ( savedKeyVerts.size() < 3 )
        return false;
    trimline.keyVerts = std::move( savedKeyVerts );
    return true;
}

DataModel::RealGingivaTrimline makeSavedTrimline( const MR::Mesh& gingivaScanMesh, const InitialTrimline& trimline )
{
    DataModel::RealGingivaTrimline savedTrimline{ .params = trimline.params };
    savedTrimline.keyPoints.reserve( trimline.keyVerts.size() );
    for ( const MR::VertId v : trimline.keyVerts )
        savedTrimline.keyPoints.push_back( gingivaScanMesh.points[v] );
    return savedTrimline;
}

} // namespace RealGingiva
