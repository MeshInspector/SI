#if !defined( MESHLIB_NO_MCP ) && defined( _WIN32 )

#include "McpHelpers.h"

#include "SmileInspectorCommonPlugins/ScreenRecorder.h"

#include "Utils/PathUtils.h"

#include "MRMcp/MRMcp.h"
#include "MRMesh/MROnInit.h"

#include <nlohmann/json.hpp>
#include <shlobj.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>

namespace
{

constexpr int cMaxFramesPerSecond = 60;
constexpr int cMaxSeconds = 3600;
constexpr size_t cMaxFileNameLength = 200;
constexpr const char* FORBIDDEN_FILE_NAME_CHARACTERS = "<>:\"/\\|?*";

std::filesystem::path sVideosFolder()
{
    std::filesystem::path videosFolder;
    PWSTR folderPath = nullptr;
    if ( SUCCEEDED( SHGetKnownFolderPath( FOLDERID_Videos, KF_FLAG_CREATE, nullptr, &folderPath ) ) )
        videosFolder = folderPath;
    CoTaskMemFree( folderPath );
    return videosFolder;
}

// the time has whole seconds, so a second recording within one second gets " (2)"
std::string sFreeDefaultFileName( const std::filesystem::path& videosFolder )
{
    const std::time_t now = std::time( nullptr );
    std::tm localTime{};
    localtime_s( &localTime, &now );
    const auto stem = fmt::format( "SmileInspector {:%Y-%m-%d %H-%M-%S}", localTime );
    std::string fileName = stem + ".mp4";
    std::error_code existsError;
    for ( int copyNumber = 2;
          std::filesystem::exists( videosFolder / PathUtils::stringToPath( fileName ), existsError ); ++copyNumber )
        fileName = fmt::format( "{} ({}).mp4", stem, copyNumber );
    return fileName;
}

bool sEndsWithMp4( const std::string& name )
{
    return name.size() >= 4 && _stricmp( name.c_str() + name.size() - 4, ".mp4" ) == 0;
}

bool sIsReservedDeviceName( const std::string& name )
{
    std::string stem = name.substr( 0, name.find( '.' ) );
    std::transform(
        stem.begin(), stem.end(), stem.begin(),
        []( const unsigned char letter ) { return char( std::toupper( letter ) ); } );
    const bool numberedDevice = stem.size() == 4 && ( stem.starts_with( "COM" ) || stem.starts_with( "LPT" ) ) &&
        stem[3] >= '1' && stem[3] <= '9';
    return numberedDevice || stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL";
}

// Windows refuses or misreads such names: ':' writes an alternate stream, a trailing dot or space is dropped
bool sIsValidFileName( const std::string& name )
{
    const bool hasForbiddenCharacter = std::any_of(
        name.begin(), name.end(), []( const unsigned char letter )
        { return letter < 32 || std::strchr( FORBIDDEN_FILE_NAME_CHARACTERS, letter ) != nullptr; } );
    return !name.empty() && name.size() <= cMaxFileNameLength && !hasForbiddenCharacter && name.back() != '.' &&
        name.back() != ' ' && !sIsReservedDeviceName( name );
}

MR::Expected<std::string> sFileNameFromArguments(
    const nlohmann::json& args, const std::filesystem::path& videosFolder )
{
    MR::Expected<std::string> fileName;
    if ( !args.contains( "fileName" ) )
        fileName = sFreeDefaultFileName( videosFolder );
    else
    {
        const auto& requested = args["fileName"];
        const std::string name = requested.is_string() ? requested.get<std::string>() : std::string();
        if ( !sIsValidFileName( name ) )
            fileName = MR::unexpected(
                fmt::format(
                    "`fileName` is the name of a file without folders, up to {} characters, none of {}, not ending in a "
                    "dot or a space, not a device name; got {}",
                    cMaxFileNameLength, FORBIDDEN_FILE_NAME_CHARACTERS, requested.dump() ) );
        else
            fileName = sEndsWithMp4( name ) ? name : name + ".mp4";
    }
    std::error_code existsError;
    if ( fileName && std::filesystem::exists( videosFolder / PathUtils::stringToPath( *fileName ), existsError ) )
        fileName = MR::unexpected(
            fmt::format( "{} already exists in the Videos folder of the user: name another file", *fileName ) );
    return fileName;
}

MR::Expected<int> sBoundedIntegerArgument(
    const nlohmann::json& args, const char* const name, const int defaultValue, const int maxValue )
{
    MR::Expected<int> value = defaultValue;
    if ( args.contains( name ) )
    {
        const auto& requested = args[name];
        if ( const auto wholeNumber = McpHelpers::wholeNumberInRange( requested, 1, maxValue ) )
            value = *wholeNumber;
        else
            value = MR::unexpected(
                fmt::format( "`{}` is a whole number from 1 to {}; got {}", name, maxValue, requested.dump() ) );
    }
    return value;
}

MR::Expected<ScreenRecorder::RecordingSettings> sSettingsFromArguments( const nlohmann::json& args )
{
    MR::Expected<ScreenRecorder::RecordingSettings> settings;
    const auto videosFolder = sVideosFolder();
    const auto fileName = sFileNameFromArguments( args, videosFolder );
    const auto framesPerSecond = sBoundedIntegerArgument( args, "fps", 30, cMaxFramesPerSecond );
    const auto maxSeconds = sBoundedIntegerArgument( args, "maxSeconds", 600, cMaxSeconds );
    if ( videosFolder.empty() )
        settings = MR::unexpected( std::string( "The Videos folder of the user could not be found." ) );
    else if ( !fileName )
        settings = MR::unexpected( fileName.error() );
    else if ( !framesPerSecond )
        settings = MR::unexpected( framesPerSecond.error() );
    else if ( !maxSeconds )
        settings = MR::unexpected( maxSeconds.error() );
    else
        settings = ScreenRecorder::RecordingSettings{
            .file = videosFolder / PathUtils::stringToPath( *fileName ),
            .framesPerSecond = *framesPerSecond,
            .maxDuration = std::chrono::seconds( *maxSeconds ),
        };
    return settings;
}

nlohmann::json sRecordingStarted( const ScreenRecorder::RecordingSettings& settings )
{
    return nlohmann::json::object( {
        { "fileName", PathUtils::pathToString( settings.file.filename() ) },
        { "fps", settings.framesPerSecond },
        { "maxSeconds", settings.maxDuration.count() },
    } );
}

MR::Expected<nlohmann::json> sStartRecording( const nlohmann::json& args )
{
    MR::Expected<nlohmann::json> started;
    const auto settings = sSettingsFromArguments( args );
    if ( !settings )
        started = MR::unexpected( settings.error() );
    else if ( const auto recording = ScreenRecorder::startRecording( *settings ); !recording )
        started = MR::unexpected( recording.error() );
    else
        started = sRecordingStarted( *settings );
    return started;
}

nlohmann::json sRecordingStopped( const ScreenRecorder::RecordingResult& result )
{
    auto stopped = nlohmann::json::object( {
        { "fileName", PathUtils::pathToString( result.file.filename() ) },
        { "durationSeconds", McpHelpers::rounded( result.durationSeconds ) },
        { "capturedFrames", result.capturedFrames },
    } );
    if ( !result.stopReason.empty() )
        stopped["stoppedByItself"] = result.stopReason;
    return stopped;
}

MR::Expected<nlohmann::json> sStopRecording()
{
    return ScreenRecorder::stopRecording().transform( sRecordingStopped );
}

nlohmann::json sVideoStartRecording( const nlohmann::json& args )
{
    return McpHelpers::runOnMainThreadOrThrow( [&args] { return sStartRecording( args ); } );
}

nlohmann::json sVideoStopRecording( const nlohmann::json& )
{
    return McpHelpers::runOnMainThreadOrThrow( sStopRecording );
}

MR_ON_INIT
{
    auto& server = MR::Mcp::getDefaultServer();
    server.addTool(
        "video_startRecording", "Start recording the application window to a video",
        "Starts recording the whole application window, the interface included, into an H.264 mp4 in the Videos "
        "folder of the user. Drive the application with the other tools meanwhile, then call "
        "`video_stopRecording`. Frames are taken as the window redraws, at most `fps` a second (30 by default, up "
        "to 60): a still window adds no frames and its last picture simply lasts. `maxSeconds` (600 by default, up "
        "to 3600) stops the recording by itself. `fileName` names the file, without folders; `.mp4` is added when "
        "missing, and an existing file is refused, never overwritten. The window keeps the size it had at the start: a "
        "resized window is cut or padded. A minimized window, and one larger than the H.264 encoder takes (about "
        "4096x2304), are refused at the start; a window minimized meanwhile adds no frames. The title of the window "
        "says it is being recorded. Whatever the window shows goes into the video, patient data included.",
        MR::Mcp::Schema::Object{}
            .addMemberOpt( "fileName", MR::Mcp::Schema::String{} )
            .addMemberOpt( "fps", MR::Mcp::Schema::Number{} )
            .addMemberOpt( "maxSeconds", MR::Mcp::Schema::Number{} ),
        MR::Mcp::Schema::Object{}
            .addMember( "fileName", MR::Mcp::Schema::String{} )
            .addMember( "fps", MR::Mcp::Schema::Number{} )
            .addMember( "maxSeconds", MR::Mcp::Schema::Number{} ),
        sVideoStartRecording, /*readOnly*/ false );
    server.addTool(
        "video_stopRecording", "Stop recording the application window",
        "Stops the recording `video_startRecording` began and closes the mp4. Answers the recording that stopped by "
        "itself instead, with `stoppedByItself` saying why, when it reached `maxSeconds` before this call. "
        "`capturedFrames` counts the frames read from the window.",
        MR::Mcp::Schema::Object{},
        MR::Mcp::Schema::Object{}
            .addMember( "fileName", MR::Mcp::Schema::String{} )
            .addMember( "durationSeconds", MR::Mcp::Schema::Number{} )
            .addMember( "capturedFrames", MR::Mcp::Schema::Number{} )
            .addMemberOpt( "stoppedByItself", MR::Mcp::Schema::String{} ),
        sVideoStopRecording, /*readOnly*/ false );
};

} // namespace

#endif
