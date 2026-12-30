#include "Case.h"

#include "Backup.h"
#include "CBCTLoader.h"
#include "DataModelUtils.h"
#include "Event.h"
#include "GingivaType.h"
#include "GlobalCoordinateSystem.h"
#include "Jaw.h"
#include "JawPair.h"
#include "JawScan.h"
#include "OriginalScan.h"
#include "SkullBone.h"
#include "SkullVoxels.h"
#include "StageController.h"
#include "Tooth.h"
#include "Validating.h"

#include "Utils/Dictionary.h"
#include "Utils/StringUtils.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"
#include "MRMesh/MRObjectSave.h"
#include "MRMesh/MRObjectSaveSettings.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRStringConvert.h"

namespace
{

// A time of a revision is written in UTC, so that times from two machines can be told apart; a screen turns
// it back into the zone of whoever is looking
std::string sCreationTime()
{
    return Utils::Strings::nowIso8601Utc();
}

} // namespace

namespace DataModel
{

Case& Case::instance()
{
    static Case value;
    return value;
}

Case::Case() : metadata_( std::make_shared<CaseMetadata>() )
{}

void Case::init()
{
    reset();
    MR::SceneRoot::get().addChild( metadata_ );
}

void Case::reset()
{
    metadata_->detachFromParent();
    metadata_ = std::make_shared<CaseMetadata>();
    metadata_->setName( "CaseMetadata" );
    for ( auto& jawPair : jawPairs_ )
    {
        jawPair->detachFromParent();
        jawPair->removeAllChildren();
    }
    jawPairs_.clear();
    activeJawPairIndex_ = 0;

    // remove other objects from scene
    std::vector<std::shared_ptr<MR::Object>> objectsToRemove;
#ifndef VIEWER_ONLY
    for ( const auto& obj : MR::SceneRoot::get().children() )
    {
        // SkullVoxels sit directly under SceneRoot (not inside any JawPair),
        // so they are outside the loop above and must be detached explicitly
        if ( obj->asType<SkullVoxels>() )
            objectsToRemove.push_back( obj );
    }
#endif
    for ( const auto& obj : objectsToRemove )
    {
        obj->detachFromParent();
        obj->removeAllChildren();
    }

    DataModel::signal()( Event::Type::SceneObjectsReleased );
    // after the signal: whoever cached the objects has let go of them, so the count is the true remainder
    LinksMeshesCounter::instance().reset();
}

void Case::invalidateCaseFolder()
{
    metadata_->path.clear();
}

void Case::setCaseFolder( const std::filesystem::path& path )
{
    if ( !std::filesystem::is_directory( path ) )
    {
        MLHelpers::fatalError(
            fmt::format( "setCaseFolder: attempt to set non-folder path {}", PathUtils::pathToString( path ) ) );
    };
    metadata_->path = path;
}

std::string Case::getPatientInitials() const
{
    // the first letter, not the first byte: Иван Петров are "ИП", not two halves of a Cyrillic letter
    return Utils::Strings::utf8Head( getPatientFirstName(), 1 ) + Utils::Strings::utf8Head( getPatientLastName(), 1 );
}

std::shared_ptr<JawPair> Case::addJawScans(
    std::shared_ptr<MR::Mesh> upper, std::shared_ptr<MR::Mesh> lower, ToothChart&& chart, bool addOriginalScan,
    const Utils::CaseType caseType )
{
    if ( !upper && !lower )
        return {};

    const auto jawPair = std::make_shared<JawPair>();
    jawPair->setRevisionName( getRevisionNamePrefix() + "1" );
    jawPair->initUid();
    assert( Utils::isProductCaseType( caseType ) );
    jawPair->setCaseType( caseType );
    jawPair->setLocked( true );
    jawPair->setToothChart( std::move( chart ) );
    jawPair->setTimeCreated( sCreationTime() );
    jawPairs_.push_back( jawPair );
    setMainJawPairUid( jawPair->getUid() );
    activeJawPairIndex_ = getMainJawPairIndex();
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        std::shared_ptr<MR::Mesh>& mesh = jawType == JawType::Upper ? upper : lower;
        if ( mesh )
        {
            const auto jaw = std::make_shared<Jaw>();
            jaw->setJawType( jawType );
            jaw->setGingivaType( getDefaultGingivaType( caseType ) );
            // add read-only original scan
            if ( addOriginalScan )
            {
                const auto originalScan = std::make_shared<OriginalScan>();
                originalScan->setName( "OriginalScan" );
                originalScan->setJawType( jawType );
                { // TODO: maybe better solution is possible
                    originalScan->setMeshProtectedPropertyType( DataModel::MeshProtectedPropertyType::None );
                    originalScan->setOriginalMesh_( std::make_shared<MR::Mesh>( *mesh ) );
                    originalScan->setMeshProtectedPropertyType( DataModel::MeshProtectedPropertyType::Full );
                }
                originalScan->setVisible( false );
                jaw->addChild( originalScan );
            }
            // add jaw scan (editable copy of original scan)
            {
                const auto jawScan = std::make_shared<JawScan>();
                jawScan->setName( "JawScan" );
                jawScan->setJawType( jawType );
                jawScan->setMesh( mesh );
                jaw->addChild( jawScan );
            }
            jawPair->addChild( jaw );
        }
    }
    MR::SceneRoot::get().addChildBefore( jawPair, metadata_ );
    initStageController( getActiveJawPair() );
    DataModel::signal()( Event::Type::JawPairChanged );
    return jawPair;
}

