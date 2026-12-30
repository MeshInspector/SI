#pragma once
#include "exports.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"

#include "DataModelUtils/CaseManagementSaveCase.h"
#include "DataModelUtils/ProgressStages.h"

namespace DataModel
{
class JawPair;
}

namespace PreviewScreenshots
{

enum class Stage
{
    Initial,
    Final,
};

// JPEG falls back to PNG in WASM builds.
enum class ImageFormat
{
    Jpeg,
    Png,
};

// Inputs for the shared capture core, used by both the saveCase hook and the batch.
struct CaptureOptions
{
    std::vector<CameraUtils::Projection> projections;
    std::vector<Stage> stages;
    bool allSetups = true;
    bool useSetupName = false;
    ImageFormat format = ImageFormat::Png;
    // Pixels of one shot; side that is not positive is taken from window.
    MR::Vector2i size;
    // View cube with its arrows is left out of shots; in window it stays.
    bool hideViewCube = true;
    // Applied to the active jaw pair per setup; null = keep the current scene visibility.
    std::function<void( const std::shared_ptr<DataModel::JawPair>& )> applyVisibility;
};

// Images written, and how many of those asked for were not.
struct CaptureResult
{
    std::vector<std::filesystem::path> files;
    size_t failed = 0;
};

// CaptureOptions of save that closes case, BeforeClose below; PreviewScreenshots where both settings are disabled
// (applyVisibility left null).
COREPLUGINS_API CaptureOptions optionsFromConfig();

// Folder of case shots go into, FolderName of same settings; empty - root of case.
COREPLUGINS_API std::filesystem::path folderInCaseFromConfig();

// GUI thread only. One image per setup x stage x projection into outputFolder, rebuilding the
// gingiva per stage. Filename: <Projection>_<CaseID>_<SetupId>_<Stage>.<ext>.
COREPLUGINS_API CaptureResult
captureOnGuiThread( const std::filesystem::path& outputFolder, const CaptureOptions& opts );

// Visibility of a preview: crowns and generated gingiva, scans hidden, or the jaw scans while the setup has no teeth
COREPLUGINS_API void applyPreviewVisibility( const std::shared_ptr<DataModel::JawPair>& jawPair );

// captureOnGuiThread in preview visibility and without the global basis, as the screenshots console scenario shoots
COREPLUGINS_API CaptureResult capturePreviewLook( const std::filesystem::path& outputFolder, CaptureOptions options );

// The screenshots a save asked for in SaveCaseParams::previews; registered as CaseManagement::PreviewsTaker by the
// application at its start. Which settings and setups:
//   previews      settings (technical.Plugins.Save.)                       setups
//   OnSave        PreviewScreenshotsOnSave                                 active only
//   BeforeClose   PreviewScreenshots; PreviewScreenshotsOnSave if it is off  all (active only by OnSave settings)
// None of them enabled - nothing. Names its stage through @p onStage when it takes any
COREPLUGINS_API std::vector<std::filesystem::path> captureForSave(
    const std::filesystem::path& outputFolder, const OnProgressStage& onStage, CaseManagement::Previews previews );

} // namespace PreviewScreenshots
