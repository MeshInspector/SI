#pragma once

#include "OcclusogramUtils.h"
#include "SmileBasePlugin.h"

#include <atomic>

namespace Coloring
{
class IScansColoringComputer;
}

class OcclusogramJawScansPlugin : public SmileListenerPlugin<MR::PreDrawListener>
{
public:
    OcclusogramJawScansPlugin();
    virtual ~OcclusogramJawScansPlugin();

    COREPLUGINS_API static OcclusogramJawScansPlugin* instance();

    COREPLUGINS_API virtual bool blocking() const override { return false; }

    COREPLUGINS_API const HeatMap::Mode getMode() const { return mode_; }
    COREPLUGINS_API void setMode( const HeatMap::Mode mode );
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    virtual void preDraw_() override;

    // disable showing dialog from base class
    virtual void drawDialog( ImGuiContext* ) override {}

    void updateColoring_();
    // distance to opposite scan at point under cursor, as tooltip beside it
    void drawDistanceUnderCursor_() const;
    void applyMode_();

    const MR::ColoringType coloringType_ = MR::ColoringType::VertsColorMap;
    struct ColoringBackup
    {
        MR::ColoringType colType;
        MR::VertColors vertColors;
        MR::FaceColors faceColors;
    };
    ColoringBackup upperColors_;
    ColoringBackup lowerColors_;

    std::shared_ptr<Coloring::IScansColoringComputer> comp_;
    std::shared_ptr<DataModel::JawScan> upperScan_;
    std::shared_ptr<DataModel::JawScan> lowerScan_;

    HeatMap::Mode mode_ = HeatMap::Mode::Smooth;

    boost::signals2::connection upperScanXfChanged_;
    boost::signals2::connection lowerScanXfChanged_;
    // Redo of AI Articulation ends with scan points moved, xf unchanged
    boost::signals2::connection upperScanMeshChanged_;
    boost::signals2::connection lowerScanMeshChanged_;
    // signals only mark coloring stale; it is recomputed once per frame in preDraw_. Atomic: mesh may change on worker
    std::atomic<bool> coloringStale_ = false;
};
