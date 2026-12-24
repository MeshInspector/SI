#include "TestMainLoop.h"

#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/Threading.h"
#include "DataModelUtils/WebServices/Request.h"
#include "DataModelUtils/WebServices/RequestSending.h"

#include "Utils/WebLogger.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <gtest/gtest.h>
#include <tbb/task_group.h>

#ifdef _WIN32
#include <sdkddkver.h>
#endif
#pragma warning( push, 0 )
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <boost/beast/http.hpp>
#include <boost/interprocess/sync/file_lock.hpp>
#pragma warning( pop )

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// What request brings to server and what comes back, over real connection to local server

namespace
{

using Method = WebServices::Request::Method;
using Verb = boost::beast::http::verb;
using HttpRequest = boost::beast::http::request<boost::beast::http::string_body>;
using HttpResponse = boost::beast::http::response<boost::beast::http::string_body>;
using Tcp = boost::asio::ip::tcp;

constexpr std::chrono::seconds cGiveUpAfter{ 20 };
constexpr size_t cLargeBodySize = 8 * 1024 * 1024;

HttpResponse sAnswer( const int code, const std::string& body )
{
    HttpResponse answer( static_cast<boost::beast::http::status>( code ), 11 );
    answer.body() = body;
    answer.keep_alive( false );
    answer.prepare_payload();
    return answer;
}

// Takes one request and answers it; no answer given - keeps connection silent till client leaves
class LocalServer
{
public:
    explicit LocalServer( std::optional<HttpResponse> answer )
      : answer_( std::move( answer ) ),
        acceptor_( context_, Tcp::endpoint( boost::asio::ip::address_v4::loopback(), 0 ) ),
        port_( acceptor_.local_endpoint().port() )
    {
        serving_.run( [this] { serve_(); } );
    }

    ~LocalServer()
    {
        context_.stop();
        serving_.wait();
    }

    std::string url( const std::string& path ) const { return "http://127.0.0.1:" + std::to_string( port_ ) + path; }

    // Request as it came; to be asked once it is answered
    const HttpRequest& received()
    {
        serving_.wait();
        return received_;
    }

    // Whether request has come by now; waits for nothing
    bool wasAsked() const { return asked_; }
private:
    void serve_()
    {
        Tcp::socket socket( context_ );
        bool accepted = false;
        acceptor_.async_accept( socket, [&accepted]( const boost::system::error_code& error ) { accepted = !error; } );
        context_.run_for( cGiveUpAfter );
        if ( !accepted )
            return;

        boost::system::error_code error;
        boost::beast::flat_buffer buffer;
        boost::beast::http::read( socket, buffer, received_, error );
        if ( error )
            return;
        asked_ = true;
        if ( answer_ )
        {
            boost::beast::http::write( socket, *answer_, error );
            socket.shutdown( Tcp::socket::shutdown_send, error );
        }
        char rest = 0;
        socket.read_some( boost::asio::buffer( &rest, 1 ), error );
    }

    std::optional<HttpResponse> answer_;
    HttpRequest received_;
    std::atomic<bool> asked_ = false;
    boost::asio::io_context context_;
    Tcp::acceptor acceptor_;
    unsigned short port_ = 0;
    tbb::task_group serving_;
};

WebServices::Response sSend( WebServices::Request request )
{
    return WebServices::sendRequestAndWait( std::move( request ), {} );
}

// Runs what is posted to main thread, this one, until response comes or test gives up
void sDrainUntil( const std::optional<WebServices::Response>& response )
{
    const auto giveUpAt = std::chrono::steady_clock::now() + cGiveUpAfter;
    while ( !response && std::chrono::steady_clock::now() < giveUpAt )
        testMainLoop()->drain( std::chrono::milliseconds( 10 ) );
}

// What web log got of request answered with code
size_t sWebLogLines( const int code, const bool ofWebLog )
{
    auto& webLog = Logs::WebLogger::instance();
    webLog.extractBatch( 1 );
    LocalServer server( sAnswer( code, "{}" ) );
    WebServices::Request request( server.url( "/v1/cases" ) );
    request.setOfWebLog( ofWebLog );
    EXPECT_EQ( sSend( std::move( request ) ).code, code );
    return webLog.extractBatch( 1 ).size();
}

// Ends process, as application cannot be asked to go on after stop: 0 - server got request, 1 - it did not
void sSendAfterStop( const bool sentAtExit )
{
    LocalServer server( sAnswer( 200, "{}" ) );
    Threading::requestStop();
    WebServices::sendRequestWithoutWaiting(
        WebServices::Request( server.url( "/v1/auth/logout" ) ), { .sentAtExit = sentAtExit }, {} );
    Threading::waitBackground();
    std::_Exit( server.wasAsked() ? 0 : 1 );
}

std::string sReadFile( const std::filesystem::path& path )
{
    std::ifstream file( path, std::ios::binary );
    return { std::istreambuf_iterator<char>( file ), std::istreambuf_iterator<char>() };
}

// Zero byte and line ends: lost, if file or body is treated as text
std::string sBinaryContent()
{
    return std::string( "a\0b\r\nc\nd\x1a", 9 ) + "end";
}

} // namespace

