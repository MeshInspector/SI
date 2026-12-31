#include "FastForwardPlugin.h"

#include "PluginsManager.h"

#include "SmileInspectorCommonPlugins/ActiveJaw.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/RibbonUtils.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"
#include "SmileInspectorCommonPlugins/ViewerSettingsPlugin.h"

#include "DataModelUtils/CaseManagementCreateCase.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/Workflow/WorkflowAvailability.h"

#include "Utils/MainLoopKeepAwake.h"

#include "MRMesh/MRConfig.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRRibbonMenu.h"

#include <json/value.h>
#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <atomic>

const auto MULTITHREAD_WAIT_DURATION = std::chrono::milliseconds( 100 );
const auto MAX_THREAD_WORK_LAUNCH_WAIT_TIME = std::chrono::seconds( 10 );
// a guard against a step that never ends: Matching in a hidden tab beside other busy ones takes ten minutes
const auto MAX_THREAD_WORK_PROGRESS_WAIT_TIME = std::chrono::minutes( 30 );
const int MAX_WORKS_PER_PLUGIN = 5;

namespace
{

constexpr const char* STEPS_CONFIG_KEY = "Personal.AutoPrepSteps";

FastForwardPlugin* fastForwardPlugin{ nullptr };

// The step Fast Forward would take next: the first of the path with work it may do on its own. A step it
// may not run is walked past rather than stopping the run, as it was before the keys were split out
SmileBasePlugin* sGetNextFastForwardReadyPlugin( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !jawPair )
        return nullptr;

    const auto step = Workflow::findFirstStepForFastForward( jawPair->getCaseType(), jawPair );
    return step ? PluginsManager::getWorkflowPlugin( step->getWorkflowType() ) : nullptr;
}

// A choice outlives the step that made it - ActiveJaw::pluginDisabled never gives Both back - so every
// step names its jaws. Both waits until the step before it has let go of the single jaw it narrowed to
void sChooseJawForWork( const SmileBasePlugin* const basePlugin )
{
    if ( !basePlugin )
        return;

    // Segmentation takes the jaws one at a time and moves itself on to the next, so it is told the first
    // one only as it is entered: the lower, the jaw articulation keeps still and the axes are read from
    if ( basePlugin->getWorkflowType() == WorkflowType::Segmentation )
    {
        if ( !basePlugin->isActive() )
            ActiveJaw::set( ActiveJaw::Choice::Lower );
    }
    else if ( ActiveJaw::bothAllowed() )
    {
        ActiveJaw::set( ActiveJaw::Choice::Both );
    }
}

// Hands the stage to the main thread and waits until it has taken the work up
bool sStartNextPluginWork(
    SmileBasePlugin* const basePlugin, const std::shared_ptr<std::mutex> mtx,
    const std::shared_ptr<std::condition_variable> cv, const std::shared_ptr<bool> action_completed )
{
    std::unique_lock runLock( *mtx );
    *action_completed = false;

    MR::CommandLoop::appendCommand(
        [mtx, cv, action_completed, basePlugin]()
        {
            sChooseJawForWork( basePlugin );
            PluginsManager::runWork( basePlugin );
            {
                std::lock_guard<std::mutex> lock( *mtx );
                *action_completed = true;
            }
            cv->notify_one();
        },
        MR::CommandLoop::StartPosition::BeforeWindowAppear );

    Logs::info( "Fast Forward waiting when plugin start working; plugin: {}", basePlugin->name() );

    bool started =
        cv->wait_for( runLock, MAX_THREAD_WORK_LAUNCH_WAIT_TIME, [action_completed]() { return *action_completed; } );

    return started;
}

// The step the product lists last is where a run ends: opened whether it has work or not, as long as it is
// available - what the run left undone keeps it shut. Asked and opened on the main thread, and only while
// the run's pair is still the active one: a case changed meanwhile has no landing of this run
void sOpenLanding( const std::shared_ptr<DataModel::JawPair> jawPair )
{
    MR::CommandLoop::appendCommand(
        [jawPair]
        {
            if ( !jawPair || jawPair != DataModel::getActiveJawPair() )
            {
                Logs::info( "Fast Forward lands nowhere: the jaw pair of the run is no longer active" );
                return;
            }
            auto* plugin =
                PluginsManager::getWorkflowPlugin( Workflow::getFastForwardLanding( jawPair->getCaseType(), jawPair ) );
            if ( plugin && !plugin->isActive() && plugin->isAvailable() )
            {
                Logs::info( "Fast Forward ends in plugin: {}", plugin->name() );
                PluginsManager::activatePlugin( plugin );
            }
        } );
}

