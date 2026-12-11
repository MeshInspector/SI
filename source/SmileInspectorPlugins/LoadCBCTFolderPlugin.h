#pragma once
#include "exports.h"

#include "MRMesh/MRProgressCallback.h"
#include "MRViewer/MRRibbonMenuItem.h"
#include "MRViewer/MRViewerPlugin.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace DataModel
{
class SkullVoxels;
}

class LoadCBCTFolderPlugin : public MR::ViewerPlugin
{
public:
    LoadCBCTFolderPlugin();
    virtual ~LoadCBCTFolderPlugin() = default;

    // MR::ViewerPlugin overrides
    SMILEINSPECTORPLUGINS_API void init( MR::Viewer* viewer_ ) override;
    SMILEINSPECTORPLUGINS_API void shutdown() override;

    SMILEINSPECTORPLUGINS_API void showOpenDialog();
private:
    struct LoadedFolder
    {
        std::filesystem::path path;
        std::shared_ptr<DataModel::SkullVoxels> skullObject; // null when the folder held no CBCT
        std::filesystem::path nameOnServer; // the archive uploaded into the cloud case
        std::string uploadError;
        bool canceled = false;
    };

    void confirmAndLoadFolder_( const std::filesystem::path& path );
    void loadFolder_( const std::filesystem::path& path );
    // Reads the folder and, in a cloud case, uploads it there, so the case opens with its CBCT on any computer
    std::function<void()> loadFolderInBackground_( const std::filesystem::path& path, const std::string& caseCode );
    static void uploadFolder_(
        LoadedFolder& loaded, const std::string& caseCode, const MR::ProgressCallback& progress );
    void finishLoading_( const LoadedFolder& loaded );
    void addLoadedSkull_( const LoadedFolder& loaded );
};

class RibbonLoadCBCTFolderPlugin : public MR::RibbonMenuItem
{
public:
    RibbonLoadCBCTFolderPlugin();
    virtual ~RibbonLoadCBCTFolderPlugin();

    static RibbonLoadCBCTFolderPlugin* instance();

    virtual bool action() override;
    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override;
    virtual bool blocking() const override;
};
