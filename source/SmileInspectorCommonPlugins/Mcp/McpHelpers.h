#pragma once

#ifndef MESHLIB_NO_MCP

#include "DataModel/DentalContainer.h"
#include "DataModel/JawType.h"

#include "MRMesh/MRExpected.h"

#include <nlohmann/json.hpp>

#include <functional>
#include <memory>
#include <optional>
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

// The error a tool that changes the case answers while a dialog of a workflow step is open or running beside it
MR::Expected<void> checkNoStepDialogOpen();

// The error a tool answers when @p what needs the case management service and the application is not signed in
MR::Expected<void> checkSignedIn( const std::string& what );

struct SetupJaws
{
    std::shared_ptr<DataModel::JawPair> jawPair;
    std::vector<JawType> jawTypes;
};

// Setup of argument `revision` (active without it) and jaws of argument `jaw` (both without it), or why not
MR::Expected<SetupJaws> setupJawsFromArguments( const nlohmann::json& args );

// Jaws of argument `jaw`, "upper" or "lower"; both without it
MR::Expected<std::vector<JawType>> jawsFromArguments( const nlohmann::json& args );

// Value at @p toothId, empty where @p container holds none: its const operator[] reads past an empty one
template <typename T>
T valueOrEmpty( const DentalContainer<T>& container, const ToothID toothId )
{
    return container.index()[toothId] ? container[toothId] : T{};
}

// @p requested as an int when it is a whole number from @p minValue to @p maxValue
std::optional<int> wholeNumberInRange( const nlohmann::json& requested, const int minValue, const int maxValue );

// "upper" or "lower", as argument `jaw` takes it
std::string jawName( const JawType jawType );

// @p measure rounded to a thousandth, so float noise does not reach the agent
double rounded( const double measure );

// Runs @p answer on the main thread and returns its json; its error, or a busy main thread, thrown as MRMcp expects
nlohmann::json runOnMainThreadOrThrow( const std::function<MR::Expected<nlohmann::json>()>& answer );

} // namespace McpHelpers

#endif
