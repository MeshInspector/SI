#include "FaceRegionsView.h"

#include "SIUIElements.h"
#include "UIUtils.h"

#include "DataModelUtils/i18n.h"

namespace
{

constexpr MR::Color cUnclaimedFaceColor{ 205, 205, 205, 255 };

ImVec4 toImVec4( const MR::Color& color )
{
    const MR::Vector4f colorVector( color );
    return { colorVector.x, colorVector.y, colorVector.z, colorVector.w };
}

} // namespace

FaceRegionsView::LayerPainter::LayerPainter( FaceRegionsView& view, const MR::Mesh& mesh )
  : view_( view ), validFaces_( mesh.topology.getValidFaces() ),
    faceColors_( mesh.topology.faceSize(), cUnclaimedFaceColor )
{}

void FaceRegionsView::LayerPainter::paint( const size_t layerIndex, const MR::FaceBitSet& region )
{
    paintInColor_( layerIndex, region, view_.layers_[layerIndex].color );
}

void FaceRegionsView::LayerPainter::paint(
    const size_t layerIndex, const MR::FaceBitSet& region, const ToothID toothId )
{
    const Layer& layer = view_.layers_[layerIndex];
    // the index runs along the arch, so a missing tooth cannot make two neighbours share a shade
    const bool useAlternateShade = view_.alternateToothShades_ && layer.alternateColor && toothId.index() % 2 != 0;
    paintInColor_( layerIndex, region, useAlternateShade ? *layer.alternateColor : layer.color );
}

void FaceRegionsView::LayerPainter::paintInColor_(
    const size_t layerIndex, const MR::FaceBitSet& region, const MR::Color& color )
{
    const MR::FaceBitSet paintableFaces = region & validFaces_;
    // the face count is what tells an empty region from a hidden one, so it is taken for hidden layers too
    view_.layerFaceCounts_[layerIndex] += paintableFaces.count();
    if ( !view_.shownLayers_[layerIndex] )
        return;
    for ( const MR::FaceId f : paintableFaces )
        faceColors_[f] = color;
}

FaceRegionsView::FaceRegionsView( const char* checkboxName, std::vector<Layer> layers )
  : checkboxName_( checkboxName ), layers_( std::move( layers ) ), shownLayers_( layers_.size(), true ),
    layerFaceCounts_( layers_.size(), 0 )
{}

FaceRegionsView::~FaceRegionsView()
{
    reset();
}

void FaceRegionsView::drawUI()
{
    ImGui::PushID( this );
    repaintIfStale();

    bool isEnabled = enabled_;
    if ( SI::UI::checkbox( _tr( checkboxName_ ), &isEnabled ) )
    {
        if ( isEnabled )
            repaint_();
        else
            reset();
    }

    if ( enabled_ )
    {
        bool optionsChanged = drawOptions_();
        if ( hasAlternateShades_() )
            optionsChanged |= SI::UI::checkbox( _tr( "Alternate shades of neighbour teeth" ), &alternateToothShades_ );
        for ( size_t layerIndex = 0; layerIndex < layers_.size(); ++layerIndex )
            drawLayerToggle_( layerIndex );
        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, _tr( "Repaint" ), { ImGuiHelpers::calcItemWidth( 1 ), 0.f },
                 _tr( "Re-read the regions of the models currently in the scene." ) ) )
            optionsChanged = true;
        if ( optionsChanged )
            repaint_();
    }
    ImGui::PopID();
}

void FaceRegionsView::repaintIfStale()
{
    // a rebuild drops the objects or swaps their meshes, and the paint left behind indexes faces that are gone
    if ( enabled_ && isPaintStale_() )
        repaint_();
}

void FaceRegionsView::reset()
{
    for ( PaintedObject& painted : paintedObjects_ )
        restoreObject_( painted );
    paintedObjects_.clear();
    enabled_ = false;
}

