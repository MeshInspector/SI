#include "DataModelUtils/AttachmentsCorrectness.h"

#include "DataModel/JawPair.h"

#include "MRMesh/MRCube.h"
#include "MRMesh/MRMesh.h"

#include <gtest/gtest.h>

namespace
{

using Range = DataModel::Attachment::AvailabilityRange;
using Verdict = AttachmentsCorrectness::RangeVerdict;
using ContactVerdict = AttachmentsCorrectness::ToothContactVerdict;

constexpr int cForever = std::numeric_limits<int>::max();

Verdict classify( const int start, const int end, const int lastStage )
{
    return AttachmentsCorrectness::classifyRange( Range{ .stageStart = start, .stageEnd = end }, lastStage );
}

// A unit cube attachment placed by `attachmentToTooth` in a 10 mm cube standing for the tooth. The
// cube spans [-5, 5] x [-5, 5] x [0, 10]: asymmetric along z, so that a wrongly inverted transform
// gives a different verdict instead of a mirrored but equally valid one.
ContactVerdict classifyContact( const MR::AffineXf3f& attachmentToTooth )
{
    const MR::Mesh toothMesh = MR::makeCube( MR::Vector3f::diagonal( 10.f ), MR::Vector3f( -5.f, -5.f, 0.f ) );
    const MR::Mesh attachmentMesh = MR::makeCube();
    return AttachmentsCorrectness::classifyToothContact( attachmentMesh, toothMesh, attachmentToTooth );
}

ContactVerdict classifyShiftedContact( const MR::Vector3f& attachmentShift )
{
    return classifyContact( MR::AffineXf3f::translation( attachmentShift ) );
}

std::shared_ptr<DataModel::JawPair> makeUpperJaw()
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    auto jaw = std::make_shared<DataModel::Jaw>();
    jaw->setJawType( JawType::Upper );
    jawPair->addChild( jaw );
    return jawPair;
}

std::shared_ptr<DataModel::Tooth> addUpperTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, int fdi, MR::Mesh mesh )
{
    auto tooth = std::make_shared<DataModel::Tooth>();
    tooth->setToothID( ToothID::fromFdi( fdi ) );
    tooth->setMesh( std::make_shared<MR::Mesh>( std::move( mesh ) ) );
    DataModel::addTooth( jawPair, tooth );
    DataModel::setToothStatus( jawPair, tooth->getToothID(), ToothChartStatus::Exist );
    return tooth;
}

std::shared_ptr<DataModel::Attachment> addAttachment(
    const std::shared_ptr<DataModel::JawPair>& jawPair, int toothFdi, MR::Mesh rawMesh, const MR::AffineXf3f& xf )
{
    const auto tooth = DataModel::getTooth( jawPair, ToothID::fromFdi( toothFdi ) );
    auto att = std::make_shared<DataModel::Attachment>();
    att->setMesh( std::make_shared<MR::Mesh>( std::move( rawMesh ) ) );
    att->setXf( xf );
    DataModel::addAttachment( tooth, att );
    return att;
}

AttachmentsCorrectness::CheckSettings checkSettings( const bool allProblems )
{
    auto settings = AttachmentsCorrectness::checkSettingsFromConfig();
    settings.checkAllProblems = allProblems;
    return settings;
}

std::vector<AttachmentsCorrectness::Problem> runCheck(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const bool allProblems = true )
{
    DataModel::initStageController( jawPair );
    return AttachmentsCorrectness::check( jawPair, checkSettings( allProblems ) );
}

std::vector<AttachmentsCorrectness::Problem> runCheckShown(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int stage )
{
    DataModel::initStageController( jawPair );
    return AttachmentsCorrectness::checkShown( jawPair, stage, checkSettings( true ) );
}

