#include "InactiveJawHighlight.h"

#include "SmileInspectorCommonPlugins/ActiveJaw.h"

#include "SmileInspectorBasicUtils/ColorGingiva.h"
#include "SmileInspectorBasicUtils/DentalMaterials.h"

void InactiveJawHighlight::init( MR::Viewer* _viewer )
{
    MR::ViewerPlugin::init( _viewer );
    // OraCAD links this project too and switches the look off in its config, the name of the application
    // is no test: a client build renames it
    if ( MLHelpers::getConfig<bool, "technical.Plugins.InactiveJawHighlight.enabled">() )
        connect( _viewer );
}

void InactiveJawHighlight::shutdown()
{
    disconnect();
    DentalMaterials::setHighlightedJaw( JawType::Unknown );
}

void InactiveJawHighlight::preDraw_()
{
    // RenderDentalObject draws every gingiva from this one value, so nothing stale is left on the objects
    const JawType jaw = ActiveJaw::usedByPlugins() ? ActiveJaw::jaw() : JawType::Unknown;
    const unsigned revision = DentalMaterials::glowHighlightsRevision();
    const bool colorized = Coloring::isColorizeGingiva();
    if ( jaw == DentalMaterials::getHighlightedJaw() && revision == paramsRevision_ && colorized == colorized_ )
        return;

    DentalMaterials::setHighlightedJaw( jaw );
    paramsRevision_ = revision;
    colorized_ = colorized;
    // this frame has already decided whether to render the scene
    viewer->setSceneDirty();
}

MRVIEWER_PLUGIN_REGISTRATION( InactiveJawHighlight )
