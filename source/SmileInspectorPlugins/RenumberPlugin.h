#pragma once

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DataModel/DentalContainer.h"

#include <boost/signals2/connection.hpp>

class RenumberPlugin : public SmileListenerPlugin<MR::PostDrawListener>
{
public:
    RenumberPlugin();
    virtual ~RenumberPlugin();

    static RenumberPlugin* instance();
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void postDraw_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;

    void resetPending_();
    void updateApplyDisableReason_();

    DentalContainer<ToothID> pending_;
    bool showToothMenu_ = false;
    ToothID selectedTooth_;
    std::optional<bool> savedLabelsEnabled_;
    std::string cachedApplyDisableReason_;
    boost::signals2::scoped_connection dataConnection_;
};
