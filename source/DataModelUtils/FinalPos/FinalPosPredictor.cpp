#include "FinalPosPredictor.h"

#include "DataModelUtils/FinalPos/FinalPosTools.h"
#include "DataModelUtils/ml/FinalPosPredictionUtils.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"
#include "DataModelUtils/WebServices/FinalPosApiWorkflow.h"
#include "DataModelUtils/WebServices/Request.h"
#include "DataModelUtils/WebServices/RequestSending.h"
#include "DataModelUtils/WebServices/WebApi.h"
#include "DataModelUtils/WebServices/WebSettings.h"
#include "DataModelUtils/WebServices/WorkflowJobs.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/TeethTransforms.h"
#include "DataModel/ToothStagesUtils.h"

#include "Utils/FileIO.h"
#include "Utils/RandomUtils.h"
#include "Utils/SensitiveLogger.h"
#include "Utils/StringHelpers.h"

#include "MRMesh/MRBase64.h"
#include "MRMesh/MRPointsSave.h"
#include "MRMesh/MRStringConvert.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRMesh/MRZip.h"

#include <fmt/format.h>
#include <json/value.h>
#include <json/writer.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <utility>

namespace
{

// Archive of request: Crown_##.xyz and bases.json in zip root; zip is removed with it
struct Archive
{
    std::filesystem::path zip;
    size_t preparedTeethCount = 0;
    std::string folder; // where crowns were prepared, for log

