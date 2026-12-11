#include "WorkflowPlugin.h"

#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/RibbonUtils.h"
#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/Workflow/WorkflowState.h"

#include "MRViewer/MRRibbonMenu.h"

#include "GLFW/glfw3.h"

namespace
{

WorkflowPlugin* sInstance{ nullptr };

SmileBasePlugin* sGetWorkflowActivePlugin(
    const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    for ( const auto workflowType : Workflow::getWorkflowPath( caseType, jawPair ) )
    {
        if ( const auto plugin = PluginsManager::getWorkflowPlugin( workflowType ) )
        {
            if ( plugin->isActive() )
                return plugin;
        }
    }
    // off the path the real gingiva is still built by hand, and Next builds it before going on rather than dropping it
    if ( const auto plugin = PluginsManager::getWorkflowPlugin( WorkflowType::RealGingiva );
         plugin && plugin->isActive() )
        return plugin;
    return nullptr;
}

SmileBasePlugin* sGetNextStepPlugin(
    const Utils::CaseType caseType, const WorkflowType workflowType,
    const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    auto workflowTypeNext = workflowType;
    while ( workflowTypeNext != WorkflowType::None )
    {
        workflowTypeNext = Workflow::getNextStep( caseType, workflowTypeNext, jawPair );
        if ( const auto plugin = PluginsManager::getWorkflowPlugin( workflowTypeNext ) )
            return plugin;
    }
    return nullptr;
}

SmileBasePlugin* sGetWorkflowFirstPluginReadyToWork(
    const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    for ( const auto workflowType : Workflow::getWorkflowPath( caseType, jawPair ) )
    {
        if ( const auto plugin = PluginsManager::getWorkflowPlugin( workflowType ) )
        {
            // if plugin is not available then button next will be locked
            // user should resolve conflict in previous workflow plugins
            // when this error spawn we need to check and resolve incorrect workflow
            if ( !plugin->isAvailable() )
                return plugin;

            if ( !plugin->hasWork( jawPair ).hasWork ) // check if plugin has tasks for processing
            {
                continue;
            }
            return plugin;
        }
    }
    return nullptr;
}

} // namespace

WorkflowPlugin::WorkflowPlugin() : RibbonMenuItem( "Next" )
{
    sInstance = this;
}

WorkflowPlugin::~WorkflowPlugin()
{
    sInstance = nullptr;
}

WorkflowPlugin* WorkflowPlugin::instance()
{
    return sInstance;
}

std::string WorkflowPlugin::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable.error();

    const auto& jawPair = DataModel::getActiveJawPair();
    const auto caseType = jawPair->getCaseType();

    dynamicTooltip_ = {};
    SmileBasePlugin* workflowNextPlugin = nullptr;
    if ( const auto workflowActivePlugin = sGetWorkflowActivePlugin( caseType, jawPair ) )
    {
        const auto work = workflowActivePlugin->hasWork( jawPair );
        if ( work.hasWork )
        {
            const std::string pluginName = HelpersUI::getPluginRibbonName( workflowActivePlugin );
            if ( work.callback )
            {
                dynamicTooltip_ =
                    fmt::format( f_tr( "{} ready for action. {}" ), pluginName, work.callbackDefinition.c_str() );
                return {};
            }
            return fmt::format( f_tr( "{} is processing. {}" ), pluginName, work.workDefinition.c_str() );
        }
        workflowNextPlugin = sGetNextStepPlugin( caseType, workflowActivePlugin->getWorkflowType(), jawPair );
    }
    if ( !workflowNextPlugin )
    {
        workflowNextPlugin = sGetWorkflowFirstPluginReadyToWork( caseType, jawPair );
        if ( !workflowNextPlugin )
        {
            return s_tr( "There are no tasks to process. Workflow has been completed." );
        }
    }
    const std::string pluginName = HelpersUI::getPluginRibbonName( workflowNextPlugin );
    if ( !workflowNextPlugin->isAvailable() )
    {
        return fmt::format(
            f_tr( "'{}' is not available, reason: {}" ), pluginName, workflowNextPlugin->disableReason() );
    }

    dynamicTooltip_ = fmt::format( f_tr( "{} ready for processing" ), pluginName );
    return {};
}

bool WorkflowPlugin::action()
{
    if ( !isAvailable( {} ).empty() )
        return false;

    const auto& jawPair = DataModel::getActiveJawPair();
    const auto caseType = jawPair->getCaseType();
    SmileBasePlugin* workflowNextPlugin = nullptr;
    if ( const auto workflowActivePlugin = sGetWorkflowActivePlugin( caseType, jawPair ) )
    {
        const auto work = workflowActivePlugin->hasWork( jawPair );
        if ( work.hasWork )
        {
            if ( work.callback )
            {
                work.callback();

                // by default if current plugin has no work after callback finished we should go to next workflow plugin
                // immediately,
                // if stayInPluginAfterWorkFinished is true we will stay in plugin even if plugin has no work
                if ( work.stayInPluginAfterWorkFinished )
                    return true;

                // check if next work exists inside plugin
                if ( workflowActivePlugin->hasWork( jawPair ) )
                    return true;
            }
            else
                return false;
        }
        workflowNextPlugin = sGetNextStepPlugin( caseType, workflowActivePlugin->getWorkflowType(), jawPair );
    }
    if ( !workflowNextPlugin )
    {
        workflowNextPlugin = sGetWorkflowFirstPluginReadyToWork( caseType, jawPair );
        if ( !workflowNextPlugin )
        {
            return false;
        }
    }

    PluginsManager::activatePlugin( workflowNextPlugin );
    return true;
}

bool WorkflowPlugin::blocking() const
{
    return false;
}

std::string WorkflowPlugin::getDynamicTooltip() const
{
    return dynamicTooltip_;
}

MR_REGISTER_RIBBON_ITEM( WorkflowPlugin )
