#include "SmileInspectorCommonPlugins/HistoryActions.h"

#include "DentalGeometry/GingivaData.h"
#include "DentalGeometry/RealGingiva/GingivaDeformers.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/Jaw.h"
#include "DataModel/JawPair.h"
#include "DataModel/RealGingiva.h"
#include "DataModel/Stage.h"
#include "DataModel/StageGingiva.h"
#include "DataModel/Teeth.h"
#include "DataModel/Tooth.h"
#include "DataModel/ToothStagesUtils.h"
#include "DataModel/ZeroStageGingiva.h"

#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRMesh.h"

#include <gtest/gtest.h>

namespace
{

const ToothID cTooth = ToothID::fromFdi( 11 );

DataModel::RealGingivaGeometry makeZeroStageGeometry()
{
    DataModel::RealGingivaGeometry geometry;
    geometry.zeroStageMesh = MR::makeUVSphere( 10.f, 32, 16 );
    geometry.basis.occlusalDir = MR::Vector3f::plusZ();
    geometry.basis.facialDir = MR::Vector3f::plusY();
    geometry.zeroStageToothXfs[cTooth] = MR::AffineXf3f{};
    return geometry;
}

std::shared_ptr<DataModel::ZeroStageGingiva> makeZeroStage()
{
    auto zeroStage = std::make_shared<DataModel::ZeroStageGingiva>();
    zeroStage->setGeometry( makeZeroStageGeometry() );
    return zeroStage;
}

std::shared_ptr<DataModel::JawPair> makeUpperJawPair()
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    auto jaw = std::make_shared<DataModel::Jaw>();
    jaw->setJawType( JawType::Upper );
    jaw->setGingivaType( DataModel::GingivaType::RealGingiva );
    auto teethTree = std::make_shared<DataModel::Teeth>();
    jaw->addChild( teethTree );
    jawPair->addChild( jaw );

    auto tooth = std::make_shared<DataModel::Tooth>();
    tooth->setToothID( cTooth );
    // interpolating between the stage keyframes rotates about the origin of the tooth mesh
    tooth->setMesh( std::make_shared<MR::Mesh>( MR::makeUVSphere( 1.f, 8, 4 ) ) );
    tooth->getStages().initStages();
    teethTree->addChild( tooth );
    return jawPair;
}

} // namespace

TEST( SmileInspectorTests_RealGingivaDeformers, StaticDeformerLeavesTheZeroStageAsIs )
{
    const auto zeroStage = makeZeroStage();
    const auto deformer =
        RealGingiva::makePreparedDeformer( { .zeroStage = zeroStage, .type = DataModel::GingivaDeformerType::Static } );
    ASSERT_TRUE( deformer );
    EXPECT_EQ( deformer->type(), DataModel::GingivaDeformerType::Static );

    DentalContainer<MR::AffineXf3f> targetToothXfs;
    targetToothXfs[cTooth] = MR::AffineXf3f::translation( { 0.f, 0.f, 3.f } );
    const auto deformed = deformer->deform(
        { .zeroStageMesh = *zeroStage->meshPtr(),
          .markup = zeroStage->getMarkup(),
          .basis = zeroStage->getBasis(),
          .zeroStageToothXfs = zeroStage->getToothXfs(),
          .targetToothXfs = targetToothXfs } );
    ASSERT_TRUE( deformed.has_value() );
    EXPECT_EQ( deformed->mesh.points, zeroStage->meshPtr()->points );
}

TEST( SmileInspectorTests_RealGingivaDeformers, PreparedDeformersPrepareOncePerZeroStageMesh )
{
    RealGingiva::PreparedDeformers preparedDeformers;
    const RealGingiva::DeformerRequest request{
        .jawType = JawType::Upper, .zeroStage = makeZeroStage(), .type = DataModel::GingivaDeformerType::Static };
    EXPECT_FALSE( preparedDeformers.isPrepared( request ) );
    const auto deformer = preparedDeformers.get( request );
    ASSERT_TRUE( deformer );
    EXPECT_TRUE( preparedDeformers.isPrepared( request ) );
    EXPECT_EQ( preparedDeformers.get( request ), deformer );

    // a revision shares the zero-stage mesh, and with it the prepared deformer
    RealGingiva::DeformerRequest revisionRequest = request;
    revisionRequest.zeroStage =
        std::dynamic_pointer_cast<DataModel::ZeroStageGingiva>( request.zeroStage->shallowClone() );
    ASSERT_TRUE( revisionRequest.zeroStage );
    EXPECT_TRUE( preparedDeformers.isPrepared( revisionRequest ) );
    EXPECT_EQ( preparedDeformers.get( revisionRequest ), deformer );

    // another type of the same zero stage is prepared beside it
    RealGingiva::DeformerRequest laplacianRequest = request;
    laplacianRequest.type = DataModel::GingivaDeformerType::Laplacian;
    EXPECT_FALSE( preparedDeformers.isPrepared( laplacianRequest ) );
    preparedDeformers.get( laplacianRequest );
    EXPECT_TRUE( preparedDeformers.isPrepared( request ) );
}

