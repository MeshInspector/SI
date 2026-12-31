#include "CaseManagementCreateCase.h"

#include "Application.h"
#include "CaseManagementFiles.h"
#include "CaseManagementInternal.h"
#include "CaseManagementOpenCase.h"
#include "CaseManagementStatus.h"
#include "i18n.h"
#include "MainThread.h"
#include "RecognizeFiles.h"

#include "DataModel/TreatmentPlanStrategy.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRMesh/MRZip.h"

namespace
{

// The scans of a CMS case, downloaded and prepared: what making the case of them takes
struct ScansOnServer
{
    CaseManagement::PrepareScansResult prepared;
    WebServices::CMSFileDownloadResult upper;
    WebServices::CMSFileDownloadResult lower;
};

// Jaw scans CMS case keeps, recognized by their names: request to server, so not main thread
CaseManagement::NewCaseFromScansOnServerParams sRecognizedScansOnServer( const WebServices::CaseDataResult& caseInfo )
{
    std::set<std::string> recognizedUpper, recognizedLower;
    CaseManagement::collectJawScansCandidatesFilesOnServer( caseInfo.code, recognizedUpper, recognizedLower );
    return {
        .caseInfo = caseInfo,
        .upperScan = recognizedUpper.empty() ? std::string{} : *recognizedUpper.begin(),
        .lowerScan = recognizedLower.empty() ? std::string{} : *recognizedLower.begin() };
}

// A worker: downloads the scans into @p folder, which has to outlive the preparing only, and prepares them
MR::Expected<ScansOnServer> sDownloadAndPrepareScans(
    const CaseManagement::NewCaseFromScansOnServerParams& params, const std::filesystem::path& folder,
    const OnProgressStage& onStage, const MR::ProgressCallback& progressCb )
{
    if ( params.upperScan.empty() && params.lowerScan.empty() )
        return MR::unexpected( s_tr( "No jaw scans are found in the case" ) );

    std::vector<std::string> fileNames;
    std::vector<JawType> types;
    if ( !params.upperScan.empty() )
    {
        fileNames.push_back( params.upperScan );
        types.push_back( JawType::Upper );
    }
    if ( !params.lowerScan.empty() )
    {
        fileNames.push_back( params.lowerScan );
        types.push_back( JawType::Lower );
    }

    if ( onStage )
        onStage( { .name = _t( "Download jaw scans" ), .cancelable = true } );
    // case may be locked already, by this very run; scans are read, not changed
    const auto downloaded = CaseManagement::getFilesFromCaseOnServerSync(
        params.caseInfo.code, folder, fileNames, /*ignoreLock=*/true, MR::subprogress( progressCb, 0.f, .5f ) );
    if ( !downloaded )
        return MR::unexpected( downloaded.error() );

    ScansOnServer scansOnServer;
    for ( size_t i = 0; i < types.size(); ++i )
        ( types[i] == JawType::Upper ? scansOnServer.upper : scansOnServer.lower ) = downloaded.value()[i];

    if ( onStage )
        onStage( { .name = _t( "Prepare jaw scans" ), .cancelable = true } );
    const auto& cleanUp = CaseManagement::getInitialScansCleanUpSettingsDefault();
    auto prepared = CaseManagement::prepareScans(
        CaseManagement::productCaseType( params.caseInfo ), scansOnServer.upper.path, scansOnServer.lower.path,
        cleanUp.applyByDefault, cleanUp, MR::subprogress( progressCb, .5f, 1.f ) );
    if ( !prepared )
        return MR::unexpected( prepared.error() );
    if ( prepared->scans.empty() )
        return MR::unexpected( s_tr( "No jaw scans are found in the case" ) );
    scansOnServer.prepared = std::move( *prepared );
    return scansOnServer;
}

// Main thread: working case made of prepared scans of CMS case, its card and files it keeps
MR::Expected<void> sMakeCaseOfScansOnServer(
    const CaseManagement::NewCaseFromScansOnServerParams& params, const ScansOnServer& scans,
    const std::optional<WebServices::ApplicationLinks>& links )
{
    const auto& caseInfo = params.caseInfo;
    auto defaultToothChart = MLHelpers::getConfig<DataModel::ToothChart, "personal.DefaultToothChart">();
    const bool keepOriginalScansInCase = MLHelpers::getConfig<bool, "technical.NewCase.keepOriginalScansInCase">();

    const std::optional<Utils::CaseType> caseTypeOnServer =
        Utils::getCaseTypeByString( caseInfo.caseType.value_or( "" ) );

    DataModel::CaseMetadata caseMetadata;
    caseMetadata.caseName = caseInfo.caseName.value_or( "" );
    caseMetadata.caseType = caseTypeOnServer.value_or( CaseManagement::productCaseType( std::nullopt ) );
    caseMetadata.doctorFirstName = caseInfo.doctorFirstName.value_or( "" );
    caseMetadata.doctorLastName = caseInfo.doctorLastName.value_or( "" );
    caseMetadata.patientFirstName = caseInfo.patientFirstName.value_or( "" );
    caseMetadata.patientLastName = caseInfo.patientLastName.value_or( "" );
    caseMetadata.externalId = caseInfo.externalId.value_or( "" );
    caseMetadata.comment = caseInfo.description.value_or( "" );
    caseMetadata.cloudCMSId = caseInfo.code;
    if ( links )
    {
        caseMetadata.appLink = links->appLink;
        caseMetadata.viewerLink = links->viewerLink;
    }

    std::vector<std::pair<std::string, WebServices::CMSFileDescription>> cmsFiles;
    for ( const auto& scan : scans.prepared.scans )
    {
        const bool upper = scan.jawType == JawType::Upper;
        const auto& file = upper ? scans.upper : scans.lower;
        WebServices::CMSFileDescription description;
        description.type =
            upper ? WebServices::CMSFileType::OriginalJawScanUpper : WebServices::CMSFileType::OriginalJawScanLower;
        description.uuid = file.cmsFile.uuid;
        cmsFiles.push_back( { file.cmsFile.name, description } );
    }
    caseMetadata.manifestJson = CaseManagement::createManifestJson( cmsFiles );

    const auto& treatmentPlanStrategy = DataModel::readDefaultStageRestrictionsPreset();
    const auto stageRestrictions = DataModel::readStageRestrictions( treatmentPlanStrategy );
    constexpr const char* TREATMENT_RESTRICTIONS_PROFILE = "Normal";
    const auto treatmentRestrictions = DataModel::readTreatmentRestrictions( TREATMENT_RESTRICTIONS_PROFILE );

    if ( !CaseManagement::createCaseFromScans(
             DataModel::composeCaseFileNameForCMS( caseInfo.code, DataModel::CaseFileType::Default ),
             std::move( caseMetadata ), scans.prepared, std::move( defaultToothChart ), keepOriginalScansInCase,
             treatmentPlanStrategy, treatmentRestrictions.value_or( DentalContainer<DataModel::ClinicalRestriction>{} ),
             stageRestrictions.value_or( DentalContainer<DataModel::ClinicalRestriction>{} ) ) )
        return MR::unexpected( s_tr( "The case could not be made of its scans" ) );

    DataModel::signal()( Event::Type::CaseOpened );
    return {};
}

} // namespace

