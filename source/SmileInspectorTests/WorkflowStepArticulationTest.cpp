#include "DataModelUtils/Workflow/WorkflowAvailability.h"
#include "DataModelUtils/Workflow/WorkflowStepArticulation.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/Crown.h"
#include "DataModel/Jaw.h"
#include "DataModel/JawPair.h"
#include "DataModel/JawScan.h"
#include "DataModel/JawType.h"

#include <gtest/gtest.h>

#include <memory>

// The step of the articulation, asked without a registry and without a window. Everything a walk over the
// path learns about this step it learns here, and the plugin that draws the dialog takes no part in it.

namespace
{

void addJaw( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const bool withScan )
{
    auto jaw = std::make_shared<DataModel::Jaw>();
    jaw->setJawType( jawType );
    if ( withScan )
        jaw->addChild( std::make_shared<DataModel::JawScan>() );
    jawPair->addChild( jaw );
}

// an upper first incisor is enough: hasCrowns asks whether there is any crown at all
void addCrown( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    auto crown = std::make_shared<DataModel::Crown>();
    crown->setToothID( ToothID::fromFdi( 11 ) );
    DataModel::addCrown( jawPair, std::move( crown ) );
}

std::shared_ptr<DataModel::JawPair> makeJawPair( const bool withScans )
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    jawPair->setCaseType( Utils::CaseType::Orthodontical );
    addJaw( jawPair, JawType::Upper, withScans );
    addJaw( jawPair, JawType::Lower, withScans );
    jawPair->setGlobalFacialOcclusalDirections( MR::Vector3f::plusY(), MR::Vector3f::plusZ() );
    return jawPair;
}

} // namespace

TEST( ArticulationStep, ItSaysWhichStepOfThePathItIs )
{
    const Workflow::Articulation::Step step;

    EXPECT_EQ( step.getWorkflowType(), WorkflowType::Articulation );
    EXPECT_EQ( step.stepName(), "Articulation" );
}

TEST( ArticulationStep, NoPairIsNoWork )
{
    Workflow::Articulation::Step step;

    EXPECT_FALSE( step.hasWork( {} ).hasWork );
}

// the service is given the two scans to articulate, so without them the step has nothing to ask it about
TEST( ArticulationStep, JawsWithoutScansAreNoWork )
{
    Workflow::Articulation::Step step;

    EXPECT_FALSE( step.hasWork( makeJawPair( false ) ).hasWork );
}

TEST( ArticulationStep, TwoScannedJawsAreWork )
{
    Workflow::Articulation::Step step;

    EXPECT_TRUE( step.hasWork( makeJawPair( true ) ).hasWork );
}

// jaws are not articulated before axes of pair are known, by hand, in run or in console alike
TEST( ArticulationStep, PairWithoutAxesIsNoWork )
{
    const auto jawPair = makeJawPair( true );
    jawPair->resetGlobalFacialOcclusalDirections();
    Workflow::Articulation::Step step;

    EXPECT_FALSE( step.hasWork( jawPair ).hasWork );
    for ( const auto caseType : { Utils::CaseType::Orthodontical, Utils::CaseType::Veneer } )
        EXPECT_FALSE( Workflow::checkWorkflowTypeAvailable( caseType, WorkflowType::Articulation, jawPair ) );
}

// a run articulates after the segmentation, so by then the pair has its crowns; only the articulation
// itself says whether the step is done, and crowns say nothing about it
TEST( ArticulationStep, CrownsDoNotMakeThePairPastTheStep )
{
    const auto jawPair = makeJawPair( true );
    addCrown( jawPair );
    ASSERT_TRUE( DataModel::hasCrowns( jawPair ) );

    Workflow::Articulation::Step step;

    EXPECT_TRUE( step.hasWork( jawPair ).hasWork );
}

TEST( ArticulationStep, AnArticulatedPairIsPastTheStep )
{
    const auto jawPair = makeJawPair( true );
    DataModel::setArticulation( jawPair, JawType::Upper );

    Workflow::Articulation::Step step;

    EXPECT_FALSE( step.hasWork( jawPair ).hasWork );
}

// whoever drives the step hands it the work: a dialog its own, with a progress bar and an error on screen.
// Left to itself the step goes to the service, so there is always something to do - the question is whose
TEST( ArticulationStep, TheWorkToDoIsWhateverWasHandedIn )
{
    const auto jawPair = makeJawPair( true );
    Workflow::Articulation::Step step;

    EXPECT_TRUE( step.hasWork( jawPair ).callback );

    bool started = false;
    step.setStartWork( [&started]() { started = true; } );

    const auto work = step.hasWork( jawPair );
    ASSERT_TRUE( work.callback );
    work.callback();
    EXPECT_TRUE( started );
}
