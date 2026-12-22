#pragma once
// Desktop only: wasm has no command line to run a mode
#ifndef __EMSCRIPTEN__

#include "ConsoleTask.h"

#include <filesystem>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

namespace ConsoleTask
{

// Options of mode scenarios, from flags or keys of task; each mode reads its own
struct ModeArgs
{
    std::filesystem::path outDir;
    std::string caseName;
    std::optional<std::filesystem::path> upperScan;
    std::optional<std::filesystem::path> lowerScan;
    std::filesystem::path casePath;
    std::optional<std::filesystem::path> upperGingiva;
    std::optional<std::filesystem::path> lowerGingiva;
    std::optional<std::filesystem::path> teethDir;
    std::optional<std::filesystem::path> landmarksPath;
    std::optional<std::filesystem::path> revisionsJsonPath;
    std::filesystem::path exportFolder;
    std::filesystem::path casesRoot;
    bool mlBasis = false;
    std::filesystem::path outFile;
    bool allJawPairs = false;

    bool noExportMeshes = false;
    bool noExportClouds = false;
    bool noExportBases = false;
    bool noExportXfs = false;
    bool exportInFinal = false;
    bool exportMainRevisionOnly = false;
    bool noExportStaging = false;
    bool stagingOnly = false;
    bool updateMainOnly = false;
    std::string stagingForCollisions = "keep";
    bool resolveCollisions = false;
    bool bestOfBoth = false;
    bool constructive = false;
    bool pipeline = false;
    bool iprRelief = false;
    bool resolveTwice = false;
    std::string resolveJaw; // upper, lower, or empty for both
    std::optional<float> cancelAfterSeconds;

    std::string patientFirst;
    std::string patientLast;
    std::string doctorFirst;
    std::string doctorLast;
};

// Options of table named by @p keys, their keys of task: a mode takes only its own
std::vector<Option<ModeArgs>> modeOptions( std::initializer_list<const char*> keys );

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