std::shared_ptr<JawPair> Case::cloneAndInsertJawPair(
    const std::shared_ptr<JawPair>& jawPairParent, const std::string& revisionName,
    const std::shared_ptr<JawPair>& insertAfterJawPair )
{
    std::shared_ptr<JawPair> jawPair = cloneJawPair( jawPairParent );
    jawPair->initUid();
    jawPair->setParentJawPairUid( jawPairParent->getUid() );
    jawPair->setRevisionName( revisionName );
    jawPair->setTimeCreated( sCreationTime() );
    // copy was never uploaded: parent's server mark is not its own
    jawPair->setTimeUpdated( {} );
    jawPair->setTimeUploaded( {} );
    jawPair->setVisible( false );
    jawPair->setRevisionCanBeUnlocked( true );
    jawPair->setRevisionStatus( RevisionStatus::None );

    insertJawPairAfter_( jawPair, insertAfterJawPair );

    return jawPair;
}

void Case::deleteJawPair( const int indexJawPair )
{
    if ( indexJawPair == activeJawPairIndex_ )
        return;

    if ( jawPairs_[indexJawPair]->getUid() == metadata_->mainJawPairUid ) // delete main jaw pair
    {
        const auto indexJawPairPrev = indexJawPair > 0 ? indexJawPair - 1 : 1;
        setMainJawPairUid( DataModel::getJawPair( indexJawPairPrev )->getUid() );
    }

    const auto jawPair = jawPairs_[indexJawPair];
    jawPair->detachFromParent();
    jawPairs_.erase( jawPairs_.begin() + indexJawPair );
    if ( indexJawPair < activeJawPairIndex_ )
        --activeJawPairIndex_;

    DataModel::signal()( Event::Type::SceneObjectsReleased );
}

int Case::getMainJawPairIndex() const
{
    const auto& jawPair = DataModel::getJawPairByUid( metadata_->mainJawPairUid );
    if ( jawPair )
        return DataModel::getJawPairIndex( jawPair );
    return 0;
}

MR::Expected<void> Case::savePreview(
    const std::filesystem::path& filePath, const std::unordered_set<std::string>& revisionsUids,
    const MR::ProgressCallback& progressCb ) const
{
    const auto resPreparePath = prepareFilePath_( filePath, CaseFileType::PreviewDoctor );
    if ( !resPreparePath )
        return MR::unexpected( resPreparePath.error() );

    return saveToFile(
        MR::SceneRoot::get(), resPreparePath.value(), CaseFileType::PreviewDoctor, revisionsUids, progressCb );
}

