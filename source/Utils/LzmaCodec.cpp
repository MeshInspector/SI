#include "LzmaCodec.h"

#include <lzma.h>

#include <array>
#include <fstream>

namespace MLHelpers::LzmaCompression
{

namespace
{
constexpr size_t bufSize = 4096;
}

bool extractLzma( std::istream& is, std::vector<uint8_t>& output )
{
    output.clear();
    std::array<uint8_t, bufSize> inputBuf;
    std::array<uint8_t, bufSize> outputBuf;
    lzma_stream lzmaHandle = LZMA_STREAM_INIT;
    lzma_ret lzmaStatus;

    lzmaStatus = lzma_stream_decoder( &lzmaHandle, UINT64_MAX, 0 );
    if ( lzmaStatus != LZMA_OK )
        return false;

    while ( is.good() && lzmaStatus == LZMA_OK )
    {
        is.read( reinterpret_cast<char*>( inputBuf.data() ), bufSize );
        auto numRead = is.gcount();
        lzmaHandle.next_in = inputBuf.data();
        lzmaHandle.avail_in = numRead;
        while ( lzmaHandle.avail_in > 0 && lzmaStatus == LZMA_OK )
        {
            lzmaHandle.next_out = outputBuf.data();
            lzmaHandle.avail_out = bufSize;
            lzmaStatus = lzma_code( &lzmaHandle, LZMA_RUN );

            output.insert(
                std::end( output ), std::cbegin( outputBuf ),
                std::cbegin( outputBuf ) + bufSize - lzmaHandle.avail_out );
        }
    }

    lzma_end( &lzmaHandle );
    return lzmaStatus == LZMA_STREAM_END;
}

bool compressLzma( const std::vector<uint8_t>& input, std::ostream& os )
{
    std::array<uint8_t, bufSize> outputBuf;
    lzma_stream lzma_handle = LZMA_STREAM_INIT;
    lzma_ret lzma_status;

    lzma_status = lzma_easy_encoder( &lzma_handle, 0, LZMA_CHECK_NONE );
    if ( lzma_status != LZMA_OK )
        return false;

    lzma_action action = LZMA_RUN;
    lzma_handle.next_in = input.data();
    lzma_handle.avail_in = input.size();
    while ( os.good() && lzma_status == LZMA_OK )
    {
        if ( lzma_handle.avail_in == 0 )
            action = LZMA_FINISH;

        lzma_handle.next_out = outputBuf.data();
        lzma_handle.avail_out = bufSize;
        lzma_status = lzma_code( &lzma_handle, action );

        os.write( reinterpret_cast<char*>( outputBuf.data() ), bufSize - lzma_handle.avail_out );
    }

    lzma_end( &lzma_handle );
    return lzma_status == LZMA_STREAM_END;
}

bool extractLzma( const std::filesystem::path& filename, std::vector<uint8_t>& output )
{
    std::ifstream is( filename, std::ios::binary | std::ios::in );
    if ( !is )
        return false;

    return extractLzma( is, output );
}
} // namespace MLHelpers::LzmaCompression
