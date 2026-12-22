#pragma once

#include "exports.h"

#include "DataModelUtils/AttachmentsCorrectness.h"

#include "Utils/MainLoopKeepAwake.h"

#include "MRViewer/MRViewerPlugin.h"

#include <optional>

class AppStatePlugin : public MR::ViewerPlugin, public MR::MultiListener<MR::PreDrawListener>
{
public:
    AppStatePlugin();
    virtual ~AppStatePlugin();

    COREPLUGINS_API static AppStatePlugin* instance();

    // MR::ViewerPlugin overrides
    virtual void init( MR::Viewer* viewer_ ) override;
    virtual void shutdown() override;

    COREPLUGINS_API void startMonitoringChanges();
    COREPLUGINS_API void stopMonitoringChanges();

    COREPLUGINS_API void startMonitoringChangesXf();
    COREPLUGINS_API void stopMonitoringChangesXf();

    COREPLUGINS_API void startMonitoringChangesTeethXf();
    COREPLUGINS_API void stopMonitoringChangesTeethXf();
    COREPLUGINS_API void startMonitoringChangesJawXf();
    COREPLUGINS_API void stopMonitoringChangesJawXf();

    COREPLUGINS_API void startMonitoringChangesMesh();
    COREPLUGINS_API void stopMonitoringChangesMesh();
    COREPLUGINS_API static void setupLocaleAndRecalcItemSizes();
private:
    virtual void preDraw_() override;
    // checks the attachments and shows the dialog's highlight while the dialog is closed
    void refreshAttachmentProblemsHighlight_();
    // the check above once the action ends: no mouse button held, the animation still, no change for a while
    void refreshAttachmentProblemsHighlightOnceQuiet_( bool settled );

    void actionChangedToothXf_( const std::shared_ptr<DataModel::Tooth>& tooth );
    void actionChangedJawXf_( const std::shared_ptr<DataModel::Jaw>& jaw );
    void actionChangedTeethMesh_( const ToothID toothId );
    void actionChangedAttachmentXf_( const std::shared_ptr<DataModel::Attachment>& attachment );

    void connectTeethChangedXf_();
    void connectJawsChangedXf_();
    void connectAttachmentsChangedXf_();
    void connectTeethChangedMesh_();
    void connectGingivaChangedMesh_();

    void disconnectTeethChangedXf_();
    void disconnectJawsChangedXf_();
    void disconnectAttachmentsChangedXf_();
    void disconnectTeethChangedMesh_();
    void disconnectGingivaChangedMesh_();

    DentalContainer<MR::AffineXf3f> collectAllChangedTeethXf_();
    DentalContainer<MR::AffineXf3f> collectAllChangedPonticsXf_();
    void updateAllPonticsXf_( const std::shared_ptr<DataModel::JawPair>& jawPair );

    bool wasTeethEditingActive_ = false;
    bool attachmentColorsDirty_ = false;
    bool stageIndependentProblemsDirty_ = true;
    bool highlightWasEnabled_ = false;
    std::optional<std::chrono::steady_clock::time_point>
        lastHighlightedChange_; // pending refresh of the dialog's highlight
    float lastAnimationPos_ = 0.f;
    std::vector<AttachmentsCorrectness::Problem> stageIndependentProblems_;

    std::optional<Utils::MainLoopKeepAwake> progressKeepAwake_; // held while a progress bar operation is ordered

    boost::signals2::scoped_connection dataConnection_;
    boost::signals2::scoped_connection lcsCaseSyncConnection_;
    std::vector<boost::signals2::connection> teethXfConnections_;
    std::vector<boost::signals2::connection> teethMeshUpdateConnections_;
    std::vector<boost::signals2::connection> gingivaMeshConnections_;
    std::vector<boost::signals2::connection> jawsXfConnections_;
    // std::vector<boost::signals2::connection> attachmentsXfConnections_;
    std::unordered_map<std::shared_ptr<DataModel::Attachment>, boost::signals2::connection> attachmentsXfConnections_;
};

namespace AppState
{

// change xf for every tooth in group and after it send one signal with changed teeth ids if sendSignal is true
// return changed teeth ids
COREPLUGINS_API DentalBitset changeTeethXfWithGroupingXfSignals(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalContainer<MR::AffineXf3f>& transforms,
    const bool sendSignal = true );

// change xf for every pontic in group and after it send one signal with changed teeth ids if sendSignal is true
// return changed teeth ids
COREPLUGINS_API DentalBitset changePonticsXfWithGroupingXfSignals(
    const DentalContainer<std::shared_ptr<DataModel::Pontic>>& teeth, const DentalContainer<MR::AffineXf3f>& transforms,
    const bool sendSignal = true );

// change xfs for jaw without emitting signals for its children
COREPLUGINS_API bool changeJawXf(
    const std::shared_ptr<DataModel::Jaw>& jaw, const MR::AffineXf3f& jawTransform, const bool sendSignal = true );

COREPLUGINS_API void setupTeethVisibilityDefault( const std::shared_ptr<DataModel::JawPair>& jawPair );

enum class WorkflowMode
{
    Default,
    FinalPosition,
    Staging
};

COREPLUGINS_API void setWorkflowMode( const WorkflowMode mode );
COREPLUGINS_API WorkflowMode getWorkflowMode();
COREPLUGINS_API void resetWorkflowMode();
// True while a teeth-editing workflow (FinalPosition or Staging) is active.
COREPLUGINS_API bool isTeethEditingActive();

} // namespace AppState
