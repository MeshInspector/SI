#pragma once

#ifndef MESHLIB_NO_MCP

#include "DataModel/JawType.h"

#include "MRMesh/MRExpected.h"

#include <nlohmann/json.hpp>

#include <functional>
#include <memory>
#include <vector>

namespace DataModel
{
class JawPair;
}

// What the tools of Mcp/ share; called on the main thread but runOnMainThreadOrThrow
namespace McpHelpers
{

// The error a tool answers when no case is open
MR::Expected<void> checkCaseOpen();

// Setup named by argument `revision`, its index as case_getInfo lists them; the active one without it
MR::Expected<std::shared_ptr<DataModel::JawPair>> revisionFromArguments( const nlohmann::json& args );

// Jaws named by argument `jaw`, "upper" or "lower"; both without it
MR::Expected<std::vector<JawType>> jawsFromArguments( const nlohmann::json& args );

// "upper" or "lower", as argument `jaw` takes it
std::string jawName( const JawType jawType );

// @p measure rounded to a thousandth, so float noise does not reach the agent
double rounded( const double measure );

// Runs @p answer on the main thread and returns its json; its error, or a busy main thread, thrown as MRMcp expects
nlohmann::json runOnMainThreadOrThrow( const std::function<MR::Expected<nlohmann::json>()>& answer );

} // namespace McpHelpers

#endif