namespace CaseManagement
{

std::string parentCaseCode( const WebServices::CaseDataResult& desc )
{
    for ( const auto& link : desc.linkedCases )
    {
        if ( link.linkType == magic_enum::enum_name( DataModel::CaseLinkType::REFINED_CASE ) )
            return link.caseCode;
    }
    return {};
}

Utils::CaseType productCaseType( const std::optional<Utils::CaseType> caseType )
{
    if ( caseType && Utils::isProductCaseType( *caseType ) )
        return *caseType;
    if ( const auto byDefault = MLHelpers::getConfig<Utils::CaseType, "technical.NewCase.defaultType">();
         Utils::isProductCaseType( byDefault ) )
        return byDefault;
    return Application::type();
}

Utils::CaseType productCaseType( const WebServices::CaseDataResult& card )
{
    return productCaseType( Utils::getCaseTypeByString( card.caseType.value_or( "" ) ) );
}

MR::Expected<void> checkCaseSupportRefinement( const WebServices::CaseDataResult& caseInfo )
{
    // by type its revision has: ModelPreparation of service is refined as one of default type
    if ( productCaseType( caseInfo ) != Utils::CaseType::Orthodontical )
        return MR::unexpected( s_tr( "Refinement is available for Aligners only" ) );

    const auto parentCode = parentCaseCode( caseInfo );
    if ( !parentCode.empty() )
        return MR::unexpected(
            fmt::format( f_tr( "The case is already a refinement of another case {}" ), parentCode ) );

    return {};
}

MR::Expected<void> createCaseSync(
    const bool onServer, const std::vector<Scan>& scans, const bool uploadScans,
    const std::optional<CbctUploadData>& cbctData, const std::vector<std::filesystem::path>& supplementaryFiles,
    const MR::ProgressCallback& progressCb )
{
    std::string error;
    DataModel::Case& caseInst = DataModel::Case::instance();

    caseInst.setManifestJson( createManifestJson( {} ) );

    if ( error.empty() && onServer )
    {
        const auto result = WebServices::createCase( caseInst.getCaseMetadata() );
        if ( result )
        {
            caseInst.setCaseFileName(
                DataModel::composeCaseFileNameForCMSWithExtension(
                    result.value().code, DataModel::CaseFileType::Default ) );
            caseInst.setCloudCMSId( result.value().code );
            // the card the CMS answered with: Case info shows the date of creation from it
            if ( result->createdAt )
                caseInst.getCaseMetadataRef().createdAt = *result->createdAt;
            setApplicationLinks( getApplicationLinksSync( result->code ) );
        }
        else
            error = result.error();

        if ( error.empty() )
        {
            if ( const auto resLock = WebServices::lockCase( caseInst.getCloudCMSId() ); !resLock )
                error = resLock.error();
        }
    }

    float progressStart = 0.f;
    float progressEnd = 0.f;

    // save files to case
    if ( error.empty() )
    {
        if ( onServer && cbctData )
        {
            DataModel::setCaseCBCTSource(
                { .folder = cbctData->cbctDataPath,
                  .nameOnServer = DataModel::composeCaseFileCbctNameForCMSWithExtension(
                      caseInst.getCloudCMSId(), cbctData->cbctDataName ) } );
        }

        std::vector<SaveFileData> filesData;
        if ( uploadScans )
        {
            for ( const auto& scan : scans )
            {
                SaveFileData fileData;
                fileData.path = scan.filePath;
                fileData.manifestDesc = {
                    .type =
                        ( scan.jawType == JawType::Upper ? WebServices::CMSFileType::OriginalJawScanUpper
                                                         : WebServices::CMSFileType::OriginalJawScanLower ) };
                fileData.allowDeleteSourceFile = false;
                filesData.push_back( fileData );
            }
        }

        for ( const auto& supplementaryFile : supplementaryFiles )
        {
            SaveFileData fileData;
            fileData.path = supplementaryFile;
            fileData.manifestDesc = { .type = WebServices::CMSFileType::Attachment };
            fileData.allowDeleteSourceFile = false;
            filesData.push_back( fileData );
        }

        // upload case supplementary files to server
        if ( !filesData.empty() )
        {
            progressEnd = float( filesData.size() ) / ( filesData.size() + 1.f );

            const auto results =
                saveFilesToCaseSync( filesData, false, MR::subprogress( progressCb, progressStart, progressEnd ) );
            if ( !results )
                error = results.error();
        }
    }

    // save case file to temp directory
    const auto tmpFolder = MR::UniqueTemporaryFolder();
    const auto fileCasePath = tmpFolder / caseInst.getCaseFileName();
    if ( error.empty() )
    {
        progressStart = progressEnd;
        progressEnd = progressStart + ( 1.f - progressStart ) * .2f;

        // save case file to temp directory
        if ( const auto resSave =
                 caseInst.save( fileCasePath, MR::subprogress( progressCb, progressStart, progressEnd ) );
             !resSave )
            error = translateError( resSave.error() );
    }
    // save file to case
    if ( error.empty() )
    {
        progressStart = progressEnd;
        progressEnd = 1.f;

        const auto results = saveFileToCaseSync(
            SaveFileData{ .path = fileCasePath, .allowDeleteSourceFile = true }, false,
            MR::subprogress( progressCb, progressStart, progressEnd ) );

        if ( !results )
            error = results.error();
    }
    // set case status to IN_PROGRESS
    if ( error.empty() && onServer )
    {
        const auto resStatus = WebServices::setCaseStatus(
            caseInst.getCloudCMSId(),
            CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::IN_PROGRESS ) );
        if ( !resStatus )
            error = resStatus.error();
    }

