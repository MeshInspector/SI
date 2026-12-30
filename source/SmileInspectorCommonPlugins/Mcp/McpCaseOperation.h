#pragma once

#ifndef MESHLIB_NO_MCP

#include "MRMesh/MRExpected.h"

#include <nlohmann/json.hpp>

#include <functional>
#include <string>

namespace ConsoleTask
{
class CaseSession;
}

// Long operations of tools on the case and the case session they share; main thread but run
namespace McpCaseOperation
{

// Called once on the main thread with what the operation came to
using Finish = std::function<void( MR::Expected<nlohmann::json> )>;
// Main thread: starts the operation, which calls its finish once; error - refused, nothing started
using Start = std::function<MR::Expected<void>( Finish finish )>;

// Tool thread: @p start on main thread, its result if it comes within 20 s, else `busy`; refused while another runs
nlohmann::json run( const std::string& toolId, const Start& start );

// Session of the case case_open opened; null for a case opened otherwise, or none
ConsoleTask::CaseSession* session();
// New session for case about to open, under @p progressTitle dialogs; it goes when its case closes
ConsoleTask::CaseSession& startSession( const char* progressTitle );
// Session that did not open its case let go, its lock given back
void dropSession();
// Title of dialogs of session's next steps
void setProgressTitle( const char* progressTitle );
// @p work on the thread of a progress dialog titled @p progressTitle, then @p onMainThread; a throw fails the operation
void runUnderProgress( const char* progressTitle, std::function<void()> work, std::function<void()> onMainThread );

// Whether case_save saved the open case since it opened or a tool changed it
bool savedByAgent();
void setSavedByAgent( const bool saved );

// Last operation of run: `tool`, `state` running / succeeded / failed, `error`; null before any
nlohmann::json lastOperation();

} // namespace McpCaseOperation

#endif
