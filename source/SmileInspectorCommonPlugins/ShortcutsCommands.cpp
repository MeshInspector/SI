#include "ShortcutsCommands.h"

#include "ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "FitToScreenWidget.h"
#include "GhostTeethPlugin.h"
#include "IPLabelsPlugin.h"
#include "MeasureFeatureDistancePlugin.h"
#include "MechanicalArticulator/VirtualBiteController.h"
#include "MidPlanePlugin.h"
#include "OcclusogramCommonPlugin.h"
#include "PlaceAttachmentsPlugin.h"
#include "PluginsManager.h"
#include "PredefinedViewWidget.h"
#include "ShortcutsPlugin.h"
#include "ShortcutsUtils.h"
#include "StageNavigation.h"
#include "StagePlayerPlugin.h"
#include "TeethMovementTableWidget.h"
#include "ViewerSettingsPlugin.h"
#include "VirtualBitePlugin.h"
#include "VisibilityWidget.h"

#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/i18n.h"

#include "MRViewer/MRRibbonMenu.h"

namespace
{

std::unordered_map<std::string, std::function<void()>> sCommands;
// commands that run once a press, however long key is held
std::set<std::string> sNonRepeatableCommands;
std::set<std::string> sRibbonItemsNames;

// A key pressed while the left button is down lands in the middle of a drag, so the stage keys wait
bool sIsInputIdle()
{
    return !ImGui::IsMouseDown( ImGuiMouseButton_::ImGuiMouseButton_Left );
}

void sSwitchToInitialStage()
{
    if ( sIsInputIdle() )
        StageNavigation::goInitial();
}

void sSwitchToFinalStage()
{
    if ( sIsInputIdle() )
        StageNavigation::goFinal();
}

void sSwitchToPreviousStage()
{
    if ( sIsInputIdle() )
        StageNavigation::goPrevious();
}

void sSwitchToNextStage()
{
    if ( sIsInputIdle() )
        StageNavigation::goNext();
}

// short line over scene that goes by itself: what a hotkey did, where no dialog shows it
void sNotifyBriefly( const std::string& text, const MR::NotificationType type = MR::NotificationType::Info )
{
    constexpr float cLifeTimeSec = 2.f;
    MR::pushNotification( { .text = text, .type = type, .lifeTimeSec = cLifeTimeSec } );
}

std::string sShownContactsName( const IPContacts::ShownContacts shown )
{
    switch ( shown )
    {
    case IPContacts::ShownContacts::SevereOnly:
        return s_tr( "Show severe collisions only" );
    case IPContacts::ShownContacts::AllExceptNearZero:
        return s_tr( "Show all except near zero contacts" );
    case IPContacts::ShownContacts::All:
        return s_tr( "Show all contacts" );
    }
    MLHelpers::fatalError( "Unknown mode of shown IP contacts" );
}

// Next of three modes of Settings > IP Contact, written where that tab writes it, so the two always agree
void sNextIpContactsMode()
{
    auto* const labels = IPLabelsPlugin::instance();
    if ( !labels || !labels->isAvailable() )
        return;
    // IPR Values shows every contact whatever is chosen: nothing to switch while it is open
    if ( labels->isForIprValues() )
    {
        // key did nothing: warning, not report of what was done
        sNotifyBriefly( s_tr( "IPR Values shows every contact while it is open" ), MR::NotificationType::Warning );
        return;
    }

    auto settings = IPContacts::settings();
    if ( !labels->isActive() )
    {
        // labels off: first press shows them in mode they have, next ones switch it
        labels->action();
    }
    else
    {
        const auto shown = labels->shownContacts();
        settings.shown = shown == IPContacts::ShownContacts::SevereOnly ? IPContacts::ShownContacts::AllExceptNearZero
            : shown == IPContacts::ShownContacts::AllExceptNearZero     ? IPContacts::ShownContacts::All
                                                                        : IPContacts::ShownContacts::SevereOnly;
        IPContacts::setSettings( settings );
        IPContacts::saveSettings();
        // choice of user is shown over what workflow mode asked for, as in Settings
        labels->setShownOverride( std::nullopt );
    }
    sNotifyBriefly( s_tr( "IP Contacts" ) + ": " + sShownContactsName( labels->shownContacts() ) );
}

} // namespace

