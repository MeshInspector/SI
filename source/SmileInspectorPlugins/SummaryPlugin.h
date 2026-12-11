#pragma once

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

class SummaryPlugin : public SmileBasePlugin
{
public:
    SummaryPlugin();
    virtual ~SummaryPlugin();

    virtual void drawDialogContent_( ImGuiContext* ) override;

    static SummaryPlugin* instance();
private:
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void connectDataOnEnable_() override;
    virtual void disconnectDataOnDisable_() override;
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    void initData_();
    void calculateRootVolumesMovement_( const DentalBitset& ids );

    DentalContainer<float> volumes_;
    boost::signals2::scoped_connection dataConnection_;
};
