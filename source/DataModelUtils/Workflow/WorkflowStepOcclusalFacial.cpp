#include "WorkflowStepOcclusalFacial.h"

#include "WorkflowAvailability.h"

#include "../i18n.h"

namespace Workflow::OcclusalFacial
{

Step::Step() : WorkflowStateWithProgress( WorkflowType::OcclusalFacialSetup )
{}

void Step::setStartWork( std::function<void()> startWork )
{
    startWork_ = std::move( startWork );
}

bool Step::isAvailable() const
{
    return permissionDisabledReason().empty();
}

const std::string& Step::stepName() const
{
    static const std::string name = "Occlusal Facial";
    return name;
}

IWorkflowState::Work Step::hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    Work work;
    if ( !jawPair )
        return work;

    if ( !checkWorkflowTypeAvailable( jawPair->getCaseType(), workflowType_, jawPair ) )
        return work;

    // The step is done when the pair has its directions, and nothing of the dialog is asked about: a plane
    // it holds is applied by the dialog itself, on Apply or as it closes
    if ( jawPair->getGlobalFacialDirection() && jawPair->getGlobalOcclusalDirection() )
        return work;

    work.hasWork = true;
    work.callback = startWork_;
    if ( work.callback )
        work.callbackDefinition = s_tr( "Apply Facial Occlusal directions." );
    else
        work.workDefinition = s_tr( "Add 3 points on surface by LMB." );

    return work;
}

MR::Expected<void> detectAndApplyDirections(
    const std::shared_ptr<DataModel::JawPair>& /*jawPair*/, const JawType /*jawType*/ )
{
    // TODO: see the header. Until it is written the step has no automatic part, which is why it is named
    // in no FastForward.Enabled list and nobody calls this
    return MR::unexpected( std::string( "Automatic occlusal and facial setup is not implemented yet" ) );
}

} // namespace Workflow::OcclusalFacial
