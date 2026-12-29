#ifdef _WIN32

#include "ScreenRecorder.h"

#include "Mp4Encoder.h"
#include "SerialWorker.h"

#include "DataModelUtils/MainThread.h"

#include "Utils/Logs.h"

#include "MRViewer/MRGladGlfw.h"
#include "MRViewer/MRGLMacro.h"
#include "MRViewer/MRViewerSignals.h"
#include "MRViewer/MRViewerTitle.h"

#include <windows.h>

#include <boost/signals2/connection.hpp>

#include <cmath>
#include <mutex>
#include <optional>

namespace
{

constexpr size_t cMaxPendingFrameBytes = 128 << 20; // frames read and not encoded yet, past it a frame is skipped
constexpr std::chrono::milliseconds cDeadlineTimerMargin{
    50 }; // so the timer never fires before the steady clock passes the deadline
constexpr const char* RECORDING_TITLE_MARK = "[Recording] ";

using Clock = std::chrono::steady_clock;

struct Recording
{
    ScreenRecorder::RecordingSettings settings;
    int width = 0;
    int height = 0;
    Clock::time_point startTime;
    std::vector<uint8_t> heldFrame; // last frame read, written once the next one says how long it lasted
    long long heldFrameIndex = -1;
    std::optional<Clock::time_point> skippedFrameTime; // a frame drawn while the encoder was behind, not read
    int capturedFrames = 0;
    UINT_PTR deadlineTimer = 0;
};

// destroyed in reverse: the worker, whose jobs use the encoder, goes first
ScreenRecorder::Mp4Encoder gEncoder;
ScreenRecorder::SerialWorker gWorker;
std::mutex gEncoderErrorMutex;
std::string gEncoderError; // first error of a job of the worker
std::unique_ptr<Recording> gRecording;
std::optional<ScreenRecorder::RecordingResult> gSelfStoppedResult;
boost::signals2::scoped_connection gShutdownConnection;
ImGuiID gUiHookId = 0;
std::optional<std::string> gMarkedTitle; // title of the window the recording mark was put before

void sKeepEncoderError( const MR::Expected<void>& jobOutcome )
{
    std::scoped_lock lock( gEncoderErrorMutex );
    if ( !jobOutcome && gEncoderError.empty() )
        gEncoderError = jobOutcome.error();
}

std::string sTakeEncoderError()
{
    std::scoped_lock lock( gEncoderErrorMutex );
    return std::exchange( gEncoderError, {} );
}

bool sEncoderFailed()
{
    std::scoped_lock lock( gEncoderErrorMutex );
    return !gEncoderError.empty();
}

long long sMaxFrameCount( const Recording& recording )
{
    return recording.settings.maxDuration.count() * recording.settings.framesPerSecond;
}

// frames from the start to @p time, at most the frames of maxDuration
long long sFrameCountAt( const Recording& recording, const Clock::time_point time )
{
    const std::chrono::duration<double> elapsed = time - recording.startTime;
    const auto frameCount =
        static_cast<long long>( std::floor( elapsed.count() * recording.settings.framesPerSecond ) );
    return std::clamp( frameCount, 0LL, sMaxFrameCount( recording ) );
}

long long sFrameIndexAt( const Recording& recording, const Clock::time_point time )
{
    return std::min( sFrameCountAt( recording, time ), sMaxFrameCount( recording ) - 1 );
}

bool sDeadlinePassed( const Recording& recording )
{
    return Clock::now() - recording.startTime >= recording.settings.maxDuration;
}

void sPostHeldFrame( Recording& recording, const long long untilFrame )
{
    const long long firstFrame = recording.heldFrameIndex;
    const long long frameCount = std::max( 1LL, untilFrame - firstFrame );
    gWorker.post( [frame = std::move( recording.heldFrame ), firstFrame, frameCount]
                  { sKeepEncoderError( gEncoder.writeFrame( frame, firstFrame, frameCount ) ); } );
    recording.heldFrame = {};
    recording.heldFrameIndex = -1;
}

std::vector<uint8_t> sReadPixels( const Recording& recording )
{
    const auto& framebufferSize = MR::getViewerInstance().framebufferSize;
    std::vector<uint8_t> frame( size_t( recording.width ) * recording.height * 4, 0 );
    GLint packRowLength = 0;
    GLint packAlignment = 4;
    GL_EXEC( glGetIntegerv( GL_PACK_ROW_LENGTH, &packRowLength ) );
    GL_EXEC( glGetIntegerv( GL_PACK_ALIGNMENT, &packAlignment ) );
    // a window resized since the start is cut or padded to the size the file was opened with
    GL_EXEC( glPixelStorei( GL_PACK_ROW_LENGTH, recording.width ) );
    GL_EXEC( glPixelStorei( GL_PACK_ALIGNMENT, 4 ) );
    GL_EXEC( glReadPixels(
        0, 0, std::min( recording.width, framebufferSize.x ), std::min( recording.height, framebufferSize.y ), GL_BGRA,
        GL_UNSIGNED_BYTE, frame.data() ) );
    GL_EXEC( glPixelStorei( GL_PACK_ROW_LENGTH, packRowLength ) );
    GL_EXEC( glPixelStorei( GL_PACK_ALIGNMENT, packAlignment ) );
    return frame;
}

// before swap the frame is complete in the back buffer; after swap only the front buffer is defined
std::vector<uint8_t> sReadDefaultFramebuffer( const Recording& recording, const GLenum colorBuffer )
{
    GLint readFramebuffer = 0;
    GLint readBuffer = GL_BACK;
    GL_EXEC( glGetIntegerv( GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer ) );
    GL_EXEC( glBindFramebuffer( GL_READ_FRAMEBUFFER, 0 ) );
    GL_EXEC( glGetIntegerv( GL_READ_BUFFER, &readBuffer ) );
    GL_EXEC( glReadBuffer( colorBuffer ) );
    auto frame = sReadPixels( recording );
    GL_EXEC( glReadBuffer( readBuffer ) );
    GL_EXEC( glBindFramebuffer( GL_READ_FRAMEBUFFER, readFramebuffer ) );
    return frame;
}

bool sWindowMinimized()
{
    auto* const window = MR::getViewerInstance().window;
    return window && glfwGetWindowAttrib( window, GLFW_ICONIFIED );
}

// a frame read again for the index already held replaces it
void sKeepFrame( Recording& recording, const long long frameIndex, std::vector<uint8_t> frame )
{
    if ( frameIndex != recording.heldFrameIndex )
    {
        if ( recording.heldFrameIndex >= 0 )
            sPostHeldFrame( recording, frameIndex );
        recording.heldFrameIndex = frameIndex;
        ++recording.capturedFrames;
    }
    recording.heldFrame = std::move( frame );
    recording.skippedFrameTime.reset();
}

void sMarkWindowTitle()
{
    auto& viewer = MR::getViewerInstance();
    const std::string title = viewer.windowTitle ? viewer.windowTitle->compose() : std::string();
    if ( viewer.window && title != gMarkedTitle )
    {
        glfwSetWindowTitle( viewer.window, ( RECORDING_TITLE_MARK + title ).c_str() );
        gMarkedTitle = title;
    }
}

void sUnmarkWindowTitle()
{
    auto& viewer = MR::getViewerInstance();
    if ( viewer.window && viewer.windowTitle )
        glfwSetWindowTitle( viewer.window, viewer.windowTitle->compose().c_str() );
    gMarkedTitle.reset();
}

void sRemoveFailedFile( const std::filesystem::path& file )
{
    std::error_code removeError;
    std::filesystem::remove( file, removeError );
}

ScreenRecorder::RecordingResult sFinishRecording( std::string stopReason, const bool windowReadable )
{
    auto& recording = *gRecording;
    KillTimer( nullptr, recording.deadlineTimer );
    sUnmarkWindowTitle();
    // a frame the encoder was too far behind to take, or a window that drew nothing since the start
    if ( windowReadable && !sWindowMinimized() && ( recording.skippedFrameTime || recording.heldFrameIndex < 0 ) )
    {
        const long long skippedFrame =
            recording.skippedFrameTime ? sFrameIndexAt( recording, *recording.skippedFrameTime ) : 0;
        const long long frameIndex =
            std::min( std::max( recording.heldFrameIndex + 1, skippedFrame ), sMaxFrameCount( recording ) - 1 );
        sKeepFrame( recording, frameIndex, sReadDefaultFramebuffer( recording, GL_FRONT ) );
    }
    const long long endFrame =
        std::max( { 1LL, sFrameCountAt( recording, Clock::now() ), recording.heldFrameIndex + 1 } );
    if ( recording.heldFrameIndex >= 0 )
        sPostHeldFrame( recording, endFrame );
    gWorker.post( [] { sKeepEncoderError( gEncoder.close() ); } );
    ScreenRecorder::RecordingResult recordingResult{
        .file = recording.settings.file,
        .durationSeconds = double( endFrame ) / recording.settings.framesPerSecond,
        .capturedFrames = recording.capturedFrames,
        .stopReason = std::move( stopReason ),
    };
    gRecording.reset();
    return recordingResult;
}

void sStopByItself( std::string stopReason )
{
    gSelfStoppedResult = sFinishRecording( std::move( stopReason ), true );
}

// runs inside ImGui's rendering, after the whole frame and before swap: the back buffer is complete
void sOnFrameRendered( const ImDrawList*, const ImDrawCmd* )
{
    if ( gRecording )
    {
        auto& recording = *gRecording;
        const auto drawTime = Clock::now();
        const long long frameIndex = sFrameIndexAt( recording, drawTime );
        const bool deadlinePassed = sDeadlinePassed( recording );
        const size_t pendingBytes = size_t( gWorker.pendingJobs() ) * recording.width * recording.height * 4;
        if ( sEncoderFailed() )
            sStopByItself( "the encoder failed" );
        else
        {
            if ( frameIndex != recording.heldFrameIndex && pendingBytes > cMaxPendingFrameBytes && !deadlinePassed )
                recording.skippedFrameTime = drawTime;
            else
                sKeepFrame( recording, frameIndex, sReadDefaultFramebuffer( recording, GL_BACK ) );
            if ( deadlinePassed )
                sStopByItself( "it reached its maximum duration" );
        }
    }
}

void sOnRenderPre( ImGuiContext*, ImGuiContextHook* )
{
    if ( gRecording )
    {
        // the viewer sets its title anew when the scene name changes
        sMarkWindowTitle();
        ImGui::GetForegroundDrawList( ImGui::GetMainViewport() )->AddCallback( sOnFrameRendered, nullptr );
    }
}

// a still window waits for events and draws no frame, so the deadline comes as a timer message
void CALLBACK sOnDeadlineTimer( HWND, UINT, const UINT_PTR timer, DWORD )
{
    Threading::MainThread::postOwn(
        [timer]
        {
            if ( gRecording && gRecording->deadlineTimer == timer && sDeadlinePassed( *gRecording ) )
                sStopByItself( "it reached its maximum duration" );
        } );
}

void sOnShutdown()
{
    if ( gRecording )
        gSelfStoppedResult = sFinishRecording( "the application closed", false );
    gWorker.wait();
    if ( !sTakeEncoderError().empty() && gSelfStoppedResult )
        sRemoveFailedFile( gSelfStoppedResult->file );
}

void sConnectOnce( MR::Viewer& viewer )
{
    if ( !gShutdownConnection.connected() )
        gShutdownConnection = viewer.signals().preShutdownSignal.connect( sOnShutdown );
    if ( gUiHookId == 0 )
    {
        ImGuiContextHook renderHook;
        renderHook.Type = ImGuiContextHookType_RenderPre;
        renderHook.Callback = sOnRenderPre;
        gUiHookId = ImGui::AddContextHook( ImGui::GetCurrentContext(), &renderHook );
    }
}

MR::Expected<void> sOpenEncoder( const ScreenRecorder::RecordingSettings& settings, const int width, const int height )
{
    gWorker.wait();
    sTakeEncoderError();
    gWorker.post( [settings, width, height]
                  { sKeepEncoderError( gEncoder.open( settings.file, width, height, settings.framesPerSecond ) ); } );
    gWorker.wait();
    MR::Expected<void> opened;
    if ( auto openError = sTakeEncoderError(); !openError.empty() )
    {
        gWorker.post( [] { std::ignore = gEncoder.close(); } );
        gWorker.wait();
        opened = MR::unexpected( std::move( openError ) );
    }
    return opened;
}

} // namespace

