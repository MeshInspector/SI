#include "DataModelUtils/WebServices/WebSettings.h"
#include "DataModelUtils/Workflow/WorkflowStepSegmentation.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/Crown.h"
#include "DataModel/GingivaScan.h"
#include "DataModel/Jaw.h"
#include "DataModel/JawPair.h"
#include "DataModel/JawScan.h"
#include "DataModel/JawType.h"

#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRRegionBoundary.h"

#include <gtest/gtest.h>

#include <cmath>
#include <functional>
#include <memory>
#include <vector>

// Segmentation step asked without registry, window or service. Service answer is handed in as faces per tooth,
// so everything after it is checked; cutting writes segmentation cache when its folder exists on machine.

namespace
{

const ToothID cUpperRightCentral = ToothID::fromFdi( 11 );
const ToothID cUpperLeftCentral = ToothID::fromFdi( 21 );
const ToothID cUpperRightLateral = ToothID::fromFdi( 12 );

void addJaw(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, std::shared_ptr<MR::Mesh> scanMesh )
{
    auto jaw = std::make_shared<DataModel::Jaw>();
    jaw->setJawType( jawType );
    if ( scanMesh )
    {
        auto scan = std::make_shared<DataModel::JawScan>();
        scan->setJawType( jawType );
        scan->setMesh( std::move( scanMesh ) );
        jaw->addChild( scan );
    }
    jawPair->addChild( jaw );
}

std::shared_ptr<DataModel::JawPair> makeJawPair( const bool withScans )
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    jawPair->setCaseType( Utils::CaseType::Orthodontical );
    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
        addJaw(
            jawPair, jawType, withScans ? std::make_shared<MR::Mesh>( MR::makeUVSphere( 10.f, 16, 16 ) ) : nullptr );
    return jawPair;
}

void addCrown( const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID toothId )
{
    auto crown = std::make_shared<DataModel::Crown>();
    crown->setToothID( toothId );
    DataModel::addCrown( jawPair, std::move( crown ) );
}

MR::FaceBitSet faceRange( const MR::Mesh& mesh, const int first, const int last )
{
    MR::FaceBitSet faces( mesh.topology.lastValidFace() + 1 );
    for ( int f = first; f <= last; ++f )
        faces.set( MR::FaceId( f ) );
    return faces;
}

// faces of sphere scan whose centre height passes @p keep
MR::FaceBitSet facesByHeight( const MR::Mesh& mesh, const std::function<bool( float )>& keep )
{
    MR::FaceBitSet faces( mesh.topology.lastValidFace() + 1 );
    for ( const MR::FaceId f : mesh.topology.getValidFaces() )
        faces.set( f, keep( mesh.triCenter( f ).z ) );
    return faces;
}

// fourteen upper crowns along arch, small spheres in plane z = 0
void addUpperArchCrowns( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const std::vector<int> fdis = { 17, 16, 15, 14, 13, 12, 11, 21, 22, 23, 24, 25, 26, 27 };
    for ( size_t i = 0; i < fdis.size(); ++i )
    {
        const float angle = ( float( i ) / float( fdis.size() - 1 ) - 0.5f ) * 2.6f;
        auto mesh = std::make_shared<MR::Mesh>( MR::makeUVSphere( 2.f, 8, 8 ) );
        mesh->transform( MR::AffineXf3f::translation( { 25.f * std::sin( angle ), 25.f * std::cos( angle ), 0.f } ) );
        auto crown = std::make_shared<DataModel::Crown>();
        crown->setToothID( ToothID::fromFdi( fdis[i] ) );
        crown->setMesh( std::move( mesh ) );
        DataModel::addCrown( jawPair, std::move( crown ) );
    }
}

} // namespace

TEST( SegmentationStep, ItSaysWhichStepOfThePathItIs )
{
    const Workflow::Segmentation::Step step;

    EXPECT_EQ( step.getWorkflowType(), WorkflowType::Segmentation );
    EXPECT_EQ( step.stepName(), "Segmentation" );
}

