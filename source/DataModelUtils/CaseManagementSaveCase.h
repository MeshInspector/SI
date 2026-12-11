#pragma once
#include "exports.h"

#include "ProgressStages.h"
#include "WebServices/PatientServiceCommunication.h"

#include <filesystem>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

// Saving the open case where it came from - its folder, or the CMS - and the files made of it for the viewers
namespace CaseManagement
{

// Which preview screenshots a save takes. The caller of the save says it, nothing decides it behind it:
// None - no screenshots, whatever the configuration;
// OnSave - by technical.Plugins.Save.PreviewScreenshotsOnSave (off by default), the active setup only, as switching
//     setups would close the open tool and clear the history;
// BeforeClose - a save that closes the case, the plugins let go: by technical.Plugins.Save.PreviewScreenshots, all
//     setups; by PreviewScreenshotsOnSave when those are off
enum class Previews
{
    None,
    OnSave,
    BeforeClose
};

// Takes the screenshots into the temp folder the case was written to and returns the files made (their path relative
// to that folder becomes the path on the server); names its stage through @p onStage, only when it takes any.
// Set once by the application that draws the scene (ViewerSetup::setupBasePlugins); absent in the console, the viewers
// and tests, where a save asking for screenshots gets none
using PreviewsTaker = std::function<std::vector<std::filesystem::path>(
    const std::filesystem::path& folder, const OnProgressStage& onStage, Previews previews )>;
DATAMODELUTILS_API void setPreviewsTaker( PreviewsTaker taker );

// What to save: the opened case goes where it came from - its folder, or the CMS
struct SaveCaseParams
{
    bool saveViewerPreviewFile = false; // and the preview the doctor viewer opens
    std::unordered_set<std::string> revisionsUids; // revisions the preview carries; empty - all that may be shown
    Previews previews = Previews::None; // the screenshots this save takes, see Previews
    // false: case file is where it goes already and nothing changed since - only what stands beside it is saved:
    // preview of viewer, summary, screenshots. Import does so, its case file saved as the case was made
    bool saveCaseFile = true;
};
// A worker thread: on the main thread of a running viewer the upload would freeze the window. Neither notes the
// time of the save nor sends CaseSaved - the caller does, on the main thread. Writing the files may be stopped;
// copying them into the case or uploading them may not
DATAMODELUTILS_API MR::Expected<void> saveCaseSync(
    const SaveCaseParams& params, const OnProgressStage& onStage = {}, const MR::ProgressCallback& progressCb = {} );
// Saves the patient viewer file of the revision and uploads it; returns the public token to open it by and the link
// the server gives. Without tempFolder the file is written to a temporary folder of its own
DATAMODELUTILS_API MR::Expected<WebServices::PatientService::UploadedPreview> savePreviewPatientSync(
    const std::string& revisionUid, const std::filesystem::path& tempFolder = {},
    const MR::ProgressCallback& progressCb = {} );
// The same for the single threaded build, which may not wait on its only thread: the file is written at once, its
// upload comes back in callbacks, and @p onDone gets the token and the link on the main thread. A tempFolder given is
// the caller's to keep until then
DATAMODELUTILS_API void savePreviewPatientAsync(
    const std::string& revisionUid, const std::filesystem::path& tempFolder,
    WebServices::PatientService::PostUploadFilesCallback onDone, const MR::ProgressCallback& progressCb = {} );

} // namespace CaseManagement
