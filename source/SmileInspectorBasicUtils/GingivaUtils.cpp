#include "GingivaUtils.h"

#include "ColorGingiva.h"

#include "DentalGeometry/ColorizeGum.h"
#include "DentalGeometry/GingivaGeneration.h"
#include "DentalGeometry/RealGingiva/GingivaDeformers.h"

#include "DataModelUtils/Threading.h"

#include "DataModel/FakeGingiva.h"
#include "DataModel/RealGingiva.h"

#include "MRViewer/MRCommandLoop.h"

namespace
{

GingivaData sMakeGingivaData(
    std::shared_ptr<DataModel::Gingiva> gingiva, MR::Mesh mesh, DataModel::GingivaRegions regions,
    const JawType jawType, const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, const bool colorize )
{
    GingivaData gingivaData;
    gingivaData.gingiva = std::move( gingiva );
    gingivaData.mesh = std::make_shared<MR::Mesh>( std::move( mesh ) );
    gingivaData.regions = std::move( regions );

    if ( colorize )
    {
        // SI-4255 hung between the mesh built and the mesh set; this parallel projection is in between
        Logs::trace( "makeGingivaData: {} jaw, coloring", toString( jawType ) );
        gingivaData.uvColorMap = getColorMap(
            *gingivaData.mesh, jawType, teeth, teethTransforms, teeth.index(), {}, Coloring::getColorGumParamsRef() );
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
    const RealGingivaDataSource& source, const MR::VertCoords& points,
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
            source.colorGumParams );
    else if ( movedTeeth.empty() )
        uvMap = source.realGingiva->getUVCoords();
    else
        uvMap = getColorMap(
            points, zeroStageVerts, jawType, toothMeshes, source.teethTransforms, movedTeeth,
            source.realGingiva->getUVCoords(), source.colorGumParams, shownTeethTransforms );
    return uvMap;
}

// the zero-stage topology already shown gets only its points, and only if they moved: no new index buffers
void sShowMovedZeroStage(
    DataModel::Gingiva& gingiva, const DataModel::ZeroStageGingiva& zeroStage, MR::VertCoords points )
{
    const MR::Mesh& zeroStageMesh = *zeroStage.meshPtr();
    const MR::Mesh* shownMesh = gingiva.meshPtr();
    if ( shownMesh && shownMesh->topology == zeroStageMesh.topology )
    {
        if ( shownMesh->points != points )
            gingiva.setPoints( std::move( points ) );
    }
    else
    {
        MR::Mesh mesh;
        mesh.topology = zeroStageMesh.topology;
        mesh.points = std::move( points );
        gingiva.setGeometry( std::move( mesh ), zeroStage.getMarkup().exportRegions );
    }
}

} // namespace

MR::Expected<GingivaData> generateFakeGingivaData(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, const std::shared_ptr<DataModel::FakeGingiva>& fakeGingiva,
    const bool colorize, const bool isRunTime )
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
        fakeGingiva, std::move( gingivaMesh ), std::move( gingivaRegions ), jawType, teeth, teethTransforms, colorize );
}

MR::Expected<GingivaData> generateRealGingivaData(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, RealGingiva::PreparedDeformers* preparedDeformers,
    const bool colorize, const bool remeshAllowed,
    const DentalContainer<MR::AffineXf3f>* shownTeethTransforms /*= nullptr*/ )
{
    const auto source = collectRealGingivaDataSource( jawPair, jawType, teeth, teethTransforms, preparedDeformers );
    if ( !source )
        return MR::unexpected( source.error() );
    return generateRealGingivaData( *source, colorize, remeshAllowed, shownTeethTransforms );
}

MR::Expected<RealGingivaDataSource> collectRealGingivaDataSource(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, RealGingiva::PreparedDeformers* preparedDeformers )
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
        .colorGumParams = Coloring::getColorGumParamsRef(),
        .deformSource = std::move( *deformSource ) };
}

MR::Expected<GingivaData> generateRealGingivaData(
    const RealGingivaDataSource& source, const bool colorize, const bool remeshAllowed,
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
        if ( colorize )
        {
            // SI-4255 hung between the mesh built and the mesh set; this parallel projection is in between
            Logs::trace( "generateRealGingivaData: {} jaw, coloring", toString( source.deformSource.jawType ) );
            gingivaData.uvColorMap = getColorMap(
                gingivaData.mesh->points, gingivaData.mesh->topology.getValidVerts(), source.deformSource.jawType,
                source.deformSource.viewToothMeshes(), source.teethTransforms, source.deformSource.toothMeshes.index(),
                {}, source.colorGumParams );
            Logs::trace( "generateRealGingivaData: {} jaw, colored", toString( source.deformSource.jawType ) );
        }
        return gingivaData;
    }
    gingivaData.zeroStage = source.zeroStage;
    gingivaData.points = std::move( shownDeform->points );
    gingivaData.remeshPending = shownDeform->remeshPending;
    if ( colorize )
        gingivaData.uvColorMap = sColorRealGingiva( source, gingivaData.points, shownTeethTransforms );
    return gingivaData;
}