TEST( SegmentationStep, NoPairIsNoWork )
{
    Workflow::Segmentation::Step step;

    EXPECT_FALSE( step.hasWork( {} ).hasWork );
}

TEST( SegmentationStep, JawsWithoutScansAreNoWork )
{
    Workflow::Segmentation::Step step;

    EXPECT_FALSE( step.hasWork( makeJawPair( false ) ).hasWork );
}

TEST( SegmentationStep, ScansWithoutCrownsAreWork )
{
    Workflow::Segmentation::Step step;

    EXPECT_TRUE( step.hasWork( makeJawPair( true ) ).hasWork );
}

// one jaw cut is half the step: the other one is still to segment
TEST( SegmentationStep, OneJawWithCrownsLeavesWork )
{
    const auto jawPair = makeJawPair( true );
    addCrown( jawPair, cUpperRightCentral );
    Workflow::Segmentation::Step step;

    EXPECT_TRUE( step.hasWork( jawPair ).hasWork );
}

TEST( SegmentationStep, BothJawsWithCrownsArePastTheStep )
{
    const auto jawPair = makeJawPair( true );
    addCrown( jawPair, cUpperRightCentral );
    addCrown( jawPair, ToothID::fromFdi( 31 ) );
    Workflow::Segmentation::Step step;

    EXPECT_FALSE( step.hasWork( jawPair ).hasWork );
}

// open dialog says what it can do, nothing included - then work is the user's; without dialog step runs itself
TEST( SegmentationStep, TheWorkToDoIsWhatDialogPublished )
{
    const auto jawPair = makeJawPair( true );
    Workflow::Segmentation::Step step;

    EXPECT_TRUE( step.hasWork( jawPair ).callback );

    step.setStartWork( std::function<void()>{} );
    const auto userWork = step.hasWork( jawPair );
    EXPECT_TRUE( userWork.hasWork );
    EXPECT_FALSE( userWork.callback );

    bool started = false;
    step.setStartWork( [&started]() { started = true; } );
    const auto dialogWork = step.hasWork( jawPair );
    ASSERT_TRUE( dialogWork.callback );
    dialogWork.callback();
    EXPECT_TRUE( started );

    step.setStartWork( std::nullopt );
    EXPECT_TRUE( step.hasWork( jawPair ).callback );
}

TEST( SegmentationStep, AcceptedTeethLoseFacesAtScanBorder )
{
    const auto jawPair = makeJawPair( true );
    const auto scan = DataModel::getJawScan( jawPair, JawType::Upper );
    MR::Mesh& mesh = *scan->varMesh();

    // hole at top pole, upper central around it, other central at bottom pole
    MR::FaceId top;
    for ( const MR::FaceId f : mesh.topology.getValidFaces() )
    {
        if ( !top || mesh.triCenter( f ).z > mesh.triCenter( top ).z )
            top = f;
    }
    MR::FaceBitSet hole( mesh.topology.lastValidFace() + 1 );
    hole.set( top );
    mesh.deleteFaces( hole );
    const MR::FaceBitSet nearHole = facesByHeight( mesh, []( const float z ) { return z > 5.f; } );
    const MR::FaceBitSet farAway = facesByHeight( mesh, []( const float z ) { return z < -5.f; } );
    // kept by tooth chart whichever way config resets it
    for ( const ToothID toothId : { cUpperRightCentral, cUpperLeftCentral } )
        jawPair->getToothChartRef().setStatus( toothId, ToothChartStatus::Exist );

    const auto teeth = Workflow::Segmentation::acceptAiSegments(
        jawPair, JawType::Upper, { { cUpperRightCentral, nearHole }, { cUpperLeftCentral, farAway } } );

    ASSERT_TRUE( teeth.index()[cUpperRightCentral] );
    ASSERT_TRUE( teeth.index()[cUpperLeftCentral] );
    EXPECT_EQ( teeth[cUpperLeftCentral].count(), farAway.count() );

    const MR::FaceBitSet borderFaces = MR::getIncidentFaces( mesh.topology, mesh.topology.findBdVerts() );
    EXPECT_LT( teeth[cUpperRightCentral].count(), nearHole.count() );
    EXPECT_EQ( ( teeth[cUpperRightCentral] & borderFaces ).count(), 0 );
}