void sStoreSteps( const Workflow::FastForwardChoice& choice )
{
    Workflow::setFastForwardChoice( choice );
    auto& config = MR::Config::instance();
    config.setJsonValue( STEPS_CONFIG_KEY, Workflow::serializeFastForwardChoice( choice ) );
    config.writeToFile();
}

// Line of tooltip with steps of case user switched off; empty when none is
std::string sSwitchedOffNote( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !jawPair )
        return {};
    const auto inRun = Workflow::getFastForwardSteps( jawPair->getCaseType() );
    std::string captions;
    for ( const auto step : Workflow::getFastForwardChangedSteps( jawPair->getCaseType(), jawPair ) )
    {
        if ( std::ranges::find( inRun, step ) == inRun.end() )
            captions += ( captions.empty() ? "" : ", " ) +
                HelpersUI::getPluginRibbonName( PluginsManager::getWorkflowPlugin( step ) );
    }
    return captions.empty() ? std::string{} : "\n" + fmt::format( f_tr( "Switched off: {}" ), captions );
}

// Steps of Auto Prep for type of open case, or of application while none is open, switched by user over configuration
class AutoPrepSettings : public ViewerSettingsPlugin::ExternalSettings
{
public:
    virtual const std::string& getName() const override
    {
        static const std::string name = _t( "Auto Prep" );
        return name;
    }

    virtual void draw() override
    {
        const auto jawPair = DataModel::checkCaseOpened() ? DataModel::getActiveJawPair() : nullptr;
        const auto caseType = jawPair ? jawPair->getCaseType() : CaseManagement::productCaseType( std::nullopt );
        const auto note = fmt::format(
            f_tr( "Steps Auto Prep runs in cases of type {}. A step switched off is left for manual work" ),
            Utils::getStringByCaseType( caseType ) );
        ImGui::TextWrapped( "%s", note.c_str() );
        const std::string busyReason = isFastForwardInProgress() ? s_tr( "Running in progress" ) : std::string{};
        const auto inRun = Workflow::getFastForwardSteps( caseType );
        for ( const auto step : Workflow::getFastForwardOptions( caseType, jawPair ) )
            drawStep_( caseType, step, std::ranges::find( inRun, step ) != inRun.end(), busyReason );
        drawReset_( caseType, !Workflow::getFastForwardChangedSteps( caseType, jawPair ).empty(), busyReason );
    }

    virtual void reset() override { sStoreSteps( {} ); }
private:
    void drawStep_(
        const Utils::CaseType caseType, const WorkflowType step, const bool inRun, const std::string& busyReason )
    {
        std::string disableReason = busyReason;
        if ( const auto permission = Workflow::checkStepPermission( step ); disableReason.empty() && !permission )
            disableReason = permission.error();

        bool checked = inRun;
        ImGui::BeginDisabled( !disableReason.empty() );
        const auto label = fmt::format(
            "{}##AutoPrep{}", HelpersUI::getPluginRibbonName( PluginsManager::getWorkflowPlugin( step ) ),
            magic_enum::enum_name( step ) );
        const bool changed = SI::UI::checkbox( label.c_str(), &checked );
        ImGui::EndDisabled();
        if ( !disableReason.empty() )
            ImGuiHelpers::setDisabledTooltipIfHovered( disableReason.c_str() );
        if ( !changed )
            return;

        Logs::info(
            "Auto Prep of {}: step {} is switched {}", magic_enum::enum_name( caseType ), magic_enum::enum_name( step ),
            checked ? "on" : "off" );
        Workflow::chooseFastForwardStep( caseType, step, checked );
        sStoreSteps( Workflow::getFastForwardChoice() );
    }

