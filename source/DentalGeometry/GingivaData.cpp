#include "GingivaData.h"

#include "GingivaGeneration.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/FakeGingiva.h"
#include "DataModel/RealGingiva.h"
#include "DataModel/ToothStagesUtils.h"

#include "Utils/FatalErrors.h"

namespace
{

struct StageGingivaBuilder
{
    // weak: the gingiva holding this builder lives under the pair
    std::weak_ptr<DataModel::JawPair> jawPair;
    DataModel::GingivaType type;
    StageGingivaOptions options;

    MR::Expected<DataModel::GingivaResult> operator()(
        const JawType jawType, const int stage, const bool isRealTime ) const
    {
        const auto lockedJawPair = jawPair.lock();
        if ( !lockedJawPair )
            return MR::unexpected( std::string( "The jaw pair of the gingiva is gone" ) );
        return buildStageGingiva( lockedJawPair, jawType, type, stage, isRealTime, options );
    }
};

MR::Expected<DataModel::GingivaResult> sBuildFakeStageGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const int stage,
    const DataModel::ExactToothType toothType, const std::optional<FakeGingivaGeneratorParams>& fakeParams,
    const bool isRealTime )
{
    const auto fakeGingiva = DataModel::getFakeGingiva( jawPair, jawType );
    if ( !fakeGingiva )
    {
        Logs::warn( "unable to find FakeGingiva object for generate mesh" );
        return MR::unexpected( std::string( "unable to find FakeGingiva object for generate mesh" ) );
    }
    if ( fakeGingiva->getMargins().empty() )
    {
        const auto allTeeth = DataModel::getTeeth( jawPair, jawType, DataModel::ExactToothType::Any );
        fakeGingiva->setMargins( SI::calculateMargins( allTeeth ) );
    }
    return buildFakeStageGingiva(
        jawPair, jawType, stage, fakeGingiva->getMargins(), fakeParams.value_or( fakeGingiva->getGeneratorParams() ),
        toothType, isRealTime );
}

MR::Expected<DataModel::GingivaResult> sBuildRealStageGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const int stage,
    RealGingiva::PreparedDeformers* preparedDeformers )
{
    // only the teeth the stage presents: a deformer treats a tooth extracted by then as missing
    const DentalBitset presentedTeeth =
        DataModel::getTeethPresented( jawPair, stage, jawType, DataModel::ExactToothType::Any ).index();
    return RealGingiva::deformRealGingiva(
        jawPair, jawType, DataModel::calcTeethStageOrCurrentTransforms( jawPair, presentedTeeth, stage ),
        preparedDeformers );
}

GingivaData sMakeGingivaData(
    std::shared_ptr<DataModel::Gingiva> gingiva, MR::Mesh mesh, DataModel::GingivaRegions regions,
    const JawType jawType, const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, const std::optional<ColorGumParams>& colorGumParams )
{
    GingivaData gingivaData;
    gingivaData.gingiva = std::move( gingiva );
    gingivaData.mesh = std::make_shared<MR::Mesh>( std::move( mesh ) );
    gingivaData.regions = std::move( regions );

    if ( colorGumParams )
    {
        // SI-4255 hung between the mesh built and the mesh set; this parallel projection is in between
        Logs::trace( "makeGingivaData: {} jaw, coloring", toString( jawType ) );
        gingivaData.uvColorMap =
            getColorMap( *gingivaData.mesh, jawType, teeth, teethTransforms, teeth.index(), {}, *colorGumParams );
        Logs::trace( "makeGingivaData: {} jaw, colored", toString( jawType ) );
    }
    return gingivaData;
}

// the shown colours were made for these very points and teeth, so only the teeth that moved since need recolouring
bool sCanRecolourWhatMoved(
    const DataModel::RealGingiva& realGingiva, const MR::VertCoords& points,
    const DentalContainer<MR::AffineXf3f>& teethTransforms,
    const DentalContainer<MR::AffineXf3f>& shownTeethTransforms )
{
    const MR::Mesh* shownMesh = realGingiva.meshPtr();
    return shownMesh && shownMesh->points == points && realGingiva.getUVCoords().size() == points.size() &&
        realGingiva.getVisualizeProperty( MR::MeshVisualizePropertyType::Texture, MR::ViewportMask::any() ) &&
        shownTeethTransforms.index() == teethTransforms.index();
}

