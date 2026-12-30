// Desktop only: wasm opens a case through its window alone
#ifndef __EMSCRIPTEN__

#include "CaseSession.h"

#include "CaseConsoleOps.h"

#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"

#include "DentalGeometry/GingivaData.h"

#include "DataModel/Case.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/Event.h"
#include "DataModel/ToothChart.h"
#include "DataModel/TreatmentPlanStrategy.h"

#include "Settings/global_config.h"
#include "Utils/CaseType.h"
#include "Utils/Logs.h"
#include "Utils/PathUtils.h"
#include "Utils/StringUtils.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <algorithm>
#include <chrono>
#include <ctime>

namespace ConsoleTask
{

struct OpenedCmsCase
{
    std::string error;
    // why session does not take it; nothing is locked or downloaded then
    std::string skipped;
    // of its card
    std::optional<std::string> status;
    // by this session
    bool locked = false;
    // case did not open, and lock account held before is still there
    bool lockedBefore = false;
    // NEW case, made of its scans; else saved one continued
    bool madeOfScans = false;
};

} // namespace ConsoleTask

namespace
{

std::string sCurrentDateString()
{
    const auto now = std::chrono::system_clock::to_time_t( std::chrono::system_clock::now() );
    std::tm localTime{};
#ifdef _WIN32
    localtime_s( &localTime, &now );
#else
    localtime_r( &now, &localTime );
#endif
    char dateText[16] = {};
    std::strftime( dateText, sizeof( dateText ), "%Y-%m-%d", &localTime );
    return dateText;
}

std::string sUrlWithoutQuery( const std::string& url )
{
    return url.substr( 0, url.find( '?' ) );
}

std::string sUrlFileExtension( const std::string& url )
{
    const std::string address = sUrlWithoutQuery( url );
    const auto slash = address.find_last_of( '/' );
    const std::string name = slash == std::string::npos ? address : address.substr( slash + 1 );
    const auto dot = name.find_last_of( '.' );
    if ( dot == std::string::npos || dot + 1 >= name.size() )
        return {};
    return name.substr( dot );
}

MR::Expected<std::string> sCreateLockedRecord( const DataModel::CaseMetadata& metadata )
{
    const auto created = WebServices::createCase( metadata );
    if ( !created )
        return MR::unexpected( "createCase failed: " + created.error() );
    if ( created->code.empty() )
        return MR::unexpected( std::string( "createCase answered no case id" ) );
    if ( const auto locked = WebServices::lockCase( created->code ); !locked )
        return MR::unexpected( fmt::format( "lockCase failed for {}: {}", created->code, locked.error() ) );
    return created->code;
}

// best-effort: caller fetches result by this link without authorized request of its own
std::string sResultUrl( const std::string& cloudId )
{
    // saved case file follows CMS name convention: its presigned URL is fetched by name
    const auto caseFileName = PathUtils::pathToString(
        DataModel::composeCaseFileNameForCMSWithExtension( cloudId, DataModel::CaseFileType::Default ) );
    const auto data = WebServices::getFilesDataFromServer( cloudId, { caseFileName }, /*ignoreLock=*/false );
    if ( !data )
    {
        Logs::warn( "Case session: could not get presigned URL for {}: {}", caseFileName, data.error() );
        return {};
    }
    if ( data->empty() )
    {
        Logs::warn( "Case session: no data returned for case file {}", caseFileName );
        return {};
    }
    return data->front().url;
}

ConsoleTask::OpenedCmsCase sMakeNewCaseOfScans(
    const WebServices::CaseDataResult& caseInfo, const ConsoleTask::RunSettings& settings,
    const ConsoleTask::JawScans& scans )
{
    ConsoleTask::OpenedCmsCase openedCase;
    openedCase.madeOfScans = true;
    if ( settings.lockCases )
    {
        const auto lockTaken = CaseManagement::lockCaseSync( caseInfo.code );
        if ( !lockTaken )
        {
            openedCase.error = "lockCase failed: " + lockTaken.error();
            return openedCase;
        }
        openedCase.locked = *lockTaken;
        openedCase.lockedBefore = !openedCase.locked;
        if ( openedCase.lockedBefore )
            Logs::warn( "Case session: CMS case {} is already locked by this account.", caseInfo.code );
    }
    // steps run on Orthodontical case (enables fake gingiva) whatever its type in CMS is
    auto caseData = caseInfo;
    if ( settings.runsWorkflow )
        caseData.caseType.reset();
    // search by name may take input of AI job in case for scan
    const auto opened = scans.empty()
        ? CaseManagement::openNewCaseFromScansOnServerSync( caseData, Utils::CaseType::Orthodontical )
        : CaseManagement::createCaseFromScansOnServerSync(
              { .caseInfo = caseData,
                .caseType = Utils::CaseType::Orthodontical,
                .upperScan = PathUtils::pathToString( scans.upper ),
                .lowerScan = PathUtils::pathToString( scans.lower ) } );
    if ( !opened )
        openedCase.error = "opening CMS case failed: " + opened.error();
    return openedCase;
}

ConsoleTask::OpenedCmsCase sOpenSavedCase(
    const WebServices::CaseDataResult& caseInfo, const bool lock, const bool scansGiven )
{
    ConsoleTask::OpenedCmsCase openedCase;
    const std::string status = caseInfo.status.value_or( "" );
    if ( scansGiven )
    {
        openedCase.error = fmt::format(
            "CMS case {} is {}: its saved case is continued, scans are only for a NEW one.", caseInfo.code, status );
        return openedCase;
    }
    const auto opened = CaseManagement::openCaseFromServerSync( { .desc = caseInfo, .ignoreLock = !lock } );
    if ( !opened )
    {
        openedCase.error =
            fmt::format( "CMS case {} is {}, its saved case did not open: {}", caseInfo.code, status, opened.error() );
        // opening gave back only lock it took
        openedCase.lockedBefore = lock && CaseManagement::isLockedByThisAccount( caseInfo );
        return openedCase;
    }
    openedCase.locked = opened->locked;
    if ( !opened->warning.empty() )
        Logs::warn( "Case session: opening CMS case {}: {}", caseInfo.code, opened->warning );
    return openedCase;
}

ConsoleTask::OpenedCmsCase sOpenCmsCase(
    const ConsoleTask::CaseSource& source, const ConsoleTask::RunSettings& settings )
{
    const std::string& cloudId = source.cmsId;
    ConsoleTask::OpenedCmsCase openedCase;
    const auto caseInfo = WebServices::getCaseInfo( cloudId );
    if ( !caseInfo )
    {
        openedCase.error = "cannot read CMS case " + cloudId + ": " + caseInfo.error();
        return openedCase;
    }
    if ( auto skipped = ConsoleTask::skipReason( settings.open, caseInfo->status ); !skipped.empty() )
        openedCase.skipped = std::move( skipped );
    else if ( CaseManagement::isNewCase( caseInfo->status ) )
        openedCase = sMakeNewCaseOfScans( *caseInfo, settings, source.scans );
    else
        openedCase = sOpenSavedCase( *caseInfo, settings.lockCases, !source.scans.empty() );
    openedCase.status = caseInfo->status;
    return openedCase;
}

MR::Expected<ConsoleTask::CaseOpening> sOpening( const MR::Expected<void>& opened )
{
    if ( !opened )
        return MR::unexpected( opened.error() );
    return ConsoleTask::CaseOpening{};
}

} // namespace

