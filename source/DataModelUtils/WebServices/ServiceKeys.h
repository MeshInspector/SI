#pragma once
#include "../exports.h"

namespace WebServices
{

// The Jira account bugs are filed with: a login and its API token, which only ever travel together
struct JiraAccount
{
    std::string user;
    std::string apiKey;
};

// The keys of third-party services the configuration service gives the signed-in user
struct ServiceKeys
{
    std::optional<JiraAccount> jira; // nothing when the service could not give the pair whole
    std::optional<std::string> dentalMeshApiKey; // nothing for a user not allowed AI CBCT segmentation
};

// Asks the configuration service with the access token of the user and waits for the answer. Nothing of the
// answer is logged, and an error never carries it: its body is the keys themselves
DATAMODELUTILS_API MR::Expected<ServiceKeys> requestServiceKeys();

} // namespace WebServices
