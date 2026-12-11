#pragma once

#include "exports.h"

#include "SmileBasePlugin.h"

class CommentsWidget;

struct CommentsDialogStyle;

class CommentsPlugin : public SmileListenerNoBlockingPlugin<MR::KeyUpListener>
{
public:
    COREPLUGINS_API CommentsPlugin();
    COREPLUGINS_API virtual ~CommentsPlugin();
    COREPLUGINS_API static CommentsPlugin* instance();
private:
    std::string disableReason_() const override;
    bool onSmilePluginEnable_() override;
    bool onSmilePluginDisable_() override;
    void createDialogStyle_() override;
    virtual void drawDialog( ImGuiContext* ) override;
    void drawDialogContent_( ImGuiContext* ) override;

    bool onKeyUp_( int key, int modifier ) override;

    const CommentsDialogStyle& getStyle() const;

    std::unique_ptr<CommentsWidget> widget_;
    // height the dev-mode section added to the dialog last frame, to grow and shrink it by the difference
    float lastExtendedModeHeight_ = 0.f;
};
