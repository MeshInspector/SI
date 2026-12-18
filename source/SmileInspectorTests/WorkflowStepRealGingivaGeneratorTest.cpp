#include "DataModelUtils/Workflow/WorkflowStepRealGingivaGenerator.h"

#include "DentalGeometry/RealGingiva/ZeroStageBuilder.h"

#include "DataModel/Arch.h"
#include "DataModel/CaseObjects.h"
#include "DataModel/JawPair.h"
#include "DataModel/JawType.h"
#include "DataModel/RealGingiva.h"

#include "Settings/AppConfig.h"

#include "MRMesh/MRCube.h"
#include "MRMesh/MRMesh.h"

#include <gtest/gtest.h>

#include <memory>

// Real gingiva step asked without registry and without window: only what it answers by data of case

namespace
{

// real gingiva on path and no right asked while object lives: tests run with no user signed in
class ScopedRealGingivaConfig
{
public:
    ScopedRealGingivaConfig()
    {
        const auto error = AppConfig::applyJson( R"({ "technical": {
            "Gingiva": { "AllowRealGingiva": true },
            "Workflow": { "FastForward": { "Steps": { "RealGingiva": { "Permission": "" } } } } } })" );
        EXPECT_TRUE( error.empty() ) << error;
    }
    ~ScopedRealGingivaConfig() { AppConfig::applyJson( "{}" ); }
    ScopedRealGingivaConfig( const ScopedRealGingivaConfig& ) = delete;
    ScopedRealGingivaConfig& operator=( const ScopedRealGingivaConfig& ) = delete;
};

void sAddJaw( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    auto jaw = std::make_shared<DataModel::Jaw>();
    jaw->setJawType( jawType );
    jawPair->addChild( jaw );
}

void sAddTooth( const std::shared_ptr<DataModel::JawPair>& jawPair, const int fdi )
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
}

// both jaws matched, one tooth each, axes set and upper arch made; no gingiva scan
std::shared_ptr<DataModel::JawPair> sMakeMatchedJawPair()
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    jawPair->setCaseType( Utils::CaseType::Orthodontical );
    jawPair->setGlobalFacialOcclusalDirections( MR::Vector3f::plusY(), MR::Vector3f::plusZ() );
    sAddJaw( jawPair, JawType::Upper );
    sAddJaw( jawPair, JawType::Lower );
    sAddTooth( jawPair, 11 );
    sAddTooth( jawPair, 41 );
    EXPECT_TRUE( DataModel::addArch( jawPair, std::make_shared<DataModel::Arch>(), JawType::Upper ) );
    return jawPair;
}

// upper jaw gets gingiva scan, so its zero stage can be built and is not
void sAddUpperGingivaScan( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const MR::Mesh cube = MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f::diagonal( -0.5f ) );
    ASSERT_TRUE( DataModel::addGingivaScan( jawPair, JawType::Upper, DataModel::makeGingivaScan( cube ) ) );
}

} // namespace

