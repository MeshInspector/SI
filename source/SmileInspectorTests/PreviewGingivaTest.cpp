#include "DentalGeometry/GingivaData.h"
#include "DentalGeometry/RealGingiva/GingivaDeformers.h"

#include "DataModel/Case.h"
#include "DataModel/CaseObjects.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/FakeGingiva.h"
#include "DataModel/Jaw.h"
#include "DataModel/JawPair.h"
#include "DataModel/RealGingiva.h"
#include "DataModel/Stage.h"
#include "DataModel/StageController.h"
#include "DataModel/StageGingiva.h"
#include "DataModel/Teeth.h"
#include "DataModel/Tooth.h"
#include "DataModel/ToothChart.h"
#include "DataModel/ToothStagesUtils.h"
#include "DataModel/ZeroStageGingiva.h"

#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <gtest/gtest.h>

namespace
{

const ToothID cTooth = ToothID::fromFdi( 11 );
constexpr const char* cSaveStageGingivaToOtpKey = "technical.Plugins.Save.SaveStageGingivaToOtp";

template <MLHelpers::ConstexprString PrioryGingivaKey>
class PreviewConfigGuard
{
public:
    PreviewConfigGuard( const DataModel::PreviewGingiva prioryGingiva, const bool saveStageGingivaToOtp )
      : previousPrioryGingiva_( MLHelpers::getConfig<DataModel::PreviewGingiva, PrioryGingivaKey>() ),
        previousSaveStageGingivaToOtp_( MLHelpers::getConfig<bool, "technical.Plugins.Save.SaveStageGingivaToOtp">() )
    {
        MLHelpers::GlobalConfig::modifyValue<DataModel::PreviewGingiva>(
            std::string( PrioryGingivaKey.view() ), prioryGingiva );
        MLHelpers::GlobalConfig::modifyValue<bool>( cSaveStageGingivaToOtpKey, saveStageGingivaToOtp );
    }
    ~PreviewConfigGuard()
    {
        MLHelpers::GlobalConfig::modifyValue<DataModel::PreviewGingiva>(
            std::string( PrioryGingivaKey.view() ), previousPrioryGingiva_ );
        MLHelpers::GlobalConfig::modifyValue<bool>( cSaveStageGingivaToOtpKey, previousSaveStageGingivaToOtp_ );
    }
    PreviewConfigGuard( const PreviewConfigGuard& ) = delete;
    PreviewConfigGuard& operator=( const PreviewConfigGuard& ) = delete;
private:
    DataModel::PreviewGingiva previousPrioryGingiva_;
    bool previousSaveStageGingivaToOtp_;
};

using DoctorPreviewConfigGuard = PreviewConfigGuard<"technical.Plugins.Save.DoctorViewer.PrioryGingiva">;
using PatientPreviewConfigGuard = PreviewConfigGuard<"technical.Plugins.Save.PatientViewer.PrioryGingiva">;

DataModel::RealGingivaGeometry makeZeroStageGeometry()
{
    DataModel::RealGingivaGeometry geometry;
    geometry.zeroStageMesh = MR::makeUVSphere( 10.f, 32, 16 );
    geometry.basis.occlusalDir = MR::Vector3f::plusZ();
    geometry.basis.facialDir = MR::Vector3f::plusY();
    geometry.zeroStageToothXfs[cTooth] = MR::AffineXf3f{};
    return geometry;
}

std::shared_ptr<DataModel::JawPair> makeUpperJawPair( const DataModel::GingivaType gingivaType )
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    auto jaw = std::make_shared<DataModel::Jaw>();
    jaw->setJawType( JawType::Upper );
    jaw->setGingivaType( gingivaType );
    auto teethTree = std::make_shared<DataModel::Teeth>();
    jaw->addChild( teethTree );
    jawPair->addChild( jaw );

    auto tooth = std::make_shared<DataModel::Tooth>();
    tooth->setToothID( cTooth );
    tooth->setMesh( std::make_shared<MR::Mesh>( MR::makeUVSphere( 1.f, 8, 4 ) ) );
    tooth->getStages().initStages();
    teethTree->addChild( tooth );
    return jawPair;
}