    Archive() = default;
    // moved, zip is the new owner's to remove
    Archive( Archive&& other ) noexcept
      : zip( std::exchange( other.zip, {} ) ), preparedTeethCount( other.preparedTeethCount ),
        folder( std::move( other.folder ) )
    {}
    Archive( const Archive& ) = delete;
    Archive& operator=( const Archive& ) = delete;
    ~Archive()
    {
        std::error_code cleanupEc;
        if ( !zip.empty() )
            std::filesystem::remove( zip, cleanupEc );
    }
};

// Answer of /predict, checked: transforms by tooth key and how their rotation is written
struct PredictAnswer
{
    Json::Value teeth;
    std::string rotationMode;
};

// Progress while the server works: 0.25..0.95; 0.95-1.0 is left for reading the answer
constexpr float cPollProgressStart = 0.25f;
constexpr float cPollProgressEnd = 0.95f;

// Reports pseudo-progress over @p timeout from now, so the bar is not stuck while the server works; false once canceled
std::function<bool()> sPollProgress( const MR::ProgressCallback& progressCb, const std::chrono::milliseconds timeout )
{
    return [progressCb, timeout, start = std::chrono::steady_clock::now()]()
    {
        const auto elapsed = std::chrono::steady_clock::now() - start;
        const float frac = std::clamp(
            std::chrono::duration<float>( elapsed ).count() / std::chrono::duration<float>( timeout ).count(), 0.0f,
            1.0f );
        return MR::reportProgress( progressCb, cPollProgressStart + frac * ( cPollProgressEnd - cPollProgressStart ) );
    };
}

// Body of POST /predict in one line: idempotency_key, case_id, zip_bytes_b64, model_id when picked, locked_teeth
std::string sPredictRequestBody(
    const FinalPos::PredictionRequest& request, const std::vector<std::uint8_t>& zipBytes,
    const std::string& idempotencyKey )
{
    Json::Value requestBody( Json::objectValue );
    requestBody["idempotency_key"] = idempotencyKey;
    requestBody["case_id"] = request.caseId;
    requestBody["zip_bytes_b64"] = MR::encode64( zipBytes.data(), zipBytes.size() );
    // Omit model_id when no specific model is picked: server-side default applies.
    if ( !request.options.modelId.empty() )
        requestBody["model_id"] = request.options.modelId;
    // Always send `locked_teeth` (empty array when nothing is locked) per the API contract.
    Json::Value lockedTeethJson( Json::arrayValue );
    for ( const auto& uniId : request.lockedTeethUniversalIds )
        lockedTeethJson.append( uniId );
    requestBody["locked_teeth"] = std::move( lockedTeethJson );

    Json::StreamWriterBuilder writerBuilder;
    writerBuilder["indentation"] = "";
    return Json::writeString( writerBuilder, requestBody );
}

// Body of POST /predict with archive at @p zipPath; error when it cannot be read or is over server's limit
MR::Expected<std::string> sReadRequestBody(
    const FinalPos::PredictionRequest& request, const std::filesystem::path& zipPath,
    const std::string& idempotencyKey )
{
    std::ifstream zipStream( zipPath, std::ios::binary );
    if ( !zipStream )
        return MR::unexpected( std::string( "AI Final Position: failed to open request zip for reading." ) );
    const std::vector<std::uint8_t> zipBytes(
        ( std::istreambuf_iterator<char>( zipStream ) ), std::istreambuf_iterator<char>() );

    // Server-side MAX_UPLOAD_BYTES guards the decoded zip; reject early with a specific message
    // instead of letting the request fail with zip_too_large.
    if ( zipBytes.size() > request.maxRequestZipBytes )
        return MR::unexpected(
            fmt::format(
                "AI Final Position: request zip is {} bytes, exceeds server limit of {} bytes.", zipBytes.size(),
                request.maxRequestZipBytes ) );

    // raw bytes go as this returns: the body holds them as base64
    auto body = sPredictRequestBody( request, zipBytes, idempotencyKey );
    // case_id and the base64 zip payload are treated as PII -> Sensitive sink for sanitization.
    Logs::Sensitive::info( "AI Final Position: /predict request: {}", body );
    return body;
}

// POST /predict of @p body with session's token, as every request to services; no token - error, nothing sent
MR::Expected<WebServices::Request> sPredictRequest(
    const std::string& url, const int timeoutMs, const std::string& body )
{
    auto req = WebServices::makeAuthorizedRequest( url, timeoutMs );
    if ( !req )
        return MR::unexpected( fmt::format( "AI Final Position: /predict not sent: {}", req.error() ) );
    req->request.setMethod( WebServices::Request::Method::Post );
    req->request.setBody( body );
    req->request.setLogName( "AI Final Position /predict" );
    return std::move( req->request );
}

// Charge when asked, then POST /predict of @p body until answered, polling while it processes. Progress 0.25..0.95;
// cancel by @p progressCb gives operation canceled
MR::Expected<Json::Value> sPostUntilAnswered(
    const FinalPos::PredictionRequest& request, const std::string& body, const MR::ProgressCallback& progressCb )
{
    const auto serviceStart = std::chrono::steady_clock::now();
    const auto reportPollProgress = sPollProgress( progressCb, request.timeout );

    // Charged once request is sure to go: what failed locally before, or was canceled, costs nothing. On worker
    // thread, because request is synchronous
    if ( !reportPollProgress() )
        return MR::unexpectedOperationCanceled();
    if ( request.options.chargeMeteredAction )
    {
        const auto charged =
            WebServices::chargeMeteredAction( request.cloudCaseId, WebServices::MeteredAction::AI_FINAL_POSITION );
        if ( !charged )
            return MR::unexpected( charged.error() );
    }

    // Retry loop: 200 -> answer, 202 -> wait + retry with same idempotency_key, errors -> report
    const auto pollDeadline = serviceStart + request.timeout;
    static const std::vector<int> cPredictAcceptedCodes{ 200, 202 };
    for ( int attempt = 1;; ++attempt )
    {
        if ( !reportPollProgress() )
            return MR::unexpectedOperationCanceled();

        auto predict = sPredictRequest( request.predictUrl, request.httpSessionTimeoutMs, body );
        if ( !predict )
            return MR::unexpected( predict.error() );
        // waited for on this task's thread: synchronous request would run as synchronous XHR on browser's thread
        // in wasm, deaf to Cancel, and hang for good when network drops
        const auto rawResp = WebServices::sendRequestAndWait(
            std::move( *predict ),
            { .timeoutMs = request.httpSessionTimeoutMs,
              .isCanceled = [&reportPollProgress] { return !reportPollProgress(); } } );
        if ( !reportPollProgress() )
            return MR::unexpectedOperationCanceled();

        // parseResponseWithRequiredCodes rejects transport errors (code == 0), 4xx, 5xx and anything not in
        // { 200, 202 }, with formatted message
        const auto parseRes = WebServices::parseResponseWithRequiredCodes( rawResp, cPredictAcceptedCodes );
        if ( !parseRes )
            return MR::unexpected( fmt::format( "AI Final Position: /predict failed: {}", parseRes.error() ) );

        const int httpCode = rawResp.code;
        Json::Value answer = FinalPosPredictionUtils::extractWebRequestBody( rawResp );

        if ( httpCode == 200 )
        {
            const auto serviceDurationMs =
                std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::steady_clock::now() - serviceStart )
                    .count();
            Logs::info(
                "AI Final Position: /predict service call took {} ms ({} polling attempts).", serviceDurationMs,
                attempt );
            // Response is small (transforms only); Sensitive sink, as body echoes case_id and prediction id
            Logs::Sensitive::info( "AI Final Position: /predict 200 response: {}", answer.toStyledString() );
            MR::reportProgress( progressCb, cPollProgressEnd );
            return answer;
        }
        else if ( httpCode != 202 )
        {
            // parseResponseWithRequiredCodes already restricted to { 200, 202 }: unreachable unless that changes
            return MR::unexpected(
                fmt::format( "AI Final Position: unexpected HTTP code {} from /predict.", httpCode ) );
        }

        // httpCode == 202 PROCESSING
        const std::string status = ( answer.isObject() && answer.isMember( "status" ) && answer["status"].isString() )
            ? answer["status"].asString()
            : std::string{};
        Logs::info(
            "AI Final Position: /predict 202 (status='{}'), attempt {}, retry in {} ms.",
            status.empty() ? "<empty>" : status, attempt, request.pollInterval.count() );

        if ( std::chrono::steady_clock::now() >= pollDeadline )
            return MR::unexpected(
                fmt::format(
                    "AI Final Position: /predict still PROCESSING after {} ms; try again later.",
                    request.timeout.count() ) );

        if ( !WebServices::waitCancelable( request.pollInterval, request.cancelPollInterval, reportPollProgress ) )
            return MR::unexpectedOperationCanceled();
    }
}

