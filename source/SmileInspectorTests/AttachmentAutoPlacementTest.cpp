#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagementOpenCase.h"
#include "DataModelUtils/LibrariesAttachmentsManager.h"
#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/Threading.h"
#include "DataModelUtils/Workflow/WorkflowStepAttachments.h"

#include "DentalGeometry/AttachmentPlacement.h"

#include "DataModel/Attachment.h"
#include "DataModel/AttachmentShape.h"
#include "DataModel/AttachmentsLibrary.h"
#include "DataModel/CaseObjects.h"
#include "DataModel/Jaw.h"
#include "DataModel/JawPair.h"
#include "DataModel/JawType.h"
#include "DataModel/Tooth.h"
#include "DataModel/ToothChart.h"
#include "DataModel/ToothStages.h"

#include "Utils/FileIO.h"
#include "Utils/JsonReflections.h"
#include "Utils/PlatformDepended.h"

#include "MRMesh/MRConstants.h"
#include "MRMesh/MRCube.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRMeshSubdivide.h"

#include <gtest/gtest.h>
#include <magic_enum/magic_enum.hpp>

#include <cmath>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

// Automatic placement of whole jaw by preset, as plugin and Fast Forward run it: plan per tooth, no object made

namespace
{

using namespace AttachmentPlacement;
using namespace AttachmentPresets;

constexpr const char* cLibrary = "lib";
// turn rule asks for, and turn of moved tooth past it
constexpr float cRuleDegrees = 5.f;
constexpr float cTurnDegrees = 10.f;

// 10 mm cube for tooth, [-5, 5] on every axis, its bases identity: buccal surface is face at y = 5
std::shared_ptr<DataModel::Tooth> sAddCubeTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int fdi, const bool withMesh = true )
{
    auto tooth = std::make_shared<DataModel::Tooth>();
    tooth->setToothID( ToothID::fromFdi( fdi ) );
    if ( withMesh )
    {
        MR::Mesh mesh = MR::makeCube( MR::Vector3f::diagonal( 10.f ), MR::Vector3f::diagonal( -5.f ) );
        // ray on shared diagonal of two triangles leans normal on faces around corner; crown is finely tessellated
        MR::subdivideMesh( mesh, MR::SubdivideSettings{ .maxEdgeLen = 1.f, .maxEdgeSplits = 100000 } );
        tooth->setMesh( std::make_shared<MR::Mesh>( std::move( mesh ) ) );
    }
    tooth->setAnatomicalBasis( {} );
    tooth->setOrigin( MR::Vector3f{} );
    tooth->setBuccalDirection( MR::Vector3f::plusY() );
    tooth->setOcclusalDirection( MR::Vector3f::plusZ() );
    tooth->getStages().initStages();
    DataModel::addTooth( jawPair, tooth );
    DataModel::setToothStatus( jawPair, tooth->getToothID(), ToothChartStatus::Exist );
    return tooth;
}

std::shared_ptr<DataModel::JawPair> sMakeJawPair()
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

void sTurn( const std::shared_ptr<DataModel::Tooth>& tooth, const float degrees )
{
    tooth->getStages().setFinalXf(
        MR::AffineXf3f::linear( MR::Matrix3f::rotation( MR::Vector3f::plusZ(), degrees * MR::PI_F / 180.f ) ) );
}

std::shared_ptr<DataModel::AttachmentShape> sShape( const std::string& name )
{
    auto shape = std::make_shared<DataModel::AttachmentShape>();
    shape->setShapeName( name );
    shape->setMesh(
        std::make_shared<MR::Mesh>( MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f::diagonal( -0.5f ) ) ) );
    shape->setVolumeModificationParams(
        { .defaultVolumeModificationType = DataModel::Attachment::VolumeModificationType::NO_VOLUME_MODIFICATION } );
    return shape;
}

std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>> sLibraries()
{
    auto library = std::make_shared<DataModel::AttachmentsLibrary>();
    library->setLibraryName( cLibrary );
    for ( const char* name : { "Rotation CW", "Rotation CCW" } )
        library->addShape( sShape( name ) );
    return { library };
}

Rule sTurnRule( const std::string& activator )
{
    return Rule{ .activator = activator, .rotation = Bounds{ .outside = Interval{ -cRuleDegrees, cRuleDegrees } } };
}

