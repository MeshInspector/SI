#include "RemoteController.h"

#include "Processor.h"
#include "RemoteUtils.h"

// Required to defer JS callbacks out of PostDraw callback context.
// Without this deferral we hit re-entrant rendering in browser:
// "Recursive draw call is not allowed".
#include "MRViewer/MRCommandLoop.h"

RemoteController& RemoteController::instance()
{
    static RemoteController controller;
    return controller;
}

RemoteController::~RemoteController()
{
    processors_.clear();
}

Json::Value RemoteController::getState( const std::string& processorName )
{
    if ( !initialized_ )
    {
        return RemoteUtils::errorJson( "Wasm not ready! Viewer not initialized" );
    }
    auto pluginInstance = findProcessor_( processorName );
    if ( !pluginInstance )
    {
        return RemoteUtils::errorJson();
    }

    return pluginInstance->getState();
};

std::vector<std::string> RemoteController::availableProcessors() const
{
    std::vector<std::string> processors;
    processors.reserve( processors_.size() );

    for ( auto& iter : processors_ )
    {
        processors.push_back( iter.first );
    }

    return processors;
}

Json::Value RemoteController::availableProcessorsJson() const
{
    Json::Value processors;

    for ( auto& iter : processors_ )
    {
        processors.append( iter.first );
    }

    return processors;
}

Json::Value RemoteController::setUpdateListener( std::function<void( std::vector<std::string> )> callback )
{
    callback_ = callback;
    if ( callback_ )
    {
        connect( MR::Viewer::instance() );
    }
    else
    {
        disconnect();
    }

    MR::Viewer::instanceRef().enableGlobalHistory( true );

    for ( auto& [processorName, pointer] : processors_ )
    {
        if ( callback_ )
        {
            pointer->setUpdateCallback( [this, processorName]() { processorStatesChanged_[processorName] = true; } );
            Logs::trace( "C++ ::  Register callback for {}", processorName );
        }
        else
        {
            pointer->setUpdateCallback( {} );
        }
    }

    return RemoteUtils::okJson();
};

Json::Value RemoteController::action( const std::string& json )
{
    Json::Value root;
    Json::Reader reader;

    // parse incoming json
    if ( !reader.parse( json, root ) )
    {
        Logs::error( "State parsing was failed." );
        return RemoteUtils::errorJson();
    }
    auto processorName = root[RemoteUtils::ProcessorTagName].asString();
    if ( auto processor = findProcessor_( processorName ) )
    {
        auto result = processor->action( root );
        MR::getViewerInstance().incrementForceRedrawFrames( 2, true );
        MR::getViewerInstance().postEmptyEvent();
        return result;
    }

    return RemoteUtils::errorJson();
}

void RemoteController::registerProcessor( Processor* processor )
{
    if ( processor )
    {
        const auto& name = processor->name();
        if ( !name.empty() )
        {
            processors_[name] = processor;
            processorStatesChanged_[name] = false;
        }
    }
}

void RemoteController::postDraw_()
{
    if ( !callback_ )
    {
        return;
    }
    if ( !initialized_ )
    {
        initialized_ = true;
        const auto processors = availableProcessors();
        // Do not call JS callback directly from postDraw_.
        // Calling it inline can trigger JS -> WASM actions during the same draw,
        // which caused recursive draw stack overflow in browser.
        MR::CommandLoop::appendCommand(
            [this, processors]
            {
                if ( callback_ )
                    callback_( processors );
            },
            MR::CommandLoop::StartPosition::AfterWindowAppear );
        return;
    }
    std::vector<std::string> stateChangedProcessors;
    for ( const auto& [processorName, stateChanged] : processorStatesChanged_ )
    {
        if ( stateChanged )
        {
            processorStatesChanged_[processorName] = false;
            stateChangedProcessors.push_back( processorName );
        }
    }

    if ( !stateChangedProcessors.empty() )
    {
        // Same deferral for regular updates: keep remote notifications outside
        // active draw pass to avoid re-entrant render path.
        MR::CommandLoop::appendCommand(
            [this, stateChangedProcessors]
            {
                if ( callback_ )
                    callback_( stateChangedProcessors );
            },
            MR::CommandLoop::StartPosition::AfterWindowAppear );
    }
}
Processor* RemoteController::findProcessor_( const std::string& processorName ) const
{
    auto pluginIter = processors_.find( processorName );
    if ( pluginIter == processors_.end() || !pluginIter->second )
    {
        Logs::error( "Plugin {} wasn't found", processorName );
    }

    return pluginIter->second;
}

#ifdef EMSCRIPTEN

#include <emscripten/bind.h>
#include <emscripten/em_asm.h>
#include <emscripten/emscripten.h>
#include <emscripten/val.h>

