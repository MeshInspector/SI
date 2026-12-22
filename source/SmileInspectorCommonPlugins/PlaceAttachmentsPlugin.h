#pragma once
#include "exports.h"

#include "SmileBasePlugin.h"

#include "DataModelUtils/AttachmentsCorrectness.h"

#include "DentalGeometry/AttachmentFitCorrection.h"
#include "DentalGeometry/AttachmentPositioning.h"

namespace DataModel
{
class AttachmentShape;
class AttachmentsLibrary;
} // namespace DataModel
class ExperimentalCompassPlugin;
class PlaceAttachmentsPlugin
  : public SmileListenerPlugin<
        MR::MouseDownListener, MR::MouseMoveListener, MR::MouseUpListener, MR::PreDrawListener, MR::PostDrawListener>
{
public:
    PlaceAttachmentsPlugin();
    virtual ~PlaceAttachmentsPlugin();
    COREPLUGINS_API static PlaceAttachmentsPlugin* instance();

    // run places attachments through Workflow::Attachments::Step, which tool is not
    virtual bool registersAsWorkflowStep() const override { return false; }
    // what step answers, while tool is available; walk in window calls work tool hands step while open
    virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;

    // Switches the preview of attachments corrected to adhere to their tooth with the whole bottom.
    void toggleCorrectedAttachmentsPreview();
private:
    struct VisualSettings
    {
        struct ParentTransparency
        {
            uint8_t globalAlpha = 255;
            bool onlyOddFragments = false;

            MLHELPERS_REFLECTED(("GlobalAlpha", globalAlpha) ("OnlyOddFragments", onlyOddFragments))
        } parentTransparency;
        MLHELPERS_REFLECTED( ("ParentTransparency", parentTransparency) )
    } visualSettings_;

    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void connectListenersOnEnable_() override;
    virtual void disconnectListenersOnDisable_() override;
    // closes as the revision is locked: attachments are placed on an editable one only
    virtual void connectDataOnEnable_() override;
    virtual void disconnectDataOnDisable_() override;
    virtual void visibilityOnEnable_() override;
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    virtual void createDialogStyle_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;
    // Lite interface keeps the placement tab alone, without the bar over it
    bool hasSimpleInterface_() const override { return true; }

    // Picking an attachment in the scene asks for the tab that lists them, since the one picked is
    // described at the bottom of it.
    enum class TabType
    {
        Placement,
        Placed,
        Advanced,
        Checks
    };
    std::optional<TabType> orderedTab_;

    // Placement and Advanced are one tab drawn twice: advanced shows what the design keeps for the
    // operator who asks for it - library, scale of the last placed, settings of placement and display
    void drawPlacementTab_( const std::string& editingDisableReason, const bool advanced );
    // Sections of the advanced tab only: how an attachment snaps, and what the scene shows
    void drawPlacementAndDisplaySettings_();
    // Which problems the checks report, with their distances, and how the scene shows them
    void drawChecksTab_();
    // the look and the visibility of the problem highlight, beside Show collisions
    void drawProblemHighlightCombo_();
    // what the Checks tab shows; goes to the session as a checkbox is clicked or a slider is let go
    AttachmentsCorrectness::CheckSettings editedCheckSettings_;
    // puts the depths the user chose, if any, over those of the configuration: the additive and the subtractive
    void applyChosenSnapDepth_();
    void drawPlacedAttachmentsTab_( const std::string& editingDisableReason );
    // The shape, the scale and the rule that placed it: a section under the table of placed attachments.
    void drawSelectedAttachmentSection_( const std::string& editingDisableReason );

    virtual bool blocking() const override { return false; }
    virtual bool onMouseDown_( MR::MouseButton btn, int modifiers ) override;
    virtual bool onMouseMove_( int x, int y ) override;
    virtual bool onMouseUp_( MR::MouseButton btn, int modifiers ) override;
    virtual void preDraw_() override;
    virtual void postDraw_() override;

    void setupMRS_();
    void resetMRS_();

    bool addMode_ = false;

    // Where the left button went down on anything but an attachment, to tell a click that deselects from
    // a drag that rotates the scene. A touch arrives as the same events, and a finger is never still.
    std::optional<MR::Vector2i> pressedToDeselectAt_;

    std::shared_ptr<DataModel::AttachmentsLibrary> currentAttachmentLib_;
    std::shared_ptr<DataModel::AttachmentShape> currentAttachmentShape_;

    std::shared_ptr<MR::ObjectMesh> attachProposalGfx_;

    // Selected existing attachment
    std::shared_ptr<DataModel::Attachment> selectedAttachment_;
    // Purpose of remembering it is support sudden deletion of attachment with history undo.
    std::shared_ptr<MR::ObjectMesh> parentOfSelectedAttachment_;

    std::shared_ptr<DataModel::Attachment> deleteButtonDrawedAttachment_;
    static std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>> libraries_;

    bool initShapesLibraries_();

    MR::AffineXf3f makeXfFromPickPoint_( const DataModel::Tooth& tooth, const MR::PointOnObject& pick ) const;

    void updateAttachmentSelection_( std::shared_ptr<DataModel::Attachment> attachmentObj );
    void clearAttachmentSelection_();

    void deleteAttachment_( std::shared_ptr<DataModel::Attachment> attachmentObj );
    // Every attachment of the treatment, under one history action.
    void deleteAllAttachments_();

    void drawVolumeModifierChoice_();
    void drawStagesAdjust_();
    void drawCorrectnessControls_();

    void searchLibraryAndShapeFromSelected_();
    ExperimentalCompassPlugin* compassPlugin_ = nullptr;
    int registeredCompassObject_ = -1;
    boost::signals2::scoped_connection compassConnection_;
    boost::signals2::scoped_connection dataConnection_;

    SnappingSettings snappingSettings_;
    bool autoSnapOnMrsMove_ = false;
    // the depths of a snap the user chose with the sliders, the share of the attachment's volume left inside the
    // tooth: kept while the application runs, over what the configuration says. Empty till its slider is moved
    std::optional<float> chosenAdditiveSnapDepth_;
    std::optional<float> chosenSubtractiveSnapDepth_;

    // --------------------------------------------------------------------------------------------

    MR::Vector3f defaultScaling_ = MR::Vector3f::diagonal( 1.f );

    struct PlacedAttachmentData
    {
        ToothID tid;
        std::weak_ptr<DataModel::Attachment> attachment;
    };

    std::vector<PlacedAttachmentData> placedAttachments_;
    std::weak_ptr<DataModel::Attachment> selectedPlacedAttachment_; // TODO: replace with selectedAttachment_ obj above
    // A pick in the scene may name a row the table does not show; a click in the table never does.
    bool scrollToSelectedRow_ = false;

    void collectPlacedAttachments_();

    // to support history
    void forgetAttachments_();
    // to support history
    void rememberAttachments_();
    // to support history
    void updateAttachmentsStatus_();

    // A row click, applied after the table is finished: every action changes the scene.
    struct PlacedAttachmentsRowAction
    {
        std::shared_ptr<DataModel::Attachment> toSelect;
        std::shared_ptr<DataModel::Attachment> toCopy;
    };

    void drawPlacedAttachmentsList_();
    // @p ordinal counts the rows of one tooth: a tooth may carry several attachments, and the test
    // engine needs a name of its own for each of them
    void drawPlacedAttachmentRow_(
        const PlacedAttachmentData& attachmentData, PlacedAttachmentsRowAction& action, int ordinal );
    // The button of a row that opens the checks of its attachment; its icon says whether any is switched off
    void drawAttachmentChecksButton_( const std::shared_ptr<DataModel::Attachment>& attachment );
    // The checks of the attachment whose button was clicked last, drawn after the table
    void drawAttachmentChecksPopup_();
    // The tooth, the explanation mark, the close cross and the type of the attachment
    void drawAttachmentChecksPopupHeader_( const DataModel::Attachment& attachment );
    void drawAttachmentChecksPopupContent_( const std::shared_ptr<DataModel::Attachment>& attachment );
    // Gives the checks to the attachment, or to all of its shape, as one undo
    void applyAttachmentChecks_(
        const std::shared_ptr<DataModel::Attachment>& attachment,
        const DataModel::AttachmentCheckExceptions& exceptions, const bool toWholeShape );
    std::weak_ptr<DataModel::Attachment> checksPopupAttachment_;
    bool openChecksPopup_ = false;
    // The placed attachments of the library and the shape of `attachment`, itself included
    std::vector<std::shared_ptr<DataModel::Attachment>> attachmentsOfShape_(
        const std::shared_ptr<DataModel::Attachment>& attachment ) const;
    bool useScaleOfPreviousSelectedForInitialPlacement_ = true;
    MR::Vector3f computeAttachmentScaling_( const DataModel::Attachment& attachment ) const;
    void updateProposalGfx_();

    // Selects the attachment, switching to a stage it is shown on if needed.
    void selectPlacedAttachment_( const std::shared_ptr<DataModel::Attachment>& attachment );
    // Prepares placing of an identical attachment: same shape, scale, range and volume type.
    void prepareCopyOfAttachment_( const std::shared_ptr<DataModel::Attachment>& attachment );

    bool selectAndChangeStageOnClick_ = true;
    bool showOnlyProblemAttachments_ = false;

    // Set by "Copy", applied to the next placed attachment and reset afterwards.
    std::optional<DataModel::Attachment::AvailabilityRange> copiedRange_;
    std::optional<DataModel::Attachment::VolumeModificationType> copiedVolumeType_;
    std::optional<DataModel::AttachmentCheckExceptions> copiedCheckExceptions_;
    std::weak_ptr<DataModel::AttachmentShape> copiedCheckExceptionsShape_; // the shape they belong to

    // For undo: the range before the current slider drag.
    std::optional<DataModel::Attachment::AvailabilityRange> rangeBeforeSliderEdit_;

    // Puts on every tooth the activator the preset asks for, leaving the teeth that already carry one.
    void placeAutomatically_();
    // placement as Fast Forward asks it: one undo for the run, no report, no check dialog - nobody to answer them
    void placeForRun_( const std::shared_ptr<DataModel::JawPair>& jawPair );
    // Asks for a file and writes the preset into it as a table, for a customer to edit.
    void savePresetTable_();
    // Reads such a table back and writes its rules as the JSON of a configuration.
    void loadPresetTable_();
    // Leave a tooth alone when anything at all stands on it, not only the activator being placed.
    bool skipTeethWithAnyAttachment_ = true;
    // Under the selected attachment, when a preset placed it: which rule, and what that rule asks of the
    // movement planned for the tooth today.
    void drawAutoPlacementInspection_();
    void runCorrectnessCheck_();
    // Checks every attachment again with the settings of the session and repaints
    void refreshProblems_();

    // Re-checks one attachment after it was placed, moved or re-ranged, and notifies on a problem.
    void recheckAttachment_( const std::shared_ptr<DataModel::Attachment>& attachment );
    // Searches anew an attachment left with no problem once its pairs with the rechecked one were dropped
    void recheckPartnerLeftWithoutProblems_(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const std::shared_ptr<DataModel::Attachment>& partner,
        const AttachmentsCorrectness::CheckSettings& settings );
    void applyProblemColors_();
    std::vector<AttachmentsCorrectness::Problem> problems_;

    // Attachments changed since the last full check, so `problems_` may be incomplete.
    bool problemsStale_ = false;

    // --------------------------------------------------------------------------------------------
    // "Show corrected attachments" preview: an ancillary copy of the additive attachments of the shown
    // stage, extruded to adhere to their tooth. The data model keeps the attachments as they are.

    // One attachment the shown preview was built from, with everything its corrected mesh and its world
    // position are computed from; the whole preview is rebuilt as soon as this list stops matching the
    // scene, which also covers undo and redo.
    struct CorrectedAttachmentSource
    {
        std::shared_ptr<DataModel::Attachment> attachment;
        std::shared_ptr<const MR::Mesh> shapeMesh;
        MR::AffineXf3f xfFromShape;
        MR::AffineXf3f toothWorldXf;

        bool operator==( const CorrectedAttachmentSource& other ) const = default;
    };

    void drawCorrectedAttachmentsControls_();
    std::vector<CorrectedAttachmentSource> collectCorrectedAttachmentSources_() const;
    void updateCorrectedAttachmentsPreviewIfNeeded_();
    void clearCorrectedAttachmentsPreview_();
    // Empty while the attachments may be edited; the reason to show the user otherwise.
    std::string attachmentEditingDisableReason_() const;

    AttachmentFitCorrectionParams fitCorrectionParams_;
    bool showCorrectedAttachments_ = false;
    // Key combination of the preview shortcut as the user sees it, to show next to the option.
    std::string correctedAttachmentsHotkeyText_;
    std::shared_ptr<MR::ObjectMesh> correctedAttachmentsGfx_;
    std::vector<CorrectedAttachmentSource> correctedAttachmentSources_;
    int previewStageIndex_ = -1;
    int correctedAttachmentCount_ = 0;
};