DentalBitset sCollectMovedTeeth(
    const DentalContainer<MR::AffineXf3f>& teethTransforms,
    const DentalContainer<MR::AffineXf3f>& shownTeethTransforms )
{
    DentalBitset movedTeeth;
    for ( const ToothID toothId : teethTransforms.index() )
        if ( teethTransforms[toothId] != shownTeethTransforms[toothId] )
            movedTeeth.insert( toothId );
    return movedTeeth;
}

MR::Vector<MR::UVCoord, MR::VertId> sColorRealGingiva(
    const RealGingivaDataSource& source, const ColorGumParams& colorGumParams, const MR::VertCoords& points,
    const DentalContainer<MR::AffineXf3f>* shownTeethTransforms )
{
    const JawType jawType = source.deformSource.jawType;
    const DentalContainer<const MR::Mesh*> toothMeshes = source.deformSource.viewToothMeshes();
    const MR::VertBitSet& zeroStageVerts = source.deformSource.zeroStageMesh->topology.getValidVerts();
    const bool recolourWhatMoved = shownTeethTransforms &&
        sCanRecolourWhatMoved( *source.realGingiva, points, source.teethTransforms, *shownTeethTransforms );
    const DentalBitset movedTeeth =
        recolourWhatMoved ? sCollectMovedTeeth( source.teethTransforms, *shownTeethTransforms ) : DentalBitset{};
    MR::Vector<MR::UVCoord, MR::VertId> uvMap;
    if ( !recolourWhatMoved )
        uvMap = getColorMap(
            points, zeroStageVerts, jawType, toothMeshes, source.teethTransforms, toothMeshes.index(), {},
            colorGumParams );
    else if ( movedTeeth.empty() )
        uvMap = source.realGingiva->getUVCoords();
    else
        uvMap = getColorMap(
            points, zeroStageVerts, jawType, toothMeshes, source.teethTransforms, movedTeeth,
            source.realGingiva->getUVCoords(), colorGumParams, shownTeethTransforms );
    return uvMap;
}

// Numeric tuning is not serialized into the case, so any values deserialized into it are stale C++ defaults: the
// configured ones replace them. The crowding structs are unreflected for the same reason
FakeGingivaGeneratorParams sWithConfiguredTuning( FakeGingivaGeneratorParams params )
{
    const auto configured = fakeGingivaParamsFromConfig( {} );
    params.heuristics.settings = configured.heuristics.settings;
    params.crowdingDetection = configured.crowdingDetection;
    params.crowdingGingiva = configured.crowdingGingiva;
    return params;
}

std::vector<std::shared_ptr<DataModel::JawPair>> sJawPairsByUid( const std::unordered_set<std::string>& revisionUids )
{
    std::vector<std::shared_ptr<DataModel::JawPair>> jawPairs;
    for ( const std::string& revisionUid : revisionUids )
        jawPairs.push_back( DataModel::getJawPairByUid( revisionUid ) );
    return jawPairs;
}

} // namespace

FakeGingivaGeneratorParams fakeGingivaParamsFromConfig( FakeGingivaGeneratorParams params )
{
    params.heuristics.settings = MLHelpers::getConfig<
        FakeGingivaAdditionalProcessing::Settings, "technical.Gingiva.FakeGingivaAdditionalProcessing">();
    params.crowdingDetection =
        MLHelpers::getConfig<DataModel::CrowdingDetectionSettings, "technical.Gingiva.CrowdingDetection">();
    params.crowdingGingiva =
        MLHelpers::getConfig<DataModel::CrowdingGingivaSettings, "technical.Gingiva.CrowdingSlices">();
    if ( !params.marginPivotSoftness )
        params.marginPivotSoftness = MLHelpers::getConfig<float, "technical.Gingiva.marginPivotSoftness">();
    return params;
}

