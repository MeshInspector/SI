#pragma once
#include "exports.h"

#include "DentalObject.h"

#include "Utils/CaseType.h"

#include "MRMesh/MRExpected.h"

#include <json/value.h>

#include <filesystem>
#include <iostream>
#include <unordered_set>
#include <vector>

namespace DataModel
{

// Current version of DataModel on  which application is Based. Will be stored in case and checked on Case Load for
// resolve some old cases. Version is need to be upgraded in case critical changed, i.e. special actions for load
// previous versions (old) cases need.
// DataModel critical changes change log.
//
// 1->2
// Update Gingiva representations. Gingiva no longer a independent object. It's an interface. So all old ( v<1 )
// will incorrectly deserialized, due to  "Gingiva" type not resolved yet and object is deserialized as ObjectMesh.
//
// 4->5
// Two fields, one version. A staging key point records its origin - who put it there - so that an algorithm can
// tell the points it owns from the ones a doctor placed; an attachment records the activator of the preset that
// placed it. A case holding either does not open in a build that predates the field: a member it does not know is
// an error to the deserialization, not something to skip.
// The upgrade also clears the articulation of a pair that cannot have been articulated - no crowns and no
// directions - because a jaw of version 4 carries that transform whether or not anyone ever articulated it.
//
// 5->6
// A jaw records which gingiva model it is built with, and the real gingiva brings two scene objects of its own. A
// build of version 5 still opens such a case - it skips the jaw's key and shows the real gingiva as a plain mesh -
// but loses the real gingiva when it saves, so the version marks the case as one that build must not touch.
//
// 6->7
// The fake gingiva records the margin corner softness it is generated with: a new gingiva gets 0.05 mm, a case saved
// before the field reads it as none and keeps the extreme corners it had. A build of version 6 does not open such a
// case - the field is a member its deserialization does not know.
//
// 7->8
// The jaw keeps the gingiva base for both gingiva models, and the fake gingiva's params no longer carry it: the upgrade
// moves it to the jaw. A build of version 7 does not open such a case - the base members of those params are null
// now, and its deserialization takes no null for a float. The presets in the config keep the base under its old names.
//
// 8->9
// The real gingiva's zero stage no longer saves the edges round its bottom: a loaded mesh does not keep their ids, and
// the creases put on them speckled the bottom of every reopened case. They are found anew from the bottom faces on
// load. Its tooth sockets move into the markup, out of the key of their own that kept them from older builds. Its
// crown region is not saved either: it is the union of the patches under the teeth, which are. The zero stage keeps
// the params it was built with, and the real gingiva the tuning of its deformer, both read from the config so far; a
// case saved before gets the config's on load. An arch is saved and read back whatever its form - a BSpline was saved
// and lost on load, a polynomial or offset one not saved at all; a build of version 8 reads only a Bezier3 one.
// And a case of this version is read strictly throughout: the fake gingiva's params, the scalloped trimline's and the
// fillers' data, read leniently so far to open cases saved before their newer members, must now hold every member.
// A build of version 8 does not open such a case - the markup lacks members its deserialization requires.
constexpr int ApplicationDataModelVersion = 9;
// From this version on a case holds every member of its reflected types; one saved before is read leniently.
constexpr int StrictReflectionDataModelVersion = 9;

inline int getCurrentDataModelVersion()
{
    return ApplicationDataModelVersion;
}

enum class CaseFileType
{
    Default,
    PreviewDoctor,
    PreviewPatient,
    Revision,
    Autosave,
    Full, // if full we serialize all objects in scene (not use now)
    RevisionsSummary,
};

enum class CaseLinkType
{
    REFINED_CASE, // points at the parent case being refined
    REFINEMENT, // points at the child refinement case
};

class Case;
class CaseMetadata : public DentalObject
{
public:
    std::string caseName; // EK: it was named "caseId" before
    Utils::CaseType caseType = Utils::CaseType::Invalid;
    std::string doctorFirstName;
    std::string doctorLastName;
    std::string patientFirstName;
    std::string patientLastName;
    std::string externalId;
    std::string comment;
    std::string cloudCMSId; // case id in case management service (CMS)
    std::string parentCaseCMSId; // CMS id of the case this one refines, empty if not a refinement

