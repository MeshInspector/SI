#include "SegmentationProcessor.h"

#include "WebSettings.h"

#include "Utils/LzmaCodec.h"

#include "MRIOExtras/MRCtm.h"
#include "MRMesh/MRMeshLoad.h"

#include <cmath>
#include <iterator>

namespace
{

using ToothMap = std::array<int, 17>;

const ToothMap cUpperJawIds = { 0, 18, 17, 16, 15, 14, 13, 12, 11, 21, 22, 23, 24, 25, 26, 27, 28 };

const ToothMap cLowerJawIds = { 0, 38, 37, 36, 35, 34, 33, 32, 31, 41, 42, 43, 44, 45, 46, 47, 48 };

struct StageInfo
{
    const char* name = nullptr; // an untranslated msgid: the log prints it, the bar translates it
    float barEnd = 0.f; // where the stage ends on the progress bar
};

// The stages in the order they run, indexed by currentStage_. The wait is given the largest share, but less
// than the articulation gives it: here a good deal of the work comes after the service answers.
// clang-format off
constexpr StageInfo sStages[] = {
    { AI_JOB_STAGE_ENCODE_SCANS,                0.12f },
    { AI_SEGMENTATION_STAGE_REQUEST,            0.15f },
    { AI_JOB_STAGE_UPLOAD_SCANS,                0.30f },
    { AI_SEGMENTATION_STAGE_START_JOB,          0.33f },
    { AI_SEGMENTATION_STAGE_WAIT,               0.80f },
    { AI_SEGMENTATION_STAGE_DOWNLOAD_RESULT,    0.90f },
    { AI_SEGMENTATION_STAGE_PARSE_RESULT,       0.98f },
    { AI_JOB_STAGE_FINISHED,                    1.00f },
};
// clang-format on

// Slice of wait between status requests: cancel is noticed within it
constexpr std::chrono::milliseconds cPollSlice{ 200 };

// How sharply a stage's share bends: 0 is a straight line, larger is quicker at the start.
constexpr float sProgressCurve = 4.f;

// Where the bar stands during stage @p stage with @p spent of it done. Eased, because only the wait hands in
// a share, and what it measures is a limit, not an estimate: it reaches the end of the stage on giving up.
float sProgress( const int stage, const float spent )
{
    if ( stage < 0 || stage >= int( std::size( sStages ) ) )
        return 1.f; // the process is over, one way or the other

    const float from = stage == 0 ? 0.f : sStages[stage - 1].barEnd;
    const float to = sStages[stage].barEnd;
    const float within = ( 1.f - std::exp( -sProgressCurve * spent ) ) / ( 1.f - std::exp( -sProgressCurve ) );
    return from + ( to - from ) * within;
}

const ToothMap& sJawMap( const bool upper )
{
    return upper ? cUpperJawIds : cLowerJawIds;
}

} // namespace