// rotational pair on 11, 12, 13, 14; 21 asks for shape no library holds, 22 for activator preset does not define
Preset sPreset()
{
    Preset preset;
    preset.activators["rotation"] = Activator{
        .library = cLibrary,
        .shape = "Rotation CW",
        .shapeBySign = ShapeBySign{ .axis = "rotation", .positive = "Rotation CW", .negative = "Rotation CCW" } };
    preset.activators["ghost"] = Activator{ .library = "missing", .shape = "Ghost" };
    for ( const char* fdi : { "11", "12", "13", "14" } )
        preset.teeth[fdi] = ToothRules{ .priorities = std::vector<Rule>{ sTurnRule( "rotation" ) } };
    preset.teeth["21"] = ToothRules{ .priorities = std::vector<Rule>{ sTurnRule( "ghost" ) } };
    preset.teeth["22"] = ToothRules{ .priorities = std::vector<Rule>{ sTurnRule( "nobody" ) } };
    return preset;
}

// without dive-in: shape is put onto surface and stays there
SnappingSettings sOntoSurface()
{
    return SnappingSettings{ .useVolumeDiveIn = false };
}

// as tool and step without window snap
SnappingSettings sConfigSnapping()
{
    return MLHelpers::getConfig<SnappingSettings, "technical.Plugins.PlaceAttachmentsPlugin.SnappingSettings">();
}

const ToothPlan& sPlanOf( const std::vector<ToothPlan>& plan, const int fdi )
{
    const auto it = std::ranges::find( plan, ToothID::fromFdi( fdi ), &ToothPlan::tooth );
    EXPECT_NE( it, plan.end() ) << "no plan for tooth " << fdi;
    static const ToothPlan none;
    return it != plan.end() ? *it : none;
}

std::shared_ptr<DataModel::Attachment> sAttachmentOf( const std::string& autoActivator )
{
    return DataModel::makeAttachment(
        { .mesh = std::make_shared<MR::Mesh>(
              MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f::diagonal( -0.5f ) ) ),
          .shapeName = "Rotation CW",
          .libraryName = cLibrary,
          .autoActivator = autoActivator } );
}

// checkout the executable was built in: build/Release_x64/../..
std::filesystem::path sCheckout()
{
    return Utils::Platform::exeDir() / ".." / "..";
}

// closed LibrarySmileInspector checked out next to it: sample attachment library and our preset, not in open repository
std::filesystem::path sLibraryRepo()
{
    return sCheckout() / ".." / "LibrarySmileInspector";
}

// three decimals, and no negative zero: same plan reads same on every run
std::string sNumber( const float value )
{
    return fmt::format( "{:.3f}", std::round( value * 1000.f ) / 1000.f + 0.f );
}

// one line per tooth, in order of plan; where placed, shape and its transform on tooth
std::string sPlanText( const std::vector<ToothPlan>& plan )
{
    std::string text;
    for ( const ToothPlan& tooth : plan )
    {
        text += fmt::format( "{} {}", tooth.tooth.fdi(), magic_enum::enum_name( tooth.outcome ) );
        if ( !tooth.activator.empty() )
            text += " activator=" + tooth.activator;
        if ( !tooth.staleActivator.empty() )
            text += " stale=" + tooth.staleActivator;
        if ( tooth.outcome == Outcome::NoShape )
            text += " missing=" + tooth.library + "/" + tooth.shapeName;
        if ( tooth.outcome == Outcome::Place )
        {
            const MR::AffineXf3f& xf = tooth.geometry.xf;
            text += fmt::format(
                " shape={}/{} b=({} {} {}) A=({} {} {}; {} {} {}; {} {} {})", tooth.geometry.libraryName,
                tooth.geometry.shapeName, sNumber( xf.b.x ), sNumber( xf.b.y ), sNumber( xf.b.z ), sNumber( xf.A.x.x ),
                sNumber( xf.A.x.y ), sNumber( xf.A.x.z ), sNumber( xf.A.y.x ), sNumber( xf.A.y.y ), sNumber( xf.A.y.z ),
                sNumber( xf.A.z.x ), sNumber( xf.A.z.y ), sNumber( xf.A.z.z ) );
        }
        text += '\n';
    }
    return text;
}