bool FaceRegionsView::isPaintStale_() const
{
    if ( isSubclassPaintStale_() )
        return true;
    const auto objects = collectObjects_();
    if ( objects.size() != paintedObjects_.size() )
        return true;
    for ( size_t objectIndex = 0; objectIndex < objects.size(); ++objectIndex )
    {
        if ( objects[objectIndex] != paintedObjects_[objectIndex].object.lock() ||
             isObjectPaintStale_( paintedObjects_[objectIndex] ) )
            return true;
    }
    return false;
}

bool FaceRegionsView::isObjectPaintStale_( const PaintedObject& painted ) const
{
    const auto object = painted.object.lock();
    // the owner may recolour an object on its own, as the gingiva is on every stage
    return !object || object->sharedMesh() != painted.mesh.lock() ||
        object->getColoringType() != MR::ColoringType::FacesColorMap ||
        !object->getVisualizePropertyMask( MR::MeshVisualizePropertyType::Texture ).empty();
}

void FaceRegionsView::repaint_()
{
    reset();
    enabled_ = true;
    std::ranges::fill( layerFaceCounts_, size_t( 0 ) );
    onRepaint_();
    for ( const auto& object : collectObjects_() )
        paintObject_( object );
}

void FaceRegionsView::paintObject_( const std::shared_ptr<DataModel::DentalMeshObject>& object )
{
    PaintedObject painted;
    painted.object = object;
    painted.mesh = object->sharedMesh();
    painted.coloringType = object->getColoringType();
    painted.faceColors = object->getFacesColorMap();
    painted.textureMask = object->getVisualizePropertyMask( MR::MeshVisualizePropertyType::Texture );

    if ( const MR::Mesh* mesh = object->meshPtr() )
    {
        LayerPainter painter( *this, *mesh );
        paintLayers_( *object, painter );
        // serialized state: a case saved while painted keeps it until the object is next recoloured
        object->setFacesColorMap( painter.takeFaceColors() );
        object->setColoringType( MR::ColoringType::FacesColorMap );
        object->setVisualizePropertyMask( MR::MeshVisualizePropertyType::Texture, MR::ViewportMask{} );
    }
    paintedObjects_.push_back( std::move( painted ) );
}

void FaceRegionsView::restoreObject_( PaintedObject& painted )
{
    const auto object = painted.object.lock();
    if ( !object )
        return;
    // a color map kept from another mesh would be indexed by a face numbering that no longer exists
    if ( object->sharedMesh() == painted.mesh.lock() )
        object->setFacesColorMap( std::move( painted.faceColors ) );
    else
        object->setFacesColorMap( {} );
    // what the owner has set since the paint is its own and stays
    if ( object->getColoringType() == MR::ColoringType::FacesColorMap )
        object->setColoringType( painted.coloringType );
    if ( object->getVisualizePropertyMask( MR::MeshVisualizePropertyType::Texture ).empty() &&
         !object->getUVCoords().empty() )
        object->setVisualizePropertyMask( MR::MeshVisualizePropertyType::Texture, painted.textureMask );
}

void FaceRegionsView::drawLayerToggle_( const size_t layerIndex )
{
    const Layer& layer = layers_[layerIndex];
    const float swatchSize = ImGui::GetFrameHeight();
    ImGui::ColorButton(
        fmt::format( "##swatch{}", layerIndex ).c_str(), toImVec4( layer.color ),
        ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, { swatchSize, swatchSize } );
    ImGui::SameLine();

    const std::string label = fmt::format( f_tr( "{} ({} faces)" ), _tr( layer.name ), layerFaceCounts_[layerIndex] ) +
        fmt::format( "##region{}", layerIndex );
    bool isShown = shownLayers_[layerIndex];
    if ( SI::UI::checkbox( label.c_str(), &isShown ) )
    {
        shownLayers_[layerIndex] = isShown;
        repaint_();
    }
}

bool FaceRegionsView::hasAlternateShades_() const
{
    return std::ranges::any_of( layers_, []( const Layer& layer ) { return layer.alternateColor.has_value(); } );
}