std::shared_ptr<DataModel::FakeGingiva> ensureFakeGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    if ( auto fakeGingiva = DataModel::getFakeGingiva( jawPair, jawType ) )
    {
        // a no-op after the case upgrade, and setGeneratorParams below would otherwise drop a base it missed
        DataModel::takeDeprecatedGingivaBase( jawPair, jawType );
        fakeGingiva->setGeneratorParams( sWithConfiguredTuning( fakeGingiva->getGeneratorParams() ) );
        return fakeGingiva;
    }
    const auto jaw = DataModel::getJaw( jawPair, jawType );
    if ( !jaw )
        return nullptr;
    if ( !DataModel::hasTeeth( jawPair, jawType ) )
    {
        Logs::warn( "Fake gingiva: no teeth in the {} jaw to stand around", toString( jawType ) );
        return nullptr;
    }
    // no event: the gingiva is built later; a base of no width, from a preset without one, is not kept
    const DataModel::GingivaBaseSettings defaultBase = SI::getGingivaBaseOfJaw( jawPair, jawType );
    if ( !jaw->getGingivaBase() && defaultBase.baseWidth > 0.f )
        jaw->setGingivaBase( defaultBase );
    auto fakeGingiva = std::make_shared<DataModel::FakeGingiva>();
    fakeGingiva->setName( "Fake Gingiva" );
    DataModel::addFakeGingiva( jawPair, jawType, fakeGingiva );
    fakeGingiva->setGeneratorParams( fakeGingivaParamsFromConfig( getDefaultFakeGingivaPreset().at( jawType ) ) );
    return fakeGingiva;
}

MR::Expected<DataModel::GingivaResult> buildFakeStageGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const int stage,
    const DentalContainer<MR::Contour3f>& margins, const FakeGingivaGeneratorParams& params,
    const DataModel::ExactToothType toothType, const bool isRealTime )
{
    Logs::trace( "Fake gingiva deformer: {} jaw, stage {}, generating", toString( jawType ), stage );
    const auto teeth = DataModel::getTeethPresented( jawPair, stage, jawType, toothType );
    const auto teethTransforms = DataModel::calcTeethStageOrCurrentTransforms( jawPair, teeth.index(), stage );
    return SI::generateFakeGingivaMesh( jawPair, jawType, margins, params, teeth, teethTransforms, isRealTime );
}

MR::Expected<DataModel::GingivaResult> buildStageGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const DataModel::GingivaType type,
    const int stage, const bool isRealTime, const StageGingivaOptions& options )
{
    switch ( type )
    {
    case DataModel::GingivaType::FakeGingiva:
        return sBuildFakeStageGingiva( jawPair, jawType, stage, options.fakeToothType, options.fakeParams, isRealTime );
    case DataModel::GingivaType::RealGingiva:
        return sBuildRealStageGingiva( jawPair, jawType, stage, options.realPrepared.get() );
    case DataModel::GingivaType::FixedTrimLineGingiva:
        return MR::unexpected( std::string( "A gingiva of a fixed trim line has no stages to build" ) );
    }
    MLHelpers::fatalError( "buildStageGingiva: unknown gingiva type" );
}

void installStageGingivaBuilder(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::GingivaType type, StageGingivaOptions options )
{
    for ( const JawType jawType : DataModel::getJawTypes( jawPair ) )
    {
        std::shared_ptr<DataModel::Gingiva> gingiva;
        if ( type == DataModel::GingivaType::FakeGingiva )
            gingiva = DataModel::getFakeGingiva( jawPair, jawType );
        else if ( type == DataModel::GingivaType::RealGingiva )
            gingiva = DataModel::getRealGingiva( jawPair, jawType );
        if ( gingiva )
            gingiva->setThreadSafeGingivaDeformer( StageGingivaBuilder{ jawPair, type, options } );
    }
}