namespace ScreenRecorder
{

MR::Expected<void> startRecording( const RecordingSettings& settings )
{
    MR::Expected<void> started;
    auto& viewer = MR::getViewerInstance();
    // H.264 takes even sizes only
    const int width = viewer.framebufferSize.x & ~1;
    const int height = viewer.framebufferSize.y & ~1;
    if ( gRecording )
        started = MR::unexpected( std::string( "A recording is already going." ) );
    else if ( width <= 0 || height <= 0 || sWindowMinimized() )
        started = MR::unexpected( std::string( "The window is minimized or has no size to record." ) );
    else
        started = sOpenEncoder( settings, width, height );
    if ( started )
    {
        sConnectOnce( viewer );
        gSelfStoppedResult.reset();
        gRecording = std::make_unique<Recording>();
        gRecording->settings = settings;
        gRecording->width = width;
        gRecording->height = height;
        gRecording->startTime = Clock::now();
        const auto deadline =
            std::chrono::duration_cast<std::chrono::milliseconds>( settings.maxDuration ) + cDeadlineTimerMargin;
        gRecording->deadlineTimer = SetTimer( nullptr, 0, static_cast<UINT>( deadline.count() ), sOnDeadlineTimer );
        if ( gRecording->deadlineTimer == 0 )
            Logs::warn(
                "ScreenRecorder: SetTimer failed ({}), a still window stops at its next redraw", GetLastError() );
        sMarkWindowTitle();
        viewer.incrementForceRedrawFrames();
    }
    return started;
}

MR::Expected<RecordingResult> stopRecording()
{
    MR::Expected<RecordingResult> stopped;
    if ( gRecording )
        stopped = sFinishRecording( {}, true );
    else if ( gSelfStoppedResult )
        stopped = *std::exchange( gSelfStoppedResult, std::nullopt );
    else
        stopped = MR::unexpected( std::string( "No recording is going." ) );
    gWorker.wait();
    if ( auto encoderError = sTakeEncoderError(); stopped && !encoderError.empty() )
    {
        sRemoveFailedFile( stopped->file );
        stopped = MR::unexpected( fmt::format( "The recording failed, its file is deleted: {}", encoderError ) );
    }
    return stopped;
}

} // namespace ScreenRecorder

#endif
