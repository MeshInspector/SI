#include "RealFileSystem.h"

#ifdef EMSCRIPTEN
#include "MRMesh/MRSerializer.h"
#include "emscripten.h"
#endif

namespace RealFileSystem
{

#ifdef EMSCRIPTEN

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdollar-in-identifier-extension"

class RealFileSystemFolder
{
public:
    static RealFileSystemFolder& instance()
    {
        static RealFileSystemFolder realFileSystemFolder;
        return realFileSystemFolder;
    }

    void init(
        const std::string& virtualFolderPath, const std::function<void()>& successCallback,
        const std::function<void( const std::optional<std::string>& error )>& failureCallback )
    {
        {
            std::lock_guard<std::mutex> lock( mutex_ );
            initSuccessCb_ = successCallback;
            initFailureCb_ = failureCallback;
        }
        callIoFilesFunction( "initDirectoryAccess", "emsInitDirectoryAccessCallback", virtualFolderPath );
    }

    void saveFile(
        const std::string& virtualFolderFileName,
        const std::function<void( const std::optional<std::string>& error )>& callback )
    {
        if ( callback )
        {
            std::lock_guard<std::mutex> lock( mutex_ );
            saveCb_[virtualFolderFileName] = callback;
        }
        callIoFilesFunction( "saveDirectoryFile", "emsSaveDirectoryFileCallback", virtualFolderFileName );
    }

    void readFile(
        const std::string& virtualFolderFileName,
        const std::function<void( const std::optional<std::string>& error )>& callback )
    {
        if ( callback )
        {
            std::lock_guard<std::mutex> lock( mutex_ );
            readCb_[virtualFolderFileName] = callback;
        }
        callIoFilesFunction( "readDirectoryFile", "emsReadDirectoryFileCallback", virtualFolderFileName );
    }

    void deleteFile(
        const std::string& virtualFolderFileName,
        const std::function<void( const std::optional<std::string>& error )>& callback )
    {
        if ( callback )
        {
            std::lock_guard<std::mutex> lock( mutex_ );
            deleteCb_[virtualFolderFileName] = callback;
        }
        callIoFilesFunction( "deleteDirectoryFile", "emsDeleteDirectoryFileCallback", virtualFolderFileName );
    }

    void onInitCompleted( const char* error, const char* )
    {
        const std::string errorStr = error;

        std::function<void()> initSuccessCb;
        std::function<void( const std::optional<std::string>& error )> initFailureCb;

        {
            std::lock_guard<std::mutex> lock( mutex_ );
            initSuccessCb = std::move( initSuccessCb_ );
            initFailureCb = std::move( initFailureCb_ );
        }

        if ( errorStr.empty() ? !initSuccessCb : !initFailureCb )
            return;

        if ( errorStr.empty() )
        {
            initSuccessCb();
        }
        else if ( const MR::Expected<Json::Value> expJson = MR::deserializeJsonValue( errorStr ) )
        {
            const Json::Value& errorJson = expJson.value();
            if ( errorJson["code"].isString() && errorJson["code"].asString() == "PickerAborted" )
            {
                initFailureCb( std::nullopt );
            }
            else
            {
                const std::string errorReason = errorJson["message"].isString()
                    ? errorJson["message"].asString()
                    : "Unknown error during real FS folder initialization";
                const std::string errorMessage = "Failed to init real folder: " + errorReason;
                initFailureCb( errorMessage );
            }
        }
        else
        {
            initFailureCb( "Failed to init real FS folder because of unknown error not in a json format: " + errorStr );
        }
    }

    void onSaveFileCompleted( const char* error, const char* virtualFolderFileName )
    {
        const std::string errorStr = error;
        const std::string virtualFolderFileNameStr = virtualFolderFileName;
        std::function<void( const std::optional<std::string>& error )> callback;

        {
            std::lock_guard<std::mutex> lock( mutex_ );
            auto it = saveCb_.find( virtualFolderFileNameStr );
            if ( it == saveCb_.end() )
            {
                return;
            }
            callback = std::move( it->second );
            saveCb_.erase( it );
        }

        if ( errorStr.empty() )
        {
            callback( std::nullopt );
        }
        else if ( const MR::Expected<Json::Value> expJson = MR::deserializeJsonValue( errorStr ) )
        {
            const Json::Value& errorJson = expJson.value();
            const std::string errorReason = errorJson["message"].isString()
                ? errorJson["message"].asString()
                : "Unknown error during saving file to a real FS folder";
            const std::string errorMessage = fmt::format(
                "Failed to save file to a real FS folder; file: {}, reason: {}", virtualFolderFileNameStr,
                errorReason );
            callback( errorMessage );
        }
        else
        {
            const std::string errorMessage = fmt::format(
                "Failed to save file to a real FS folder because of unknown error not in a json format; file: {}, errorString: {}",
                virtualFolderFileNameStr, errorStr );
            callback( errorMessage );
        }
    }