MR::Expected<GingivaData> generateGingivaData(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, RealGingiva::PreparedDeformers* preparedDeformers,
    const bool colorize, const bool remeshAllowed )
{
    const auto jaw = DataModel::getJaw( jawPair, jawType );
    if ( jaw && jaw->getGingivaType() == DataModel::GingivaType::RealGingiva )
        return generateRealGingivaData(
            jawPair, jawType, teeth, teethTransforms, preparedDeformers, colorize, remeshAllowed );
    const auto fakeGingiva = DataModel::getFakeGingiva( jawPair, jawType );
    if ( !fakeGingiva )
        return MR::unexpected( fmt::format( "No fake gingiva for the {} jaw", toString( jawType ) ) );
    return generateFakeGingivaData( jawPair, jawType, teeth, teethTransforms, fakeGingiva, colorize, true );
}

void flushGingivaData( GingivaData& gingivaData )
{
    if ( !gingivaData.gingiva || ( !gingivaData.mesh && !gingivaData.zeroStage ) )
        return;

    if ( gingivaData.mesh )
        gingivaData.gingiva->setGeometry( std::move( *gingivaData.mesh ), gingivaData.regions );
    else
        sShowMovedZeroStage( *gingivaData.gingiva, *gingivaData.zeroStage, std::move( gingivaData.points ) );

    if ( !gingivaData.uvColorMap.empty() )
        Coloring::setGingivaColorMap( *gingivaData.gingiva, std::move( gingivaData.uvColorMap ) );
    else
        Coloring::setGingivaColorDefault( *gingivaData.gingiva );
}

void flushGingivaData( std::vector<GingivaData>& gingivaDatas )
{
    for ( GingivaData& gingivaData : gingivaDatas )
        flushGingivaData( gingivaData );
}

void flushGingivaDataOnMainThread( std::vector<GingivaData> gingivaDatas )
{
    if ( Threading::isMainThread() )
        flushGingivaData( gingivaDatas );
    else if ( !gingivaDatas.empty() )
    {
        const auto sharedGingivaDatas = std::make_shared<std::vector<GingivaData>>( std::move( gingivaDatas ) );
        MR::CommandLoop::appendCommand( [sharedGingivaDatas]() { flushGingivaData( *sharedGingivaDatas ); } );
    }
}

MR::Expected<void> generateFakeGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, const std::shared_ptr<DataModel::FakeGingiva>& fakeGingiva,
    const bool colorize, const bool isRunTime )
{
    auto res = generateFakeGingivaData( jawPair, jawType, teeth, teethTransforms, fakeGingiva, colorize, isRunTime );
    if ( !res )
        return MR::unexpected( res.error() );

    std::vector<GingivaData> gingivaDatas;
    gingivaDatas.push_back( std::move( *res ) );
    flushGingivaDataOnMainThread( std::move( gingivaDatas ) );
    return {};
}

DentalBitset collectTeethGingivaFollows(
    const Event& event, const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::ExactToothType toothType )
{
    DentalBitset changedTeeth;
    switch ( event.type() )
    {
    case Event::Type::TeethXfChanged:
    case Event::Type::PonticsXfChanged:
    case Event::Type::TeethMeshChanged:
    case Event::Type::TeethCrownChanged:
        if ( const auto eventData = reinterpret_cast<EventDataTeethChanged*>( event.data() ) )
            changedTeeth = eventData->toothIds;
        break;
    case Event::Type::StageChanged:
        if ( const auto eventData = reinterpret_cast<EventDataStageChanged*>( event.data() ) )
            changedTeeth = DataModel::getChangedPresentedStatusTeethIds(
                jawPair, DataModel::getActiveStageIndex(), *eventData, toothType );
        break;
    case Event::Type::TeethStatusChanged:
        if ( const auto eventData = reinterpret_cast<EventDataTeethStatusChanged*>( event.data() ) )
            changedTeeth =
                DataModel::getChangedPresentedStatusTeethIds( jawPair, DataModel::getActiveStageIndex(), *eventData );
        break;
    default:
        break;
    }
    return changedTeeth;
}
