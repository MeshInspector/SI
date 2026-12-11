#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DataModelUtils/WebServices/PatientServiceCommunication.h"

class ExportToViewerDialogStyle;
class ExportToViewerPlugin : public SmileBasePlugin
{
public:
    enum class SwitcherMode
    {
        Doctor,
        Patient
    };

    ExportToViewerPlugin();
    virtual ~ExportToViewerPlugin();
    SMILEINSPECTORPLUGINS_API static ExportToViewerPlugin* instance();

    virtual bool blocking() const override { return true; }
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;

    virtual void drawDialogContent_( ImGuiContext* ) override;
    virtual void createDialogStyle_() override;

    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    const ExportToViewerDialogStyle& style() const;

    SwitcherMode switcherMode_ = SwitcherMode::Doctor;

    std::unordered_map<std::string, bool> revisionsToExport_;
    std::string revisionUidForExportToPatientViewer_;
    bool showLinkToViwerDialog_ = false;
    // what the upload of the patient viewer file gave: token and link
    WebServices::PatientService::UploadedPreview uploadedPreview_;

    boost::signals2::scoped_connection dataConnection_;
};
