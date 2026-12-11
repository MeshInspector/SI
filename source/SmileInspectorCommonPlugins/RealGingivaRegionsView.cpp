#include "RealGingivaRegionsView.h"

#include "RealGingivaDeformPlugin.h"
#include "SIUIElements.h"

#include "DentalGeometry/RealGingiva/CrownPatches.h"
#include "DentalGeometry/RealGingiva/ToothSockets.h"

#include "DataModelUtils/i18n.h"

#include "DataModel/RealGingiva.h"
#include "DataModel/ToothStagesUtils.h"

namespace
{

// paint order: a later layer overwrites the faces an earlier one has claimed
enum LayerIndex : size_t
{
    Wall,
    Bottom,
    Interproximal,
    Crown,
    Collar,
    UnderTooth,
    ExtractionSite,
    LayerCount
};

// in the order of LayerIndex
std::vector<FaceRegionsView::Layer> makeLayers()
{
    std::vector<FaceRegionsView::Layer> layers{
        { _t( "Wall" ), { 150, 90, 205, 255 } },
        { _t( "Bottom" ), { 105, 105, 105, 255 } },
        { _t( "Interproximal" ), { 230, 155, 40, 255 } },
        { _t( "Crown" ), { 240, 220, 60, 255 } },
        { _t( "Deformable collar" ), { 55, 180, 90, 255 } },
        { _t( "Under the crown" ), { 55, 115, 200, 255 }, MR::Color{ 125, 190, 240, 255 } },
        { _t( "Extraction site" ), { 205, 60, 60, 255 }, MR::Color{ 245, 140, 140, 255 } },
    };
    assert( layers.size() == LayerCount );
    return layers;
}

RealGingiva::DeformerParams sCurrentDeformerParams()
{
    return RealGingivaDeformPlugin::instance() ? RealGingivaDeformPlugin::instance()->getDeformerParams()
                                               : RealGingiva::loadDeformerParams();
}

// a remesh deletes faces and appends its own, so every face of the zero stage it kept has the id and corners it had
bool keepsZeroStageFaces( const MR::MeshTopology& zeroStageTopology, const MR::MeshTopology& shownTopology )
{
    if ( shownTopology.faceSize() < zeroStageTopology.faceSize() ||
         shownTopology.vertSize() < zeroStageTopology.vertSize() )
        return false;
    bool keeps = true;
    for ( const MR::FaceId f : zeroStageTopology.getValidFaces() )
    {
        if ( shownTopology.hasFace( f ) && shownTopology.getTriVerts( f ) != zeroStageTopology.getTriVerts( f ) )
        {
            keeps = false;
            break;
        }
    }
    return keeps;
}

} // namespace

RealGingivaRegionsView::RealGingivaRegionsView() : FaceRegionsView( _t( "Show gingiva regions" ), makeLayers() )
{}

std::vector<std::shared_ptr<DataModel::DentalMeshObject>> RealGingivaRegionsView::collectObjects_() const
{
    std::vector<std::shared_ptr<DataModel::DentalMeshObject>> realGingivas;
    const auto& jawPair = DataModel::getActiveJawPair();
    for ( const JawType jawType :
          DataModel::getJawTypesWithGingivaType( jawPair, DataModel::GingivaType::RealGingiva ) )
    {
        if ( auto realGingiva = DataModel::getRealGingiva( jawPair, jawType ); realGingiva && realGingiva->meshPtr() )
            realGingivas.push_back( std::move( realGingiva ) );
    }
    return realGingivas;
}

void RealGingivaRegionsView::paintLayers_( const DataModel::DentalMeshObject& object, LayerPainter& painter )
{
    const auto& realGingiva = static_cast<const DataModel::RealGingiva&>( object );
    const DataModel::GingivaRegions& regions = realGingiva.getRegions();
    painter.paint( Wall, regions.wall );
    painter.paint( Bottom, regions.bottom );
    painter.paint( Interproximal, regions.interproximal );
    painter.paint( Crown, regions.crown );

    const auto zeroStage = realGingiva.getZeroStage();
    if ( !zeroStage || !zeroStage->meshPtr() )
        return;
    const MR::MeshTopology& zeroStageTopology = zeroStage->meshPtr()->topology;
    const MR::MeshTopology& shownTopology = realGingiva.meshPtr()->topology;
    if ( shownTopology.faceSize() != zeroStageTopology.faceSize() )
        remeshedGingivaPainted_ = true;
    if ( keepsZeroStageFaces( zeroStageTopology, shownTopology ) )
        paintMarkupLayers_( realGingiva, painter );
}

