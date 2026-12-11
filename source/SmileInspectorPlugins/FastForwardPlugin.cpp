#include "FastForwardPlugin.h"

#include "PluginsManager.h"

#include "SmileInspectorCommonPlugins/ActiveJaw.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "Utils/MainLoopKeepAwake.h"

#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRRibbonMenu.h"

#include <atomic>

const auto MULTITHREAD_WAIT_DURATION = std::chrono::milliseconds( 100 );
const auto MAX_THREAD_WORK_LAUNCH_WAIT_TIME = std::chrono::seconds( 10 );
// a guard against a step that never ends: Matching in a hidden tab beside other busy ones takes ten minutes
const auto MAX_THREAD_WORK_PROGRESS_WAIT_TIME = std::chrono::minutes( 30 );
const int MAX_WORKS_PER_PLUGIN = 5;

namespace
{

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

void FastForwardPlugin::setStopAfterWorkflow( const std::optional<WorkflowType> stopAfter )
{
    stopAfterWorkflow_ = stopAfter;
}

void FastForwardPlugin::setCloseDialogWhenFinished( const bool close )
{
    closeDialogWhenFinished_ = close;
}

void FastForwardPlugin::setOnFinished( std::function<void( const FastForwardResult& )> onFinished )
{
    onFinished_ = std::move( onFinished );
}

bool FastForwardPlugin::action()
{
    stopThread_.store( true, std::memory_order_relaxed );
    thread_.wait();

    stopThread_.store( false, std::memory_order_relaxed );
    inProgress_.store( true );

    // The pair the run works on, taken once: the whole run speaks of it, whatever becomes active meanwhile
    const auto jawPair = DataModel::getActiveJawPair();
    // every step goes through the main loop, which a hidden tab would put to sleep; taken here, on the main thread,
    // to be held before this frame's sleep, and kept until onFinished runs
    auto keepAwake = std::make_shared<Utils::MainLoopKeepAwake>();

    thread_.run(
        [this, jawPair, keepAwake = std::move( keepAwake )]
        {
            const auto onFinished = onFinished_; // copy: invoked (marshaled to main thread) when the worker exits
            FastForwardResult result;
            MR::StateBasePlugin* lastBasePlugin = nullptr;
            MR_FINALLY
            {
                inProgress_.store( false, std::memory_order_relaxed );
                Logs::info( "Fast Forward completed" );
                // Asked by caller with no screen, who goes on by steps with no dialog: dialog this run drove is
                // closed before caller hears of its end, as next dialog would close it in window
                MR::StateBasePlugin* const toClose = closeDialogWhenFinished_ ? lastBasePlugin : nullptr;
                if ( onFinished || toClose )
                    MR::CommandLoop::appendCommand(
                        [onFinished, result, keepAwake, toClose]() mutable
                        {
                            if ( toClose && toClose->isActive() && !toClose->enable( false ) && result.error.empty() )
                                result.error = fmt::format(
                                    "Fast Forward could not close plugin after its work; plugin: {}", toClose->name() );
                            if ( onFinished )
                                onFinished( result );
                        },
                        MR::CommandLoop::StartPosition::AfterWindowAppear );
            };
            // Said once: in the log and in what the run reports
            const auto fail = [&result]( std::string message )
            {
                Logs::error( "{}", message );
                result.error = std::move( message );
            };

            std::shared_ptr<std::mutex> mtx = std::make_shared<std::mutex>();
            std::shared_ptr<std::condition_variable> cv = std::make_shared<std::condition_variable>();
            std::shared_ptr<bool> action_completed = std::make_shared<bool>( false );

            // stop-after limit: treat stages past the target as no work.
            auto getNextReady = [this, &jawPair]() -> SmileBasePlugin*
            {
                auto* p = sGetNextFastForwardReadyPlugin( jawPair );
                return p && stopAfterWorkflow_ &&
                        Workflow::isStepPast( jawPair, p->getWorkflowType(), *stopAfterWorkflow_ )
                    ? nullptr
                    : p;
            };
            auto basePlugin = getNextReady();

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
                result.lastStep = basePlugin->getWorkflowType();

                // Get next plugin

                lastBasePlugin = basePlugin;
                basePlugin = getNextReady();
                workNumber = ( lastBasePlugin == basePlugin ) ? workNumber + 1 : 0;
            }
            // Stopped from outside - a new run or the plugin going away - is not a run gone to its end
            if ( stopThread_.load( std::memory_order_relaxed ) )
            {
                fail( "Fast Forward was stopped before its end" );
                return;
            }
            // A run that went to its end lands in the step the product lists last; headless stop-after runs
            // open nothing, and every failure or cancel above has returned already
            if ( !stopAfterWorkflow_ )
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
    auto basePlugin = sGetNextFastForwardReadyPlugin( DataModel::getActiveJawPair() );
    isAvailableCheck_ = false;
    if ( basePlugin == nullptr )
    {
        dynamicTooltip_ = _tr( "Run workflow automatically" );
        return _tr( "No suitable plugin to run" );
    }
    dynamicTooltip_ = fmt::format( f_tr( "Run workflow automatically from {}" ), basePlugin->name() );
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
