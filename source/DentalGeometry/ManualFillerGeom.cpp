#include "ManualFillerGeom.h"

#include "DataModel/FillerData.h"

#include "Geometry/ContourUtils.h"
#include "Geometry/GeometryDumper.h"

#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMapOrHashMap.h"
#include "MRMesh/MRMarkedContour.h"
#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRMeshRelax.h"
#include "MRMesh/MRMeshSubdivide.h"
#include "MRMesh/MRPositionVertsSmoothly.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRingIterator.h"

static MR::Mesh sMakeMesh( const MR::Contour3f& contourA, const MR::Contour3f& contourB )
{
    GeometryDumper& dumper = GeometryDumper::getInstance();
    dumper.configureDump();
    constexpr bool doDump = false;

    MR::Mesh sideA;
    MR::EdgeId eA = sideA.addSeparateEdgeLoop( contourA );
    MR::fillHoleTrivially( sideA, eA );

    MR::Mesh sideB;
    MR::EdgeId eB = sideB.addSeparateEdgeLoop( contourB );
    MR::fillHoleTrivially( sideB, eB );

    MR::Vector3f a2b = sideB.findCenterFromPoints() - sideA.findCenterFromPoints();

    if ( MR::dot( MR::Vector3f( sideA.dirArea() ), a2b ) > 0.f )
    {
        sideA.topology.flipOrientation();
    }

    if ( MR::dot( MR::Vector3f( sideB.dirArea() ), a2b ) < 0.f )
    {
        sideB.topology.flipOrientation();
    }

    MR::Mesh filler = sideA;
    filler.addMesh( sideB );

    MR::FaceBitSet fbvDegBand;
    for ( MR::EdgeId e : filler.topology.findHoleRepresentiveEdges() )
    {
        // to have no issues with border subdividing
        MR::makeDegenerateBandAroundHole( filler, e, &fbvDegBand );
    }
    std::vector<MR::EdgeId> holesToStitch = filler.topology.findHoleRepresentiveEdges();
    assert( holesToStitch.size() == 2 );

    dumper.dumpMesh( doDump, filler, "filler_no_stitch", __LINE__ );

    MR::FaceBitSet fbvNew;

    MR::StitchHolesParams stitchParams;
    stitchParams.outNewFaces = &fbvNew;
    stitchParams.metric = MR::getVerticalStitchMetricEdgeBased( filler, a2b.normalized() );
    MR::stitchHoles( filler, holesToStitch.front(), holesToStitch.back(), stitchParams );

    dumper.dumpMesh( doDump, filler, "filler_stitched", __LINE__ );

    MR::SubdivideSettings subdivideParams;
    subdivideParams.maxEdgeLen = 0.5f; // mm
    subdivideParams.maxDeviationAfterFlip = 0.01f; // mm, it should not be very permissive to keep form
    subdivideParams.maxEdgeSplits = 1'000'000;
    // subdivideParams.subdivideBorder = false;
    // subdivideParams.maxSplittableTriAspectRatio = 250; //for subdivideBorder = false
    subdivideParams.region = &fbvNew;
    MR::subdivideMesh( filler, subdivideParams );

    fbvNew |= fbvDegBand;

    dumper.dumpMesh( doDump, filler, "filler_subdivided", __LINE__ );

    MR::VertBitSet vbvSmooth = MR::getInnerVerts( filler.topology, fbvNew );
    // MR::VertBitSet vbvBoundary = MR::getBoundaryVerts( filler.topology, &fbvNew );

    MR::MeshRelaxParams relaxParams;
    relaxParams.iterations = 25;
    relaxParams.force = 0.5f;
    relaxParams.region = &vbvSmooth;

    MR::relaxKeepVolume( filler, relaxParams );

    dumper.dumpMesh( doDump, filler, "filler_relaxed", __LINE__ );
    return filler;
}

