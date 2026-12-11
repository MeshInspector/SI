#include "ColorTeeth.h"

#include "ColorGingiva.h"
#include "DentalMaterials.h"

namespace
{

MR::Color sStatusColor( const std::map<ToothChartStatus, MR::Color>& colors, const ToothChartStatus status )
{
    const auto it = colors.find( status );
    return it == colors.end() ? MR::Color::white() : it->second;
}

} // namespace

namespace Coloring
{

MR::Color colorStatus( const ToothChartStatus status )
{
    return sStatusColor(
        MLHelpers::getConfig<std::map<ToothChartStatus, MR::Color>, "technical.ToothChartColors">(), status );
}

MR::Color colorStatusTooth( const ToothChartStatus status )
{
    return sStatusColor(
        MLHelpers::getConfig<std::map<ToothChartStatus, MR::Color>, "technical.ToothColors">(), status );
}

MR::Color colorPontic()
{
    return MLHelpers::getConfig<MR::Color, "technical.VisualProperties.ObjectsColors.Pontic">();
}

MR::Color getColorToothDefault( const std::shared_ptr<DataModel::Tooth>& tooth )
{
    if ( tooth->getToothID().isPontic() )
        return colorPontic();

    return colorStatusTooth( DataModel::getToothStatus( tooth ) );
}

void setColorToothDefault( const std::shared_ptr<DataModel::Tooth>& tooth )
{
    tooth->setDentalMaterial( DentalMaterials::getMaterialTooth() );
    if ( tooth->getDentalMaterial().useEnvironmentMap )
    {
        if ( !tooth->getEnvMap() || tooth->getEnvMap()->pixels.empty() ) // environment map
        {
            auto image = getEnvironmentMapImage();
            if ( image )
                tooth->setEnvMap( MR::MeshTexture{ std::move( *image ), MR::FilterType::Linear } );
        }
    }
    else
    {
        tooth->setEnvMap( {} );
    }
    tooth->setFrontColor( getColorToothDefault( tooth ), false );
}

void setTeethColorDefault( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    for ( const std::shared_ptr<DataModel::Tooth>& tooth :
          DataModel::getTeeth( jawPair, JawType::Unknown, DataModel::ExactToothType::Any ) )
    {
        Coloring::setColorToothDefault( tooth );
    }
}

} // namespace Coloring