// Real case with final position, sample library and our preset of LibrarySmileInspector, as plugin runs them; skipped
// without that checkout. Case is read into model only, with no scene and no window: console reads it so
class AttachmentAutoPlacementOnCase : public ::testing::Test
{
protected:
    static void SetUpTestSuite()
    {
        // no viewer and no loop of it: this thread is main one, as console has it
        Threading::setMainThreadWithoutLoop();
        Application::setType( Utils::CaseType::Orthodontical );
        Application::createAppFolders();
    }

    void SetUp() override
    {
        const auto libraryPath = sLibraryRepo() / "attachments" / "sample_attachments_lib.zip";
        const auto configPath = sLibraryRepo() / "AppConfigDiff.json";
        if ( !std::filesystem::is_regular_file( libraryPath ) || !std::filesystem::is_regular_file( configPath ) )
            GTEST_SKIP() << "no LibrarySmileInspector next to the checkout: " << sLibraryRepo();
        const auto config = Utils::FileIO::loadJsonFromFile( configPath );
        ASSERT_TRUE( config ) << config.error();
        preset_ = MLHelpers::JsonReflection::deserializeObject<Preset>(
            ( *config )["technical"]["Attachments"]["AutoPlacement"] );

        const auto casePath = sCheckout() / "test_suite" / "cases" / "Before_Staging.zip";
        ASSERT_TRUE( std::filesystem::is_regular_file( casePath ) ) << casePath;
        const auto loaded = CaseManagement::loadCaseSync(
            std::filesystem::absolute( casePath ), DataModel::CaseFileType::Default, /*openCaseLocally=*/true,
            Threading::MainThread::inPlace() );
        ASSERT_TRUE( loaded ) << loaded.error();
        jawPair_ = DataModel::getJawPairCount() > 0 ? DataModel::getJawPair( 0 ) : nullptr;
        ASSERT_TRUE( jawPair_ );

        libraries_ = Libraries::LibrariesAttachments::collectZipAttachmentLibraries( libraryPath );
        ASSERT_FALSE( libraries_.empty() );
    }

    // case is one for whole executable: left open, it would be next test's
    void TearDown() override
    {
        jawPair_.reset();
        CaseManagement::closeCaseSync( false, {}, Threading::MainThread::inPlace() );
    }

    std::vector<ToothPlan> plan_() const
    {
        return planByPreset( jawPair_, preset_, libraries_, true, sConfigSnapping() );
    }

    std::shared_ptr<DataModel::JawPair> jawPair_;
    std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>> libraries_;
    Preset preset_;
};

} // namespace

// shape of pair the turn picks, seated on buccal surface at crown center, adding volume
TEST( AttachmentAutoPlacement, TurnedToothGetsShapeSeatedOnBuccalSurface )
{
    const auto jawPair = sMakeJawPair();
    sTurn( sAddCubeTooth( jawPair, 11 ), cTurnDegrees );

    const auto plan = planByPreset( jawPair, sPreset(), sLibraries(), true, sOntoSurface() );
    const ToothPlan& tooth = sPlanOf( plan, 11 );
    ASSERT_EQ( tooth.outcome, Outcome::Place );
    EXPECT_EQ( tooth.activator, "rotation" );
    EXPECT_EQ( tooth.geometry.autoActivator, "rotation" );
    EXPECT_EQ( tooth.geometry.libraryName, cLibrary );
    EXPECT_TRUE( tooth.geometry.shapeName == "Rotation CW" || tooth.geometry.shapeName == "Rotation CCW" );
    ASSERT_TRUE( tooth.geometry.mesh );
    EXPECT_NEAR( tooth.geometry.xf.b.x, 0.f, 1e-3f );
    EXPECT_NEAR( tooth.geometry.xf.b.y, 5.f, 1e-3f );
    EXPECT_NEAR( tooth.geometry.xf.b.z, 0.f, 1e-3f );
    EXPECT_EQ( tooth.geometry.volumeModificationType, DataModel::Attachment::VolumeModificationType::VOLUME_ADD );
}

// opposite turns take opposite shapes of pair
TEST( AttachmentAutoPlacement, OppositeTurnsTakeOppositeShapes )
{
    const auto jawPair = sMakeJawPair();
    sTurn( sAddCubeTooth( jawPair, 11 ), cTurnDegrees );
    sTurn( sAddCubeTooth( jawPair, 12 ), -cTurnDegrees );

    const auto plan = planByPreset( jawPair, sPreset(), sLibraries(), true, sOntoSurface() );
    ASSERT_EQ( sPlanOf( plan, 11 ).outcome, Outcome::Place );
    ASSERT_EQ( sPlanOf( plan, 12 ).outcome, Outcome::Place );
    EXPECT_NE( sPlanOf( plan, 11 ).geometry.shapeName, sPlanOf( plan, 12 ).geometry.shapeName );
}

