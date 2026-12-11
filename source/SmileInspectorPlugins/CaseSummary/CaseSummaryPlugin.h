#pragma once
#include "../exports.h"

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

class CaseSummaryPlugin : public SmileListenerNoBlockingPlugin<>
{
public:
    SMILEINSPECTORPLUGINS_API CaseSummaryPlugin();
    SMILEINSPECTORPLUGINS_API ~CaseSummaryPlugin();
    SMILEINSPECTORPLUGINS_API static CaseSummaryPlugin* instance();
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;

#ifdef _WIN32
    void openPdfSaveAsDialog_( const bool withPhoto );
    void savePdf_( const std::filesystem::path& pathAs, const bool withPhoto, const bool saveToCase );
#endif
    void openHtmlReport_( bool saveToCase );

    void openJsonSaveAsDialog_();
    void saveJson_( const std::filesystem::path& pathAs, const bool saveToCase );

    std::filesystem::path folderImages_;
    std::optional<std::vector<std::filesystem::path>> downloadedFiles_;
    void downloadImagesWithProgressAndCallback_( std::function<void()> callbackAfterDownload = {} );
};
