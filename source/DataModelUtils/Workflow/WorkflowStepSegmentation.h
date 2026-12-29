#pragma once
#include "../exports.h"
#include "../WebServices/SegmentationApiWorkflow.h"
#include "../WebServices/WebSettings.h"
#include "WorkflowState.h"

#include "MRMesh/MRMeshTriPoint.h"
#include "MRMesh/MRProgressCallback.h"

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Workflow::Segmentation
{

// Segmentation of the workflow: what walk over path asks about this step and, once asked, what it tells to run
class Step : public WorkflowStateWithProgress
{
public:
    DATAMODELUTILS_API Step();

    // What open dialog can do: AI while nothing is outlined, separation once teeth are numbered, nothing while
    // outlining is left to user. Nullopt when no dialog is open: step then segments next jaw itself
    DATAMODELUTILS_API void setStartWork( std::optional<std::function<void()>> startWork );

    DATAMODELUTILS_API virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;
    // Only right to segment at all: AI right is asked by what runs AI, outlining by hand needs none
    DATAMODELUTILS_API virtual bool isAvailable() const override;
    DATAMODELUTILS_API virtual const std::string& stepName() const override;

    virtual bool runsHeadless() const override { return true; }
    // AI and separation of every jaw left to segment, one after another, lower first as fast forward goes
    DATAMODELUTILS_API virtual void runHeadless(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const HeadlessRun& run,
        std::function<void( MR::Expected<void> )> onDone ) override;
private:
    std::optional<std::function<void()>> startWork_;
};

// Points a tooth was outlined by; kept on scan so later resegmentation starts from them
struct ToothContour
{
    std::vector<MR::MeshTriPoint> points;
    ToothID toothId;
    bool isOrdered = false;
};

// Cuts scan of @p jawType into crowns by @p teeth, rest becomes gingiva scan; pair gets axes off crowns.
// @p autoCleanup first trims scan around teeth and library; @p beforeChange runs before any change.
// Returns what whole pair was turned by when it got its axes here, as setupGlobalDentalAxes
DATAMODELUTILS_API std::optional<MR::AffineXf3f> separateTeeth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<MR::FaceBitSet>& teeth, const std::vector<ToothContour>& contours, const bool autoCleanup,
    const std::function<void()>& beforeChange = {} );

struct AiSegmentationRequest
{
    std::string jobReferenceId; // what service calls this job by
    std::string meteredCaseId; // case run is billed to; empty when not billed
    WebServices::WebJobsParams webJobsParams;
    WebServices::WorkflowSegmentationParams workflowParams;
};

struct AiSegmentationResult
{
    std::optional<std::map<ToothID, MR::FaceBitSet>> segments; // faces of scan per tooth, cache hit included
    std::filesystem::path debugArtifactsFolder; // for developer menu, fetched even when run failed
    std::string error; // empty while all went well
    bool canceled = false;
};

// Request as @p theCase describes it: job named after case, billed only when caller pays and service does not
DATAMODELUTILS_API AiSegmentationRequest makeRequest( const DataModel::Case& theCase, const bool chargeMeteredAction );

// Segments scan of @p jawType: cache first, then service. @p onStage gets each new stage name, @p progressCb progress;
// stopped run comes back canceled. No dialog and no progress bar of its own
DATAMODELUTILS_API AiSegmentationResult runAiSegmentation(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const AiSegmentationRequest& request,
    const std::function<void( const std::string& stage )>& onStage = {}, const MR::ProgressCallback progressCb = {} );

// Takes segments service returned: caches them, sets tooth chart by them if config says so, drops teeth chart
// does not have and trims faces at scan border. Returns faces of each tooth kept
DATAMODELUTILS_API DentalContainer<MR::FaceBitSet> acceptAiSegments(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const std::map<ToothID, MR::FaceBitSet>& segments );

// Puts what run found on scan of @p jawType: accepts segments and separates teeth, without undo. Error of run, no
// segments and too few teeth come back as error, and teeth are not separated then
DATAMODELUTILS_API MR::Expected<void> applyAiSegmentation(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const AiSegmentationResult& result );

// Whole step on one jaw for caller with no screen: AI, then separation of what it found, without undo.
// Too few teeth found is an error, and teeth are not separated then
DATAMODELUTILS_API AiSegmentationResult segment(
    const DataModel::Case& theCase, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const bool chargeMeteredAction = false, const MR::ProgressCallback progressCb = {} );

// Logs status of every tooth of @p jawType in tooth chart, prefixed by @p context
DATAMODELUTILS_API void logToothChartFormula(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const std::string& context );

// Sets the global dental axes of the pair off the crowns of @p jawType, and leaves them alone once they
// are there: the jaw segmented second answers in the same basis, so it only reports how far it stands.
// Returns what whole pair was turned by, baked into its meshes, when axes were set
DATAMODELUTILS_API std::optional<MR::AffineXf3f> setupGlobalDentalAxes(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );

} // namespace Workflow::Segmentation