std::shared_ptr<DataModel::JawPair> makeUpperJawPairWithGingivae(
    const DataModel::GingivaType gingivaType, const bool withRealGingiva )
{
    auto jawPair = makeUpperJawPair( gingivaType );
    DataModel::addFakeGingiva( jawPair, JawType::Upper, std::make_shared<DataModel::FakeGingiva>() );
    if ( withRealGingiva )
        DataModel::addRealGingiva(
            jawPair, JawType::Upper,
            DataModel::makeRealGingiva( makeZeroStageGeometry(), DataModel::GingivaDeformerType::Static, {} ) );
    return jawPair;
}

std::shared_ptr<DataModel::Jaw> upperJawOfPreview(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::CaseFileType previewType )
{
    MR::Object caseRoot;
    caseRoot.setName( "Case" );
    caseRoot.addChild( jawPair );
    auto metadata = std::make_shared<DataModel::CaseMetadata>();
    metadata->setName( "CaseMetadata" );
    caseRoot.addChild( metadata );
    const MR::UniqueTemporaryFolder caseFolder;
    const auto saved = DataModel::saveToFolder( caseRoot, caseFolder, previewType );
    EXPECT_TRUE( saved ) << ( saved ? "" : saved.error() );

    std::shared_ptr<DataModel::Jaw> upperJaw;
    const auto caseTree = DataModel::loadFromFolder( caseFolder, previewType );
    EXPECT_TRUE( caseTree ) << ( caseTree ? "" : caseTree.error() );
    if ( caseTree )
        if ( const auto loadedJawPair = caseTree->root->find<DataModel::JawPair>() )
            upperJaw = DataModel::getJaw( loadedJawPair, JawType::Upper );
    EXPECT_TRUE( upperJaw );
    return upperJaw;
}

std::shared_ptr<DataModel::Jaw> upperJawOfDoctorPreview( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    return upperJawOfPreview( jawPair, DataModel::CaseFileType::PreviewDoctor );
}

std::shared_ptr<DataModel::Jaw> upperJawOfPatientPreview( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    return upperJawOfPreview( jawPair, DataModel::CaseFileType::PreviewPatient );
}

// the stage the StageController ends on, which the revision being open sets for all
class StageControllerFinalGuard
{
public:
    explicit StageControllerFinalGuard( const int finalStage )
      : previousFinal_( DataModel::StageController::instance().getFinal() )
    {
        (void)DataModel::StageController::instance().setFinal( { finalStage } );
    }
    ~StageControllerFinalGuard() { (void)DataModel::StageController::instance().setFinal( previousFinal_ ); }
    StageControllerFinalGuard( const StageControllerFinalGuard& ) = delete;
    StageControllerFinalGuard& operator=( const StageControllerFinalGuard& ) = delete;
private:
    DataModel::StageID previousFinal_;
};

void sStageToothToStageTwo( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    jawPair->getToothChartRef().setStatus( cTooth, ToothChartStatus::Exist );
    const MR::AffineXf3f movedXf = MR::AffineXf3f::translation( MR::Vector3f::plusX() );
    DataModel::ToothStages& toothStages = DataModel::getTeeth( jawPair, JawType::Upper )[cTooth]->getStages();
    toothStages.setFinalXf( movedXf );
    toothStages.insert( 1 );
}

} // namespace

TEST( SmileInspectorTests_PreviewGingiva, AsSetKeepsBothModelsAndTheJawsType )
{
    const DoctorPreviewConfigGuard config( DataModel::PreviewGingiva::AsSet, false );
    const auto upperJaw =
        upperJawOfDoctorPreview( makeUpperJawPairWithGingivae( DataModel::GingivaType::RealGingiva, true ) );
    ASSERT_TRUE( upperJaw );
    EXPECT_EQ( upperJaw->getGingivaType(), DataModel::GingivaType::RealGingiva );
    EXPECT_TRUE( upperJaw->find<DataModel::FakeGingiva>() );
    EXPECT_TRUE( upperJaw->find<DataModel::RealGingiva>() );
}

