#pragma once
#include "exports.h"

#include "SmileBasePlugin.h"

namespace WebServices
{
struct CMSFileInfo;
}

class RevisionsDialogStyle;
class RevisionsPlugin : public SmileListenerPlugin<>
{
public:
    RevisionsPlugin();
    virtual ~RevisionsPlugin();
    COREPLUGINS_API static RevisionsPlugin* instance();

    virtual bool blocking() const override { return false; }

    COREPLUGINS_API bool drawActiveRevisionButton( const ImVec2& buttonSize );
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginDisable_() override;

    virtual void drawDialogContent_( ImGuiContext* ) override;
    virtual void createDialogStyle_() override;

    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    void drawPopup_();
    void closePopup_();
    void drawPopupInfo_();
    void closePopupInfo_();
    bool isRenamingActive_() const;
    void drawRenaming_( const std::shared_ptr<DataModel::JawPair>& jawPair );
    void resetRenaming_();

    void drawImportRevisionsDialog_();
    void drawImportRevisionsDialogContent_( const ImVec2& windowSizeUnscaled );
    void importRevisionFile_( const WebServices::CMSFileInfo& desc );

    const RevisionsDialogStyle& style() const;

    bool showPopup_ = false;
    ImVec2 popupWinPos_;
    int selectedJawPairIndex_ = -1;
    int selectedPopupIndex_ = -1;

    bool showInfoPopup_ = false;
    ImVec2 winPosInfoPopup_;

    int indexRenameSetup_ = -1;
    std::optional<std::string> renamed_;

    std::vector<WebServices::CMSFileInfo> revisionFiles_;
    bool showImportRevisionsDialog_ = false;
};
