#pragma once

#ifdef _WIN32

#include "JiraAPI/SubmitJiraBug.h"

#include <filesystem>
#include <string>

// Where bugs are filed; the account they are filed with comes from the configuration service
struct JiraBugProject
{
    std::string projectKey = "SIFB";
    std::string jiraBaseUrl = "https://meshinspector.atlassian.net";
    MLHELPERS_REFLECTED((projectKey)(jiraBaseUrl))
};

// Everything the report is made of, including who sends it: the application names itself rather than
// being asked, so that submitting a bug owes nothing to the layer that knows which one is running.
struct BugReport
{
    std::string summary;
    std::string description;

    // Goes into the issue as the version line, see Application::productInfo.
    std::string productInfo;
    // The autosave copy attached when the case is not saved for the report, see AutosavePlugin::backupToAttach;
    // empty when there is none
    std::filesystem::path autosaveCopy;

    bool attachCaseDataToBug = false;
    // true: try to save current data and DM for attachment
    // false: take last autosave for attachment
    // both options are applicable only if attachCaseDataToBug = true
    bool saveCaseForAttachment = false;
};

MR::Expected<SubmitJiraBug::JiraIssueResult> submitBug( const JiraBugProject& project, const BugReport& report );
#endif // _WIN32
