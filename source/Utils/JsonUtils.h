#pragma once
#include "exports.h"

#include <json/value.h>

namespace JsonUtils
{

UTILS_API bool isVector2( const Json::Value& v );
UTILS_API bool isVector3( const Json::Value& v );

// return json by key. key may be composite via dots for examle "test.object.value"
UTILS_API const Json::Value& getJsonSubtree( const Json::Value& tree, const std::string& key );
UTILS_API Json::Value& getOrAddJsonSubtree( Json::Value& tree, const std::string& key );
UTILS_API Json::Value parseString( const std::string& jsonString );

} // namespace JsonUtils
