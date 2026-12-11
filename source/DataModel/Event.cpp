#include "Event.h"

namespace DataModel
{

boost::signals2::signal<void( const Event& )>& signal()
{
    static boost::signals2::signal<void( const Event& )> signal_;
    return signal_;
}

boost::signals2::connection onConfigParamsChanged( std::function<void()> handler )
{
    return signal().connect(
        [handler = std::move( handler )]( const Event& event )
        {
            if ( event.type() == Event::Type::ConfigParamsChanged )
                handler();
        } );
}

} // namespace DataModel