// Crowns of request as clouds with bases.json, zipped. Progress 0.02..0.15
MR::Expected<Archive> sMakeArchive( const FinalPos::PredictionRequest& request, const MR::ProgressCallback& progressCb )
{
    const auto archivePrepStart = std::chrono::steady_clock::now();
    Archive archive;

    // temporary working folder for request payload
    const auto tempFolder = MR::UniqueTemporaryFolder();
    const std::filesystem::path tempRoot = tempFolder;
    archive.folder = PathUtils::pathToString( tempRoot );

    Json::Value basesRoot( Json::objectValue );
    std::vector<ToothID> preparedTids;

    // filter teeth, then run FPS sampling and bases.json entry build in parallel
    std::vector<FinalPosPredictionUtils::ToothWork> toothWorks = FinalPosPredictionUtils::prepareToothWorks(
        request.teeth, request.toMlXfs, request.options.predictFromCurrent, request.currentToothXf,
        request.fpsSampleCount );
    MR::reportProgress( progressCb, 0.06f );

    // serial: write Crown_##.xyz files and merge basesRoot / preparedTids.
    // Serial keeps the merge order stable across runs and avoids unsafe concurrent FS writes in WASM.
    preparedTids.reserve( toothWorks.size() );
    const size_t sampledCount = std::count_if(
        toothWorks.begin(), toothWorks.end(), []( const FinalPosPredictionUtils::ToothWork& w ) { return w.sampled; } );
    size_t savedCount = 0;
    for ( auto& w : toothWorks )
    {
        if ( !w.sampled )
            continue;
        const std::filesystem::path cloudPath = tempRoot / fmt::format( "Crown_{}.xyz", w.toothKey );
        if ( const auto saved = MR::PointsSave::toXyz( w.cloud, cloudPath ); !saved.has_value() )
        {
            Logs::warn( "AI Final Position: failed to write cloud for tooth {}: {}", w.tid.fdi(), saved.error() );
            continue;
        }
        w.ok = true;
        basesRoot[w.toothKey] = std::move( w.perTooth );
        preparedTids.push_back( w.tid );
        ++savedCount;
        MR::reportProgress( progressCb, 0.06f + 0.04f * float( savedCount ) / float( sampledCount ) );
    }
    MR::reportProgress( progressCb, 0.10f );

    if ( preparedTids.empty() )
        return MR::unexpected( std::string( "AI Final Position: no crowns were prepared for request." ) );
    archive.preparedTeethCount = preparedTids.size();

    if ( !Utils::FileIO::saveUTF8JsonToFile( basesRoot, tempRoot / "bases.json" ) )
        return MR::unexpected( std::string( "AI Final Position: failed to write bases.json." ) );
    MR::reportProgress( progressCb, 0.15f );

    // zip of the folder, beside it: the folder goes as this returns
    archive.zip = tempRoot;
    archive.zip += ".zip";
    if ( const auto zipRes = MR::compressZip( archive.zip, tempRoot, MR::CompressZipSettings{} ); !zipRes )
        return MR::unexpected( fmt::format( "AI Final Position: failed to create request zip: {}", zipRes.error() ) );

    const auto archivePrepDurationMs =
        std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::steady_clock::now() - archivePrepStart )
            .count();
    Logs::info( "AI Final Position: archive preparation took {} ms.", archivePrepDurationMs );
    return archive;
}

