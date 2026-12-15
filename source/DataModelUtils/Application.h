#pragma once
#include "exports.h"

#include "Utils/CaseType.h"

#include <filesystem>
#include <functional>
#include <string>

namespace Threading
{
class MainThread;
} // namespace Threading

// Which of our applications is running, and the folders it scratches in. It lives here rather than in
// Utils, which is a general purpose library with no business knowing that a product called OraCAD
// exists; everything below this layer is written the same way whichever application links it.
namespace Application
{

DATAMODELUTILS_API void setName( const std::string& name );
DATAMODELUTILS_API void setVersion( const std::string& version );
DATAMODELUTILS_API const std::string& name();
DATAMODELUTILS_API const std::string& version();

// How the product names itself where a human reads it whole: "SmileInspector_1.15.1 (64-bit)".
DATAMODELUTILS_API std::string productInfo();

// [todo] may be there is a better way to confugure application?
DATAMODELUTILS_API Utils::CaseType type();
DATAMODELUTILS_API void setType( const Utils::CaseType appType );

// Extra tools and looser checks, turned on from the keyboard by DeveloperModePlugin. It is state of the
// run rather than a setting, nothing writes it down, and it is asked for below the plugins as well.
DATAMODELUTILS_API bool isDeveloperMode();
DATAMODELUTILS_API void setDeveloperMode( const bool enabled );

// The milestone the start of the application ends with, once what it needs before work has come. Reported once:
// it raises AppInitialized and, in wasm, tells the page; work that needs it waits for isInitialized
DATAMODELUTILS_API void markInitialized();
DATAMODELUTILS_API bool isInitialized();
// What an application hooks into startServices
struct StartHooks
{
    // files of the look registered with ConfigServiceSync before it starts - whoever draws
    std::function<void()> beforeSync;
    // before the saved token is first read: the deep link listener, whose token would reach nobody otherwise
    std::function<void()> beforeSignIn;
};
// The start every application does once before its work: what TaskManager, the libraries and the configuration fetch,
// the web logs and the sign-in come back to @p mainThread; the account's configuration is listened for, then the
// sign-in starts - with the session handed over (WebServices::setStartupSession), if any. The data folder is mounted
// by the caller, whose loop tells when it is synchronized
DATAMODELUTILS_API void startServices( const Threading::MainThread& mainThread, const StartHooks& hooks = {} );

// Calls onReady once on mainThread when application is initialized and extraReady, if given, holds; checked once a
// second by timer. onWaiting is called on each check before that, false ends wait. One wait per process
DATAMODELUTILS_API void whenInitialized(
    const Threading::MainThread& mainThread, std::function<void()> onReady, std::function<bool()> onWaiting = {},
    std::function<bool()> extraReady = {} );

// A viewer is a build, not a mode the application is put into, so which one this is settles while it is
// compiled: VIEWER_ONLY marks both viewers and PATIENT_VIEWER tells one of them apart. Asking the two for
// an answer belongs here and nowhere else - constexpr, so a caller writes an ordinary `if` and the branch
// it does not take is dropped. Elsewhere they still guard whether code exists at all, which no predicate
// can replace: a viewer links no voxels, so the loader of a CBCT cannot be compiled for it.
// SmileInspector and OraCAD are not told apart at all: what differs between them is said in their configs,
// since a rebranded build renames the application and its name would be no test.
constexpr bool isViewer()
{
#ifdef VIEWER_ONLY
    return true;
#else
    return false;
#endif
}

constexpr bool isPatientViewer()
{
#ifdef VIEWER_ONLY
#ifdef PATIENT_VIEWER
    return true;
#else
    return false;
#endif
#else
    // PATIENT_VIEWER never stands on its own: the props of the solution and the CMake set it beside
    // VIEWER_ONLY. Alone it would leave the patient viewer answering "no" to isViewer, quietly
#ifdef PATIENT_VIEWER
    static_assert( false, "PATIENT_VIEWER is defined without VIEWER_ONLY" );
#endif
    return false;
#endif
}

constexpr bool isDoctorViewer()
{
    return isViewer() && !isPatientViewer();
}

// The folders of the application. Call once at startup; the getters return an empty path until then.
DATAMODELUTILS_API void createAppFolders();
// Files of a moment, as a report opened in the browser: under the system temp directory, in a folder
// named after the application
DATAMODELUTILS_API std::filesystem::path& tempFolder();
// What has to outlive a restart and a cleanup of the temp directory - libraries and configuration fetched from
// the service: beside the user's config (MR::getUserConfigDir), and in wasm the folder kept in IndexedDB
DATAMODELUTILS_API std::filesystem::path& dataFolder();
// The copies of autosave, a folder per case: beside dataFolder, not in it - wasm writes the mounted folder back whole
DATAMODELUTILS_API std::filesystem::path& folderAutosave();
DATAMODELUTILS_API std::filesystem::path& folderLibrariesTeeth();
DATAMODELUTILS_API std::filesystem::path& folderLibrariesAttachments();
DATAMODELUTILS_API std::filesystem::path& folderLibrariesFixtureBase();
// Files of account fetched by name (theme, icons, logos), each kept under its checksum
DATAMODELUTILS_API std::filesystem::path& folderConfiguration();

} // namespace Application