namespace ConsoleTask
{

MR::Expected<void> makeOutputDirectory( const std::filesystem::path& dir )
{
    std::error_code ec;
    std::filesystem::create_directories( dir, ec );
    if ( ec )
        return MR::unexpected(
            "cannot create output directory " + PathUtils::pathToString( dir ) + ": " +
            MR::systemToUtf8( ec.message() ) );
    return {};
}

template <typename Work, typename OnDone>
void CaseSession::inBackground_( Work work, OnDone onDone )
{
    if ( !backgroundRunner_ )
        return Threading::runInBackground( std::move( work ), std::move( onDone ) );
    using Result = std::invoke_result_t<Work&>;
    auto result = std::make_shared<std::optional<Result>>();
    backgroundRunner_(
        [result, work = std::move( work )]() mutable { result->emplace( work() ); },
        [result, onDone = std::move( onDone )]() mutable { onDone( std::move( **result ) ); } );
}

CaseSession::CaseSession( RunSettings settings, CaseNames namesOfWorkflow )
  : settings_( std::move( settings ) ), namesOfWorkflow_( std::move( namesOfWorkflow ) )
{}

CaseSession::~CaseSession() = default;

void CaseSession::open( const CaseSource& source, std::function<void( MR::Expected<CaseOpening> )> onDone )
{
    isCaseFile_ = !source.file.empty();
    savedFilesOfOpenCase_.clear();
    if ( source.cmsId.empty() && !source.scans.empty() )
        return createCaseFromScans_(
            source, [onDone = std::move( onDone )]( const MR::Expected<void>& made ) { onDone( sOpening( made ) ); } );
    if ( source.cmsId.empty() )
    {
        if ( settings_.open == OpenStatus::New )
            return onDone( CaseOpening{ .skipped = "case file is a case already created" } );
        return openCaseFile_( source.file, std::move( onDone ) );
    }
    // every request to CMS - case card, lock, scans - is waited for off main thread
    inBackground_(
        [source, settings = settings_]() { return sOpenCmsCase( source, settings ); },
        [this, cloudId = source.cmsId, onDone = std::move( onDone )]( const OpenedCmsCase& opened )
        { onDone( onCmsCaseOpened_( cloudId, opened ) ); } );
}

void CaseSession::prepare( std::function<void( MR::Expected<void> )> onDone )
{
    if ( !settings_.runsWorkflow )
        return onDone( {} );
    // before workflow: cloud AI of its steps is asked about case stored in cloud
    if ( cmsCloudId_.empty() )
        return needsRecord_() ? createInCms( std::move( onDone ) ) : onDone( {} );
    // case continued keeps its status, as one opened in window does
    if ( continuedSavedCase_ )
        return onDone( {} );
    // as record created here: type CMS and billing know workflow run by
    DataModel::Case::instance().getCaseMetadataRef().caseType = Utils::CaseType::ModelPreparation;
    if ( !settings_.uploadResult )
        return onDone( {} );
    setCmsCaseInProgress_( std::move( onDone ) );
}

void CaseSession::createInCms( std::function<void( MR::Expected<void> )> onDone )
{
    if ( !cmsCloudId_.empty() )
        return onDone( {} );
    if ( !DataModel::isCaseOpened() )
        return onDone( MR::unexpected( std::string( "no opened case to create in CMS" ) ) );
    if ( settings_.runsWorkflow )
        nameCaseOfWorkflow_();
    // worker reads its own copy of card, object of scene, which clone() makes
    const auto metadata =
        std::dynamic_pointer_cast<DataModel::CaseMetadata>( DataModel::Case::instance().getCaseMetadata().clone() );
    inBackground_(
        [metadata]() { return sCreateLockedRecord( *metadata ); },
        [this, onDone = std::move( onDone )]( const MR::Expected<std::string>& created )
        {
            if ( !created )
                return onDone( MR::unexpected( "CMS case creation failed: " + created.error() ) );
            onRecordCreated_( *created );
            // without its scans case in CMS is incomplete
            uploadCaseScansToCms_( onDone );
        } );
}

void CaseSession::store(
    const std::filesystem::path& outputDirectory, std::function<void( MR::Expected<StoredCase> )> onDone )
{
    if ( !settings_.storesCase )
        return onDone( StoredCase{} );
    if ( !cmsCloudId_.empty() || !needsRecord_() )
        return storeResult_( outputDirectory, onDone );
    createInCms(
        [this, outputDirectory, onDone = std::move( onDone )]( const MR::Expected<void>& created )
        {
            if ( !created )
                return onDone( MR::unexpected( created.error() ) );
            storeResult_( outputDirectory, onDone );
        } );
}

void CaseSession::uploadFiles(
    const std::vector<std::filesystem::path>& files, const std::filesystem::path& folderInCase,
    std::function<void( MR::Expected<void> )> onDone )
{
    if ( !settings_.uploadResult )
        return onDone( {} );
    std::vector<CaseManagement::SaveFileData> filesData;
    for ( const auto& file : files )
        filesData.push_back(
            { .path = file,
              .pathOnServer = PathUtils::pathToString( folderInCase / file.filename() ),
              .allowDeleteSourceFile = false } );
    saveFilesToCms_( std::move( filesData ), "file", std::move( onDone ) );
}

void CaseSession::close( std::function<void()> onDone )
{
    if ( DataModel::isCaseOpened() )
        CaseManagement::closeCase( false );
    dropCaseCache();
    cmsCloudId_.clear();
    cardStatus_.reset();
    savedFilesOfOpenCase_.clear();
    continuedSavedCase_ = false;
    resolvedUpper_.clear();
    resolvedLower_.clear();
    if ( heldLock_.empty() )
        return onDone();
    inBackground_(
        [cloudId = heldLock_]()
        {
            if ( const auto unlocked = WebServices::unlockCase( cloudId ); !unlocked )
                Logs::warn( "Case session: unlockCase failed for {}: {}", cloudId, unlocked.error() );
            return true;
        },
        [this, onDone = std::move( onDone )]( bool )
        {
            heldLock_.clear();
            onDone();
        } );
}

void CaseSession::releaseLockNow()
{
    if ( heldLock_.empty() )
        return;
    if ( const auto unlocked = WebServices::unlockCase( heldLock_ ); !unlocked )
        Logs::warn( "Case session: unlockCase failed for {}: {}", heldLock_, unlocked.error() );
    heldLock_.clear();
}

void CaseSession::openCaseFile_(
    const std::filesystem::path& file, std::function<void( MR::Expected<CaseOpening> )> onDone )
{
    const auto onOpened = [this, onDone = std::move( onDone )]( const MR::Expected<void>& opened )
    {
        continuedSavedCase_ = opened.has_value();
        onDone( sOpening( opened ) );
    };
    if ( !backgroundRunner_ )
        return onOpened( openCaseSync( file ) );
    inBackground_( [file]() { return openCaseSync( file ); }, onOpened );
}

void CaseSession::saveFilesToCms_(
    std::vector<CaseManagement::SaveFileData> files, const std::string& what,
    std::function<void( MR::Expected<void> )> onDone )
{
    inBackground_(
        [files = std::move( files )]() { return CaseManagement::saveFilesToCaseSync( files ); },
        [what, onDone = std::move( onDone )]( const MR::Expected<void>& saved )
        {
            if ( !onDone )
                return;
            if ( !saved )
                return onDone( MR::unexpected( what + " upload to CMS failed: " + saved.error() ) );
            onDone( {} );
        } );
}

bool CaseSession::needsRecord_() const
{
    return settings_.createCmsCase && ( settings_.uploadResult || !isCaseFile_ );
}

void CaseSession::nameCaseOfWorkflow_()
{
    auto& theCase = DataModel::Case::instance();
    theCase.getCaseMetadataRef().caseType = Utils::CaseType::ModelPreparation;
    if ( isCaseFile_ )
        return;
    const CaseNames& names = namesOfWorkflow_;
    theCase.setCaseName( names.caseName.empty() ? sCurrentDateString() : names.caseName );
    theCase.setPatientFirstName( names.patientFirst.empty() ? "MATCHING" : names.patientFirst );
    theCase.setPatientLastName( names.patientLast.empty() ? "SERVICE" : names.patientLast );
}

void CaseSession::onRecordCreated_( const std::string& cloudId )
{
    auto& theCase = DataModel::Case::instance();
    theCase.invalidateCaseFolder();
    theCase.setCaseFileName(
        DataModel::composeCaseFileNameForCMSWithExtension( cloudId, DataModel::CaseFileType::Default ) );
    theCase.setCloudCMSId( cloudId );
    theCase.setCaseStatus( CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::IN_PROGRESS ) );
    heldLock_ = cloudId;
    cmsCloudId_ = cloudId;
    Logs::info( "Case session: created CMS case {}, locked.", cloudId );
}

