#include "CaseManagementSaveCase.h"

#include "CaseManagementFiles.h"
#include "CaseManagementStatus.h"
#include "CaseSummaryJson.h"
#include "DataModelCheckers.h"
#include "i18n.h"
#include "WebServices/PatientServiceCommunication.h"

#include "DentalGeometry/GingivaData.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"

namespace
{

// what setPreviewsTaker registered; null where no application draws the scene
CaseManagement::PreviewsTaker sPreviewsTaker;

// The patient viewer file of a revision, written and ready to go up
struct PreviewPatientFile
{
    // a temporary folder of its own when the caller gave none, kept until the file has gone up
    std::shared_ptr<MR::UniqueTemporaryFolder> ownFolder;
    std::filesystem::path path;
    // the name of the revision the portal shows the file under
    std::string revisionName;
};

// The part of the save its two versions share: the checks and the file written, half of the progress
MR::Expected<PreviewPatientFile> sWritePreviewPatient(
    const std::string& revisionUid, const std::filesystem::path& tempFolder, const MR::ProgressCallback& progressCb )
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return MR::unexpected( checkCaseOpened.error() );

    // A revision that is not named is reported by Case::savePreviewPatient itself, which is where the
    // uid is resolved for saving; here we only ask whether the one that is named may be exported.
    if ( const auto& jawPair = DataModel::getJawPairByUid( revisionUid ) )
        if ( const auto ready = DataModel::checkRevisonReadyToExportToViewer( jawPair ); !ready )
            return MR::unexpected( ready.error() );

    PreviewPatientFile res;
    std::filesystem::path folder = tempFolder;
    if ( folder.empty() )
    {
        res.ownFolder = std::make_shared<MR::UniqueTemporaryFolder>();
        folder = *res.ownFolder;
    }
    auto& caseInst = DataModel::Case::instance();
    res.path = folder /
        DataModel::composeCaseFileNameForCMSWithExtension(
                   caseInst.getCloudCMSId(), DataModel::CaseFileType::PreviewPatient, revisionUid );

    const auto resSaved =
        caseInst.savePreviewPatient( res.path, revisionUid, MR::subprogress( progressCb, 0.f, 0.5f ) );
    if ( !resSaved )
        return MR::unexpected( translateError( resSaved.error() ) );

    // the upload is tagged with the revision so the portal can show what was shared
    if ( const auto& jawPair = DataModel::getJawPairByUid( revisionUid ) )
        res.revisionName = jawPair->getRevisionName();
    return res;
}

} // namespace

