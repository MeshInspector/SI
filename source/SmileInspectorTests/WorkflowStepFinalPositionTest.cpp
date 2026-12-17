#include "DataModelUtils/Workflow/WorkflowStepFinalPosition.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/JawPair.h"
#include "DataModel/JawType.h"

#include "Settings/AppConfig.h"

#include <gtest/gtest.h>

#include <memory>

// Final position step asked without registry and without window: only what it answers by data of case

namespace
{

// step asks no right while object lives: tests run with no user signed in
class ScopedNoPermission
{
public:
    ScopedNoPermission()
    {
        const auto error = AppConfig::applyJson(
            R"({ "technical": { "Workflow": { "FastForward": { "Steps": { "FinalPos": { "Permission": "" } } } } } })" );
        EXPECT_TRUE( error.empty() ) << error;
    }
    ~ScopedNoPermission() { AppConfig::applyJson( "{}" ); }
    ScopedNoPermission( const ScopedNoPermission& ) = delete;
    ScopedNoPermission& operator=( const ScopedNoPermission& ) = delete;
};

void addJaw( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    auto jaw = std::make_shared<DataModel::Jaw>();
    jaw->setJawType( jawType );
    jawPair->addChild( jaw );
}

std::shared_ptr<DataModel::Tooth> addTooth( const std::shared_ptr<DataModel::JawPair>& jawPair, const int fdi )
{
    auto tooth = std::make_shared<DataModel::Tooth>();
    tooth->setToothID( ToothID::fromFdi( fdi ) );
    // dental basis movement of tooth is read in; without it origin is asked of mesh, which tooth here has none
    tooth->setOrigin( MR::Vector3f{} );
    tooth->setBuccalDirection( MR::Vector3f::plusY() );
    tooth->setOcclusalDirection( MR::Vector3f::plusZ() );
    tooth->getStages().initStages();
    DataModel::addTooth( jawPair, tooth );
    // present in chart, as matching leaves it
    DataModel::setToothStatus( jawPair, tooth->getToothID(), ToothChartStatus::Exist );
    return tooth;
}

// both jaws matched: one tooth each, final stage as initial
std::shared_ptr<DataModel::JawPair> makeMatchedJawPair()
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    jawPair->setCaseType( Utils::CaseType::Orthodontical );
    addJaw( jawPair, JawType::Upper );
    addJaw( jawPair, JawType::Lower );
    addTooth( jawPair, 11 );
    addTooth( jawPair, 41 );
    return jawPair;
}

} // namespace

namespace Workflow::FinalPosition
{

TEST( SmileInspectorTests_WorkflowStepFinalPosition, NothingToDoWithoutPair )
{
    Step step;
    EXPECT_FALSE( step.hasWork( nullptr ).hasWork );
}

TEST( SmileInspectorTests_WorkflowStepFinalPosition, NothingToDoBeforeMatching )
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    jawPair->setCaseType( Utils::CaseType::Orthodontical );
    addJaw( jawPair, JawType::Upper );
    addJaw( jawPair, JawType::Lower );
    Step step;
    EXPECT_FALSE( step.hasWork( jawPair ).hasWork );
}

TEST( SmileInspectorTests_WorkflowStepFinalPosition, TeethAtInitialAreWorkForDialog )
{
    const auto jawPair = makeMatchedJawPair();
    Step step;
    const auto work = step.hasWork( jawPair );
    EXPECT_TRUE( work.hasWork );
    // no dialog open: window opens it, nothing runs by itself
    EXPECT_FALSE( bool( work.callback ) );
    EXPECT_TRUE( step.runsHeadless() );
    EXPECT_EQ( step.getWorkflowType(), WorkflowType::FinalPos );
    EXPECT_EQ( step.stepName(), "Final Position" );
}

TEST( SmileInspectorTests_WorkflowStepFinalPosition, ToothWithFinalOfItsOwnEndsWork )
{
    const auto jawPair = makeMatchedJawPair();
    DataModel::getTooth( jawPair, ToothID::fromFdi( 11 ) )
        ->getStages()
        .setFinalXf( MR::AffineXf3f::translation( MR::Vector3f( 1.f, 0.f, 0.f ) ) );
    Step step;
    EXPECT_FALSE( step.hasWork( jawPair ).hasWork );
}

TEST( SmileInspectorTests_WorkflowStepFinalPosition, TeethAllLockedInFinalPositionAreNoWork )
{
    const auto jawPair = makeMatchedJawPair();
    for ( const int fdi : { 11, 41 } )
        DataModel::setToothStatus( jawPair, ToothID::fromFdi( fdi ), ToothChartStatus::LockedFinPos );
    Step step;
    EXPECT_FALSE( step.hasWork( jawPair ).hasWork );
}

TEST( SmileInspectorTests_WorkflowStepFinalPosition, OpenDialogTakesTheWork )
{
    const ScopedNoPermission noPermission;
    const auto jawPair = makeMatchedJawPair();
    Step step;
    bool dialogWorked = false;
    step.setStartWork( [&dialogWorked]() { dialogWorked = true; } );
    const auto work = step.hasWork( jawPair );
    ASSERT_TRUE( work.hasWork );
    ASSERT_TRUE( bool( work.callback ) );
    work.callback();
    EXPECT_TRUE( dialogWorked );

    // closed: no callback again
    step.setStartWork( std::nullopt );
    EXPECT_FALSE( bool( step.hasWork( jawPair ).callback ) );
}

} // namespace Workflow::FinalPosition
