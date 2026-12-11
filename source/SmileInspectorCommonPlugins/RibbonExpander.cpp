#include "RibbonExpander.h"

#include "SIUIElements.h"
#include "UpdateRibbonMenu.h"

#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRRibbonSchema.h"

namespace
{

struct ExpanderConfig
{
    std::string button; // ribbon item name of the toggle itself
    std::vector<std::string> items; // items it shows and hides
    std::string iconCollapsed; // arrow pointing to the hidden items
    std::string iconExpanded; // arrow pointing back
    MLHELPERS_REFLECTED( ( button )( items )( iconCollapsed )( iconExpanded ) )
};

struct ExpandersConfig
{
    float iconSize = 16.f;
    float padding = 4.f;
    float underline = 2.f; // the bar under an expanded stage button
    float plateOpacity = 0.25f; // how much of the accent colour is left in the plate of an expanded stage
    // true: only one set is open at a time, expanding one puts the others away; false: any number of
    // them may be open together
    bool accordion = true;
    std::vector<ExpanderConfig> expanders;
    MLHELPERS_REFLECTED( ( iconSize )( padding )( underline )( plateOpacity )( accordion )( expanders ) )
};

// Kept alive for the whole app run: the schema stores weak references by name, and the toggles must
// outlive every schema reload.
std::vector<std::shared_ptr<HelpersUI::RibbonExpander>> sExpanders;
// group key ( tabName + groupName ) -> the toggle taken out of that group; rebuilt on every load
std::map<std::string, HelpersUI::RibbonExpanderInGroup> sGroupExpanders;
float sIconSize = 16.f;
float sPadding = 4.f;
float sUnderline = 2.f;
float sPlateOpacity = 0.25f;
bool sAccordion = true;
bool sInitialized = false;

} // namespace

namespace HelpersUI
{

RibbonExpander::RibbonExpander(
    std::string name, std::vector<std::string> items, std::string iconCollapsed, std::string iconExpanded )
  : MR::RibbonMenuItem( std::move( name ) ), items_( std::move( items ) ), iconCollapsed_( std::move( iconCollapsed ) ),
    iconExpanded_( std::move( iconExpanded ) )
{}

bool RibbonExpander::action()
{
    setExpanded_( !expanded_ );
    return true;
}

void RibbonExpander::expand()
{
    if ( !expanded_ )
        setExpanded_( true );
}

void RibbonExpander::setExpanded_( const bool on )
{
    expanded_ = on;
    if ( expanded_ && sAccordion )
    {
        for ( const auto& other : sExpanders )
            if ( other.get() != this )
                other->expanded_ = false;
    }
    Logs::info( "Ribbon expander {} is {}", name(), expanded_ ? "expanded" : "collapsed" );

    // The filter lives in the schema loader, so applying the new state means rebuilding the schema. It
    // must NOT happen here: action() is called from the middle of the ribbon draw, which is iterating the
    // very containers a reload clears and refills. Defer it to the start of the next frame.
    MR::CommandLoop::appendCommand( []() { reloadCurrentRibbonSchema(); } );
}

void initRibbonExpanders()
{
    if ( sInitialized )
        return;
    sInitialized = true;

    const auto config = MLHelpers::getConfig<ExpandersConfig, "technical.RibbonExpanders">();
    sIconSize = config.iconSize;
    sPadding = config.padding;
    sUnderline = config.underline;
    sPlateOpacity = config.plateOpacity;
    sAccordion = config.accordion;

    for ( const auto& expander : config.expanders )
    {
        if ( expander.button.empty() )
        {
            Logs::warn( "Ribbon expander without a button name is skipped" );
            continue;
        }

        auto item = std::make_shared<RibbonExpander>(
            expander.button, expander.items, expander.iconCollapsed, expander.iconExpanded );
        if ( !MR::RibbonSchemaHolder::addItem( item ) )
        {
            // the name is already taken by another ribbon item, so ours would never be reachable
            Logs::error( "Ribbon expander {} is not registered: the name is already in use", expander.button );
            continue;
        }
        sExpanders.push_back( std::move( item ) );
    }
}

float ribbonExpanderIconSize()
{
    return sIconSize;
}

float ribbonExpanderPadding()
{
    return sPadding;
}

float ribbonExpanderUnderline()
{
    return sUnderline;
}

float ribbonExpanderPlateOpacity()
{
    return sPlateOpacity;
}

MR::Color ribbonExpanderGroupBackground()
{
    return SI::UI::styleColor( "RibbonExpanderGroup", ImGuiCol_FrameBg );
}

RibbonExpander* findRibbonExpander( const std::string& itemName )
{
    for ( const auto& expander : sExpanders )
        if ( expander->name() == itemName )
            return expander.get();
    return nullptr;
}

void locateRibbonExpandersInGroups()
{
    sGroupExpanders.clear();
    for ( const auto& [groupKey, items] : MR::RibbonSchemaHolder::schema().groupsMap )
    {
        for ( size_t i = 0; i < items.size(); ++i )
        {
            auto* expander = findRibbonExpander( items[i] );
            if ( !expander )
                continue;

            sGroupExpanders[groupKey] = { expander, i };
            break; // one toggle per group is enough; a second one would need another split
        }
    }
}

RibbonExpanderInGroup groupRibbonExpander( const std::string& groupKey )
{
    const auto it = sGroupExpanders.find( groupKey );
    return it != sGroupExpanders.end() ? it->second : RibbonExpanderInGroup{};
}

void revealRibbonItem( const std::string& itemName )
{
    const auto& schema = MR::RibbonSchemaHolder::schema();
    const bool experimental = MR::getViewerInstance().experimentalFeatures;
    const auto contains = []( const std::vector<std::string>& names, const std::string& name )
    {
        return std::find( names.begin(), names.end(), name ) != names.end();
    };

    RibbonExpander* first = nullptr;
    for ( const auto& tab : schema.tabsOrder )
    {
        if ( tab.experimental && !experimental )
            continue; // the ribbon does not show it
        const auto groups = schema.tabsMap.find( tab.name );
        if ( groups == schema.tabsMap.end() )
            continue;
        for ( const auto& group : groups->second )
        {
            const std::string groupKey = tab.name + group;
            // the groups hold what shows: the items of a collapsed toggle were taken out of them
            if ( const auto items = schema.groupsMap.find( groupKey );
                 items != schema.groupsMap.end() && contains( items->second, itemName ) )
                return;
            if ( first )
                continue;
            if ( auto* expander = groupRibbonExpander( groupKey ).expander;
                 expander && contains( expander->items(), itemName ) )
                first = expander;
        }
    }
    if ( first )
        first->expand();
}

void hideItemsOfCollapsedExpanders()
{
    for ( auto& [groupKey, items] : MR::RibbonSchemaHolder::schema().groupsMap )
    {
        const RibbonExpander* groupExpander = nullptr;
        for ( const auto& item : items )
        {
            if ( auto* expander = findRibbonExpander( item ) )
            {
                groupExpander = expander;
                break; // one toggle per group is enough; a second one would need another split
            }
        }

        if ( !groupExpander || groupExpander->expanded() )
            continue;

        const auto& owned = groupExpander->items();
        std::erase_if(
            items, [&owned]( const std::string& name )
            { return std::find( owned.begin(), owned.end(), name ) != owned.end(); } );
    }
}

} // namespace HelpersUI
