#pragma once

#include "exports.h"

#ifdef _WIN32

#include "MRMesh/MRExpected.h"

#include <chrono>
#include <filesystem>
#include <string>

// Records the application window, UI included, into an H.264 mp4 through Media Foundation
namespace ScreenRecorder
{

struct RecordingSettings
{
    std::filesystem::path file; // .mp4 to write; its folder must exist
    int framesPerSecond = 30;
    std::chrono::seconds maxDuration{ 600 }; // recording stops by itself past it
};

struct RecordingResult
{
    std::filesystem::path file;
    double durationSeconds = 0;
    int capturedFrames = 0; // frames read from the window; a still window adds none and the last one lasts
    std::string stopReason; // empty when stopped by stopRecording, otherwise why it stopped by itself
};

// Starts a recording on the main thread; error if one is already going or the encoder cannot be made
COREPLUGINS_API MR::Expected<void> startRecording( const RecordingSettings& settings );

// Stops recording, waits for encoder, closes file; else the one that stopped by itself; error if none
COREPLUGINS_API MR::Expected<RecordingResult> stopRecording();

} // namespace ScreenRecorder

#endif