namespace WebServices
{

static const std::string clientName = "Auto segmentation";

SegmentationProcessor::SegmentationProcessor(
    const WebJobsParams& params, const WorkflowSegmentationParams& workflowParams )
  : apiClient_( makeSegmentationApiClient( params, workflowParams ) )
{
    const auto pollTimeout = apiClient_->pollTimeout();
    maxPollRetries_ = static_cast<int>( ( pollTimeout + pollInterval_ - std::chrono::seconds( 1 ) ) / pollInterval_ );
}

SegmentationProcessor::~SegmentationProcessor()
{
    jawScans_.clear();
    temporaryFiles_.clear();

    scanInputs_.clear();
    resultNames_.clear();

    upperJawSegmentationData_.clear();
    lowerJawSegmentationData_.clear();
}

void SegmentationProcessor::initialize(
    const std::map<JawType, JawScanForSegmentation>& jawScans, const std::optional<MR::Vector3f>& occlusionDir,
    bool useUpper, bool useLower, std::string uniqueId )
{
    jawScans_ = jawScans;
    occlusionDir_ = occlusionDir;
    processUpperJaw_ = useUpper;
    processLowerJaw_ = useLower;
    jobUniqueId_ = std::move( uniqueId );
    currentStage_.store( 0 );
    step_ = &SegmentationProcessor::prepareScanData_;
    updateLastMessage_( sStages[0].name ); // the first stage is entered here, not by a transition
    upperJawSegmentationData_.clear();
    lowerJawSegmentationData_.clear();
    meshExports_.clear();
    temporaryFiles_.clear();
    scanInputs_.clear();
    resultNames_.clear();

    if ( ( jawScans.empty() ) || ( processUpperJaw_ == false && processLowerJaw_ == false ) )
    {
        updateLastMessage_( AI_SEGMENTATION_NO_JAW );
        step_ = &SegmentationProcessor::handleErrorState_;
        return;
    }
    if ( processUpperJaw_ && ( !jawScans.contains( JawType::Upper ) || !jawScans.at( JawType::Upper ).mesh ) )
    {
        updateLastMessage_( AI_SEGMENTATION_NO_UPPER_JAW );
        step_ = &SegmentationProcessor::handleErrorState_;
        return;
    }
    if ( processLowerJaw_ && ( !jawScans.contains( JawType::Lower ) || !jawScans.at( JawType::Lower ).mesh ) )
    {
        updateLastMessage_( AI_SEGMENTATION_NO_LOWER_JAW );
        step_ = &SegmentationProcessor::handleErrorState_;
        return;
    }
}

bool SegmentationProcessor::refreshState_()
{
    if ( step_ == nullptr )
    {
        return false;
    }
    std::invoke( step_, *this );
    return true;
}

bool SegmentationProcessor::executeCycle( const JobProgressCallback cb /*= {}*/ )
{
    while ( refreshState_() )
    {
        if ( !reportProgress_( cb ) )
            return false;
        // wait for next status request reports progress, so cancel is not waited out
        const auto untilPoll =
            std::chrono::duration_cast<std::chrono::milliseconds>( nextPollTime_ - std::chrono::system_clock::now() );
        if ( step_ == &SegmentationProcessor::monitorSegmentationJob_ &&
             !waitCancelable( untilPoll, cPollSlice, [this, &cb] { return reportProgress_( cb ); } ) )
            return false;
    }
    return true;
}

bool SegmentationProcessor::reportProgress_( const JobProgressCallback& cb ) const
{
    const int stage = currentStage_.load();
    if ( !cb || stage < 0 || stage >= int( std::size( sStages ) ) )
        return true; // a failure, and the end, are read from the status rather than from the bar

    const float spent = step_ == &SegmentationProcessor::monitorSegmentationJob_ && maxPollRetries_ > 0
        ? float( maxPollRetries_ - currentRetryCount_ ) / float( maxPollRetries_ )
        : 0.f;
    return cb( sProgress( stage, spent ), sStages[stage].name );
}

void SegmentationProcessor::advanceToStage_( const ClientState state )
{
    const int stage = ++currentStage_;
    step_ = state;
    if ( stage < int( std::size( sStages ) ) )
        updateLastMessage_( sStages[stage].name );
}

std::pair<int, std::string> SegmentationProcessor::retrieveStatus() const
{
    return { currentStage_.load(), retrieveLastMessage_() };
}

void SegmentationProcessor::updateLastMessage_( std::string msg )
{
    std::lock_guard lock( mutex_ );
    lastStatusMessage_ = std::move( msg );
    Logs::info( "{}: {}", clientName, lastStatusMessage_ );
}

std::string SegmentationProcessor::retrieveLastMessage_() const
{
    std::lock_guard lock( mutex_ );
    return lastStatusMessage_;
}

void SegmentationProcessor::fetchUploadUrl_()
{
    auto time0 = std::chrono::system_clock::now();

    const auto initRes = apiClient_->createJobs( scanInputs_, jobUniqueId_ );
    if ( !initRes.has_value() )
    {
        reportRequestError_( initRes.error(), "failed to create segmentation job" );
        step_ = &SegmentationProcessor::handleErrorState_;
        return;
    }
    auto time1 = std::chrono::system_clock::now();
    auto diffTime = std::chrono::duration_cast<std::chrono::milliseconds>( time1 - time0 );
    Logs::debug( "{}: got response for segmentation job after {} ms", clientName, diffTime.count() );

    advanceToStage_( &SegmentationProcessor::executeScanUpload_ );
}

void SegmentationProcessor::prepareScanData_()
{
    auto takeJawScanMesh = [this]( std::vector<MeshInfo>& meshes, JawType jawType )
    {
        meshes.emplace_back();

        auto& mesh = meshes.back().mesh;
        mesh = *jawScans_.at( jawType ).mesh;

        auto& new2old = meshes.back().new2old;
        MR::FaceMap old2new;
        mesh.pack( &old2new, nullptr, nullptr, true );
        new2old.resize( mesh.topology.lastValidFace() + 1, MR::FaceId{} );
        MR::FaceId old( 0 );
        for ( auto f : old2new )
        {
            if ( f.valid() )
            {
                assert( f < new2old.size() );
                new2old[f] = old;
            }
            ++old;
        }

        auto xf = jawScans_.at( jawType ).xf;
        if ( jawType == JawType::Upper )
        {
            auto bbox = mesh.computeBoundingBox();
            auto rot = MR::AffineXf3f::xfAround( MR::Matrix3f::scale( 1.0f, -1.0f, -1.0f ), bbox.center() );
            xf = xf * rot;
        }
        mesh.transform( xf );

        ISegmentationApiClient::ScanInput input;
        input.filename = fmt::format( FMT_STRING( "scan_{}.ctm" ), meshes.size() - 1 );
        input.jawType = jawType;
        input.occlusalDir = occlusionDir_;
        scanInputs_.push_back( std::move( input ) );
    };

    if ( processUpperJaw_ )
    {
        takeJawScanMesh( meshExports_, JawType::Upper );
        temporaryFiles_.emplace_back( std::ios::in | std::ios::out | std::ios::binary );
    }
    if ( processLowerJaw_ )
    {
        takeJawScanMesh( meshExports_, JawType::Lower );
        temporaryFiles_.emplace_back( std::ios::in | std::ios::out | std::ios::binary );
    }

    assert( temporaryFiles_.size() == meshExports_.size() );
    using ExportResType = decltype( MR::MeshSave::toCtm(
        std::declval<const MR::Mesh&>(), std::declval<const std::filesystem::path&>() ) );
    std::vector<ExportResType> exportResult{};
    std::vector<std::future<ExportResType>> futRes;
    auto fileStreamIt = temporaryFiles_.begin();
    for ( const auto& m : meshExports_ )
    {
        auto res = std::async(
            std::launch::deferred,
            [meshInfo = std::cref( m ), s = std::ref( *fileStreamIt )]()
            {
                MR::MeshSave::CtmSaveOptions compressOpts;
                compressOpts.meshCompression = MR::MeshSave::CtmSaveOptions::MeshCompression::Lossless;
                auto time0 = std::chrono::system_clock::now();
                auto res = MR::MeshSave::toCtm( meshInfo.get().mesh, s, compressOpts );
                auto time1 = std::chrono::system_clock::now();
                auto diffTime = std::chrono::duration_cast<std::chrono::milliseconds>( time1 - time0 );
                Logs::debug( "{}: scan compressed to CTM format in {} ms", clientName, diffTime.count() );
                return res;
            } );
        futRes.push_back( std::move( res ) );
        ++fileStreamIt;
    }
    for ( auto& fut : futRes )
    {
        fut.wait();
        exportResult.push_back( fut.get() );
    }

    if ( std::any_of( exportResult.cbegin(), exportResult.cend(), []( const ExportResType& res ) { return !res; } ) )
    {
        updateLastMessage_( AI_SEGMENTATION_SCANS_NOT_EXPORTED );
        step_ = &SegmentationProcessor::handleErrorState_;
        return;
    }
    advanceToStage_( &SegmentationProcessor::fetchUploadUrl_ );
}

void SegmentationProcessor::executeScanUpload_()
{
    for ( size_t i = 0; i < temporaryFiles_.size(); ++i )
    {
        auto time0 = std::chrono::system_clock::now();
        auto res = apiClient_->uploadScan( i, temporaryFiles_[i] );
        auto time1 = std::chrono::system_clock::now();
        auto diffTime = std::chrono::duration_cast<std::chrono::milliseconds>( time1 - time0 );
        Logs::debug( "{}: file uploaded in {} ms", clientName, diffTime.count() );
        if ( !res.has_value() )
        {
            reportRequestError_( res.error(), "failed to upload scans" );
            step_ = &SegmentationProcessor::handleErrorState_;
            return;
        }
    }

    temporaryFiles_.clear();
    advanceToStage_( &SegmentationProcessor::beginSegmentationProcess_ );
}

void SegmentationProcessor::beginSegmentationProcess_()
{
    Logs::info( "{}: use next refernce Id for segmentation task: {}", clientName, jobUniqueId_ );

    ISegmentationApiClient::StartParams info;
    info.occlusionDirGlobal = occlusionDir_;

    auto res = apiClient_->startJobs( info );
    if ( res.has_value() )
    {
        segmentationStartTime_ = std::chrono::system_clock::now();
        nextPollTime_ = segmentationStartTime_ + pollInterval_;
        currentRetryCount_ = maxPollRetries_;
        advanceToStage_( &SegmentationProcessor::monitorSegmentationJob_ );
    }
    else
    {
        reportRequestError_( res.error(), "failed to start segmentation" );
        step_ = &SegmentationProcessor::handleErrorState_;
    }
}

void SegmentationProcessor::monitorSegmentationJob_()
{
    nextPollTime_ = std::chrono::system_clock::now() + pollInterval_;
    --currentRetryCount_;
    auto res = apiClient_->fetchStatus();
    if ( res )
    {
        const auto& info = res.value();
        switch ( info.status )
        {
        case WorkflowJobs::Status::Completed:
            {
                const auto clk = std::chrono::system_clock::now();
                const auto durMs =
                    std::chrono::duration_cast<std::chrono::milliseconds>( clk - segmentationStartTime_ );
                Logs::debug( "{}: segmentation process completed after {} ms", clientName, durMs.count() );
                advanceToStage_( &SegmentationProcessor::downloadSegmentationResults_ );
                break;
            }
        case WorkflowJobs::Status::Started:
        case WorkflowJobs::Status::Created:
            break;
        case WorkflowJobs::Status::Failed:
        default:
            if ( info.error.empty() )
                updateLastMessage_( AI_SEGMENTATION_FAILED );
            else
                reportRequestError_( info.error, "failed to segmentate" );
            step_ = &SegmentationProcessor::handleErrorState_;
        }
    }
    else
    {
        reportRequestError_( res.error(), "failed to get segmentation job status" );
        step_ = &SegmentationProcessor::handleErrorState_;
    }

    if ( step_ == &SegmentationProcessor::monitorSegmentationJob_ && currentRetryCount_ == 0 )
    {
        updateLastMessage_( AI_SEGMENTATION_TIMED_OUT );
        step_ = &SegmentationProcessor::handleErrorState_;
    }
}

void SegmentationProcessor::downloadSegmentationResults_()
{
    assert( temporaryFiles_.empty() );
    resultNames_.clear();

    Logs::info( "fetching {} files", scanInputs_.size() );
    for ( size_t i = 0; i < scanInputs_.size(); ++i )
    {
        temporaryFiles_.emplace_back( std::ios::in | std::ios::out | std::ios::binary );
        auto res = apiClient_->downloadResult( i, temporaryFiles_.back() );
        if ( !res.has_value() )
        {
            reportRequestError_( res.error(), "failed to download result" );
            step_ = &SegmentationProcessor::handleErrorState_;
            return;
        }
        resultNames_.push_back( res.value().name );
    }
    Logs::info( "fetching finished succesfully" );

    advanceToStage_( &SegmentationProcessor::processSegmentationResult_ );
}

void SegmentationProcessor::processSegmentationResult_()
{
    auto importFromFile = []( const std::filesystem::path& filename, std::istream& is, const MeshInfo& meshInfo,
                              bool isUpper ) -> decltype( upperJawSegmentationData_ )
    {
        std::map<ToothID, MR::FaceBitSet> jawSegmentation;

        const auto ext = filename.extension();
        if ( ext == ".ctm" )
        {
            auto result = MR::MeshLoad::fromCtm( is );
            if ( !result.has_value() )
            {
                Logs::error( "Unloadable ctm file" );
                return {};
            }
            auto meshRes = result.value();
            const float refDiag = meshInfo.mesh.computeBoundingBox().diagonal();
            const float segmentedDiag = meshRes.computeBoundingBox().diagonal();
            const float scaleCoef = refDiag / segmentedDiag;
            for ( auto& p : meshRes.points )
            {
                p *= scaleCoef;
            }
        }
        else
        {
            jawSegmentation = extractBinResult( is, isUpper );
        }

        for ( auto& [_, fbs] : jawSegmentation )
        {
            MR::FaceBitSet validFbs;
            for ( auto f : fbs )
                validFbs.autoResizeSet( meshInfo.new2old[f] );
            fbs = std::move( validFbs );
        }
        Logs::info( "Parsing segmentation finished. {}", jawSegmentation.empty() ? "failed" : "ok" );
        return jawSegmentation;
    };

    if ( resultNames_.size() != scanInputs_.size() || temporaryFiles_.size() != scanInputs_.size() ||
         meshExports_.size() != scanInputs_.size() )
    {
        updateLastMessage_( AI_SEGMENTATION_UNKNOWN_RESULT );
        step_ = &SegmentationProcessor::handleErrorState_;
        return;
    }

    for ( size_t idx = 0; idx < scanInputs_.size(); ++idx )
    {
        const bool isUpper = scanInputs_[idx].jawType == JawType::Upper;
        auto clk0 = std::chrono::system_clock::now();
        auto res = importFromFile( resultNames_[idx], temporaryFiles_[idx], meshExports_[idx], isUpper );
        auto clk1 = std::chrono::system_clock::now();
        auto durMs = std::chrono::duration_cast<std::chrono::milliseconds>( clk1 - clk0 );
        Logs::debug( "{}: result parsed in {} ms", clientName, durMs.count() );
        if ( res.empty() )
        {
            updateLastMessage_( AI_SEGMENTATION_RESULT_NOT_PARSED );
            step_ = &SegmentationProcessor::handleErrorState_;
            return;
        }

        if ( isUpper )
        {
            upperJawSegmentationData_ = std::move( res );
        }
        else
        {
            lowerJawSegmentationData_ = std::move( res );
        }
    }
    temporaryFiles_.clear();

    advanceToStage_( &SegmentationProcessor::finalizeSegmentation_ );
}

void SegmentationProcessor::finalizeSegmentation_()
{
    step_ = nullptr;
}

void SegmentationProcessor::handleErrorState_()
{
    temporaryFiles_.clear();
    currentStage_.store( segmentationErrorStage );
    step_ = nullptr;
}

void SegmentationProcessor::reportRequestError_( std::string error, std::string msgPrefix )
{
    std::string msgInfo;
    if ( !msgPrefix.empty() )
        msgInfo = std::move( msgPrefix ) + ", ";
    updateLastMessage_( std::move( msgInfo ) + error );
}

std::map<ToothID, MR::FaceBitSet> extractBinResult( std::istream& is, bool isUpperJaw )
{
    Logs::info( "extracting binary segmentation" );
    const auto& jawMap = sJawMap( isUpperJaw );

    std::vector<uint8_t> data;
    const auto res = MLHelpers::LzmaCompression::extractLzma( is, data );
    if ( !res )
    {
        return {};
    }

    std::map<ToothID, MR::FaceBitSet> result;
    MR::FaceId fId = MR::FaceId( 0 );
    for ( const auto i : data )
    {
        if ( i >= 1 && i <= 16 )
        {
            auto tId = ToothID::fromFdi( jawMap[i] );
            result[tId].autoResizeSet( fId );
        }
        ++fId;
    }

    return result;
}

} // namespace WebServices