namespace CaseManagement
{

void setPreviewsTaker( PreviewsTaker taker )
{
    sPreviewsTaker = std::move( taker );
}

MR::Expected<void> saveCaseSync(
    const SaveCaseParams& params, const OnProgressStage& onStage, const MR::ProgressCallback& progressCb )
{
    if ( const auto opened = DataModel::checkCaseOpened(); !opened )
        return MR::unexpected( opened.error() );

    const bool uploadToServer = DataModel::isCaseOpenedFromCMS();
    auto& caseInst = DataModel::Case::instance();

    // a stopped save is told by the callback refusing to go on, whatever the stage reports
    bool canceled = false;
    const MR::ProgressCallback progress = [&progressCb, &canceled]( const float p )
    {
        if ( MR::reportProgress( progressCb, p ) )
            return true;
        canceled = true;
        return false;
    };
    // writing the files takes the most; then they are only copied into the case folder, or uploaded, which is slow
    const float writtenAt = uploadToServer ? .5f : .9f;
    float progressStart = .0f;
    float progressEnd = params.saveViewerPreviewFile ? writtenAt * .5f : writtenAt;

    // save case file to temp directory
    const auto tmpFolder = MR::UniqueTemporaryFolder();
    const auto filePath = tmpFolder / caseInst.getCaseFileName();
    std::filesystem::path jsonSummaryCaseFilePath;

    if ( onStage )
        onStage( { .name = _t( "Save case" ), .cancelable = true } );
    if ( params.saveCaseFile )
    {
        if ( const auto res = caseInst.save( filePath, MR::subprogress( progress, progressStart, progressEnd ) ); !res )
            return MR::unexpected( canceled ? MR::stringOperationCanceled() : translateError( res.error() ) );
        if ( canceled )
            return MR::unexpected( MR::stringOperationCanceled() );
    }
    progressStart = progressEnd;

    std::filesystem::path fileCasePreviewPath;
    // save preview file for Doctor Viewer
    if ( params.saveViewerPreviewFile )
    {
        progressEnd = writtenAt;

        // the serialization writes the revisions it is handed, so the rule is applied here
        const auto revisions = DataModel::revisionsForViewerPreview( params.revisionsUids );
        if ( !revisions )
        {
            Logs::warn( "{}", revisions.error() );
        }
        else
        {
            fileCasePreviewPath = tmpFolder;
            if ( uploadToServer )
                fileCasePreviewPath /= DataModel::composeCaseFileNameForCMSWithExtension(
                    caseInst.getCloudCMSId(), DataModel::CaseFileType::PreviewDoctor );
            else
                fileCasePreviewPath /= DataModel::composeCaseFileNameWithExtension(
                    caseInst.getCaseFileName(), DataModel::CaseFileType::PreviewDoctor );

            std::vector<std::shared_ptr<DataModel::JawPair>> previewRevisions;
            for ( const std::string& revisionUid : *revisions )
                previewRevisions.push_back( DataModel::getJawPairByUid( revisionUid ) );
            const StageGingivaBuildersForPrintOtp stageGingivaBuilders( previewRevisions );
            if ( const auto resSavePreview = caseInst.savePreview(
                     fileCasePreviewPath, *revisions, MR::subprogress( progress, progressStart, progressEnd ) );
                 !resSavePreview )
                return MR::unexpected(
                    canceled ? MR::stringOperationCanceled() : translateError( resSavePreview.error() ) );
            if ( canceled )
                return MR::unexpected( MR::stringOperationCanceled() );
        }
    }

    {
        bool jsonFileSaved = false;
        const auto filePathTmp = tmpFolder / CaseSummaryJson::getSummaryJsonFileNameWithExtension();
        if ( !CaseSummaryJson::saveJsonIfApplicable( filePathTmp, &jsonFileSaved ) )
            return MR::unexpected( s_tr( "Error while generating case summary json" ) );
        if ( jsonFileSaved )
            jsonSummaryCaseFilePath = filePathTmp;
    }

    std::vector<std::filesystem::path> previewScreenshots;
    if ( params.previews != Previews::None )
    {
        if ( sPreviewsTaker )
            previewScreenshots = sPreviewsTaker( tmpFolder, onStage, params.previews );
        else
            Logs::info( "Save case: no preview screenshots here, nothing draws the scene" );
    }

    // save files to case (locally or upload): from here on the case is changed, so there is no stopping
    if ( onStage )
        onStage(
            { .name = uploadToServer ? _t( "Synchronizing case" ) : _t( "Saving files to case" ),
              .cancelable = false } );
    const MR::ProgressCallback unstoppable = [&progressCb, writtenAt]( const float p )
    {
        (void)MR::reportProgress( progressCb, writtenAt + p * ( 1.f - writtenAt ) );
        return true;
    };

    std::vector<SaveFileData> filesToUpload;
    if ( params.saveCaseFile )
        filesToUpload.push_back( { .path = filePath, .allowDeleteSourceFile = true } );
    if ( !fileCasePreviewPath.empty() )
        filesToUpload.push_back( { .path = fileCasePreviewPath, .allowDeleteSourceFile = true } );
    if ( !jsonSummaryCaseFilePath.empty() )
        filesToUpload.push_back( { .path = jsonSummaryCaseFilePath, .allowDeleteSourceFile = true } );
    for ( const auto& screenshotPath : previewScreenshots )
    {
        // Preserve the Screenshot/ subfolder for both local saves and CMS uploads.
        const auto relative = std::filesystem::relative( screenshotPath, tmpFolder );
        filesToUpload.push_back( {
            .path = screenshotPath,
            .pathOnServer = PathUtils::pathToString( relative ),
            .allowDeleteSourceFile = true,
        } );
    }

    // without case file there may be nothing: no preview asked for, no screenshots made
    if ( !filesToUpload.empty() )
    {
        if ( const auto res = saveFilesToCaseSync( filesToUpload, false, unstoppable ); !res )
            return MR::unexpected( res.error() );
    }

    // set status IN_PROGRESS if needed
    if ( uploadToServer &&
         caseInst.getCaseStatus() == CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::NEW ) )
    {
        if ( const auto resStatus = WebServices::setCaseStatus(
                 caseInst.getCloudCMSId(),
                 CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::IN_PROGRESS ) );
             !resStatus )
            return MR::unexpected( resStatus.error() );
    }

    (void)unstoppable( 1.f );
    return {};
}

MR::Expected<WebServices::PatientService::UploadedPreview> savePreviewPatientSync(
    const std::string& revisionUid, const std::filesystem::path& tempFolder, const MR::ProgressCallback& progressCb )
{
    const auto written = sWritePreviewPatient( revisionUid, tempFolder, progressCb );
    if ( !written )
        return MR::unexpected( written.error() );

    const auto resUpload = WebServices::PatientService::uploadFile(
        DataModel::Case::instance().getCloudCMSId(), { .path = written->path },
        { .uid = revisionUid, .name = written->revisionName }, MR::subprogress( progressCb, 0.5f, 1.f ) );
    if ( !resUpload )
        return MR::unexpected( resUpload.error() );

    return resUpload.value();
}

void savePreviewPatientAsync(
    const std::string& revisionUid, const std::filesystem::path& tempFolder,
    WebServices::PatientService::PostUploadFilesCallback onDone, const MR::ProgressCallback& progressCb )
{
    // the writing stays synchronous: it is work of the processor, not a request
    const auto written = sWritePreviewPatient( revisionUid, tempFolder, progressCb );
    if ( !written )
    {
        onDone( MR::unexpected( written.error() ) );
        return;
    }

    WebServices::PatientService::uploadFilesAsync(
        DataModel::Case::instance().getCloudCMSId(), { { .path = written->path } },
        { .uid = revisionUid, .name = written->revisionName },
        [ownFolder = written->ownFolder,
         onDone = std::move( onDone )]( const MR::Expected<WebServices::PatientService::UploadedPreview>& uploaded )
        {
            (void)ownFolder; // held here so that the file outlives its upload
            onDone( uploaded );
        },
        MR::subprogress( progressCb, 0.5f, 1.f ) );
}

} // namespace CaseManagement