StageGingivaBuildersForPrintOtp::StageGingivaBuildersForPrintOtp(
    const std::vector<std::shared_ptr<DataModel::JawPair>>& revisions )
{
    if ( !MLHelpers::getConfig<bool, "technical.Plugins.Save.SaveStageGingivaToOtp">() )
        return;
    for ( const auto& jawPair : revisions )
    {
        if ( !jawPair )
            continue;
        const auto realPrepared = std::make_shared<RealGingiva::PreparedDeformers>();
        for ( const JawType jawType : DataModel::getJawTypes( jawPair ) )
        {
            const auto fakeGingiva = DataModel::getFakeGingiva( jawPair, jawType );
            const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType );
            // the preview keeps the model that has a builder: a jaw a plugin serves keeps the plugin's choice
            if ( ( fakeGingiva && fakeGingiva->hasThreadSafeGingivaDeformer() ) ||
                 ( realGingiva && realGingiva->hasThreadSafeGingivaDeformer() ) )
                continue;
            if ( fakeGingiva )
            {
                // the configured tuning on a copy: the case being saved is left as it is
                fakeGingiva->setThreadSafeGingivaDeformer(
                    StageGingivaBuilder{
                        jawPair,
                        DataModel::GingivaType::FakeGingiva,
                        { .fakeParams = sWithConfiguredTuning( fakeGingiva->getGeneratorParams() ) } } );
                installedTo_.push_back( fakeGingiva );
            }
            if ( realGingiva )
            {
                realGingiva->setThreadSafeGingivaDeformer(
                    StageGingivaBuilder{
                        jawPair, DataModel::GingivaType::RealGingiva, { .realPrepared = realPrepared } } );
                installedTo_.push_back( realGingiva );
            }
        }
    }
}

StageGingivaBuildersForPrintOtp::StageGingivaBuildersForPrintOtp( const std::unordered_set<std::string>& revisionUids )
  : StageGingivaBuildersForPrintOtp( sJawPairsByUid( revisionUids ) )
{}

StageGingivaBuildersForPrintOtp::~StageGingivaBuildersForPrintOtp()
{
    for ( const auto& gingiva : installedTo_ )
        gingiva->setThreadSafeGingivaDeformer( {} );
}

MR::Expected<GingivaData> generateFakeGingivaData(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, const std::shared_ptr<DataModel::FakeGingiva>& fakeGingiva,
    const std::optional<ColorGumParams>& colorGumParams, const bool isRunTime )
{
    if ( fakeGingiva->getMargins().empty() )
    {
        const auto allTeeth = DataModel::getTeeth( jawPair, jawType, DataModel::ExactToothType::Any );
        fakeGingiva->setMargins( SI::calculateMargins( allTeeth ) );
    }

    auto maybeGingivaRes = SI::generateFakeGingivaMesh(
        jawPair, jawType, fakeGingiva->getMargins(), fakeGingiva->getGeneratorParams(), teeth, teethTransforms,
        isRunTime );

    if ( !maybeGingivaRes )
    {
        return MR::unexpected(
            fmt::format(
                "generateFakeGingivaMesh failed for jaw: {}, error: {}.", toString( jawType ),
                maybeGingivaRes.error() ) );
    }
    auto [gingivaMesh, gingivaRegions, _] = std::move( *maybeGingivaRes );
    return sMakeGingivaData(
        fakeGingiva, std::move( gingivaMesh ), std::move( gingivaRegions ), jawType, teeth, teethTransforms,
        colorGumParams );
}

MR::Expected<GingivaData> generateRealGingivaData(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, RealGingiva::PreparedDeformers* preparedDeformers,
    const std::optional<ColorGumParams>& colorGumParams, const bool remeshAllowed,
    const DentalContainer<MR::AffineXf3f>* shownTeethTransforms /*= nullptr*/ )
{
    const auto source =
        collectRealGingivaDataSource( jawPair, jawType, teeth, teethTransforms, preparedDeformers, colorGumParams );
    if ( !source )
        return MR::unexpected( source.error() );
    return generateRealGingivaData( *source, remeshAllowed, shownTeethTransforms );
}