// Network part of prediction: body of request from @p zipPath, charge when asked, POST /predict until answered,
// answer checked against what was sent. Progress 0.25..0.95
MR::Expected<PredictAnswer> sAskPredict(
    const FinalPos::PredictionRequest& request, const std::filesystem::path& zipPath,
    const MR::ProgressCallback& progressCb )
{
    // Fresh per call; stable across this call's 202-PROCESSING retries so the server dedupes.
    // (Could derive from an input checksum to cache repeats - see final-pos-ml.md TODO.)
    const std::string idempotencyKey = Utils::Random::generateUuidStr();
    const auto body = sReadRequestBody( request, zipPath, idempotencyKey );
    if ( !body )
        return MR::unexpected( body.error() );
    MR::reportProgress( progressCb, 0.25f );

    const auto response = sPostUntilAnswered( request, *body, progressCb );
    if ( !response )
        return MR::unexpected( response.error() );

    std::string error;
    const auto validated =
        FinalPosPredictionUtils::validatePredictResponse( *response, idempotencyKey, request.caseId, error );
    if ( !validated )
        return MR::unexpected( error );
    return PredictAnswer{ .teeth = *validated->teethNode, .rotationMode = validated->rotationMode };
}

// Prediction as job of workflow-jobs-service on case; service charges case itself. Progress 0.25..0.95
MR::Expected<PredictAnswer> sAskJob(
    const FinalPos::PredictionRequest& request, const std::filesystem::path& zipPath,
    const MR::ProgressCallback& progressCb )
{
    WebServices::FinalPosJob job{
        .jobsUrl = request.jobsUrl,
        .caseCode = request.cloudCaseId,
        .modelId = request.options.modelId,
        .archive = zipPath,
        .httpTimeoutMs = request.httpSessionTimeoutMs,
        .jobTimeout = request.jobTimeout,
        .pollInterval = request.pollInterval,
        .cancelPollInterval = request.cancelPollInterval,
    };
    for ( const auto& uniId : request.lockedTeethUniversalIds )
    {
        if ( const auto number = MLHelpers::Strings::toNumber<int>( uniId ) )
            job.lockedTeeth.push_back( *number );
    }

    const auto result = WebServices::runFinalPosJob( job, sPollProgress( progressCb, request.jobTimeout ) );
    if ( !result )
        return MR::unexpected( result.error() );
    MR::reportProgress( progressCb, cPollProgressEnd );

    std::string error;
    const auto validated = FinalPosPredictionUtils::validatePredictResult( *result, error );
    if ( !validated )
        return MR::unexpected( error );
    return PredictAnswer{ .teeth = *validated->teethNode, .rotationMode = validated->rotationMode };
}