TEST( ServerRequest, MethodIsTheOneSet )
{
    const std::vector<std::pair<Method, Verb>> methods = {
        { Method::Get, Verb::get },
        { Method::Post, Verb::post },
        { Method::Patch, Verb::patch },
        { Method::Put, Verb::put },
        { Method::Delete, Verb::delete_ } };
    for ( const auto& [method, verb] : methods )
    {
        LocalServer server( sAnswer( 200, "{}" ) );
        WebServices::Request request( server.url( "/v1/cases" ) );
        request.setMethod( method );
        EXPECT_EQ( sSend( std::move( request ) ).code, 200 );
        EXPECT_EQ( server.received().method(), verb );
    }
}

TEST( ServerRequest, IsGetUnlessToldOtherwise )
{
    LocalServer server( sAnswer( 200, "{}" ) );
    sSend( WebServices::Request( server.url( "/v1/cases" ) ) );
    EXPECT_EQ( server.received().method(), Verb::get );
    EXPECT_EQ( server.received().target(), "/v1/cases" );
}

TEST( ServerRequest, HeadersParametersAndBodyReachServer )
{
    LocalServer server( sAnswer( 200, "{}" ) );
    WebServices::Request request( server.url( "/v1/cases" ) );
    request.setMethod( Method::Post );
    request.setHeaders( { { "Authorization", "Bearer abc" }, { "Content-Type", "application/json" } } );
    request.setParameters( { { "search", "a b&c" } } );
    request.setBody( R"({ "id": 7 })" );
    sSend( std::move( request ) );

    const auto& received = server.received();
    EXPECT_EQ( received["Authorization"], "Bearer abc" );
    EXPECT_EQ( received["Content-Type"], "application/json" );
    EXPECT_EQ( received.target(), "/v1/cases?search=a%20b%26c" );
    EXPECT_EQ( received.body(), R"({ "id": 7 })" );
}

TEST( ServerRequest, HeaderIsAddedToThoseSetBefore )
{
    LocalServer server( sAnswer( 200, "{}" ) );
    WebServices::Request request( server.url( "/v1/cases" ) );
    EXPECT_TRUE( request.getHeaders().empty() );
    request.setHeaders( { { "Authorization", "Bearer abc" } } );
    auto headers = request.getHeaders();
    headers["X-Trace"] = "7";
    request.setHeaders( std::move( headers ) );
    sSend( std::move( request ) );

    const auto& received = server.received();
    EXPECT_EQ( received["Authorization"], "Bearer abc" );
    EXPECT_EQ( received["X-Trace"], "7" );
}

TEST( ServerRequest, ResponseHoldsUrlCodeAndText )
{
    LocalServer server( sAnswer( 200, R"({ "id": 7 })" ) );
    const auto url = server.url( "/v1/cases" );
    const auto response = sSend( WebServices::Request( url ) );
    EXPECT_EQ( response.url, url );
    EXPECT_EQ( response.code, 200 );
    EXPECT_EQ( response.text, R"({ "id": 7 })" );
    EXPECT_TRUE( response.error.empty() ) << response.error;
    EXPECT_FALSE( response.requestStillRunning );
}

TEST( ServerRequest, RefusalOfServerIsResponseWithItsText )
{
    LocalServer server( sAnswer( 404, R"({ "message": "no case" })" ) );
    const auto response = sSend( WebServices::Request( server.url( "/v1/cases/1" ) ) );
    EXPECT_EQ( response.code, 404 );
    EXPECT_EQ( response.text, R"({ "message": "no case" })" );
}

TEST( ServerRequest, FileIsSentByteForByte )
{
    const MR::UniqueTemporaryFolder folder;
    const std::filesystem::path path = folder / "input.bin";
    std::ofstream( path, std::ios::binary ) << sBinaryContent();

    LocalServer server( sAnswer( 200, "" ) );
    WebServices::Request request( server.url( "/upload" ) );
    request.setMethod( Method::Put );
    request.setInputPath( path );
    EXPECT_EQ( sSend( std::move( request ) ).code, 200 );
    EXPECT_EQ( server.received().body(), sBinaryContent() );
}

