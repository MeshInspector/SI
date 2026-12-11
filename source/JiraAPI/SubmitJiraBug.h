#pragma once
#include "exports.h"

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace SubmitJiraBug
{

struct JiraIssueResult
{
    std::string error;
    std::string id;
    std::string key;
    std::string self;
};

struct JiraSubmitBugParams
{
    std::vector<std::string> files; // files to attach
    std::string summary;
    std::string description;
    std::string projectKey; // "SIFB"
    std::string jiraBaseUrl; // "https://meshinspector.atlassian.net"
    std::string priority; // "High"
    std::map<std::string, nlohmann::json> customFields; //
    std::string username; // Jira Cloud: email
    std::string password; // Jira Cloud: API token, not password
    std::string issueTypeName = "Bug";
};

JIRAAPI_API JiraIssueResult toJira( const JiraSubmitBugParams& params );

} // namespace SubmitJiraBug