void CaseSession::setCmsCaseInProgress_( std::function<void( MR::Expected<void> )> onDone )
{
    inBackground_(
        [cloudId = cmsCloudId_]()
        {
            if ( const auto statusSet = WebServices::setCaseStatus(
                     cloudId, CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::IN_PROGRESS ) );
                 !statusSet )
                Logs::warn( "Case session: setCaseStatus IN_PROGRESS failed for {}: {}", cloudId, statusSet.error() );
            return true;
        },
        [onDone = std::move( onDone )]( bool ) { onDone( {} ); } );
}

void CaseSession::uploadCaseScansToCms_( std::function<void( MR::Expected<void> )> onDone )
{
    std::vector<CaseManagement::SaveFileData> filesData;
    for ( const auto& [path, type] :
          { std::pair{ resolvedUpper_, WebServices::CMSFileType::OriginalJawScanUpper },
            std::pair{ resolvedLower_, WebServices::CMSFileType::OriginalJawScanLower } } )
    {
        if ( path.empty() )
            continue;
        CaseManagement::SaveFileData fileData;
        fileData.path = path;
        fileData.manifestDesc = WebServices::CMSFileDescription{ .type = type };
        fileData.allowDeleteSourceFile = false;
        filesData.push_back( std::move( fileData ) );
    }
    if ( filesData.empty() )
    {
        if ( onDone )
            onDone( {} );
        return;
    }
    // scans stay where session keeps them (resolvedUpper_ / resolvedLower_, its scanTmp_) until it ends
    saveFilesToCms_( std::move( filesData ), "scan", onDone );
}