TEST( ServerRequest, ResponseIsWrittenToFileByteForByte )
{
    const MR::UniqueTemporaryFolder folder;
    const std::filesystem::path path = folder / "output.bin";

    LocalServer server( sAnswer( 200, sBinaryContent() ) );
    WebServices::Request request( server.url( "/download" ) );
    request.setOutputPath( path );
    const auto response = sSend( std::move( request ) );
    EXPECT_EQ( response.code, 200 );
    EXPECT_TRUE( response.text.empty() );
    EXPECT_EQ( sReadFile( path ), sBinaryContent() );
}

TEST( ServerRequest, InputFileThatIsNotThereIsNamedInError )
{
    const MR::UniqueTemporaryFolder folder;
    WebServices::Request request( "http://127.0.0.1/upload" );
    request.setMethod( Method::Put );
    request.setInputPath( folder / "missing.bin" );
    const auto response = sSend( std::move( request ) );
    EXPECT_EQ( response.code, 0 );
    EXPECT_NE( response.error.find( "missing.bin" ), std::string::npos ) << response.error;
    EXPECT_TRUE( response.localFileFailed );
}

TEST( ServerRequest, OutputFileThatCannotBeCreatedIsNamedInError )
{
    const MR::UniqueTemporaryFolder folder;
    WebServices::Request request( "http://127.0.0.1/download" );
    request.setOutputPath( folder / "no such folder" / "output.bin" );
    const auto response = sSend( std::move( request ) );
    EXPECT_EQ( response.code, 0 );
    EXPECT_NE( response.error.find( "output.bin" ), std::string::npos ) << response.error;
    EXPECT_TRUE( response.localFileFailed );
}

#ifdef _WIN32
// Windows opens file whose bytes are locked, and fails to read and write it
TEST( ServerRequest, InputFileThatCannotBeReadIsNotSentEmpty )
{
    const MR::UniqueTemporaryFolder folder;
    const std::filesystem::path path = folder / "input.bin";
    std::ofstream( path, std::ios::binary ) << sBinaryContent();
    boost::interprocess::file_lock lock( path.c_str() );
    ASSERT_TRUE( lock.try_lock() );

    WebServices::Request request( "http://127.0.0.1/upload" );
    request.setMethod( Method::Put );
    request.setInputPath( path );
    const auto response = sSend( std::move( request ) );
    EXPECT_EQ( response.code, 0 );
    EXPECT_EQ( response.error.find( "Cannot read file" ), 0 ) << response.error;
}

TEST( ServerRequest, DownloadThatCannotBeWrittenIsNoSuccess )
{
    const MR::UniqueTemporaryFolder folder;
    const std::filesystem::path path = folder / "output.bin";
    std::ofstream( path, std::ios::binary ) << "old";
    boost::interprocess::file_lock lock( path.c_str() );
    ASSERT_TRUE( lock.try_lock() );

    // short body stays in buffer till file is closed
    LocalServer server( sAnswer( 200, sBinaryContent() ) );
    WebServices::Request request( server.url( "/download" ) );
    request.setOutputPath( path );
    const auto response = sSend( std::move( request ) );
    EXPECT_EQ( response.code, 0 );
    EXPECT_EQ( response.error.find( "Cannot write file" ), 0 ) << response.error;
    EXPECT_TRUE( response.localFileFailed );
}

TEST( ServerRequest, DownloadStopsAtFirstFailedWrite )
{
    const MR::UniqueTemporaryFolder folder;
    const std::filesystem::path path = folder / "output.bin";
    std::ofstream( path, std::ios::binary ) << "old";
    boost::interprocess::file_lock lock( path.c_str() );
    ASSERT_TRUE( lock.try_lock() );

    LocalServer server( sAnswer( 200, std::string( cLargeBodySize, 'x' ) ) );
    WebServices::Request request( server.url( "/download" ) );
    request.setOutputPath( path );
    const auto response = sSend( std::move( request ) );
    EXPECT_EQ( response.code, 0 );
    EXPECT_EQ( response.error.find( "Cannot write file" ), 0 ) << response.error;
    EXPECT_TRUE( response.localFileFailed );
}
#endif

TEST( ServerRequest, OnlyFailureGoesToWebLog )
{
    EXPECT_EQ( sWebLogLines( 200, false ), 0 );
    EXPECT_EQ( sWebLogLines( 404, false ), 1 );
}

TEST( ServerRequest, TransferCutShortIsFailureForWebLog )
{
    auto answer = sAnswer( 200, "{}" );
    answer.content_length( 100 );
    LocalServer server( std::move( answer ) );
    auto& webLog = Logs::WebLogger::instance();
    webLog.extractBatch( 1 );
    const auto response = sSend( WebServices::Request( server.url( "/v1/cases" ) ) );
    EXPECT_FALSE( response.error.empty() );
    EXPECT_FALSE( response.localFileFailed );
    EXPECT_EQ( webLog.extractBatch( 1 ).size(), 1 );
}