    void drawReset_( const Utils::CaseType caseType, const bool changedByUser, const std::string& busyReason )
    {
        std::string disableReason = busyReason;
        if ( disableReason.empty() && !changedByUser )
            disableReason = s_tr( "The steps are as the configuration says" );
        const auto label = s_tr( "Reset to Config" ) + "##AutoPrep";
        if ( !SI::UI::button(
                 SI::UI::ButtonType::Secondary, label.c_str(), { 0.0f, 32.0f * MR::UI::scale() },
                 _tr( "Put the steps back to what the configuration says" ),
                 disableReason.empty() ? nullptr : disableReason.c_str() ) )
            return;

        Logs::info( "Auto Prep of {}: steps are reset to configuration", magic_enum::enum_name( caseType ) );
        auto choice = Workflow::getFastForwardChoice();
        choice.erase( caseType );
        sStoreSteps( choice );
    }
};

} // namespace

FastForwardPlugin::FastForwardPlugin() : RibbonMenuItem( "Fast Forward" )
{
    assert( fastForwardPlugin == nullptr );
    fastForwardPlugin = this;
}

FastForwardPlugin::~FastForwardPlugin() noexcept
{
    stopThread_.store( true, std::memory_order_relaxed );
    thread_.wait();
    fastForwardPlugin = nullptr;
}

FastForwardPlugin* FastForwardPlugin::instance()
{
    return fastForwardPlugin;
}

bool isFastForwardInProgress()
{
    const auto fastForward = FastForwardPlugin::instance();
    return fastForward && fastForward->isInProgress();
}

void addAutoPrepSettings()
{
    Workflow::setFastForwardChoice(
        Workflow::parseFastForwardChoice( MR::Config::instance().getJsonValue( STEPS_CONFIG_KEY ) ) );
    if ( auto* settings = ViewerSettingsPlugin::instance() )
        settings->addClinicalTab( std::make_shared<AutoPrepSettings>() );
}