void CaseSession::saveToCms_( std::function<void( MR::Expected<StoredCase> )> onDone )
{
    // failed, case may stay locked with nobody to retry: close releases it then
    inBackground_(
        [chargeExport = settings_.chargeExport, caseStatus = resultStatus( settings_.caseStatus, cardStatus_ ),
         cloudId = cmsCloudId_,
         unlock =
             !keepsLockAfterStore_ && !heldLock_.empty() && heldLock_ == cmsCloudId_]() -> MR::Expected<std::string>
        {
            // case is done with: nothing is left to need permissions charge changes
            if ( const auto completed = CaseManagement::completeCaseInCmsSync(
                     chargeExport ? std::optional( Utils::CaseType::ModelPreparation ) : std::nullopt, caseStatus,
                     unlock, /*updatePermissions=*/false );
                 !completed )
                return MR::unexpected( completed.error() );
            return sResultUrl( cloudId );
        },
        [this, onDone = std::move( onDone )]( const MR::Expected<std::string>& saved )
        {
            if ( !saved )
                return onDone( MR::unexpected( saved.error() ) );
            if ( !keepsLockAfterStore_ && heldLock_ == cmsCloudId_ )
                heldLock_.clear();
            onDone( StoredCase{ .outputUrl = *saved } );
        } );
}

