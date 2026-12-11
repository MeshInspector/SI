#pragma once

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DataModel/FillerData.h"

#include "MRMesh/MRColor.h"

#include <algorithm>
#include <cstdint>
#include <optional>

struct ManualFillersPluginDialogStyle;
namespace MR
{
class PickPointManager;
}
namespace DataModel
{
class JawPair;
}

class ManualFillersPlugin : public SmileListenerPlugin<MR::PreDrawListener, MR::MouseDownListener, MR::MouseUpListener>
{
public:
    ManualFillersPlugin();
    virtual ~ManualFillersPlugin();

    static ManualFillersPlugin* instance();

    // Toggle "hide inactive fillers" (bound to a keyboard shortcut).
    void toggleHideOtherFillers();
    // Toggle "remove central plane" and rebuild the active filler (bound to a keyboard shortcut).
    void toggleRemoveCentralPlane();
    // Switch to the "add filler" mode (bound to a keyboard shortcut).
    void switchToAddFillerMode();

    // Rebuild the filler visuals/edit after its data was restored by an undo/redo history action.
    void rebuildAfterHistory( const std::shared_ptr<DataModel::FillerData>& filler );

    // Carry the mode and the selected filler through the next disable/enable pair (export stage sync).
    void keepStateOnNextReopen();
private:
    enum Mode
    {
        ADD_FILLER,
        ADJUST_FILLER
    } mode_ = ADJUST_FILLER;
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    // Opens left of the Export dialog instead of over it
    void placeBesideExportDialog_();
    virtual bool onSmilePluginDisable_() override;
    virtual bool blocking() const override { return false; }
    virtual void preDraw_() override;
    virtual bool onMouseDown_( MR::MouseButton btn, int modifiers ) override;
    virtual bool onMouseUp_( MR::MouseButton btn, int modifiers ) override;

    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    void createDialogStyle_() override;
    std::shared_ptr<ManualFillersPluginDialogStyle> style();

    struct ManualFillersPluginParams
    {
        bool useSplines = false;
        MR::Color fillerColor = MR::Color::blue();
        int fillerAlpha = 255; // filler body opacity [0..255], 255 = opaque
        bool hideInactiveFillers = false;
        bool warnOnOverlappingFiller = true; // ask what to do when a new filler overlaps an existing one
        float sideSectionOffset = 0.5f; // inward voxel offset (mm) of a tooth side section
        float sideSectionOffsetVoxelSize = 0.5f; // voxel size (mm) for the offset
        int sideSectionOffsetBisectionSteps = 4; // steps to shrink the offset when the section splits
        float minSectionAngleToOcclusalPlaneDeg = 45.f; // a drawn section closer to the occlusal plane is rejected
        MLHELPERS_REFLECTED(
            ("useSplines", useSplines)("fillerColor", fillerColor)("fillerAlpha", fillerAlpha)(
                "hideInactiveFillers", hideInactiveFillers)("warnOnOverlappingFiller", warnOnOverlappingFiller)(
                "sideSectionOffset", sideSectionOffset)("sideSectionOffsetVoxelSize", sideSectionOffsetVoxelSize)(
                "sideSectionOffsetBisectionSteps", sideSectionOffsetBisectionSteps)(
                "minSectionAngleToOcclusalPlaneDeg", minSectionAngleToOcclusalPlaneDeg) )
    } pluginParams_;

    void initDataFromConfig_();
    // Remember the filler color/opacity in the user config, so they survive plugin re-entry and app restart.
    void storeAppearanceInUserConfig_();
    virtual void drawDialogContent_( ImGuiContext* ) override;

    boost::signals2::scoped_connection dataConnection_;

    // for adding mode
    bool selectToothWithClickAndMove_ =
        true; // If true user draws plane. Otherwise user need just make a click on tooth
    std::vector<std::shared_ptr<DataModel::Tooth>> teethToMakeFiller_;
    std::vector<ImVec2> pointsToMakePlane_; // Note may be we need just  std::optional for 1st point

    std::vector<std::pair<std::shared_ptr<DataModel::Tooth>, MR::Plane3f>> teethAndPlaneToMakeFiller_;
    struct SliceEditData
    {
        std::shared_ptr<MR::ObjectMesh> planeGfx; // pick point works on
        std::shared_ptr<MR::PickPointManager> pickPointManager;
        std::shared_ptr<MR::ObjectLines> objLines;
        DataModel::FillerData::Data::SliceData* spliceData = nullptr; // owned by fillerDataObj_
        MR::Plane3f contourPlane;
        bool isToothLocal = true;
    };

    // Expected to be 3 slices (2 on teeth and one intermediate)
    std::vector<SliceEditData> fillerSlices_;

    // True while a control point is being dragged, so preDraw_ does not fight the drag hooks.
    bool draggingPoint_ = false;

    // Filler being edited
    std::shared_ptr<DataModel::FillerData> fillerDataObj_;
    // and its visual representation
    std::shared_ptr<MR::ObjectMesh> fillerObj_;

    // visual representations for current stage
    std::unordered_map<std::shared_ptr<MR::ObjectMesh>, std::shared_ptr<DataModel::FillerData>> visualRepresentations_;

