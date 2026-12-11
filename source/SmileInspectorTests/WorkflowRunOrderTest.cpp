#include "DataModelUtils/Workflow/WorkflowState.h"

#include "DataModel/Jaw.h"
#include "DataModel/JawPair.h"
#include "DataModel/JawType.h"

#include "Settings/AppConfig.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>

// Where run stops: order product lists steps in, a step list lacks placed by path

namespace
{

// list of steps run takes for Orthodontical, laid over config as service layer, gone with the object
class ScopedRunList
{
public:
    explicit ScopedRunList( const std::string& steps )
    {
        const auto error = AppConfig::applyJson(
            R"({ "technical": { "Workflow": { "FastForward": { "Enabled": { "Orthodontical": [ )" + steps +
            R"( ] } } } } })" );
        EXPECT_TRUE( error.empty() ) << error;
    }
    ~ScopedRunList() { AppConfig::applyJson( "{}" ); }
    ScopedRunList( const ScopedRunList& ) = delete;
    ScopedRunList& operator=( const ScopedRunList& ) = delete;
};

// two jaws: path is OcclusalFacialSetup, Articulation, Segmentation, MatchTeeth, FinalPos, Staging, Export
std::shared_ptr<DataModel::JawPair> sMakeTwoJaws()
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    jawPair->setCaseType( Utils::CaseType::Orthodontical );
    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        auto jaw = std::make_shared<DataModel::Jaw>();
        jaw->setJawType( jawType );
        jawPair->addChild( jaw );
    }
    return jawPair;
}

} // namespace

// path puts Articulation first; run takes it after Segmentation, as list does
TEST( WorkflowRunOrder, ListedStepsGoInOrderOfList )
{
    const ScopedRunList list( R"("Segmentation", "Articulation", "MatchTeeth")" );
    const auto jawPair = sMakeTwoJaws();
    EXPECT_TRUE( Workflow::isStepPast( jawPair, WorkflowType::Articulation, WorkflowType::Segmentation ) );
    EXPECT_FALSE( Workflow::isStepPast( jawPair, WorkflowType::Segmentation, WorkflowType::Articulation ) );
    EXPECT_FALSE( Workflow::isStepPast( jawPair, WorkflowType::Segmentation, WorkflowType::MatchTeeth ) );
}

// unlisted FinalPos stands after every listed step path puts before it, OcclusalFacialSetup listed last included
TEST( WorkflowRunOrder, UnlistedTargetStandsAfterListedStepsBeforeItOnPath )
{
    const ScopedRunList list( R"("Segmentation", "MatchTeeth", "OcclusalFacialSetup")" );
    const auto jawPair = sMakeTwoJaws();
    for ( const WorkflowType listed :
          { WorkflowType::Segmentation, WorkflowType::MatchTeeth, WorkflowType::OcclusalFacialSetup } )
        EXPECT_FALSE( Workflow::isStepPast( jawPair, listed, WorkflowType::FinalPos ) );
    EXPECT_TRUE( Workflow::isStepPast( jawPair, WorkflowType::OcclusalFacialSetup, WorkflowType::MatchTeeth ) );
}

// same pair of listed steps compares alike whatever target is listed or not
TEST( WorkflowRunOrder, OrderOfListedStepsDoesNotDependOnTarget )
{
    const ScopedRunList list( R"("Segmentation", "MatchTeeth", "OcclusalFacialSetup")" );
    const auto jawPair = sMakeTwoJaws();
    EXPECT_TRUE( Workflow::isStepPast( jawPair, WorkflowType::OcclusalFacialSetup, WorkflowType::Segmentation ) );
    EXPECT_FALSE( Workflow::isStepPast( jawPair, WorkflowType::Segmentation, WorkflowType::OcclusalFacialSetup ) );
}

