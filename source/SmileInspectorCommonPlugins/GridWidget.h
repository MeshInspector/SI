#pragma once

#include "SmileBasePlugin.h"

struct GridStyle;

class GridWidget : public SmileListenerPlugin<MR::PreDrawListener>
{
public:
    GridWidget();
    virtual ~GridWidget();

    static GridWidget* instance();
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool blocking() const override { return false; }

    virtual void preDraw_() override;

    virtual void connectListenersOnEnable_() override;
    virtual void disconnectListenersOnDisable_() override;
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    // disable showing dialog from base class
    virtual void drawDialog( ImGuiContext* ) override {}

    std::shared_ptr<GridStyle> gridStyle_;
};
