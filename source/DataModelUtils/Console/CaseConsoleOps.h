#pragma once

// Desktop only: wasm has no command line to run a mode
#ifndef __EMSCRIPTEN__

#include "DataModel/JawType.h"

#include "MRMesh/MRExpected.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ConsoleTask
{

/// Load tooth meshes from a folder (non-recursive); filenames must contain `tooth_<N>` with universal number N (1-32).
/// Builds crown faces and per-tooth basis (origin/occlusal/buccal).
MR::Expected<void> addTeethFromDirectory( const std::optional<std::filesystem::path>& teethDir );

/// Load landmarks from a non-recursive folder; filenames `Landmarks_<U>` (universal tooth 1-32). Each file's first
/// seven coordinate lines update the tooth basis (same rules as `addLandmarksFromPath`).
MR::Expected<void> addLandmarksFromDirectory( const std::optional<std::filesystem::path>& landmarksDir );

/// Load landmarks from a single `landmarks_*.json` (tooth keys Universal 1-32 only, no FDI; 7 points each).
/// Call after `addTeethFromDirectory` on the active (main) jaw pair.
MR::Expected<void> addLandmarksFromPath( const std::optional<std::filesystem::path>& path );

/// Local new case aligned with NewCasePlugin / `createCaseFromScans` (no CMS).
MR::Expected<void> createNewCaseLocal(
    const std::filesystem::path& outDir, const std::string& caseName,
    const std::optional<std::filesystem::path>& upperScan, const std::optional<std::filesystem::path>& lowerScan,
    const std::string& patientFirstName, const std::string& patientLastName, const std::string& doctorFirstName,
    const std::string& doctorLastName );

// Checks the path is a file, then CaseManagement::openCaseSync, then drops what the console caches per case.
MR::Expected<void> openCaseSync( const std::filesystem::path& casePath );

/// Reset a local case archive to its post-`createCaseFromScans`/`-new` state: single jaw pair, metadata unchanged,
/// no teeth/trimline/staging/extra setups. Restores jaw meshes from embedded `OriginalScan`, reapplies default
/// occlusal/facial, and saves back to the opened zip path.
MR::Expected<void> resetCaseToNewLocalState( const std::filesystem::path& casePath );

/// Apply default facial/occlusal axis (as OcclusalFacialSetupPlugin), assuming initial mesh axes occlusal=+Y,
/// facial=+Z, center 0. Existing teeth are transformed by the same affine, as are teeth later loaded for this jaw pair.
void setupOcclusalFacial();

/// Load optional gingiva meshes into the active jaw pair as `GingivaScan` only if that jaw has no gingiva yet.
MR::Expected<void> addGingivaScans(
    const std::optional<std::filesystem::path>& pathToUpperGingiva,
    const std::optional<std::filesystem::path>& pathToLowerGingiva );

MR::Expected<void> saveOpenedCaseLocally();

/// Clone jaw pair **index 0** (default / main setup), append as a new jaw pair, switch active to the new pair.
MR::Expected<void> addRevision();

/// After `setupOcclusalFacial`, make the case's main (default) jaw pair active so teeth and landmarks load there.
void activateMainJawPairForConsoleOpen();

/// Recompute and switch the case main setup by max count of teeth with non-identity FinalPos XF (ties -> smaller
/// setup index), excluding setups where all presented teeth are 2-stage only. Then runs the extracted-teeth
/// heuristic on the main jaw pair only (other pairs keep the tooth; ML export filters by main-rev status).
MR::Expected<void> updateMainRevision();

/// Import a single revisions JSON (top-level `Revision_NN`, per-tooth `staging` with `stage_*` keys) and apply
/// staging per setup. Requires exactly one jaw pair before import; largest `NN` sets the setup count (extra pairs
/// cloned from pair 0). Main setup is chosen from optional `status_block.statuses[]` (approved/accepted text), else
/// setup 2 when >=2 setups exist. Finally runs the extracted-teeth heuristic on the main jaw pair.
MR::Expected<void> addStagingFromRevisionsBundle( const std::filesystem::path& revisionsJsonPath );

/// Staging to measure: either what the case already stores, or a freshly applied Simple strategy.
enum class StagingForCollisionReport
{
    KeepCaseStaging,
    SimpleAverageSpeed,
    SimpleMaximumSpeed,
    DistalizationHalf,
    DistalizationThird
};

/// Which search to run before measuring, and with what budget. Passing this to the report turns it from a
/// measurement of the staging as it is into a measurement of what the resolve leaves behind.
struct CollisionResolveOptions
{
    std::optional<float> cancelAfterSeconds; // request cancellation this long into the run, to measure the latency
    bool constructive = false; // the stage-by-stage planner alone, instead of the resolver
    bool pipeline = false; // the planner on its configured share of the budget, then the resolver on the rest
    bool bestOfBoth = false; // all three candidates, the best one kept
    bool iprRelief = false; // on leftovers, plan the minimal IPR and resolve again from the strategy plan
    bool again = false; // then run the same search once more on what the first run left, as a second press would
    JawType jawType =
        JawType::Unknown; // the jaw the search works on, as the button takes the jaw on screen; both by default
};

// Every *.zip of @p root, not of its subfolders, in name order - but for dot ones, such as "._case.zip" macOS leaves
// beside a case; none is warned of
MR::Expected<std::vector<std::filesystem::path>> zipCases( const std::filesystem::path& root );

/// Open-only interproximal collision report over every stage of the opened case (no save). Writes
/// `<outputFolder>/<case-stem>-collisions.json`: per jaw the colliding neighbour pairs with their signed distance
/// and penetration depth, the final position check, and a summary. The criterion is `clinical.ValidIPContactLevel`,
/// the same one that paints the red cells of the staging table. With @p resolve the search runs first and the
/// report also carries what it achieved; the case is still not saved.
MR::Expected<void> writeStagingCollisionReport(
    const std::filesystem::path& casePath, const std::filesystem::path& outputFolder, StagingForCollisionReport staging,
    const std::optional<CollisionResolveOptions>& resolve = std::nullopt );

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
