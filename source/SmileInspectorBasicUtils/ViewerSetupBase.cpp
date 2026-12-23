#include "ViewerSetupBase.h"

#include "DataModelUtils/MainThread.h"

#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRViewerInstance.h"

#include <memory>
#include <thread>

namespace
{

// Main thread runs loop of window: MR::CommandLoop, drained by viewer each frame
class ViewerMainLoop : public Threading::IMainLoop
{
public:
    void post( std::function<void()> command ) override { MR::CommandLoop::appendCommand( std::move( command ) ); }

    bool isRunning() const override
    {
        const auto& viewer = MR::getViewerInstance();
        return viewer.isLaunched() && viewer.getLaunchParams().startEventLoop;
    }

    void wake() override { MR::Viewer::instanceRef().postEmptyEvent(); }

    bool isMainThread() const override { return MR::CommandLoop::getMainThreadId() == std::this_thread::get_id(); }

    bool drawsWindow() const override { return true; }
};

} // namespace

namespace AppUtils
{

ViewerSetupBase::ViewerSetupBase()
{
    Threading::installMainLoop( std::make_shared<ViewerMainLoop>() );
}

} // namespace AppUtils