MR::Expected<void> Case::savePreviewPatient(
    const std::filesystem::path& filePath, const std::string& revisionUid,
    const MR::ProgressCallback& progressCb ) const
{
    const auto& jawPair = DataModel::getJawPairByUid( revisionUid );
    if ( !jawPair )
        return MR::unexpected( _t( "No revision for saving to Patient Viewer." ) );

    const auto resPreparePath = prepareFilePath_( filePath, CaseFileType::PreviewPatient, jawPair->getUid() );
    if ( !resPreparePath )
        return MR::unexpected( resPreparePath.error() );

    return saveToFile(
        MR::SceneRoot::get(), resPreparePath.value(), CaseFileType::PreviewPatient, { revisionUid }, progressCb );
}

MR::Expected<void> Case::saveRevision(
    const std::filesystem::path& filePath, const JawPair& jawPair, const MR::ProgressCallback& progressCb ) const
{
    const auto resPreparePath = prepareFilePath_( filePath, CaseFileType::Revision, jawPair.getUid() );
    if ( !resPreparePath )
        return MR::unexpected( resPreparePath.error() );

    return saveToFile( jawPair, resPreparePath.value(), CaseFileType::Revision, {}, progressCb );
}

MR::Expected<void> Case::save( const std::filesystem::path& filePath, const MR::ProgressCallback& progressCb ) const
{
    const auto resPreparePath = prepareFilePath_( filePath, CaseFileType::Default );
    if ( !resPreparePath )
        return MR::unexpected( resPreparePath.error() );

    return saveToFile( MR::SceneRoot::get(), resPreparePath.value(), CaseFileType::Default, {}, progressCb );
}

MR::Expected<void> Case::backup( const MR::Object& object, const std::filesystem::path& folder ) const
{
    return saveToFolder( object, folder, CaseFileType::Autosave, {}, {} );
}

MR::Expected<void> Case::load(
    const std::filesystem::path& path, const CaseFileType caseFileType, const bool openCaseLocally,
    const MR::ProgressCallback& progressCb )
{
    const auto res = DataModel::loadFromFile( path, caseFileType, progressCb );
    if ( !res )
        return MR::unexpected( res.error() );

    return loadFromRoot(
        res.value(), path.filename(), openCaseLocally ? path.parent_path() : std::filesystem::path{}, caseFileType );
}

MR::Expected<void> Case::loadFromFolder(
    const std::filesystem::path& folder, const CaseFileType caseFileType, const std::filesystem::path& fileName,
    const std::filesystem::path& caseFolder, const MR::ProgressCallback& progressCb )
{
    const auto res = DataModel::loadFromFolder( folder, caseFileType, progressCb );
    if ( !res )
        return MR::unexpected( res.error() );

    return loadFromRoot( res.value(), fileName, caseFolder, caseFileType );
}

MR::Expected<void> Case::open( const bool sendSignal )
{
    if ( jawPairs_.empty() )
        return MR::unexpected( NO_SETUP_IN_CASE );

    for ( const auto& jawPair : jawPairs_ )
    {
        MR::SceneRoot::get().addChild( jawPair );
    }
    MR::SceneRoot::get().addChild( metadata_ );

    if ( sendSignal )
    {
        DataModel::signal()( Event::Type::CaseOpened );
    }

    return {};
}

