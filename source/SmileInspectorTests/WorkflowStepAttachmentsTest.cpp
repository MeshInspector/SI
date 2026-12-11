#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/Workflow/WorkflowAvailability.h"
#include "DataModelUtils/Workflow/WorkflowStepAttachments.h"

#include "DataModel/Attachment.h"
#include "DataModel/CaseObjects.h"
#include "DataModel/Jaw.h"
#include "DataModel/JawPair.h"
#include "DataModel/JawType.h"
#include "DataModel/Tooth.h"
#include "DataModel/ToothChart.h"
#include "DataModel/ToothStages.h"

#include "MRMesh/MRConstants.h"

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <string>

// Attachments step asked without registry and without window: what it answers by data of case and preset

namespace
{

using namespace AttachmentPresets;

constexpr float cRuleDegrees = 5.f;

std::shared_ptr<DataModel::Tooth> sAddTooth( const std::shared_ptr<DataModel::JawPair>& jawPair, const int fdi )
{
    auto tooth = std::make_shared<DataModel::Tooth>();
    tooth->setToothID( ToothID::fromFdi( fdi ) );
    tooth->setOrigin( MR::Vector3f{} );
    tooth->setBuccalDirection( MR::Vector3f::plusY() );
    tooth->setOcclusalDirection( MR::Vector3f::plusZ() );
    tooth->getStages().initStages();
    DataModel::addTooth( jawPair, tooth );
    DataModel::setToothStatus( jawPair, tooth->getToothID(), ToothChartStatus::Exist );
    return tooth;
}

// pair with 11 and 41; 11 turned by @p degrees about occlusal axis
std::shared_ptr<DataModel::JawPair> sMakeJawPair( const float degrees )
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    jawPair->setCaseType( Utils::CaseType::Orthodontical );
    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        auto jaw = std::make_shared<DataModel::Jaw>();
        jaw->setJawType( jawType );
        jawPair->addChild( jaw );
    }
    sAddTooth( jawPair, 11 )
        ->getStages()
        .setFinalXf(
            MR::AffineXf3f::linear( MR::Matrix3f::rotation( MR::Vector3f::plusZ(), degrees * MR::PI_F / 180.f ) ) );
    sAddTooth( jawPair, 41 );
    return jawPair;
}

// rotational activator on 11 past cRuleDegrees
Preset sPreset()
{
    Preset preset;
    preset.activators["rotation"] = Activator{ .library = "lib", .shape = "Rotation CW" };
    preset.teeth["11"] = ToothRules{
        .priorities = std::vector<Rule>{ Rule{
            .activator = "rotation", .rotation = Bounds{ .outside = Interval{ -cRuleDegrees, cRuleDegrees } } } } };
    return preset;
}

void sPutAttachment( const std::shared_ptr<DataModel::JawPair>& jawPair, const int fdi )
{
    DataModel::addAttachment(
        DataModel::getTooth( jawPair, ToothID::fromFdi( fdi ) ),
        DataModel::makeAttachment( { .mesh = std::make_shared<MR::Mesh>(), .shapeName = "Button" } ) );
}

// what step hands to onDone of its run, which in place is called before runHeadless returns
std::optional<MR::Expected<void>> sRun(
    Workflow::Attachments::Step& step, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    std::optional<MR::Expected<void>> result;
    step.runHeadless(
        jawPair, { .mainThread = Threading::MainThread::inPlace() },
        [&result]( MR::Expected<void> done ) { result = std::move( done ); } );
    return result;
}

} // namespace

TEST( AttachmentsStep, ItSaysWhichStepItIs )
{
    const Workflow::Attachments::Step step;
    EXPECT_EQ( step.getWorkflowType(), WorkflowType::Attachments );
    EXPECT_EQ( step.stepName(), "Attachments" );
    EXPECT_TRUE( step.runsHeadless() );
    // its right in configuration is empty
    EXPECT_TRUE( step.isAvailable() );
}

TEST( AttachmentsStep, PresetAsksForToothThatMovesPastRule )
{
    EXPECT_TRUE( Workflow::Attachments::presetAsksForAttachments( sMakeJawPair( 2.f * cRuleDegrees ), sPreset() ) );
}

TEST( AttachmentsStep, PresetAsksNothingForToothThatHardlyMoves )
{
    EXPECT_FALSE( Workflow::Attachments::presetAsksForAttachments( sMakeJawPair( cRuleDegrees / 2.f ), sPreset() ) );
}

TEST( AttachmentsStep, NoPairAsksNothingAndCarriesNothing )
{
    EXPECT_FALSE( Workflow::Attachments::presetAsksForAttachments( {}, sPreset() ) );
    EXPECT_FALSE( Workflow::Attachments::hasAttachments( {} ) );
}

// any attachment counts, not only one preset puts: tooth it stands on need not be one preset asks for
TEST( AttachmentsStep, AnyAttachmentOnPairCounts )
{
    const auto jawPair = sMakeJawPair( 0.f );
    EXPECT_FALSE( Workflow::Attachments::hasAttachments( jawPair ) );
    sPutAttachment( jawPair, 41 );
    EXPECT_TRUE( Workflow::Attachments::hasAttachments( jawPair ) );
}

// pair carrying attachment is someone's work already, whatever preset of configuration asks
TEST( AttachmentsStep, PairCarryingAttachmentIsNoWork )
{
    const auto jawPair = sMakeJawPair( 2.f * cRuleDegrees );
    sPutAttachment( jawPair, 41 );
    Workflow::Attachments::Step step;
    EXPECT_FALSE( step.hasWork( jawPair ).hasWork );
}

TEST( AttachmentsStep, NoPairIsNoWork )
{
    Workflow::Attachments::Step step;
    EXPECT_FALSE( step.hasWork( {} ).hasWork );
}

// attachment goes on tooth: pair with none has nothing for step, as tool is not available on it
TEST( AttachmentsStep, PairWithoutTeethIsNoWork )
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    jawPair->setCaseType( Utils::CaseType::Orthodontical );
    auto jaw = std::make_shared<DataModel::Jaw>();
    jaw->setJawType( JawType::Upper );
    jawPair->addChild( jaw );

    EXPECT_FALSE(
        Workflow::checkWorkflowTypeAvailable( Utils::CaseType::Orthodontical, WorkflowType::Attachments, jawPair ) );
    Workflow::Attachments::Step step;
    EXPECT_FALSE( step.hasWork( jawPair ).hasWork );
}

// step places by configuration itself; with no pair there is nothing to place on
TEST( AttachmentsStep, RunOnNoPairFails )
{
    Workflow::Attachments::Step step;
    const auto result = sRun( step, {} );
    ASSERT_TRUE( result.has_value() );
    EXPECT_FALSE( *result );
}

TEST( AttachmentsStep, RunHandsPairToPlacementAndItsAnswerBack )
{
    const auto jawPair = sMakeJawPair( 0.f );
    Workflow::Attachments::Step step;
    std::shared_ptr<DataModel::JawPair> handed;
    step.setPlacement(
        [&handed]( const std::shared_ptr<DataModel::JawPair>& pair ) -> MR::Expected<void>
        {
            handed = pair;
            return MR::unexpected( std::string( "nothing could be placed" ) );
        } );
    const auto result = sRun( step, jawPair );
    EXPECT_EQ( handed, jawPair );
    ASSERT_TRUE( result.has_value() );
    ASSERT_FALSE( *result );
    EXPECT_EQ( result->error(), "nothing could be placed" );
}