MR::Mesh makeManualFillerMeshFromContours(
    const MR::Contour3f& contourA, const MR::AffineXf3f& xfA, const MR::Contour3f& contourB, const MR::AffineXf3f& xfB )
{
    MR::Contour3f contourTransformedA = contourA;
    for ( auto& p : contourTransformedA )
    {
        p = xfA( p );
    }

    MR::Contour3f contourTransformedB = contourB;
    for ( auto& p : contourTransformedB )
    {
        p = xfB( p );
    }

    return sMakeMesh( contourTransformedA, contourTransformedB );
}

MR::Mesh makeManualFillerMesh( const DataModel::FillerData& filler, const int stageIndex )
{
    auto [id1, id2] = filler.getToothPairId();
    auto xf1 = filler.data.sideA.isToothLocal
        ? DataModel::calcToothStageTransform( DataModel::getActiveJawPair(), id1, stageIndex )
        : MR::AffineXf3f();
    auto xf2 = filler.data.sideB.isToothLocal
        ? DataModel::calcToothStageTransform( DataModel::getActiveJawPair(), id2, stageIndex )
        : MR::AffineXf3f();

    if ( filler.data.sideI.contourPoints.empty() )
    {
        return makeManualFillerMeshFromContours(
            filler.data.sideA.contourPoints, xf1, filler.data.sideB.contourPoints, xf2 );
    }
    else
    {
        MR::Vector3f cA = ContourUtils::getCenterFromPoints( filler.data.sideA.contourPoints );
        MR::Vector3f cB = ContourUtils::getCenterFromPoints( filler.data.sideB.contourPoints );
        auto xfI = makeIntermediateContourXf( cA, xf1, cB, xf2 );
        return makeManualFillerMeshFromContours3(
            filler.data.sideA.contourPoints, xf1, filler.data.sideB.contourPoints, xf2, filler.data.sideI.contourPoints,
            xfI );
    }
}

