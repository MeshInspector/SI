#include "ActiveJaw.h"

#include "PluginsManager.h"

#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "MRViewer/MRRibbonMenuItem.h"
#include "MRViewer/MRRibbonRegisterItem.h"

namespace
{

using ActiveJaw::Choice;

Choice sChoice = Choice::Both;
// The active plugins that work with the active jaw at all
int sJawPlugins = 0;
// The active plugins that work on one jaw only
int sSingleJawPlugins = 0;
// Of those, the ones that pick the jaw themselves and let nothing else change it
int sFixedJawPlugins = 0;

// The jaws of the active pair; with no case open any choice is kept as it is
std::vector<JawType> sPresentJaws()
{
    auto jaws = DataModel::getActiveJawTypes();
    if ( jaws.empty() )
        jaws = { JawType::Upper, JawType::Lower };
    return jaws;
}

bool sHasJaw( const std::vector<JawType>& jaws, const JawType jawType )
{
    return std::find( jaws.begin(), jaws.end(), jawType ) != jaws.end();
}

bool sFits( const Choice choice, const std::vector<JawType>& jaws )
{
    switch ( choice )
    {
    case Choice::Upper:
        return sHasJaw( jaws, JawType::Upper );
    case Choice::Lower:
        return sHasJaw( jaws, JawType::Lower );
    case Choice::Both:
        return sSingleJawPlugins == 0 && sHasJaw( jaws, JawType::Upper ) && sHasJaw( jaws, JawType::Lower );
    }
    return false;
}

// The nearest choice that fits: Both narrows to the upper jaw, a missing jaw gives way to the other
Choice sFit( const Choice choice, const std::vector<JawType>& jaws )
{
    if ( sFits( choice, jaws ) )
        return choice;
    if ( choice != Choice::Lower && sHasJaw( jaws, JawType::Upper ) )
        return Choice::Upper;
    if ( sHasJaw( jaws, JawType::Lower ) )
        return Choice::Lower;
    return Choice::Upper;
}

const char* sName( const Choice choice )
{
    switch ( choice )
    {
    case Choice::Upper:
        return "upper";
    case Choice::Lower:
        return "lower";
    case Choice::Both:
        return "both";
    }
    return "";
}

#ifndef VIEWER_ONLY
// Both narrowed to one jaw: the one the plugin asked for, else the only visible one, else the upper jaw
Choice sNarrowBoth( const std::vector<JawType>& jaws, const std::optional<JawType> preferred )
{
    if ( preferred && sHasJaw( jaws, *preferred ) )
        return ActiveJaw::toChoice( *preferred );

    if ( const auto& jawPair = DataModel::getActiveJawPair() )
    {
        const auto viewportMask = Visibility::managedViewports();
        const bool upperVisible =
            sHasJaw( jaws, JawType::Upper ) && Visibility::isJawVisible( jawPair, JawType::Upper, viewportMask );
        const bool lowerVisible =
            sHasJaw( jaws, JawType::Lower ) && Visibility::isJawVisible( jawPair, JawType::Lower, viewportMask );
        if ( lowerVisible && !upperVisible )
            return Choice::Lower;
    }
    return sFit( Choice::Upper, jaws );
}
#endif

// The chosen jaws become visible, in a single viewport only: a split layout shows in each what was put
// there; hiding a jaw leaves the choice alone
void sShowChosen()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;

    if ( MR::getViewerInstance().viewport_list.size() > 1 )
        return;

    const MR::ViewportMask viewportMask = Visibility::managedViewports();

    const auto jaws = DataModel::getActiveJawTypes();
    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        if ( ActiveJaw::isChosen( jawType ) && sHasJaw( jaws, jawType ) &&
             !Visibility::isJawVisible( jawPair, jawType, viewportMask ) )
            Visibility::setJawVisible( true, jawPair, jawType, viewportMask );
    }
}

// The listeners hear of the choice before the jaws are shown: FinalPos turns the camera to a jaw it
// finds hidden. Showing itself is what the Show/Hide buttons do, the camera stays.
bool sApply( const Choice choice, const bool show )
{
    const bool changed = choice != sChoice;
    if ( changed )
    {
        sChoice = choice;
        Logs::info( "Active jaw: {}", sName( choice ) );
        EventDataJawTypeSelected eventData{ ActiveJaw::jaw() };
        DataModel::signal()( { Event::Type::JawTypeSelected, &eventData } );
    }
    if ( show )
        sShowChosen();
    return changed;
}

#ifndef VIEWER_ONLY
// The button of the quick access panel. Drawn by QuickAccessToolbarPlugin with the icon of the choice,
// the ribbon finding icons by the item name only. The viewers have no shared choice at all.
class ActiveJawMenuItem : public MR::RibbonMenuItem
{
public:
    ActiveJawMenuItem() : MR::RibbonMenuItem( ActiveJaw::cMenuItemName )
    {
        // The choice follows the case at all times, whether anything is drawn or not. A case opens with
        // both jaws, as far as it has them and the active plugins allow.
        dataConnection_ = DataModel::signal().connect(
            []( const Event& event )
            {
                if ( event.type() == Event::Type::CaseOpened )
                    sApply( sFit( Choice::Both, sPresentJaws() ), false );
                else if ( event.type() == Event::Type::JawPairChanged )
                    sApply( sFit( sChoice, sPresentJaws() ), false );
            } );
    }

    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override
    {
        if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
            return checkCaseOpened.error();
        // A tool that picks the jaw itself leaves the button to say which one it is
        if ( auto reason = ActiveJaw::switchingDisabledReason(); !reason.empty() )
            return reason;
        return PluginsManager::isNonBlockingPluginAvailable( this );
    }

