#include "RealGingivaParams.h"

#include "Settings/global_config.h"

namespace DataModel
{

ZeroStageParams loadZeroStageParams()
{
    return MLHelpers::getConfig<ZeroStageParams, "technical.Plugins.RealGingiva.zeroStage">();
}

DeformerParams loadDeformerParams()
{
    return MLHelpers::getConfig<DeformerParams, "technical.Plugins.RealGingiva.deformation.tuning">();
}

} // namespace DataModel
