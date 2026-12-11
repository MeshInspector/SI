#include "Compression.h"

#include <zlib.h>

#include <limits>
#include <stdexcept>

namespace MLHelpers::ZlibCompression
{

// This needs to be added to the "window bits" parameter to enable GZIP.
static int zlib_gzip_window_bits_delta = 16;

// This is copy-pasted from zlib's `compress()`, with slightly modified init.
static int compressGzip( Bytef* dest, uLongf* destLen, const Bytef* source, uLong sourceLen )
{
    z_stream stream;
    int err;
    const uInt max = (uInt)-1;
    uLong left;

    left = *destLen;
    *destLen = 0;

    stream.zalloc = (alloc_func)0;
    stream.zfree = (free_func)0;
    stream.opaque = (voidpf)0;

    err = deflateInit2(
        &stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, MAX_WBITS + zlib_gzip_window_bits_delta, 8, Z_DEFAULT_STRATEGY );
    if ( err != Z_OK )
        return err;

    stream.next_out = dest;
    stream.avail_out = 0;
    stream.next_in = (z_const Bytef*)source;
    stream.avail_in = 0;

    do
    {
        if ( stream.avail_out == 0 )
        {
            stream.avail_out = left > (uLong)max ? max : (uInt)left;
            left -= stream.avail_out;
        }
        if ( stream.avail_in == 0 )
        {
            stream.avail_in = sourceLen > (uLong)max ? max : (uInt)sourceLen;
            sourceLen -= stream.avail_in;
        }
        err = deflate( &stream, sourceLen ? Z_NO_FLUSH : Z_FINISH );
    }
    while ( err == Z_OK );

    *destLen = stream.total_out;
    deflateEnd( &stream );
    return err == Z_STREAM_END ? Z_OK : err;
}

std::size_t compressMaxBufSize( std::size_t srcSize, Mode mode )
{
    if ( srcSize > std::numeric_limits<uLong>::max() )
        throw std::runtime_error( "The input buffer size is too large for ZLIB." );
    // I'm unsure if `+zlib_gzip_window_bits_delta` is needed here, but it doesn't hurt.
    return compressBound( uLong( srcSize ) + ( mode == Mode::gzip ? zlib_gzip_window_bits_delta : 0 ) );
}

std::size_t compress( const std::uint8_t* src, std::size_t srcSize, std::uint8_t* dest, Mode mode )
{
    uLong destSize = uLong( compressMaxBufSize( srcSize, mode ) ); // `compress()` changes this value.
    auto status = ( mode == Mode::gzip ? compressGzip : ::compress )( dest, &destSize, src, uLong( srcSize ) );
    if ( status != Z_OK )
        throw std::runtime_error( "ZLIB compression failure." );
    return destSize;
}

void uncompress( const std::uint8_t* src, std::size_t srcSize, std::uint8_t* dest, std::size_t destSize )
{
    if ( srcSize > std::numeric_limits<uLong>::max() )
        throw std::runtime_error( "The input buffer size is too large for ZLIB." );
    if ( destSize > std::numeric_limits<uLong>::max() )
        throw std::runtime_error( "The output buffer size is too large for ZLIB." );

    uLong destSizeForZlib = uLong( destSize );
    auto status = ::uncompress( dest, &destSizeForZlib, src, uLong( srcSize ) );
    if ( status != Z_OK || destSizeForZlib != destSize )
        throw std::runtime_error( "ZLIB uncompression failure." );
}

} // namespace MLHelpers::ZlibCompression
