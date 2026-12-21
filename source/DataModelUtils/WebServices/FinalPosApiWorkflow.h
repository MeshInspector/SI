#pragma once

#include "../exports.h"

#include "MRMesh/MRExpected.h"

#include <json/value.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace WebServices
{

// AI Final Position as job of workflow-jobs-service on case: what job is run with
struct FinalPosJob
{
    std::string jobsUrl;
    std::string caseCode; // job keeps its archive and answer in this case
    std::string modelId; // empty - service default
    std::vector<int> lockedTeeth; // Universal numbers
    std::filesystem::path archive;
    int httpTimeoutMs = 0;
    std::chrono::milliseconds jobTimeout{};
    std::chrono::milliseconds pollInterval{};
    std::chrono::milliseconds cancelPollInterval{};
};

// On worker: job created, @p job archive uploaded, job started and polled to its end; output.json of job.
// @p keepGoing reports progress between requests, false - canceled (MR::stringOperationCanceled())
DATAMODELUTILS_API MR::Expected<Json::Value> runFinalPosJob(
    const FinalPosJob& job, const std::function<bool()>& keepGoing );

// Waits @p duration in slices of @p slice, so cancel is not waited out; false once @p keepGoing says canceled
DATAMODELUTILS_API bool waitCancelable(
    const std::chrono::milliseconds duration, const std::chrono::milliseconds slice,
    const std::function<bool()>& keepGoing );

} // namespace WebServices
