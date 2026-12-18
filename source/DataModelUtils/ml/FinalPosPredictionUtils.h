#pragma once

#include "../exports.h"

#include "DataModel/DentalContainer.h"
#include "DataModel/MlBasis.h"
#include "DataModel/Tooth.h"
#include "DataModel/ToothId.h"

#include "MRMesh/MRExpected.h"
#include "MRMesh/MRPointCloud.h"

#include <json/value.h>

#include <memory>
#include <optional>

// Helpers for the AI Final Position prediction flow: validate the /predict response, parse
// per-tooth transforms (quat or matrix), parse tooth keys, and prepare the per-tooth work list
// (filter + parallel FPS sampling).
namespace FinalPosPredictionUtils
{

struct ValidatedPredictPayload
{
    const Json::Value* teethNode = nullptr; // pointer into predictResponse - must not outlive it
    std::string rotationMode; // "matrix" or "quat"
};

// Validate the /predict response against the expected envelope and the values we sent.
// On success returns a populated ValidatedPredictPayload; on failure returns std::nullopt and writes
// a user-facing message into outErr. Mismatched idempotency_key is only logged (not fatal); a wrong
// case_id, non-COMPLETED status, missing/invalid result fields or unsupported rotation mode are fatal.
//
// Strict ML response contract:
// {
//   "idempotency_key": "<echo of request>",
//   "status": "COMPLETED",
//   "case_id": "...",
//   "prediction_id": "...",
//   "result": {
//     "model_id": "...",
//     "adapter": "...",
//     "output_rotation_mode": "matrix" | "quat", // EK: only "matrix" is supported for now
//     "teeth": {
//       "<universal-id>": {
//         // matrix mode:
//         "Name": "MeshLib Transform", // EK: I decided to use MR-format for easier checking in MI
//         "UniformScale": true,
//         "XF": { "A": { rowX: {x,y,z}, rowY: {x,y,z}, rowZ: {x,y,z} }, "b": {x,y,z} }
//         // quat mode:
//         // "quat": {...}, "translation": {...}
//       }
//     }
//   }
// }
DATAMODELUTILS_API std::optional<ValidatedPredictPayload> validatePredictResponse(
    const Json::Value& predictResponse, const std::string& sentIdempotencyKey, const std::string& sentCaseId,
    std::string& outErr );

// Validate the model's answer alone - "result" of the /predict response, the whole output.json of a workflow-jobs
// job: output_rotation_mode and teeth. Same outcome and outErr as validatePredictResponse
DATAMODELUTILS_API std::optional<ValidatedPredictPayload> validatePredictResult(
    const Json::Value& payload, std::string& outErr );

// Tooth of key of /predict response (e.g. "07") in Universal numbering; error, in English, when key is not a number
// or out of 1..32
DATAMODELUTILS_API MR::Expected<ToothID> parseToothIdFromKey( const std::string& toothKey );

// Per-tooth transform for output_rotation_mode="quat": { "quat": {a,b,c,d}, "translation": {x,y,z} }. Error on missing
// fields, wrong types, non-finite values or zero-length quaternion
DATAMODELUTILS_API MR::Expected<MR::AffineXf3f> parseQuatXf( const Json::Value& xfNode, const std::string& toothKey );

// Per-tooth transform for output_rotation_mode="matrix": { "XF": <MeshLib AffineXf3f json> }. Error on non-finite
// values or rotation with shear, reflection or scale
DATAMODELUTILS_API MR::Expected<MR::AffineXf3f> parseMatrixXf( const Json::Value& xfNode, const std::string& toothKey );

// Per-tooth work item passed through prepare -> parallel sample -> serial save phases.
// Held in a flat std::vector so the parallel phase can mutate disjoint slots without synchronization.
struct ToothWork
{
    ToothID tid;
    const DataModel::Tooth* tooth = nullptr;
    MR::AffineXf3f effectiveXf; // to the ML basis, times currentToothXf when predicting from current
    std::string toothKey; // filled in parallel phase
    Json::Value perTooth; // filled in parallel phase
    MR::PointCloud cloud; // filled in parallel phase, written to disk in serial phase
    bool sampled = false; // parallel phase succeeded (cloud + perTooth populated)
    bool ok = false; // set to true only if XYZ write + JSON entry succeeded
};

// Build the per-tooth work list for the AI Final Position request, then run FPS sampling
// and bases.json entry build for each tooth in parallel.
//
// Filtering pass is serial: skips teeth with no value, no crown faces (logged as error - violates
// the precondition that movable teeth have a crown) or no mesh (logged as warn - can legitimately
// happen for hidden / unprepared teeth). Order is preserved from `teeth`'s traversal so the
// later serial save merge is deterministic.
//
// Parallel pass mutates only disjoint slots in the returned vector (each tooth's own ToothWork);
// no synchronization required. Crown_##.xyz file I/O is intentionally NOT done here - it is left
// to the serial caller, since concurrent writes are unsafe under Emscripten/MEMFS and the per-file
// work is small compared to FPS sampling.
DATAMODELUTILS_API std::vector<ToothWork> prepareToothWorks(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DataModel::ToMlBasisXfs& toMlXfs,
    bool predictFromCurrent, const DentalContainer<MR::AffineXf3f>& currentToothXfSnapshot,
    const size_t fpsSampleCount );

// Extract the response body from `MR::WebRequest`'s wrapper { code, text }. If `text` is present,
// parse it as JSON; if the wrapper already is the JSON response, use it directly.
//
// We deliberately do NOT use `WebServices::parseResponse` here: it treats any response with a
// top-level `message` string as an error and returns `unexpected`. The 202 PROCESSING bodies the
// /predict service returns may legitimately carry a `message` field alongside `status`, which we
// need to inspect to decide whether to retry. So we do a minimal local extraction instead.
DATAMODELUTILS_API Json::Value extractWebRequestBody( const Json::Value& rawResp );

} // namespace FinalPosPredictionUtils
