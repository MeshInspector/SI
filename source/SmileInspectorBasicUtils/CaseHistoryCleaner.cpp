#include "MRViewer/MRViewerPlugin.h"

namespace
{

// The undo history of a case goes with it, in every application - BasicUtils is the one layer the patient viewer has
// too. Cleared at CaseClosed, so that nothing of the closed case is undone while the close goes on, and at
// CasePostClosed, so that what the handlers of CaseClosed recorded goes as well; a failed opening sends the latter too
class CaseHistoryCleaner : public MR::ViewerPlugin
{
public:
    virtual void init( MR::Viewer* viewer_ ) override
    {
        MR::ViewerPlugin::init( viewer_ );
        connection_ = DataModel::signal().connect(
            []( const Event& event )
            {
                if ( event.type() != Event::Type::CaseClosed && event.type() != Event::Type::CasePostClosed )
                    return;
                // a console has no store
                if ( const auto store = MR::HistoryStore::getViewerInstance() )
                    store->clear();
            } );
    }

    virtual void shutdown() override { connection_.disconnect(); }
private:
    boost::signals2::scoped_connection connection_;
};

} // namespace

MRVIEWER_PLUGIN_REGISTRATION( CaseHistoryCleaner )