TEST( SmileInspectorTests_PreviewGingiva, FakeGingivaLeavesTheRealOneOut )
{
    const DoctorPreviewConfigGuard config( DataModel::PreviewGingiva::FakeGingiva, false );
    const auto upperJaw =
        upperJawOfDoctorPreview( makeUpperJawPairWithGingivae( DataModel::GingivaType::RealGingiva, true ) );
    ASSERT_TRUE( upperJaw );
    EXPECT_EQ( upperJaw->getGingivaType(), DataModel::GingivaType::FakeGingiva );
    EXPECT_TRUE( upperJaw->find<DataModel::FakeGingiva>() );
    EXPECT_FALSE( upperJaw->find<DataModel::RealGingiva>() );
}

TEST( SmileInspectorTests_PreviewGingiva, RealGingivaLeavesTheFakeOneOut )
{
    const DoctorPreviewConfigGuard config( DataModel::PreviewGingiva::RealGingiva, false );
    const auto upperJaw =
        upperJawOfDoctorPreview( makeUpperJawPairWithGingivae( DataModel::GingivaType::FakeGingiva, true ) );
    ASSERT_TRUE( upperJaw );
    EXPECT_EQ( upperJaw->getGingivaType(), DataModel::GingivaType::RealGingiva );
    EXPECT_FALSE( upperJaw->find<DataModel::FakeGingiva>() );
    EXPECT_TRUE( upperJaw->find<DataModel::RealGingiva>() );
}

TEST( SmileInspectorTests_PreviewGingiva, JawWithoutTheRealGingivaKeepsTheFakeOne )
{
    const DoctorPreviewConfigGuard config( DataModel::PreviewGingiva::RealGingiva, false );
    const auto upperJaw =
        upperJawOfDoctorPreview( makeUpperJawPairWithGingivae( DataModel::GingivaType::RealGingiva, false ) );
    ASSERT_TRUE( upperJaw );
    EXPECT_EQ( upperJaw->getGingivaType(), DataModel::GingivaType::FakeGingiva );
    EXPECT_TRUE( upperJaw->find<DataModel::FakeGingiva>() );
}

TEST( SmileInspectorTests_PreviewGingiva, BakedStagesKeepTheModelThatHasADeformer )
{
    const DoctorPreviewConfigGuard config( DataModel::PreviewGingiva::FakeGingiva, true );
    const auto jawPair = makeUpperJawPairWithGingivae( DataModel::GingivaType::RealGingiva, true );
    installStageGingivaBuilder(
        jawPair, DataModel::GingivaType::RealGingiva,
        { .realPrepared = std::make_shared<RealGingiva::PreparedDeformers>() } );
    const auto upperJaw = upperJawOfDoctorPreview( jawPair );
    ASSERT_TRUE( upperJaw );
    EXPECT_EQ( upperJaw->getGingivaType(), DataModel::GingivaType::RealGingiva );
    EXPECT_FALSE( upperJaw->find<DataModel::FakeGingiva>() );
    EXPECT_TRUE( upperJaw->find<DataModel::RealGingiva>() );
}

TEST( SmileInspectorTests_PreviewGingiva, BakedStagesWithoutAnyDeformerKeepThePrioryModel )
{
    const DoctorPreviewConfigGuard config( DataModel::PreviewGingiva::FakeGingiva, true );
    const auto upperJaw =
        upperJawOfDoctorPreview( makeUpperJawPairWithGingivae( DataModel::GingivaType::RealGingiva, true ) );
    ASSERT_TRUE( upperJaw );
    EXPECT_EQ( upperJaw->getGingivaType(), DataModel::GingivaType::FakeGingiva );
    EXPECT_TRUE( upperJaw->find<DataModel::FakeGingiva>() );
    EXPECT_FALSE( upperJaw->find<DataModel::RealGingiva>() );
}

