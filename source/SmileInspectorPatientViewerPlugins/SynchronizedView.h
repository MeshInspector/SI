#pragma once

#include "MRViewer/MRViewerPlugin.h"

class SynchronizedView : public MR::ViewerPlugin, public MR::MultiListener<MR::PreDrawListener>
{
public:
    SynchronizedView() = default;
    virtual ~SynchronizedView() noexcept = default;
private:
    virtual void init( MR::Viewer* viewer_ ) override;
    virtual void shutdown() override;

    virtual void preDraw_() override;
};
