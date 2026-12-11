#pragma once
#include "MRViewer/MRViewerPlugin.h"

class PonticUpdatePlugin : public MR::ViewerPlugin
{
public:
    PonticUpdatePlugin();
    virtual ~PonticUpdatePlugin();
    static PonticUpdatePlugin* instance();

    virtual void init( MR::Viewer* ) override;
    virtual void shutdown() override;
private:
    boost::signals2::scoped_connection dataConnection_;
    boost::signals2::scoped_connection historyConnection_;
    bool skipRecalc_ = false;
    std::shared_ptr<MR::ViewerPlugin> ponticSetupPlugin_;
};