TEST( ServerRequest, FailureOfWebLogItselfStaysOutOfIt )
{
    EXPECT_EQ( sWebLogLines( 500, true ), 0 );
}

TEST( ServerRequest, DownloadReportsProgress )
{
    LocalServer server( sAnswer( 200, std::string( cLargeBodySize, 'x' ) ) );
    std::vector<float> reported;
    WebServices::Request request( server.url( "/download" ) );
    request.setDownloadProgressCallback(
        [&reported]( const float progress )
        {
            reported.push_back( progress );
            return true;
        } );
    const auto response = sSend( std::move( request ) );
    EXPECT_EQ( response.text.size(), cLargeBodySize );
    ASSERT_FALSE( reported.empty() );
    EXPECT_TRUE( std::is_sorted( reported.begin(), reported.end() ) );
    EXPECT_GE( reported.front(), 0.f );
    EXPECT_LE( reported.back(), 1.f );
}

TEST( ServerRequest, ProgressThatReturnsFalseStopsDownload )
{
    LocalServer server( sAnswer( 200, std::string( cLargeBodySize, 'x' ) ) );
    WebServices::Request request( server.url( "/download" ) );
    request.setDownloadProgressCallback( []( const float ) { return false; } );
    const auto response = sSend( std::move( request ) );
    EXPECT_FALSE( response.error.empty() );
    EXPECT_LT( response.text.size(), cLargeBodySize );
}

TEST( ServerRequest, SilentServerIsGivenUpByTimeout )
{
    LocalServer server( std::nullopt );
    WebServices::Request request( server.url( "/v1/cases" ) );
    request.setTimeout( 300 );
    const auto startedAt = std::chrono::steady_clock::now();
    const auto response = sSend( std::move( request ) );
    EXPECT_LT( std::chrono::steady_clock::now() - startedAt, std::chrono::seconds( 5 ) );
    EXPECT_EQ( response.code, 0 );
    EXPECT_FALSE( response.error.empty() );
}

TEST( ServerRequest, NobodyListeningIsErrorWithoutCode )
{
    std::string url;
    {
        const LocalServer server( std::nullopt );
        url = server.url( "/v1/cases" );
    }
    const auto response = sSend( WebServices::Request( url ) );
    EXPECT_EQ( response.code, 0 );
    EXPECT_FALSE( response.error.empty() );
}

TEST( ServerRequest, WithoutUrlIsNotSent )
{
    const auto response = sSend( WebServices::Request() );
    EXPECT_EQ( response.code, 0 );
    EXPECT_FALSE( response.error.empty() );
}

TEST( ServerRequest, ResponseNobodyWaitsForComesOnMainThread )
{
    LocalServer server( sAnswer( 200, R"({ "id": 7 })" ) );
    std::optional<WebServices::Response> response;
    bool onMainThread = false;
    WebServices::sendRequestWithoutWaiting(
        WebServices::Request( server.url( "/v1/cases" ) ), {},
        [&response, &onMainThread]( const WebServices::Response& received )
        {
            onMainThread = Threading::isMainThread();
            response = received;
        } );
    EXPECT_FALSE( response.has_value() );
    sDrainUntil( response );
    ASSERT_TRUE( response.has_value() );
    EXPECT_TRUE( onMainThread );
    EXPECT_EQ( response->code, 200 );
    EXPECT_EQ( response->text, R"({ "id": 7 })" );
}

TEST( ServerRequest, AsyncRequestIsGivenUpByItsTimeout )
{
    LocalServer server( std::nullopt );
    std::optional<WebServices::Response> response;
    WebServices::sendRequestAsync(
        WebServices::Request( server.url( "/v1/cases" ) ), 300,
        [&response]( const WebServices::Response& received ) { response = received; } );
    EXPECT_FALSE( response.has_value() );
    sDrainUntil( response );
    ASSERT_TRUE( response.has_value() );
    EXPECT_EQ( response->code, 0 );
    EXPECT_FALSE( response->error.empty() );
}

// Stop is never undone, so each case has process of its own
TEST( ServerRequest, RequestOfExitIsSentAfterStop )
{
    EXPECT_EXIT( sSendAfterStop( true ), testing::ExitedWithCode( 0 ), "" );
}

TEST( ServerRequest, OtherRequestIsNotSentAfterStop )
{
    EXPECT_EXIT( sSendAfterStop( false ), testing::ExitedWithCode( 1 ), "" );
}
