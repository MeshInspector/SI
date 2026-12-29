#pragma once

#include "exports.h"

#ifdef _WIN32

#include "MRMesh/MRExpected.h"

#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <filesystem>
#include <vector>

namespace ScreenRecorder
{

// Writes BGRA frames, rows bottom-up, into an H.264 mp4 through the Media Foundation sink writer
class Mp4Encoder
{
public:
    MR::Expected<void> open(
        const std::filesystem::path& file, const int width, const int height, const int framesPerSecond );
    // Writes a frame that lasts @p frameCount frames from frame @p firstFrame
    MR::Expected<void> writeFrame(
        const std::vector<uint8_t>& bgraBottomUp, const long long firstFrame, const long long frameCount );
    MR::Expected<void> close();
private:
    MR::Expected<void> createWriter_( const std::filesystem::path& file );
    MR::Expected<Microsoft::WRL::ComPtr<IMFMediaType>> videoType_( const GUID& subtype ) const;
    MR::Expected<void> setStreams_();
    MR::Expected<void> addStream_(
        IMFMediaType* const outputType, IMFMediaType* const inputType, IMFAttributes* const encoderParameters );
    MR::Expected<void> writeBuffer_(
        IMFMediaBuffer* const buffer, const std::vector<uint8_t>& bgraBottomUp, const long long firstFrame,
        const long long frameCount );

    Microsoft::WRL::ComPtr<IMFSinkWriter> sinkWriter_;
    DWORD streamIndex_ = 0;
    int width_ = 0;
    int height_ = 0;
    int framesPerSecond_ = 30;
    bool mediaFoundationStarted_ = false;
};

} // namespace ScreenRecorder

#endif
