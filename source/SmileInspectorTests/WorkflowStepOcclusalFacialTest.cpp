#include "DataModelUtils/Workflow/WorkflowStepOcclusalFacial.h"

#include "DataModel/Jaw.h"
#include "DataModel/JawPair.h"
#include "DataModel/JawScan.h"
#include "DataModel/JawType.h"

#include <gtest/gtest.h>

#include <memory>

// The step of the occlusal and facial setup, asked without a registry and without a window. The three
// points are the dialog's to place, so here the step is asked only what it answers on its own.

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

std::shared_ptr<DataModel::JawPair> makeJawPair( const bool withScans )
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    jawPair->setCaseType( Utils::CaseType::Orthodontical );
    addJaw( jawPair, JawType::Upper, withScans );
    addJaw( jawPair, JawType::Lower, withScans );
    return jawPair;
}

} // namespace

TEST( OcclusalFacialStep, ItSaysWhichStepOfThePathItIs )
{
    const Workflow::OcclusalFacial::Step step;

    EXPECT_EQ( step.getWorkflowType(), WorkflowType::OcclusalFacialSetup );
    EXPECT_EQ( step.stepName(), "Occlusal Facial" );
}

TEST( OcclusalFacialStep, NoPairIsNoWork )
{
    Workflow::OcclusalFacial::Step step;

    EXPECT_FALSE( step.hasWork( {} ).hasWork );
}

// the directions are read off a scan, so without one there is nothing to set them from
TEST( OcclusalFacialStep, JawsWithoutScansAreNoWork )
{
    Workflow::OcclusalFacial::Step step;

    EXPECT_FALSE( step.hasWork( makeJawPair( false ) ).hasWork );
}

TEST( OcclusalFacialStep, APairWithoutDirectionsIsWork )
{
    Workflow::OcclusalFacial::Step step;

    EXPECT_TRUE( step.hasWork( makeJawPair( true ) ).hasWork );
}

TEST( OcclusalFacialStep, APairWithDirectionsIsPastTheStep )
{
    const auto jawPair = makeJawPair( true );
    jawPair->setGlobalFacialOcclusalDirections( MR::Vector3f::plusY(), MR::Vector3f::plusZ() );

    Workflow::OcclusalFacial::Step step;

    EXPECT_FALSE( step.hasWork( jawPair ).hasWork );
}

// the dialog publishes what it can do as the points are placed: nothing while it waits for them, and
// applying them once they are there. The step hands that out, and says what is missing while there is none
TEST( OcclusalFacialStep, TheWorkToDoIsWhateverWasHandedIn )
{
    const auto jawPair = makeJawPair( true );
    Workflow::OcclusalFacial::Step step;

    const auto waiting = step.hasWork( jawPair );
    EXPECT_FALSE( waiting.callback );
    EXPECT_FALSE( waiting.workDefinition.empty() );

    bool applied = false;
    step.setStartWork( [&applied]() { applied = true; } );

    const auto ready = step.hasWork( jawPair );
    ASSERT_TRUE( ready.callback );
    EXPECT_FALSE( ready.callbackDefinition.empty() );
    ready.callback();
    EXPECT_TRUE( applied );
}
