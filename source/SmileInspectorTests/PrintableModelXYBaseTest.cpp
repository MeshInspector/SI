#include "DentalGeometry/PrintableModelUtils.h"

#include "DataModel/PrintableModel.h"

#include "MRMesh/MRCube.h"
#include "MRMesh/MRMesh.h"

#include <gtest/gtest.h>

#include <limits>

namespace
{

DataModel::GingivaBasis sBasis()
{
    DataModel::GingivaBasis basis;
    basis.occlusalDir = MR::Vector3f::plusZ();
    basis.facialDir = MR::Vector3f::plusY();
    return basis;
}

const DataModel::GingivaBasis cBasis = sBasis();

const std::vector<MR::Vector3f> cTopCorners{
    { -0.5f, -0.5f, 0.5f }, { 0.5f, -0.5f, 0.5f }, { 0.5f, 0.5f, 0.5f }, { -0.5f, 0.5f, 0.5f } };

// the model after the export steps: the unit cube of the snapshot, standing on a base off its centre
MR::Mesh sModelWithShiftedBase()
{
    MR::Mesh model = MR::makeCube();
    model.addMesh( MR::makeCube( { 6.f, 4.f, 1.f }, { -1.f, -1.f, -1.5f } ) );
    return model;
}

std::shared_ptr<DataModel::PrintableModel> sSnapshot()
{
    auto snapshot = std::make_shared<DataModel::PrintableModel>();
    snapshot->setMesh( std::make_shared<MR::Mesh>( MR::makeCube() ) );
    snapshot->setTrimlinePoints( cTopCorners );
    return snapshot;
}

float sFarthestFromModel( const std::vector<MR::Vector3f>& points, const MR::Mesh& model )
{
    float farthest = 0.f;
    for ( const auto& point : points )
    {
        float nearest = std::numeric_limits<float>::max();
        for ( const auto v : model.topology.getValidVerts() )
            nearest = std::min( nearest, ( model.points[v] - point ).length() );
        farthest = std::max( farthest, nearest );
    }
    return farthest;
}

} // namespace

TEST( SmileInspectorTests_PrintableModelXYBase, TheSnapshotTakingTheModelTransformStaysOnTheModel )
{
    MR::Mesh model = sModelWithShiftedBase();
    const MR::AffineXf3f modelXf = CaseExport::getXfToConvert(
        DataModel::PrintableModelCoordinateSystem::XYBase, nullptr, JawType::Upper, model, cBasis );
    model.transform( modelXf );

    const auto snapshot = sSnapshot();
    CaseExport::transformToXYBase( snapshot, modelXf );

    EXPECT_LT( sFarthestFromModel( snapshot->getTrimlinePoints(), model ), 1e-5f );
    const auto& snapshotPoints = snapshot->meshPtr()->points;
    EXPECT_LT( sFarthestFromModel( { snapshotPoints.begin(), snapshotPoints.end() }, model ), 1e-5f );
    ASSERT_TRUE( snapshot->getBasis().has_value() );
    EXPECT_EQ( snapshot->getBasis()->basePoint, CaseExport::getPrintableModelTargetBasis().basePoint );
}

TEST( SmileInspectorTests_PrintableModelXYBase, TheSnapshotPlacedByItsOwnMeshMissesTheModel )
{
    MR::Mesh model = sModelWithShiftedBase();
    model.transform(
        CaseExport::getXfToConvert(
            DataModel::PrintableModelCoordinateSystem::XYBase, nullptr, JawType::Upper, model, cBasis ) );

    const auto snapshot = sSnapshot();
    CaseExport::convertToXYBase( snapshot, nullptr, JawType::Upper, cBasis );

    EXPECT_GT( sFarthestFromModel( snapshot->getTrimlinePoints(), model ), 1.f );
}