bool FastForwardPlugin::action()
{
    stopThread_.store( true, std::memory_order_relaxed );
    thread_.wait();

    stopThread_.store( false, std::memory_order_relaxed );
    inProgress_.store( true );

    // The pair the run works on, taken once: the whole run speaks of it, whatever becomes active meanwhile
    const auto jawPair = DataModel::getActiveJawPair();
    if ( jawPair )
    {
        const auto inRun = Workflow::getFastForwardSteps( jawPair->getCaseType() );
        for ( const auto step : Workflow::getFastForwardChangedSteps( jawPair->getCaseType(), jawPair ) )
            Logs::info(
                "Fast Forward: user switched {} step {}",
                std::ranges::find( inRun, step ) != inRun.end() ? "on" : "off", magic_enum::enum_name( step ) );
    }
    // every step goes through the main loop, which a hidden tab would put to sleep; taken here, on the main thread,
    // to be held before this frame's sleep, and kept until run ends
    auto keepAwake = std::make_shared<Utils::MainLoopKeepAwake>();

    thread_.run(
        [this, jawPair, keepAwake = std::move( keepAwake )]
        {
            MR::StateBasePlugin* lastBasePlugin = nullptr;
            MR_FINALLY
            {
                inProgress_.store( false, std::memory_order_relaxed );
                Logs::info( "Fast Forward completed" );
            };
            const auto fail = []( const std::string& message )
            {
                Logs::error( "{}", message );
            };

            std::shared_ptr<std::mutex> mtx = std::make_shared<std::mutex>();
            std::shared_ptr<std::condition_variable> cv = std::make_shared<std::condition_variable>();
            std::shared_ptr<bool> action_completed = std::make_shared<bool>( false );

            auto basePlugin = sGetNextFastForwardReadyPlugin( jawPair );

            int workNumber = 0;

            while ( basePlugin != nullptr && !stopThread_.load( std::memory_order_relaxed ) )
            {
                if ( workNumber >= MAX_WORKS_PER_PLUGIN )
                {
                    fail(
                        fmt::format(
                            "Failed to complete Fast Forward action because plugin needs too much number of works {}; plugin: {}",
                            MAX_WORKS_PER_PLUGIN, basePlugin->name() ) );
                    return;
                }

                // run next work
                sStartNextPluginWork( basePlugin, mtx, cv, action_completed );

                if ( !( *action_completed ) )
                {
                    fail(
                        fmt::format(
                            "Failed to complete Fast Forward action because next plugin work wasn't started in {} s; plugin: {}",
                            MAX_THREAD_WORK_LAUNCH_WAIT_TIME.count(), basePlugin->name() ) );
                    return;
                }

                Logs::info( "Fast Forward plugin work started; plugin: {}", basePlugin->name() );

                // Wait while work in progress

                auto workflowPlugin = dynamic_cast<Workflow::WorkflowStateWithProgress*>( basePlugin );
                // a gap between polls counts as a second at most: a laptop's sleep is not the step's time
                std::chrono::steady_clock::duration waited{};
                auto lastPoll = std::chrono::steady_clock::now();
                bool timedOut = false;
                while ( workflowPlugin->isInProgress() && !stopThread_.load( std::memory_order_relaxed ) )
                {
                    if ( waited >= MAX_THREAD_WORK_PROGRESS_WAIT_TIME )
                    {
                        timedOut = true;
                        break;
                    }
                    std::this_thread::sleep_for( MULTITHREAD_WAIT_DURATION );
                    const auto now = std::chrono::steady_clock::now();
                    waited +=
                        std::min<std::chrono::steady_clock::duration>( now - lastPoll, std::chrono::seconds( 1 ) );
                    lastPoll = now;
                }

                if ( basePlugin->isCanceled() )
                {
                    fail( fmt::format( "Fast Forward plugin work was canceled; plugin: {}", basePlugin->name() ) );
                    return;
                }

                // The step says its automatic part gave up: stop here rather than ask it the same thing again
                if ( const auto failReason = workflowPlugin->failReason(); !failReason.empty() )
                {
                    fail(
                        fmt::format(
                            "Failed to complete Fast Forward action because plugin work failed; plugin: {}, reason: {}",
                            basePlugin->name(), failReason ) );
                    return;
                }

                if ( timedOut )
                {
                    fail(
                        fmt::format(
                            "Failed to complete Fast Forward action because plugin work wasn't finished in {} min; plugin: {}",
                            MAX_THREAD_WORK_PROGRESS_WAIT_TIME.count(), basePlugin->name() ) );
                    return;
                }

                Logs::info( "Fast Forward plugin work finished; plugin: {}", basePlugin->name() );

                // Get next plugin

                lastBasePlugin = basePlugin;
                // step works in pieces, jaw by jaw: it is finished before next one is looked for
                const auto step = Workflow::getStep( basePlugin->getWorkflowType() );
                if ( !step || !step->hasWork( jawPair ).hasWork )
                    basePlugin = sGetNextFastForwardReadyPlugin( jawPair );
                workNumber = ( lastBasePlugin == basePlugin ) ? workNumber + 1 : 0;
            }
            // Stopped from outside - a new run or the plugin going away - is not a run gone to its end
            if ( stopThread_.load( std::memory_order_relaxed ) )
            {
                fail( "Fast Forward was stopped before its end" );
                return;
            }
            // run that went to its end lands in step product lists last; every failure or cancel above has returned
            sOpenLanding( jawPair );
        } );
    return true;
}

std::string FastForwardPlugin::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    if ( inProgress_.load() )
        return _tr( "Running in progress" );
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable.error();
    isAvailableCheck_ = true;
    const auto jawPair = DataModel::getActiveJawPair();
    auto basePlugin = sGetNextFastForwardReadyPlugin( jawPair );
    isAvailableCheck_ = false;
    const auto switchedOff = sSwitchedOffNote( jawPair );
    if ( basePlugin == nullptr )
    {
        dynamicTooltip_ = s_tr( "Run workflow automatically" ) + switchedOff;
        return _tr( "No suitable plugin to run" );
    }
    dynamicTooltip_ = fmt::format( f_tr( "Run workflow automatically from {}" ), basePlugin->name() ) + switchedOff;
    return "";
}

bool FastForwardPlugin::blocking() const
{
    return false;
}

std::string FastForwardPlugin::getDynamicTooltip() const
{
    return dynamicTooltip_;
}

MR_REGISTER_RIBBON_ITEM( FastForwardPlugin )