    std::shared_ptr<MR::PickPointManager> makePickPointManager_(
        DataModel::FillerData::Data::SliceData& spliceData, std::shared_ptr<MR::ObjectMesh> planeGfx,
        MR::ObjectLines& objLines );

    void prepareFillerEdit_();
    void updateFiller_();

    // Configured filler body opacity, clamped to a valid byte (config may hold an out-of-range value).
    uint8_t fillerAlphaU8_() const { return (uint8_t)std::clamp( pluginParams_.fillerAlpha, 0, 255 ); }

    // Insert a control point on the slice border between its two nearest neighbours (dispatches by mode).
    void insertControlPointAtBorderPos_( SliceEditData& slice, const MR::Vector3f& borderPosLocal );
    void insertControlPointNonSpline_( SliceEditData& slice, const MR::Vector3f& borderPosLocal );
    void insertControlPointSpline_( SliceEditData& slice, const MR::Vector3f& borderPosLocal );
    // Remove the control point whose pick sphere is obj; returns true if one was removed.
    bool removeControlPointUnderPick_( const std::shared_ptr<MR::VisualObject>& obj );
    void removeControlPointNonSpline_( SliceEditData& slice, int widgetIndex );
    void removeControlPointSpline_( SliceEditData& slice, int widgetIndex );
    // Add a point to the contour nearest the cursor in screen space (add mode); returns true (handled).
    bool tryAddPointUnderCursor_();
    // Rebuild a slice's data contour and edit widgets from the given unique (open) control points.
    void rebuildSliceControlPoints_( SliceEditData& slice, const MR::Contour3f& uniqueControlPoints );
    // Refresh a slice's line gfx and manager widgets from its current contour + control-point set.
    void refreshSliceWidgets_( SliceEditData& slice );
    // Append a named undo/redo step for the active filler; skips if data is unchanged from dataBefore.
    void appendFillerEditHistory_( const DataModel::FillerData::Data& dataBefore, const std::string& name );

    // Snapshot of the active filler data taken at drag start, and whether the drag actually moved.
    DataModel::FillerData::Data dataBeforeEdit_;
    bool movedDuringDrag_ = false;
    // Snapshot taken when a stage slider is grabbed, committed to history on release.
    DataModel::FillerData::Data dataBeforeSliderEdit_;

    // Rebuild the active filler's gfx mesh and edit widgets in place.
    void rebuildActiveFillerEdit_();

    // Make the active filler 2-contour (removal clears sideI) or 3-contour (regenerates sideI); stored per filler.
    void setActiveFillerCentralRemoved_( bool remove );

    // Other fillers of the same teeth; ones with a degenerate stage range are skipped (shown at no stage).
    std::vector<std::shared_ptr<DataModel::FillerData>> sameTeethFillers_( const DataModel::FillerData& filler ) const;
    // Widest stage range around the active stage free from other fillers of the same teeth, if there is one.
    std::optional<DataModel::FillerData::Data::StagesRange> freeStageRangeForFiller_(
        const DataModel::FillerData& filler ) const;
    // Ask what to do with a just created filler that overlaps an existing one for the same teeth.
    void warnAboutOverlappingFiller_( const std::shared_ptr<DataModel::FillerData>& filler );
    // Ask whether to keep a just created filler between teeth that are not neighbours, then warn about overlaps.
    void warnAboutNewFiller_( const std::shared_ptr<DataModel::FillerData>& filler );
    // Set the filler stage range as one undo step and notify about the change.
    void applyStagesRange_(
        std::shared_ptr<DataModel::FillerData> filler, const DataModel::FillerData::Data::StagesRange& range );
    // Detach a filler with its visuals and give its teeth back to picking.
    void eraseFiller_( std::shared_ptr<DataModel::FillerData> filler );

    // Fill filler.data.sideI with a central contour interpolated from its side sections (empty if degenerate).
    void computeIntermediateSlice_( DataModel::FillerData& filler );

    void processInputOfTeethWithPlanes_();

    void clearFillerSelection_();
    void changeMode_( Mode m );
    // Make filler the edited one; does nothing if it has no visual on the active stage.
    void selectFiller_( const std::shared_ptr<DataModel::FillerData>& filler );
    // Rebuild the stage visuals keeping the edited filler selected where it is present.
    void onActiveStageChanged_();
    // Apply and consume the state saved by keepStateOnNextReopen().
    void restoreStateAfterReopen_();

    std::optional<Mode> modeToRestoreOnEnable_;
    std::weak_ptr<DataModel::FillerData> fillerToReselectOnEnable_;
    // The case the state above belongs to: nothing is restored once another one is open.
    std::weak_ptr<DataModel::JawPair> jawPairOfStateToRestore_;

    virtual void connectDataOnEnable_() override;
    virtual void disconnectDataOnDisable_() override;

    void updateFillersGfxOnStageChange_();
    std::shared_ptr<MR::ObjectMesh> createFillerGfx_( const DataModel::FillerData& fillerData );

    std::shared_ptr<MR::ObjectMesh> firstPlaneGfx_;
    void clearUserInputForAddingMode_();
    void addFirstPlaneGfx_( const std::pair<std::shared_ptr<DataModel::Tooth>, MR::Plane3f>& toothAndPlane );
};