TEST( SmileInspectorTests_PreviewGingiva, StagesAreBakedOfTheModelTheCopyShows )
{
    const auto jawPair = makeUpperJawPairWithGingivae( DataModel::GingivaType::FakeGingiva, true );
    installStageGingivaBuilder(
        jawPair, DataModel::GingivaType::RealGingiva,
        { .realPrepared = std::make_shared<RealGingiva::PreparedDeformers>() } );
    const auto bakedJawPair = makeUpperJawPair( DataModel::GingivaType::RealGingiva );
    EXPECT_GT( DataModel::bakeStageGingivas( jawPair, bakedJawPair, false ), 0 );

    const auto bakedStage = DataModel::getStage( bakedJawPair, { .stageIndex = 0, .jawType = JawType::Upper } );
    ASSERT_TRUE( bakedStage );
    const auto bakedGingiva = bakedStage->find<DataModel::StageGingiva>();
    ASSERT_TRUE( bakedGingiva && bakedGingiva->meshPtr() );
    const auto realGingiva = DataModel::getRealGingiva( jawPair, JawType::Upper );
    ASSERT_TRUE( realGingiva );
    EXPECT_EQ( bakedGingiva->meshPtr()->points, realGingiva->getZeroStage()->meshPtr()->points );
}

TEST( SmileInspectorTests_PreviewGingiva, PatientAsSetKeepsBothModelsAndTheJawsType )
{
    const PatientPreviewConfigGuard config( DataModel::PreviewGingiva::AsSet, false );
    const auto upperJaw =
        upperJawOfPatientPreview( makeUpperJawPairWithGingivae( DataModel::GingivaType::RealGingiva, true ) );
    ASSERT_TRUE( upperJaw );
    EXPECT_EQ( upperJaw->getGingivaType(), DataModel::GingivaType::RealGingiva );
    EXPECT_TRUE( upperJaw->find<DataModel::FakeGingiva>() );
    EXPECT_TRUE( upperJaw->find<DataModel::RealGingiva>() );
}

TEST( SmileInspectorTests_PreviewGingiva, PatientFakeGingivaLeavesTheRealOneOut )
{
    const PatientPreviewConfigGuard config( DataModel::PreviewGingiva::FakeGingiva, false );
    const auto upperJaw =
        upperJawOfPatientPreview( makeUpperJawPairWithGingivae( DataModel::GingivaType::RealGingiva, true ) );
    ASSERT_TRUE( upperJaw );
    EXPECT_EQ( upperJaw->getGingivaType(), DataModel::GingivaType::FakeGingiva );
    EXPECT_TRUE( upperJaw->find<DataModel::FakeGingiva>() );
    EXPECT_FALSE( upperJaw->find<DataModel::RealGingiva>() );
}

TEST( SmileInspectorTests_PreviewGingiva, PatientRealGingivaLeavesTheFakeOneOut )
{
    const PatientPreviewConfigGuard config( DataModel::PreviewGingiva::RealGingiva, false );
    const auto upperJaw =
        upperJawOfPatientPreview( makeUpperJawPairWithGingivae( DataModel::GingivaType::FakeGingiva, true ) );
    ASSERT_TRUE( upperJaw );
    EXPECT_EQ( upperJaw->getGingivaType(), DataModel::GingivaType::RealGingiva );
    EXPECT_FALSE( upperJaw->find<DataModel::FakeGingiva>() );
    EXPECT_TRUE( upperJaw->find<DataModel::RealGingiva>() );
}

