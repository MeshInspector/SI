#pragma once

#include "MRViewer/MRViewerPlugin.h"

class AttachmentsVisibilityPlugin : public MR::ViewerPlugin, public MR::MultiListener<MR::PreDrawListener>
{
public:
    virtual void init( MR::Viewer* viewer_ ) override;
    virtual void shutdown() override;
private:
    virtual void preDraw_() override;
};
