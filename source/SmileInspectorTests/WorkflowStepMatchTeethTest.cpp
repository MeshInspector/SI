#include "DataModelUtils/Workflow/WorkflowStepMatchTeeth.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/JawPair.h"
#include "DataModel/JawType.h"

#include <gtest/gtest.h>

#include <memory>

// Matching step asked without registry and without window: only what it answers by data of case

namespace
{

void addJaw( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    auto jaw = std::make_shared<DataModel::Jaw>();
    jaw->setJawType( jawType );
    jawPair->addChild( jaw );
}

void addCrown( const std::shared_ptr<DataModel::JawPair>& jawPair, const int fdi )
{
    auto crown = std::make_shared<DataModel::Crown>();
    crown->setToothID( ToothID::fromFdi( fdi ) );
    DataModel::addCrown( jawPair, crown );
}

std::shared_ptr<DataModel::Tooth> addTooth( const std::shared_ptr<DataModel::JawPair>& jawPair, const int fdi )
{
    auto tooth = std::make_shared<DataModel::Tooth>();
    tooth->setToothID( ToothID::fromFdi( fdi ) );
    DataModel::addTooth( jawPair, tooth );
    return tooth;
}

// both jaws segmented: one crown each
std::shared_ptr<DataModel::JawPair> makeSegmentedJawPair()
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    jawPair->setCaseType( Utils::CaseType::Orthodontical );
    addJaw( jawPair, JawType::Upper );
    addJaw( jawPair, JawType::Lower );
    addCrown( jawPair, 11 );
    addCrown( jawPair, 41 );
    return jawPair;
}

} // namespace

namespace Workflow::MatchTeeth
{

TEST( SmileInspectorTests_WorkflowStepMatchTeeth, NothingToDoWithoutPair )
{
    Step step;
    EXPECT_FALSE( step.hasWork( nullptr ).hasWork );
}

TEST( SmileInspectorTests_WorkflowStepMatchTeeth, NothingToDoBeforeSegmentation )
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    jawPair->setCaseType( Utils::CaseType::Orthodontical );
    addJaw( jawPair, JawType::Upper );
    addJaw( jawPair, JawType::Lower );
    Step step;
    EXPECT_FALSE( step.hasWork( jawPair ).hasWork );
}

TEST( SmileInspectorTests_WorkflowStepMatchTeeth, SegmentedPairWithoutTeethHasWorkForDialog )
{
    const auto jawPair = makeSegmentedJawPair();
    Step step;
    const auto work = step.hasWork( jawPair );
    EXPECT_TRUE( work.hasWork );
    // no dialog open: window opens it, nothing runs by itself
    EXPECT_FALSE( bool( work.callback ) );
    EXPECT_TRUE( step.runsHeadless() );
    EXPECT_EQ( step.getWorkflowType(), WorkflowType::MatchTeeth );
    EXPECT_EQ( step.stepName(), "Matching" );
}

TEST( SmileInspectorTests_WorkflowStepMatchTeeth, TeethNotMatchedYetAreWork )
{
    const auto jawPair = makeSegmentedJawPair();
    addTooth( jawPair, 11 );
    addTooth( jawPair, 41 )->setMatchedToLibraryTooth( true );
    Step step;
    EXPECT_TRUE( step.hasWork( jawPair ).hasWork );
}

TEST( SmileInspectorTests_WorkflowStepMatchTeeth, OpenDialogTakesTheWork )
{
    const auto jawPair = makeSegmentedJawPair();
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

} // namespace Workflow::MatchTeeth
