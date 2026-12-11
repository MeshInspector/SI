#pragma once
#include "exports.h"

#include <boost/signals2/connection.hpp>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace CaseManagement
{

// What an application is told to open and do: the page query in wasm, argv on the desktop. A key is spelled
// the same in both, and a setup is a revision here, as the CMS and the file of a case call it
struct OpenCaseRequest
{
    std::string caseCode; // "caseCode", argv "-caseCode" ("-caseId")
    std::string revisionUid; // "revisionUid": the revision to open the case on
    std::string createRevisionFromUid; // "createRevisionFromUid": clone that revision and open the clone
    std::string newRevisionName; // "newRevisionName": what the clone is called; generated when empty
    std::vector<std::string> allowedRevisionUids; // "allowedRevisionUids", comma-separated: what a doctor may see
    std::string publicToken; // "ref", argv "-token": the token a patient viewer opens a shared case with
    bool devMode = false; // "devmode=1": no argv key, the desktop has its own way in
    // the desktop's link that brought the request into a running instance, whole: a window of its own starts with it
    std::string deepLink;
};

// Reads the query of the page the application was opened with, with or without the leading '?'. A key it does
// not know is logged and skipped, so a newer portal does not break an older application
DATAMODELUTILS_API OpenCaseRequest parseOpenCaseQuery( const std::string_view query );
// The same request as the command line carries it, keys as flags or a deep link "-url smileinspector://case?…".
// Keys it does not know are left to the other parsers
DATAMODELUTILS_API OpenCaseRequest parseOpenCaseArgs( int argc, char** argv );
// What the application was asked to open - argv, the page query, a deep link - kept below the plugins, so any
// application finds it: the one that opens cases takes caseCode, the rest serves the case being opened and lives
// until it closes (CaseClosed clears it). Any thread may set it; the deep link listener does it from its own
DATAMODELUTILS_API void setOpenCaseRequest( OpenCaseRequest request );
DATAMODELUTILS_API OpenCaseRequest getOpenCaseRequest();
// Changes the request in place, under the same lock
DATAMODELUTILS_API void updateOpenCaseRequest( const std::function<void( OpenCaseRequest& )>& update );
DATAMODELUTILS_API void clearOpenCaseRequest();
// @p handler is called whenever the request is set, changed or cleared - on the thread that did it, past the lock, so
// it may read the request back. A signal of its own, not DataModel's: a deep link sets it from a thread of its own and
// argv before the configuration is read, which the listeners of DataModel are not ready for
DATAMODELUTILS_API boost::signals2::connection onOpenCaseRequestChanged( std::function<void()> handler );
// A case is asked for and nobody has taken it yet
DATAMODELUTILS_API bool hasCaseToOpen();
// The request lets this revision be seen: its whitelist is empty or names it
DATAMODELUTILS_API bool isRevisionAllowed( const std::string& uid );

// A command-line flag that carries a part of the request ("-url", "-caseCode", …): a window started for another
// link leaves it out of the arguments it takes over
DATAMODELUTILS_API bool isOpenCaseArg( const std::string_view flag );

// What a deep link asks for, its host: "smileinspector://case?…" is "case", sign-in "smileinspector:///?…" is ""
DATAMODELUTILS_API std::string deepLinkAction( const std::string_view url );
// The request a case link carries, read as the page query is; none for a link of another kind or one without a query
DATAMODELUTILS_API std::optional<OpenCaseRequest> parseOpenCaseLink( const std::string_view url );

} // namespace CaseManagement