    void onReadFileCompleted( const char* error, const char* virtualFolderFileName )
    {
        const std::string errorStr = error;
        const std::string virtualFolderFileNameStr = virtualFolderFileName;
        std::function<void( const std::optional<std::string>& error )> callback;

        {
            std::lock_guard<std::mutex> lock( mutex_ );
            auto it = readCb_.find( virtualFolderFileNameStr );
            if ( it == readCb_.end() )
            {
                return;
            }
            callback = std::move( it->second );
            readCb_.erase( it );
        }

        if ( errorStr.empty() )
        {
            callback( std::nullopt );
        }
        else if ( const MR::Expected<Json::Value> expJson = MR::deserializeJsonValue( errorStr ) )
        {
            const Json::Value& errorJson = expJson.value();
            const std::string errorReason = errorJson["message"].isString()
                ? errorJson["message"].asString()
                : "Unknown error during reading file to a real FS folder";
            const std::string errorMessage = fmt::format(
                "Failed to read file from a real FS folder; file: {}, reason: {}", virtualFolderFileNameStr,
                errorReason );
            callback( errorMessage );
        }
        else
        {
            const std::string errorMessage = fmt::format(
                "Failed to read file from a real FS folder because of unknown error not in a json format; file: {}, errorString: {}",
                virtualFolderFileNameStr, errorStr );
            callback( errorMessage );
        }
    }

    void onDeleteFileCompleted( const char* error, const char* virtualFolderFileName )
    {
        const std::string errorStr = error;
        const std::string virtualFolderFileNameStr = virtualFolderFileName;
        std::function<void( const std::optional<std::string>& error )> callback;

        {
            std::lock_guard<std::mutex> lock( mutex_ );
            auto it = deleteCb_.find( virtualFolderFileNameStr );
            if ( it == deleteCb_.end() )
            {
                return;
            }
            callback = std::move( it->second );
            deleteCb_.erase( it );
        }

        if ( errorStr.empty() )
        {
            callback( std::nullopt );
        }
        else if ( const MR::Expected<Json::Value> expJson = MR::deserializeJsonValue( errorStr ) )
        {
            const Json::Value& errorJson = expJson.value();
            const std::string errorReason = errorJson["message"].isString()
                ? errorJson["message"].asString()
                : "Unknown error during deleting file to a real FS folder";
            const std::string errorMessage = fmt::format(
                "Failed to delete file from a real FS folder; file: {}, reason: {}", virtualFolderFileNameStr,
                errorReason );
            callback( errorMessage );
        }
        else
        {
            const std::string errorMessage = fmt::format(
                "Failed to delete file from a real FS folder because of unknown error not in a json format; file: {}, errorString: {}",
                virtualFolderFileNameStr, errorStr );
            callback( errorMessage );
        }
    }

    void clearCallbacks( const std::string& error )
    {
        std::vector<std::function<void( const std::optional<std::string>& error )>> deprecatedCbs;
        deprecatedCbs.reserve( saveCb_.size() + readCb_.size() + deleteCb_.size() );
        {
            std::lock_guard<std::mutex> lock( mutex_ );
            initSuccessCb_ = nullptr;
            if ( initFailureCb_ )
            {
                deprecatedCbs.push_back( initFailureCb_ );
                initFailureCb_ = nullptr;
            }
            for ( const auto& [key, value] : saveCb_ )
            {
                deprecatedCbs.push_back( value );
            }
            for ( const auto& [key, value] : readCb_ )
            {
                deprecatedCbs.push_back( value );
            }
            for ( const auto& [key, value] : deleteCb_ )
            {
                deprecatedCbs.push_back( value );
            }
            saveCb_.clear();
            readCb_.clear();
            deleteCb_.clear();
        }
        for ( const auto& cb : deprecatedCbs )
        {
            cb( error );
        }
    }
private:
    RealFileSystemFolder() = default;
    ~RealFileSystemFolder() = default;
    RealFileSystemFolder( const RealFileSystemFolder& ) = delete;
    RealFileSystemFolder& operator=( const RealFileSystemFolder& ) = delete;