TEST( AttachmentAutoPlacement, ToothThatHardlyMovesNeedsNothing )
{
    const auto jawPair = sMakeJawPair();
    sTurn( sAddCubeTooth( jawPair, 11 ), cRuleDegrees / 2.f );
    sAddCubeTooth( jawPair, 12 );

    const auto plan = planByPreset( jawPair, sPreset(), sLibraries(), true, sOntoSurface() );
    for ( const int fdi : { 11, 12 } )
    {
        EXPECT_EQ( sPlanOf( plan, fdi ).outcome, Outcome::NotNeeded );
        EXPECT_TRUE( sPlanOf( plan, fdi ).activator.empty() );
    }
}

// plan is plan: caller makes objects, so nothing is on teeth after it
TEST( AttachmentAutoPlacement, PlanPutsNothingOnTeeth )
{
    const auto jawPair = sMakeJawPair();
    const auto tooth = sAddCubeTooth( jawPair, 11 );
    sTurn( tooth, cTurnDegrees );

    (void)planByPreset( jawPair, sPreset(), sLibraries(), true, sOntoSurface() );
    EXPECT_TRUE( DataModel::getAttachments( tooth ).empty() );
}

// run again over what it placed adds nothing
TEST( AttachmentAutoPlacement, ActivatorAlreadyOnToothIsNotPlacedAgain )
{
    const auto jawPair = sMakeJawPair();
    const auto tooth = sAddCubeTooth( jawPair, 11 );
    sTurn( tooth, cTurnDegrees );
    const auto first = planByPreset( jawPair, sPreset(), sLibraries(), true, sOntoSurface() );
    ASSERT_EQ( sPlanOf( first, 11 ).outcome, Outcome::Place );
    DataModel::addAttachment( tooth, DataModel::makeAttachment( sPlanOf( first, 11 ).geometry ) );

    const auto second = planByPreset( jawPair, sPreset(), sLibraries(), false, sOntoSurface() );
    EXPECT_EQ( sPlanOf( second, 11 ).outcome, Outcome::AlreadyThere );
}

// attachment put by hand keeps preset off tooth only with option on
TEST( AttachmentAutoPlacement, ToothCarryingOtherAttachmentIsSkippedOnlyWithOption )
{
    const auto jawPair = sMakeJawPair();
    const auto tooth = sAddCubeTooth( jawPair, 11 );
    sTurn( tooth, cTurnDegrees );
    DataModel::addAttachment( tooth, sAttachmentOf( "" ) );

    EXPECT_EQ(
        sPlanOf( planByPreset( jawPair, sPreset(), sLibraries(), true, sOntoSurface() ), 11 ).outcome,
        Outcome::CarryingOther );
    EXPECT_EQ(
        sPlanOf( planByPreset( jawPair, sPreset(), sLibraries(), false, sOntoSurface() ), 11 ).outcome,
        Outcome::Place );
}

// activator preset no longer names: no telling what rule would add, so tooth is left alone and it is said which
TEST( AttachmentAutoPlacement, StaleActivatorLeavesToothAlone )
{
    const auto jawPair = sMakeJawPair();
    const auto tooth = sAddCubeTooth( jawPair, 11 );
    sTurn( tooth, cTurnDegrees );
    DataModel::addAttachment( tooth, sAttachmentOf( "renamed long ago" ) );

    const auto all = planByPreset( jawPair, sPreset(), sLibraries(), false, sOntoSurface() );
    const ToothPlan& plan = sPlanOf( all, 11 );
    EXPECT_EQ( plan.outcome, Outcome::StaleActivator );
    EXPECT_EQ( plan.staleActivator, "renamed long ago" );
}

