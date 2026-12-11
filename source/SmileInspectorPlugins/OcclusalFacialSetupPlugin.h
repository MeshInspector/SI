#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

class OcclusalFacialSetupWidget;

namespace DataModel
{
class JawScan;
}

class OcclusalFacialSetupPlugin : public SmileBasePlugin
{
public:
    OcclusalFacialSetupPlugin();
    virtual ~OcclusalFacialSetupPlugin();

    SMILEINSPECTORPLUGINS_API static OcclusalFacialSetupPlugin* instance();

    std::string disableEnemiesPreciseMode() const;
private:
    virtual bool action() override;

    virtual bool ignoresRectAllocator_() const override { return true; }

    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    // Short form is the doctor's: jaw switcher shows live segments only, and is gone when one is left
    virtual bool hasSimpleInterface_() const override { return true; }
    // The jaw is this plugin's to pick - the lower one, or the upper where there is no lower scan. Nothing
    // else changes it, the button of the panel included, unless the switcher of the dialog is shown.
    virtual ActiveJaw::Usage jawUsage_() const override;
    virtual std::optional<JawType> jawPreferred_() const override { return JawType::Lower; }
    // Whether the dialog lets the jaw be picked by hand at all. Developer mode opens it in full form only
    bool jawSelectionShown_() const;
    // Reads the form the dialog is drawn in; the jaw usage follows a change of it
    void updateInterface_();
    virtual void connectDataOnEnable_() override;
    virtual void disconnectDataOnDisable_() override;

    void drawDialogContent_( ImGuiContext* ) override;
    // IWorkflowState
    // for Next workflow step
    // return Work with hasWork false if no work for plugin and true if has work to do and callback for next step (task)
    // if exists
    // The step of the workflow is Workflow::OcclusalFacial::Step; this plugin is only its dialog
    virtual bool registersAsWorkflowStep() const override { return false; }
    virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;

    virtual void visibilityOnEnable_() override;
    virtual void createDialogStyle_() override;

    void reset_();
    void apply_();

    std::function<void()> getApplyCallback_();

    JawType activeJawType_ = JawType::Unknown;
    // What isFullInterface_() last said: jawUsage_() is const and cannot ask it
    bool fullInterface_ = true;
    boost::signals2::scoped_connection dataConnection_;
    std::shared_ptr<OcclusalFacialSetupWidget> occlusalFacialSetupWidget_;

    void switchJaws_();
    void swapJawScans_( JawType targetJaw );
    void setActiveJaw_(
        JawType jawType, const std::shared_ptr<DataModel::JawScan>& jawScan,
        const std::shared_ptr<DataModel::JawScan>& oppositeJawScan );

    virtual void drawInfoPanelContent_( ImGuiContext* ) const override;
    void detectDirections_();
    void detect3Points_();
};