std::vector<AttachmentsCorrectness::Problem> problemsOfType(
    const std::vector<AttachmentsCorrectness::Problem>& all, const AttachmentsCorrectness::ProblemType type )
{
    std::vector<AttachmentsCorrectness::Problem> result;
    std::copy_if(
        all.begin(), all.end(), std::back_inserter( result ), [type]( const auto& p ) { return p.type == type; } );
    return result;
}

std::vector<AttachmentsCorrectness::Problem> closeToNeighborProblems(
    const std::vector<AttachmentsCorrectness::Problem>& all )
{
    return problemsOfType( all, AttachmentsCorrectness::ProblemType::CloseToNeighborTooth );
}

} // namespace

TEST( SmileInspectorTests_AttachmentsCorrectness, RangeVerdictOk )
{
    EXPECT_EQ( classify( 0, cForever, 17 ), Verdict::Ok );
    EXPECT_EQ( classify( 1, 5, 17 ), Verdict::Ok );
    EXPECT_EQ( classify( 6, 6, 17 ), Verdict::Ok );
    EXPECT_EQ( classify( 11, 12, 12 ), Verdict::Ok );
    EXPECT_EQ( classify( 17, 17, 17 ), Verdict::Ok );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, RangeVerdictEmpty )
{
    EXPECT_EQ( classify( 5, 3, 17 ), Verdict::Empty );
    EXPECT_EQ( classify( -1, 5, 17 ), Verdict::Empty );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, RangeVerdictStartsAfterLastStage )
{
    EXPECT_EQ( classify( 11, cForever, 10 ), Verdict::StartsAfterLastStage );
    EXPECT_EQ( classify( 11, 17, 10 ), Verdict::StartsAfterLastStage );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, RangeVerdictInitialModelOnly )
{
    EXPECT_EQ( classify( 0, 0, 17 ), Verdict::InitialModelOnly );

    EXPECT_EQ( classify( 0, cForever, 0 ), Verdict::InitialModelOnly );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, StageChecksSkippedWithoutAFinalPosition )
{
    EXPECT_FALSE( AttachmentsCorrectness::hasStagesToCheck( 0 ) );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, StageChecksRunOnTheFinalPositionBeforeStaging )
{
    // index 1 is the final position: initial + final, with no intermediate stage in between
    EXPECT_TRUE( AttachmentsCorrectness::hasStagesToCheck( 1 ) );

    EXPECT_TRUE( AttachmentsCorrectness::hasStagesToCheck( 17 ) );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, ToothContactOk )
{
    EXPECT_EQ( classifyShiftedContact( { 5.f, 0.f, 5.f } ), ContactVerdict::Ok );
    EXPECT_EQ( classifyShiftedContact( { -5.f, 2.f, 5.f } ), ContactVerdict::Ok );
    EXPECT_EQ( classifyShiftedContact( { 0.f, 0.f, 10.f } ), ContactVerdict::Ok );
    EXPECT_EQ( classifyShiftedContact( { 0.f, 0.f, 0.f } ), ContactVerdict::Ok );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, ToothContactNoContact )
{
    EXPECT_EQ( classifyShiftedContact( { 20.f, 0.f, 5.f } ), ContactVerdict::NoContact );
    EXPECT_EQ( classifyShiftedContact( { 0.f, 0.f, 11.f } ), ContactVerdict::NoContact );
    EXPECT_EQ( classifyShiftedContact( { 0.f, 0.f, -2.f } ), ContactVerdict::NoContact );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, ToothContactSunkIntoTooth )
{
    EXPECT_EQ( classifyShiftedContact( { 0.f, 0.f, 5.f } ), ContactVerdict::SunkIntoTooth );
    EXPECT_EQ( classifyShiftedContact( { 4.f, 0.f, 5.f } ), ContactVerdict::SunkIntoTooth );
    EXPECT_EQ( classifyShiftedContact( { 0.f, 0.f, 2.f } ), ContactVerdict::SunkIntoTooth );
}

