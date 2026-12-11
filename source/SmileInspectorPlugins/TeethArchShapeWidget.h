#pragma once
#include "exports.h"

#include "EditableArchWidget.h"

#include "SmileInspectorCommonPlugins/SIUIElements.h"

#include "Geometry/ArchFormApproximation.h"
#include "Geometry/ArchFormOffset.h"

#include "MRViewer/MRViewerEventsListener.h"

class EditableArchWidget;

// Icons of the arch tools, shared by this widget and the Final Position that hosts it: the toggles of the arch when the
// caller names no icon of its own, and the tools that put the teeth on it
inline constexpr char cArchIcon[] = "arch.svg";
inline constexpr char cAngulationIcon[] = "angulation.svg";
inline constexpr char cTranslateToArchIcon[] = "translate_to_arch.svg";
inline constexpr char cAlignRotationsIcon[] = "align_rotations.svg";
inline constexpr char cShapeToArchIcon[] = "shape_to_arch.svg";

class TeethArchShapeWidget : public std::enable_shared_from_this<TeethArchShapeWidget>
{
public:
    TeethArchShapeWidget(
        MR::Viewer* viewer, const JawType jawType, const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
        const std::function<void(
            const std::shared_ptr<DataModel::Arch>& arch,
            const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
            const std::shared_ptr<IArchForm>& prevArchForm, const DentalContainer<MR::AffineXf3f>& prevTeethXf,
            const DentalContainer<MR::AffineXf3f>& newTeethXf )>& changesApplyCallback,
        const std::function<void( const std::shared_ptr<DataModel::Arch>& arch )>& onDestroy,
        const std::function<DentalContainer<MR::AffineXf3f>(
            const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth )>& getTeethXf,
        const DentalContainer<MR::Vector3f>& archControlPoints, const std::function<DentalBitset()> getMovableFdis,
        const ArchType archType, const std::shared_ptr<IArchForm>& workingArchForm );
    ~TeethArchShapeWidget();
    bool isArchChanged() const;
    void resetToInitialState();
    bool isAngleArchEnabled() { return angleArchEnabled_; }
    void setAngleArchEnabled( const bool enable );
    void rotateTeethToSecondArch();

    int getNumberOfShapeControls() const { return archFormEditorWidget_.getNumberOfShapeControls(); }
    void setNumberOfShapeControls( const int numberOfShapeControls );
    // The arch through the most buccal points of the teeth; the editor shows it shifted outwards by BuccalArchShift
    std::shared_ptr<IArchForm> getWorkingArchForm() const
    {
        return baseArchOf( archFormEditorWidget_.getActualArchForm() );
    }
    bool isShowPlane() const { return showPlane_; }
    void setShowPlane( bool showPlane );
    const DentalContainer<MR::Vector3f>& getArchControlPoints() const { return archControlPoints_; }
    // Where the teeth stand on the arch as edited: in place if it was not touched, where a drag puts them if it was
    DentalContainer<MR::AffineXf3f> syncAndGetTeethXfOnEditedArch();
    // Lays the arch of the editor anew through the teeth where they stand, keeping the rest of it; false if too few
    bool rebuildArchFromTeeth();

    // What the editor starts from: the arch it was opened on or a tool laid anew, and the teeth as they stood then
    struct Baseline
    {
        std::shared_ptr<IArchForm> workingArchForm;
        DentalContainer<MR::AffineXf3f> teethXf;
        DentalContainer<std::pair<float, float>> teethArchCoords;
    };
    Baseline baseline() const;
    void setBaseline( const Baseline& baseline );
private:
    void updateSecondArch_();
    std::pair<DentalContainer<MR::AffineXf3f>, DentalContainer<float>> calcTeethXfOnArch_(
        const std::shared_ptr<IArchForm>& workingArchForm ) const;
    MR::Vector3f calcToothPosOnSecondArch_(
        const MR::Vector3f& mainArchPos, const MR::Vector3f& mainArchTangentNorm, const IArchForm& secondArchForm,
        const ToothID& tid ) const;
    std::array<MR::Vector3f, 2> calcArchToArchLineEnds_( const ToothID& tid ) const;
    DentalContainer<MR::AffineXf3f> calcTeethRotationOnSecondArch_(
        const DentalContainer<MR::AffineXf3f>& teethXf, bool diect = false );
    std::shared_ptr<IArchForm> buildTeethAngleSupportArchForm_( const DentalContainer<MR::AffineXf3f>& teethXf ) const;
    void applyManualTransforms_( const DentalContainer<MR::AffineXf3f>& editedXf );
    void syncTeethXf_();
    void updatePlane_();
    void updateLines_();

    MR::Viewer* viewer_;
    const DentalContainer<std::shared_ptr<DataModel::Tooth>> teeth_;
    const JawType jawType_;
    EditableArchWidget archFormEditorWidget_;
    std::shared_ptr<IArchForm> defaultWorkingArchForm_;
    std::shared_ptr<std::shared_ptr<MR::ObjectMesh>> plane_;

    DentalContainer<MR::AffineXf3f> defaultTeethXf_;

    DentalContainer<MR::AffineXf3f> startTeethXf_;

    DentalContainer<MR::AffineXf3f> actualTeethXf_;

    DentalContainer<MR::AffineXf3f> initialTeethXf_;

    DentalContainer<std::pair<float, float>> defaultTeethArchCoords_;

    DentalContainer<float> actualTeethT_;

