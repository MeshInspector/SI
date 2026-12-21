#pragma once

#include "DataModelUtils/Console/ConsoleTask.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"

#include "Utils/Logs.h"

#include <json/value.h>
#include <spdlog/common.h>

#include <filesystem>
#include <optional>
#include <string>

namespace SmileInspectorConsole
{

// Arguments of a console run, from flags or from a task
struct Args
{
    enum class Mode
    {
        None,
        New,
        Open,
        Reset,
        Save,
        Collisions,
        AlveolarStats,
        ImportCases
    } mode = Mode::None;

    std::filesystem::path configDir;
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
    WebServices::StartupSession session;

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
    // quiet by default: a batch over eighty cases should not spew, and a hard case is debugged with --log-level
    spdlog::level::level_enum logLevel = spdlog::level::level_enum::warn;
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
    std::filesystem::path taskPath;
    Json::Value taskConfig;
    ConsoleTask::Report report;
};

// What a run of a mode ends with: code of process, and why it is not 0
struct RunResult
{
    ConsoleTask::ExitCode code = ConsoleTask::ExitCode::Success;
    std::string message;
    // work that hangs is still in the background: the process ends without waiting for it, nor for any teardown
    bool abandonWork = false;
};

// Run that failed: logged, code 1
inline RunResult failure( const std::string& message )
{
    Logs::error( "{}", message );
    return { ConsoleTask::ExitCode::Failure, message };
}

} // namespace SmileInspectorConsole