const std::set<std::string>& getRibbonItemShortcutNames()
{
    static bool registerDefault = false;

    if ( !registerDefault )
    {
        registerDefault = true;
        sRibbonItemsNames.insert( ShortcutsPlugin::instance()->name() );
        sRibbonItemsNames.insert( "Undo" );
        sRibbonItemsNames.insert( "Redo" );
        sRibbonItemsNames.insert( FitToScreenWidget::instance()->name() );
        sRibbonItemsNames.insert( MidPlanePlugin::instance()->name() );
        sRibbonItemsNames.insert(
            PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Back ) );
        sRibbonItemsNames.insert(
            PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::ChinUp ) );
        sRibbonItemsNames.insert(
            PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Top ) );
        sRibbonItemsNames.insert(
            PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Right ) );
        sRibbonItemsNames.insert(
            PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Front ) );
        sRibbonItemsNames.insert(
            PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Left ) );
        sRibbonItemsNames.insert(
            PredefinedViewPresetMenuItem::sGetViewTypeName( PredefinedViewPresetMenuItem::Type::Bottom ) );
    }
    return sRibbonItemsNames;
}

void registerShortcutRibbonItem( const std::string& ribbonItemName )
{
    sRibbonItemsNames.insert( ribbonItemName );
}

void registerDefaultShortcutCommands()
{
    if ( sCommands.empty() )
    {
        sCommands = {
            { "SwitchToInitialStagePlayer", sSwitchToInitialStage },
            { "SwitchToFinalStagePlayer", sSwitchToFinalStage },
            { "SwitchToInitialStagePlayerAlternative", sSwitchToInitialStage },
            { "SwitchToFinalStagePlayerAlternative", sSwitchToFinalStage },
            { "SwitchToPreviousStagePlayer", sSwitchToPreviousStage },
            { "SwitchToNextStagePlayer", sSwitchToNextStage },
            { "TogglePlayPausePlayer",
              []()
              {
                  auto stagePlayerPlugin = StagePlayerPlugin::instance();
                  if ( stagePlayerPlugin && stagePlayerPlugin->isAvailable() )
                      stagePlayerPlugin->togglePlayPause();
              } },
            { "ShowIpContacts",
              []()
              {
                  auto ipPlugin = IPLabelsPlugin::instance();
                  if ( ipPlugin && ipPlugin->isAvailable() )
                      ipPlugin->action(); // switches on/off
              } },
            { "NextIpContactsMode", sNextIpContactsMode },
            { "ShowOcclusogram",
              []()
              {
                  auto occlusogramPlugin = OcclusogramCommonPlugin::instance();
                  if ( occlusogramPlugin && occlusogramPlugin->isAvailable() )
                      occlusogramPlugin->action(); // switches on/off
              } },
            { "ShowGhostTeeth",
              []()
              {
                  auto ghostTeethPlugin = GhostTeethPlugin::instance();
                  if ( ghostTeethPlugin && ghostTeethPlugin->isAvailable() )
                      ghostTeethPlugin->action(); // switches on/off
              } },
            { "ShowBiteJump",
              []()
              {
                  // Only shows and hides: a jump of its own is computed by Compute of the setup dialog
                  auto biteJumpPlugin = VirtualBitePlugin::instance();
                  if ( biteJumpPlugin && biteJumpPlugin->isAvailable() &&
                       VirtualBiteController::instance().isVirtualBiteComputed() )
                      biteJumpPlugin->action(); // switches on/off
              } },
            { "ShowCorrectedAttachments",
              []()
              {
                  auto attachmentsPlugin = PlaceAttachmentsPlugin::instance();
                  if ( attachmentsPlugin && attachmentsPlugin->isActive() )
                      attachmentsPlugin->toggleCorrectedAttachmentsPreview();
              } },
            { "MoveOnScreenLeftSlow",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::moveLeftOnScreen,
                          ExperimentalCompassPlugin::Speed::slow );
              } },
            { "MoveOnScreenUpSlow",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::moveUpOnScreen,
                          ExperimentalCompassPlugin::Speed::slow );
              } },
            { "MoveOnScreenRightSlow",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::moveRightOnScreen,
                          ExperimentalCompassPlugin::Speed::slow );
              } },
            { "MoveOnScreenDownSlow",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::moveDownOnScreen,
                          ExperimentalCompassPlugin::Speed::slow );
              } },

            { "MoveOnScreenLeft",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::moveLeftOnScreen,
                          ExperimentalCompassPlugin::Speed::regular );
              } },
            { "MoveOnScreenUp",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::moveUpOnScreen,
                          ExperimentalCompassPlugin::Speed::regular );
              } },
            { "MoveOnScreenRight",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::moveRightOnScreen,
                          ExperimentalCompassPlugin::Speed::regular );
              } },
            { "MoveOnScreenDown",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::moveDownOnScreen,
                          ExperimentalCompassPlugin::Speed::regular );
              } },
            { "MovePlusX",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::movePlusX,
                          ExperimentalCompassPlugin::Speed::regular );
              } },
            { "MovePlusXSlow",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::movePlusX, ExperimentalCompassPlugin::Speed::slow );
              } },
            { "MoveMinusX",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::moveMinusX,
                          ExperimentalCompassPlugin::Speed::regular );
              } },
            { "MoveMinusXSlow",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::moveMinusX,
                          ExperimentalCompassPlugin::Speed::slow );
              } },
            { "MovePlusY",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::movePlusY,
                          ExperimentalCompassPlugin::Speed::regular );
              } },
            { "MovePlusYSlow",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::movePlusY, ExperimentalCompassPlugin::Speed::slow );
              } },
            { "MoveMinusY",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::moveMinusY,
                          ExperimentalCompassPlugin::Speed::regular );
              } },
            { "MoveMinusYSlow",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::moveMinusY,
                          ExperimentalCompassPlugin::Speed::slow );
              } },
            { "MovePlusZ",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::movePlusZ,
                          ExperimentalCompassPlugin::Speed::regular );
              } },
            { "MovePlusZSlow",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::movePlusZ, ExperimentalCompassPlugin::Speed::slow );
              } },
            { "MoveMinusZ",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::moveMinusZ,
                          ExperimentalCompassPlugin::Speed::regular );
              } },
            { "MoveMinusZSlow",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::moveMinusZ,
                          ExperimentalCompassPlugin::Speed::slow );
              } },
            { "RotPlusX",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::rotPlusX,
                          ExperimentalCompassPlugin::Speed::regular );
              } },
            { "RotPlusXSlow",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::rotPlusX, ExperimentalCompassPlugin::Speed::slow );
              } },
            { "RotMinusX",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::rotMinusX,
                          ExperimentalCompassPlugin::Speed::regular );
              } },
            { "RotMinusXSlow",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::rotMinusX, ExperimentalCompassPlugin::Speed::slow );
              } },
            { "RotPlusY",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::rotPlusY,
                          ExperimentalCompassPlugin::Speed::regular );
              } },
            { "RotPlusYSlow",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::rotPlusY, ExperimentalCompassPlugin::Speed::slow );
              } },
            { "RotMinusY",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::rotMinusY,
                          ExperimentalCompassPlugin::Speed::regular );
              } },
            { "RotMinusYSlow",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::rotMinusY, ExperimentalCompassPlugin::Speed::slow );
              } },
            { "RotPlusZ",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::rotPlusZ,
                          ExperimentalCompassPlugin::Speed::regular );
              } },
            { "RotPlusZSlow",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::rotPlusZ, ExperimentalCompassPlugin::Speed::slow );
              } },
            { "RotMinusZ",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::rotMinusZ,
                          ExperimentalCompassPlugin::Speed::regular );
              } },
            { "RotMinusZSlow",
              []()
              {
                  if ( auto p = ExperimentalCompassPlugin::instance(); p && p->isAvailable() )
                      p->hotkeyAction(
                          ExperimentalCompassPlugin::HotkeyActions::rotMinusZ, ExperimentalCompassPlugin::Speed::slow );
              } },
        };

        // one press, one mode: in wasm repeat comes together with press and would skip a mode
        sNonRepeatableCommands.insert( "NextIpContactsMode" );

        registerShortcutCommand(
            "ToggleUpperJaw",
            []()
            {
                const bool currentViewport = MLHelpers::getConfig<
                    bool, "technical.Plugins.VisibilityWidget.manageVisibilityOnlyInCurrentViewport">();

                MR::ViewportMask viewportMask =
                    currentViewport ? MR::getViewerInstance().viewport().id : MR::ViewportMask::all();

                const bool isJawVisible =
                    Visibility::isJawVisible( DataModel::getActiveJawPair(), JawType::Upper, viewportMask );

                Visibility::setJawVisible( !isJawVisible, DataModel::getActiveJawPair(), JawType::Upper, viewportMask );
            } );

        registerShortcutCommand(
            "ToggleLowerJaw",
            []()
            {
                const bool currentViewport = MLHelpers::getConfig<
                    bool, "technical.Plugins.VisibilityWidget.manageVisibilityOnlyInCurrentViewport">();

                MR::ViewportMask viewportMask =
                    currentViewport ? MR::getViewerInstance().viewport().id : MR::ViewportMask::all();

                const bool isJawVisible =
                    Visibility::isJawVisible( DataModel::getActiveJawPair(), JawType::Lower, viewportMask );

                Visibility::setJawVisible( !isJawVisible, DataModel::getActiveJawPair(), JawType::Lower, viewportMask );
            } );

        static const auto toggleJawVisibility = []()
        {
            const bool currentViewport = MLHelpers::getConfig<
                bool, "technical.Plugins.VisibilityWidget.manageVisibilityOnlyInCurrentViewport">();

            MR::ViewportMask viewportMask =
                currentViewport ? MR::getViewerInstance().viewport().id : MR::ViewportMask::all();

            const bool isUpperJawVisible =
                Visibility::isJawVisible( DataModel::getActiveJawPair(), JawType::Upper, viewportMask );
            const bool isLowerJawVisible =
                Visibility::isJawVisible( DataModel::getActiveJawPair(), JawType::Lower, viewportMask );
            if ( isUpperJawVisible && isLowerJawVisible )
                Visibility::setJawVisible( false, DataModel::getActiveJawPair(), JawType::Upper, viewportMask );
            else if ( !isUpperJawVisible && !isLowerJawVisible )
            {
                // try turn on lower jaw
                Visibility::setJawVisible( true, DataModel::getActiveJawPair(), JawType::Lower, viewportMask );
                // if lower jaw not exists try turn on upper jaw
                if ( !Visibility::isJawVisible( DataModel::getActiveJawPair(), JawType::Lower, viewportMask ) )
                    Visibility::setJawVisible( true, DataModel::getActiveJawPair(), JawType::Upper, viewportMask );
            }
            else
            {
                Visibility::setJawVisible(
                    !isUpperJawVisible, DataModel::getActiveJawPair(), JawType::Upper, viewportMask );
                Visibility::setJawVisible(
                    !isLowerJawVisible, DataModel::getActiveJawPair(), JawType::Lower, viewportMask );
            }
        };
        registerShortcutCommand( "ToggleJawVisibility", toggleJawVisibility );

        registerShortcutCommand( "ToggleJawVisibilityAlternative", toggleJawVisibility );

        registerShortcutCommand(
            "ShowBothJaws",
            []()
            {
                const bool currentViewport = MLHelpers::getConfig<
                    bool, "technical.Plugins.VisibilityWidget.manageVisibilityOnlyInCurrentViewport">();

                MR::ViewportMask viewportMask =
                    currentViewport ? MR::getViewerInstance().viewport().id : MR::ViewportMask::all();

                Visibility::setJawsVisible( true, DataModel::getActiveJawPair(), viewportMask );
            } );

        registerShortcutCommand(
            "ToggleTransparencyControls", []() { VisibilityWidget::toggleOpacityControlVisible(); } );

        registerShortcutCommand(
            "ToggleMeasureChainMode",
            []()
            {
                if ( auto p = MeasureFeatureDistancePlugin::instance(); p && p->isActive() )
                    p->toggleChainMode();
            } );

        registerShortcutCommand(
            "ClearMeasurePoints",
            []()
            {
                if ( auto p = MeasureFeatureDistancePlugin::instance(); p && p->isActive() )
                    p->clearPoints();
            } );

        registerShortcutCommand(
            "MovementTableAxes",
            []()
            {
                // only while the switcher of the table is on screen: flipped unseen, it shows up later, unasked
                if ( auto* table = TeethMovementTableWidget::instance(); table && table->canSwitchAxes() )
                    table->setClinicalAxes( !table->clinicalAxes() );
            } );

        registerShortcutCommand(
            "SetToothAxesOriginCenter",
            []() { ViewerSettings::setToothAxesOrigin( TeethTransforms::ToothMovementBasisOrigin::Center ); } );

        registerShortcutCommand(
            "SetToothAxesOriginCrown",
            []() { ViewerSettings::setToothAxesOrigin( TeethTransforms::ToothMovementBasisOrigin::Crown ); } );

        registerShortcutCommand(
            "SetToothAxesOriginRoot",
            []() { ViewerSettings::setToothAxesOrigin( TeethTransforms::ToothMovementBasisOrigin::Root ); } );

        registerShortcutCommand(
            "SetToothAxesOriginMesial",
            []() { ViewerSettings::setToothAxesOrigin( TeethTransforms::ToothMovementBasisOrigin::Mesial ); } );

        registerShortcutCommand(
            "SetToothAxesOriginDistal",
            []() { ViewerSettings::setToothAxesOrigin( TeethTransforms::ToothMovementBasisOrigin::Distal ); } );

        // Anatomical Basis plugin lives in a layer above this one, so it is reached as its ribbon item
        registerShortcutCommand(
            "ShowAnatomicalBasis",
            []()
            {
                auto basisPlugin = PluginsManager::getPluginByName( "Anatomical Basis" );
                if ( basisPlugin && basisPlugin->isActive() )
                    basisPlugin->action(); // switches off
                else
                    PluginsManager::activatePlugin( basisPlugin );
            } );

        static std::vector<std::string> ribbonItemsAlternative = { "Redo",   "Front", "Back",  "Top",
                                                                   "Bottom", "Left",  "Right", "ChinUp" };
        for ( const auto& itemName : ribbonItemsAlternative )
        {
            auto item = MR::RibbonSchemaHolder::schema().items.find( itemName );
            if ( item != MR::RibbonSchemaHolder::schema().items.end() )
            {
                registerShortcutCommand(
                    itemName + "Alternative",
                    [itemName]()
                    {
                        const auto item = MR::RibbonSchemaHolder::schema().items.find( itemName );
                        if ( ( item != MR::RibbonSchemaHolder::schema().items.end() ) && ( item->second.item ) &&
                             ( item->second.item->isAvailable( {} ).empty() ) )
                            item->second.item->action();
                    } );
            }
        }
    }
}

void registerShortcutCommand( const std::string& name, std::function<void()> command )
{
    sCommands[name] = std::move( command );
}

void addUserShortcut( const std::string& name, const std::shared_ptr<Shortcuts::ShortcutManager>& shortcutManager )
{
    const auto& it = sCommands.find( name );
    if ( it == sCommands.end() )
    {
        const std::string error = fmt::format( "Command for {} shortcut not found", name );
        MLHelpers::fatalError( error );
    }
    const auto shortcut = getShortcutByName( name );
    Shortcuts::ShortcutManager::ShortcutCommand command{
        shortcut.category, shortcut.userName.value_or( name ), it->second, shortcut.pluginName };
    command.order = shortcut.order.value_or( 0 );
    command.repeatable = !sNonRepeatableCommands.contains( name );
    shortcutManager->setShortcut( { shortcut.key, (int)shortcut.modifier }, command );
}

std::vector<std::string> getUserShortcutNames()
{
    std::vector<std::string> names;
    for ( const auto& command : sCommands )
        names.push_back( command.first );
    return names;
}