TEST( SmileInspectorTests_RealGingivaDeformers, PreparedDeformersDropTheZeroStageTheJawLeft )
{
    RealGingiva::PreparedDeformers preparedDeformers;
    const RealGingiva::DeformerRequest upperRequest{
        .jawType = JawType::Upper, .zeroStage = makeZeroStage(), .type = DataModel::GingivaDeformerType::Static };
    const RealGingiva::DeformerRequest lowerRequest{
        .jawType = JawType::Lower, .zeroStage = makeZeroStage(), .type = DataModel::GingivaDeformerType::Static };
    std::weak_ptr<const DataModel::IGingivaDeformer> leftBehindDeformer = preparedDeformers.get( upperRequest );
    const auto lowerDeformer = preparedDeformers.get( lowerRequest );

    // a rebuild or an undo puts another zero stage on the jaw, while the history keeps the old one alive
    RealGingiva::DeformerRequest rebuiltRequest = upperRequest;
    rebuiltRequest.zeroStage = makeZeroStage();
    EXPECT_FALSE( preparedDeformers.isPrepared( rebuiltRequest ) );
    EXPECT_NE( preparedDeformers.get( rebuiltRequest ), nullptr );
    EXPECT_TRUE( leftBehindDeformer.expired() );
    EXPECT_FALSE( preparedDeformers.isPrepared( upperRequest ) );

    EXPECT_TRUE( preparedDeformers.isPrepared( lowerRequest ) );
    EXPECT_EQ( preparedDeformers.get( lowerRequest ), lowerDeformer );
}

TEST( SmileInspectorTests_RealGingivaDeformers, NewTuningDropsThePreparedDeformers )
{
    RealGingiva::PreparedDeformers preparedDeformers;
    const RealGingiva::DeformerRequest request{
        .jawType = JawType::Upper, .zeroStage = makeZeroStage(), .type = DataModel::GingivaDeformerType::Static };
    std::weak_ptr<const DataModel::IGingivaDeformer> deformerOfFormerTuning = preparedDeformers.get( request );
    EXPECT_TRUE( preparedDeformers.isPrepared( request ) );

    RealGingiva::DeformerRequest retunedRequest = request;
    retunedRequest.params.untangle.enabled = false;
    EXPECT_FALSE( preparedDeformers.isPrepared( retunedRequest ) );
    EXPECT_NE( preparedDeformers.get( retunedRequest ), nullptr );
    EXPECT_TRUE( deformerOfFormerTuning.expired() );
    EXPECT_FALSE( preparedDeformers.isPrepared( request ) );
}

TEST( SmileInspectorTests_RealGingivaDeformers, InstalledBuilderLetsDataModelBakeTheRealGingiva )
{
    const auto jawPair = makeUpperJawPair();
    const auto realGingiva =
        DataModel::makeRealGingiva( makeZeroStageGeometry(), DataModel::GingivaDeformerType::Static, {} );
    ASSERT_TRUE( DataModel::addRealGingiva( jawPair, JawType::Upper, realGingiva ) );
    const auto bakedJawPair = makeUpperJawPair();
    EXPECT_EQ( DataModel::bakeStageGingivas( jawPair, bakedJawPair, false ), 0 );

    installStageGingivaBuilder(
        jawPair, DataModel::GingivaType::RealGingiva,
        { .realPrepared = std::make_shared<RealGingiva::PreparedDeformers>() } );
    EXPECT_GT( DataModel::bakeStageGingivas( jawPair, bakedJawPair, false ), 0 );

    const auto bakedStage = DataModel::getStage( bakedJawPair, { .stageIndex = 0, .jawType = JawType::Upper } );
    ASSERT_TRUE( bakedStage );
    const auto bakedGingiva = bakedStage->find<DataModel::StageGingiva>();
    ASSERT_TRUE( bakedGingiva && bakedGingiva->meshPtr() );
    EXPECT_EQ( bakedGingiva->meshPtr()->points, realGingiva->getZeroStage()->meshPtr()->points );
}