MR::Expected<void> CaseSession::saveCase_( const std::filesystem::path& dir, StoredCase& stored )
{
    if ( const auto made = makeOutputDirectory( dir ); !made )
        return made;

    auto& theCase = DataModel::Case::instance();
    theCase.setCaseFolder( std::filesystem::absolute( dir ) );

    const auto zipPath = dir /
        DataModel::composeCaseFileNameWithExtension( theCase.getCaseFileName(), DataModel::CaseFileType::Default );
    // cases of several folders may share name; case of letters is not told apart on Windows
    std::string savedName = PathUtils::pathToString( zipPath.filename() );
    Utils::Strings::toLowerAsciiInPlace( savedName );
    if ( savedFiles_.contains( savedName ) && !savedFilesOfOpenCase_.contains( savedName ) )
        return MR::unexpected(
            "output directory already has " + PathUtils::pathToString( zipPath.filename() ) +
            " of another case of this session" );
    if ( const auto saved = theCase.save( zipPath ); !saved )
        return MR::unexpected( "saving case failed: " + saved.error() );
    Logs::info( "Case session: saved case to {}", PathUtils::pathToString( zipPath ) );
    savedFiles_.insert( savedName );
    savedFilesOfOpenCase_.insert( savedName );
    stored.files.push_back( zipPath );

    // case only made has no setup to show
    if ( settings_.open == OpenStatus::New )
        return {};

    const auto otpsPath = dir /
        DataModel::composeCaseFileNameWithExtension(
                              theCase.getCaseFileName(), DataModel::CaseFileType::PreviewDoctor );
    const auto revisions = DataModel::revisionsForViewerPreview();
    // as saving in application does: case stopped before teeth are matched has no setup for viewer
    if ( !revisions )
    {
        Logs::warn( "Case session: no viewer preview saved: {}", revisions.error() );
        stored.warnings.push_back( "no viewer preview: the case has no setup ready for the viewer" );
        return {};
    }
    const StageGingivaBuildersForPrintOtp stageGingivaBuilders( *revisions );
    if ( const auto previewSaved = theCase.savePreview( otpsPath, *revisions ); !previewSaved )
        return MR::unexpected( "saving preview failed: " + previewSaved.error() );
    Logs::info( "Case session: saved preview to {}", PathUtils::pathToString( otpsPath ) );
    stored.files.push_back( otpsPath );
    return {};
}

