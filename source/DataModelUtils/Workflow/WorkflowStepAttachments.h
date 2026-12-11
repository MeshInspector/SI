#pragma once
#include "../exports.h"

#include "WorkflowState.h"

#include "DataModel/AttachmentPresets.h"

#include <memory>
#include <vector>

struct SnappingSettings;

namespace DataModel
{
class Attachment;
class AttachmentsLibrary;
class Tooth;
} // namespace DataModel

namespace Workflow::Attachments
{

// Automatic placement on pair: puts what preset asks for; error when it asked for some and none could be put
using Placement = std::function<MR::Expected<void>( const std::shared_ptr<DataModel::JawPair>& jawPair )>;

// Automatic placement of attachments as step of Fast Forward. Tool, not step of path: run takes it only where product
// lists it
class Step : public WorkflowStateWithProgress
{
public:
    DATAMODELUTILS_API Step();

    // For tests; left unset, step places by preset of configuration with libraries of case type, placeByPreset
    DATAMODELUTILS_API void setPlacement( Placement placement );

    // What tool does for walk in window while it is open, on pair walk asks about; unset, walk gets nothing to call
    using StartWork = std::function<void( const std::shared_ptr<DataModel::JawPair>& jawPair )>;
    DATAMODELUTILS_API void setStartWork( StartWork startWork );

    // Work while no attachment stands on pair and preset asks for some
    DATAMODELUTILS_API virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;
    // Only what can be asked without a case; whether this case is ready for step is hasWork's to say
    DATAMODELUTILS_API virtual bool isAvailable() const override;
    DATAMODELUTILS_API virtual const std::string& stepName() const override;

    virtual bool runsHeadless() const override { return true; }
    // Places on main thread of @p run, with no dialog
    DATAMODELUTILS_API virtual void runHeadless(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const HeadlessRun& run,
        std::function<void( MR::Expected<void> )> onDone ) override;
private:
    Placement placement_;
    StartWork startWork_;
};

// Whether @p preset asks attachment for some tooth of @p jawPair presented on any stage, by its movement initial to
// final
[[nodiscard]] DATAMODELUTILS_API bool presetAsksForAttachments(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const AttachmentPresets::Preset& preset );

// Whether any tooth of @p jawPair presented on any stage carries attachment
[[nodiscard]] DATAMODELUTILS_API bool hasAttachments( const std::shared_ptr<DataModel::JawPair>& jawPair );

// Puts attachment on tooth; false if tooth did not take it. Tool passes its own, under history
using AddAttachment =
    std::function<bool( const std::shared_ptr<DataModel::Tooth>& tooth, std::shared_ptr<DataModel::Attachment> )>;

// Puts on teeth of @p jawPair what @p preset asks for, shapes from @p libraries snapped by @p snappingSettings, through
// @p addAttachment - DataModel::addAttachment, with no undo, if empty. Teeth that could not be served are logged;
// error only when preset asked for some and none could be put, else step would be asked again
DATAMODELUTILS_API MR::Expected<void> placeByPreset(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const AttachmentPresets::Preset& preset,
    const std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>>& libraries,
    const SnappingSettings& snappingSettings, const AddAttachment& addAttachment = {} );

} // namespace Workflow::Attachments