// A rotated placement: swapping the transform for its inverse no longer cancels out.
TEST( SmileInspectorTests_AttachmentsCorrectness, ToothContactWithRotation )
{
    const MR::Matrix3f turnAroundZ = MR::Matrix3f::rotation( MR::Vector3f::plusZ(), MR::PI_F / 4 );

    EXPECT_EQ( classifyContact( MR::AffineXf3f( turnAroundZ, { 4.f, 0.f, 5.f } ) ), ContactVerdict::SunkIntoTooth );
    EXPECT_EQ( classifyContact( MR::AffineXf3f( turnAroundZ, { 5.2f, 0.f, 5.f } ) ), ContactVerdict::Ok );
    EXPECT_EQ( classifyContact( MR::AffineXf3f( turnAroundZ, { 0.f, 0.f, -2.f } ) ), ContactVerdict::NoContact );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, UniformlyScaledAttachmentCloseToNeighborDetected )
{
    const auto jawPair = makeUpperJaw();
    const auto tooth12 =
        addUpperTooth( jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f::diagonal( -0.5f ) ) );
    tooth12->getStages().setFinalXf( MR::AffineXf3f::translation( { 0.001f, 0.f, 0.f } ) );
    addUpperTooth( jawPair, 11, MR::makeCube( MR::Vector3f{ 1.f, 1.f, 1.f }, MR::Vector3f{ 4.5f, -0.5f, -0.5f } ) );
    addAttachment(
        jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 2.f ), MR::Vector3f::diagonal( -1.f ) ),
        MR::AffineXf3f( MR::Matrix3f::scale( 0.5f, 0.5f, 0.5f ), MR::Vector3f{ 3.0f, 0.f, 0.f } ) );
    const auto close = closeToNeighborProblems( runCheck( jawPair ) );
    ASSERT_EQ( close.size(), 1u );
    EXPECT_EQ( close[0].stageIndex, 0 );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, UniformlyScaledAttachmentFarFromNeighborNotDetected )
{
    const auto jawPair = makeUpperJaw();
    const auto tooth12 =
        addUpperTooth( jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f::diagonal( -0.5f ) ) );
    tooth12->getStages().setFinalXf( MR::AffineXf3f::translation( { 0.001f, 0.f, 0.f } ) );
    addUpperTooth( jawPair, 11, MR::makeCube( MR::Vector3f{ 1.f, 1.f, 1.f }, MR::Vector3f{ 5.3f, -0.5f, -0.5f } ) );
    addAttachment(
        jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 2.f ), MR::Vector3f::diagonal( -1.f ) ),
        MR::AffineXf3f( MR::Matrix3f::scale( 0.5f, 0.5f, 0.5f ), MR::Vector3f{ 3.0f, 0.f, 0.f } ) );
    EXPECT_TRUE( closeToNeighborProblems( runCheck( jawPair ) ).empty() );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, NonUniformlyScaledAttachmentCloseToNeighborDetected )
{
    const auto jawPair = makeUpperJaw();
    const auto tooth12 =
        addUpperTooth( jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f::diagonal( -0.5f ) ) );
    tooth12->getStages().setFinalXf( MR::AffineXf3f::translation( { 0.001f, 0.f, 0.f } ) );
    addUpperTooth( jawPair, 11, MR::makeCube( MR::Vector3f{ 1.f, 2.f, 2.f }, MR::Vector3f{ 4.0f, -1.0f, -1.0f } ) );
    addAttachment(
        jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 2.f ), MR::Vector3f::diagonal( -1.f ) ),
        MR::AffineXf3f( MR::Matrix3f::scale( 0.5f, 1.f, 1.f ), MR::Vector3f{ 2.5f, 0.f, 0.f } ) );
    ASSERT_EQ( closeToNeighborProblems( runCheck( jawPair ) ).size(), 1u );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, BothNeighborsTooCloseMultipleStages )
{
    const auto jawPair = makeUpperJaw();
    addUpperTooth( jawPair, 11, MR::makeCube( MR::Vector3f{ 1.f, 1.f, 1.f }, MR::Vector3f{ -5.5f, -0.5f, -0.5f } ) );
    const auto tooth12 =
        addUpperTooth( jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f::diagonal( -0.5f ) ) );
    tooth12->getStages().setFinalXf( MR::AffineXf3f::translation( { 0.001f, 0.f, 0.f } ) );
    addUpperTooth( jawPair, 13, MR::makeCube( MR::Vector3f{ 1.f, 1.f, 1.f }, MR::Vector3f{ 4.5f, -0.5f, -0.5f } ) );
    addAttachment(
        jawPair, 12, MR::makeCube( MR::Vector3f{ 7.f, 1.f, 1.f }, MR::Vector3f{ -3.5f, -0.5f, -0.5f } ),
        MR::AffineXf3f{} );
    const auto close = closeToNeighborProblems( runCheck( jawPair ) );
    ASSERT_EQ( close.size(), 2u );
    EXPECT_EQ( close[0].stageIndex, 0 );
    EXPECT_EQ( close[1].stageIndex, 0 );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, FirstProblemOnlyStopsAtTheFirstNeighbor )
{
    const auto jawPair = makeUpperJaw();
    addUpperTooth( jawPair, 11, MR::makeCube( MR::Vector3f{ 1.f, 1.f, 1.f }, MR::Vector3f{ -5.5f, -0.5f, -0.5f } ) );
    const auto tooth12 =
        addUpperTooth( jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f::diagonal( -0.5f ) ) );
    tooth12->getStages().setFinalXf( MR::AffineXf3f::translation( { 0.001f, 0.f, 0.f } ) );
    addUpperTooth( jawPair, 13, MR::makeCube( MR::Vector3f{ 1.f, 1.f, 1.f }, MR::Vector3f{ 4.5f, -0.5f, -0.5f } ) );
    addAttachment(
        jawPair, 12, MR::makeCube( MR::Vector3f{ 7.f, 1.f, 1.f }, MR::Vector3f{ -3.5f, -0.5f, -0.5f } ),
        MR::AffineXf3f{} );
    EXPECT_EQ( closeToNeighborProblems( runCheck( jawPair, /*allProblems=*/false ) ).size(), 1u );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, BothNeighborsTooCloseSingleStage )
{
    const auto jawPair = makeUpperJaw();
    addUpperTooth( jawPair, 11, MR::makeCube( MR::Vector3f{ 1.f, 1.f, 1.f }, MR::Vector3f{ -5.5f, -0.5f, -0.5f } ) );
    const auto tooth12 =
        addUpperTooth( jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f::diagonal( -0.5f ) ) );
    tooth12->getStages().setFinalXf( MR::AffineXf3f::translation( { 0.001f, 0.f, 0.f } ) );
    addUpperTooth( jawPair, 13, MR::makeCube( MR::Vector3f{ 1.f, 1.f, 1.f }, MR::Vector3f{ 4.5f, -0.5f, -0.5f } ) );
    const auto att = addAttachment(
        jawPair, 12, MR::makeCube( MR::Vector3f{ 7.f, 1.f, 1.f }, MR::Vector3f{ -3.5f, -0.5f, -0.5f } ),
        MR::AffineXf3f{} );
    att->setAvailabilityRange( { .stageStart = 1, .stageEnd = 1 } );
    const auto close = closeToNeighborProblems( runCheck( jawPair ) );
    ASSERT_EQ( close.size(), 2u );
    EXPECT_EQ( close[0].stageIndex, 1 );
    EXPECT_EQ( close[1].stageIndex, 1 );
}

