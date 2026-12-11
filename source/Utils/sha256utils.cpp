#include "sha256utils.h"
#include <memory>

#ifndef EMSCRIPTEN
#include "openssl/evp.h"
#else // !EMSCRIPTEN
#include "mbedtls/sha256.h"
#endif
#include "Logs.h"

std::optional<std::string> getSHA256File( const std::filesystem::path& path )
{
    std::ifstream fileStream( path, std::ios_base::in | std::ios_base::binary );

    if ( !fileStream )
    {
        return std::nullopt;
    }

    SHA256Accumulator accum;

    if ( !accum.init() )
    {
        Logs::error( "Failed to init sha256 accumulator" );
        return std::nullopt;
    }

    char buf[1024];

    while ( fileStream.good() )
    {
        fileStream.read( buf, sizeof( buf ) );
        auto count = fileStream.gcount();
        if ( !accum.addData( buf, count ) )
        {
            Logs::error( "Failed to add data to accumulator, dataSize: {}", count );
            return std::nullopt;
        }
    }

    auto mayBeHash = accum.finalize();
    if ( !mayBeHash.has_value() )
    {
        Logs::error( "Failed to get hash from sha256 accumulator" );
    }

    return mayBeHash;
}

bool checksumMatches( const std::filesystem::path& path, const std::string& checksum )
{
    if ( checksum.empty() )
        return true;

    const auto actual = getSHA256File( path );
    return actual && *actual == checksum;
}

std::optional<std::string> calculateSHA256( const void* const memoryContent, const size_t contentLength )
{
    SHA256Accumulator accum;

    if ( !accum.init() )
    {
        Logs::error( "Failed to init sha256 accumulator" );
        return std::nullopt;
    }

    if ( !accum.addData( memoryContent, contentLength ) )
    {
        Logs::error( "Failed to add data sha256 accumulator, dataSize: {}", contentLength );
        return std::nullopt;
    }

    auto mayBeHash = accum.finalize();
    if ( !mayBeHash.has_value() )
    {
        Logs::error( "Failed to get hash from sha256 accumulator" );
    }

    return mayBeHash;
}

std::optional<std::string> calculateSHA256( const std::vector<std::byte>& content )
{
    const void* data = content.data();
    const size_t size = content.size();
    return calculateSHA256( data, size );
}

struct SHA256Accumulator::ImplementationWrapper
{
#ifndef EMSCRIPTEN
    ImplementationWrapper() : ctx( EVP_MD_CTX_new(), &EVP_MD_CTX_free ) {}
    ~ImplementationWrapper() = default;
    bool init() { return EVP_DigestInit_ex( ctx.get(), EVP_sha256(), nullptr ) == 1; }

    bool addData( const void* const memoryContent, const size_t contentLength )
    {
        return EVP_DigestUpdate( ctx.get(), memoryContent, contentLength ) == 1;
    }

    bool finalize( unsigned char* hash, unsigned int* hashLen )
    {
        return EVP_DigestFinal_ex( ctx.get(), hash, hashLen ) == 1;
    }

    std::unique_ptr<EVP_MD_CTX, void ( * )( EVP_MD_CTX* ctx )> ctx;
#else
    ImplementationWrapper() = default;
    ~ImplementationWrapper() { mbedtls_sha256_free( &ctx ); }

    bool init()
    {
        mbedtls_sha256_init( &ctx );
        return mbedtls_sha256_starts( &ctx, 0 ) == 0;
    }

    bool addData( const void* const memoryContent, const size_t contentLength )
    {
        return mbedtls_sha256_update( &ctx, static_cast<const unsigned char*>( memoryContent ), contentLength ) == 0;
    }

    bool finalize( unsigned char* hash ) { return mbedtls_sha256_finish( &ctx, hash ) == 0; }

    mbedtls_sha256_context ctx;
#endif
};

SHA256Accumulator::SHA256Accumulator()
{
    implPtr_ = std::make_unique<ImplementationWrapper>();
}

SHA256Accumulator::~SHA256Accumulator() = default;

bool SHA256Accumulator::init()
{
    if ( !implPtr_->init() )
    {
        Logs::error( "Failed to init sha256 context" );
        return false;
    }

    return true;
}

bool SHA256Accumulator::addData( const void* const memoryContent, const size_t contentLength )
{
    if ( !implPtr_->addData( memoryContent, contentLength ) )
    {
        Logs::error( "Failed to update sha256 context; dataSize: {}", contentLength );
        return false;
    }
    return true;
}

static std::string sMakeHashStr( const unsigned char hash[], const unsigned int hashLen )
{
    std::ostringstream ss;
    for ( unsigned int i = 0; i < hashLen; ++i )
    {
        ss << std::hex << std::setw( 2 ) << std::setfill( '0' ) << (int)hash[i];
    }

    return ss.str();
}

std::optional<std::string> SHA256Accumulator::finalize()
{
#ifndef EMSCRIPTEN
    unsigned int hashLen = 0;
    unsigned char hash[EVP_MAX_MD_SIZE];
    if ( !implPtr_->finalize( hash, &hashLen ) )
    {
        Logs::error( "Failed to finalize sha256 context" );
        return std::nullopt;
    }
#else
    unsigned char hash[32];
    unsigned int hashLen = sizeof( hash );
    if ( !implPtr_->finalize( hash ) )
    {
        Logs::error( "Failed to finalize SHA-256 context" );
        return std::nullopt;
    }
#endif

    return sMakeHashStr( hash, hashLen );
    std::ostringstream ss;
    for ( unsigned int i = 0; i < hashLen; ++i )
    {
        ss << std::hex << std::setw( 2 ) << std::setfill( '0' ) << (int)hash[i];
    }

    return ss.str();
}
