#pragma once

#include "exports.h"

#include "SmileBasePlugin.h"

class CommentsWidget;
namespace HelpersUI
{
struct FrameControl;
}
struct CaseInfoDialogStyle;
struct AttachedFilesRendererControl;

// class CaseInfoPlugin : public SmileListenerNoBlockingPlugin<MR::KeyUpListener>
class CaseInfoPlugin : public SmileListenerNoBlockingPlugin<>
{
public:
    COREPLUGINS_API CaseInfoPlugin();
    COREPLUGINS_API virtual ~CaseInfoPlugin();
    COREPLUGINS_API static CaseInfoPlugin* instance();
private:
    std::string disableReason_() const override;
    bool onSmilePluginEnable_() override;
    bool onSmilePluginDisable_() override;
    void createDialogStyle_() override;
    virtual void drawDialog( ImGuiContext* ) override;
    void drawDialogContent_( ImGuiContext* ) override;

    bool onKeyUp_( int key, int modifier ) /* override*/;

    const CaseInfoDialogStyle& getStyle() const;
    void updateCaseInfo();

    std::shared_ptr<HelpersUI::FrameControl> layout_;

    std::shared_ptr<CommentsWidget> widget_;
    std::shared_ptr<AttachedFilesRendererControl> caseFilesRenderer_;
    bool commentsServiceAvailable_ = false;
};
