#pragma once

#include "../exports.h"

// Desktop only: a folder of training data is written on a computer, not in a browser
#ifndef __EMSCRIPTEN__

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRExpected.h"
#include "MRMesh/MRVector3.h"

#include <filesystem>
#include <optional>
#include <string>

// Final Position ML training-data export, shared by the headless console (`-save`) and the main app.
// See final-pos-ml.md for the format and the train/infer contract.
namespace Ml
{

struct ExportForMlOptions
{
    bool exportMeshes = true;
    bool exportClouds = true;
    bool exportBases = true;
    bool exportFinalXfs = true;
    /// Also write `Crown_U_final.obj`/`.xyz` with crown geometry transformed by that tooth's main-setup `finalXf`,
    /// regardless of `exportMainRevisionOnly`.
    bool exportCrownsInFinalPose = false;
    /// With `exportFinalXfs`: false (default) writes `Revision_*`/`Revision_*_quats` for every setup; true writes
    /// only the main setup's pair.
    bool exportMainRevisionOnly = false;
    /// If set and the file exists, `metadata.json`'s `"StatusBlock"` copies that JSON's `status_block.statuses`
    /// (when an array; otherwise `[]`).
    std::optional<std::filesystem::path> revisionsJsonForMetadata;
    /// Write `staging-for-revision<N>.json`: full per-tooth staging of the main jaw pair. CLI: `--no-staging` clears.
    bool exportStaging = true;
    /// Write ONLY the staging file: skip crowns/clouds/bases/revisions and metadata.json. CLI: `--staging-only`.
    bool stagingOnly = false;
    /// Optional basis normalisation. nullopt (default) = raw data-model frame. When set (e.g. `buildCaseToMlBasisXf()`
    /// for SI-app cases), ALL exported geometry/transforms are mapped into the ML-model basis (transforms conjugated
    /// `preXf * xf * preXf.inverse()`) so the dataset matches the live FinalPos service.
    std::optional<MR::AffineXf3f> toMlBasisXf;
    /// Which jaw pair is treated as "main". nullopt (default) = the case's stored `getMainJawPairIndex()`.
    std::optional<int> overrideMainJawPairIndex;

    /// Leaf output folder under `exportFolderParent`. nullopt (default) = the case file stem.
    std::optional<std::string> outputSubfolderName;
};

/// What an export did. A case whose setups move no tooth (no non-identity final transform) has no FinalPos signal:
/// nothing is written for it, and a batch skips it rather than fails
enum class ExportOutcome
{
    Written,
    NoFinalPosSignal
};

/// Read-only export for Final Position ML training; writes crowns, clouds, bases, per-setup revisions, and
/// `metadata.json` under `<exportFolderParent>/<case-stem>/`, keyed by zero-padded Universal number. Operates on the
/// open `DataModel::Case` singleton without modifying or saving it; excludes teeth marked Extracted on the main jaw
/// pair, and writes nothing if no setup has any non-identity final transform. See final-pos-ml.md.
DATAMODELUTILS_API MR::Expected<ExportOutcome> exportForFinalPosModelLearning(
    const std::filesystem::path& exportFolderParent, ExportForMlOptions options );

} // namespace Ml

#endif // !__EMSCRIPTEN__
