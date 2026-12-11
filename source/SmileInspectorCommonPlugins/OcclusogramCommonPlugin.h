#pragma once

#include "OcclusogramUtils.h"
#include "SmileBasePlugin.h"

// A basic plugins, whose only purpose is to enable/disable corresponding to current scene state
// OG plugin (for JawScans or for teeth)
class OcclusogramCommonPlugin : public SmileBasePlugin
{
public:
    static bool isModeOcclusogramTeeth();

    OcclusogramCommonPlugin();
    virtual ~OcclusogramCommonPlugin();

    COREPLUGINS_API static OcclusogramCommonPlugin* instance();

    COREPLUGINS_API const HeatMap::Mode getMode() const;
    COREPLUGINS_API void setMode( const HeatMap::Mode mode );
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual bool blocking() const override { return false; }

    virtual void drawDialog( ImGuiContext* ) override {}
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}
};