// Final xf of tooth @p tid in basis of its jaw, from its entry @p xfNode of answer; error when unusable
MR::Expected<MR::AffineXf3f> sToothFinalXf(
    const FinalPos::PredictionRequest& request, const PredictAnswer& answer, const ToothID tid,
    const Json::Value& xfNode, const std::string& toothKey )
{
    // validatePredictResponse already rejects other modes
    const auto parsedXf = answer.rotationMode == "quat" ? FinalPosPredictionUtils::parseQuatXf( xfNode, toothKey )
                                                        : FinalPosPredictionUtils::parseMatrixXf( xfNode, toothKey );
    if ( !parsedXf )
        return MR::unexpected( parsedXf.error() );
    MR::AffineXf3f finalXf = *parsedXf;

    // Back out of the ML basis of this tooth's own jaw: XF_jaw = M^-1 * XF_ml * M.
    // Predict-from-current returns a delta on currentToothXf, so compose it with the snapshot below.
    const MR::AffineXf3f& toMl = request.toMlXfs( tid );
    finalXf = toMl.inverse() * finalXf * toMl;
    if ( request.options.predictFromCurrent )
    {
        if ( !request.currentToothXf.index()[tid] )
            return MR::unexpected(
                fmt::format(
                    "AI Final Position: response includes tooth {} not in current-position snapshot.", tid.fdi() ) );
        finalXf = finalXf * request.currentToothXf[tid];
    }

    return finalXf;
}

// Transforms of answer for teeth this prediction may move, those that change final stage
FinalPos::Prediction sReadPrediction( const FinalPos::PredictionRequest& request, const PredictAnswer& answer )
{
    FinalPos::Prediction prediction;
    const auto toothKeys = answer.teeth.getMemberNames();
    prediction.responseTransformsCount = toothKeys.size();

    for ( const auto& toothKey : toothKeys )
    {
        const Json::Value& xfNode = answer.teeth[toothKey];
        if ( !xfNode.isObject() )
        {
            Logs::error( "AI Final Position: invalid transform node for key '{}'.", toothKey );
            continue;
        }

        const auto parsedTid = FinalPosPredictionUtils::parseToothIdFromKey( toothKey );
        if ( !parsedTid )
        {
            Logs::warn( "{} Skipping tooth.", parsedTid.error() );
            continue;
        }
        const ToothID tid = *parsedTid;

        if ( !request.movableTids[tid] )
        {
            Logs::warn(
                "AI Final Position: response includes tooth {} that this run may not move (locked in fine position or outside the region); skipping.",
                tid.fdi() );
            continue;
        }

        const auto finalXf = sToothFinalXf( request, answer, tid, xfNode, toothKey );
        if ( !finalXf )
        {
            Logs::warn( "{} Skipping tooth.", finalXf.error() );
            continue;
        }

        // Compare against snapshot of previous final xf rather than reading the live data model
        // from this worker thread. If the tooth wasn't in the snapshot at all, treat it as changed.
        const bool unchanged = request.currentFinalXf.index()[tid] && request.currentFinalXf[tid] == *finalXf;
        if ( !unchanged )
        {
            prediction.newTeethXf[tid] = *finalXf;
            prediction.changedIds.insert( tid );
            ++prediction.applied;
        }
    }

    return prediction;
}

} // namespace

