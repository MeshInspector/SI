#include "WindowsRootCertificates.h"

#ifdef _WIN32

#include <windows.h>
#include <winhttp.h>

#include <memory>
#include <mutex>

namespace
{

constexpr int cTimeoutMs = 5000;

struct WinHttpHandleCloser
{
    void operator()( HINTERNET handle ) const { WinHttpCloseHandle( handle ); }
};
using WinHttpHandle = std::unique_ptr<void, WinHttpHandleCloser>;

void verifyThroughSchannel( const std::wstring& host, const INTERNET_PORT port, const std::string& hostForLog )
{
    const WinHttpHandle session( WinHttpOpen(
        L"SmileInspector", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0 ) );
    if ( !session )
    {
        Logs::warn( "Root certificate check of {}: WinHttpOpen failed, error {}", hostForLog, GetLastError() );
        return;
    }
    WinHttpSetTimeouts( session.get(), cTimeoutMs, cTimeoutMs, cTimeoutMs, cTimeoutMs );

    const WinHttpHandle connection( WinHttpConnect( session.get(), host.c_str(), port, 0 ) );
    if ( !connection )
    {
        Logs::warn( "Root certificate check of {}: WinHttpConnect failed, error {}", hostForLog, GetLastError() );
        return;
    }

    const WinHttpHandle request( WinHttpOpenRequest(
        connection.get(), L"HEAD", L"/", nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE ) );
    if ( !request )
    {
        Logs::warn( "Root certificate check of {}: WinHttpOpenRequest failed, error {}", hostForLog, GetLastError() );
        return;
    }

    if ( WinHttpSendRequest( request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0 ) )
        Logs::info( "Root certificate check of {}: Windows trusts the server", hostForLog );
    else
        Logs::warn(
            "Root certificate check of {}: Windows could not verify the server either, error {}", hostForLog,
            GetLastError() );
}

} // namespace

namespace WebServices
{

void fetchMissingWindowsRootCertificate( const std::string& url )
{
    const std::wstring wideUrl = MR::utf8ToWide( url.substr( 0, url.find_first_of( "?#" ) ).c_str() );

    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof( parts );
    parts.dwSchemeLength = DWORD( -1 );
    parts.dwHostNameLength = DWORD( -1 );
    if ( !WinHttpCrackUrl( wideUrl.c_str(), 0, 0, &parts ) || parts.nScheme != INTERNET_SCHEME_HTTPS )
        return;

    const std::wstring host( parts.lpszHostName, parts.dwHostNameLength );
    const std::wstring key = host + L":" + std::to_wstring( parts.nPort );

    static std::mutex mutex;
    static std::map<std::wstring, std::shared_ptr<std::once_flag>> checkedHosts;
    std::shared_ptr<std::once_flag> once;
    {
        std::lock_guard lock( mutex );
        auto& slot = checkedHosts[key];
        if ( !slot )
            slot = std::make_shared<std::once_flag>();
        once = slot;
    }

    std::call_once( *once, [&] { verifyThroughSchannel( host, parts.nPort, MR::wideToUtf8( key.c_str() ) ); } );
}

} // namespace WebServices

#else

namespace WebServices
{

void fetchMissingWindowsRootCertificate( const std::string& )
{}

} // namespace WebServices

#endif
