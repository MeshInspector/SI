#pragma once
#include "../exports.h"

#include "WebSettings.h"

#include "Utils/FatalErrors.h"

#include <boost/signals2/connection.hpp>

namespace WebServices
{

namespace LCS
{

// What LCS says of case files on this computer
enum class CaseSyncState
{
    Unknown, // not asked yet, or LCS did not answer
    NoCase, // LCS keeps nothing of case: its files never went through it
    Syncing, // any status but INSYNC: LCS answers for folder only once case is in sync
    InSync,
};

// Name of state, for log and developer label
inline const char* caseSyncStateName( const CaseSyncState state )
{
    switch ( state )
    {
    case CaseSyncState::Unknown:
        return "unknown";
    case CaseSyncState::NoCase:
        return "no case";
    case CaseSyncState::Syncing:
        return "syncing";
    case CaseSyncState::InSync:
        return "in sync";
    }
    MLHelpers::fatalError( "Unknown state of case in LCS" );
}

// What LCS answered when asked for folder of case
struct CaseFolderAnswer
{
    std::filesystem::path folder; // empty when case was found syncing
    bool syncing = false; // case is not in sync: folder was not asked for, LCS would answer only once it is
};

// LCS application talks to: preset of environment, or address user typed
struct Source
{
    std::string presetName; // empty: custom address
    std::string host;
    int port = 0;
};

// Whether LCS may be changed now, as Settings show it: a change waits for CMS to say no case is syncing through LCS
struct ChangeCheck
{
    enum class State
    {
        Idle,
        Checking, // CMS is asked
        Refused, // cases are syncing: change was not made
        Failed, // CMS did not answer: change was not made
    };
    State state = State::Idle;
    std::vector<std::string> syncingCases; // codes, when Refused
};

// Whether application talks to LCS, as Settings shows it
enum class Connection
{
    Off, // turned off, or environment has no LCS
    NotTried, // tokens were not handed over yet: before sign-in
    Connecting, // tokens are being handed over
    Connected,
    NotConnected, // LCS did not take tokens: not there, not answering
};

} // namespace LCS

} // namespace WebServices

#if !defined( EMSCRIPTEN ) && !defined( VIEWER_ONLY )