MR::Expected<void> Case::loadFromRoot(
    const CaseTree& caseTree, const std::filesystem::path& fileName, const std::filesystem::path& caseFolder,
    const CaseFileType caseFileType )
{
    reset();

    const bool fromBackup = caseFileType == CaseFileType::Autosave;

    const auto children = caseTree.root->children();
    for ( auto& child : children )
    {
        if ( const auto jawPair = std::dynamic_pointer_cast<JawPair>( child ) )
        {
            jawPair->setLocked( true );
            jawPair->setVisible( false );

            // todo: remove this code!
            // Both viewers now: the check used to name the doctor viewer, leaving the patient one out,
            // where a locked revision is if anything more obviously right.
#ifdef VIEWER_ONLY
            jawPair->lockRevision( true );
            jawPair->setRevisionCanBeUnlocked( false );
#endif

            jawPairs_.push_back( jawPair );
        }
        if ( const auto metadata = std::dynamic_pointer_cast<CaseMetadata>( child ) )
        {
            metadata_ = metadata;
        }
    }
    if ( jawPairs_.empty() )
        return MR::unexpected( NO_SETUP_IN_CASE );

    // revisions for old cases
    for ( size_t index = 0; index < jawPairs_.size(); ++index )
    {
        if ( jawPairs_[index]->getRevisionName().empty() )
            jawPairs_[index]->setRevisionName( fmt::format( "{}{}", getRevisionNamePrefix(), index + 1 ) );
    }

    if ( metadata_->mainJawPairUid.empty() && metadata_->mainJawPairIndex_depr > 0 )
        metadata_->mainJawPairUid = DataModel::getJawPair( metadata_->mainJawPairIndex_depr )->getUid();

    // Only an empty uid is filled in: a doctor preview carries the revisions the export picked, so one
    // naming a revision that is not here is still the main one of the case and is kept as it is. Nothing
    // of it is found, so the case opens on the first revision it has
    if ( metadata_->mainJawPairUid.empty() )
        metadata_->mainJawPairUid = DataModel::getJawPair( 0 )->getUid();

    if ( metadata_->caseType == Utils::CaseType::Invalid )
        metadata_->caseType = DataModel::getJawPair( getMainJawPairIndex() )->getCaseType();

    activeJawPairIndex_ = getMainJawPairIndex();

    if ( !fromBackup )
    {
        ++metadata_->openCaseCounter;
        metadata_->openCaseTime = std::chrono::system_clock::now();

        setCaseFileName( fileName.filename() );
        if ( !caseFolder.empty() )
            setCaseFolder( caseFolder );
    }

    // for old Data model we use version_depr
    const int storedVersion = metadata_->version_depr >= 0 ? metadata_->version_depr : caseTree.dataModelVersion;
    if ( storedVersion < 0 )
        MLHelpers::fatalError( "A case tree was built without the data model version it is of" );

    Validating::validateDataModel( this, storedVersion );

    Logs::info( "Case data model version: {}", storedVersion );

    if ( getCurrentDataModelVersion() != storedVersion )
        Logs::warn( "Upgrade case data model version from {} to {}", storedVersion, getCurrentDataModelVersion() );

    DataModel::initStageController( DataModel::getActiveJawPair(), false, false );

    // after the upgrade, which may reset the articulation, and the stage controller, which the virtual bite reads
    for ( const auto& jawPair : jawPairs_ )
        for ( const auto jawType : { JawType::Upper, JawType::Lower } )
            if ( const auto jaw = getJaw( jawPair, jawType ) )
                jaw->setXf( getJawTransform( jawPair, jawType, 0, jawPair->isVirtualBiteJumpEnabled() ) );

    return {};
}

