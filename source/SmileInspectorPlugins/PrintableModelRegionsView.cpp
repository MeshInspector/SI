#include "PrintableModelRegionsView.h"

#include "DataModel/PrintableModel.h"

#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRSceneRoot.h"

namespace
{

// paint order: a later layer overwrites the faces an earlier one has claimed
enum LayerIndex : size_t
{
    Crowns,
    Interproximal,
    Fillers,
    Bottom,
    Inner,
    Attachments,
    LabelOnGingiva,
    LabelOnTooth,
    FixtureBase,
    FixtureLabels,
    LayerCount
};

// in the order of LayerIndex
std::vector<FaceRegionsView::Layer> makeLayers()
{
    std::vector<FaceRegionsView::Layer> layers{
        { _t( "Crowns" ), { 55, 115, 200, 255 }, MR::Color{ 125, 190, 240, 255 } },
        { _t( "Interproximal" ), { 230, 155, 40, 255 } },
        { _t( "Fillers" ), { 200, 65, 150, 255 } },
        { _t( "Bottom" ), { 105, 105, 105, 255 } },
        { _t( "Inner" ), { 45, 45, 45, 255 } },
        { _t( "Attachments" ), { 55, 180, 90, 255 } },
        { _t( "Label on gingiva" ), { 240, 220, 60, 255 } },
        { _t( "Label on tooth" ), { 250, 150, 90, 255 } },
        { _t( "Fixture base" ), { 150, 90, 205, 255 } },
        { _t( "Fixture labels" ), { 205, 60, 60, 255 } },
    };
    assert( layers.size() == LayerCount );
    return layers;
}

} // namespace

PrintableModelRegionsView::PrintableModelRegionsView() : FaceRegionsView( _t( "Show model regions" ), makeLayers() )
{}

std::vector<std::shared_ptr<DataModel::DentalMeshObject>> PrintableModelRegionsView::collectObjects_() const
{
    const auto models =
        MR::getAllObjectsInTree<DataModel::PrintableModel>( &MR::SceneRoot::get(), MR::ObjectSelectivityType::Any );
    return { models.begin(), models.end() };
}

void PrintableModelRegionsView::paintLayers_( const DataModel::DentalMeshObject& object, LayerPainter& painter )
{
    const auto& model = static_cast<const DataModel::PrintableModel&>( object );
    const DataModel::PrintableModelRegions& regions = model.getRegions();
    for ( const auto crown : regions.crowns )
        painter.paint( Crowns, *crown, crown.id() );
    painter.paint( Interproximal, regions.interproximal );
    painter.paint( Fillers, regions.fillers );
    painter.paint( Bottom, regions.bottom );
    painter.paint( Inner, regions.inner );
    for ( const auto attachment : regions.attachments )
        painter.paint( Attachments, *attachment );
    painter.paint( LabelOnGingiva, regions.labelOnGingiva );
    painter.paint( LabelOnTooth, regions.labelOnTooth );
    painter.paint( FixtureBase, regions.fixtureBase );
    painter.paint( FixtureLabels, regions.fixtureLabels );
}
