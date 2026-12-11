#include "GingivaDeformPlugins.h"

#include "FakeGingivaDeformPlugin.h"
#include "RealGingivaDeformPlugin.h"

namespace
{

bool sEnable( SmileBasePlugin* plugin, const bool on )
{
    // refused, it would log a warning on every open of a case that has no jaw of its model
    if ( !plugin || ( on && !plugin->isAvailable() ) )
        return false;
    return plugin->enable( on );
}

} // namespace

namespace GingivaDeformPlugins
{

bool enable( const bool on )
{
    const bool fakeSwitched = sEnable( FakeGingivaDeformPlugin::instance(), on );
    const bool realSwitched = sEnable( RealGingivaDeformPlugin::instance(), on );
    return fakeSwitched || realSwitched;
}

void flushPendingUpdates()
{
    if ( const auto fakeGingivaDeformPlugin = FakeGingivaDeformPlugin::instance() )
        fakeGingivaDeformPlugin->flushPendingUpdatesNow();
    if ( const auto realGingivaDeformPlugin = RealGingivaDeformPlugin::instance() )
        realGingivaDeformPlugin->flushPendingUpdatesNow();
}

} // namespace GingivaDeformPlugins