MR::Expected<void> Case::mergeRevision(
    const std::filesystem::path& revisionFilePath, const std::string& updateTime, const std::string& uploadedAt,
    const bool lock )
{
    std::shared_ptr<JawPair> jawPair;
    {
        const auto revisionTree = DataModel::loadFromFile( revisionFilePath, CaseFileType::Revision );
        if ( !revisionTree.has_value() )
            return MR::unexpected( revisionTree.error() );

        jawPair = std::dynamic_pointer_cast<DataModel::JawPair>( revisionTree.value().root );
        if ( !jawPair )
            return MR::unexpected( _t( "Invalid setup file format" ) );

        jawPair->setTimeUpdated( updateTime );
        jawPair->setTimeUploaded( uploadedAt );
    }

    // get parent revision
    const auto parentJawPair = DataModel::getJawPairByUid( jawPair->getParentJawPairUid() );
    if ( !parentJawPair )
        return MR::unexpected( _t( "Merging setup failed: parent setup not exists." ) );

    // find previous version of revision
    const int previousVersionJawPairIndex =
        DataModel::getJawPairIndex( DataModel::getJawPairByUid( jawPair->getUid() ) );

    // clone jaw pair from parent
    std::shared_ptr<JawPair> cloned = cloneJawPair( parentJawPair );
    auto backupTeeth = DataModel::getTeeth( jawPair );
    auto backupArchUpper = DataModel::getArch( jawPair, JawType::Upper );
    auto backupArchLower = DataModel::getArch( jawPair, JawType::Lower );
    auto children = cloned->children();
    cloned->removeAllChildren();
    jawPair->removeAllChildren();
    for ( const auto& child : children )
    {
        jawPair->addChild( child );
    }

    // fill teeth meshes
    for ( const auto& tooth : backupTeeth )
    {
        // find corresponding tooth fromrent jaw pair
        const auto parentTooth = DataModel::getTooth( parentJawPair, tooth.id() );
        if ( !parentTooth )
            return MR::unexpected( _t( "Merging setup failed: tooth not found in parent setup." ) );

        const auto res = ( *tooth )->setSharedModel( *parentTooth );
        if ( !res )
        {
            Logs::error(
                "Merging setup failed: can't set tooth {} model from parent setup: {}", tooth.id().fdi(), res.error() );
            return MR::unexpected( _t( "Merging setup failed: can't set tooth model from parent setup." ) );
        }

        DataModel::addTooth( jawPair, *tooth );
        ( *tooth )->setVisible( DataModel::isToothPresented( jawPair, tooth.id(), 0 ) );
    }
    if ( backupArchUpper )
        DataModel::addArch( jawPair, backupArchUpper, JawType::Upper );
    if ( backupArchLower )
        DataModel::addArch( jawPair, backupArchLower, JawType::Lower );

    jawPair->setVisible( false );

    // if previous version of revision exists create new clone of revision
    if ( previousVersionJawPairIndex >= 0 )
    {
        jawPair->setRevisionName( generateCopyRevisionName_( jawPair->getRevisionName() ) );
        jawPair->initUid();
    }

    jawPair->lockRevision( lock );

    // insert to end
    insertJawPairAfter_( jawPair, nullptr );

    return {};
}

void Case::insertJawPairAfter_(
    const std::shared_ptr<JawPair>& jawPair, const std::shared_ptr<JawPair>& insertAfterJawPair )
{
    const int index = DataModel::getJawPairIndex( insertAfterJawPair );
    std::shared_ptr<MR::Object> insertAfter;
    if ( index >= 0 )
    {
        insertAfter = insertAfterJawPair;
        jawPairs_.insert( jawPairs_.begin() + index + 1, jawPair );
    }
    else
    {
        insertAfter = jawPairs_[jawPairs_.size() - 1];
        jawPairs_.push_back( jawPair );
    }

    bool insertNext = false;
    bool inserted = false;
    for ( const auto& child : MR::SceneRoot::get().children() )
    {
        if ( insertNext )
        {
            MR::SceneRoot::get().addChildBefore( jawPair, child );
            inserted = true;
            break;
        }
        if ( insertAfter == child )
            insertNext = true;
    }

    if ( !inserted )
        MR::SceneRoot::get().addChild( jawPair );
}

std::string Case::generateCopyRevisionName_( const std::string& name ) const
{
    if ( !DataModel::getJawPairByRevisionName( name ) )
        return name;

    int version = 1;
    while ( true )
    {
        const std::string suffix = std::format( " ({})", version );
        if ( !DataModel::getJawPairByRevisionName( name + suffix ) )
            return name + suffix;
        ++version;
    }
    return {};
}

