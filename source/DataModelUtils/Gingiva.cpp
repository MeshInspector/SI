#include "Gingiva.h"

#include "MainThread.h"
#include "Threading.h"

#include "DataModel/FakeGingiva.h"
#include "DataModel/RealGingiva.h"
#include "DataModel/ToothStagesUtils.h"

#include "Utils/FatalErrors.h"

namespace
{

// what setLook registered; empty where no application draws the scene. Made on first use: a setLook run while
// another file is being initialized is not undone by this one initialized after it (SI-3884)
Gingiva::Look& sLook()
{
    static Gingiva::Look look;
    return look;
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

namespace Gingiva
{

void setLook( Look look )
{
    sLook() = std::move( look );
}

MR::Expected<GingivaData> generate(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const DataModel::GingivaType type,
    const DataModel::ExactToothType toothType, const std::optional<ColorGumParams>& colorGumParams )
{
    // traced per step: SI-4255 hung somewhere between one jaw's mesh and the next one's, and the generation itself
    // logs nothing until the margin ranges are in
    Logs::trace( "Gingiva::generate: {} jaw, collecting teeth", toString( jawType ) );
    const int stageIndex = DataModel::getActiveStageIndex();
    const auto teeth = DataModel::getTeethPresented( jawPair, stageIndex, jawType, toothType );
    const auto teethTransforms = DataModel::calcTeethStageOrCurrentTransforms( jawPair, teeth.index(), std::nullopt );
    Logs::trace( "Gingiva::generate: {} jaw, stage {}, generating", toString( jawType ), stageIndex );
    switch ( type )
    {
    case DataModel::GingivaType::FakeGingiva:
        {
            const auto fakeGingiva = DataModel::getFakeGingiva( jawPair, jawType );
            if ( !fakeGingiva )
                return MR::unexpected( fmt::format( "No fake gingiva for the {} jaw", toString( jawType ) ) );
            return generateFakeGingivaData(
                jawPair, jawType, teeth, teethTransforms, fakeGingiva, colorGumParams, true );
        }
    case DataModel::GingivaType::RealGingiva:
        return generateRealGingivaData(
            jawPair, jawType, teeth, teethTransforms, nullptr, colorGumParams, /*remeshAllowed=*/true );
    case DataModel::GingivaType::FixedTrimLineGingiva:
        return MR::unexpected( std::string( "A gingiva of a fixed trim line is not generated" ) );
    }
    MLHelpers::fatalError( "Gingiva::generate: unknown gingiva type" );
}

void apply( GingivaData& gingivaData )
{
    if ( !gingivaData.gingiva || ( !gingivaData.mesh && !gingivaData.zeroStage ) )
        return;

    if ( gingivaData.mesh )
        gingivaData.gingiva->setGeometry( std::move( *gingivaData.mesh ), gingivaData.regions );
    else
        sShowMovedZeroStage( *gingivaData.gingiva, *gingivaData.zeroStage, std::move( gingivaData.points ) );

    if ( const auto& look = sLook() )
        look( *gingivaData.gingiva, std::move( gingivaData.uvColorMap ) );
    else if ( !gingivaData.uvColorMap.empty() )
        gingivaData.gingiva->setUVCoords( std::move( gingivaData.uvColorMap ) );
}

void apply( std::vector<GingivaData>& gingivaDatas )
{
    for ( GingivaData& gingivaData : gingivaDatas )
        apply( gingivaData );
}

void applyOnMainThread( std::vector<GingivaData> gingivaDatas, const Threading::MainThread& mainThread )
{
    if ( Threading::isMainThread() )
        apply( gingivaDatas );
    else if ( !gingivaDatas.empty() )
    {
        const auto sharedGingivaDatas = std::make_shared<std::vector<GingivaData>>( std::move( gingivaDatas ) );
        mainThread.post( [sharedGingivaDatas]() { apply( *sharedGingivaDatas ); } );
    }
}

} // namespace Gingiva
