#pragma once
#include "exports.h"

#include "SmileBasePlugin.h"

#include <memory>
#include <utility>
#include <vector>

namespace MR
{
class PickPointManager;
class VisualObject;
class SurfacePointWidget;
} // namespace MR

class MeasureFeatureDistancePlugin : public SmileListenerPlugin<MR::PostDrawListener>
{
public:
    MeasureFeatureDistancePlugin();
    virtual ~MeasureFeatureDistancePlugin() noexcept override;

    virtual bool blocking() const override { return false; }

    COREPLUGINS_API static MeasureFeatureDistancePlugin* instance();

    // Bound to configurable shortcuts (see ShortcutsCommands.cpp); active only while this tool is open.
    void toggleChainMode(); // toggle chain vs single-distance measurement mode
    void clearPoints(); // remove all picked measurement points
private:
    virtual std::string disableReason_() const override;
    virtual void drawDialog( ImGuiContext* ) override;
    virtual void drawDialogContent_( ImGuiContext* ) override;
    virtual void postDraw_() override;

    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;

    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    using PickedRef = std::pair<std::shared_ptr<MR::VisualObject>, std::shared_ptr<MR::SurfacePointWidget>>;

    void reconcileOrder_();
    void trimToLatest_();

    std::shared_ptr<MR::PickPointManager> pickPointManager_;

    // Picked points in the user's click order (across objects). Consecutive entries form
    // the measured chain.
    std::vector<PickedRef> orderedPoints_;

    // Chain mode: when active (this checkbox OR holding Shift on click) an unlimited chain of
    // points can be placed. When inactive, only a single distance is measured and the next click
    // after two points resets it.
    bool chainMode_ = false;

    // Set in onPointAdd when a non-chain click exceeded two points; consumed in postDraw_ to run
    // trimToLatest_() outside the manager's add callback.
    bool pendingNonChainTrim_ = false;

    boost::signals2::scoped_connection dataConnection_;
};