    const std::function<void(
        const std::shared_ptr<DataModel::Arch>& arch, const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
        const std::shared_ptr<IArchForm>& prevArchForm, const DentalContainer<MR::AffineXf3f>& prevTeethXf,
        const DentalContainer<MR::AffineXf3f>& newTeethXf )>
        changesApplyCallback_;
    const std::function<void( const std::shared_ptr<DataModel::Arch>& arch )> onDestroy_;
    const std::function<DentalContainer<MR::AffineXf3f>(
        const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth )>
        getTeethXf_;
    const DentalContainer<MR::Vector3f> archControlPoints_;
    const std::function<DentalBitset()> getMovableFdis_;

    boost::signals2::scoped_connection historyConnection_;
    std::unique_ptr<EditableArchWidget> secondArch_;
    std::vector<std::shared_ptr<std::shared_ptr<MR::ObjectLines>>> lines_;

    bool angleArchEnabled_ = false;
    ArchType archType_;
    bool showPlane_ = false;
};

struct ArchShapeWidgetMenuData
{
    std::unordered_map<JawType, std::shared_ptr<TeethArchShapeWidget>>& archShapeWidgets;
    MR::Viewer* viewer;
    const std::function<DentalContainer<std::shared_ptr<DataModel::Tooth>>(
        const std::shared_ptr<DataModel::JawPair>&, const JawType )>
        teethGetter;
    const std::function<void(
        const std::shared_ptr<DataModel::Arch>& arch, const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
        const std::shared_ptr<IArchForm>& prevArchForm, const DentalContainer<MR::AffineXf3f>& prevTeethXf,
        const DentalContainer<MR::AffineXf3f>& newTeethXf )>
        changesApplyCallback;
    const std::function<void( const std::shared_ptr<DataModel::Arch>& arch )> onDestroy;
    const std::function<DentalContainer<MR::AffineXf3f>(
        const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth )>
        getTeethXf;
    // the transforms of the teeth on the initial stage; when empty the tools take getTeethXf for them
    const std::function<DentalContainer<MR::AffineXf3f>(
        const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth )>
        getInitialTeethXf;
    const std::function<DentalBitset( const JawType jawType )> getMovable;
    // the tool behind the Shape / Rotate / Translate buttons: moves the movable teeth of the jaw onto the arch
    const std::function<void(
        const std::shared_ptr<IArchForm>& archForm, const JawType jawType, ArchUtils::MovementType movementType,
        const DentalBitset& movable )>
        placeTeethByArch;
    ArchType& archType;
    JawType jawType;
};

SMILEINSPECTORPLUGINS_API std::shared_ptr<TeethArchShapeWidget> makeArchShapeWidget(
    ArchShapeWidgetMenuData& data, const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const std::shared_ptr<DataModel::JawPair>& jawPair );

// How a dialog of a design of its own wants one of the shared buttons drawn: the name on it, the look
// it is drawn in, and an svg icon in place of the one the shared menu uses. What is left out is what
// that menu draws, so the one the veneers put up keeps everything it had
struct ArchButtonLook
{
    std::string caption;
    SI::UI::ButtonType buttonType = SI::UI::ButtonType::Standard;
    std::string iconSvg;
};

// draw methods return true if the widget was drawn, false otherwise
SMILEINSPECTORPLUGINS_API bool drawArchShapeWidgetArchModelCombo( ArchShapeWidgetMenuData& data );
SMILEINSPECTORPLUGINS_API bool drawArchShapeWidgetArchButton( ArchShapeWidgetMenuData& data );
SMILEINSPECTORPLUGINS_API bool drawArchShapeWidgetRestoreButton( ArchShapeWidgetMenuData& data );
SMILEINSPECTORPLUGINS_API bool drawArchShapeWidgetShowPlaneButton( ArchShapeWidgetMenuData& data );
SMILEINSPECTORPLUGINS_API bool drawArchShapeWidgetInterControlsSlider( const ArchShapeWidgetMenuData& data );
SMILEINSPECTORPLUGINS_API bool drawArchShapeWidgetArchShapeButton(
    ArchShapeWidgetMenuData& data, const ArchButtonLook& look = {} );
SMILEINSPECTORPLUGINS_API bool drawArchShapeWidgetRotateButton( ArchShapeWidgetMenuData& data );
SMILEINSPECTORPLUGINS_API bool drawArchShapeWidgetTranslateButton( ArchShapeWidgetMenuData& data );
SMILEINSPECTORPLUGINS_API bool drawArchShapeTeethAngleButton( ArchShapeWidgetMenuData& data );
SMILEINSPECTORPLUGINS_API bool drawArchShapeWidgetInclinateButton( ArchShapeWidgetMenuData& data );
SMILEINSPECTORPLUGINS_API bool drawArchShapeWidgetHelp( const ArchShapeWidgetMenuData& data );
// Keys of arch editor as table: what it does, then key in frame
SMILEINSPECTORPLUGINS_API void drawArchShapeWidgetHints();

bool drawArchShapeWidgetArchButton(
    ArchShapeWidgetMenuData& data, const float buttonWidth, const ArchButtonLook& look = {} );
bool drawArchShapeTeethAngleButton(
    ArchShapeWidgetMenuData& data, const float buttonWidth, const ArchButtonLook& look = {} );
bool drawArchShapeWidgetRotateButton(
    ArchShapeWidgetMenuData& data, const float buttonWidth, const ArchButtonLook& look = {} );
bool drawArchShapeWidgetTranslateButton(
    ArchShapeWidgetMenuData& data, const float buttonWidth, const ArchButtonLook& look = {} );

SMILEINSPECTORPLUGINS_API void drawArchShapeWidgetMenu( ArchShapeWidgetMenuData& data );