TEST( AttachmentAutoPlacement, ShapeNoLibraryHoldsIsNamed )
{
    const auto jawPair = sMakeJawPair();
    sTurn( sAddCubeTooth( jawPair, 21 ), cTurnDegrees );

    const auto all = planByPreset( jawPair, sPreset(), sLibraries(), true, sOntoSurface() );
    const ToothPlan& plan = sPlanOf( all, 21 );
    EXPECT_EQ( plan.outcome, Outcome::NoShape );
    EXPECT_EQ( plan.activator, "ghost" );
    EXPECT_EQ( plan.library, "missing" );
    EXPECT_EQ( plan.shapeName, "Ghost" );
}

TEST( AttachmentAutoPlacement, ActivatorPresetDoesNotDefineIsReported )
{
    const auto jawPair = sMakeJawPair();
    sTurn( sAddCubeTooth( jawPair, 22 ), cTurnDegrees );

    const auto all = planByPreset( jawPair, sPreset(), sLibraries(), true, sOntoSurface() );
    const ToothPlan& plan = sPlanOf( all, 22 );
    EXPECT_EQ( plan.outcome, Outcome::UnknownActivator );
    EXPECT_EQ( plan.activator, "nobody" );
}

TEST( AttachmentAutoPlacement, ToothWithNoMeshHasNoPlaceOnCrown )
{
    const auto jawPair = sMakeJawPair();
    sTurn( sAddCubeTooth( jawPair, 13, false ), cTurnDegrees );

    EXPECT_EQ(
        sPlanOf( planByPreset( jawPair, sPreset(), sLibraries(), true, sOntoSurface() ), 13 ).outcome,
        Outcome::NoPlaceOnCrown );
}

TEST( AttachmentAutoPlacement, NoPairIsNoPlan )
{
    EXPECT_TRUE( planByPreset( {}, sPreset(), sLibraries(), true, sOntoSurface() ).empty() );
}

// preset of configuration sets attachments on movement of real case, every one seated on crown of its tooth
TEST_F( AttachmentAutoPlacementOnCase, PresetPlacesSeatedAttachments )
{
    const auto plan = plan_();
    ASSERT_FALSE( plan.empty() );
    int placed = 0;
    for ( const ToothPlan& tooth : plan )
    {
        if ( tooth.outcome != Outcome::Place )
            continue;
        ++placed;
        const auto toothObject = DataModel::getTooth( jawPair_, tooth.tooth );
        ASSERT_TRUE( toothObject && toothObject->meshPtr() ) << tooth.tooth.fdi();
        ASSERT_TRUE( tooth.geometry.mesh ) << tooth.tooth.fdi();
        // seated: point it is glued by is on crown, dived in no deeper than shape is high
        const auto onCrown = MR::findProjection( tooth.geometry.xf.b, *toothObject->meshPtr() );
        EXPECT_LT( std::sqrt( onCrown.distSq ), 1.f ) << "tooth " << tooth.tooth.fdi();
    }
    EXPECT_GT( placed, 0 );
}

// every shape preset of configuration names is in library of repository
TEST_F( AttachmentAutoPlacementOnCase, PresetFindsEveryShapeInLibrary )
{
    for ( const ToothPlan& tooth : plan_() )
        EXPECT_NE( tooth.outcome, Outcome::NoShape )
            << "tooth " << tooth.tooth.fdi() << ": " << tooth.library << "/" << tooth.shapeName;
}

// Plan of case against reference in test_suite: any change of placement shows. Reference missing is written and
// test fails, to be looked at and committed; plan that differs is written beside it as .actual
TEST_F( AttachmentAutoPlacementOnCase, PlanMatchesReference )
{
    const std::string actual = sPlanText( plan_() );
    const auto reference = sCheckout() / "test_suite" / "cases" / "ref_attachments" / "Before_Staging_plan.txt";
    if ( !std::filesystem::exists( reference ) )
    {
        std::filesystem::create_directories( reference.parent_path() );
        std::ofstream( reference, std::ios::binary ) << actual;
        FAIL() << "reference written, look at it and commit: " << reference;
    }
    std::stringstream expected;
    expected << std::ifstream( reference, std::ios::binary ).rdbuf();
    if ( expected.str() == actual )
        return;
    auto actualPath = reference;
    actualPath += ".actual";
    std::ofstream( actualPath, std::ios::binary ) << actual;
    FAIL() << "plan differs from " << reference << ", this run is in " << actualPath;
}

