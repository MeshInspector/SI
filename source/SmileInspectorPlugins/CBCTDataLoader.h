#pragma once
#include "exports.h"

#include "DataModelUtils/TaskManager.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"

#include "DataModel/CBCTSource.h"

#include "MRViewer/MRViewerPlugin.h"

namespace DataModel
{
class SkullVoxels;
}

class CBCTDataLoader : public MR::ViewerPlugin
{
public:
    CBCTDataLoader();
    virtual ~CBCTDataLoader();

    static CBCTDataLoader* instance();

    // MR::ViewerPlugin overrides
    virtual void init( MR::Viewer* viewer_ ) override;
    virtual void shutdown() override;

    bool isCBCTLoading() const;

    SMILEINSPECTORPLUGINS_API static MR::Expected<void> checkCBCTScanAvailable(
        const std::shared_ptr<DataModel::JawPair>& jawPair );

    // The start of the name a CBCT folder is uploaded into a cloud case under, taken from the folder's own name.
    static std::string uploadedArchivePrefix( const std::filesystem::path& folder );
private:
    class TaskLoader : public TaskManager::ITask
    {
    public:
        virtual MR::Expected<std::shared_ptr<TaskManager::ITaskResult>> run() override;

        DataModel::CBCTSource source_; // what the case recorded as its CBCT when the task was made
        std::string caseCode_; // the cloud case the archives are downloaded from; empty for a local case
        int caseGeneration_ = 0; // the opening of the case the task was made for
    private:
        std::shared_ptr<DataModel::SkullVoxels> loadSkull_();
        // A case known by a folder alone may still have its CBCT in the cloud case when the folder is gone
        std::shared_ptr<DataModel::SkullVoxels> loadMissingFolderFromCloud_(
            const std::filesystem::path& downloadFolder );
        // The archives that may hold the CBCT of the folder: its own uploads, then the other ones of the case
        std::vector<std::string> cloudArchivesForFolder_( const std::vector<WebServices::CMSFileInfo>& caseZips ) const;
        std::shared_ptr<DataModel::SkullVoxels> takeSkull_(
            MR::Expected<std::shared_ptr<DataModel::SkullVoxels>> attempt );
        std::string failuresText_() const;

        MR::Expected<std::shared_ptr<DataModel::SkullVoxels>> readFolder_(
            const std::filesystem::path& folder, const std::string& sourceText );
        MR::Expected<std::shared_ptr<DataModel::SkullVoxels>> readServerArchive_(
            const std::string& fileNameOnServer, const std::filesystem::path& downloadFolder );
        MR::Expected<std::filesystem::path> downloadFromServer_(
            const std::string& fileNameOnServer, const std::filesystem::path& targetFolder );
        MR::ProgressCallback getDownloadProgressCallback_( const std::string& fileName );

        std::vector<std::string> failures_;
    };
    static bool isCaseOpenedAs_( int caseGeneration );
    static void setCaseSkull_(
        const std::shared_ptr<DataModel::SkullVoxels>& skullObject, const DataModel::CBCTSource& recordedSource,
        int caseGeneration );
    static void showLoadFailed_( const std::string& error, int caseGeneration );
    void runTaskLoadCBCT_();
    void stopTaskLoadCBCT_();

    int taskId_ = -1;
    int caseGeneration_ = 0; // counts the openings and closings of cases, so a late result never lands in another one

    boost::signals2::scoped_connection dataConnection_;
};