    std::filesystem::path fileName;
    std::filesystem::path path; // path to local folder contains this case
    bool isLocked = false;
    Json::Value manifestJson;
    std::string status;
    // when the case was created in the CMS, as the server writes it; empty when unknown. From the card of the case,
    // kept in a backup only, as status is - not the time a revision was made, which JawPair keeps
    std::string createdAt;
    // links of case to web application and to doctor viewer, as server gives them; empty until it answers.
    // Kept in backup only, as status is: case restored without server still has them
    std::string appLink;
    std::string viewerLink;
    std::string mainJawPairUid;
    std::string timeRevisionsStatusUpdated; // in format 2025-10-30 00:00:00
    int openCaseCounter = 0; // counter for how many times case has been opened
    std::chrono::time_point<std::chrono::system_clock> openCaseTime; // runtime only: do not (de)serialize into the case
    std::optional<std::chrono::time_point<std::chrono::system_clock>>
        lastSavedTime; // runtime only: do not (de)serialize

    bool backup = false;
public:
    CaseMetadata() = default;
    CaseMetadata( CaseMetadata&& ) noexcept = default;
    CaseMetadata& operator=( CaseMetadata&& ) noexcept = default;
    virtual ~CaseMetadata() = default;

    constexpr static const char* TypeName() noexcept { return "CaseMetadata"; }
    virtual const char* typeName() const override { return TypeName(); }

    // When an autosave copy was written: ISO-8601 in UTC, the form of the server's times. Written into a backup only
    static constexpr const char* cBackupTimeKey = "timeBackup";

    // this ctor is public only for std::make_shared used inside clone()
    CaseMetadata( ProtectedStruct, const CaseMetadata& obj ) : CaseMetadata( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
protected:
    CaseMetadata( const CaseMetadata& );

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
    DATAMODEL_API virtual void serializeFields_( Json::Value& root ) const override;
    DATAMODEL_API virtual void deserializeFieldsDental_( const Json::Value& root ) override;
private:
    int version_depr = -1; // not serialize !!! deprecated (only for backward compatibility)
    int mainJawPairIndex_depr = -1; // not serialize !!! deprecated (only for backward compatibility)
    friend class Case;
};

class JawPair;
class ToothChart;

// The object tree read from a case file, and the data model version the file was written in.
struct CaseTree
{
    std::shared_ptr<MR::Object> root;
    int dataModelVersion = -1; // always set: loadFromRoot refuses a tree without it, so no upgrade is skipped unseen
};

class Case
{
public:
    virtual ~Case() = default;

    DATAMODEL_API static Case& instance();
    DATAMODEL_API void init();
    DATAMODEL_API void reset();

    const CaseMetadata& getCaseMetadata() const { return *metadata_; }
    DATAMODEL_API CaseMetadata& getCaseMetadataRef() { return *metadata_; }
    DATAMODEL_API const std::shared_ptr<CaseMetadata>& getCaseMetadataPtr() const { return metadata_; }

    const std::string& getCaseName() const { return metadata_->caseName; }
    const Utils::CaseType getCaseType() const { return metadata_->caseType; }
    const std::string& getDoctorFirstName() const { return metadata_->doctorFirstName; }
    const std::string& getDoctorLastName() const { return metadata_->doctorLastName; }
    const std::string& getPatientFirstName() const { return metadata_->patientFirstName; }
    const std::string& getPatientLastName() const { return metadata_->patientLastName; }
    const std::string& getExternalId() const { return metadata_->externalId; }
    const std::string& getComment() const { return metadata_->comment; }

    const std::string& getCloudCMSId() const { return metadata_->cloudCMSId; }
    const std::string& getParentCaseCMSId() const { return metadata_->parentCaseCMSId; }
    const Json::Value& getManifestJson() const { return metadata_->manifestJson; }
    const std::string& getCaseStatus() const { return metadata_->status; }
    DATAMODEL_API int getMainJawPairIndex() const;
    const std::string getMainJawPairUid() const { return metadata_->mainJawPairUid; }
    DATAMODEL_API const std::string& getRevisionsStatusTimeUpdated() const
    {
        return metadata_->timeRevisionsStatusUpdated;
    }

    DATAMODEL_API std::string getPatientInitials() const;

    const std::filesystem::path& getCasePath() const { return metadata_->path; }

