#include "CollapsingButtonsInit.h"

#include "CollapsingButtonsWidget.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIUtils.h"

#include "MRCommonPlugins/ViewerButtons/MRSceneControlMenuItems.h"

#include "MRViewer/MRRibbonSchema.h"

namespace
{

const auto& ribbonMenuItemInfo( const char* itemName )
{
    return MR::RibbonSchemaHolder::schema().items.find( itemName )->second;
}

} // namespace

template <>
void CollapsingButtonsWidget<GridToolsPluginName>::init( MR::Viewer* viewer_ )
{
    addButton( { { 1, 0 }, ribbonMenuItemInfo( "Grid" ) } );
    addButton( { { 1, 1 }, ribbonMenuItemInfo( "Guidelines" ) } );
    addButton( { { 1, 2 }, ribbonMenuItemInfo( "Measure Feature Distance" ) } );
    ChildSegmentedButtonsWidget::init( viewer_ );
}

template <>
void CollapsingButtonsWidget<DiagnosticToolsPluginName>::init( MR::Viewer* viewer_ )
{
    if ( ImGuiHelpers::isMobileBrowser() )
    {
        addButton( { { 1, 0 }, ribbonMenuItemInfo( "Overbite Overjet" ) } );
        addButton( { { 2, 0 }, ribbonMenuItemInfo( "Alveolar Discrepancy" ) } );
        addButton( { { 1, 1 }, ribbonMenuItemInfo( "Bite Classification" ) } );
        addButton( { { 2, 1 }, ribbonMenuItemInfo( "Root Protrusion Detection" ) } );
    }
    else
    {
        addButton( { { 1, 0 }, ribbonMenuItemInfo( "Overbite Overjet" ) } );
        addButton( { { 2, 0 }, ribbonMenuItemInfo( "Bolton Analysis" ) } );
        addButton( { { 1, 1 }, ribbonMenuItemInfo( "Alveolar Discrepancy" ) } );
        addButton( { { 2, 1 }, ribbonMenuItemInfo( "Bite Classification" ) } );
#ifndef VIEWER_ONLY
        addButton( { { 1, 2 }, ribbonMenuItemInfo( "Anatomical Basis" ) } );
        addButton( { { 2, 2 }, ribbonMenuItemInfo( "Root Protrusion Detection" ) } );
        // The two that used to stand as checkboxes in Final Position: they tell of the case rather than
        // change it, which is what this panel is for
        addButton( { { 1, 3 }, ribbonMenuItemInfo( "Tooth Guides" ) } );
        addButton( { { 2, 3 }, ribbonMenuItemInfo( "Antagonist Section" ) } );
        // quality control of model preparation: not in OraCAD, which tells itself apart by its config
        if ( MLHelpers::getConfig<bool, "technical.Plugins.ScanDeviation.ShowInDiagnostics">() )
            addButton( { { 1, 4 }, ribbonMenuItemInfo( "Scan Deviation" ) } );
#else
        addButton( { { 1, 2 }, ribbonMenuItemInfo( "Root Protrusion Detection" ) } );
#endif
    }
    ChildSegmentedButtonsWidget::init( viewer_ );
}

template <>
void CollapsingButtonsWidget<MidPlanePluginName>::init( MR::Viewer* viewer_ )
{
    addButton( { { 1, 0 }, ribbonMenuItemInfo( "Show Midplane" ) } );
    addButton( { { 1, 1 }, ribbonMenuItemInfo( "Show Midplane Axes" ) } );
    ChildSegmentedButtonsWidget::init( viewer_ );
}

template <>
void CollapsingButtonsWidget<SplitViewPluginName>::init( MR::Viewer* viewer_ )
{
    addButton( { { 1, 0 }, ribbonMenuItemInfo( SingleViewName ) } );
    addButton( { { 2, 0 }, ribbonMenuItemInfo( HorizViewName ) } );
    addButton( { { 1, 1 }, ribbonMenuItemInfo( VertViewName ) } );
    addButton( { { 2, 1 }, ribbonMenuItemInfo( QuadViewName ) } );
    ChildSegmentedButtonsWidget::init( viewer_ );
}

// Define static variables and accessor functions for each template instantiation
// These are in the .cpp file to ensure a single instance across DLLs
namespace
{
CollapsingButtonsWidget<GridToolsPluginName>::OpenCloseButton* sGridToolsInstance = nullptr;
CollapsingButtonsWidget<DiagnosticToolsPluginName>::OpenCloseButton* sDiagnosticToolsInstance = nullptr;
CollapsingButtonsWidget<MidPlanePluginName>::OpenCloseButton* sMidPlaneInstance = nullptr;
CollapsingButtonsWidget<SplitViewPluginName>::OpenCloseButton* sSplitViewInstance = nullptr;
} // namespace

template <>
COREPLUGINS_API typename CollapsingButtonsWidget<GridToolsPluginName>::OpenCloseButton*& CollapsingButtonsWidget<
    GridToolsPluginName>::OpenCloseButton::instancePtr()
{
    return sGridToolsInstance;
}

template <>
COREPLUGINS_API typename CollapsingButtonsWidget<DiagnosticToolsPluginName>::OpenCloseButton*& CollapsingButtonsWidget<
    DiagnosticToolsPluginName>::OpenCloseButton::instancePtr()
{
    return sDiagnosticToolsInstance;
}

template <>
COREPLUGINS_API typename CollapsingButtonsWidget<MidPlanePluginName>::OpenCloseButton*& CollapsingButtonsWidget<
    MidPlanePluginName>::OpenCloseButton::instancePtr()
{
    return sMidPlaneInstance;
}

template <>
COREPLUGINS_API typename CollapsingButtonsWidget<SplitViewPluginName>::OpenCloseButton*& CollapsingButtonsWidget<
    SplitViewPluginName>::OpenCloseButton::instancePtr()
{
    return sSplitViewInstance;
}

using OpenCloseGridTools = CollapsingButtonsWidget<GridToolsPluginName>::OpenCloseButton;
MR_REGISTER_RIBBON_ITEM( OpenCloseGridTools )

using OpenCloseDiagnosticTools = CollapsingButtonsWidget<DiagnosticToolsPluginName>::OpenCloseButton;
MR_REGISTER_RIBBON_ITEM( OpenCloseDiagnosticTools )

using OpenCloseMidPlane = CollapsingButtonsWidget<MidPlanePluginName>::OpenCloseButton;
MR_REGISTER_RIBBON_ITEM( OpenCloseMidPlane )

using SplitView = CollapsingButtonsWidget<SplitViewPluginName>::OpenCloseButton;
MR_REGISTER_RIBBON_ITEM( SplitView )