// step puts what plan says, one attachment of activator chosen
TEST( AttachmentAutoPlacement, StepPlacementPutsPlannedAttachment )
{
    const auto jawPair = sMakeJawPair();
    const auto tooth = sAddCubeTooth( jawPair, 11 );
    sTurn( tooth, cTurnDegrees );

    const auto placed = Workflow::Attachments::placeByPreset( jawPair, sPreset(), sLibraries(), sOntoSurface() );
    ASSERT_TRUE( placed ) << placed.error();
    const auto attachments = DataModel::getAttachments( tooth );
    ASSERT_EQ( attachments.size(), 1u );
    EXPECT_EQ( attachments.front()->getAutoActivator(), "rotation" );
}

// preset asked and nothing could be put: run fails, else step would be asked again and again
TEST( AttachmentAutoPlacement, StepPlacementFailsWhenNothingCouldBePut )
{
    const auto jawPair = sMakeJawPair();
    const auto tooth = sAddCubeTooth( jawPair, 21 );
    sTurn( tooth, cTurnDegrees );

    const auto placed = Workflow::Attachments::placeByPreset( jawPair, sPreset(), sLibraries(), sOntoSurface() );
    EXPECT_FALSE( placed );
    EXPECT_TRUE( DataModel::getAttachments( tooth ).empty() );
}

// step seats shape by settings it is given, not by those of configuration: tool passes depth user set
TEST_F( AttachmentAutoPlacementOnCase, StepPlacementSnapsBySettingsGiven )
{
    const auto onSurface = planByPreset( jawPair_, preset_, libraries_, true, sOntoSurface() );
    const auto byConfig = plan_();
    ASSERT_EQ( onSurface.size(), byConfig.size() );
    bool apart = false;
    for ( std::size_t i = 0; i < onSurface.size(); ++i )
        apart = apart || onSurface[i].geometry.xf.b != byConfig[i].geometry.xf.b;
    ASSERT_TRUE( apart ) << "settings of test must seat some shape apart from configuration";

    const auto placed = Workflow::Attachments::placeByPreset( jawPair_, preset_, libraries_, sOntoSurface() );
    ASSERT_TRUE( placed ) << placed.error();
    for ( const ToothPlan& tooth : onSurface )
    {
        if ( tooth.outcome != Outcome::Place )
            continue;
        const auto attachments = DataModel::getAttachments( DataModel::getTooth( jawPair_, tooth.tooth ) );
        ASSERT_EQ( attachments.size(), 1u ) << "tooth " << tooth.tooth.fdi();
        EXPECT_EQ( attachments.front()->xf().b, tooth.geometry.xf.b ) << "tooth " << tooth.tooth.fdi();
    }
}

// attachment tooth did not take is not counted: nothing put is error, not success that leaves step with work
TEST( AttachmentAutoPlacement, StepPlacementCountsOnlyWhatToothTook )
{
    const auto jawPair = sMakeJawPair();
    const auto tooth = sAddCubeTooth( jawPair, 11 );
    sTurn( tooth, cTurnDegrees );

    int offered = 0;
    const auto placed = Workflow::Attachments::placeByPreset(
        jawPair, sPreset(), sLibraries(), sOntoSurface(),
        [&offered]( const std::shared_ptr<DataModel::Tooth>&, std::shared_ptr<DataModel::Attachment> )
        {
            ++offered;
            return false;
        } );
    EXPECT_EQ( offered, 1 );
    EXPECT_FALSE( placed );
    EXPECT_TRUE( DataModel::getAttachments( tooth ).empty() );
}

// step on real case puts what reference plan places, and has no work after
TEST_F( AttachmentAutoPlacementOnCase, StepPlacesPlanAndHasNoWorkAfter )
{
    const auto plan = plan_();
    const auto expected = std::ranges::count( plan, Outcome::Place, &ToothPlan::outcome );
    ASSERT_GT( expected, 0 );

    const auto placed = Workflow::Attachments::placeByPreset( jawPair_, preset_, libraries_, sConfigSnapping() );
    ASSERT_TRUE( placed ) << placed.error();
    std::ptrdiff_t attachments = 0;
    for ( const ToothPlan& tooth : plan )
        attachments += std::ssize( DataModel::getAttachments( DataModel::getTooth( jawPair_, tooth.tooth ) ) );
    EXPECT_EQ( attachments, expected );
    EXPECT_FALSE( Workflow::Attachments::Step().hasWork( jawPair_ ).hasWork );
}
