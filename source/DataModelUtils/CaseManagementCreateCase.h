#pragma once
#include "exports.h"

#include "CaseManagementScans.h"
#include "ProgressStages.h"
#include "WebServices/CMSCommunication.h"

#include "Utils/CaseType.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

// Creating a case: of the scans in the scene, a refinement of another, or a New-status case of the CMS of the jaw
// scans it keeps
namespace CaseManagement
{

struct CbctUploadData
{
    std::filesystem::path cbctDataName;
    std::filesystem::path cbctDataPath;
    std::function<void()> callbackSuccess = nullptr;
    std::function<void( const std::string& )> callbackError = nullptr;
};

// The code of the case this one refines, from the links of its card; empty when it is not a refinement
DATAMODELUTILS_API std::string parentCaseCode( const WebServices::CaseDataResult& desc );
// Product type case of @p caseType is made as, its revision and clean-up of its scans: @p caseType where it is of
// product, else technical.NewCase.defaultType, else type of application
DATAMODELUTILS_API Utils::CaseType productCaseType( const std::optional<Utils::CaseType> caseType );
// Product type of case of CMS by its card: productCaseType of type card names
DATAMODELUTILS_API Utils::CaseType productCaseType( const WebServices::CaseDataResult& card );
// Whether refinement can be created from case, by productCaseType of its card. Error is user-facing text: UI shows it
// as reason action is unavailable
DATAMODELUTILS_API MR::Expected<void> checkCaseSupportRefinement( const WebServices::CaseDataResult& caseInfo );

// A worker: the case built in the scene gets its manifest, a record in the CMS with the lock when onServer, its scans
// and supplementary files uploaded and its file saved, then IN_PROGRESS. The CBCT is uploaded by the caller after it
DATAMODELUTILS_API MR::Expected<void> createCaseSync(
    const bool onServer, const std::vector<Scan>& scans, const bool uploadScans,
    const std::optional<CbctUploadData>& cbctData = {},
    const std::vector<std::filesystem::path>& supplementaryFiles = {}, const MR::ProgressCallback& progressCb = {} );

// Zips the CBCT folder and uploads it into the open case of the CMS, recorded in its manifest. Its callbacks are
// left to whoever shows the result. Only zipping may be stopped: an upload stopped halfway would leave the status
// of the file on the server broken until the back end handles a reupload, so it runs to its end
DATAMODELUTILS_API MR::Expected<void> uploadCBCTScansOnServerSync(
    const CbctUploadData& cbctData, const MR::ProgressCallback& progressCb = {} );

// if collectAllCandidates is false return when found at least one upper and found at least one lower
DATAMODELUTILS_API void collectJawScansCandidatesFilesOnServer(
    const std::string& codeCMSId, std::set<std::string>& recognizedUpper, std::set<std::string>& recognizedLower,
    const bool collectAllCandidates = false );

// New-status CMS case to be made working case of jaw scans it keeps under these names
struct NewCaseFromScansOnServerParams
{
    WebServices::CaseDataResult caseInfo; // card of case as server has it: case is of its type
    std::string upperScan; // names of scans on server; either may be empty, not both
    std::string lowerScan;
};
// A worker thread: downloads and prepares the scans - either may be stopped - then makes the case of them on the
// main thread, waiting for it
DATAMODELUTILS_API MR::Expected<void> createCaseFromScansOnServerSync(
    const NewCaseFromScansOnServerParams& params, const OnProgressStage& onStage = {},
    const MR::ProgressCallback& progressCb = {} );

// Open New-status CMS case that has no saved .zip yet: recognize its jaw scans by name and build working case of
// them. Sync: worker thread, as createCaseFromScansOnServerSync - console run
DATAMODELUTILS_API MR::Expected<void> openNewCaseFromScansOnServerSync(
    const WebServices::CaseDataResult& caseInfo, const OnProgressStage& onStage = {},
    const MR::ProgressCallback& progressCb = {} );

} // namespace CaseManagement