    if ( !error.empty() )
        return MR::unexpected( error );
    return {};
}

MR::Expected<void> uploadCBCTScansOnServerSync( const CbctUploadData& cbctData, const MR::ProgressCallback& progressCb )
{
    const MR::UniqueTemporaryFolder tmpFolder;
    const auto fileName = DataModel::composeCaseFileCbctNameForCMSWithExtension(
        DataModel::Case::instance().getCloudCMSId(), cbctData.cbctDataName );
    const auto zipFilePath = tmpFolder / fileName;

    if ( const auto zipped =
             MR::compressZip( zipFilePath, cbctData.cbctDataPath, { .cb = MR::subprogress( progressCb, 0.f, .2f ) } );
         !zipped )
        return MR::unexpected( zipped.error() );

    WebServices::CMSFileDescription desc;
    desc.type = WebServices::CMSFileType::CBCTScan;
    desc.description = PathUtils::pathToString( cbctData.cbctDataName );
    const bool ignoreLock = false;
    // the upload is not stopped whatever the caller's callback says: halfway it would break the file's status
    const MR::ProgressCallback unstoppable = [&progressCb]( const float p )
    {
        (void)MR::reportProgress( progressCb, p );
        return true;
    };
    return saveFileToCaseSync(
        SaveFileData{
            .path = zipFilePath,
            .pathOnServer = PathUtils::pathToString( fileName ),
            .manifestDesc = desc,
            .allowDeleteSourceFile = true },
        ignoreLock, MR::subprogress( unstoppable, .2f, 1.f ) );
}

