#include "FinalPosPredictionUtils.h"

#include "Geometry/PointCloudUtils.h"
#include "Geometry/QuatUtils.h"

#include "Utils/FloatUtils.h"

#include "MRMesh/MRQuaternion.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRSerializer.h"

#include <fmt/format.h>
#include <tbb/parallel_for_each.h>

#include <boost/algorithm/string/trim.hpp>

namespace FinalPosPredictionUtils
{

std::optional<ValidatedPredictPayload> validatePredictResponse(
    const Json::Value& predictResponse, const std::string& sentIdempotencyKey, const std::string& sentCaseId,
    std::string& outErr )
{
    if ( !predictResponse.isObject() )
    {
        outErr = "AI Final Position: invalid /predict response root.";
        return std::nullopt;
    }

    auto readStringField = []( const Json::Value& node, const char* key ) -> std::string
    {
        return ( node.isMember( key ) && node[key].isString() ) ? node[key].asString() : std::string{};
    };
    const std::string responseIdempotencyKey = readStringField( predictResponse, "idempotency_key" );
    const std::string responseStatus = readStringField( predictResponse, "status" );
    const std::string responsePredictionId = readStringField( predictResponse, "prediction_id" );
    const std::string responseCaseId = readStringField( predictResponse, "case_id" );
    Logs::info(
        "AI Final Position: /predict response idempotency_key='{}', status='{}', prediction_id='{}', case_id='{}'.",
        responseIdempotencyKey.empty() ? "<empty>" : responseIdempotencyKey,
        responseStatus.empty() ? "<empty>" : responseStatus,
        responsePredictionId.empty() ? "<empty>" : responsePredictionId,
        responseCaseId.empty() ? "<empty>" : responseCaseId );

    if ( responseIdempotencyKey != sentIdempotencyKey )
    {
        Logs::error(
            "AI Final Position: response idempotency_key='{}' does not match sent '{}'.",
            responseIdempotencyKey.empty() ? "<empty>" : responseIdempotencyKey, sentIdempotencyKey );
    }

    // Safety: refuse to apply transforms if the server echoed a different case. This catches
    // proxy/routing bugs that would otherwise silently move teeth on the wrong patient.
    if ( responseCaseId != sentCaseId )
    {
        Logs::warn(
            "AI Final Position: response case_id='{}' does not match sent '{}'; re-checking trimmed and lower-cased values. Backend developers should be notified.",
            responseCaseId.empty() ? "<empty>" : responseCaseId, sentCaseId );

        // SP:: trimming before comparison is just a hot-fix for unreasonable trimming of sentCaseId on the service side
        auto trimmedResponseCaseId = MR::toLower( responseCaseId );
        boost::algorithm::trim( trimmedResponseCaseId );

        auto trimmedSentCaseId = MR::toLower( sentCaseId );
        boost::algorithm::trim( trimmedSentCaseId );

        if ( trimmedResponseCaseId != trimmedSentCaseId )
        {
            outErr = fmt::format(
                "AI Final Position: response case_id='{}' does not match sent '{}'; aborting.",
                responseCaseId.empty() ? "<empty>" : responseCaseId, sentCaseId );
            return std::nullopt;
        }
    }

    if ( responseStatus != "COMPLETED" )
    {
        outErr = fmt::format(
            "AI Final Position: /predict returned non-COMPLETED status '{}'.",
            responseStatus.empty() ? "<empty>" : responseStatus );
        return std::nullopt;
    }

    if ( !predictResponse.isMember( "result" ) || !predictResponse["result"].isObject() )
    {
        outErr = "AI Final Position: /predict response is missing 'result' object.";
        return std::nullopt;
    }

    const Json::Value& payload = predictResponse["result"];
    if ( !payload.isMember( "output_rotation_mode" ) || !payload["output_rotation_mode"].isString() ||
         !payload.isMember( "teeth" ) || !payload["teeth"].isObject() )
    {
        outErr = "AI Final Position: 'result' is missing required fields (output_rotation_mode, teeth).";
        return std::nullopt;
    }

    const std::string rotationMode = payload["output_rotation_mode"].asString();
    if ( rotationMode != "matrix" && rotationMode != "quat" )
    {
        outErr = fmt::format( "AI Final Position: unsupported output_rotation_mode '{}'.", rotationMode );
        return std::nullopt;
    }

    const std::string modelId = readStringField( payload, "model_id" );
    const std::string adapter = readStringField( payload, "adapter" );
    Logs::info(
        "AI Final Position: model_id='{}', adapter='{}', output_rotation_mode='{}'.",
        modelId.empty() ? "<empty>" : modelId, adapter.empty() ? "<empty>" : adapter, rotationMode );

    return ValidatedPredictPayload{ .teethNode = &payload["teeth"], .rotationMode = rotationMode };
}

ToothID parseToothIdFromKey( const std::string& toothKey )
{
    int universal = 0;
    try
    {
        size_t parsedLen = 0;
        universal = std::stoi( toothKey, &parsedLen );
        if ( parsedLen != toothKey.size() )
        {
            Logs::error( "AI Final Position: invalid tooth key '{}'.", toothKey );
            return ToothID{};
        }
    }
    catch ( const std::exception& )
    {
        Logs::error( "AI Final Position: invalid tooth key '{}'.", toothKey );
        return ToothID{};
    }

    const ToothID tid = ToothID::fromUniversal( universal );
    if ( !tid.isValid() )
    {
        Logs::error( "AI Final Position: universal tooth id '{}' out of 1..32.", universal );
        return ToothID{};
    }
    return tid;
}

std::optional<MR::AffineXf3f> parseQuatXf( const Json::Value& xfNode, const std::string& toothKey )
{
    if ( !xfNode.isMember( "quat" ) || !xfNode["quat"].isObject() || !xfNode.isMember( "translation" ) ||
         !xfNode["translation"].isObject() )
    {
        Logs::error( "AI Final Position: expected quat+translation for key '{}'.", toothKey );
        return std::nullopt;
    }
    const Json::Value& qj = xfNode["quat"];
    if ( !qj.isMember( "a" ) || !qj["a"].isNumeric() || !qj.isMember( "b" ) || !qj["b"].isNumeric() ||
         !qj.isMember( "c" ) || !qj["c"].isNumeric() || !qj.isMember( "d" ) || !qj["d"].isNumeric() )
    {
        Logs::error( "AI Final Position: invalid quaternion json for key '{}'.", toothKey );
        return std::nullopt;
    }

    auto quat = MR::Quaternionf( qj["a"].asFloat(), qj["b"].asFloat(), qj["c"].asFloat(), qj["d"].asFloat() );

    if ( !xfNode["translation"].isMember( "x" ) || !xfNode["translation"]["x"].isNumeric() ||
         !xfNode["translation"].isMember( "y" ) || !xfNode["translation"]["y"].isNumeric() ||
         !xfNode["translation"].isMember( "z" ) || !xfNode["translation"]["z"].isNumeric() )
    {
        Logs::error( "AI Final Position: invalid translation json for key '{}'.", toothKey );
        return std::nullopt;
    }
    MR::Vector3f translation;
    MR::deserializeFromJson( xfNode["translation"], translation );

    if ( !Utils::Float::isFinite( quat ) || !Utils::Float::isFinite( translation ) )
    {
        Logs::error( "AI Final Position: non-finite quat/translation for key '{}'.", toothKey );
        return std::nullopt;
    }

    if ( QuatUtils::isDegenerateNorm( quat ) )
    {
        Logs::error( "AI Final Position: zero-length quaternion for key '{}'.", toothKey );
        return std::nullopt;
    }
    quat = quat.normalized();

    MR::AffineXf3f finalXf;
    finalXf.A = MR::Matrix3f( quat );
    finalXf.b = translation;
    return finalXf;
}

std::optional<MR::AffineXf3f> parseMatrixXf( const Json::Value& xfNode, const std::string& toothKey )
{
    if ( !xfNode.isMember( "XF" ) || !xfNode["XF"].isObject() )
    {
        Logs::error( "AI Final Position: expected MeshLib XF object for key '{}'.", toothKey );
        return std::nullopt;
    }

    MR::AffineXf3f finalXf;
    const Json::Value& xfOnlyNode = xfNode["XF"];
    try
    {
        MR::deserializeFromJson( xfOnlyNode, finalXf );
    }
    catch ( ... )
    {
        Logs::error( "AI Final Position: failed to deserialize MeshLib XF for key '{}'.", toothKey );
        return std::nullopt;
    }

    if ( !Utils::Float::isFinite( finalXf ) )
    {
        Logs::error( "AI Final Position: non-finite MeshLib XF transform for key '{}'.", toothKey );
        return std::nullopt;
    }

    // Guards against the server returning a matrix with shear/reflection/scale that would
    // silently distort the tooth.
    // TODO: verify that XfUtils::isOrthonormal's tolerance (eps = 1e-5 on both
    // |det - 1| and ||A * A^T - I||^2) is not too strict for the float drift the prediction
    // service actually produces. Previously this was a looser local check
    // (||A^T * A - I||^2 > 1e-4 || det <= 0); if real server responses get rejected here,
    // either relax the eps in XfUtils::isOrthonormal or restore a local check.
    if ( !XfUtils::isOrthonormal( finalXf.A ) )
    {
        Logs::error(
            "AI Final Position: non-orthonormal rotation for key '{}' (det = {:.4f}).", toothKey, finalXf.A.det() );
        return std::nullopt;
    }

    return finalXf;
}

std::optional<std::vector<ToothWork>> prepareToothWorks(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DataModel::ToMlBasisXfs& toMlXfs,
    bool predictFromCurrent, const DentalContainer<MR::AffineXf3f>& currentToothXfSnapshot, std::string& outErr )
{
    const int fpsSampleCountCfg = MLHelpers::getConfig<int, "technical.FinalPosPlugin.AIPrediction.fpsSampleCount">();
    if ( fpsSampleCountCfg <= 0 )
    {
        outErr = fmt::format( "AI Final Position: configured fpsSampleCount must be > 0, got {}.", fpsSampleCountCfg );
        return std::nullopt;
    }
    const size_t fpsSampleCount = static_cast<size_t>( fpsSampleCountCfg );

    std::vector<ToothWork> toothWorks;
    toothWorks.reserve( static_cast<size_t>( teeth.count() ) );
    for ( const auto& tooth : teeth )
    {
        if ( !tooth.value() )
            continue;

        const DataModel::Tooth& toothObj = *tooth.value();
        const ToothID tid = tooth.id();
        const auto& maybeCrownFaces = toothObj.getCrownFaces();
        if ( !maybeCrownFaces || maybeCrownFaces->none() )
        {
            Logs::error( "AI Final Position: tooth {} has no crown faces.", tid.fdi() );
            continue;
        }

        if ( !toothObj.meshPtr() )
        {
            Logs::warn( "AI Final Position: tooth {} has no mesh.", tid.fdi() );
            continue;
        }
        const MR::AffineXf3f& toMl = toMlXfs( tid );
        const MR::AffineXf3f effectiveXf = predictFromCurrent ? ( toMl * currentToothXfSnapshot[tid] ) : toMl;
        toothWorks.push_back(
            ToothWork{
                .tid = tid,
                .tooth = &toothObj,
                .effectiveXf = effectiveXf,
                .perTooth = Json::Value( Json::objectValue ) } );
    }

    tbb::parallel_for_each(
        toothWorks.begin(), toothWorks.end(),
        [fpsSampleCount]( ToothWork& w )
        {
            const DataModel::Tooth& toothObj = *w.tooth;
            const MR::Mesh& toothMesh = *toothObj.meshPtr();
            // it's guaranteed that there is a non-empty crown region
            const MR::FaceBitSet& crownFaces = *toothObj.getCrownFaces();

            // Collect crown vertices directly from the tooth mesh.
            const MR::VertBitSet crownVerts = MR::getIncidentVerts( toothMesh.topology, crownFaces );
            if ( crownVerts.none() )
            {
                Logs::warn( "AI Final Position: no incident vertices for crown of tooth {}.", w.tid.fdi() );
                return;
            }

            // Build point cloud from crown vertices and deterministically sample to exactly
            // fpsSampleCount points. If the crown has fewer verts, the FPS helper cycles
            // already-selected indices to pad up to the requested count.
            std::vector<MR::Vector3f> pointsForFps;
            pointsForFps.reserve( crownVerts.count() );
            for ( const MR::VertId v : crownVerts )
                pointsForFps.push_back( toothMesh.points[v] );

            const auto sampledIdx = PointCloudUtils::farthestPointSampleDeterministic( pointsForFps, fpsSampleCount );
            if ( !sampledIdx )
            {
                Logs::warn(
                    "AI Final Position: FPS sampling failed for tooth {}: {}", w.tid.fdi(), sampledIdx.error() );
                return;
            }

            w.cloud.points.reserve( sampledIdx->size() );
            for ( const size_t idx : *sampledIdx )
                w.cloud.addPoint( w.effectiveXf( pointsForFps[idx] ) );

            w.toothKey = fmt::format( "{:02d}", w.tid.universal() );

            // bases.json entry (buccal / occlusal / origin, same semantic contract as console export).
            // All three are transformed into the ML frame by effectiveXf
            // (= preXf [* currentToothXf when predicting from current position]).
            MR::serializeToJson( w.effectiveXf.linearOnly( toothObj.getBuccalDirection() ), w.perTooth["buccal"] );
            MR::serializeToJson( w.effectiveXf.linearOnly( toothObj.getOcclusalDirection() ), w.perTooth["occlusal"] );
            MR::serializeToJson( w.effectiveXf( toothObj.getOrigin() ), w.perTooth["origin"] );
            w.sampled = true;
        } );

    return toothWorks;
}

Json::Value extractWebRequestBody( const Json::Value& rawResp )
{
    if ( rawResp.isMember( "text" ) && rawResp["text"].isString() && !rawResp["text"].asString().empty() )
    {
        const auto parsed = MR::deserializeJsonValue( rawResp["text"].asString() );
        if ( parsed )
            return *parsed;
        return Json::Value{};
    }
    return rawResp;
}

} // namespace FinalPosPredictionUtils
