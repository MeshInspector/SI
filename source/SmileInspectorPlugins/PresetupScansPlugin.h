#pragma once

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

class ExperimentalCompassPlugin;

class PresetupScansPlugin : public SmileListenerPlugin<MR::KeyDownListener>
{
public:
    PresetupScansPlugin();
    virtual ~PresetupScansPlugin() noexcept;

    static PresetupScansPlugin* instance();

    virtual bool blocking() const override { return false; }
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;

    virtual void connectDataOnEnable_() override {};
    virtual void disconnectDataOnDisable_() override {};
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}

    // disable showing dialog from base class
    virtual void drawDialog( ImGuiContext* ) override {}

    virtual bool onKeyDown_( int key, int modifier ) override;

    void setupMRS_();
    void resetMRS_();

    ExperimentalCompassPlugin* compassPlugin_ = nullptr;
    int registeredCompassObject_ = -1;
    boost::signals2::scoped_connection compassConnection_;

    std::shared_ptr<DataModel::JawPair> jawPair_;
    std::shared_ptr<MR::Object> fakeJawPair_; // fake parent for jaw scans
    MR::Vector3f mrsControlsCenter_;
    std::shared_ptr<MR::HistoryAction> moveObjectAction_;
    bool modeMoveBoth_ = false; // if true move upper and lower scans together

    boost::signals2::scoped_connection connectionPreDraw_;
    boost::signals2::scoped_connection dataConnectionPersistent_;
};
