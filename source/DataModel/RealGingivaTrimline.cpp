#include "RealGingivaTrimline.h"

#include "Settings/global_config.h"
#include "Utils/JsonReflections.h"

namespace DataModel
{

InitialTrimlineParams loadInitialTrimlineParams()
{
    return MLHelpers::getConfig<InitialTrimlineParams, "technical.Plugins.RealGingiva.initialTrimline">();
}

Json::Value serializeRealGingivaTrimline( const RealGingivaTrimline& trimline )
{
    Json::Value trimlineRoot;
    trimlineRoot["KeyPoints"] = MLHelpers::JsonReflection::serializeObject( trimline.keyPoints );
    trimlineRoot["Params"] = MLHelpers::JsonReflection::serializeObject( trimline.params );
    return trimlineRoot;
}

std::optional<RealGingivaTrimline> deserializeRealGingivaTrimline( const Json::Value& trimlineRoot )
{
    if ( !trimlineRoot.isObject() || !trimlineRoot["KeyPoints"].isArray() )
        return std::nullopt;
    RealGingivaTrimline trimline;
    MLHelpers::JsonReflection::deserializeObject( trimline.keyPoints, trimlineRoot["KeyPoints"] );
    // so the params gain or lose a field without a new case version
    trimline.params = loadInitialTrimlineParams();
    if ( trimlineRoot.isMember( "Params" ) )
        MLHelpers::JsonReflection::deserializeObject<
            MLHelpers::JsonReflection::Flags::allowMissingItems | MLHelpers::JsonReflection::Flags::allowUnusedItems>(
            trimline.params, trimlineRoot["Params"] );
    return trimline;
}

} // namespace DataModel