TEST( SmileInspectorTests_PreviewGingiva, StagesAreBakedUpToTheLastStageOfTheirRevision )
{
    const auto jawPair = makeUpperJawPairWithGingivae( DataModel::GingivaType::RealGingiva, true );
    sStageToothToStageTwo( jawPair );
    ASSERT_EQ( DataModel::getTeethStagesCount( jawPair, JawType::Upper ), 3 );
    installStageGingivaBuilder(
        jawPair, DataModel::GingivaType::RealGingiva,
        { .realPrepared = std::make_shared<RealGingiva::PreparedDeformers>() } );

    const StageControllerFinalGuard openRevisionFinal( 6 );
    const auto bakedJawPair = makeUpperJawPair( DataModel::GingivaType::RealGingiva );
    EXPECT_EQ( DataModel::bakeStageGingivas( jawPair, bakedJawPair, false ), 3 );
    EXPECT_TRUE( DataModel::getStage( bakedJawPair, { .stageIndex = 2, .jawType = JawType::Upper } ) );
    EXPECT_FALSE( DataModel::getStage( bakedJawPair, { .stageIndex = 3, .jawType = JawType::Upper } ) );
}

TEST( SmileInspectorTests_PreviewGingiva, PrintOtpBuildersLetARevisionNoPluginServesBeBakedWhileItIsSaved )
{
    const DoctorPreviewConfigGuard config( DataModel::PreviewGingiva::FakeGingiva, true );
    const auto jawPair = makeUpperJawPairWithGingivae( DataModel::GingivaType::RealGingiva, true );
    const auto fakeGingiva = DataModel::getFakeGingiva( jawPair, JawType::Upper );
    const auto realGingiva = DataModel::getRealGingiva( jawPair, JawType::Upper );
    {
        const StageGingivaBuildersForPrintOtp builders( { jawPair } );
        EXPECT_TRUE( fakeGingiva->hasThreadSafeGingivaDeformer() );
        EXPECT_TRUE( realGingiva->hasThreadSafeGingivaDeformer() );
        const auto bakedJawPair = makeUpperJawPair( DataModel::GingivaType::RealGingiva );
        EXPECT_GT( DataModel::bakeStageGingivas( jawPair, bakedJawPair, false ), 0 );
    }
    EXPECT_FALSE( fakeGingiva->hasThreadSafeGingivaDeformer() );
    EXPECT_FALSE( realGingiva->hasThreadSafeGingivaDeformer() );
}

TEST( SmileInspectorTests_PreviewGingiva, PrintOtpBuildersLeaveAPluginsBuilderInPlace )
{
    const DoctorPreviewConfigGuard config( DataModel::PreviewGingiva::FakeGingiva, true );
    const auto jawPair = makeUpperJawPairWithGingivae( DataModel::GingivaType::RealGingiva, true );
    installStageGingivaBuilder( jawPair, DataModel::GingivaType::RealGingiva );
    {
        const StageGingivaBuildersForPrintOtp builders( { jawPair } );
        EXPECT_FALSE( DataModel::getFakeGingiva( jawPair, JawType::Upper )->hasThreadSafeGingivaDeformer() );
    }
    EXPECT_TRUE( DataModel::getRealGingiva( jawPair, JawType::Upper )->hasThreadSafeGingivaDeformer() );
    EXPECT_FALSE( DataModel::getFakeGingiva( jawPair, JawType::Upper )->hasThreadSafeGingivaDeformer() );
    const auto upperJaw = upperJawOfDoctorPreview( jawPair );
    ASSERT_TRUE( upperJaw );
    EXPECT_EQ( upperJaw->getGingivaType(), DataModel::GingivaType::RealGingiva );
}

TEST( SmileInspectorTests_PreviewGingiva, PrintOtpBuildersAreNotInstalledWithoutStageGingivaInTheOtp )
{
    const DoctorPreviewConfigGuard config( DataModel::PreviewGingiva::FakeGingiva, false );
    const auto jawPair = makeUpperJawPairWithGingivae( DataModel::GingivaType::RealGingiva, true );
    const StageGingivaBuildersForPrintOtp builders( { jawPair } );
    EXPECT_FALSE( DataModel::getFakeGingiva( jawPair, JawType::Upper )->hasThreadSafeGingivaDeformer() );
    EXPECT_FALSE( DataModel::getRealGingiva( jawPair, JawType::Upper )->hasThreadSafeGingivaDeformer() );
}
