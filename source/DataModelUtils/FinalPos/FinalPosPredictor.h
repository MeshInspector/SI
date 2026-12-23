#pragma once

#include "../exports.h"

#include "DataModel/DentalBitset.h"
#include "DataModel/DentalContainer.h"
#include "DataModel/MlBasis.h"
#include "DataModel/Tooth.h"

#include "MRMesh/MRExpected.h"
#include "MRMesh/MRMeshFwd.h"

#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace DataModel
{
class JawPair;
}

// AI Final Position below plugins: what is sent is taken on main thread, request runs on worker, result is applied on
// main thread again
namespace FinalPos
{

// What prediction asks for
struct PredictionOptions
{
    std::string modelId; // empty - server's default
    bool predictFromCurrent = false;
    bool chargeMeteredAction = false;
};

// Case as it is when prediction starts; worker reads only this, never live model
struct PredictionRequest
{
    DentalContainer<std::shared_ptr<DataModel::Tooth>> teeth;
    std::vector<std::string> lockedTeethUniversalIds;
    DentalBitset movableTids; // only their transforms of answer are taken
    DataModel::ToMlBasisXfs toMlXfs;
    std::string caseId;
    std::string cloudCaseId; // case billed when options.chargeMeteredAction; job's case with workflowJobs
    PredictionOptions options; // chargeMeteredAction there is whether the application charges, FinalPosApi weighed
    DentalContainer<MR::AffineXf3f> currentToothXf; // prediction from current is delta on top of these
    DentalContainer<MR::AffineXf3f> currentFinalXf; // tooth whose final xf stays is not changed

    // settings, read with the case: worker reads none
    size_t fpsSampleCount = 0;
    size_t maxRequestZipBytes = 0; // limit of POST /predict body; job uploads its archive by url
    std::string predictUrl;
    std::chrono::milliseconds pollInterval{};
    std::chrono::milliseconds timeout{};
    std::chrono::milliseconds cancelPollInterval{};
    int httpSessionTimeoutMs = 0;
    // FinalPosApi workflowJobs: job of workflow-jobs-service at jobsUrl instead of POST predictUrl
    bool workflowJobs = false;
    std::string jobsUrl;
    std::chrono::milliseconds jobTimeout{};
};

// Snapshot of @p jawPair for teeth of @p region and settings of prediction; error in English when there is nothing
// to predict or a setting is wrong
DATAMODELUTILS_API MR::Expected<PredictionRequest> makePredictionRequest(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& region, const PredictionOptions& options );

struct Prediction
{
    DentalContainer<MR::AffineXf3f> newTeethXf;
    DentalBitset changedIds;
    int applied = 0;
    size_t responseTransformsCount = 0;
    size_t preparedTeethCount = 0;
    std::string tempRootStr;
};

// On worker: charge when asked, archive of crowns, POST /predict until answered - or workflow-jobs job run to its
// end -, transforms back in case basis.
// Error in English; cancel by @p progressCb gives MR::stringOperationCanceled()
DATAMODELUTILS_API MR::Expected<Prediction> predict(
    const PredictionRequest& request, const MR::ProgressCallback& progressCb );

// On main thread: predicted xf into final stage and to teeth; history and finishing tools are caller's
DATAMODELUTILS_API void applyPrediction(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const Prediction& prediction );

} // namespace FinalPos