// The teeth stand 4 mm apart, each attachment 2 mm or more from the other tooth, but 0.5 mm from the other attachment
TEST( SmileInspectorTests_AttachmentsCorrectness, NeighborAttachmentsTooCloseReportedOnceAsAttachments )
{
    const auto jawPair = makeUpperJaw();
    addUpperTooth( jawPair, 11, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f{ -5.5f, -0.5f, -0.5f } ) );
    const auto tooth12 =
        addUpperTooth( jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f::diagonal( -0.5f ) ) );
    tooth12->getStages().setFinalXf( MR::AffineXf3f::translation( { 0.001f, 0.f, 0.f } ) );
    const auto attachmentOf11 = addAttachment(
        jawPair, 11, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f{ -4.f, -0.5f, -0.5f } ),
        MR::AffineXf3f{} );
    const auto attachmentOf12 = addAttachment(
        jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f{ -2.5f, -0.5f, -0.5f } ),
        MR::AffineXf3f{} );

    const auto problems = runCheck( jawPair );
    EXPECT_TRUE( closeToNeighborProblems( problems ).empty() );
    const auto close = problemsOfType( problems, AttachmentsCorrectness::ProblemType::CloseToNeighborAttachment );
    ASSERT_EQ( close.size(), 1u );
    EXPECT_EQ( close[0].stageIndex, 0 );
    const auto reported = close[0].attachment.lock();
    const auto other = close[0].otherAttachment.lock();
    EXPECT_TRUE(
        ( reported == attachmentOf11 && other == attachmentOf12 ) ||
        ( reported == attachmentOf12 && other == attachmentOf11 ) );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, NeighborAttachmentsTooCloseKeepTheToothProblemOfEither )
{
    const auto jawPair = makeUpperJaw();
    addUpperTooth( jawPair, 11, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f{ -5.5f, -0.5f, -0.5f } ) );
    const auto tooth12 =
        addUpperTooth( jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f::diagonal( -0.5f ) ) );
    tooth12->getStages().setFinalXf( MR::AffineXf3f::translation( { 0.001f, 0.f, 0.f } ) );
    // far from tooth 12, 0.2 mm from the attachment of 12, which is 1.2 mm from tooth 11
    const auto attachmentOf11 = addAttachment(
        jawPair, 11, MR::makeCube( MR::Vector3f::diagonal( 0.5f ), MR::Vector3f{ -4.f, -0.25f, -0.25f } ),
        MR::AffineXf3f{} );
    const auto attachmentOf12 = addAttachment(
        jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 0.5f ), MR::Vector3f{ -3.3f, -0.25f, -0.25f } ),
        MR::AffineXf3f{} );

    const auto problems = runCheck( jawPair );
    const auto closeToTooth = problemsOfType( problems, AttachmentsCorrectness::ProblemType::CloseToNeighborTooth );
    ASSERT_EQ( closeToTooth.size(), 1u );
    EXPECT_EQ( closeToTooth[0].attachment.lock(), attachmentOf12 );
    EXPECT_EQ( closeToTooth[0].otherTid, ToothID::fromFdi( 11 ) );
    const auto closeToAttachment =
        problemsOfType( problems, AttachmentsCorrectness::ProblemType::CloseToNeighborAttachment );
    ASSERT_EQ( closeToAttachment.size(), 1u );
    EXPECT_EQ( closeToAttachment[0].attachment.lock(), attachmentOf11 );
    EXPECT_EQ( closeToAttachment[0].otherAttachment.lock(), attachmentOf12 );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, CheckShownFindsProblemsOnlyAtTheirStage )
{
    const auto jawPair = makeUpperJaw();
    addUpperTooth( jawPair, 11, MR::makeCube( MR::Vector3f{ 1.f, 1.f, 1.f }, MR::Vector3f{ -5.5f, -0.5f, -0.5f } ) );
    const auto tooth12 =
        addUpperTooth( jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f::diagonal( -0.5f ) ) );
    tooth12->getStages().setFinalXf( MR::AffineXf3f::translation( { 0.001f, 0.f, 0.f } ) );
    addUpperTooth( jawPair, 13, MR::makeCube( MR::Vector3f{ 1.f, 1.f, 1.f }, MR::Vector3f{ 4.5f, -0.5f, -0.5f } ) );
    const auto att = addAttachment(
        jawPair, 12, MR::makeCube( MR::Vector3f{ 7.f, 1.f, 1.f }, MR::Vector3f{ -3.5f, -0.5f, -0.5f } ),
        MR::AffineXf3f{} );
    att->setAvailabilityRange( { .stageStart = 1, .stageEnd = 1 } );
    // stage 0: tooth 12 at initial position, attachment out of range
    tooth12->setXf( MR::AffineXf3f{} );
    EXPECT_TRUE( closeToNeighborProblems( runCheckShown( jawPair, 0 ) ).empty() );
    // stage 1: tooth 12 at final position, attachment in range and close to neighbors
    tooth12->setXf( tooth12->getStages().getFinalXf() );
    EXPECT_EQ( closeToNeighborProblems( runCheckShown( jawPair, 1 ) ).size(), 2u );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, CheckStageIndependentFindsToothContact )
{
    const auto jawPair = makeUpperJaw();
    addUpperTooth( jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 10.f ), MR::Vector3f( -5.f, -5.f, 0.f ) ) );
    const auto far = addAttachment( jawPair, 12, MR::makeCube(), MR::AffineXf3f::translation( { 20.f, 0.f, 5.f } ) );
    far->setVolumeModificationType( DataModel::Attachment::VolumeModificationType::VOLUME_ADD );
    const auto touching =
        addAttachment( jawPair, 12, MR::makeCube(), MR::AffineXf3f::translation( { 5.f, 0.f, 5.f } ) );
    touching->setVolumeModificationType( DataModel::Attachment::VolumeModificationType::VOLUME_ADD );
    DataModel::initStageController( jawPair );
    const auto problems = AttachmentsCorrectness::checkStageIndependent( jawPair );
    EXPECT_TRUE(
        std::any_of(
            problems.begin(), problems.end(), [&far]( const auto& p )
            { return p.type == AttachmentsCorrectness::ProblemType::NoToothContact && p.attachment.lock() == far; } ) );
    EXPECT_FALSE(
        std::any_of(
            problems.begin(), problems.end(),
            [&touching]( const auto& p )
            {
                return p.type == AttachmentsCorrectness::ProblemType::NoToothContact && p.attachment.lock() == touching;
            } ) );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, CheckExceptionsSurviveJson )
{
    DataModel::AttachmentCheckExceptions exceptions;
    EXPECT_FALSE( exceptions.any() );
    EXPECT_TRUE( exceptions.toJson().empty() );

    exceptions.setSwitchedOff( DataModel::AttachmentCheck::CloseToGum, true );
    exceptions.setNoChecks( true );
    EXPECT_TRUE( exceptions.any() );
    EXPECT_FALSE( exceptions.takesPartIn( DataModel::AttachmentCheck::StageRange ) );

    const auto restored = DataModel::AttachmentCheckExceptions::fromJson( exceptions.toJson(), "test" );
    EXPECT_EQ( restored, exceptions );

    exceptions.setNoChecks( false );
    EXPECT_TRUE( exceptions.takesPartIn( DataModel::AttachmentCheck::StageRange ) );
    EXPECT_FALSE( exceptions.takesPartIn( DataModel::AttachmentCheck::CloseToGum ) );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, CheckExceptionsSkipAnUnknownCheckName )
{
    Json::Value json;
    json["DisabledChecks"].append( "CloseToNeighbor" );
    json["DisabledChecks"].append( "NoSuchCheck" );
    const auto exceptions = DataModel::AttachmentCheckExceptions::fromJson( json, "test" );
    EXPECT_FALSE( exceptions.noChecks() );
    for ( const auto check : DataModel::cAttachmentChecks )
        EXPECT_EQ( exceptions.isSwitchedOff( check ), check == DataModel::AttachmentCheck::CloseToNeighbor );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, AttachmentTakesNoPartInACheckSwitchedOffForIt )
{
    const auto jawPair = makeUpperJaw();
    const auto tooth12 =
        addUpperTooth( jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f::diagonal( -0.5f ) ) );
    tooth12->getStages().setFinalXf( MR::AffineXf3f::translation( { 0.001f, 0.f, 0.f } ) );
    addUpperTooth( jawPair, 11, MR::makeCube( MR::Vector3f{ 1.f, 1.f, 1.f }, MR::Vector3f{ 4.5f, -0.5f, -0.5f } ) );
    const auto attachment = addAttachment(
        jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 2.f ), MR::Vector3f::diagonal( -1.f ) ),
        MR::AffineXf3f( MR::Matrix3f::scale( 0.5f, 0.5f, 0.5f ), MR::Vector3f{ 3.0f, 0.f, 0.f } ) );
    ASSERT_EQ( closeToNeighborProblems( runCheck( jawPair ) ).size(), 1u );

    DataModel::AttachmentCheckExceptions exceptions;
    exceptions.setSwitchedOff( DataModel::AttachmentCheck::CloseToNeighbor, true );
    attachment->setCheckExceptions( exceptions );
    EXPECT_TRUE( closeToNeighborProblems( runCheck( jawPair ) ).empty() );

    exceptions.setSwitchedOff( DataModel::AttachmentCheck::CloseToNeighbor, false );
    exceptions.setNoChecks( true );
    attachment->setCheckExceptions( exceptions );
    EXPECT_TRUE( runCheck( jawPair ).empty() );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, NeighborAttachmentWithTheCheckOffIsNotMeasuredTo )
{
    const auto jawPair = makeUpperJaw();
    addUpperTooth( jawPair, 11, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f{ -5.5f, -0.5f, -0.5f } ) );
    const auto tooth12 =
        addUpperTooth( jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f::diagonal( -0.5f ) ) );
    tooth12->getStages().setFinalXf( MR::AffineXf3f::translation( { 0.001f, 0.f, 0.f } ) );
    addAttachment(
        jawPair, 11, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f{ -4.f, -0.5f, -0.5f } ),
        MR::AffineXf3f{} );
    const auto attachmentOf12 = addAttachment(
        jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f{ -2.5f, -0.5f, -0.5f } ),
        MR::AffineXf3f{} );
    DataModel::AttachmentCheckExceptions exceptions;
    exceptions.setSwitchedOff( DataModel::AttachmentCheck::CloseToNeighbor, true );
    attachmentOf12->setCheckExceptions( exceptions );

    const auto problems = runCheck( jawPair );
    EXPECT_TRUE( problemsOfType( problems, AttachmentsCorrectness::ProblemType::CloseToNeighborAttachment ).empty() );
}

