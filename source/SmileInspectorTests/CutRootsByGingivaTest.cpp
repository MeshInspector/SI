#include "DentalGeometry/CutRootsByGingiva.h"

#include "MRMesh/MRCube.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRRegionBoundary.h"

#include <gtest/gtest.h>

namespace
{

// tooth substitute: the upper half of a sphere stands for its crown, the lower one for its root
MR::Mesh makeToothMesh()
{
    return MR::makeUVSphere( 1.f, 32, 32 );
}

MR::FaceBitSet findCrownFaces( const MR::Mesh& toothMesh )
{
    MR::FaceBitSet crownFaces( toothMesh.topology.faceSize() );
    for ( const auto f : toothMesh.topology.getValidFaces() )
    {
        if ( toothMesh.triCenter( f ).z > 0.f )
            crownFaces.set( f );
    }
    return crownFaces;
}

MR::Mesh makeGingivaMesh( const float bottomZ )
{
    return MR::makeCube( MR::Vector3f( 6.f, 6.f, 6.f ), MR::Vector3f( -3.f, -3.f, bottomZ ) );
}

MR::VertBitSet findProtrudingVerts(
    const MR::Mesh& toothMesh, const MR::VertCoords& points, const std::vector<CaseExport::ToothStageGingiva>& stages )
{
    MR::VertBitSet protrudingVerts( points.size() );
    for ( const auto& stage : stages )
    {
        for ( const auto v : toothMesh.topology.getValidVerts() )
        {
            const MR::Vector3f point = stage.toothToGingivaXf( points[v] );
            const auto proj = stage.gingivaMesh->projectPoint( point );
            if ( proj && stage.gingivaMesh->isOutsideByProjNorm( point, proj ) )
                protrudingVerts.set( v );
        }
    }
    return protrudingVerts;
}

MR::VertBitSet findProtectedVerts( const MR::Mesh& toothMesh, const MR::FaceBitSet& crownFaces, const int expansion )
{
    MR::FaceBitSet protectedFaces = crownFaces;
    if ( expansion > 0 )
        MR::expand( toothMesh.topology, protectedFaces, expansion );
    return MR::getIncidentVerts( toothMesh.topology, protectedFaces );
}

void checkRootIsHiddenAndCrownIsKept(
    const MR::Mesh& toothMesh, const MR::FaceBitSet& crownFaces,
    const std::vector<CaseExport::ToothStageGingiva>& stages, const CaseExport::CutRootsByGingivaParams& params )
{
    ASSERT_TRUE( findProtrudingVerts( toothMesh, toothMesh.points, stages ).any() );

    const auto newPoints = CaseExport::cutToothRootByGingiva( toothMesh, crownFaces, stages, params );
    ASSERT_TRUE( newPoints.has_value() );
    ASSERT_EQ( newPoints->size(), toothMesh.points.size() );

    // no vertex is left outside the gingiva, not only the ones that protruded initially
    ASSERT_TRUE( findProtrudingVerts( toothMesh, *newPoints, stages ).none() );

    // the crown together with its protection zone is not allowed to move
    for ( const auto v : findProtectedVerts( toothMesh, crownFaces, params.crownProtectionExpansion ) )
        ASSERT_EQ( ( *newPoints )[v], toothMesh.points[v] );
}

} // namespace

TEST( SmileInspectorTests_CutRootsByGingiva, RootIsSunkAndCrownIsKept )
{
    const MR::Mesh toothMesh = makeToothMesh();
    const MR::FaceBitSet crownFaces = findCrownFaces( toothMesh );
    // the gingiva covers everything above z = -0.5, so the lower part of the root sticks out of it
    const MR::Mesh gingivaMesh = makeGingivaMesh( -0.5f );
    const std::vector<CaseExport::ToothStageGingiva> stages{ { {}, &gingivaMesh } };

    checkRootIsHiddenAndCrownIsKept( toothMesh, crownFaces, stages, {} );
}

TEST( SmileInspectorTests_CutRootsByGingiva, RootIsSunkWithoutSmoothing )
{
    const MR::Mesh toothMesh = makeToothMesh();
    const MR::FaceBitSet crownFaces = findCrownFaces( toothMesh );
    const MR::Mesh gingivaMesh = makeGingivaMesh( -0.5f );
    const std::vector<CaseExport::ToothStageGingiva> stages{ { {}, &gingivaMesh } };

    CaseExport::CutRootsByGingivaParams params;
    params.smoothRootShape = false;

    checkRootIsHiddenAndCrownIsKept( toothMesh, crownFaces, stages, params );
}

TEST( SmileInspectorTests_CutRootsByGingiva, RootIsSunkWithoutCrownProtectionZone )
{
    const MR::Mesh toothMesh = makeToothMesh();
    const MR::FaceBitSet crownFaces = findCrownFaces( toothMesh );
    const MR::Mesh gingivaMesh = makeGingivaMesh( -0.5f );
    const std::vector<CaseExport::ToothStageGingiva> stages{ { {}, &gingivaMesh } };

    CaseExport::CutRootsByGingivaParams params;
    params.crownProtectionExpansion = 0;

    checkRootIsHiddenAndCrownIsKept( toothMesh, crownFaces, stages, params );
}

TEST( SmileInspectorTests_CutRootsByGingiva, RootFitsEveryStage )
{
    const MR::Mesh toothMesh = makeToothMesh();
    const MR::FaceBitSet crownFaces = findCrownFaces( toothMesh );
    const MR::Mesh gingivaMesh = makeGingivaMesh( -0.5f );

    // the same gingiva, but the tooth stands lower and aside on the other stages, so the stages constrain
    // different parts of the root and the deepest correction of one of them does not fit the others
    const std::vector<CaseExport::ToothStageGingiva> stages{
        { {}, &gingivaMesh },
        { MR::AffineXf3f::translation( MR::Vector3f( 0.f, 0.f, -0.2f ) ), &gingivaMesh },
        { MR::AffineXf3f::translation( MR::Vector3f( 0.3f, 0.f, -0.1f ) ), &gingivaMesh } };

    checkRootIsHiddenAndCrownIsKept( toothMesh, crownFaces, stages, {} );
}

TEST( SmileInspectorTests_CutRootsByGingiva, NothingToDoWhenRootIsUnderGingiva )
{
    const MR::Mesh toothMesh = makeToothMesh();
    const MR::FaceBitSet crownFaces = findCrownFaces( toothMesh );
    const MR::Mesh gingivaMesh = makeGingivaMesh( -3.f );
    const std::vector<CaseExport::ToothStageGingiva> stages{ { {}, &gingivaMesh } };

    ASSERT_FALSE( CaseExport::cutToothRootByGingiva( toothMesh, crownFaces, stages, {} ).has_value() );
}
