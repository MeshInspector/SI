#include "ViewerSetupBase.h"

#include "DataModelUtils/i18n.h"
#include "DataModelUtils/MainThread.h"

#include "Utils/Translator.h"

#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRI18n.h"
#include "MRViewer/MRLocale.h"
#include "MRViewer/MRViewerInstance.h"

#include <memory>
#include <string>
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

// Domain is looked up each time: application adds it after its setup is made
std::string sTranslateByMeshLib( const Utils::TranslatableText& text )
{
    const auto domain = MR::Locale::findDomain( SMILEINSPECTOR_I18N_DOMAIN );
    if ( text.plural.empty() )
        return text.context.empty() ? MR::Locale::translate( text.text, domain )
                                    : MR::Locale::translate( text.context, text.text, domain );
    return text.context.empty() ? MR::Locale::translate( text.text, text.plural, text.count, domain )
                                : MR::Locale::translate( text.context, text.text, text.plural, text.count, domain );
}

} // namespace

namespace AppUtils
{

ViewerSetupBase::ViewerSetupBase()
{
    Threading::installMainLoop( std::make_shared<ViewerMainLoop>() );
    Utils::installTranslator( &sTranslateByMeshLib );
}

} // namespace AppUtils
