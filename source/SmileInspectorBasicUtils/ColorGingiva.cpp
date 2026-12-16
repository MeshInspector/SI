#include "ColorGingiva.h"

#include "DentalMaterials.h"

#include "DataModelUtils/Gingiva.h"

#include "DentalGeometry/ColorizeGum.h"

#include "MRIOExtras/MRPng.h"

namespace
{

// environment map
const std::string ENVIRONMENT_MAP_PATH = "resource/textures/empty_warehouse_01_1k.png";

std::optional<ColorGumParams> colorGumParams;
std::optional<bool> sIsColorizeGingiva;

// a gingiva built below the plugins looks as one of the scene does: registered as this library is loaded, for every
// application that draws the scene
[[maybe_unused]] const bool cGingivaLookSet = ( Gingiva::setLook( &Coloring::setGingivaColorMap ), true );

} // namespace

namespace Coloring
{

ColorGumParams& getColorGumParamsRef()
{
    if ( !colorGumParams )
        resetColorGumParams();
    return *colorGumParams;
}

void resetColorGumParams()
{
    const ColorGumParams params =
        MLHelpers::getConfig<ColorGumParams, "technical.VisualProperties.ColorizeGumParams">();
    colorGumParams = params;
}

std::optional<ColorGumParams> gingivaColoring()
{
    if ( !isColorizeGingiva() )
        return std::nullopt;
    return getColorGumParamsRef();
}

MR::Expected<MR::Image, std::string> getEnvironmentMapImage()
{
    return MR::ImageLoad::fromPng( Utils::Platform::resourceDir() / ENVIRONMENT_MAP_PATH );
}

void colorizeGingiva(
    DataModel::DentalMeshObject& gingiva, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalContainer<MR::AffineXf3f>& transforms,
    const DentalBitset& rangeModified )
{
    if ( !gingiva.meshPtr() )
        return;

    auto uvMap = getColorMap(
        *gingiva.meshPtr(), jawType, teeth, transforms, rangeModified, gingiva.getUVCoords(), getColorGumParamsRef() );

    setGingivaColorMap( gingiva, std::move( uvMap ) );
}

void setGingivaColorMap( DataModel::DentalMeshObject& gingiva, MR::Vector<MR::UVCoord, MR::VertId> colorMap )
{
    if ( colorMap.empty() )
    {
        setGingivaColorDefault( gingiva );
        return;
    }
    gingiva.setUVCoords( std::move( colorMap ) );
    gingiva.setVisualizeProperty( true, MR::MeshVisualizePropertyType::Texture, MR::ViewportMask::all() );

    gingiva.setDentalMaterial( DentalMaterials::getMaterialGingivaColorized() );
    if ( gingiva.getDentalMaterial().useEnvironmentMap )
    {
        if ( !gingiva.getEnvMap() || gingiva.getEnvMap()->pixels.empty() ) // environment map
        {
            const auto image = getEnvironmentMapImage();
            if ( image )
                gingiva.setEnvMap( MR::MeshTexture{ std::move( *image ), MR::FilterType::Linear } );
        }
    }
    else
    {
        gingiva.setEnvMap( {} );
    }

    if ( gingiva.getTexture().pixels.empty() )
    {
        auto image = MR::ImageLoad::fromPng(
            Utils::Platform::resourceDir() / u8"resource/textures" / getColorGumParamsRef().textureName );
        if ( image )
            gingiva.setTextures( { { std::move( *image ), MR::FilterType::Linear } } );
    }
}

void setGingivaColorDefault( DataModel::DentalMeshObject& gingiva )
{
    gingiva.setDentalMaterial( DentalMaterials::getMaterialGingiva() );
    if ( gingiva.getDentalMaterial().useEnvironmentMap )
    {
        if ( !gingiva.getEnvMap() || gingiva.getEnvMap()->pixels.empty() ) // environment map
        {
            const auto image = getEnvironmentMapImage();
            if ( image )
                gingiva.setEnvMap( MR::MeshTexture{ *image, MR::FilterType::Linear } );
        }
    }
    else
    {
        gingiva.setEnvMap( {} );
    }
    gingiva.setFrontColor(
        MLHelpers::getConfig<MR::Color, "technical.VisualProperties.ObjectsColors.Gingiva">(), false );
    gingiva.setVisualizeProperty( false, MR::MeshVisualizePropertyType::Texture, MR::ViewportMask::all() );
    gingiva.setUVCoords( {} );
}

bool isColorizeGingiva()
{
    if ( !sIsColorizeGingiva )
        sIsColorizeGingiva = MLHelpers::getConfig<bool, "technical.VisualProperties.ColorizeGum">();

    return sIsColorizeGingiva.value();
}

void setColorizeGingiva( const std::shared_ptr<DataModel::JawPair>& jawPair, const bool on )
{
    sIsColorizeGingiva = on;
    if ( isColorizeGingiva() )
    {
        colorizeCurrentGingiva( jawPair, JawType::Upper );
        colorizeCurrentGingiva( jawPair, JawType::Lower );
    }
    else
    {
        setCurrentGingivaColorDefault( jawPair, JawType::Upper );
        setCurrentGingivaColorDefault( jawPair, JawType::Lower );
    }
}

void colorizeCurrentGingiva( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    if ( const auto gingiva = DataModel::getGingiva( jawPair, jawType ) )
    {
        const int currentStageIndex = DataModel::getActiveStageIndex();
        DentalContainer<std::shared_ptr<DataModel::Tooth>> teethPresented;
        const auto idsPresented = DataModel::getTeethIdsPresented( jawPair, currentStageIndex, jawType );

        DentalContainer<MR::AffineXf3f> transforms;
        for ( const auto& tooth : DataModel::getTeeth( jawPair, jawType ) )
        {
            if ( idsPresented[tooth.id()] )
            {
                teethPresented[tooth.id()] = *tooth;
                transforms[tooth.id()] = ( *tooth )->xf();
            }
        }
        colorizeGingiva( *gingiva, jawType, teethPresented, transforms, idsPresented );
    }
}

void setCurrentGingivaColorDefault( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    if ( const auto gingiva = DataModel::getGingiva( jawPair, jawType ) )
    {
        setGingivaColorDefault( *gingiva );
    }
}

} // namespace Coloring
