#pragma once

namespace RemoteUtils
{

constexpr const char* ProcessorTagName = "Processor";

Json::Value errorJson( const char* message = nullptr, const int status = 404 );
Json::Value errorJson( const std::string& message, const int status = 404 );
Json::Value okJson();

} // namespace RemoteUtils
