#include "JsonUtils.h"

#include "Logs.h"

#include <json/json.h>

namespace JsonUtils
{

bool isVector2( const Json::Value& v )
{
    return v.isArray() && ( v.size() == 2 ) && v[0].isNumeric() && v[1].isNumeric();
}

bool isVector3( const Json::Value& v )
{
    return v.isArray() && ( v.size() == 3 ) && v[0].isNumeric() && v[1].isNumeric() && v[2].isNumeric();
}

const Json::Value& getJsonSubtree( const Json::Value& tree, const std::string& key )
{
    const Json::Value* value = &tree;
    std::istringstream stream( key );
    std::string word;
    while ( std::getline( stream, word, '.' ) )
    {
        value = &( *value )[word];
    }
    return *value;
}

Json::Value& getOrAddJsonSubtree( Json::Value& tree, const std::string& key )
{
    Json::Value* value = &tree;
    std::istringstream stream( key );
    std::string word;
    while ( std::getline( stream, word, '.' ) )
    {
        value = &( *value )[word];
    }
    return *value;
}

Json::Value parseString( const std::string& jsonString )
{
    Json::Value jsonData;
    std::string errors;

    Json::CharReaderBuilder readerBuilder;
    std::unique_ptr<Json::CharReader> reader( readerBuilder.newCharReader() );

    if ( reader->parse( jsonString.c_str(), jsonString.c_str() + jsonString.length(), &jsonData, &errors ) )
    {
        Logs::error( "Failed to parse json from string; error: {}, string: {}", errors, jsonString );
    }

    return jsonData;
}

} // namespace JsonUtils
