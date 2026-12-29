#include "TestMainLoop.h"

#include "DataModelUtils/Workflow/WorkflowAvailability.h"
#include "DataModelUtils/Workflow/WorkflowStepStaging.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/Jaw.h"
#include "DataModel/JawPair.h"
#include "DataModel/JawType.h"
#include "DataModel/Tooth.h"
#include "DataModel/ToothChart.h"
#include "DataModel/ToothStages.h"
#include "DataModel/TreatmentPlanStrategy.h"

#include <gtest/gtest.h>

#include <memory>

// Staging step asked without registry and without window: only what it answers by data of case

namespace
{

// limit of one stage, same for every component: 1 mm and 1 rad
constexpr float cStageLimit = 1.f;

DataModel::ClinicalRestriction stageRestriction()
{
    DataModel::ClinicalRestriction restriction;
    for ( auto* limits : { &restriction.negativeLimits, &restriction.positiveLimits } )
    {
        const float limit = limits == &restriction.negativeLimits ? -cStageLimit : cStageLimit;
        limits->inclination = limit;
        limits->angulation = limit;
        limits->rotation = limit;
        limits->mesial = limit;
        limits->buccal = limit;
        limits->occlusal = limit;
    }
    restriction.maxAngle = cStageLimit;
    return restriction;
}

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
    DataModel::setToothStatus( jawPair, tooth->getToothID(), ToothChartStatus::Exist );
    return tooth;
}

std::shared_ptr<DataModel::JawPair> makeJawPair( const bool withTeeth )
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    jawPair->setCaseType( Utils::CaseType::Orthodontical );
    addJaw( jawPair, JawType::Upper );
    addJaw( jawPair, JawType::Lower );
    if ( withTeeth )
    {
        addTooth( jawPair, 11 );
        addTooth( jawPair, 41 );
    }
    return jawPair;
}

// pair of two teeth with stage restrictions, upper one moved by @p shiftMm from its initial position
std::shared_ptr<DataModel::JawPair> makeMovedJawPair( const float shiftMm )
{
    const auto jawPair = makeJawPair( true );
    DentalContainer<DataModel::ClinicalRestriction> restrictions;
    restrictions[ToothID::fromFdi( 11 )] = stageRestriction();
    restrictions[ToothID::fromFdi( 41 )] = stageRestriction();
    jawPair->setStageRestrictions( restrictions );
    DataModel::getTooth( jawPair, ToothID::fromFdi( 11 ) )
        ->getStages()
        .setFinalXf( MR::AffineXf3f::translation( MR::Vector3f( shiftMm, 0.f, 0.f ) ) );
    return jawPair;
}

// three stages of movement, and half of one
constexpr float cLongShiftMm = 3.f * cStageLimit;
constexpr float cShortShiftMm = 0.5f * cStageLimit;

} // namespace

TEST( StagingStep, ItSaysWhichStepOfThePathItIs )
{
    const Workflow::Staging::Step step;

    EXPECT_EQ( step.getWorkflowType(), WorkflowType::Staging );
    EXPECT_EQ( step.stepName(), "Staging" );
}

TEST( StagingStep, NoPairIsNoWork )
{
    Workflow::Staging::Step step;

    EXPECT_FALSE( step.hasWork( {} ).hasWork );
    EXPECT_FALSE( Workflow::Staging::isStagingRequired( {} ) );
}

TEST( StagingStep, JawsWithoutTeethAreNoWork )
{
    Workflow::Staging::Step step;

    EXPECT_FALSE( step.hasWork( makeJawPair( false ) ).hasWork );
}

// strategy would leave such pair as it is, so run has nothing to ask it for
TEST( StagingStep, TeethThatDoNotMoveAreNoWork )
{
    Workflow::Staging::Step step;

    EXPECT_FALSE( step.hasWork( makeMovedJawPair( 0.f ) ).hasWork );
}

// final key point stays at stage 1 after strategy: asked again, step would answer the same, and run would loop
TEST( StagingStep, MovementOneStageIsEnoughForIsNoWork )
{
    Workflow::Staging::Step step;

    EXPECT_FALSE( step.hasWork( makeMovedJawPair( cShortShiftMm ) ).hasWork );
}