    virtual bool action() override
    {
        if ( !isAvailable( {} ).empty() )
            return false;
        return ActiveJaw::next();
    }

    virtual bool blocking() const override { return false; }

    virtual std::string getDynamicTooltip() const override
    {
        switch ( sChoice )
        {
        case Choice::Upper:
            return s_tr( "The upper jaw is active. Click to switch the jaw." );
        case Choice::Lower:
            return s_tr( "The lower jaw is active. Click to switch the jaw." );
        case Choice::Both:
            return s_tr( "Both jaws are active. Click to switch the jaw." );
        }
        return {};
    }
private:
    boost::signals2::scoped_connection dataConnection_;
};
#endif

} // namespace

#ifndef VIEWER_ONLY
MR_REGISTER_RIBBON_ITEM( ActiveJawMenuItem )
#endif

namespace ActiveJaw
{

Choice get()
{
    return sChoice;
}

JawType toJawType( const Choice choice )
{
    switch ( choice )
    {
    case Choice::Upper:
        return JawType::Upper;
    case Choice::Lower:
        return JawType::Lower;
    case Choice::Both:
        return JawType::Unknown;
    }
    return JawType::Unknown;
}

Choice toChoice( const JawType jawType )
{
    switch ( jawType )
    {
    case JawType::Upper:
        return Choice::Upper;
    case JawType::Lower:
        return Choice::Lower;
    case JawType::Unknown:
        return Choice::Both;
    }
    return Choice::Both;
}

JawType jaw()
{
    return toJawType( sChoice );
}

bool isChosen( const JawType jawType )
{
    return sChoice == Choice::Both || jaw() == jawType;
}

bool bothAllowed()
{
    return sSingleJawPlugins == 0;
}

bool switchingAllowed()
{
    return sFixedJawPlugins == 0;
}

std::string switchingDisabledReason()
{
    if ( switchingAllowed() )
        return {};
    // with one jaw there is nothing to switch to, whatever the tool works on
    if ( auto reason = missingJawReason(); !reason.empty() )
        return reason;
    return sChoice == Choice::Both ? s_tr( "An active tool works on both jaws." )
                                   : s_tr( "An active tool works on one jaw." );
}

std::string missingJawReason()
{
    if ( DataModel::getActiveJawTypes().size() == 1 )
        return s_tr( "The setup has only one jaw." );
    return {};
}

bool set( const Choice choice )
{
    return sApply( sFit( choice, sPresentJaws() ), true );
}

bool set( const JawType jawType )
{
    return set( toChoice( jawType ) );
}

bool next()
{
    const auto jaws = sPresentJaws();
    constexpr Choice cCycle[] = { Choice::Upper, Choice::Lower, Choice::Both };
    constexpr int cCount = int( std::size( cCycle ) );
    for ( int step = 1; step < cCount; ++step )
    {
        const Choice choice = cCycle[( int( sChoice ) + step ) % cCount];
        if ( sFits( choice, jaws ) )
            return sApply( choice, true );
    }
    return false;
}

void pluginEnabled( const Usage usage, const std::optional<JawType> preferred )
{
    if ( usage != Usage::None )
        ++sJawPlugins;
    // The viewers keep no shared choice to narrow
#ifndef VIEWER_ONLY
    if ( usage == Usage::FixedBoth )
    {
        ++sFixedJawPlugins;
        sApply( sFit( Choice::Both, sPresentJaws() ), true );
        return;
    }
    if ( usage != Usage::Single && usage != Usage::Fixed )
        return;
    ++sSingleJawPlugins;
    if ( usage == Usage::Fixed )
        ++sFixedJawPlugins;
    if ( sChoice == Choice::Both )
        sApply( sNarrowBoth( sPresentJaws(), preferred ), true );
#else
    (void)usage;
    (void)preferred;
#endif
}

void pluginDisabled( const Usage usage )
{
    assert( usage == Usage::None || sJawPlugins > 0 );
    if ( usage != Usage::None && sJawPlugins > 0 )
        --sJawPlugins;
    if ( usage == Usage::FixedBoth )
    {
        if ( sFixedJawPlugins > 0 )
            --sFixedJawPlugins;
        return;
    }
    if ( usage != Usage::Single && usage != Usage::Fixed )
        return;
    if ( sSingleJawPlugins > 0 )
        --sSingleJawPlugins;
    if ( usage == Usage::Fixed && sFixedJawPlugins > 0 )
        --sFixedJawPlugins;
}

bool usedByPlugins()
{
    return sJawPlugins > 0;
}

bool switchersInPlugins()
{
    return MLHelpers::getConfig<bool, "technical.Plugins.ActiveJaw.switchersInPlugins">();
}

bool buttonInQuickAccess()
{
    return MLHelpers::getConfig<bool, "technical.Plugins.ActiveJaw.buttonInQuickAccess">();
}

std::string icon( const Choice choice )
{
    switch ( choice )
    {
    case Choice::Upper:
        return "jaw_switch_upper.svg";
    case Choice::Lower:
        return "jaw_switch_lower.svg";
    case Choice::Both:
        return "jaw_switch_both.svg";
    }
    return {};
}

} // namespace ActiveJaw