    // A case that came from the CMS lives there and not in a file of its own
    bool isFromCMS() const { return metadata_->path.empty() && !metadata_->cloudCMSId.empty(); }

    DATAMODEL_API void setCaseMetadata( CaseMetadata&& caseMetadata ) { *metadata_ = std::move( caseMetadata ); }
    DATAMODEL_API void setCaseName( const std::string& caseName ) { metadata_->caseName = caseName; }
    DATAMODEL_API void setDoctorFirstName( const std::string& firstName ) { metadata_->doctorFirstName = firstName; }
    DATAMODEL_API void setDoctorLastName( const std::string& lastName ) { metadata_->doctorLastName = lastName; }
    DATAMODEL_API void setPatientFirstName( const std::string& firstName ) { metadata_->patientFirstName = firstName; }
    DATAMODEL_API void setPatientLastName( const std::string& lastName ) { metadata_->patientLastName = lastName; }
    DATAMODEL_API void setExternalId( const std::string& externalId ) { metadata_->externalId = externalId; }
    DATAMODEL_API void setComment( const std::string& multilineComment ) { metadata_->comment = multilineComment; }
    DATAMODEL_API void setCloudCMSId( const std::string& cloudCMSId ) { metadata_->cloudCMSId = cloudCMSId; }
    DATAMODEL_API void setManifestJson( Json::Value manifestJson )
    {
        metadata_->manifestJson = std::move( manifestJson );
    }
    DATAMODEL_API void setCaseStatus( const std::string& status ) { metadata_->status = status; }
    DATAMODEL_API void setMainJawPairUid( const std::string mainJawPairUid )
    {
        metadata_->mainJawPairUid = mainJawPairUid;
    }
    DATAMODEL_API void setRevisionsStatusTimeUpdated( const std::string& time )
    {
        metadata_->timeRevisionsStatusUpdated = time;
    }
    DATAMODEL_API void setLastSavedTime( std::chrono::time_point<std::chrono::system_clock> time )
    {
        metadata_->lastSavedTime = std::move( time );
    }

    DATAMODEL_API void invalidateCaseFolder();
    DATAMODEL_API void setCaseFolder( const std::filesystem::path& path );
    // file name with extesion!
    DATAMODEL_API void setCaseFileName( const std::filesystem::path& fileName ) { metadata_->fileName = fileName; }
    DATAMODEL_API const std::filesystem::path& getCaseFileName() const { return metadata_->fileName; }

    bool hasJawPairs() const { return !jawPairs_.empty(); }
    int getJawPairCount() const { return static_cast<int>( jawPairs_.size() ); }
    DATAMODEL_API int getActiveJawPairIndex() const { return activeJawPairIndex_; }
    void setActiveJawPairIndex( const int activeJawPairIndex ) { activeJawPairIndex_ = activeJawPairIndex; }
    const std::vector<std::shared_ptr<JawPair>>& getJawPairs() const { return jawPairs_; }
    const std::shared_ptr<JawPair>& getJawPair( const int index ) const { return jawPairs_[index]; }
    DATAMODEL_API std::shared_ptr<JawPair> addJawScans(
        std::shared_ptr<MR::Mesh> upper, std::shared_ptr<MR::Mesh> lower, ToothChart&& chart, bool addOriginalScan );
    DATAMODEL_API std::shared_ptr<JawPair> cloneAndInsertJawPair(
        const std::shared_ptr<JawPair>& jawPairParent, const std::string& revisionName,
        const std::shared_ptr<JawPair>& insertAfterJawPair = nullptr );
    DATAMODEL_API void deleteJawPair( const int indexJawPair );

    DATAMODEL_API MR::Expected<void> save(
        const std::filesystem::path& filePath, const MR::ProgressCallback& progressCb = {} ) const;
    // save light case file version ( for Viewer )
    // Writes exactly the revisions it is given: which of them may be exported is the caller's decision,
    // see DataModel::revisionsForViewerPreview.
    DATAMODEL_API MR::Expected<void> savePreview(
        const std::filesystem::path& filePath, const std::unordered_set<std::string>& revisionsUids,
        const MR::ProgressCallback& progressCb = {} ) const;
    DATAMODEL_API MR::Expected<void> savePreviewPatient(
        const std::filesystem::path& filePath, const std::string& revisionUid,
        const MR::ProgressCallback& progressCb = {} ) const;
    // save one revision (jawPair) to separate file
    DATAMODEL_API MR::Expected<void> saveRevision(
        const std::filesystem::path& filePath, const JawPair& jawPair,
        const MR::ProgressCallback& progressCb = {} ) const;
    DATAMODEL_API MR::Expected<void> backup( const MR::Object& object, const std::filesystem::path& folder = {} ) const;
    DATAMODEL_API MR::Expected<void> mergeRevision(
        const std::filesystem::path& revisionFilePath, const std::string& updateTime, const std::string& uploadedAt,
        const bool lock );

