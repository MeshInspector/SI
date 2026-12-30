#include "DataModelUtils/CaseManagementScans.h"
#include "DataModelUtils/CaseValidation.h"
#include "DataModelUtils/Workflow/WorkflowAvailability.h"
#include "DataModelUtils/Workflow/WorkflowState.h"
#include "DataModelUtils/Workflow/WorkflowStepArticulation.h"
#include "DataModelUtils/Workflow/WorkflowStepSegmentation.h"

#include "DataModel/Case.h"
#include "DataModel/CaseObjects.h"
#include "DataModel/Crown.h"
#include "DataModel/Jaw.h"
#include "DataModel/JawPair.h"
#include "DataModel/JawScan.h"
#include "DataModel/JawType.h"

#include "Settings/AppConfig.h"

#include "MRMesh/MRCube.h"
#include "MRMesh/MRMesh.h"

#include <gtest/gtest.h>
#include <json/value.h>

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

// Where run stops: order of its list alone

namespace
{

// list of steps run takes for Orthodontical, those that ask AI with no right needed, laid over config as service layer,
// gone with object
class ScopedRunList
{
public:
    explicit ScopedRunList( const std::string& steps )
    {
        const auto error = AppConfig::applyJson(
            R"({ "technical": { "Workflow": { "FastForward": {
                "Steps": { "Segmentation": { "Permission": "" }, "Articulation": { "Permission": "" } },
                "Enabled": { "Orthodontical": [ )" +
            steps + R"( ] } } } } })" );
        EXPECT_TRUE( error.empty() ) << error;
    }
    ~ScopedRunList() { AppConfig::applyJson( "{}" ); }
    ScopedRunList( const ScopedRunList& ) = delete;
    ScopedRunList& operator=( const ScopedRunList& ) = delete;
};

// path of Next for Orthodontical, laid over config as service layer, gone with object
class ScopedNextPath
{
public:
    explicit ScopedNextPath( const std::string& steps )
    {
        const auto error = AppConfig::applyJson(
            R"({ "technical": { "Workflow": { "Path": { "Orthodontical": [ )" + steps + R"( ] } } } })" );
        EXPECT_TRUE( error.empty() ) << error;
    }
    ~ScopedNextPath() { AppConfig::applyJson( "{}" ); }
    ScopedNextPath( const ScopedNextPath& ) = delete;
    ScopedNextPath& operator=( const ScopedNextPath& ) = delete;
};

// choice of user for Orthodontical, gone with its object
class ScopedChoice
{
public:
    explicit ScopedChoice( const std::map<WorkflowType, bool>& steps )
    {
        Workflow::setFastForwardChoice( { { Utils::CaseType::Orthodontical, steps } } );
    }
    ~ScopedChoice() { Workflow::setFastForwardChoice( {} ); }
    ScopedChoice( const ScopedChoice& ) = delete;
    ScopedChoice& operator=( const ScopedChoice& ) = delete;
};

std::vector<WorkflowType> sOrthodonticalSteps()
{
    return Workflow::getFastForwardSteps( Utils::CaseType::Orthodontical );
}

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

// step itself with no right of user asked; outside of tests that walk it stands in nobody's way
template <typename Step>
class PermittedStep : public Step
{
public:
    virtual bool isAvailable() const override { return true; }
};

// both jaws scanned, nothing segmented and no axes: case as it is created
std::shared_ptr<DataModel::JawPair> sMakeScannedJaws()
{
    static PermittedStep<Workflow::Segmentation::Step> segmentation;
    static PermittedStep<Workflow::Articulation::Step> articulation;
    if ( !Workflow::getStep( WorkflowType::Segmentation ) )
        Workflow::registerStep( &segmentation );
    if ( !Workflow::getStep( WorkflowType::Articulation ) )
        Workflow::registerStep( &articulation );

    auto jawPair = sMakeTwoJaws();
    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        auto scan = std::make_shared<DataModel::JawScan>();
        scan->setJawType( jawType );
        DataModel::getJaw( jawPair, jawType )->addChild( scan );
    }
    return jawPair;
}

void sSetAxes( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    jawPair->setGlobalFacialOcclusalDirections( MR::Vector3f::plusY(), MR::Vector3f::plusZ() );
}

// jaw as segmentation leaves it, as far as steps ask
void sSegmentJaw( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    auto crown = std::make_shared<DataModel::Crown>();
    crown->setToothID( ToothID::fromFdi( jawType == JawType::Upper ? 11 : 31 ) );
    DataModel::addCrown( jawPair, std::move( crown ) );
}

// step run would take next
WorkflowType sNextInRun( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto step = Workflow::findFirstStepForFastForward( Utils::CaseType::Orthodontical, jawPair );
    return step ? step->getWorkflowType() : WorkflowType::None;
}

bool sOffered( const Utils::CaseType caseType, const WorkflowType step )
{
    const auto options = Workflow::getFastForwardOptions( caseType, sMakeTwoJaws() );
    return std::ranges::find( options, step ) != options.end();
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

// unlisted FinalPos has no place in run, before listed steps or after them; listed ones go by list
TEST( WorkflowRunOrder, UnlistedStepHasNoPlaceInRun )
{
    const ScopedRunList list( R"("Segmentation", "MatchTeeth", "OcclusalFacialSetup")" );
    const auto jawPair = sMakeTwoJaws();
    for ( const WorkflowType listed :
          { WorkflowType::Segmentation, WorkflowType::MatchTeeth, WorkflowType::OcclusalFacialSetup } )
    {
        EXPECT_FALSE( Workflow::isStepPast( jawPair, listed, WorkflowType::FinalPos ) );
        EXPECT_FALSE( Workflow::isStepPast( jawPair, WorkflowType::FinalPos, listed ) );
    }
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

// step of another case type has no place in run
TEST( WorkflowRunOrder, StepOfOtherCaseTypeIsNeverPast )
{
    const ScopedRunList list( R"("Segmentation", "MatchTeeth")" );
    const auto jawPair = sMakeTwoJaws();
    EXPECT_FALSE( Workflow::isStepPast( jawPair, WorkflowType::VeneerGenerator, WorkflowType::Segmentation ) );
    EXPECT_FALSE( Workflow::isStepPast( jawPair, WorkflowType::MatchTeeth, WorkflowType::VeneerGenerator ) );
}

// target of run without stop_after: last listed step of case with automatic part, Export left to user. Staging needs
// no sign-in to be permitted, so it is the one test asks for
TEST( WorkflowRunOrder, LastAutomaticStepLeavesStepOfUserOut )
{
    const ScopedRunList list( R"("Staging", "Export")" );
    const auto jawPair = sMakeTwoJaws();
    EXPECT_EQ(
        Workflow::getFastForwardLastAutomaticStep( Utils::CaseType::Orthodontical, jawPair ), WorkflowType::Staging );
}

// Attachments is step of case type as any other, off path of Next or not; step of another type is not, nor is
// Articulation with one jaw
TEST( WorkflowRunOrder, AttachmentsIsStepOfCaseType )
{
    const auto twoJaws = sMakeTwoJaws();
    EXPECT_TRUE( Workflow::canBeInRun( Utils::CaseType::Orthodontical, twoJaws, WorkflowType::Attachments ) );
    EXPECT_TRUE( Workflow::canBeInRun( Utils::CaseType::Orthodontical, twoJaws, WorkflowType::Staging ) );
    EXPECT_FALSE( Workflow::canBeInRun( Utils::CaseType::Orthodontical, twoJaws, WorkflowType::VeneerGenerator ) );
    EXPECT_FALSE( Workflow::canBeInRun( Utils::CaseType::Retainer, twoJaws, WorkflowType::Attachments ) );

    auto oneJaw = std::make_shared<DataModel::JawPair>();
    auto jaw = std::make_shared<DataModel::Jaw>();
    jaw->setJawType( JawType::Upper );
    oneJaw->addChild( jaw );
    EXPECT_FALSE( Workflow::canBeInRun( Utils::CaseType::Orthodontical, oneJaw, WorkflowType::Articulation ) );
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

// no choice of user: list of product as it is
TEST( WorkflowRunOrder, NoChoiceLeavesListOfProduct )
{
    const ScopedRunList list( R"("Segmentation", "Articulation", "MatchTeeth", "FinalPos")" );
    const std::vector<WorkflowType> expected{
        WorkflowType::Segmentation, WorkflowType::Articulation, WorkflowType::MatchTeeth, WorkflowType::FinalPos };
    EXPECT_EQ( sOrthodonticalSteps(), expected );
}

// step switched off leaves run, others keep their order, and run ends in last one left
TEST( WorkflowRunOrder, StepSwitchedOffLeavesRun )
{
    const ScopedRunList list( R"("Segmentation", "Articulation", "MatchTeeth", "FinalPos")" );
    const ScopedChoice choice( { { WorkflowType::Articulation, false }, { WorkflowType::FinalPos, false } } );
    const std::vector<WorkflowType> expected{ WorkflowType::Segmentation, WorkflowType::MatchTeeth };
    EXPECT_EQ( sOrthodonticalSteps(), expected );
    EXPECT_FALSE( Workflow::checkFastForwardEnabled( Utils::CaseType::Orthodontical, WorkflowType::FinalPos ) );
    EXPECT_EQ(
        Workflow::getFastForwardLanding( Utils::CaseType::Orthodontical, sMakeTwoJaws() ), WorkflowType::MatchTeeth );
}

// steps switched on come after what they build on, whatever else is listed
TEST( WorkflowRunOrder, StepsSwitchedOnTakeTheirPlace )
{
    const ScopedChoice choice(
        { { WorkflowType::Attachments, true },
          { WorkflowType::Staging, true },
          { WorkflowType::Articulation, true } } );
    {
        const ScopedRunList list( R"("Segmentation", "MatchTeeth", "FinalPos")" );
        const std::vector<WorkflowType> expected{ WorkflowType::Segmentation, WorkflowType::Articulation,
                                                  WorkflowType::MatchTeeth,   WorkflowType::FinalPos,
                                                  WorkflowType::Staging,      WorkflowType::Attachments };
        EXPECT_EQ( sOrthodonticalSteps(), expected );
        EXPECT_TRUE( Workflow::checkFastForwardEnabled( Utils::CaseType::Orthodontical, WorkflowType::Staging ) );
    }
    {
        // step of user listed last still ends run
        const ScopedRunList list( R"("Articulation", "FinalPos", "Export")" );
        const std::vector<WorkflowType> expected{
            WorkflowType::Articulation, WorkflowType::FinalPos, WorkflowType::Staging, WorkflowType::Attachments,
            WorkflowType::Export };
        EXPECT_EQ( sOrthodonticalSteps(), expected );
    }
}

// first step switched on in list that has nothing before it opens run
TEST( WorkflowRunOrder, FirstStepSwitchedOnOpensRun )
{
    const ScopedRunList list( R"("MatchTeeth")" );
    const ScopedChoice choice( { { WorkflowType::Segmentation, true } } );
    const std::vector<WorkflowType> expected{ WorkflowType::Segmentation, WorkflowType::MatchTeeth };
    EXPECT_EQ( sOrthodonticalSteps(), expected );
}

// choice that says what product does changes nothing, order of product included
TEST( WorkflowRunOrder, ChoiceSameAsProductKeepsItsOrder )
{
    const ScopedRunList list( R"("Articulation", "Segmentation")" );
    const ScopedChoice choice( { { WorkflowType::Segmentation, true }, { WorkflowType::Staging, false } } );
    const std::vector<WorkflowType> expected{ WorkflowType::Articulation, WorkflowType::Segmentation };
    EXPECT_EQ( sOrthodonticalSteps(), expected );
}

// step of user's is never switched: run ends in it, and does not do it
TEST( WorkflowRunOrder, StepWithoutAutomaticPartIsNotChosen )
{
    const ScopedRunList list( R"("Segmentation", "Export")" );
    const ScopedChoice choice( { { WorkflowType::Export, false }, { WorkflowType::OcclusalFacialSetup, true } } );
    const std::vector<WorkflowType> expected{ WorkflowType::Segmentation, WorkflowType::Export };
    EXPECT_EQ( sOrthodonticalSteps(), expected );
}

// choice is of one case type
TEST( WorkflowRunOrder, ChoiceIsKeptByCaseType )
{
    const auto before = Workflow::getFastForwardSteps( Utils::CaseType::Retainer );
    const ScopedChoice choice( { { WorkflowType::Segmentation, false } } );
    EXPECT_EQ( Workflow::getFastForwardSteps( Utils::CaseType::Retainer ), before );
}

// only what differs from product is kept, so product changed later is followed in other steps
TEST( WorkflowRunOrder, ChoosingBackWhatProductDoesForgetsChoice )
{
    const ScopedChoice cleanup( {} );
    const ScopedRunList list( R"("Segmentation", "MatchTeeth")" );
    Workflow::chooseFastForwardStep( Utils::CaseType::Orthodontical, WorkflowType::Staging, true );
    Workflow::chooseFastForwardStep( Utils::CaseType::Orthodontical, WorkflowType::MatchTeeth, false );
    const std::map<WorkflowType, bool> expected{ { WorkflowType::Staging, true }, { WorkflowType::MatchTeeth, false } };
    EXPECT_EQ( Workflow::getFastForwardChoice().at( Utils::CaseType::Orthodontical ), expected );

    Workflow::chooseFastForwardStep( Utils::CaseType::Orthodontical, WorkflowType::Staging, false );
    Workflow::chooseFastForwardStep( Utils::CaseType::Orthodontical, WorkflowType::MatchTeeth, true );
    EXPECT_TRUE( Workflow::getFastForwardChoice().empty() );
}

// user is offered steps of case type that work by themselves
TEST( WorkflowRunOrder, OptionsAreAutomaticStepsOfCaseType )
{
    EXPECT_TRUE( sOffered( Utils::CaseType::Orthodontical, WorkflowType::Articulation ) );
    EXPECT_TRUE( sOffered( Utils::CaseType::Orthodontical, WorkflowType::Staging ) );
    EXPECT_TRUE( sOffered( Utils::CaseType::Orthodontical, WorkflowType::Attachments ) );
    EXPECT_TRUE( sOffered( Utils::CaseType::Orthodontical, WorkflowType::RealGingiva ) );
    EXPECT_FALSE( sOffered( Utils::CaseType::Orthodontical, WorkflowType::OcclusalFacialSetup ) );
    EXPECT_FALSE( sOffered( Utils::CaseType::Orthodontical, WorkflowType::Export ) );
    EXPECT_TRUE( sOffered( Utils::CaseType::Retainer, WorkflowType::MatchTeeth ) );
    EXPECT_FALSE( sOffered( Utils::CaseType::Retainer, WorkflowType::Attachments ) );
    EXPECT_FALSE( sOffered( Utils::CaseType::Retainer, WorkflowType::RealGingiva ) );
}

// articulation listed first waits for segmentation to give pair its axes
TEST( WorkflowRunOrder, ArticulationListedFirstWaitsForSegmentation )
{
    const ScopedRunList list( R"("Articulation", "Segmentation")" );
    const auto jawPair = sMakeScannedJaws();
    EXPECT_EQ( sNextInRun( jawPair ), WorkflowType::Segmentation );

    sSegmentJaw( jawPair, JawType::Lower );
    sSegmentJaw( jawPair, JawType::Upper );
    sSetAxes( jawPair );
    EXPECT_EQ( sNextInRun( jawPair ), WorkflowType::Articulation );
}

// with segmentation switched off nothing gives pair its axes: articulation is left to user, unless user set them
TEST( WorkflowRunOrder, ArticulationWaitsForAxesWithoutSegmentation )
{
    const ScopedRunList list( R"("Segmentation", "Articulation")" );
    const ScopedChoice choice( { { WorkflowType::Segmentation, false } } );
    const auto jawPair = sMakeScannedJaws();
    EXPECT_EQ( sNextInRun( jawPair ), WorkflowType::None );

    sSetAxes( jawPair );
    EXPECT_EQ( sNextInRun( jawPair ), WorkflowType::Articulation );
}

// options go as run takes them: in order of list, unlisted ones where they would stand once switched on
TEST( WorkflowRunOrder, OptionsGoInOrderOfList )
{
    const ScopedRunList list( R"("Articulation", "Segmentation", "FinalPos", "Export")" );
    const std::vector<WorkflowType> expected{
        WorkflowType::Articulation, WorkflowType::Segmentation, WorkflowType::MatchTeeth, WorkflowType::RealGingiva,
        WorkflowType::FinalPos,     WorkflowType::Staging,      WorkflowType::Attachments };
    EXPECT_EQ( Workflow::getFastForwardOptions( Utils::CaseType::Orthodontical, sMakeTwoJaws() ), expected );
}

// what user switched counts only where run goes other way than configuration alone would have it
TEST( WorkflowRunOrder, ChangedStepsAreThoseRunTakesOtherwise )
{
    const ScopedRunList list( R"("Segmentation", "MatchTeeth", "FinalPos")" );
    const auto changed = []
    {
        return Workflow::getFastForwardChangedSteps( Utils::CaseType::Orthodontical, sMakeTwoJaws() );
    };
    EXPECT_TRUE( changed().empty() );

    const ScopedChoice choice(
        { { WorkflowType::Staging, true },
          { WorkflowType::MatchTeeth, false },
          { WorkflowType::FinalPos, true },
          { WorkflowType::Articulation, false } } );
    const std::vector<WorkflowType> expected{ WorkflowType::MatchTeeth, WorkflowType::Staging };
    EXPECT_EQ( changed(), expected );

    // configuration came to do the same, choice stays stored and changes nothing
    const ScopedRunList sameAsChoice( R"("Segmentation", "FinalPos", "Staging")" );
    EXPECT_TRUE( changed().empty() );
}

// with no case open jaws are not known: options are those of case with both
TEST( WorkflowRunOrder, OptionsWithoutCaseAreThoseOfTwoJaws )
{
    for ( const auto caseType :
          { Utils::CaseType::Orthodontical, Utils::CaseType::Retainer, Utils::CaseType::Veneer,
            Utils::CaseType::Nightguards, Utils::CaseType::Braces } )
        EXPECT_EQ(
            Workflow::getFastForwardOptions( caseType, nullptr ),
            Workflow::getFastForwardOptions( caseType, sMakeTwoJaws() ) );
}

// path of Next is configuration's, without Real Gingiva and Attachments by default; steps of case type have them
TEST( WorkflowRunOrder, StepsOfCaseTypeHaveWhatPathOfNextLacks )
{
    const auto jawPair = sMakeTwoJaws();
    const std::vector<WorkflowType> next{
        WorkflowType::OcclusalFacialSetup,
        WorkflowType::Articulation,
        WorkflowType::Segmentation,
        WorkflowType::MatchTeeth,
        WorkflowType::FinalPos,
        WorkflowType::Staging,
        WorkflowType::Export };
    EXPECT_EQ( Workflow::getWorkflowPath( Utils::CaseType::Orthodontical, jawPair ), next );

    auto steps = next;
    steps.insert( steps.begin() + 4, WorkflowType::RealGingiva );
    steps.insert( steps.end() - 1, WorkflowType::Attachments );
    EXPECT_EQ( Workflow::getWorkflowSteps( Utils::CaseType::Orthodontical ), steps );

    const std::vector<WorkflowType> retainer{
        WorkflowType::OcclusalFacialSetup, WorkflowType::Segmentation, WorkflowType::MatchTeeth, WorkflowType::Export };
    EXPECT_EQ( Workflow::getWorkflowSteps( Utils::CaseType::Retainer ), retainer );
    EXPECT_TRUE( Workflow::getWorkflowSteps( Utils::CaseType::ModelPreparation ).empty() );
}

// path given in configuration is what Next walks, Real Gingiva included; steps of case type stay code's
TEST( WorkflowRunOrder, PathOfNextIsConfigured )
{
    const ScopedNextPath path(
        R"("OcclusalFacialSetup", "Articulation", "Segmentation", "MatchTeeth", "RealGingiva", "FinalPos")" );
    const auto jawPair = sMakeTwoJaws();
    const std::vector<WorkflowType> next{ WorkflowType::OcclusalFacialSetup, WorkflowType::Articulation,
                                          WorkflowType::Segmentation,        WorkflowType::MatchTeeth,
                                          WorkflowType::RealGingiva,         WorkflowType::FinalPos };
    EXPECT_EQ( Workflow::getWorkflowPath( Utils::CaseType::Orthodontical, jawPair ), next );
    EXPECT_EQ(
        Workflow::getNextStep( Utils::CaseType::Orthodontical, WorkflowType::MatchTeeth, jawPair ),
        WorkflowType::RealGingiva );
    EXPECT_EQ( Workflow::getWorkflowSteps( Utils::CaseType::Orthodontical ).back(), WorkflowType::Export );
}

// articulation puts one jaw against another: no step of Next with one jaw, configured or not
TEST( WorkflowRunOrder, PathOfNextLacksArticulationWithOneJaw )
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    jawPair->setCaseType( Utils::CaseType::Orthodontical );
    auto jaw = std::make_shared<DataModel::Jaw>();
    jaw->setJawType( JawType::Upper );
    jawPair->addChild( jaw );

    const auto next = Workflow::getWorkflowPath( Utils::CaseType::Orthodontical, jawPair );
    EXPECT_EQ( std::ranges::find( next, WorkflowType::Articulation ), next.end() );
    EXPECT_NE( std::ranges::find( next, WorkflowType::Segmentation ), next.end() );
}

// step of another case type and step listed twice are left out of path; Attachments stays, Staging or not
TEST( WorkflowRunOrder, PathOfNextLeavesOutWhatCaseTypeHasNot )
{
    const ScopedNextPath path(
        R"("OcclusalFacialSetup", "Segmentation", "VeneerGenerator", "MatchTeeth", "MatchTeeth", "Attachments")" );
    const std::vector<WorkflowType> next{
        WorkflowType::OcclusalFacialSetup, WorkflowType::Segmentation, WorkflowType::MatchTeeth,
        WorkflowType::Attachments };
    EXPECT_EQ( Workflow::getWorkflowPath( Utils::CaseType::Orthodontical, sMakeTwoJaws() ), next );
}

// checks of case go over steps of case type, whatever path of Next, one of attachments once though at two steps
TEST( WorkflowRunOrder, CaseChecksAreOfStepsOfCaseTypeEachOnce )
{
    const ScopedNextPath path( R"("Segmentation", "MatchTeeth")" );
    const auto outcomes = CaseValidation::runEveryChecker( Utils::CaseType::Orthodontical, sMakeTwoJaws() );
    const auto attachments = std::ranges::count_if(
        outcomes,
        []( const CaseValidation::CaseValidationResult& outcome ) { return outcome.checker.name == "Attachments"; } );
    EXPECT_EQ( attachments, 1 );
}

// CMS case of console run is ModelPreparation: revision made of its scans is of application, path of Next its
TEST( WorkflowRunOrder, RevisionOfModelPreparationCaseIsOfApplication )
{
    DataModel::CaseMetadata metadata;
    metadata.caseType = Utils::CaseType::ModelPreparation;
    CaseManagement::PrepareScansResult scans;
    scans.scans.push_back( { .mesh = std::make_shared<MR::Mesh>( MR::makeCube() ), .jawType = JawType::Upper } );
    ASSERT_TRUE(
        CaseManagement::createCaseFromScans(
            "model_preparation", std::move( metadata ), scans, {}, false, {}, {}, {} ) );
    const auto jawPair = DataModel::Case::instance().getJawPair( 0 );
    EXPECT_EQ( DataModel::Case::instance().getCaseType(), Utils::CaseType::ModelPreparation );
    EXPECT_EQ( jawPair->getCaseType(), Utils::CaseType::Orthodontical );
    EXPECT_FALSE( Workflow::getWorkflowPath( jawPair->getCaseType(), jawPair ).empty() );
    DataModel::Case::instance().reset();
}

// listed, Real Gingiva is in run with path of Next lacking it: after MatchTeeth, and where run ends if listed last
TEST( WorkflowRunOrder, ListedRealGingivaIsInRunOffPathOfNext )
{
    const ScopedRunList list( R"("Segmentation", "MatchTeeth", "RealGingiva")" );
    const auto jawPair = sMakeTwoJaws();
    EXPECT_TRUE( Workflow::isStepPast( jawPair, WorkflowType::RealGingiva, WorkflowType::MatchTeeth ) );
    EXPECT_EQ( Workflow::getFastForwardLanding( Utils::CaseType::Orthodontical, jawPair ), WorkflowType::RealGingiva );
    EXPECT_EQ(
        Workflow::getFastForwardLastAutomaticStep( Utils::CaseType::Orthodontical, jawPair ),
        WorkflowType::RealGingiva );
}

// unlisted, Real Gingiva is no step of run, in path of Next or not
TEST( WorkflowRunOrder, UnlistedRealGingivaIsNotInRun )
{
    const ScopedRunList list( R"("Segmentation", "MatchTeeth")" );
    const auto jawPair = sMakeTwoJaws();
    EXPECT_EQ(
        Workflow::getFastForwardLastAutomaticStep( Utils::CaseType::Orthodontical, jawPair ),
        WorkflowType::MatchTeeth );
    EXPECT_FALSE( Workflow::checkFastForwardEnabled( Utils::CaseType::Orthodontical, WorkflowType::RealGingiva ) );
}

// choice comes back from user config as it was put there; what it does not know there is skipped
TEST( WorkflowRunOrder, ChoiceIsReadBackAsStored )
{
    const Workflow::FastForwardChoice choice{
        { Utils::CaseType::Orthodontical, { { WorkflowType::Staging, true }, { WorkflowType::FinalPos, false } } },
        { Utils::CaseType::Retainer, { { WorkflowType::MatchTeeth, false } } } };
    auto stored = Workflow::serializeFastForwardChoice( choice );
    EXPECT_EQ( Workflow::parseFastForwardChoice( stored ), choice );

    stored["NoSuchCaseType"]["Staging"] = true;
    stored["Orthodontical"]["NoSuchStep"] = true;
    stored["Orthodontical"]["Attachments"] = "yes";
    stored["Braces"] = 1;
    EXPECT_EQ( Workflow::parseFastForwardChoice( stored ), choice );

    EXPECT_TRUE( Workflow::parseFastForwardChoice( {} ).empty() );
    EXPECT_TRUE( Workflow::parseFastForwardChoice( "text" ).empty() );
    EXPECT_TRUE( Workflow::parseFastForwardChoice( Workflow::serializeFastForwardChoice( {} ) ).empty() );
}
