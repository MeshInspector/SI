#pragma once

#include "OcclusogramUtils.h"
#include "SmileBasePlugin.h"

#include "DataModel/DentalContainer.h"

#include <mutex>

namespace Coloring
{
class DistanceColorMap;
}

namespace DataModel
{
class JawPair;
}

class OcclusogramTeethPlugin : public SmileListenerPlugin<MR::PreDrawListener>
{
public:
    OcclusogramTeethPlugin();
    virtual ~OcclusogramTeethPlugin();

    COREPLUGINS_API static OcclusogramTeethPlugin* instance();

    virtual bool blocking() const override { return false; }
    COREPLUGINS_API const HeatMap::Mode getMode() const { return mode_; }
    COREPLUGINS_API void setMode( const HeatMap::Mode mode );
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void preDraw_() override;
    // distance to opposite jaw at point under cursor, as tooltip beside it
    void drawDistanceUnderCursor_() const;

    virtual void connectDataOnEnable_() override;
    virtual void disconnectDataOnDisable_() override;
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    // disable showing dialog from base class
    virtual void drawDialog( ImGuiContext* ) override {}

    void recolorTeeth_(
        const int stageIdx, const DentalBitset& teethIds, const bool doUpdateOcclusion, const bool force );
    void updateTeethColors_( const DentalBitset& teethIds );
    void resetTeethColoring_();
    void applyMode_();

    std::unique_ptr<Coloring::DistanceColorMap> distanceColorMap_;

    // Backup to restore coloring on plugin disable
    struct ToothColoringBackup
    {
        const MR::ColoringType originalColoringType;
    };
    DentalContainer<std::shared_ptr<ToothColoringBackup>> teethOriginalColoring_;

    HeatMap::Mode mode_ = HeatMap::Mode::Smooth;

    DataModel::ExactToothType toothType_ = DataModel::ExactToothType::Any;

    // Jaw pair active when plugin was enabled; none while it is off. Under lock: events of contacts tracker
    // come on worker too, and may be read while plugin goes off
    std::shared_ptr<DataModel::JawPair> jawPair_() const;
    void setJawPair_( std::shared_ptr<DataModel::JawPair> jawPair );
    std::shared_ptr<DataModel::JawPair> jawPairGuarded_;
    mutable std::mutex jawPairMutex_;

    boost::signals2::scoped_connection dataConnection_;
};