void collectJawScansCandidatesFilesOnServer(
    const WebServices::CMSFilesInfoResult& files, std::set<std::string>& recognizedUpper,
    std::set<std::string>& recognizedLower )
{
    for ( const auto& file : files.data )
    {
        if ( file.status != "UPLOADED" )
            continue;

        if ( recognizeFileType( file.key ) )
        {
            JawType jawType;
            if ( recognizeJawType( file.key, jawType ) )
            {
                if ( jawType == JawType::Upper )
                    recognizedUpper.insert( file.key );
                else
                    recognizedLower.insert( file.key );
            }
        }
    }
}

void collectJawScansCandidatesFilesOnServer(
    const std::string& codeCMSId, std::set<std::string>& recognizedUpper, std::set<std::string>& recognizedLower,
    const bool collectAllCandidates )
{
    int page = 0;
    const int pageSize = 20;
    while ( true )
    {
        const auto result = WebServices::getCaseFilesList( codeCMSId, {}, { .page = page, .pageSize = pageSize } );
        if ( !result )
            break;

        collectJawScansCandidatesFilesOnServer( *result, recognizedUpper, recognizedLower );
        if ( !collectAllCandidates )
        {
            if ( !recognizedUpper.empty() && !recognizedLower.empty() )
                break;
        }
        if ( !result->hasNext )
            break;
        page = result->pageNumber + 1;
    }
}

MR::Expected<void> createCaseFromScansOnServerSync(
    const NewCaseFromScansOnServerParams& params, const OnProgressStage& onStage,
    const MR::ProgressCallback& progressCb )
{
    const auto folder = MR::UniqueTemporaryFolder();
    const auto scans = sDownloadAndPrepareScans( params, folder, onStage, progressCb );
    if ( !scans )
        return MR::unexpected( scans.error() );

    const auto links = getApplicationLinksSync( params.caseInfo.code );
    MR::Expected<void> made;
    Threading::MainThread::runAndWait( [&made, &params, &scans, &links]()
                                       { made = sMakeCaseOfScansOnServer( params, *scans, links ); } );
    return made;
}

MR::Expected<void> openNewCaseFromScansOnServerSync(
    const WebServices::CaseDataResult& caseInfo, const OnProgressStage& onStage,
    const MR::ProgressCallback& progressCb )
{
    return createCaseFromScansOnServerSync( sRecognizedScansOnServer( caseInfo ), onStage, progressCb );
}

} // namespace CaseManagement
