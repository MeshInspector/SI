#pragma once
#include "exports.h"

#include "MRMesh/MRColor.h"
#include "MRViewer/MRRibbonMenuItem.h"

namespace HelpersUI
{

// A narrow ribbon toggle that shows and hides its own set of ribbon items. There may be several of them
// in the ribbon at once - each owns the items listed for it in technical.RibbonExpanders.expanders.
// With technical.RibbonExpanders.accordion they behave as one: expanding a toggle collapses the rest.
class RibbonExpander : public MR::RibbonMenuItem
{
public:
    COREPLUGINS_API RibbonExpander(
        std::string name, std::vector<std::string> items, std::string iconCollapsed, std::string iconExpanded );

    COREPLUGINS_API virtual bool action() override;
    virtual bool blocking() const override { return false; }

    // Deliberately not tied to expanded(): the ribbon paints an active item with the accent colour and
    // swaps its icon for the white one, while the design keeps the colours and asks for a pale plate,
    // which the panel draws itself. See RibbonMenu::drawItemsGroup_ in SmileInspectorViewerSetup.
    virtual bool isActive() const override { return false; }

    const std::vector<std::string>& items() const { return items_; }
    bool expanded() const { return expanded_; }
    // Shows its items as the click does, the others put away under the accordion.
    COREPLUGINS_API void expand();

    // Svg file name of the arrow for the current state, looked up in the resources icons folder.
    const std::string& icon() const { return expanded_ ? iconExpanded_ : iconCollapsed_; }
private:
    void setExpanded_( const bool on );

    std::vector<std::string> items_;
    std::string iconCollapsed_;
    std::string iconExpanded_;
    bool expanded_ = false;
};

// Creates the expanders described by the config and registers them in the ribbon schema. Repeated calls
// are a no-op, so it is safe to call from any place that may run before the ribbon is built.
COREPLUGINS_API void initRibbonExpanders();

// Icon side and the padding around it, unscaled. The button is icon + two paddings wide and spans the
// full ribbon height.
COREPLUGINS_API float ribbonExpanderIconSize();
COREPLUGINS_API float ribbonExpanderPadding();

// Height of the bar under an expanded stage button, unscaled px; 0 turns it off.
COREPLUGINS_API float ribbonExpanderUnderline();

// How much of the accent colour is left in the plate of an expanded stage button, 0..1.
COREPLUGINS_API float ribbonExpanderPlateOpacity();

// Colour behind the tools an expanded stage reveals; the rest of the ribbon keeps its own background.
COREPLUGINS_API MR::Color ribbonExpanderGroupBackground();

// The expander registered under this ribbon item name, nullptr if the name is not a toggle.
COREPLUGINS_API RibbonExpander* findRibbonExpander( const std::string& itemName );

// Drops from every group the items of its own collapsed toggle. Per group, because a tool may belong to
// two stages - Attachments to both Move and Stage - and a group without a toggle keeps everything.
COREPLUGINS_API void hideItemsOfCollapsedExpanders();

// Makes the item seen: unless it already shows in a group - an expanded one, or one without a toggle - expands the
// first group, in the order of the ribbon, whose toggle owns it. PluginsManager::activatePlugin calls it for the
// plugin it enables, whatever enabled it.
COREPLUGINS_API void revealRibbonItem( const std::string& itemName );

// A toggle and its place in the group.
struct RibbonExpanderInGroup
{
    RibbonExpander* expander = nullptr;
    size_t index = 0; // how many items of the group stand before the toggle
};

// Remembers where the toggle stands in each group. It keeps its place in the list: the item is the stage
// button of the design - an ordinary ribbon button with its own icon and caption - and the arrow is drawn
// next to it, outside the table. Call after the items are filtered.
COREPLUGINS_API void locateRibbonExpandersInGroups();

// The toggle of this group, expander == nullptr if the group has none. Key is tabName + groupName,
// exactly as in RibbonSchema::groupsMap.
COREPLUGINS_API RibbonExpanderInGroup groupRibbonExpander( const std::string& groupKey );

} // namespace HelpersUI
