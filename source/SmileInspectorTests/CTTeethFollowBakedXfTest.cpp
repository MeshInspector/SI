#include "DataModelUtils/Workflow/WorkflowStepArticulation.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/Crown.h"
#include "DataModel/CTTooth.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/Jaw.h"
#include "DataModel/JawPair.h"
#include "DataModel/JawScan.h"

#include "MRMesh/MRCube.h"
#include "MRMesh/MRHistoryAction.h"
#include "MRMesh/MRMesh.h"

#include <gtest/gtest.h>

#include <memory>
#include <ranges>

namespace
{

const ToothID cToothId = ToothID::fromFdi( 11 );

std::shared_ptr<MR::Mesh> makeToothMesh()
{
    return std::make_shared<MR::Mesh>( MR::makeCube( MR::Vector3f::diagonal( 8.f ), { 2.f, -3.f, 5.f } ) );
}

std::shared_ptr<DataModel::JawPair> makeUpperJawPair()
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    auto jaw = std::make_shared<DataModel::Jaw>();
    jaw->setJawType( JawType::Upper );
    jawPair->addChild( jaw );
    return jawPair;
}

void addCTTooth( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    auto ctTooth = std::make_shared<DataModel::CTTooth>();
    ctTooth->setToothID( cToothId );
    ctTooth->setMesh( makeToothMesh() );
    ASSERT_TRUE( DataModel::addCTTooth( jawPair, std::move( ctTooth ) ) );
}

void addCrown( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    auto crown = std::make_shared<DataModel::Crown>();
    crown->setToothID( cToothId );
    crown->setName( DataModel::crownObjectName( cToothId ) );
    crown->setMesh( makeToothMesh() );
    ASSERT_TRUE( DataModel::addCrown( jawPair, std::move( crown ) ) );
}

void addJawScan( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    auto jawScan = std::make_shared<DataModel::JawScan>();
    jawScan->setMesh( makeToothMesh() );
    ASSERT_TRUE( DataModel::addJawChild( DataModel::getJaw( jawPair, JawType::Upper ), std::move( jawScan ) ) );
}

const MR::Mesh& ctToothMesh( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    return *DataModel::getCTTooth( jawPair, cToothId )->meshPtr();
}

void expectSamePoints( const MR::Mesh& actualMesh, const MR::Mesh& expectedMesh )
{
    ASSERT_EQ( actualMesh.points.size(), expectedMesh.points.size() );
    for ( const MR::VertId v : expectedMesh.topology.getValidVerts() )
    {
        EXPECT_NEAR( ( actualMesh.points[v] - expectedMesh.points[v] ).length(), 0.f, 1e-4f ) << "vertex " << int( v );
    }
}

MR::AffineXf3f makeArticulationXf()
{
    return MR::AffineXf3f( MR::Matrix3f::rotation( MR::Vector3f::plusX(), 0.3f ), { 1.f, 2.f, -4.f } );
}

void articulateUpperJaw( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    DataModel::getJaw( jawPair, JawType::Upper )->setXf( makeArticulationXf() );
    DataModel::setArticulation( jawPair, JawType::Upper );
}

} // namespace

TEST( SmileInspectorTests_CTTeethFollowBakedXf, AxisTurnMovesCTTeethWithCrowns )
{
    auto jawPair = makeUpperJawPair();
    addCrown( jawPair );
    addCTTooth( jawPair );

    const MR::Vector3f facialDirection = MR::Vector3f( 1.f, 0.f, 0.3f ).normalized();
    const MR::Vector3f occlusalDirection = MR::Vector3f( 0.f, 1.f, 0.f );
    const auto appliedXf = DataModel::transformJawPairToDefaultFacialOcclusalAxis(
        jawPair, facialDirection, occlusalDirection, { 3.f, 1.f, -2.f } );
    ASSERT_TRUE( appliedXf.has_value() ) << appliedXf.error();
    ASSERT_NE( *appliedXf, MR::AffineXf3f{} );

    expectSamePoints( ctToothMesh( jawPair ), *DataModel::getCrown( jawPair, cToothId )->meshPtr() );
}

TEST( SmileInspectorTests_CTTeethFollowBakedXf, ArticulationBakeMovesCTTeethOfUnsegmentedJawAndUndoes )
{
    auto jawPair = makeUpperJawPair();
    addJawScan( jawPair );
    addCTTooth( jawPair );
    articulateUpperJaw( jawPair );

    std::vector<std::shared_ptr<MR::HistoryAction>> historyActions;
    Workflow::Articulation::bakeArticulationIntoScan( jawPair, JawType::Upper, &historyActions );

    MR::Mesh articulatedToothMesh = *makeToothMesh();
    articulatedToothMesh.transform( makeArticulationXf() );
    expectSamePoints( ctToothMesh( jawPair ), articulatedToothMesh );

    for ( const auto& historyAction : historyActions | std::views::reverse )
        historyAction->action( MR::HistoryAction::Type::Undo );
    expectSamePoints( ctToothMesh( jawPair ), *makeToothMesh() );
}

TEST( SmileInspectorTests_CTTeethFollowBakedXf, ArticulationBakeLeavesCTTeethWithCrownsOfSegmentedJaw )
{
    auto jawPair = makeUpperJawPair();
    addJawScan( jawPair );
    addCrown( jawPair );
    addCTTooth( jawPair );
    articulateUpperJaw( jawPair );

    Workflow::Articulation::bakeArticulationIntoScan( jawPair, JawType::Upper );

    expectSamePoints( ctToothMesh( jawPair ), *DataModel::getCrown( jawPair, cToothId )->meshPtr() );
}