static MR::Mesh sMakeMesh3(
    const MR::Contour3f& contourA, const MR::Contour3f& contourI, const MR::Contour3f& contourB )
{
    GeometryDumper& dumper = GeometryDumper::getInstance();
    dumper.configureDump();
    constexpr bool doDump = false;

    MR::Mesh sideA;
    MR::EdgeId eA = sideA.addSeparateEdgeLoop( contourA );
    MR::fillHoleTrivially( sideA, eA );

    MR::Mesh sideB;
    MR::EdgeId eB = sideB.addSeparateEdgeLoop( contourB );
    MR::fillHoleTrivially( sideB, eB );

    MR::Vector3f a2b = sideB.findCenterFromPoints() - sideA.findCenterFromPoints();

    if ( MR::dot( MR::Vector3f( sideA.dirArea() ), a2b ) > 0.f )
    {
        sideA.topology.flipOrientation();
    }

    if ( MR::dot( MR::Vector3f( sideB.dirArea() ), a2b ) < 0.f )
    {
        sideB.topology.flipOrientation();
    }

    // Intermediate section
    MR::Mesh sideI;
    MR::EdgeId eI = sideI.addSeparateEdgeLoop( contourI );
    MR::fillHoleTrivially( sideI, eI );

    if ( MR::dot( MR::Vector3f( sideI.dirArea() ), a2b ) < 0.f )
    {
        sideI.topology.flipOrientation();
    }

    MR::Mesh filler = sideA;
    const MR::VertBitSet sideABorderPointsVBV =
        MR::getBoundaryVerts( filler.topology ); // just  A side added at the moment

    MR::FaceMap fMapI;
    filler.addMesh( sideI, &fMapI );

    const MR::FaceBitSet mergedIntermediateFbv = sideI.topology.getValidFaces().getMapping( fMapI );
    const MR::VertBitSet vbvIntermediatePoints = MR::getBoundaryVerts( filler.topology, &mergedIntermediateFbv );

    dumper.dumpMesh( doDump, sideA, "sideA", __LINE__ );
    dumper.dumpMesh( doDump, sideB, "sideB", __LINE__ );
    dumper.dumpMesh( doDump, sideI, "sideI", __LINE__ );
    dumper.dumpMesh( doDump, filler, "filler0", __LINE__ );
    dumper.dumpVBV( doDump, vbvIntermediatePoints, filler, "IntermediateVBV", __LINE__ );

    std::vector<MR::EdgeId> holesToStitch = filler.topology.findHoleRepresentiveEdges();
    assert( holesToStitch.size() == 2 );

    dumper.dumpMesh( doDump, filler, "filler_no_stitch", __LINE__ );

    MR::FaceBitSet fbvNew;
    MR::StitchHolesParams stitchParams;
    stitchParams.outNewFaces = &fbvNew;
    stitchParams.metric = MR::getVerticalStitchMetricEdgeBased( filler, a2b.normalized() );
    MR::stitchHoles( filler, holesToStitch.front(), holesToStitch.back(), stitchParams );

    dumper.dumpMesh( doDump, filler, "filler_stitched", __LINE__ );

    // Now delete intermediate section
    filler.topology.deleteFaces( mergedIntermediateFbv );

    // And make a new stitch
    MR::VertMap vMapB;
    filler.addMesh( sideB, nullptr, &vMapB );
    const MR::VertBitSet sideBBorderPointsVBV = sideB.topology.findBdVerts().getMapping( vMapB );

    std::vector<MR::EdgeId> holesToStitch2 = filler.topology.findHoleRepresentiveEdges();
    assert( holesToStitch2.size() == 2 );

    dumper.dumpMesh( doDump, filler, "filler_no_stitch2", __LINE__ );

    MR::stitchHoles( filler, holesToStitch2.front(), holesToStitch2.back(), stitchParams );
    dumper.dumpMesh( doDump, filler, "filler_stitched2", __LINE__ );

    MR::UndirectedEdgeBitSet ueEdgesIntermediate;
    std::vector<std::pair<MR::EdgeId, MR::EdgeId>> edgePairsToMakeSplines;
    edgePairsToMakeSplines.reserve( 2 * vbvIntermediatePoints.count() ); // anyway no big numbers

    for ( MR::VertId v : vbvIntermediatePoints )
    {
        std::vector<MR::EdgeId> aToIntermediate;
        std::vector<MR::EdgeId> intermediateToB;

        for ( MR::EdgeId e : MR::orgRing( filler.topology, v ) )
        {
            MR::VertId vDest = filler.topology.dest( e );
            if ( sideABorderPointsVBV.test( vDest ) )
            {
                aToIntermediate.emplace_back( e.sym() );
            }
            else if ( sideBBorderPointsVBV.test( vDest ) )
            {
                intermediateToB.emplace_back( e );
            }
            else
            {
                ueEdgesIntermediate.autoResizeSet( e.undirected(), true );
            }
        }

        // We can make better selection probably
        std::pair<MR::EdgeId, MR::EdgeId> basePair = { aToIntermediate.front(), intermediateToB.front() };
        edgePairsToMakeSplines.emplace_back( basePair );
    }

    MR::UndirectedEdgeBitSet splinedEdges;

    for ( const auto& [e1, e2] : edgePairsToMakeSplines )
    {
        const MR::VertId v1 = filler.topology.org( e1 );
        const MR::VertId v2 = filler.topology.dest( e1 );
        assert( v2 == filler.topology.org( e2 ) );
        const MR::VertId v3 = filler.topology.dest( e2 );
        const MR::Vector3f& p1 = filler.points[v1];
        const MR::Vector3f& p2 = filler.points[v2];
        const MR::Vector3f& p3 = filler.points[v3];
        MR::Contour3f basePoints = { p1, p2, p3 };

        MR::SplineSettings splineSettings;
        splineSettings.samplingStep = 0.25f; // mm;
        MR::MarkedContour3f spline = MR::makeSpline( basePoints, splineSettings );

        int controlPointsPassed = 0;
        MR::EdgeId currentEdge = e1;
        for ( size_t i = 0; i < spline.contour.size(); ++i )
        {
            if ( spline.marks.test( MR::VertId( i ) ) )
            {
                ++controlPointsPassed;
                if ( controlPointsPassed == 2 )
                {
                    splinedEdges.autoResizeSet( currentEdge.undirected() ); // last splined part on initial e1;
                    currentEdge = e2;
                }
            }

            if ( !spline.marks.test( MR::VertId( i ) ) )
            {
                // Splitting edge with new point
                const MR::Vector3f& pointToAdd = spline.contour[i];
                MR::EdgeId eNew = filler.splitEdge( currentEdge, pointToAdd, &fbvNew );
                splinedEdges.autoResizeSet( eNew, true );
            }
        }

        splinedEdges.autoResizeSet( currentEdge.undirected() ); // last splined part on initial e2;
    }

    dumper.dumpMesh( doDump, filler, "filler_side_edges_split", __LINE__ );
    dumper.dumpEdges( doDump, filler, splinedEdges, "splinedEdges", __LINE__ );
    dumper.dumpEdges( doDump, filler, ueEdgesIntermediate, "ueEdgesIntermediate", __LINE__ );

    MR::UndirectedEdgeBitSet ubvKeep = splinedEdges | ueEdgesIntermediate;
    filler.topology.deleteFaces( fbvNew, &ubvKeep );

    dumper.dumpMesh( doDump, filler, "filler_side_edges_split_with_holes", __LINE__ );

    MR::FaceBitSet fbvFilled;
    MR::FillHoleParams fillParams;
    // fillParams.makeDegenerateBand = true;//depends
    fillParams.smoothBd = false;
    fillParams.outNewFaces = &fbvFilled;
    fillParams.metric = MR::getUniversalMetric( filler );

    MR::fillHoles( filler, filler.topology.findHoleRepresentiveEdges(), fillParams );
    dumper.dumpMesh( doDump, filler, "filler_refilled", __LINE__ );

    MR::VertBitSet vbvSmooth = MR::getInnerVerts( filler.topology, fbvFilled );
    vbvSmooth -= vbvIntermediatePoints;

    {
        MR::MeshRelaxParams relaxParams;
        relaxParams.iterations = 10;
        relaxParams.force = 0.5f;
        relaxParams.region = &vbvSmooth;

        MR::relax( filler, relaxParams );

        // just a minor touch for intermediate points
        // (with flat shading)
        vbvSmooth = vbvIntermediatePoints;
        MR::relaxKeepVolume( filler, relaxParams );

        MR::expand( filler.topology, vbvSmooth );
        relaxParams.iterations = 1;
        MR::relaxKeepVolume( filler, relaxParams );

        relaxParams.iterations = 1;
    }

    dumper.dumpMesh( doDump, filler, "filler_relaxed", __LINE__ );

    return filler;
}

