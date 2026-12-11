#pragma once
#include "AlveolarDiscrepancyCalculator.h"
#include "SmileBasePlugin.h"

// SLALD: sectional full (linear) arch length discrepancy
class AlveolarDiscrepancyPlugin : public SmileListenerPlugin<MR::PreDrawListener, MR::PostDrawListener>
{
public:
    AlveolarDiscrepancyPlugin();
    virtual ~AlveolarDiscrepancyPlugin() noexcept override;

    virtual bool blocking() const override { return false; }

    COREPLUGINS_API static AlveolarDiscrepancyPlugin* instance();
private:
    virtual std::string disableReason_() const override;
    virtual void drawDialogContent_( ImGuiContext* ) override;
    virtual void preDraw_() override;
    virtual void postDraw_() override;

    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void visibilityOnEnable_() override;
    virtual void viewportOnEnable_() override;

    virtual void visibilityOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    void updateVisualization2D_();

    std::shared_ptr<AlveolarDiscrepancyCalculator> alveolarDiscrepancyCalculator_;
};