void CaseSession::storeResult_(
    const std::filesystem::path& outputDirectory, const std::function<void( MR::Expected<StoredCase> )>& onDone )
{
    if ( !settings_.uploadResult )
    {
        if ( !outputDirectory.empty() || !isCaseFile_ )
            return onDone( saveToOutputDirectory_( outputDirectory ) );
        if ( const auto saved = saveOpenedCaseLocally(); !saved )
            return onDone( MR::unexpected( saved.error() ) );
        const auto& theCase = DataModel::Case::instance();
        return onDone( StoredCase{ .files = { theCase.getCasePath() / theCase.getCaseFileName() } } );
    }
    if ( !settings_.copyUploadedToFolder || outputDirectory.empty() )
        return saveToCms_( onDone );

    // made first: failing afterwards would report error of case already set its status and charged
    if ( const auto made = makeOutputDirectory( outputDirectory ); !made )
        return onDone( MR::unexpected( made.error() ) );
    // to CMS first: saving into folder moves case folder there
    saveToCms_(
        [this, outputDirectory, onDone]( MR::Expected<StoredCase> uploaded )
        {
            if ( !uploaded )
                return onDone( std::move( uploaded ) );
            // error told now would have caller store, and pay for it, again: failed copy is only warning
            if ( auto copied = saveToOutputDirectory_( outputDirectory ); !copied )
            {
                const std::string warning = "result is in CMS, its copy in output directory failed: " + copied.error();
                Logs::warn( "Case session: {}", warning );
                uploaded->warnings.push_back( warning );
            }
            else
            {
                uploaded->files = std::move( copied->files );
                uploaded->warnings.insert( uploaded->warnings.end(), copied->warnings.begin(), copied->warnings.end() );
            }
            onDone( std::move( uploaded ) );
        } );
}

MR::Expected<StoredCase> CaseSession::saveToOutputDirectory_( const std::filesystem::path& outputDirectory )
{
    StoredCase stored;
    if ( outputDirectory.empty() )
        return stored;
    if ( const auto saved = saveCase_( outputDirectory, stored ); !saved )
        return MR::unexpected( saved.error() );
    return stored;
}

void CaseSession::createCaseFromScans_( const CaseSource& source, std::function<void( MR::Expected<void> )> onDone )
{
    resolveScanInputsAsync_(
        source.scans,
        [this, source, onDone = std::move( onDone )]( MR::Expected<void> made )
        {
            if ( made )
                made = createCaseFromLocalScans_( source );
            if ( !made )
                return onDone( MR::unexpected( "case creation failed: " + made.error() ) );
            onDone( {} );
        } );
}

MR::Expected<void> CaseSession::createCaseFromLocalScans_( const CaseSource& source )
{
    const CaseNames& names = source.names;
    constexpr Utils::CaseType caseType = Utils::CaseType::Orthodontical;

    std::string treatmentPlanStrategy = DataModel::readDefaultStageRestrictionsPreset();
    const auto presetNames = DataModel::readStageRestrictionPresetNames();
    if ( std::find( presetNames.begin(), presetNames.end(), treatmentPlanStrategy ) == presetNames.end() )
        return MR::unexpected( "invalid default stage restrictions preset: " + treatmentPlanStrategy );

    auto treatmentRestrictions = DataModel::readTreatmentRestrictions( "Normal" );
    if ( !treatmentRestrictions )
        return MR::unexpected( treatmentRestrictions.error() );
    auto stageRestrictions = DataModel::readStageRestrictions( treatmentPlanStrategy );
    if ( !stageRestrictions )
        return MR::unexpected( stageRestrictions.error() );

    auto toothChart = MLHelpers::getConfig<DataModel::ToothChart, "personal.DefaultToothChart">();
    const bool keepOriginalScansInCase = MLHelpers::getConfig<bool, "technical.NewCase.keepOriginalScansInCase">();
    const auto& cleanUp = CaseManagement::getInitialScansCleanUpSettingsDefault();

    auto prepared =
        CaseManagement::prepareScans( caseType, resolvedUpper_, resolvedLower_, cleanUp.applyByDefault, cleanUp, {} );
    if ( !prepared )
        return MR::unexpected( prepared.error() );

    const std::string caseName = source.name();
    DataModel::CaseMetadata caseMetadata;
    caseMetadata.caseName = caseName;
    caseMetadata.caseType = caseType;
    caseMetadata.patientFirstName = names.patientFirst.empty() ? "Console" : names.patientFirst;
    caseMetadata.patientLastName = names.patientLast.empty() ? "Run" : names.patientLast;
    caseMetadata.doctorFirstName = names.doctorFirst;
    caseMetadata.doctorLastName = names.doctorLast;

    if ( !CaseManagement::createCaseFromScans(
             caseName, std::move( caseMetadata ), prepared.value(), std::move( toothChart ), keepOriginalScansInCase,
             treatmentPlanStrategy, std::move( treatmentRestrictions.value() ),
             std::move( stageRestrictions.value() ) ) )
        return MR::unexpected( std::string( "createCaseFromScans returned false" ) );

    DataModel::signal()( Event::Type::CaseOpened );
    Logs::info( "Case session: case created from scans." );
    return {};
}

