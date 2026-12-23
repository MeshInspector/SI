#include "ArticulationProcessor.h"

#include "MRIOExtras/MRCtm.h"

#include <cmath>
#include <iterator>

namespace
{
struct StageInfo
{
    const char* name = nullptr; // an untranslated msgid: the log prints it, the bar translates it
    float barEnd = 0.f; // where the stage ends on the progress bar
};

// The stages in the order they run, indexed by currentStage_. The certain ones are short and take little
// of the bar; the wait for the service is given the rest, because that is where the time goes.
// clang-format off
constexpr StageInfo sStages[] = {
    { AI_JOB_STAGE_ENCODE_SCANS,     0.10f },
    { AI_ARTICULATION_STAGE_REQUEST,          0.15f },
    { AI_JOB_STAGE_UPLOAD_SCANS,     0.30f },
    { AI_ARTICULATION_STAGE_START_JOB,        0.35f },
    { AI_ARTICULATION_STAGE_CHECK_STATUS,     0.90f },
    { AI_ARTICULATION_STAGE_DOWNLOAD_RESULT,  0.98f },
    { AI_JOB_STAGE_FINISHED,         1.00f },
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
} // namespace

namespace WebServices
{

static const std::string clientName = "AI articulation";

ArticulationProcessor::ArticulationProcessor(
    const WebJobsParams& params, const WorkflowArticulationParams& workflowParams )
  : apiClient_( makeArticulationApiClient( params, workflowParams ) )
{
    const auto pollTimeout = apiClient_->pollTimeout();
    maxPollRetries_ = static_cast<int>( ( pollTimeout + pollInterval_ - std::chrono::seconds( 1 ) ) / pollInterval_ );
}

void ArticulationProcessor::initialize(
    const std::shared_ptr<DataModel::JawPair>& jawPair, std::string referenceId, const bool useGlobalOcclusalDirection )
{
    jawScans_.clear();
    scanInputs_.clear();
    temporaryFiles_.clear();
    upperJawWorldMotion_ = {};
    referenceId_ = std::move( referenceId );
    currentStage_.store( 0 );
    currentStageAction_ = &ArticulationProcessor::prepareScansForUpload_;
    updateStatusMessage_( sStages[0].name ); // the first stage is entered here, not by a transition

    if ( !jawPair )
    {
        updateStatusMessage_( AI_ARTICULATION_NO_JAW_PAIR );
        currentStageAction_ = &ArticulationProcessor::processFailure_;
        return;
    }

    // Asking for the axes means the pair has to have them; refusing them is only allowed while the
    // service can read the direction off the scan itself
    const auto& occlusal = jawPair->getGlobalOcclusalDirection();
    if ( useGlobalOcclusalDirection ? !occlusal : apiClient_->needsOcclusalDirection() )
    {
        updateStatusMessage_( AI_ARTICULATION_NO_OCCLUSAL_DIRECTION );
        currentStageAction_ = &ArticulationProcessor::processFailure_;
        return;
    }
    // Scans go in world basis, where articulated lower jaw looks up along +Z by definition of the basis;
    // negated for upper jaw when sent
    occlusionDirection_ = useGlobalOcclusalDirection ? std::optional( MR::Vector3f::plusZ() ) : std::nullopt;

    for ( const auto jawType : { JawType::Lower, JawType::Upper } )
    {
        const auto jawScan = DataModel::getJawScan( jawPair, jawType );
        if ( !jawScan || !jawScan->meshPtr() )
        {
            updateStatusMessage_( AI_ARTICULATION_NO_BOTH_SCANS );
            currentStageAction_ = &ArticulationProcessor::processFailure_;
            return;
        }
        // Jaws as articulated, without bite jump, whatever the scene shows; facial -Y, as service takes them
        MR::Mesh mesh = *jawScan->meshPtr();
        mesh.transform( DataModel::getJawWorldFacialOcclusalTransform( jawPair, jawType, 0, false ) * jawScan->xf() );
        jawScans_.push_back( JawScanInput{ std::move( mesh ), jawType } );
    }
}

bool ArticulationProcessor::refreshState_()
{
    if ( currentStageAction_ == nullptr )
        return false;

    std::invoke( currentStageAction_, *this );
    return true;
}

bool ArticulationProcessor::executeCycle( const JobProgressCallback cb /*= {}*/ )
{
    while ( refreshState_() )
    {
        if ( !reportProgress_( cb ) )
            return false;
        // wait for next status request reports progress, so cancel is not waited out
        const auto untilPoll =
            std::chrono::duration_cast<std::chrono::milliseconds>( nextPollTime_ - std::chrono::system_clock::now() );
        if ( currentStageAction_ == &ArticulationProcessor::monitorArticulationJob_ &&
             !waitCancelable( untilPoll, cPollSlice, [this, &cb] { return reportProgress_( cb ); } ) )
            return false;
    }
    return true;
}

bool ArticulationProcessor::reportProgress_( const JobProgressCallback& cb ) const
{
    const int stage = currentStage_.load();
    if ( !cb || stage < 0 || stage >= int( std::size( sStages ) ) )
        return true; // a failure, and the end, are read from the status rather than from the bar

    const float spent = currentStageAction_ == &ArticulationProcessor::monitorArticulationJob_ && maxPollRetries_ > 0
        ? float( maxPollRetries_ - currentRetryCount_ ) / float( maxPollRetries_ )
        : 0.f;
    return cb( sProgress( stage, spent ), sStages[stage].name );
}

std::pair<int, std::string> ArticulationProcessor::retrieveStatus() const
{
    std::lock_guard lck( mutex_ );
    return { currentStage_.load(), statusMessage_ };
}

void ArticulationProcessor::prepareScansForUpload_()
{
    for ( const auto& jawScan : jawScans_ )
    {
        const MR::Mesh& mesh = jawScan.mesh;

        temporaryFiles_.emplace_back( std::ios::in | std::ios::out | std::ios::binary );
        MR::MeshSave::CtmSaveOptions compressOpts;
        compressOpts.meshCompression = MR::MeshSave::CtmSaveOptions::MeshCompression::Lossless;
        auto time0 = std::chrono::system_clock::now();
        auto res = MR::MeshSave::toCtm( mesh, temporaryFiles_.back(), compressOpts );
        auto time1 = std::chrono::system_clock::now();
        auto diffTime = std::chrono::duration_cast<std::chrono::milliseconds>( time1 - time0 );
        Logs::debug( "{}: scan compressed to CTM format in {} ms", clientName, diffTime.count() );
        if ( !res )
        {
            reportRequestError_( res.error(), "failed to export scans to file" );
            currentStageAction_ = &ArticulationProcessor::processFailure_;
            return;
        }

        const bool isUpper = jawScan.jawType == JawType::Upper;
        IArticulationApiClient::ScanInput input;
        input.filename = isUpper ? "upper.ctm" : "lower.ctm";
        input.jawType = jawScan.jawType;
        // The axes of the pair hold only while the jaws face each other, so a caller that cannot vouch
        // for them says so, and the scan goes up with no direction at all rather than a wrong one
        if ( occlusionDirection_ )
            input.occlusalDir = isUpper ? -*occlusionDirection_ : *occlusionDirection_;
        scanInputs_.push_back( std::move( input ) );
    }

    advanceToStage_( &ArticulationProcessor::createArticulationJob_ );
}

void ArticulationProcessor::createArticulationJob_()
{
    auto time0 = std::chrono::system_clock::now();
    const auto res = apiClient_->createJob( scanInputs_, referenceId_ );
    if ( !res.has_value() )
    {
        reportRequestError_( res.error(), "failed to create articulation job" );
        currentStageAction_ = &ArticulationProcessor::processFailure_;
        return;
    }
    auto time1 = std::chrono::system_clock::now();
    auto diffTime = std::chrono::duration_cast<std::chrono::milliseconds>( time1 - time0 );
    Logs::debug( "{}: got response for articulation job after {} ms", clientName, diffTime.count() );

    advanceToStage_( &ArticulationProcessor::executeScanUpload_ );
}

void ArticulationProcessor::executeScanUpload_()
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
            currentStageAction_ = &ArticulationProcessor::processFailure_;
            return;
        }
    }

    temporaryFiles_.clear();
    advanceToStage_( &ArticulationProcessor::beginArticulationProcess_ );
}