TEST( SegmentationStep, AcceptedTeethSetToothChart )
{
    if ( !WebServices::resetToothChartWithAiSegmentation() )
        GTEST_SKIP() << "config keeps tooth chart over AI segmentation";

    const auto jawPair = makeJawPair( true );
    const MR::Mesh& mesh = *DataModel::getJawScan( jawPair, JawType::Upper )->meshPtr();

    Workflow::Segmentation::acceptAiSegments(
        jawPair, JawType::Upper,
        { { cUpperRightCentral, faceRange( mesh, 0, 31 ) }, { cUpperLeftCentral, faceRange( mesh, 32, 63 ) } } );

    const auto& toothChart = jawPair->getToothChart();
    EXPECT_EQ( toothChart.getStatus( cUpperRightCentral ), ToothChartStatus::Exist );
    EXPECT_EQ( toothChart.getStatus( cUpperLeftCentral ), ToothChartStatus::Exist );
    EXPECT_EQ( toothChart.getStatus( cUpperRightLateral ), ToothChartStatus::NotExist );
}

// each tooth becomes crown of its faces, rest of scan becomes gingiva; tooth without valid number is no crown
TEST( SegmentationStep, SeparatedTeethAreCrownsAndRestIsGingiva )
{
    const auto jawPair = makeJawPair( true );
    const auto scan = DataModel::getJawScan( jawPair, JawType::Upper );
    const MR::Mesh& mesh = *scan->meshPtr();

    DentalContainer<MR::FaceBitSet> teeth;
    teeth[cUpperRightCentral] = faceRange( mesh, 0, 31 );
    teeth[cUpperLeftCentral] = faceRange( mesh, 32, 63 );
    teeth[ToothID::fromIndex( ToothID::MAX_VALID_INDEX + 2 )] = faceRange( mesh, 64, 95 );
    const size_t validFaces = mesh.topology.numValidFaces();

    bool recorded = false;
    Workflow::Segmentation::separateTeeth(
        jawPair, JawType::Upper, teeth, {}, false,
        [&recorded, &jawPair]()
        {
            EXPECT_FALSE( DataModel::hasCrowns( jawPair, JawType::Upper ) );
            recorded = true;
        } );
    EXPECT_TRUE( recorded );

    for ( const ToothID toothId : { cUpperRightCentral, cUpperLeftCentral } )
    {
        const auto crown = DataModel::getCrown( jawPair, toothId );
        ASSERT_TRUE( crown );
        EXPECT_EQ( crown->meshPtr()->topology.numValidFaces(), 32 );
    }
    EXPECT_EQ( DataModel::getCrowns( jawPair, JawType::Upper ).count(), 2 );

    const auto gingiva = DataModel::getGingivaScan( jawPair, JawType::Upper );
    ASSERT_TRUE( gingiva );
    // tooth without valid number stays with gingiva
    EXPECT_EQ( gingiva->meshPtr()->topology.numValidFaces(), validFaces - 64 );

    EXPECT_FALSE( DataModel::hasCrowns( jawPair, JawType::Lower ) );
}

// first cut of pair without axes turns whole pair to them and says by what, so undo can follow; later cuts do not
TEST( SegmentationStep, OnlyFirstCutTurnsPair )
{
    const auto jawPair = makeJawPair( true );
    addUpperArchCrowns( jawPair );
    ASSERT_FALSE( jawPair->getGlobalOcclusalDirection() );

    EXPECT_TRUE( Workflow::Segmentation::setupGlobalDentalAxes( jawPair, JawType::Upper ) );
    EXPECT_TRUE( jawPair->getGlobalOcclusalDirection() );
    EXPECT_TRUE( jawPair->getGlobalFacialDirection() );

    EXPECT_FALSE( Workflow::Segmentation::setupGlobalDentalAxes( jawPair, JawType::Upper ) );
}