MR::Expected<RealGingivaDataSource> collectRealGingivaDataSource(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, RealGingiva::PreparedDeformers* preparedDeformers,
    const std::optional<ColorGumParams>& colorGumParams )
{
    auto realGingiva = DataModel::getRealGingiva( jawPair, jawType );
    if ( !realGingiva || !realGingiva->getZeroStage() )
        return MR::unexpected( fmt::format( "No real gingiva with a zero stage for the {} jaw", toString( jawType ) ) );
    DentalContainer<MR::AffineXf3f> presentedTeethTransforms = teethTransforms & teeth.index();
    auto deformSource =
        RealGingiva::collectDeformSource( jawPair, jawType, presentedTeethTransforms, preparedDeformers );
    if ( !deformSource )
        return MR::unexpected( std::move( deformSource.error() ) );
    auto zeroStage = realGingiva->getZeroStage();
    return RealGingivaDataSource{
        .realGingiva = std::move( realGingiva ),
        .zeroStage = std::move( zeroStage ),
        .teethTransforms = std::move( presentedTeethTransforms ),
        .colorGumParams = colorGumParams,
        .deformSource = std::move( *deformSource ) };
}

MR::Expected<GingivaData> generateRealGingivaData(
    const RealGingivaDataSource& source, const bool remeshAllowed,
    const DentalContainer<MR::AffineXf3f>* shownTeethTransforms /*= nullptr*/ )
{
    auto shownDeform = RealGingiva::deformShownRealGingiva( source.deformSource, remeshAllowed );
    if ( !shownDeform )
        return MR::unexpected( std::move( shownDeform.error() ) );

    GingivaData gingivaData;
    gingivaData.gingiva = source.realGingiva;
    // a topology of its own goes the way the fake gingiva's does, coloured whole
    if ( shownDeform->remeshed )
    {
        gingivaData.mesh = std::make_shared<MR::Mesh>( std::move( shownDeform->remeshed->mesh ) );
        gingivaData.regions = std::move( shownDeform->remeshed->regions );
        if ( source.colorGumParams )
        {
            // SI-4255 hung between the mesh built and the mesh set; this parallel projection is in between
            Logs::trace( "generateRealGingivaData: {} jaw, coloring", toString( source.deformSource.jawType ) );
            gingivaData.uvColorMap = getColorMap(
                gingivaData.mesh->points, gingivaData.mesh->topology.getValidVerts(), source.deformSource.jawType,
                source.deformSource.viewToothMeshes(), source.teethTransforms, source.deformSource.toothMeshes.index(),
                {}, *source.colorGumParams );
            Logs::trace( "generateRealGingivaData: {} jaw, colored", toString( source.deformSource.jawType ) );
        }
        return gingivaData;
    }
    gingivaData.zeroStage = source.zeroStage;
    gingivaData.points = std::move( shownDeform->points );
    gingivaData.remeshPending = shownDeform->remeshPending;
    if ( source.colorGumParams )
        gingivaData.uvColorMap =
            sColorRealGingiva( source, *source.colorGumParams, gingivaData.points, shownTeethTransforms );
    return gingivaData;
}

MR::Expected<GingivaData> generateGingivaData(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, RealGingiva::PreparedDeformers* preparedDeformers,
    const std::optional<ColorGumParams>& colorGumParams, const bool remeshAllowed )
{
    const auto jaw = DataModel::getJaw( jawPair, jawType );
    if ( jaw && jaw->getGingivaType() == DataModel::GingivaType::RealGingiva )
        return generateRealGingivaData(
            jawPair, jawType, teeth, teethTransforms, preparedDeformers, colorGumParams, remeshAllowed );
    const auto fakeGingiva = DataModel::getFakeGingiva( jawPair, jawType );
    if ( !fakeGingiva )
        return MR::unexpected( fmt::format( "No fake gingiva for the {} jaw", toString( jawType ) ) );
    return generateFakeGingivaData( jawPair, jawType, teeth, teethTransforms, fakeGingiva, colorGumParams, true );
}
