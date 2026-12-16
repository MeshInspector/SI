// Desktop only: wasm has no command line to give a task
#ifndef __EMSCRIPTEN__

#include "ConsoleTask.h"

#include "Utils/JsonUtils.h"

#include "MRMesh/MRSerializer.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>

namespace
{

void sAddConfig(
    Json::Value& tree, const Json::Value& config, const std::vector<std::string>* allowedKeys, Json::Value& dropped,
    const std::string& prefix = {} )
{
    for ( const std::string& name : config.getMemberNames() )
    {
        const std::string key = prefix.empty() ? name : prefix + "." + name;
        const bool listed =
            allowedKeys && std::find( allowedKeys->begin(), allowedKeys->end(), key ) != allowedKeys->end();
        if ( config[name].isObject() && !listed )
            sAddConfig( tree, config[name], allowedKeys, dropped, key );
        else if ( allowedKeys && !listed )
            dropped.append( key );
        else
            JsonUtils::getOrAddJsonSubtree( tree, key ) = config[name];
    }
}

} // namespace

namespace ConsoleTask
{

MR::Expected<Reader> Reader::load( const std::filesystem::path& taskPath )
{
    auto task = MR::deserializeJsonValue( taskPath );
    if ( !task )
        return MR::unexpected( "cannot read the task " + PathUtils::pathToString( taskPath ) + ": " + task.error() );
    if ( !task->isObject() )
        return MR::unexpected( std::string( "the task is not a json object" ) );
    Reader reader;
    reader.task_ = std::move( *task );
    reader.folder_ = taskPath.parent_path();
    return reader;
}

void Reader::text( const Json::Value& source, const char* name, std::string& dst )
{
    const Json::Value& v = source[name];
    if ( v.isNull() )
        return;
    if ( !v.isString() )
        fail( std::string( "\"" ) + name + "\": expected a string" );
    else
        dst = v.asString();
}

void Reader::path( const char* name, std::filesystem::path& dst )
{
    std::string value;
    text( name, value );
    if ( value.empty() )
        return;
    const auto p = PathUtils::stringToPath( value );
    dst = isUrl( value ) || p.is_absolute() ? p : folder_ / p;
}

void Reader::flag( const char* name, bool& dst )
{
    const Json::Value& v = task_[name];
    if ( v.isBool() )
        dst = v.asBool();
    else if ( !v.isNull() )
        fail( std::string( "\"" ) + name + "\": expected true or false" );
}

void Reader::flag( const char* name, std::optional<bool>& dst )
{
    if ( task_[name].isNull() )
        return;
    bool value = false;
    flag( name, value );
    dst = value;
}

void Reader::number( const char* name, std::optional<float>& dst )
{
    const Json::Value& v = task_[name];
    if ( v.isNumeric() )
        dst = v.asFloat();
    else if ( !v.isNull() )
        fail( std::string( "\"" ) + name + "\": expected a number" );
}

void Reader::config(
    const Json::Value& source, Json::Value& tree, const std::vector<std::string>* allowedKeys, Json::Value& dropped )
{
    const Json::Value& config = source["config"];
    if ( !config.isNull() && !config.isObject() )
        fail( "\"config\": expected an object" );
    else if ( config.isObject() )
        sAddConfig( tree, config, allowedKeys, dropped );
}

void Reader::fail( std::string error )
{
    if ( error_.empty() )
        error_ = std::move( error );
}

MR::Expected<void> Reader::result() const
{
    if ( !error_.empty() )
        return MR::unexpected( error_ );
    return {};
}

Json::Value unknownMembers( const Json::Value& object, const std::vector<std::string>& known )
{
    Json::Value unknown( Json::arrayValue );
    for ( const std::string& name : object.getMemberNames() )
        if ( std::find( known.begin(), known.end(), name ) == known.end() )
            unknown.append( name );
    return unknown;
}

bool isUrl( const std::string& value )
{
    return value.starts_with( "http://" ) || value.starts_with( "https://" );
}

MR::Expected<WorkflowType> parseStopAfter( const std::string& name )
{
    const auto step = magic_enum::enum_cast<WorkflowType>( name );
    if ( step && *step != WorkflowType::None )
        return *step;
    std::string steps;
    for ( const WorkflowType s : magic_enum::enum_values<WorkflowType>() )
        if ( s != WorkflowType::None )
            steps += ( steps.empty() ? "" : ", " ) + std::string( magic_enum::enum_name( s ) );
    return MR::unexpected( "unknown stop_after step '" + name + "'. Steps: " + steps + "." );
}

void Report::addWarning( const std::string& text )
{
    warning += ( warning.empty() ? "" : "; " ) + text;
}

void Report::write( const bool ok, const std::string& message ) const
{
    if ( statusPath.empty() )
        return;
    Json::Value report( Json::objectValue );
    report["status"] = ok ? "ok" : "error";
    if ( !ok )
        report["error"] = message;
    report["task"] = task;
    report["caseName"] = caseName.empty() ? "Unknown" : caseName;
    if ( !unknownFields.empty() )
        report["unknown_fields"] = unknownFields;
    for ( const std::string& name : fields.getMemberNames() )
        report[name] = fields[name];
    if ( !warning.empty() )
        report["warning"] = warning;
    if ( ok )
        for ( const std::string& name : fieldsOnSuccess.getMemberNames() )
            report[name] = fieldsOnSuccess[name];
    Json::Value files( Json::arrayValue );
    std::error_code ec;
    if ( ok && !outputDirectory.empty() )
        for ( const auto& entry : std::filesystem::directory_iterator( outputDirectory, ec ) )
            if ( entry.is_regular_file( ec ) )
                files.append( PathUtils::pathToString( entry.path().filename() ) );
    report["files"] = files;
    // run that failed before it saved anything has made no folder yet, and report of failure is one caller waits for
    std::filesystem::create_directories( statusPath.parent_path(), ec );
    if ( const auto r = MR::serializeJsonValue( report, statusPath ); !r )
        Logs::error( "Could not write the report {}: {}", PathUtils::pathToString( statusPath ), r.error() );
}

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