MR::Expected<std::filesystem::path> Case::prepareFilePath_(
    const std::filesystem::path& path, const CaseFileType caseFileType, const std::string& revisionUid ) const
{
    std::filesystem::path folder;

    std::error_code ec;
    if ( std::filesystem::is_directory( path, ec ) )
        folder = path;
    else
    {
        if ( path.has_extension() )
            return path;
    }

    if ( folder.empty() )
        folder = getCasePath();

    if ( folder.empty() )
    {
        constexpr const char* error = _t( "Attempt to save case locally. Looks like case is from CMS" );
        Logs::warn( error );
        return MR::unexpected( error );
    }

    if ( DataModel::isCaseOpenedFromCMS() )
        return folder / composeCaseFileNameForCMSWithExtension( getCloudCMSId(), caseFileType, revisionUid );

    return folder / composeCaseFileNameWithExtension( getCaseFileName(), caseFileType, revisionUid );
}

////////////////////////////
// CaseMetadata
//

MR_ADD_CLASS_FACTORY( CaseMetadata )

CaseMetadata::CaseMetadata( const CaseMetadata& other ) : DentalObject( other )
{
    caseName = other.caseName;
    caseType = other.caseType;
    fileName = other.fileName;

    doctorFirstName = other.doctorFirstName;
    doctorLastName = other.doctorLastName;
    patientFirstName = other.patientFirstName;
    patientLastName = other.patientLastName;
    externalId = other.externalId;
    cloudCMSId = other.cloudCMSId;
    parentCaseCMSId = other.parentCaseCMSId;
    comment = other.comment;
    mainJawPairUid = other.mainJawPairUid;
    timeRevisionsStatusUpdated = other.timeRevisionsStatusUpdated;
    openCaseCounter = other.openCaseCounter;

    path = other.path; // path to folder contains this case
    isLocked = other.isLocked;
    manifestJson = other.manifestJson;
    status = other.status;
    createdAt = other.createdAt;
    appLink = other.appLink;
    viewerLink = other.viewerLink;
    openCaseTime = other.openCaseTime;
    lastSavedTime = other.lastSavedTime;
}

std::shared_ptr<MR::Object> CaseMetadata::clone() const
{
    auto res = std::make_shared<CaseMetadata>( ProtectedStruct{}, *this );
    return res;
}

void CaseMetadata::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<CaseMetadata>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
}

void CaseMetadata::serializeFields_( Json::Value& root ) const
{
    DentalObject::serializeFields_( root );

    root["caseName"] = caseName;
    root["caseType"] = MLHelpers::JsonReflection::serializeObject( caseType );
    root["doctorFirstName"] = doctorFirstName;
    root["doctorLastName"] = doctorLastName;
    root["patientFirstName"] = patientFirstName;
    root["patientLastName"] = patientLastName;
    root["externalId"] = externalId;
    root["comment"] = comment;
    root["cloudCMSId"] = cloudCMSId;
    root["parentCaseCMSId"] = parentCaseCMSId;
    root["mainJawPairUid"] = mainJawPairUid;
    root["revisionsStatusUpdated"] = timeRevisionsStatusUpdated;
    root["openCaseCounter"] = openCaseCounter;

    // skip serialize json for Doctor and Patient viewers
    if ( SerializationGuard::getSerializationType() != CaseFileType::PreviewDoctor &&
         SerializationGuard::getSerializationType() != CaseFileType::PreviewPatient )
    {
        root["manifestJson"] = manifestJson;
    }
    if ( backup )
    {
        root["backup"] = true;
        root["fileName"] = MLHelpers::JsonReflection::serializeObject( fileName );
        root["path"] = MLHelpers::JsonReflection::serializeObject( path );
        root["isLocked"] = isLocked;
        root["status"] = status;
        root["createdAt"] = createdAt;
        root["appLink"] = appLink;
        root["viewerLink"] = viewerLink;
        root["timeOpen"] = (Json::Value::Int64)std::chrono::system_clock::to_time_t( openCaseTime );
        if ( lastSavedTime )
            root["timeSave"] = (Json::Value::Int64)std::chrono::system_clock::to_time_t( *lastSavedTime );
        // read back by readCaseInfo, not on restore: a key the reader below does not know is skipped
        root[cBackupTimeKey] = Utils::Strings::nowIso8601Utc();
    }
}

