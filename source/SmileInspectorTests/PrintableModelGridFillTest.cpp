#include "DentalGeometry/PrintableModelUtils.h"

#include "MRMesh/MRCube.h"
#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRMesh.h"
#include "MRVoxels/MRFillingSurface.h"

#include <gtest/gtest.h>

namespace
{

MR::FillingSurface::TPMS::MeshParams sGridParams()
{
    MR::FillingSurface::TPMS::MeshParams gridParams;
    gridParams.type = MR::FillingSurface::TPMS::Type::ThickGyroid;
    gridParams.iso = 0.5f;
    gridParams.frequency = 0.1f;
    gridParams.resolution = 20.f;
    gridParams.decimate = true;
    return gridParams;
}

// the inner side of a hollow model is a closed surface turned inside out
MR::Mesh sInnerSide()
{
    MR::Mesh innerSide = MR::makeSphere( { .radius = 12.f, .numMeshVertices = 2000 } );
    innerSide.topology.flipOrientation();
    return innerSide;
}

} // namespace

TEST( SmileInspectorTests_PrintableModelGridFill, TheUnshiftedSpongeBuildsWhatMeshLibFillBuilds )
{
    const MR::Mesh innerSide = sInnerSide();
    const auto filledByMeshLib = MR::FillingSurface::TPMS::fill( innerSide, sGridParams() );
    const auto filledByOwnSponge = CaseExport::fillWithShiftedSponge( innerSide, sGridParams(), 0.f );
    ASSERT_TRUE( filledByMeshLib.has_value() );
    ASSERT_TRUE( filledByOwnSponge.has_value() );

    ASSERT_EQ( filledByMeshLib->topology.numValidFaces(), filledByOwnSponge->topology.numValidFaces() );
    ASSERT_EQ( filledByMeshLib->points.size(), filledByOwnSponge->points.size() );
    for ( const auto v : filledByMeshLib->topology.getValidVerts() )
        ASSERT_EQ( filledByMeshLib->points[v], filledByOwnSponge->points[v] );
}

TEST( SmileInspectorTests_PrintableModelGridFill, TheShiftedSpongeMovesTheGrid )
{
    const MR::Mesh innerSide = sInnerSide();
    const auto unshifted = CaseExport::fillWithShiftedSponge( innerSide, sGridParams(), 0.f );
    const auto shifted = CaseExport::fillWithShiftedSponge( innerSide, sGridParams(), 0.3f );
    ASSERT_TRUE( unshifted.has_value() );
    ASSERT_TRUE( shifted.has_value() );
    EXPECT_NE( unshifted->volume(), shifted->volume() );
}

TEST( SmileInspectorTests_PrintableModelGridFill, TheScrapCleanupKeepsAppendedShellsAndDropsPockets )
{
    MR::Mesh mesh;
    const auto addPart = [&mesh]( const MR::Mesh& part )
    {
        const int first = int( mesh.topology.faceSize() );
        mesh.addMesh( part );
        return std::pair( first, int( mesh.topology.faceSize() ) );
    };
    const auto cube = []( const float size, const MR::Vector3f& corner )
    {
        return MR::makeCube( MR::Vector3f::diagonal( size ), corner );
    };

    const auto appended = addPart( cube( 1.f, { 5.f, 0.f, 0.f } ) );
    MR::Mesh pocketMesh = cube( 1.f, { 0.f, 5.f, 0.f } );
    pocketMesh.topology.flipOrientation();
    const auto pocket = addPart( pocketMesh );
    const auto innerPiece = addPart( cube( 1.f, { 0.f, 0.f, 5.f } ) );
    const auto body = addPart( cube( 10.f, { -20.f, -20.f, -20.f } ) );

    MR::FaceBitSet innerFaces( mesh.topology.faceSize() );
    innerFaces.set( MR::FaceId( innerPiece.first ), innerPiece.second - innerPiece.first, true );
    const MR::FaceId firstBottomFace( body.second - 2 );

    CaseExport::removeGridScraps( mesh, innerFaces, firstBottomFace );

    const auto present = [&mesh]( const std::pair<int, int>& part )
    {
        int count = 0;
        for ( int f = part.first; f < part.second; ++f )
            count += mesh.topology.hasFace( MR::FaceId( f ) );
        return count;
    };
    EXPECT_EQ( present( body ), body.second - body.first );
    EXPECT_EQ( present( appended ), appended.second - appended.first );
    EXPECT_EQ( present( pocket ), 0 );
    EXPECT_EQ( present( innerPiece ), 0 );
}
