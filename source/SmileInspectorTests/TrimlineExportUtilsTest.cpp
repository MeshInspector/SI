#include "DentalGeometry/TrimlineDentalUtils.h"

#include "MRMesh/MRCube.h"
#include "MRMesh/MRMarkedContour.h"
#include "MRMesh/MRPointCloud.h"

#include <gtest/gtest.h>

TEST( SmileInspectorTests_TrimlineExportUtils, NormalsBetweenKeyPointsAreInterpolatedFromTheirTwoNeighbours )
{
    const MR::Mesh cube = MR::makeCube();
    // the key points lie on the top, the side and the top again; the points between them are never projected
    MR::MarkedContour3f markedContour{
        .contour =
            { MR::Vector3f( 0.f, 0.f, 0.5f ), MR::Vector3f( 9.f, 9.f, 9.f ), MR::Vector3f( 0.5f, 0.f, 0.f ),
              MR::Vector3f( 9.f, 9.f, 9.f ), MR::Vector3f( 9.f, 9.f, 9.f ), MR::Vector3f( 0.f, 0.f, 0.5f ) },
        .marks = MR::BitSet( 6 ) };
    markedContour.marks.set( 0 );
    markedContour.marks.set( 2 );
    markedContour.marks.set( 5 );
    const auto normals = TrimlineExportUtils::computeTrimlineNormalsWithInterpolation(
        cube, markedContour, cube.topology.getValidFaces(), 0 );
    ASSERT_TRUE( normals.has_value() );
    ASSERT_EQ( normals->points.size(), 6u );

    const MR::Vector3f top = MR::Vector3f::plusZ();
    const MR::Vector3f side = MR::Vector3f::plusX();
    const std::vector<MR::Vector3f> expectedNormals{
        top, MR::lerp( top, side, 0.5f ), side, MR::lerp( side, top, 1.f / 3.f ), MR::lerp( side, top, 2.f / 3.f ),
        top };
    for ( size_t pointIndex = 0; pointIndex < expectedNormals.size(); ++pointIndex )
    {
        EXPECT_EQ( normals->points[MR::VertId( pointIndex )], markedContour.contour[pointIndex] );
        EXPECT_LT( ( normals->normals[MR::VertId( pointIndex )] - expectedNormals[pointIndex] ).length(), 1e-5f )
            << pointIndex;
    }
}

TEST( SmileInspectorTests_TrimlineExportUtils, NormalsNeedTheFirstAndTheLastPointsMarked )
{
    const MR::Mesh cube = MR::makeCube();
    MR::MarkedContour3f markedContour{
        .contour = { MR::Vector3f( 0.f, 0.f, 0.5f ), MR::Vector3f( 0.5f, 0.f, 0.f ) }, .marks = MR::BitSet( 2 ) };
    markedContour.marks.set( 0 );
    EXPECT_FALSE(
        TrimlineExportUtils::computeTrimlineNormalsWithInterpolation(
            cube, markedContour, cube.topology.getValidFaces(), 0 )
            .has_value() );
}