namespace WebServices
{

struct CMSFile;
struct CMSFileDownloadResult;
struct UploadFileData;
namespace LCS
{

DATAMODELUTILS_API bool isLCSRunning();

// Main thread, once account's configuration is applied: Application::markInitialized calls it. Reads choices of user
// and hands tokens over to LCS in background. Till then LCS is not used
DATAMODELUTILS_API void init();

// LCS presets of environment; empty: no LCS, and no address of user's either
DATAMODELUTILS_API const std::vector<LCSPreset>& presets();
// LCS chosen in Settings, kept in user config per environment; first preset until one is chosen. Empty with no presets
DATAMODELUTILS_API std::optional<Source> currentSource();
// Main thread only, returns at once: saves choice, takes LCS for not running and hands tokens over to new one in
// background. Caller makes sure no case is open
DATAMODELUTILS_API void selectSource( const Source& source );
// Custom address user last connected to, kept while preset is chosen; empty when there was none. Main thread only
DATAMODELUTILS_API Source savedCustomSource();
// Host and port user may type: host not empty, port in 1..65535
DATAMODELUTILS_API bool isValidAddress( const std::string& host, const int port );
// LCS is used: as set in Settings, kept in user config per environment, else WebLCSEnabled. False with no presets
DATAMODELUTILS_API bool isEnabled();
// Main thread only, returns at once: saves choice; turned off, LCS is not used at once, turned on, gets tokens in
// background. Caller makes sure no case is open
DATAMODELUTILS_API void setEnabled( const bool enabled );
// Main thread only
DATAMODELUTILS_API Connection connection();
// Main thread only, returns at once: asks CMS for cases syncing, and calls @p apply - selectSource or setEnabled - only
// if there are none. Not taken while one check is under way
DATAMODELUTILS_API void changeWhenNotSyncing( std::function<void()> apply );
// Main thread only: state of last check
DATAMODELUTILS_API ChangeCheck changeCheck();
// Main thread only, returns at once: hands tokens over to current LCS again, in background. Caller makes sure no case
// is open
DATAMODELUTILS_API void reconnect();

// Url of current source; empty when LCS is turned off or there is none
DATAMODELUTILS_API std::string getLCSUrl();

// State of open case of server by last answer of LCS; Unknown for any other case. Main thread only, and only read:
// service asks LCS by itself, with nobody drawing - when case is opened, when LCS is connected, at once after files
// went through LCS, and by timer till case is in sync: every few seconds while it is syncing, seldom once that lasts
// or while LCS has no case or no answer. onCaseSyncStateChanged tells when state has changed
DATAMODELUTILS_API CaseSyncState caseSyncState( const std::string& codeCMSId );
// @p handler is called on main thread once answer of LCS has changed state caseSyncState returns
DATAMODELUTILS_API boost::signals2::connection onCaseSyncStateChanged( std::function<void()> handler );

// Asks LCS for folder of case on this computer and waits: not on main thread. Folder is copy of case files that LCS
// lays out anew on every call, and only once case is in sync - so state is asked first, and case found syncing is
// answered at once, with no folder. State kept for caseSyncState is asked anew after it
DATAMODELUTILS_API MR::Expected<CaseFolderAnswer> getCaseFolder( const std::string& codeCMSId );
// Folder LCS answered with last time it was asked for this case; empty if it was not
DATAMODELUTILS_API std::filesystem::path lastCaseFolder( const std::string& codeCMSId );

DATAMODELUTILS_API MR::Expected<void> bootstrapToken();

DATAMODELUTILS_API MR::Expected<WebServices::CMSFileDownloadResult> getFile(
    const std::string& codeCMSId, const std::filesystem::path& folder, const std::string& filePathOnServer,
    const MR::ProgressCallback& progressCb = {} );
DATAMODELUTILS_API MR::Expected<std::vector<WebServices::CMSFileDownloadResult>> getFiles(
    const std::string& codeCMSId, const std::filesystem::path& folder,
    const std::vector<std::string>& filePathsOnServer, const MR::ProgressCallback& progressCb = {} );

DATAMODELUTILS_API MR::Expected<CMSFile> saveFile(
    const std::string& codeCMSId, const UploadFileData& fileData, const MR::ProgressCallback& progressCb = {} );
DATAMODELUTILS_API MR::Expected<std::vector<CMSFile>> saveFiles(
    const std::string& codeCMSId, const std::vector<UploadFileData>& fileData,
    const MR::ProgressCallback& progressCb = {} );

} // namespace LCS

} // namespace WebServices

#else

namespace WebServices
{

namespace LCS
{

inline bool isLCSRunning()
{
    return false;
}

inline void init()
{}

inline const std::vector<LCSPreset>& presets()
{
    static const std::vector<LCSPreset> none;
    return none;
}

inline std::optional<Source> currentSource()
{
    return {};
}

inline void selectSource( const Source& )
{}

inline Source savedCustomSource()
{
    return {};
}

inline bool isValidAddress( const std::string&, const int )
{
    return false;
}

inline bool isEnabled()
{
    return false;
}

inline void setEnabled( const bool )
{}

inline Connection connection()
{
    return Connection::Off;
}

inline void changeWhenNotSyncing( std::function<void()> )
{}

inline ChangeCheck changeCheck()
{
    return {};
}

inline void reconnect()
{}

inline std::string getLCSUrl()
{
    return {};
}

inline CaseSyncState caseSyncState( const std::string& )
{
    return CaseSyncState::Unknown;
}

inline boost::signals2::connection onCaseSyncStateChanged( std::function<void()> )
{
    return {};
}

inline MR::Expected<CaseFolderAnswer> getCaseFolder( const std::string& )
{
    return MR::unexpected( "LCS is not implemented in WASM" );
}

inline std::filesystem::path lastCaseFolder( const std::string& )
{
    return {};
}

inline MR::Expected<void> bootstrapToken()
{
    return MR::unexpected( "LCS is not implemented in WASM" );
}

} // namespace LCS

} // namespace WebServices
#endif