    // openCaseLocally is true if case is loading not from cms and we will work with them as with standalon local case
    // Main thread only, as loadFromRoot below: parse the file with the free DataModel::loadFromFile in a worker
    // thread and hand the tree over here when the reading is the long part.
    DATAMODEL_API MR::Expected<void> load(
        const std::filesystem::path& path, const CaseFileType caseFileType, const bool openCaseLocally,
        const MR::ProgressCallback& progressCb );
    // folder - may be temp folder where case file was unzipped
    // filename - desired default file name for save
    // caseFolder not empty only when case opened locally not from cms!!! May be different from folder. In caseFolder
    // will be saved case file and other files by default
    DATAMODEL_API MR::Expected<void> loadFromFolder(
        const std::filesystem::path& folder, const CaseFileType caseFileType, const std::filesystem::path& fileName,
        const std::filesystem::path& caseFolder, const MR::ProgressCallback& progressCb );
    // filename - desired default file name for save
    // caseFolder not empty only when case opened locally not from cms!!! May be different from folder. In caseFolder
    // will be saved case file and other files by default
    // Main thread only: it resets the case, which detaches the objects the render walks.
    DATAMODEL_API MR::Expected<void> loadFromRoot(
        const CaseTree& caseTree, const std::filesystem::path& fileName, const std::filesystem::path& caseFolder,
        const CaseFileType caseFileType );

    // attach case to scene and send signal if needed
    // Main thread only: it edits the scene the render walks. A worker gets there through the runAndWait of the
    // Threading::MainThread it was handed (DataModelUtils).
    DATAMODEL_API MR::Expected<void> open( const bool sendSignal = false );

    void lock( bool on ) { metadata_->isLocked = on; }
    bool isLocked() const { return metadata_->isLocked; }
private:
    Case();
    Case( const Case& ) = delete;
    Case& operator=( const Case& ) = delete;
    Case( Case&& ) noexcept = delete;
    Case& operator=( Case&& ) noexcept = delete;

    void insertJawPairAfter_(
        const std::shared_ptr<JawPair>& jawPair, const std::shared_ptr<JawPair>& insertAfterJawPair );
    std::string generateCopyRevisionName_( const std::string& name ) const;

    MR::Expected<std::filesystem::path> prepareFilePath_(
        const std::filesystem::path& path, const CaseFileType caseFileType, const std::string& revisionUid = {} ) const;

    int activeJawPairIndex_ = 0;
    std::shared_ptr<CaseMetadata> metadata_;
    std::vector<std::shared_ptr<JawPair>> jawPairs_;
};

// add this class as ancestor to prevent serialization
class DATAMODEL_CLASS SerializationPreventer
{
public:
    DATAMODEL_API ~SerializationPreventer() = default;
};

// The file type and the mesh format of the serialization under way, which serializeFields_ of the classes
// read; it no longer touches the scene - saveToFolder writes a snapshot of it.
class SerializationGuard
{
public:
    explicit SerializationGuard( const CaseFileType caseFileType );
    ~SerializationGuard();

    static CaseFileType getSerializationType();
    static bool shouldSkipModelSerialization( const MR::Object& obj );
    // if false, MeshLib base-class fields (xf, visibility, colors, etc.) are not written to scene JSON.
    // Meshes themselves are always serialized regardless of this flag.
    static bool serializeMRmetadataEnabled();
private:
    SerializationGuard( const SerializationGuard& ) = delete;
    SerializationGuard& operator=( const SerializationGuard& ) = delete;
    SerializationGuard( SerializationGuard&& ) = delete;
    SerializationGuard& operator=( SerializationGuard&& ) = delete;