namespace Workflow::RealGingivaGenerator
{

TEST( SmileInspectorTests_WorkflowStepRealGingivaGenerator, NothingToDoWithoutPair )
{
    Step step;
    EXPECT_FALSE( step.hasWork( nullptr ).hasWork );
}

TEST( SmileInspectorTests_WorkflowStepRealGingivaGenerator, NothingToDoWithoutGingivaScan )
{
    const ScopedRealGingivaConfig config;
    Step step;
    EXPECT_FALSE( step.hasWork( sMakeMatchedJawPair() ).hasWork );
}

TEST( SmileInspectorTests_WorkflowStepRealGingivaGenerator, JawWithScanAndNoZeroStageIsWorkForDialog )
{
    const ScopedRealGingivaConfig config;
    const auto jawPair = sMakeMatchedJawPair();
    sAddUpperGingivaScan( jawPair );
    Step step;
    const auto work = step.hasWork( jawPair );
    EXPECT_TRUE( work.hasWork );
    // no dialog open: window opens it, nothing runs by itself
    EXPECT_FALSE( bool( work.callback ) );
    EXPECT_TRUE( step.runsHeadless() );
    EXPECT_EQ( step.getWorkflowType(), WorkflowType::RealGingiva );
    EXPECT_EQ( step.stepName(), "Real Gingiva" );
}

TEST( SmileInspectorTests_WorkflowStepRealGingivaGenerator, NothingToDoWithoutAxes )
{
    const ScopedRealGingivaConfig config;
    const auto jawPair = sMakeMatchedJawPair();
    sAddUpperGingivaScan( jawPair );
    jawPair->resetGlobalFacialOcclusalDirections();
    EXPECT_FALSE( Step().hasWork( jawPair ).hasWork );
}

TEST( SmileInspectorTests_WorkflowStepRealGingivaGenerator, NothingToDoWithoutArch )
{
    const ScopedRealGingivaConfig config;
    const auto jawPair = sMakeMatchedJawPair();
    sAddUpperGingivaScan( jawPair );
    DataModel::removeArch( jawPair, JawType::Upper );
    EXPECT_FALSE( Step().hasWork( jawPair ).hasWork );
}

TEST( SmileInspectorTests_WorkflowStepRealGingivaGenerator, NothingToDoWithoutArchInVeneerCase )
{
    const ScopedRealGingivaConfig config;
    const auto jawPair = sMakeMatchedJawPair();
    jawPair->setCaseType( Utils::CaseType::Veneer );
    sAddUpperGingivaScan( jawPair );
    DataModel::removeArch( jawPair, JawType::Upper );
    EXPECT_FALSE( Step().hasWork( jawPair ).hasWork );
}

TEST( SmileInspectorTests_WorkflowStepRealGingivaGenerator, JawWithGingivaIsNoWork )
{
    const ScopedRealGingivaConfig config;
    const auto jawPair = sMakeMatchedJawPair();
    sAddUpperGingivaScan( jawPair );
    // built along line other than saved one, which scan has none of: still not rebuilt by step
    DataModel::RealGingivaGeometry geometry;
    geometry.zeroStageMesh = MR::makeCube( MR::Vector3f::diagonal( 1.f ), MR::Vector3f::diagonal( -0.5f ) );
    geometry.trimline = DataModel::RealGingivaTrimline{ .keyPoints = { MR::Vector3f{} } };
    ASSERT_TRUE(
        DataModel::addRealGingiva(
            jawPair, JawType::Upper,
            DataModel::makeRealGingiva( std::move( geometry ), DataModel::GingivaDeformerType::Static, {} ) ) );
    ASSERT_TRUE( RealGingiva::isBuiltAlongAnotherLine( jawPair, JawType::Upper ) );
    EXPECT_FALSE( Step().hasWork( jawPair ).hasWork );
}

TEST( SmileInspectorTests_WorkflowStepRealGingivaGenerator, OpenDialogTakesTheWorkAndStays )
{
    const ScopedRealGingivaConfig config;
    const auto jawPair = sMakeMatchedJawPair();
    sAddUpperGingivaScan( jawPair );
    Step step;
    bool dialogWorked = false;
    step.setStartWork( [&dialogWorked]() { dialogWorked = true; } );
    const auto work = step.hasWork( jawPair );
    ASSERT_TRUE( work.hasWork );
    ASSERT_TRUE( bool( work.callback ) );
    // one jaw built, dialog stays on next one or shows both
    EXPECT_TRUE( work.stayInPluginAfterWorkFinished );
    work.callback();
    EXPECT_TRUE( dialogWorked );

    // closed: no callback again
    step.setStartWork( std::nullopt );
    EXPECT_FALSE( bool( step.hasWork( jawPair ).callback ) );
}

TEST( SmileInspectorTests_WorkflowStepRealGingivaGenerator, NothingBuiltIsNothingApplied )
{
    const auto jawPair = sMakeMatchedJawPair();
    EXPECT_TRUE( applyBuiltJaws( jawPair, {}, DataModel::GingivaDeformerType::Laplacian ).has_value() );
}

} // namespace Workflow::RealGingivaGenerator