void CaseMetadata::deserializeFieldsDental_( const Json::Value& root )
{
    DentalObject::deserializeFieldsDental_( root );

    if ( root.isMember( "doctorFirstName" ) )
        doctorFirstName = root["doctorFirstName"].asString();

    if ( root.isMember( "doctorLastName" ) )
        doctorLastName = root["doctorLastName"].asString();

    if ( root.isMember( "patientFirstName" ) )
        patientFirstName = root["patientFirstName"].asString();

    if ( root.isMember( "patientLastName" ) )
        patientLastName = root["patientLastName"].asString();

    if ( root.isMember( "externalId" ) )
        externalId = root["externalId"].asString();

    if ( root.isMember( "comment" ) )
        comment = root["comment"].asString();

    if ( root.isMember( "cloudCMSId" ) )
        cloudCMSId = root["cloudCMSId"].asString();

    if ( root.isMember( "parentCaseCMSId" ) )
        parentCaseCMSId = root["parentCaseCMSId"].asString();

    if ( root.isMember( "manifestJson" ) )
        manifestJson = root["manifestJson"];

    if ( root.isMember( "caseType" ) )
        MLHelpers::JsonReflection::deserializeObject( caseType, root["caseType"] );

    if ( root.isMember( "revisionsStatusUpdated" ) )
        timeRevisionsStatusUpdated = root["revisionsStatusUpdated"].asString();

    openCaseCounter = 0;
    if ( root.isMember( "openCaseCounter" ) )
        openCaseCounter = root["openCaseCounter"].asInt();

    openCaseTime = std::chrono::system_clock::now();

    if ( DeserializationGuard::getDataModelVersion() >= 4 )
    {
        caseName = root["caseName"].asString();
        if ( root.isMember( "mainJawPairUid" ) )
            mainJawPairUid = root["mainJawPairUid"].asString();

        if ( root.isMember( "backup" ) && root["backup"].asBool() == true )
        {
            // restore from backup
            MLHelpers::JsonReflection::deserializeObject( fileName, root["fileName"] );
            MLHelpers::JsonReflection::deserializeObject( path, root["path"] );
            isLocked = root["isLocked"].asBool();
            status = root["status"].asString();
            // a backup of a build before it has none
            if ( root.isMember( "createdAt" ) )
                createdAt = root["createdAt"].asString();
            if ( root.isMember( "appLink" ) )
                appLink = root["appLink"].asString();
            if ( root.isMember( "viewerLink" ) )
                viewerLink = root["viewerLink"].asString();
            openCaseTime = std::chrono::system_clock::from_time_t( root["timeOpen"].asInt64() );
            if ( root.isMember( "timeSave" ) )
                lastSavedTime = std::chrono::system_clock::from_time_t( root["timeSave"].asInt64() );
        }
    }
    else
    {
        if ( root.isMember( "caseName" ) )
            caseName = root["caseName"].asString();
        else if ( root.isMember( "caseId" ) && !root["caseId"].empty() ) // for backward compatibility
            caseName = root["caseId"].asString();

        if ( root.isMember( "mainJawPairUid" ) )
            mainJawPairUid = root["mainJawPairUid"].asString();
        else if ( root.isMember( "mainJawPairIndex" ) )
            mainJawPairIndex_depr = root["mainJawPairIndex"].asInt();

        version_depr = root["version"].asInt();

        // backup
        {
            if ( !root["fileName"].empty() )
                MLHelpers::JsonReflection::deserializeObject( fileName, root["fileName"] );
            if ( !root["path"].empty() )
                MLHelpers::JsonReflection::deserializeObject( path, root["path"] );
            if ( !root["isLocked"].empty() )
                isLocked = root["isLocked"].asBool();
            if ( !root["status"].empty() )
                status = root["status"].asString();
            if ( !root["timeSave"].empty() )
                lastSavedTime = std::chrono::system_clock::from_time_t( root["timeSave"].asInt64() );
            if ( !root["timeOpen"].empty() )
                openCaseTime = std::chrono::system_clock::from_time_t( root["timeOpen"].asInt64() );
        }
    }
}

} // namespace DataModel