    // a function of io_files_extend.js that throws or rejects still answers its callback, or the caller waits forever
    static void callIoFilesFunction( const char* jsFunctionName, const char* callbackName, const std::string& argument )
    {
        // clang-format off
        MAIN_THREAD_EM_ASM({
            var jsFunctionName = UTF8ToString($0);
            var callbackName = UTF8ToString($1);
            var argument = UTF8ToString($2);
            var reportFailure = function(error) {
                console.error("[WASM] " + jsFunctionName + ":", error);
                var errorJson = JSON.stringify({code: "IoFiles", message: String(error)});
                Module.ccall(callbackName, null, ["string", "string"], [errorJson, argument]);
            };
            try {
                Promise.resolve(window[jsFunctionName](argument)).catch(reportFailure);
            } catch (error) {
                reportFailure(error);
            }
        }, jsFunctionName, callbackName, argument.c_str() );
        // clang-format on
    }

    std::function<void()> initSuccessCb_;
    std::function<void( const std::optional<std::string>& error )> initFailureCb_;

    std::unordered_map<std::string, std::function<void( const std::optional<std::string>& error )>> saveCb_;
    std::unordered_map<std::string, std::function<void( const std::optional<std::string>& error )>> readCb_;
    std::unordered_map<std::string, std::function<void( const std::optional<std::string>& error )>> deleteCb_;

    std::mutex mutex_;
};

extern "C"
{
EMSCRIPTEN_KEEPALIVE int emsInitDirectoryAccessCallback( const char* error, const char* result )
{
    RealFileSystemFolder::instance().onInitCompleted( error, result );
    return 0;
}

EMSCRIPTEN_KEEPALIVE int emsSaveDirectoryFileCallback( const char* error, const char* result )
{
    RealFileSystemFolder::instance().onSaveFileCompleted( error, result );
    return 0;
}

EMSCRIPTEN_KEEPALIVE int emsReadDirectoryFileCallback( const char* error, const char* result )
{
    RealFileSystemFolder::instance().onReadFileCompleted( error, result );
    return 0;
}

EMSCRIPTEN_KEEPALIVE int emsDeleteDirectoryFileCallback( const char* error, const char* result )
{
    RealFileSystemFolder::instance().onDeleteFileCompleted( error, result );
    return 0;
}
}

#pragma clang diagnostic pop

void initRealFolder(
    const std::string& virtualFolderPath, const std::function<void()>& successCallback,
    const std::function<void( const std::optional<std::string>& error )>& failureCallback )
{
    RealFileSystemFolder::instance().init( virtualFolderPath, successCallback, failureCallback );
}

void saveToRealFolder(
    const std::string& virtualFolderFileName,
    const std::function<void( const std::optional<std::string>& error )>& callback )
{
    RealFileSystemFolder::instance().saveFile( virtualFolderFileName, callback );
}

void readFromRealFolder(
    const std::string& virtualFolderFileName,
    const std::function<void( const std::optional<std::string>& error )>& callback )
{
    RealFileSystemFolder::instance().readFile( virtualFolderFileName, callback );
}

void deleteInRealFolder(
    const std::string& virtualFolderFileName,
    const std::function<void( const std::optional<std::string>& error )>& callback )
{
    RealFileSystemFolder::instance().deleteFile( virtualFolderFileName, callback );
}

#else // no emscripten

void initRealFolder(
    [[maybe_unused]] const std::string& virtualFolderPath, const std::function<void()>& successCallback,
    [[maybe_unused]] const std::function<void( const std::optional<std::string>& error )>& failureCallback )
{
    if ( successCallback )
        successCallback();
}

void saveToRealFolder(
    [[maybe_unused]] const std::string& virtualFolderFileName,
    const std::function<void( const std::optional<std::string>& error )>& callback )
{
    if ( callback )
        callback( std::nullopt );
}

void readFromRealFolder(
    [[maybe_unused]] const std::string& virtualFolderFileName,
    const std::function<void( const std::optional<std::string>& error )>& callback )
{
    if ( callback )
        callback( std::nullopt );
}

void deleteInRealFolder(
    [[maybe_unused]] const std::string& virtualFolderFileName,
    const std::function<void( const std::optional<std::string>& error )>& callback )
{
    if ( callback )
        callback( std::nullopt );
}

#endif

} // namespace RealFileSystem