// unlisted Articulation comes before unlisted FinalPos, as path has them
TEST( WorkflowRunOrder, UnlistedStepsKeepOrderOfPath )
{
    const ScopedRunList list( R"("Segmentation", "MatchTeeth")" );
    const auto jawPair = sMakeTwoJaws();
    EXPECT_FALSE( Workflow::isStepPast( jawPair, WorkflowType::Articulation, WorkflowType::FinalPos ) );
    EXPECT_TRUE( Workflow::isStepPast( jawPair, WorkflowType::FinalPos, WorkflowType::Articulation ) );
}

// step neither listed nor on path has no place in run
TEST( WorkflowRunOrder, StepOffPathAndListIsNeverPast )
{
    const ScopedRunList list( R"("Segmentation", "MatchTeeth")" );
    const auto jawPair = sMakeTwoJaws();
    EXPECT_FALSE( Workflow::isStepPast( jawPair, WorkflowType::VeneerGenerator, WorkflowType::Segmentation ) );
    EXPECT_FALSE( Workflow::isStepPast( jawPair, WorkflowType::MatchTeeth, WorkflowType::VeneerGenerator ) );
}

// target of run without stop_after: last listed step on path with automatic part, Export left to user. Staging needs
// no sign-in to be permitted, so it is the one test asks for
TEST( WorkflowRunOrder, LastAutomaticStepLeavesStepOfUserOut )
{
    const ScopedRunList list( R"("Staging", "Export")" );
    const auto jawPair = sMakeTwoJaws();
    EXPECT_EQ(
        Workflow::getFastForwardLastAutomaticStep( Utils::CaseType::Orthodontical, jawPair ), WorkflowType::Staging );
}

// tool off path: run may take it, as it may a step of path; anything else off path it may not
TEST( WorkflowRunOrder, AttachmentsCanBeInRunOffPath )
{
    const auto jawPair = sMakeTwoJaws();
    const auto path = Workflow::getWorkflowPath( Utils::CaseType::Orthodontical, jawPair );
    EXPECT_TRUE( Workflow::canBeInRun( path, WorkflowType::Attachments ) );
    EXPECT_TRUE( Workflow::canBeInRun( path, WorkflowType::Staging ) );
    EXPECT_FALSE( Workflow::canBeInRun( path, WorkflowType::VeneerGenerator ) );
}

// listed after Staging, it comes after it, and is target of run with no stop_after
TEST( WorkflowRunOrder, ListedAttachmentsComeWhereListPutsThem )
{
    const ScopedRunList list( R"("Staging", "Attachments")" );
    const auto jawPair = sMakeTwoJaws();
    EXPECT_TRUE( Workflow::isStepPast( jawPair, WorkflowType::Attachments, WorkflowType::Staging ) );
    EXPECT_FALSE( Workflow::isStepPast( jawPair, WorkflowType::Staging, WorkflowType::Attachments ) );
    EXPECT_EQ(
        Workflow::getFastForwardLastAutomaticStep( Utils::CaseType::Orthodontical, jawPair ),
        WorkflowType::Attachments );
}

// run ends in what list names last, tool too; listed twice, last one is where
TEST( WorkflowRunOrder, RunEndsInStepListedLast )
{
    const auto jawPair = sMakeTwoJaws();
    {
        const ScopedRunList list( R"("FinalPos", "Staging", "Attachments")" );
        EXPECT_EQ(
            Workflow::getFastForwardLanding( Utils::CaseType::Orthodontical, jawPair ), WorkflowType::Attachments );
    }
    {
        const ScopedRunList list( R"("FinalPos", "Staging", "Attachments", "Staging")" );
        EXPECT_EQ( Workflow::getFastForwardLanding( Utils::CaseType::Orthodontical, jawPair ), WorkflowType::Staging );
    }
}

// unlisted tool is no step of run
TEST( WorkflowRunOrder, UnlistedAttachmentsAreNotInRun )
{
    const ScopedRunList list( R"("Segmentation", "MatchTeeth")" );
    const auto jawPair = sMakeTwoJaws();
    EXPECT_FALSE( Workflow::isStepPast( jawPair, WorkflowType::Attachments, WorkflowType::Segmentation ) );
    EXPECT_FALSE( Workflow::isStepPast( jawPair, WorkflowType::MatchTeeth, WorkflowType::Attachments ) );
}