namespace FinalPos
{

MR::Expected<PredictionRequest> makePredictionRequest(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& region, const PredictionOptions& options )
{
    if ( !jawPair )
        return MR::unexpected( std::string( "AI Final Position: no active jaw pair." ) );

    const int finalStageIndex = DataModel::getTeethFinalStageIndex( jawPair, JawType::Unknown );

    PredictionRequest request;
    // Pass non-movable teeth as `locked_teeth`. Extracted teeth aren't returned by getTeethPresented.
    for ( const auto& toothIt : DataModel::getTeethPresented( jawPair, finalStageIndex, JawType::Unknown ) )
    {
        if ( !toothIt.value() )
            continue;
        const ToothID tid = toothIt.id();
        request.teeth[tid] = toothIt.value();
        // a tooth outside the region keeps its status; the model is only told it may not move
        if ( !DataModel::isToothMovable( jawPair, tid ) || !region[tid] )
            request.lockedTeethUniversalIds.push_back( fmt::format( "{:02d}", tid.universal() ) );
    }
    if ( request.teeth.empty() )
        return MR::unexpected( std::string( "AI Final Position: no teeth to export." ) );

    // Worker uses this bitset (not the live model) to decide which response transforms to apply
    for ( const auto& tooth : request.teeth )
    {
        if ( tooth.value() && DataModel::isToothMovableInFinePos( jawPair, tooth.id() ) )
            request.movableTids.insert( tooth.id() );
    }
    request.movableTids = request.movableTids & region;
    if ( request.movableTids.count() == 0 )
        return MR::unexpected(
            std::string( "AI Final Position: no tooth of the region is movable in final position." ) );

    // TODO: get rid of preXf by using the ML-prediction service in SI default basis
    // Crown is stored in basis of its own jaw, and upper jaw carries articulation: without it that arch
    // reaches model in pose it stood in before bite was found
    const auto maybeToMlXfs = DataModel::buildJawsToMlBasisXfs( jawPair, DataModel::getMlBasisDirections() );
    if ( !maybeToMlXfs )
        return MR::unexpected( "AI Final Position: " + maybeToMlXfs.error() );
    request.toMlXfs = *maybeToMlXfs;

    const auto& theCase = DataModel::Case::instance();
    request.caseId = theCase.getCaseName();
    request.cloudCaseId = theCase.getCloudCMSId();
    request.workflowJobs = WebServices::getWebJobsParams().finalPosApi == WebServices::FinalPosApiType::workflowJobs;
    if ( request.workflowJobs )
    {
        // job keeps its archive and answer in case
        const auto caseCode = WebServices::caseCodeForAiJob();
        if ( !caseCode )
            return MR::unexpected( "AI Final Position: " + caseCode.error() );
        request.cloudCaseId = *caseCode;
    }
    request.options = options;
    // workflow-jobs service charges job of its own
    request.options.chargeMeteredAction = options.chargeMeteredAction && !request.workflowJobs;

    // currentToothXf = current positions the prediction is a delta on top of;
    // currentFinalXf = previous final xf, used at apply time to skip unchanged teeth
    for ( const auto& tooth : request.teeth )
    {
        if ( !tooth.value() )
            continue;
        const ToothID tid = tooth.id();
        request.currentFinalXf[tid] = tooth.value()->getStages().getFinalXf();
        if ( options.predictFromCurrent )
            request.currentToothXf[tid] = tooth.value()->xf();
    }

    const int fpsSampleCount = MLHelpers::getConfig<int, "technical.FinalPosPlugin.AIPrediction.fpsSampleCount">();
    if ( fpsSampleCount <= 0 )
        return MR::unexpected(
            fmt::format( "AI Final Position: configured fpsSampleCount must be > 0, got {}.", fpsSampleCount ) );
    request.fpsSampleCount = static_cast<size_t>( fpsSampleCount );

    // Server-side MAX_UPLOAD_BYTES guards the decoded zip
    const int maxRequestZipBytes =
        MLHelpers::getConfig<int, "technical.FinalPosPlugin.AIPrediction.maxRequestZipBytes">();
    if ( maxRequestZipBytes <= 0 )
        return MR::unexpected(
            fmt::format(
                "AI Final Position: configured maxRequestZipBytes must be > 0, got {}.", maxRequestZipBytes ) );
    request.maxRequestZipBytes = static_cast<size_t>( maxRequestZipBytes );

    request.predictUrl = WebServices::getEnvironment().webConfigurationServiceUrl +
        MLHelpers::getConfig<std::string, "technical.FinalPosPlugin.AIPrediction.predictPath">();

    // Backend typically completes within ~10 s; the timeout budget gives ~3x margin
    request.pollInterval = std::chrono::milliseconds(
        MLHelpers::getConfig<int, "technical.FinalPosPlugin.AIPrediction.predictPollIntervalMs">() );
    request.timeout = std::chrono::milliseconds(
        MLHelpers::getConfig<int, "technical.FinalPosPlugin.AIPrediction.predictTimeoutMs">() );
    request.cancelPollInterval = std::chrono::milliseconds(
        MLHelpers::getConfig<int, "technical.FinalPosPlugin.AIPrediction.predictCancelPollIntervalMs">() );
    request.httpSessionTimeoutMs =
        MLHelpers::getConfig<int, "technical.FinalPosPlugin.AIPrediction.httpSessionTimeoutMs">();
    request.jobsUrl = WebServices::getEnvironment().webApiUrl + "/final-position";
    request.jobTimeout = std::chrono::milliseconds(
        MLHelpers::getConfig<int, "technical.FinalPosPlugin.AIPrediction.workflowJobTimeoutMs">() );
    if ( request.pollInterval.count() <= 0 || request.timeout.count() <= 0 || request.cancelPollInterval.count() <= 0 ||
         request.httpSessionTimeoutMs <= 0 || request.jobTimeout.count() <= 0 )
        return MR::unexpected(
            fmt::format(
                "AI Final Position: invalid polling config (pollIntervalMs={}, timeoutMs={}, cancelPollIntervalMs={}, httpSessionTimeoutMs={}, workflowJobTimeoutMs={}); all must be > 0.",
                request.pollInterval.count(), request.timeout.count(), request.cancelPollInterval.count(),
                request.httpSessionTimeoutMs, request.jobTimeout.count() ) );
    return request;
}

MR::Expected<Prediction> predict( const PredictionRequest& request, const MR::ProgressCallback& progressCb )
{
    MR::reportProgress( progressCb, 0.02f );
    const auto archive = sMakeArchive( request, progressCb );
    if ( !archive )
        return MR::unexpected( archive.error() );

    const auto answer = request.workflowJobs ? sAskJob( request, archive->zip, progressCb )
                                             : sAskPredict( request, archive->zip, progressCb );
    if ( !answer )
        return MR::unexpected( answer.error() );

    auto prediction = sReadPrediction( request, *answer );
    prediction.preparedTeethCount = archive->preparedTeethCount;
    prediction.tempRootStr = archive->folder;
    MR::reportProgress( progressCb, 1.0f );
    return prediction;
}

void applyPrediction( const std::shared_ptr<DataModel::JawPair>& jawPair, const Prediction& prediction )
{
    TeethTransforms::updateTeethFinalTransformsInDataModel( jawPair, prediction.newTeethXf );
    updateTeethXf( jawPair );
}

} // namespace FinalPos
