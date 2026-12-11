#include "SkullVoxels.h"

DataModel::SkullVoxels::SkullVoxels()
{
    setName( "Skull" );

    // Make nicer default rendering (when volume rendering is on); its colour comes from BasicUtils
    MR::ObjectVoxels::VolumeRenderingParams volumeRenderingParams = this->getVolumeRenderingParams();
    volumeRenderingParams.shadingType = MR::ObjectVoxels::VolumeRenderingParams::ShadingType::ValueGradient;
    volumeRenderingParams.lutType = MR::ObjectVoxels::VolumeRenderingParams::LutType::OneColor;
    this->setVolumeRenderingParams( volumeRenderingParams );
}