TEST( SmileInspectorTests_RealGingivaDeformers, RemovedRealGingivaKeepsItsZeroStageToBePutBack )
{
    const auto jawPair = makeUpperJawPair();
    const auto realGingiva =
        DataModel::makeRealGingiva( makeZeroStageGeometry(), DataModel::GingivaDeformerType::Static, {} );
    ASSERT_TRUE( DataModel::addRealGingiva( jawPair, JawType::Upper, realGingiva ) );

    EXPECT_TRUE( DataModel::hasZeroStageGingiva( jawPair, JawType::Upper ) );

    DataModel::removeRealGingiva( jawPair, JawType::Upper );
    EXPECT_FALSE( DataModel::getRealGingiva( jawPair, JawType::Upper ) );
    EXPECT_FALSE( DataModel::hasZeroStageGingiva( jawPair, JawType::Upper ) );
    EXPECT_FALSE( realGingiva->parent() );
    ASSERT_TRUE( realGingiva->getZeroStage() );

    ASSERT_TRUE( DataModel::addRealGingiva( jawPair, JawType::Upper, realGingiva ) );
    EXPECT_EQ( DataModel::getRealGingiva( jawPair, JawType::Upper ), realGingiva );
    EXPECT_TRUE( realGingiva->getZeroStage()->meshPtr() );
}

TEST( SmileInspectorTests_RealGingivaDeformers, UndoOfTheBuildTakesTheGingivaAndItsModelBackAndRedoRestoresThem )
{
    const auto jawPair = makeUpperJawPair();
    DataModel::setJawGingivaType( jawPair, JawType::Upper, DataModel::GingivaType::FakeGingiva );
    const auto realGingiva =
        DataModel::makeRealGingiva( makeZeroStageGeometry(), DataModel::GingivaDeformerType::Static, {} );

    // in the order the plugin appends them; reached through the base, as only the constructors are exported
    const std::shared_ptr<MR::HistoryAction> gingivaReplaced =
        std::make_shared<SI::HistoryActions::RealGingivaReplaced>( "Build", jawPair, JawType::Upper );
    ASSERT_TRUE( DataModel::addRealGingiva( jawPair, JawType::Upper, realGingiva ) );
    const std::shared_ptr<MR::HistoryAction> gingivaTypeChanged =
        std::make_shared<SI::HistoryActions::JawGingivaTypeChanged>( "Build", jawPair, JawType::Upper );
    DataModel::setJawGingivaType( jawPair, JawType::Upper, DataModel::GingivaType::RealGingiva );

    gingivaTypeChanged->action( MR::HistoryAction::Type::Undo );
    gingivaReplaced->action( MR::HistoryAction::Type::Undo );
    EXPECT_FALSE( DataModel::getRealGingiva( jawPair, JawType::Upper ) );
    EXPECT_EQ( DataModel::getJaw( jawPair, JawType::Upper )->getGingivaType(), DataModel::GingivaType::FakeGingiva );

    gingivaReplaced->action( MR::HistoryAction::Type::Redo );
    gingivaTypeChanged->action( MR::HistoryAction::Type::Redo );
    EXPECT_EQ( DataModel::getRealGingiva( jawPair, JawType::Upper ), realGingiva );
    EXPECT_TRUE( DataModel::hasZeroStageGingiva( jawPair, JawType::Upper ) );
    EXPECT_EQ( DataModel::getJaw( jawPair, JawType::Upper )->getGingivaType(), DataModel::GingivaType::RealGingiva );
}

TEST( SmileInspectorTests_RealGingivaDeformers, UndoOfARebuildPutsTheFormerGingivaBack )
{
    const auto jawPair = makeUpperJawPair();
    const auto formerGingiva =
        DataModel::makeRealGingiva( makeZeroStageGeometry(), DataModel::GingivaDeformerType::Static, {} );
    ASSERT_TRUE( DataModel::addRealGingiva( jawPair, JawType::Upper, formerGingiva ) );
    const auto rebuiltGingiva =
        DataModel::makeRealGingiva( makeZeroStageGeometry(), DataModel::GingivaDeformerType::Static, {} );

    const std::shared_ptr<MR::HistoryAction> gingivaReplaced =
        std::make_shared<SI::HistoryActions::RealGingivaReplaced>( "Rebuild", jawPair, JawType::Upper );
    ASSERT_TRUE( DataModel::addRealGingiva( jawPair, JawType::Upper, rebuiltGingiva ) );

    gingivaReplaced->action( MR::HistoryAction::Type::Undo );
    EXPECT_EQ( DataModel::getRealGingiva( jawPair, JawType::Upper ), formerGingiva );
    EXPECT_FALSE( rebuiltGingiva->parent() );
    gingivaReplaced->action( MR::HistoryAction::Type::Redo );
    EXPECT_EQ( DataModel::getRealGingiva( jawPair, JawType::Upper ), rebuiltGingiva );
    EXPECT_FALSE( formerGingiva->parent() );
}

