#include "DefaultAppearance.h"

#include "ColorTeeth.h"
#include "DentalMaterials.h"

#include "DataModel/CTTooth.h"
#include "DataModel/FakeGingiva.h"
#include "DataModel/Nightguard.h"
#include "DataModel/Pontic.h"
#include "DataModel/SkullBone.h"
#include "DataModel/SkullVoxels.h"
#include "DataModel/StageGingiva.h"
#include "DataModel/StaticGingiva.h"
#include "DataModel/Veneer.h"
#include "DataModel/VeneerMinimumThickness.h"
#include "DataModel/VeneerUnits.h"

#include <string_view>
#include <unordered_map>

namespace Coloring
{

namespace
{

using ApplyDefault = void ( * )( const std::shared_ptr<MR::Object>& );

struct DentalMeshObjectProperties
{
    float pointSize = 5.f;
    MLHELPERS_REFLECTED( ( "PointSize", pointSize ) )
};

// the material of the object's kind; a kind without one of its own is drawn with the default material
const DentalMaterials::DentalMaterial& sMaterialOf( const MR::Object& object )
{
    const std::string_view type = object.typeName();
    if ( type == DataModel::Tooth::TypeName() || type == DataModel::Pontic::TypeName() )
        return DentalMaterials::getMaterialTooth();
    if ( type == DataModel::CTTooth::TypeName() )
        return DentalMaterials::getMaterialCTTooth();
    if ( type == DataModel::StaticGingiva::TypeName() || type == DataModel::StageGingiva::TypeName() ||
         type == DataModel::FakeGingiva::TypeName() )
        return DentalMaterials::getMaterialGingiva();
    return DentalMaterials::getMaterialDentalMeshObjectDefault();
}

void sApplyDentalMeshObject( DataModel::DentalMeshObject& object )
{
    object.setDentalMaterial( sMaterialOf( object ) );
    object.setPointSize(
        MLHelpers::getConfig<DentalMeshObjectProperties, "technical.VisualProperties.DentalMeshObjectProperties">()
            .pointSize );
}

void sSetFrontColor( const std::shared_ptr<MR::Object>& object, const MR::Color& color )
{
    if ( const auto visual = object->asType<MR::VisualObject>() )
        visual->setFrontColor( color, false );
}

MR::Color sProposedToothColor()
{
    return MR::Color(
        MLHelpers::getConfig<MR::Vector4i, "technical.VisualProperties.VeneerPluginProperties.ProposedToothColor">() );
}

void sApplyTooth( const std::shared_ptr<MR::Object>& object )
{
    // a veneer unit is a tooth too, but it is drawn as the proposed tooth
    const auto parent = object->parent();
    if ( parent && std::string_view( parent->typeName() ) == DataModel::VeneerUnits::TypeName() )
        sSetFrontColor( object, sProposedToothColor() );
    else if ( const auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( object ) )
        setColorToothDefault( tooth );
}

const std::unordered_map<std::string_view, ApplyDefault>& sDefaults()
{
    static const std::unordered_map<std::string_view, ApplyDefault> defaults{
        { DataModel::Tooth::TypeName(), sApplyTooth },
        { DataModel::Pontic::TypeName(), sApplyTooth },
        { DataModel::Attachment::TypeName(),
          []( const std::shared_ptr<MR::Object>& object )
          {
              if ( const auto attachment = object->asType<DataModel::Attachment>() )
                  attachment->setFrontColor( attachmentColor( attachment->getVolumeModificationType() ), false );
          } },
        { DataModel::Crown::TypeName(),
          []( const std::shared_ptr<MR::Object>& object )
          {
              sSetFrontColor(
                  object, MLHelpers::getConfig<MR::Color, "technical.VisualProperties.ObjectsColors.Crown">() );
          } },
        { DataModel::CTTooth::TypeName(),
          []( const std::shared_ptr<MR::Object>& object )
          {
              sSetFrontColor(
                  object, MLHelpers::getConfig<MR::Color, "technical.VisualProperties.ObjectsColors.CTTooth">() );
          } },
        { DataModel::GingivaScan::TypeName(),
          []( const std::shared_ptr<MR::Object>& object )
          {
              sSetFrontColor(
                  object,
                  MR::Color(
                      MLHelpers::getConfig<MR::Vector4i, "technical.VisualProperties.ObjectsColors.GingivaScan">() ) );
          } },
        { DataModel::Nightguard::TypeName(),
          []( const std::shared_ptr<MR::Object>& object )
          {
              sSetFrontColor(
                  object, MLHelpers::getConfig<MR::Color, "technical.VisualProperties.ObjectsColors.Nightguard">() );
          } },
        { DataModel::Veneer::TypeName(),
          []( const std::shared_ptr<MR::Object>& object ) { sSetFrontColor( object, sProposedToothColor() ); } },
        { DataModel::VeneerMinimumThickness::TypeName(),
          []( const std::shared_ptr<MR::Object>& object )
          {
              const MR::Color color(
                  MLHelpers::getConfig<
                      MR::Vector4i, "technical.VisualProperties.VeneerPluginProperties.OffsetColor">() );
              if ( const auto visual = object->asType<MR::VisualObject>() )
              {
                  visual->setFrontColor( color, false );
                  visual->setFrontColor( color, true );
              }
          } },
        { DataModel::SkullBone::TypeName(),
          []( const std::shared_ptr<MR::Object>& object )
          {
              sSetFrontColor(
                  object, MLHelpers::getConfig<MR::Color, "technical.VisualProperties.ObjectsColors.Bone">() );
              if ( const auto visual = object->asType<MR::VisualObject>() )
                  visual->setGlobalAlphaForAllViewports( MR::ViewportProperty<uint8_t>( uint8_t( 128 ) ) );
          } },
    };
    return defaults;
}

#ifndef VIEWER_ONLY
// SkullVoxels has no type name of its own, it answers as MR::ObjectVoxels; the viewers have no voxels
void sApplySkullVoxels( DataModel::SkullVoxels& skull )
{
    skull.setFrontColor(
        MLHelpers::getConfig<MR::Color, "technical.VisualProperties.ObjectsColors.SkullVoxels">(), false );
    auto params = skull.getVolumeRenderingParams();
    params.oneColor = MLHelpers::getConfig<
        MR::Color, "technical.VisualProperties.ObjectsColors.SkullVoxelsOneColorVolumetricRendering">();
    skull.setVolumeRenderingParams( params );
}
#endif

} // namespace

MR::Color attachmentColor( const DataModel::Attachment::VolumeModificationType type )
{
    using Type = DataModel::Attachment::VolumeModificationType;
    switch ( type )
    {
    case Type::VOLUME_ADD:
        return MLHelpers::getConfig<MR::Color, "technical.VisualProperties.ObjectsColors.AttachmentAdditive">();
    case Type::VOLUME_SUBTRACT:
        return MLHelpers::getConfig<MR::Color, "technical.VisualProperties.ObjectsColors.AttachmentSubtractive">();
    default:
        return MLHelpers::getConfig<MR::Color, "technical.VisualProperties.ObjectsColors.AttachmentOther">();
    }
}

void applyDefaultAppearance( const std::shared_ptr<MR::Object>& object )
{
    if ( !object )
        return;
#ifndef VIEWER_ONLY
    if ( const auto skull = object->asType<DataModel::SkullVoxels>() )
    {
        sApplySkullVoxels( *skull );
        return;
    }
#endif
    if ( const auto dental = object->asType<DataModel::DentalMeshObject>() )
        sApplyDentalMeshObject( *dental );
    const auto& defaults = sDefaults();
    if ( const auto it = defaults.find( object->typeName() ); it != defaults.end() )
        it->second( object );
}

void applyDefaultAppearanceTree( const std::shared_ptr<MR::Object>& object )
{
    if ( !object )
        return;
    applyDefaultAppearance( object );
    for ( const auto& child : object->children() )
        applyDefaultAppearanceTree( child );
}

void applyDefaultMaterial( const std::shared_ptr<MR::Object>& object )
{
    if ( const auto dental = object ? object->asType<DataModel::DentalMeshObject>() : nullptr )
        sApplyDentalMeshObject( *dental );
}

void applyDefaultMaterialTree( const std::shared_ptr<MR::Object>& object )
{
    if ( !object )
        return;
    applyDefaultMaterial( object );
    for ( const auto& child : object->children() )
        applyDefaultMaterialTree( child );
}

} // namespace Coloring
