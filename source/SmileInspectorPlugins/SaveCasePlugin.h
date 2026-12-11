#pragma once
#include "exports.h"

#include "DataModelUtils/PermissionsUtils.h"

#include "MRViewer/MRRibbonMenuItem.h"
#include "MRViewer/MRViewerEventsListener.h"
#include "MRViewer/MRViewerPlugin.h"

class SaveCasePlugin : public MR::ViewerPlugin
{
public:
    // own API
    SMILEINSPECTORPLUGINS_API static void saveCase(
        std::function<void()> callback = nullptr, std::function<void()> callbackAfterError = nullptr );
    SMILEINSPECTORPLUGINS_API static void saveCaseWithPreviewFile(
        const std::unordered_set<std::string>& revisionsUidsToExport = {}, std::function<void()> callback = nullptr,
        std::function<void()> callbackAfterError = nullptr );
    SMILEINSPECTORPLUGINS_API static void saveCaseAs(
        const std::filesystem::path& path, std::function<void()> callback );
    // A save that failed, told as saveCase tells it: in the notifications and in a dialog; @p onClosed when the dialog
    // goes. For whoever saves through CaseManagement itself, as the close that saves first
    SMILEINSPECTORPLUGINS_API static void showSaveError(
        const std::string& error, std::function<void()> onClosed = nullptr );

    virtual ~SaveCasePlugin() = default;

    // MR::ViewerPlugin overrides
    SMILEINSPECTORPLUGINS_API void init( MR::Viewer* viewer_ ) override;
    SMILEINSPECTORPLUGINS_API void shutdown() override;

    SMILEINSPECTORPLUGINS_API void openSaveAsDialog( std::function<void()> callback = nullptr );
};

class RibbonSaveCasePlugin : public MR::RibbonMenuItem, public Permissions::PermissionChecker
{
public:
    RibbonSaveCasePlugin( const std::string& pluginName, bool saveAsMode );
    virtual ~RibbonSaveCasePlugin();

    virtual bool action() override;
    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override;
    virtual bool blocking() const override;
protected:
    bool saveAsMode_ = false;
};

class SaveAsMenuItem : public RibbonSaveCasePlugin
{
public:
    SaveAsMenuItem();
    virtual ~SaveAsMenuItem();
    static SaveAsMenuItem* instance();
    std::string disableReason() const;
};

class SaveMenuItem : public RibbonSaveCasePlugin
{
public:
    SaveMenuItem();
    virtual ~SaveMenuItem();
    static SaveMenuItem* instance();
    std::string disableReason() const;
};