TEST( SmileInspectorTests_RealGingivaDeformers, DeformerSwitchIsUndoneAndKeepsTheZeroStage )
{
    const auto jawPair = makeUpperJawPair();
    const auto realGingiva =
        DataModel::makeRealGingiva( makeZeroStageGeometry(), DataModel::GingivaDeformerType::Static, {} );
    ASSERT_TRUE( DataModel::addRealGingiva( jawPair, JawType::Upper, realGingiva ) );

    std::vector<EventDataRealGingivaChanged> changes;
    const boost::signals2::scoped_connection connection = DataModel::signal().connect(
        [&changes]( const Event& event )
        {
            if ( event.type() == Event::Type::RealGingivaChanged )
                changes.push_back( *static_cast<EventDataRealGingivaChanged*>( event.data() ) );
        } );

    // reached through the base, as only the constructor is exported
    const std::shared_ptr<MR::HistoryAction> deformerSwitched =
        std::make_shared<SI::HistoryActions::RealGingivaDeformerTypeChanged>( "Switch", jawPair, JawType::Upper );
    DataModel::setRealGingivaDeformerType( jawPair, JawType::Upper, DataModel::GingivaDeformerType::Laplacian );
    ASSERT_EQ( changes.size(), 1u );
    EXPECT_EQ( changes.back().jawType, JawType::Upper );
    EXPECT_TRUE( changes.back().deformerOnly );
    EXPECT_EQ( realGingiva->getDeformerType(), DataModel::GingivaDeformerType::Laplacian );

    deformerSwitched->action( MR::HistoryAction::Type::Undo );
    EXPECT_EQ( DataModel::getRealGingiva( jawPair, JawType::Upper ), realGingiva );
    EXPECT_EQ( realGingiva->getDeformerType(), DataModel::GingivaDeformerType::Static );
    deformerSwitched->action( MR::HistoryAction::Type::Redo );
    EXPECT_EQ( realGingiva->getDeformerType(), DataModel::GingivaDeformerType::Laplacian );
    EXPECT_EQ( changes.size(), 3u );

    // the deformer it already has changes nothing, and nothing is told
    DataModel::setRealGingivaDeformerType( jawPair, JawType::Upper, DataModel::GingivaDeformerType::Laplacian );
    EXPECT_EQ( changes.size(), 3u );
}

TEST( SmileInspectorTests_RealGingivaDeformers, CopiedToothMeshesAreNotReachedByAnEditInPlace )
{
    const auto toothMesh = std::make_shared<MR::Mesh>( MR::makeUVSphere( 1.f, 8, 8 ) );
    RealGingiva::DeformSource source;
    source.toothMeshes[cTooth] = toothMesh;

    source.copyToothMeshes();
    ASSERT_NE( source.toothMeshes[cTooth].get(), toothMesh.get() );
    EXPECT_EQ( source.toothMeshes[cTooth]->points, toothMesh->points );

    toothMesh->transform( MR::AffineXf3f::translation( MR::Vector3f::plusX() ) );
    EXPECT_NE( source.toothMeshes[cTooth]->points, toothMesh->points );
}

TEST( SmileInspectorTests_RealGingivaDeformers, StageOrCurrentTransformsTellTheKeyframeFromADrag )
{
    const auto jawPair = makeUpperJawPair();
    const auto tooth = DataModel::getTooth( jawPair, cTooth );
    ASSERT_TRUE( tooth );
    // a drag moves the object before the stage keyframe is written
    const MR::AffineXf3f draggedXf = MR::AffineXf3f::translation( { 2.f, 0.f, 0.f } );
    tooth->setXf( draggedXf );

    DentalBitset teeth;
    teeth.insert( cTooth );
    const auto keyframeXfs = DataModel::calcTeethStageOrCurrentTransforms( jawPair, teeth, 0 );
    const auto currentXfs = DataModel::calcTeethStageOrCurrentTransforms( jawPair, teeth, std::nullopt );
    ASSERT_TRUE( keyframeXfs.index()[cTooth] && currentXfs.index()[cTooth] );
    EXPECT_EQ( keyframeXfs[cTooth], DataModel::calcToothStageTransform( jawPair, cTooth, 0 ) );
    EXPECT_NE( keyframeXfs[cTooth], draggedXf );
    EXPECT_EQ( currentXfs[cTooth], draggedXf );
}