void RealGingivaRegionsView::paintMarkupLayers_( const DataModel::RealGingiva& realGingiva, LayerPainter& painter )
{
    const DataModel::ZeroStageGingiva& zeroStage = *realGingiva.getZeroStage();
    const DataModel::RealGingivaMarkup& markup = zeroStage.getMarkup();
    painter.paint( Collar, markup.deformable - RealGingiva::unionOfPatches( markup.underTooth ) );
    for ( const auto patch : markup.underTooth )
        painter.paint( UnderTooth, *patch, patch.id() );

    const RealGingiva::DeformerParams& params = realGingiva.getDeformerParams();
    if ( missingTeethSocketsOnly_ && !params.sockets.enabled )
        return;
    DentalBitset presentedTeeth;
    if ( missingTeethSocketsOnly_ )
    {
        const auto jawType = findJawType_( realGingiva );
        if ( !jawType )
            return;
        presentedTeeth =
            DataModel::getTeethPresented(
                DataModel::getActiveJawPair(), paintedStageIndex_, *jawType, DataModel::ExactToothType::Any )
                .index();
    }
    for ( const auto socket : findSmoothedSockets_( zeroStage, params ) )
    {
        if ( !presentedTeeth[socket.id()] )
            painter.paint( ExtractionSite, *socket, socket.id() );
    }
}

const DentalContainer<MR::FaceBitSet>& RealGingivaRegionsView::findSmoothedSockets_(
    const DataModel::ZeroStageGingiva& zeroStage, const RealGingiva::DeformerParams& params )
{
    const DataModel::RealGingivaMarkup& markup = zeroStage.getMarkup();
    const float wallReach = params.sockets.smoothCutLine ? params.sockets.wallReach : 0.f;
    const auto zeroStageMesh = zeroStage.sharedMesh();
    std::erase_if( wallSockets_, []( const WallSockets& cached ) { return cached.zeroStageMesh.expired(); } );
    auto cached = std::ranges::find_if(
        wallSockets_, [&]( const WallSockets& candidate )
        { return candidate.zeroStageMesh.lock() == zeroStageMesh && candidate.wallReach == wallReach; } );
    if ( cached == wallSockets_.end() )
    {
        wallSockets_.push_back(
            { zeroStageMesh, wallReach,
              RealGingiva::extendSocketsOntoWall(
                  *zeroStageMesh, RealGingiva::findToothSockets( *zeroStageMesh, markup ), markup.exportRegions.wall,
                  wallReach ) } );
        cached = std::prev( wallSockets_.end() );
    }
    return cached->sockets;
}

bool RealGingivaRegionsView::drawOptions_()
{
    const bool changed = SI::UI::checkbox( _tr( "Extraction sites of missing teeth only" ), &missingTeethSocketsOnly_ );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Show the extraction site of a tooth only on the stages it is missing from, where it is smoothed. Off: "
             "the site of every tooth, over its patch and its share of the collar." ) );
    if ( remeshedGingivaPainted_ )
        MR::UI::transparentTextWrapped(
            _tr( "The shown gingiva is remeshed: the faces it filled anew are painted by its export regions alone. For "
                 "the zero stage's regions on every face, set Under the crowns to Moved with the teeth and turn off "
                 "Refill stretched faces and Fix self-intersections." ) );
    return changed;
}

bool RealGingivaRegionsView::isSubclassPaintStale_() const
{
    return ( missingTeethSocketsOnly_ && paintedStageIndex_ != DataModel::getActiveStageIndex() ) ||
        paintedSocketTuning_ != SocketTuning::from( sCurrentDeformerParams() );
}

void RealGingivaRegionsView::onRepaint_()
{
    paintedStageIndex_ = DataModel::getActiveStageIndex();
    paintedSocketTuning_ = SocketTuning::from( sCurrentDeformerParams() );
    remeshedGingivaPainted_ = false;
}

RealGingivaRegionsView::SocketTuning RealGingivaRegionsView::SocketTuning::from(
    const RealGingiva::DeformerParams& params )
{
    return {
        .smoothSockets = params.sockets.enabled,
        .smoothSocketCutLine = params.sockets.smoothCutLine,
        .socketWallReach = params.sockets.wallReach };
}

std::optional<JawType> RealGingivaRegionsView::findJawType_( const DataModel::DentalMeshObject& object ) const
{
    std::optional<JawType> foundJawType;
    const auto& jawPair = DataModel::getActiveJawPair();
    for ( const JawType jawType : DataModel::getJawTypes( jawPair ) )
    {
        if ( DataModel::getRealGingiva( jawPair, jawType ).get() == &object )
            foundJawType = jawType;
    }
    return foundJawType;
}
