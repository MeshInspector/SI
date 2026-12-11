#pragma once

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

class ExperimentalCompassPlugin;
class EditModePlugin : public SmileBasePlugin
{
public:
    EditModePlugin();
    virtual ~EditModePlugin();

    static EditModePlugin* instance();

    // Leaves Edit once its changes are saved, and calls @p onClosed then. A failed save asks to retry or to stay in
    // Edit: staying drops @p onClosed, the changes kept with their history. With no changes it leaves at once
    void saveThenClose( std::function<void()> onClosed );
    // the button of Edit: leaving goes through saveThenClose
    virtual bool action() override;
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual bool blocking() const override { return false; }

    virtual void drawDialog( ImGuiContext* ) override {};
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}

    // return true if xf tooth modification is allowed
    bool isFinalPosModifiable_() const;

    void setupMRS_();
    void resetMRS_();

    // closes the plugin, its changes saved or none, then @p onClosed
    void close_( const std::function<void()>& onClosed );
    void askRetryOrStay_( const std::string& revisionUid, std::function<void()> onClosed, const std::string& error );

    bool closingSaved_ = false; // close_ under way: onSmilePluginDisable_ has nothing to save

    ExperimentalCompassPlugin* compassPlugin_ = nullptr;
    int registeredCompassObject_ = -1;
    boost::signals2::scoped_connection compassConnection_;

    std::shared_ptr<MR::HistoryAction> historyMoveTooth_;
};
