#pragma once

#include "DataModel/JawType.h"

#include "MRViewer/MRViewerEventsListener.h"
#include "MRViewer/MRViewerPlugin.h"

// Marks the active jaw's gingiva apart from the other one while any plugin works with the active jaw; SmileInspector
// only
class InactiveJawHighlight : public MR::ViewerPlugin, public MR::MultiListener<MR::PreDrawListener>
{
public:
    virtual void init( MR::Viewer* _viewer ) override;
    virtual void shutdown() override;
private:
    virtual void preDraw_() override;

    unsigned paramsRevision_ = 0;
    bool colorized_ = false;
};