void ArticulationProcessor::beginArticulationProcess_()
{
    Logs::info( "{}: use next reference Id for articulation task: {}", clientName, referenceId_ );

    auto res = apiClient_->startJob();
    if ( !res.has_value() )
    {
        reportRequestError_( res.error(), "failed to start articulation" );
        currentStageAction_ = &ArticulationProcessor::processFailure_;
        return;
    }

    articulationStartTime_ = std::chrono::system_clock::now();
    nextPollTime_ = articulationStartTime_ + pollInterval_;
    currentRetryCount_ = maxPollRetries_;
    advanceToStage_( &ArticulationProcessor::monitorArticulationJob_ );
}

void ArticulationProcessor::monitorArticulationJob_()
{
    nextPollTime_ = std::chrono::system_clock::now() + pollInterval_;
    --currentRetryCount_;

    auto res = apiClient_->fetchStatus();
    if ( !res.has_value() )
    {
        reportRequestError_( res.error(), "failed to get articulation job status" );
        currentStageAction_ = &ArticulationProcessor::processFailure_;
        return;
    }

    const auto& info = res.value();
    switch ( info.status )
    {
    case WorkflowJobs::Status::Completed:
        {
            const auto clk = std::chrono::system_clock::now();
            const auto durMs = std::chrono::duration_cast<std::chrono::milliseconds>( clk - articulationStartTime_ );
            Logs::debug( "{}: articulation process completed after {} ms", clientName, durMs.count() );
            advanceToStage_( &ArticulationProcessor::fetchArticulationResult_ );
            return;
        }
    case WorkflowJobs::Status::Started:
    case WorkflowJobs::Status::Created:
        break;
    case WorkflowJobs::Status::Failed:
    default:
        if ( info.error.empty() )
            updateStatusMessage_( AI_ARTICULATION_FAILED );
        else
            reportRequestError_( info.error, "failed to articulate jaws" );
        currentStageAction_ = &ArticulationProcessor::processFailure_;
        return;
    }

    if ( currentRetryCount_ == 0 )
    {
        updateStatusMessage_( AI_ARTICULATION_TIMED_OUT );
        currentStageAction_ = &ArticulationProcessor::processFailure_;
    }
}

