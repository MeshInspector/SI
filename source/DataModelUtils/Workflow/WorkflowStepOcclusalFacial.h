#pragma once
#include "../exports.h"

#include "WorkflowState.h"

namespace Workflow::OcclusalFacial
{

// The occlusal and facial setup of the workflow: what a walk over the path asks about this step and, once
// the questions are answered, what it tells to run
class Step : public WorkflowStateWithProgress
{
public:
    DATAMODELUTILS_API Step();

    // What the step does when a walk tells it to. The dialog publishes it as it draws, because what it can
    // do changes: nothing while it waits for the three points, and applying them once they are placed
    DATAMODELUTILS_API void setStartWork( std::function<void()> startWork );

    DATAMODELUTILS_API virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;
    // Only what can be asked without a case; whether this case is ready for the step is hasWork's to say
    DATAMODELUTILS_API virtual bool isAvailable() const override;
    DATAMODELUTILS_API virtual const std::string& stepName() const override;
private:
    std::function<void()> startWork_;
};

// The whole step in one call, for a caller with no screen: finds the directions on the scan of @p jawType
// and sets them on the pair. The counterpart of Workflow::Articulation::articulate.
// TODO: not written yet. Geometry::OcclusalDirectionDetector::detectByThickness gives the centre, the
// normal and the facial direction; the axes are built of them and handed to
// DataModel::transformJawPairToDefaultFacialOcclusalAxis, the way the dialog does it off its widget.
// Two questions are for the clinic before it is written: which jaw the directions are read from when both
// are scanned, and what Precise Mode is to do - the buttons of the dialog are disabled in it today.
// Once it is here, the step gets a default way of working and OcclusalFacialSetup returns to
// technical.Workflow.FastForward.Enabled
DATAMODELUTILS_API MR::Expected<void> detectAndApplyDirections(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );

} // namespace Workflow::OcclusalFacial
