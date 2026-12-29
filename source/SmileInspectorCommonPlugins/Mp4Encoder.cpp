#ifdef _WIN32

#include "Mp4Encoder.h"

#include <codecapi.h>
#include <mfapi.h>

#include <algorithm>
#include <cstring>

#pragma comment( lib, "mfplat.lib" )
#pragma comment( lib, "mfreadwrite.lib" )
#pragma comment( lib, "mfuuid.lib" )

namespace
{

constexpr LONGLONG cHundredNanosecondsPerSecond = 10'000'000;
constexpr UINT32 cEncoderQuality = 70;

std::string sHresultError( const char* const what, const HRESULT hresult )
{
    return fmt::format( "{} failed with HRESULT 0x{:08x}", what, static_cast<unsigned>( hresult ) );
}

} // namespace

namespace ScreenRecorder
{

MR::Expected<void> Mp4Encoder::open(
    const std::filesystem::path& file, const int width, const int height, const int framesPerSecond )
{
    width_ = width;
    height_ = height;
    framesPerSecond_ = framesPerSecond;
    const HRESULT started = MFStartup( MF_VERSION );
    mediaFoundationStarted_ = SUCCEEDED( started );
    MR::Expected<void> opened;
    if ( !mediaFoundationStarted_ )
        opened = MR::unexpected( sHresultError( "MFStartup", started ) );
    else
        opened = createWriter_( file ).and_then( [this] { return setStreams_(); } );
    return opened;
}

MR::Expected<void> Mp4Encoder::createWriter_( const std::filesystem::path& file )
{
    MR::Expected<void> created;
    // throttling stays on: WriteSample blocks while encoder is behind, so the pending count sees it
    if ( const HRESULT writerCreated =
             MFCreateSinkWriterFromURL( file.wstring().c_str(), nullptr, nullptr, &sinkWriter_ );
         FAILED( writerCreated ) )
        created = MR::unexpected( sHresultError( "Creating the mp4 file", writerCreated ) );
    return created;
}

MR::Expected<Microsoft::WRL::ComPtr<IMFMediaType>> Mp4Encoder::videoType_( const GUID& subtype ) const
{
    Microsoft::WRL::ComPtr<IMFMediaType> mediaType;
    MR::Expected<Microsoft::WRL::ComPtr<IMFMediaType>> videoType;
    if ( const HRESULT created = MFCreateMediaType( &mediaType ); FAILED( created ) )
        videoType = MR::unexpected( sHresultError( "MFCreateMediaType", created ) );
    else
    {
        mediaType->SetGUID( MF_MT_MAJOR_TYPE, MFMediaType_Video );
        mediaType->SetGUID( MF_MT_SUBTYPE, subtype );
        mediaType->SetUINT32( MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive );
        MFSetAttributeSize( mediaType.Get(), MF_MT_FRAME_SIZE, width_, height_ );
        MFSetAttributeRatio( mediaType.Get(), MF_MT_FRAME_RATE, framesPerSecond_, 1 );
        MFSetAttributeRatio( mediaType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1 );
        videoType = mediaType;
    }
    return videoType;
}

MR::Expected<void> Mp4Encoder::setStreams_()
{
    auto outputType = videoType_( MFVideoFormat_H264 );
    auto inputType = videoType_( MFVideoFormat_RGB32 );
    Microsoft::WRL::ComPtr<IMFAttributes> encoderParameters;
    const HRESULT parametersCreated = MFCreateAttributes( &encoderParameters, 2 );
    MR::Expected<void> streamsSet;
    if ( !outputType )
        streamsSet = MR::unexpected( outputType.error() );
    else if ( !inputType )
        streamsSet = MR::unexpected( inputType.error() );
    else if ( FAILED( parametersCreated ) )
        streamsSet = MR::unexpected( sHresultError( "MFCreateAttributes", parametersCreated ) );
    else
        streamsSet = addStream_( outputType->Get(), inputType->Get(), encoderParameters.Get() );
    return streamsSet;
}

MR::Expected<void> Mp4Encoder::addStream_(
    IMFMediaType* const outputType, IMFMediaType* const inputType, IMFAttributes* const encoderParameters )
{
    // required by the H.264 type, ignored in quality mode
    const auto bitsPerSecond = static_cast<UINT32>( std::min( 40e6, 0.12 * width_ * height_ * framesPerSecond_ ) );
    outputType->SetUINT32( MF_MT_AVG_BITRATE, bitsPerSecond );
    // negative stride: rows bottom-up, as glReadPixels gives them
    inputType->SetUINT32( MF_MT_DEFAULT_STRIDE, static_cast<UINT32>( -width_ * 4 ) );
    // quality-driven rate: a still window costs next to nothing instead of padding to a constant bitrate
    encoderParameters->SetUINT32( CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_Quality );
    encoderParameters->SetUINT32( CODECAPI_AVEncCommonQuality, cEncoderQuality );

    MR::Expected<void> added;
    if ( const HRESULT streamAdded = sinkWriter_->AddStream( outputType, &streamIndex_ ); FAILED( streamAdded ) )
        added = MR::unexpected( sHresultError( "Adding the H.264 stream", streamAdded ) );
    else if (
        const HRESULT input = sinkWriter_->SetInputMediaType( streamIndex_, inputType, encoderParameters );
        FAILED( input ) )
        added =
            MR::unexpected( sHresultError( fmt::format( "Encoding {}x{} to H.264", width_, height_ ).c_str(), input ) );
    else if ( const HRESULT begun = sinkWriter_->BeginWriting(); FAILED( begun ) )
        added = MR::unexpected( sHresultError( "Starting the encoder", begun ) );
    return added;
}

MR::Expected<void> Mp4Encoder::writeFrame(
    const std::vector<uint8_t>& bgraBottomUp, const long long firstFrame, const long long frameCount )
{
    Microsoft::WRL::ComPtr<IMFMediaBuffer> buffer;
    MR::Expected<void> written;
    if ( const HRESULT created = MFCreateMemoryBuffer( static_cast<DWORD>( bgraBottomUp.size() ), &buffer );
         FAILED( created ) )
        written = MR::unexpected( sHresultError( "MFCreateMemoryBuffer", created ) );
    else
        written = writeBuffer_( buffer.Get(), bgraBottomUp, firstFrame, frameCount );
    return written;
}

MR::Expected<void> Mp4Encoder::writeBuffer_(
    IMFMediaBuffer* const buffer, const std::vector<uint8_t>& bgraBottomUp, const long long firstFrame,
    const long long frameCount )
{
    const auto byteCount = static_cast<DWORD>( bgraBottomUp.size() );
    BYTE* bufferBytes = nullptr;
    Microsoft::WRL::ComPtr<IMFSample> sample;
    MR::Expected<void> written;
    if ( const HRESULT locked = buffer->Lock( &bufferBytes, nullptr, nullptr ); FAILED( locked ) )
        written = MR::unexpected( sHresultError( "Locking a frame buffer", locked ) );
    else
    {
        std::memcpy( bufferBytes, bgraBottomUp.data(), byteCount );
        buffer->Unlock();
        buffer->SetCurrentLength( byteCount );
    }
    if ( written )
    {
        if ( const HRESULT created = MFCreateSample( &sample ); FAILED( created ) )
            written = MR::unexpected( sHresultError( "MFCreateSample", created ) );
    }
    if ( written )
    {
        sample->AddBuffer( buffer );
        sample->SetSampleTime( firstFrame * cHundredNanosecondsPerSecond / framesPerSecond_ );
        sample->SetSampleDuration( frameCount * cHundredNanosecondsPerSecond / framesPerSecond_ );
        if ( const HRESULT sent = sinkWriter_->WriteSample( streamIndex_, sample.Get() ); FAILED( sent ) )
            written = MR::unexpected( sHresultError( "Encoding a frame", sent ) );
    }
    return written;
}

MR::Expected<void> Mp4Encoder::close()
{
    MR::Expected<void> closed;
    if ( sinkWriter_ )
    {
        if ( const HRESULT finalized = sinkWriter_->Finalize(); FAILED( finalized ) )
            closed = MR::unexpected( sHresultError( "Finishing the mp4 file", finalized ) );
        sinkWriter_.Reset();
    }
    if ( mediaFoundationStarted_ )
        MFShutdown();
    mediaFoundationStarted_ = false;
    return closed;
}

} // namespace ScreenRecorder

#endif