using namespace emscripten;

class WebRemoteController
{
public:
    val getState( const std::string& plugin )
    {
        return val( RemoteController::instance().getState( plugin ).toStyledString() );
    };

    val availableProcessors() const { return val( RemoteController::instance().availableProcessors() ); }

    void setUpdateListener( val callback )
    {
        // wrap emscrtipten::val to the std::function
        auto updateCallback = [callback]( std::vector<std::string> pluginList )
        {
            callback( val( pluginList ) );
        };
        RemoteController::instance().setUpdateListener( updateCallback );
    };

    void removeUpdateListener() { RemoteController::instance().setUpdateListener( {} ); };

    val action( const std::string& json )
    {
        return val( RemoteController::instance().action( json ).toStyledString() );
    }
};

WebRemoteController* remoteControllerInstance()
{
    static WebRemoteController instance;
    return &instance;
}

// In JS calling new Module.WasmController() returns promise that is pending forever
// So we should decide how to workaround asyncify+pthreads composition for calling from JS.
EMSCRIPTEN_BINDINGS( WebRemoteController )
{
    register_vector<std::string>( "StringList" );
    class_<WebRemoteController>( "WasmController" )
        .constructor( &remoteControllerInstance, allow_raw_pointers() )
        .function( "availableProcessors", &WebRemoteController::availableProcessors )
        .function( "getState", &WebRemoteController::getState )
        .function( "action", &WebRemoteController::action )
        .function( "setUpdateListener", &WebRemoteController::setUpdateListener )
        .function( "removeUpdateListener", &WebRemoteController::removeUpdateListener );
}

extern "C"
{
inline const char* cstr( const std::string& message )
{
    auto buffer = (char*)malloc( message.length() + 1 );
    buffer[message.length()] = '\0';
    memcpy( buffer, message.data(), message.length() );

    return buffer;
}

void notifyRemoteUpdateOnMainThread( const std::vector<std::string>& processorNames )
{
    Json::Value list;
    for ( const auto& name : processorNames )
        list.append( name );

    const std::string payload = list.toStyledString();
    const char* payloadCStr = cstr( payload );
// Emscripten inline JS uses $0 argument syntax by design.
#pragma clang diagnostic ignored "-Wdollar-in-identifier-extension"
    // Execute callback on the browser main thread asynchronously.
    // Without main-thread proxying we observed worker-side JS failures
    // (e.g. "localStorage is not defined"), and without async dispatch
    // callback could stay in the same call stack and recurse into rendering.
    // clang-format off
    // This is JavaScript, not C++: clang-format splits `!==` and `===` into `!= =` and `== =`,
    // which only fails much later, when emscripten parses the generated .js.
    MAIN_THREAD_ASYNC_EM_ASM( {
        const payloadPtr = $0;
        const payload = UTF8ToString( payloadPtr );
        // cstr() allocates with malloc; free exactly once in JS after decode.
        _free( payloadPtr );
        let parsed = [];
        try
        {
            parsed = JSON.parse( payload );
        }
        catch ( e )
        {}

        if ( typeof Module !== 'undefined' && typeof Module.onRemoteUpdate === 'function' )
            Module.onRemoteUpdate( parsed, payload );
        if ( typeof window !== 'undefined' && typeof window.onRemoteUpdate === 'function' )
            window.onRemoteUpdate( parsed, payload );
    }, payloadCStr );
    // clang-format on
}

EMSCRIPTEN_KEEPALIVE
int setRemoteUpdateListenerEnabled( int enabled )
{
    if ( enabled )
    {
        // JS side explicitly enables/disables listener via ccall.
        // This avoids relying on embind constructor/listener wiring, which
        // was unstable in asyncify+pthreads setup (constructor promise stalled).
        auto updateCallback = []( const std::vector<std::string>& processorNames )
        {
            notifyRemoteUpdateOnMainThread( processorNames );
        };
        RemoteController::instance().setUpdateListener( updateCallback );
    }
    else
    {
        RemoteController::instance().setUpdateListener( {} );
    }

    return 1;
}

EMSCRIPTEN_KEEPALIVE
const char* getProcessorState( const char* procName )
{
    return cstr( RemoteController::instance().getState( std::string( procName ) ).toStyledString() );
};

EMSCRIPTEN_KEEPALIVE
const char* getEcho( const char* message )
{
    return cstr( message );
};

EMSCRIPTEN_KEEPALIVE
const char* executeCommand( const char* json )
{
    return cstr( RemoteController::instance().action( json ).toStyledString() );
};

EMSCRIPTEN_KEEPALIVE
const char* getAvailableProcessors()
{
    return cstr( RemoteController::instance().availableProcessorsJson().toStyledString() );
};
}

#endif
