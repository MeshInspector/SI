#pragma once

#include "exports.h"

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

struct ImGuiWindow;

class ResetDialogsPositionPlugin : public SmileBasePlugin
{
public:
    ResetDialogsPositionPlugin();
    ~ResetDialogsPositionPlugin();

    SMILEINSPECTORPLUGINS_API static ResetDialogsPositionPlugin* instance();
    virtual bool blocking() const override { return false; }

    SMILEINSPECTORPLUGINS_API void resetAllDialogsPositions();
    SMILEINSPECTORPLUGINS_API void restoreDialogsPositions();
private:
    virtual bool onSmilePluginEnable_() override;
    virtual std::string disableReason_() const override;
};
