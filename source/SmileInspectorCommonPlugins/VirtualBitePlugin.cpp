#include "VirtualBitePlugin.h"

#include "BiteJumpSetupPlugin.h"
#include "MechanicalArticulator/VirtualBiteController.h"
#include "PluginsManager.h"

#include "SmileInspectorBasicUtils/PlatformUI.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRCommandLoop.h"

namespace
{

VirtualBitePlugin* sInstance{ nullptr };

} // namespace

VirtualBitePlugin::VirtualBitePlugin() : PluginParent( "Virtual Bite Jump" )
{
    sInstance = this;
    dataConnectionPersistent_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            // Jump is turned by the setup dialog and by the player as well, and the button follows it.
            // Deferred: the signal comes from the middle of our own enable, which has not finished yet
            if ( event.type() == Event::Type::VirtualBiteJumpOnOff )
            {
                MR::CommandLoop::appendCommand(
                    [this]()
                    {
                        const bool shown = VirtualBiteController::instance().isVirtualBiteOn();
                        if ( shown == isActive() )
                            return;
                        if ( shown )
                            PluginsManager::activatePlugin( this );
                        else
                            enable( false );
                    } );
                return;
            }

            if ( event.type() != Event::Type::CaseOpened && event.type() != Event::Type::JawPairChanged )
                return;

            auto& controller = VirtualBiteController::instance();
            controller.applyOnCaseOpen();
            // The switch follows the jump: read before disabling, which hides it
            const bool shown = controller.isVirtualBiteOn();
            enable( false );
            if ( shown )
                PluginsManager::activatePlugin( VirtualBitePlugin::instance() );
        } );
}

VirtualBitePlugin::~VirtualBitePlugin()
{
    dataConnectionPersistent_.disconnect();
    sInstance = {};
}

VirtualBitePlugin* VirtualBitePlugin::instance()
{
    return sInstance;
}

bool VirtualBitePlugin::onSmilePluginEnable_()
{
    SET_BUSY_BLOCK;
    auto& controller = VirtualBiteController::instance();
    // Turned on with no jump, it computes one in the mode of config; in AfterFinal the shown jump takes
    // the bite jump stage after final
    if ( !controller.isVirtualBiteComputed() )
    {
        MR::AppendHistory<VirtualBiteChanged>( _t( "Compute bite jump" ), DataModel::getActiveJawPair() );
        controller.calcVirtualBite();
    }
    controller.showVirtualBite( true );
    return true;
}

bool VirtualBitePlugin::onSmilePluginDisable_()
{
    VirtualBiteController::instance().showVirtualBite( false );
    // Setup button goes with the hidden jump, so its dialog does not stay tuning what nobody sees
    if ( const auto setup = BiteJumpSetupPlugin::instance(); setup && setup->isActive() )
        setup->enable( false );
    return true;
}

std::string VirtualBitePlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable.error();

    if ( const auto checkJawPairsExist = DataModel::checkJawPairsExists(); !checkJawPairsExist )
        return checkJawPairsExist.error();

    const auto& jawPair = DataModel::getActiveJawPair();

    if ( jawPair->getCaseType() == Utils::CaseType::Retainer || jawPair->getCaseType() == Utils::CaseType::Veneer )
        return "Not available for current case type";

    if ( const auto checkUpperJawExists = DataModel::checkJawExists( jawPair, JawType::Upper ); !checkUpperJawExists )
        return checkUpperJawExists.error();
    if ( const auto checkLowerJawExists = DataModel::checkJawExists( jawPair, JawType::Lower ); !checkLowerJawExists )
        return checkLowerJawExists.error();
    if ( const auto checkTeethExist = DataModel::checkBothJawsTeethExist( jawPair ); !checkTeethExist )
        return checkTeethExist.error();

    // Nothing to show, and nothing here computes one: the viewer has no setup dialog (SI-3479)
    if ( !BiteJumpSetupPlugin::instance() && !DataModel::hasVirtualBiteShift( jawPair ) )
        return s_tr( "Virtual Bite Jump was not pre-computed" );

    return "";
}

MR_REGISTER_RIBBON_ITEM( VirtualBitePlugin )