TEST( SmileInspectorTests_AttachmentsCorrectness, CheckSwitchedOffInTheSettingsRunsForNoAttachment )
{
    const auto jawPair = makeUpperJaw();
    const auto tooth12 =
        addUpperTooth( jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f::diagonal( -0.5f ) ) );
    tooth12->getStages().setFinalXf( MR::AffineXf3f::translation( { 0.001f, 0.f, 0.f } ) );
    addUpperTooth( jawPair, 11, MR::makeCube( MR::Vector3f{ 1.f, 1.f, 1.f }, MR::Vector3f{ 4.5f, -0.5f, -0.5f } ) );
    addAttachment(
        jawPair, 12, MR::makeCube( MR::Vector3f::diagonal( 2.f ), MR::Vector3f::diagonal( -1.f ) ),
        MR::AffineXf3f( MR::Matrix3f::scale( 0.5f, 0.5f, 0.5f ), MR::Vector3f{ 3.0f, 0.f, 0.f } ) );
    DataModel::initStageController( jawPair );
    auto settings = checkSettings( true );
    settings.setOn( DataModel::AttachmentCheck::CloseToNeighbor, false );
    EXPECT_TRUE( closeToNeighborProblems( AttachmentsCorrectness::check( jawPair, settings ) ).empty() );
}