void ArticulationProcessor::fetchArticulationResult_()
{
    auto res = apiClient_->downloadUpperJawWorldMotion();
    if ( !res.has_value() )
    {
        reportRequestError_( res.error(), "couldn't download articulation job result" );
        currentStageAction_ = &ArticulationProcessor::processFailure_;
        return;
    }
    upperJawWorldMotion_ = res.value();

    advanceToStage_( &ArticulationProcessor::finalizeProcess_ );
}

void ArticulationProcessor::finalizeProcess_()
{
    temporaryFiles_.clear();
    advanceToStage_( nullptr );
}

void ArticulationProcessor::processFailure_()
{
    temporaryFiles_.clear();
    currentStage_.store( failureStageNumber );
    currentStageAction_ = nullptr;
}

void ArticulationProcessor::advanceToStage_( const ArticulationStage action )
{
    const int stage = ++currentStage_;
    currentStageAction_ = action;
    if ( stage < int( std::size( sStages ) ) )
        updateStatusMessage_( sStages[stage].name );
}

void ArticulationProcessor::updateStatusMessage_( std::string msg )
{
    std::lock_guard lck( mutex_ );
    statusMessage_ = std::move( msg );
    Logs::info( "{}: {}", clientName, statusMessage_ );
}

void ArticulationProcessor::reportRequestError_( std::string error, std::string msgPrefix )
{
    std::string msgInfo;
    if ( !msgPrefix.empty() )
        msgInfo = std::move( msgPrefix ) + ", ";
    updateStatusMessage_( std::move( msgInfo ) + error );
}

} // namespace WebServices