    static CaseFileType sSerializationType;
};

// objects deserialization manager depending on the case file type.
class DeserializationGuard
{
public:
    DATAMODEL_API DeserializationGuard( const CaseFileType caseFileType, const int version );
    DATAMODEL_API ~DeserializationGuard();

    static CaseFileType getDeserializationType();
    static int getDataModelVersion();
    static bool shouldSkipModelDeserialization( const MR::Object& obj );
private:
    DeserializationGuard( const DeserializationGuard& ) = delete;
    DeserializationGuard& operator=( const DeserializationGuard& ) = delete;
    DeserializationGuard( DeserializationGuard&& ) = delete;
    DeserializationGuard& operator=( DeserializationGuard&& ) = delete;

    static CaseFileType sDeserializationCaseFileType;
    static int sDeserializationDataModelVersion;
};

// helpers definition in CaseUtils.cpp
DATAMODEL_API MR::Expected<CaseTree> loadFromFile(
    const std::filesystem::path& filePath, const CaseFileType caseFileType,
    const MR::ProgressCallback& progressCb = {} );
DATAMODEL_API MR::Expected<CaseTree> loadFromFolder(
    const std::filesystem::path& folder, const CaseFileType caseFileType, const MR::ProgressCallback& progressCb = {} );

// What the case metadata of an autosave copy says about it, read without loading the case
struct BackupInfo
{
    std::string savedAt; // CaseMetadata::cBackupTimeKey: ISO-8601 in UTC; empty in a copy of a build before the field
    std::string cloudId; // cloudCMSId; empty for a local case
    std::string caseName;
    int dataModelVersion = -1; // the case format the copy is written in; -1 when the root does not say
    // the case metadata was found among the children of the root; the fields above it are empty without it
    bool hasMetadata = false;
};
// The metadata of the copy whose root is @p rootFile - its Root.json; nullopt when the file cannot be read - a copy to
// take as broken. The version comes even without the metadata: a newer format may keep it elsewhere
DATAMODEL_API std::optional<BackupInfo> readBackupInfo( const std::filesystem::path& rootFile );

DATAMODEL_API MR::Expected<void> saveToFile(
    const MR::Object& root, const std::filesystem::path& filePath, const CaseFileType caseFileType,
    const std::unordered_set<std::string>& revisionsUids = {}, const MR::ProgressCallback& progressCb = {} );
DATAMODEL_API MR::Expected<void> saveToFolder(
    const MR::Object& root, const std::filesystem::path& folder, const CaseFileType caseFileType,
    const std::unordered_set<std::string>& revisionsUids = {}, const MR::ProgressCallback& progressCb = {} );

DATAMODEL_API std::filesystem::path getCaseFileExtension( const CaseFileType caseFileType );

// caseFileName - file name with extension! extension will be changed to extension for caseFileType
DATAMODEL_API std::string composeCaseFileName(
    const std::filesystem::path& caseFileName, const CaseFileType caseFileType, const std::string& revisionUid = {} );
// caseFileName - file name with extension! extension will be changed to extension for caseFileType
DATAMODEL_API std::filesystem::path composeCaseFileNameWithExtension(
    const std::filesystem::path& caseFileName, const CaseFileType caseFileType, const std::string& revisionUid = {} );

DATAMODEL_API std::string composeCaseFileNameForCMS(
    const std::string& cloudId, const CaseFileType caseFileType, const std::string& revisionUid = {} );
DATAMODEL_API std::filesystem::path composeCaseFileNameForCMSWithExtension(
    const std::string& cloudId, const CaseFileType caseFileType, const std::string& revisionUid = {} );

DATAMODEL_API std::string composeCaseFileCbctNameForCMS(
    const std::string& cloudId, const std::filesystem::path& cbstDataName );
DATAMODEL_API std::filesystem::path composeCaseFileCbctNameForCMSWithExtension(
    const std::string& cloudId, const std::filesystem::path& cbstDataName );

// Filename-safe setup identifier: sanitized revision name with spaces -> '_', or the setup UID when unnamed. The
// exports and the preview screenshots name a setup alike by it
DATAMODEL_API std::string setupNameForFilename( const JawPair& jawPair );

std::shared_ptr<JawPair> cloneJawPair( const std::shared_ptr<JawPair>& jawPairParent );

} // namespace DataModel