TEST( StagingStep, MovementPastOneStageNotStagedYetIsWork )
{
    Workflow::Staging::Step step;

    EXPECT_TRUE( step.hasWork( makeMovedJawPair( cLongShiftMm ) ).hasWork );
}

// strategy counts no stages for tooth it may not move
TEST( StagingStep, MovementOfToothThatMayNotMoveIsNoWork )
{
    const auto jawPair = makeMovedJawPair( cLongShiftMm );
    DataModel::setToothStatus( jawPair, ToothID::fromFdi( 11 ), ToothChartStatus::Locked );

    Workflow::Staging::Step step;

    EXPECT_FALSE( step.hasWork( jawPair ).hasWork );
}

// key point past stage 1 on any tooth: pair is staged, by strategy or by hand
TEST( StagingStep, StagedPairIsPastTheStep )
{
    const auto jawPair = makeMovedJawPair( cLongShiftMm );
    DataModel::getTooth( jawPair, ToothID::fromFdi( 41 ) )
        ->getStages()
        .setKeyPoint( 2, DataModel::StagingKeyPoint( MR::AffineXf3f{} ) );

    Workflow::Staging::Step step;

    EXPECT_FALSE( step.hasWork( jawPair ).hasWork );
}

TEST( StagingStep, TheWorkToDoIsWhateverWasHandedIn )
{
    const auto jawPair = makeMovedJawPair( cLongShiftMm );
    Workflow::Staging::Step step;

    EXPECT_FALSE( step.hasWork( jawPair ).callback );

    bool applied = false;
    step.setStartWork( [&applied]() { applied = true; } );

    const auto ready = step.hasWork( jawPair );
    ASSERT_TRUE( ready.callback );
    ready.callback();
    EXPECT_TRUE( applied );
}

TEST( StagingStep, NoPairIsNotStaged )
{
    const Workflow::Staging::Step step;

    EXPECT_TRUE( step.runsHeadless() );
    EXPECT_FALSE( step.stage( {} ) );
}

// three stages of movement: strategy puts final key point of moved tooth past stage 1, and step has no work left
TEST( StagingStep, HeadlessRunStagesPair )
{
    const auto jawPair = makeMovedJawPair( cLongShiftMm );
    DataModel::initStageController( jawPair );
    Workflow::Staging::Step step;
    ASSERT_TRUE( step.hasWork( jawPair ).hasWork );

    bool done = false;
    step.runHeadless(
        jawPair, {},
        [&done]( MR::Expected<void> result )
        {
            EXPECT_TRUE( result );
            done = true;
        } );
    // scene is changed later, on main thread
    EXPECT_FALSE( done );
    EXPECT_TRUE( step.isInProgress() );
    drainTestMainLoop();

    EXPECT_TRUE( done );
    EXPECT_FALSE( step.isInProgress() );
    EXPECT_TRUE( step.failReason().empty() );
    EXPECT_TRUE( DataModel::getTooth( jawPair, ToothID::fromFdi( 11 ) )->getStages().isStaged() );
    EXPECT_FALSE( step.hasWork( jawPair ).hasWork );
}

// dialog stages no locked revision as it opens, and run has no more right to
TEST( StagingStep, LockedRevisionIsNotStaged )
{
    const auto jawPair = makeMovedJawPair( cLongShiftMm );
    DataModel::initStageController( jawPair );
    jawPair->lockRevision( true );
    Workflow::Staging::Step step;

    EXPECT_FALSE( step.hasWork( jawPair ).hasWork );
    EXPECT_FALSE( step.stage( jawPair ) );
    EXPECT_FALSE( DataModel::getTooth( jawPair, ToothID::fromFdi( 11 ) )->getStages().isStaged() );
}

// step has automatic part, and product lists it for run only by its own config: default one does not
TEST( StagingStep, RunTakesItOnOnlyWhereProductListsIt )
{
    EXPECT_TRUE( Workflow::isAutomaticStep( WorkflowType::Staging ) );
    EXPECT_TRUE( Workflow::checkStepPermission( WorkflowType::Staging ) );
    EXPECT_FALSE( Workflow::checkFastForwardEnabled( Utils::CaseType::Orthodontical, WorkflowType::Staging ) );
}