void CaseSession::resolveScanInputsAsync_( const JawScans& scans, std::function<void( MR::Expected<void> )> onDone )
{
    resolveOneScanAsync_(
        scans.upper, scans.format, "upper", &resolvedUpper_,
        [this, scans, onDone = std::move( onDone )]( MR::Expected<void> resolvedUpper ) mutable
        {
            if ( !resolvedUpper )
                onDone( std::move( resolvedUpper ) );
            else
                resolveOneScanAsync_( scans.lower, scans.format, "lower", &resolvedLower_, std::move( onDone ) );
        } );
}

void CaseSession::resolveOneScanAsync_(
    const std::filesystem::path& input, const std::string& format, const std::string& label,
    std::filesystem::path* const out, std::function<void( MR::Expected<void> )> onDone )
{
    if ( input.empty() )
        return onDone( {} );

    const std::string address = input.string();
    if ( !isUrl( address ) )
    {
        *out = input;
        return onDone( {} );
    }

    std::string extension = format.empty() ? sUrlFileExtension( address ) : format;
    if ( extension.empty() )
        return onDone(
            MR::unexpected(
                "cannot determine format of the " + label + " scan URL '" + sUrlWithoutQuery( address ) +
                "': pass --scan-format <ext> or use a URL whose file name has an extension" ) );
    if ( extension.front() != '.' )
        extension = '.' + extension;

    if ( !scanTmp_ )
        scanTmp_ = std::make_unique<MR::UniqueTemporaryFolder>();
    if ( !*scanTmp_ )
        return onDone( MR::unexpected( std::string( "failed to create a temporary folder for downloaded scans" ) ) );

    const std::filesystem::path destination = *scanTmp_ / ( label + extension );
    Logs::info( "Case session: downloading {} scan to {}", label, PathUtils::pathToString( destination ) );

    // waited for on worker, not answered by MR::WebRequest through command loop
    WebServices::DownloadParams params;
    params.url = address;
    params.filePath = destination;
    inBackground_(
        [params]() { return WebServices::downloadFileSync( params ); },
        [address, label, destination, out, onDone = std::move( onDone )]( MR::Expected<void> downloaded )
        {
            if ( !downloaded )
                return onDone( MR::unexpected( "failed to download the " + label + " scan: " + downloaded.error() ) );
            std::error_code ec;
            if ( !std::filesystem::exists( destination, ec ) || std::filesystem::file_size( destination, ec ) == 0 )
                return onDone(
                    MR::unexpected( "downloaded " + label + " scan is empty: " + sUrlWithoutQuery( address ) ) );
            *out = destination;
            onDone( {} );
        } );
}

// lock account held before is taken over only by workflow: it is one left by run that died
MR::Expected<CaseOpening> CaseSession::onCmsCaseOpened_( const std::string& cloudId, const OpenedCmsCase& opened )
{
    if ( !opened.skipped.empty() )
        return CaseOpening{ .skipped = opened.skipped };
    const bool lockIsOfWorkflow = settings_.lockCases && settings_.runsWorkflow;
    if ( opened.locked || ( opened.lockedBefore && lockIsOfWorkflow ) )
        heldLock_ = cloudId;
    if ( !opened.error.empty() )
        return MR::unexpected( opened.error );
    if ( lockIsOfWorkflow )
        heldLock_ = cloudId;
    cmsCloudId_ = cloudId;
    cardStatus_ = opened.status;
    continuedSavedCase_ = !opened.madeOfScans;
    Logs::info( "Case session: opened {}CMS case {}.", continuedSavedCase_ ? "saved " : "", cloudId );
    return CaseOpening{};
}

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
