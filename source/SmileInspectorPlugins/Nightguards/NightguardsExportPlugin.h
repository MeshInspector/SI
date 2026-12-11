#pragma once

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

class NightguardsExportPlugin : public SmileBasePlugin
{
public:
    NightguardsExportPlugin();
    virtual ~NightguardsExportPlugin();
    static NightguardsExportPlugin* instance();
private:
    virtual void visibilityOnEnable_() override;
    virtual IWorkflowState::Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;

    bool openCaseFolderAfterExport_ = true;
};