MR::Mesh makeManualFillerMeshFromContours3(
    const MR::Contour3f& contourA, const MR::AffineXf3f& xfA, const MR::Contour3f& contourB, const MR::AffineXf3f& xfB,
    const MR::Contour3f& contourI, const MR::AffineXf3f& xfI )
{
    MR::Contour3f contourTransformedA = contourA;
    for ( auto& p : contourTransformedA )
    {
        p = xfA( p );
    }

    MR::Contour3f contourTransformedB = contourB;
    for ( auto& p : contourTransformedB )
    {
        p = xfB( p );
    }

    MR::Contour3f contourTransformedI = contourI;
    for ( auto& p : contourTransformedI )
    {
        p = xfI( p );
    }

    return sMakeMesh3( contourTransformedA, contourTransformedI, contourTransformedB );
}

MR::AffineXf3f makeIntermediateContourXf(
    const MR::Vector3f& cA, const MR::AffineXf3f& xfA, const MR::Vector3f& cB, const MR::AffineXf3f& xfB )
{
    MR::Vector3f p0 = 0.5f * ( cA + cB );
    MR::Vector3f pTransformed = 0.5f * ( xfA( cA ) + xfB( cB ) );

    MR::Matrix3f m = MR::Quaternionf::slerp( xfA.A, xfB.A, 0.5f );

    return MR::AffineXf3f::translation( pTransformed ) * MR::AffineXf3f::linear( m ) *
        MR::AffineXf3f::translation( -p0 );
}
