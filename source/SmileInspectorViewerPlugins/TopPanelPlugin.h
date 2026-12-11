#pragma once
#include "exports.h"

#include "DataModelUtils/WebServices/PatientServiceCommunication.h"

#include "MRViewer/MRViewerPlugin.h"

class TopPanelWidget;
class ButtonStandard;
class TopPanelPlugin : public MR::ViewerPlugin, public MR::MultiListener<MR::PreDrawListener, MR::PostResizeListener>
{
public:
    TopPanelPlugin();
    virtual ~TopPanelPlugin() noexcept;

    static TopPanelPlugin* instance();
private:
    virtual void init( MR::Viewer* viewer_ ) override;
    virtual void shutdown() override;
    virtual void preDraw_() override;
    virtual void postResize_( int w, int h ) override;

    // return width top panel without editWidget_
    float getWidthTopPanel_();

    void reinitRevisionWidget_();
    void reinitInfoWidget_();
    void reinitEditWidget_();
    void reinitWidgets_();
    void updateMode_();

    // uploads the patient preview of the active setup and shows the link once the server returns a token
    void createLinkToPatientViewer_();

    std::unique_ptr<TopPanelWidget> revisionsWidget_;
    std::unique_ptr<TopPanelWidget> infoWidget_;
    std::unique_ptr<TopPanelWidget> editWidget_;
    std::shared_ptr<ButtonStandard> portalButton_;

    // what the upload of the patient viewer file gave: token and link
    WebServices::PatientService::UploadedPreview uploadedPreview_;
    bool showLinkToViewerDialog_ = false;

    boost::signals2::scoped_connection dataConnection_;
    bool compact_ = false;
    // the width the mark had when the groups were last placed; an account's icons arrive on their own,
    // so the panel watches it rather than reading it once
    float markWidth_ = -1.f;
};
