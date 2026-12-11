#include "TeethArchShapeWidget.h"

#include "SmileInspectorCommonPlugins/AppStatePlugin.h"
#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/HistoryActions.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/TeethContactsTacker.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "SmileInspectorBasicUtils/PlatformUI.h"

#include "DentalGeometry/CreateArch.h"
#include "DentalGeometry/IPContactsRedistribution.h"
#include "DentalGeometry/RedesignArchForm.h"

#include "DataModelUtils/i18n.h"

#include "DataModel/Arch.h"
#include "DataModel/TeethContact.h"

#include "Geometry/ArchFormOffset.h"
#include "Geometry/Interpolation.h"
#include "Geometry/MeshGeometryUtils.h"

#include "MRMesh/MRCylinder.h"
#include "MRMesh/MRIntersection.h"
#include "MRMesh/MRMakePlane.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRRibbonMenu.h"

#include <magic_enum/magic_enum.hpp>

// A slider of this menu, as the design measures it: its caption stands to the right of it, the way the
// buttons beside it keep to a width of their own
constexpr float cSliderWidth = 180.f;

struct TeethArchShapeWidgetProperties
{
    float archToAngleTeethArchDsitance;
    int defaultNumberOfShapeControls;
    int minNumberOfShapeControls;
    int maxNumberOfShapeControls;
    MR::Vector4i planeColor;
    float buccalArchShift;
    MLHELPERS_REFLECTED ( ("DefaultNumberOfShapeControls", defaultNumberOfShapeControls) ("ArchToAngleTeethArchDsitance", archToAngleTeethArchDsitance)("MinNumberOfShapeControls", minNumberOfShapeControls) ("MaxNumberOfShapeControls", maxNumberOfShapeControls) ("PlaneColor", planeColor) ("BuccalArchShift", buccalArchShift) )
};

DentalContainer<MR::Vector3f> toTransformedContainer(
    const DentalContainer<MR::AffineXf3f>& xf, const DentalContainer<MR::Vector3f>& coords )
{
    DentalContainer<MR::Vector3f> result;
    for ( const auto& it : coords )
        result[it.id()] = xf[it.id()]( *it );
    return result;
}

// Undoing a tool brings the editor back to what it was opened on; the editor may be gone by then, so it is held weakly
class EditorBaselineChanged : public MR::HistoryAction
{
public:
    EditorBaselineChanged( std::weak_ptr<TeethArchShapeWidget> widget, TeethArchShapeWidget::Baseline baseline )
      : widget_( std::move( widget ) ), otherBaseline_( std::move( baseline ) )
    {}
    std::string name() const override { return "Arch editor baseline"; }
    void action( Type ) override
    {
        const auto widget = widget_.lock();
        if ( !widget )
            return;
        auto currentBaseline = widget->baseline();
        widget->setBaseline( otherBaseline_ );
        otherBaseline_ = std::move( currentBaseline );
    }
    [[nodiscard]] size_t heapBytes() const override { return 0; }
private:
    std::weak_ptr<TeethArchShapeWidget> widget_;
    TeethArchShapeWidget::Baseline otherBaseline_;
};

const TeethArchShapeWidgetProperties& getTeethArchShapeEditorProperties()
{
    return MLHelpers::getConfig<TeethArchShapeWidgetProperties, "technical.TeethArchShapeWidgetProperties">();
}

std::shared_ptr<IArchForm> makeVisibleArch( const std::shared_ptr<IArchForm>& workingArch )
{
    return std::make_shared<ArchFormOffset>( workingArch, getTeethArchShapeEditorProperties().buccalArchShift );
}

TeethArchShapeWidget::TeethArchShapeWidget(
    MR::Viewer* viewer, const JawType jawType, const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const std::function<void(
        const std::shared_ptr<DataModel::Arch>& arch, const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
        const std::shared_ptr<IArchForm>& prevArchForm, const DentalContainer<MR::AffineXf3f>& prevTeethXf,
        const DentalContainer<MR::AffineXf3f>& newTeethXf )>& changesApplyCallback,
    const std::function<void( const std::shared_ptr<DataModel::Arch>& arch )>& onDestroy,
    const std::function<
        DentalContainer<MR::AffineXf3f>( const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth )>& getTeethXf,
    const DentalContainer<MR::Vector3f>& archControlPoints, const std::function<DentalBitset()> getMovableFdis,
    const ArchType archType, const std::shared_ptr<IArchForm>& workingArchForm )
  : viewer_( viewer ), teeth_( teeth ), jawType_( jawType ),
    archFormEditorWidget_(
        viewer, makeVisibleArch( workingArchForm ),
        MR::Color( MLHelpers::getConfig<MR::Color, "technical.Arch.color">() ),
        getTeethArchShapeEditorProperties().defaultNumberOfShapeControls,
        DataModel::getJaw( DataModel::getActiveJawPair(), jawType ) ),
    defaultWorkingArchForm_( baseArchOf( archFormEditorWidget_.getDefaultArchForm() ) ),
    defaultTeethXf_( getTeethXf( teeth ) ), startTeethXf_( defaultTeethXf_ ), actualTeethXf_( defaultTeethXf_ ),
    initialTeethXf_( defaultTeethXf_ ),
    defaultTeethArchCoords_(
        RedesignArch::findTeethArchCoords(
            defaultWorkingArchForm_,
            RedesignArch::findTeethArchPos( defaultWorkingArchForm_, defaultTeethXf_, archControlPoints ) ) ),
    changesApplyCallback_( changesApplyCallback ), onDestroy_( onDestroy ), getTeethXf_( getTeethXf ),
    archControlPoints_( archControlPoints ), getMovableFdis_( getMovableFdis ), archType_( archType )
{
    for ( const auto& it : defaultTeethArchCoords_ )
    {
        actualTeethT_[it.id()] = ( *it ).first;
    }

    angleArchEnabled_ = MLHelpers::getConfig<bool, "technical.Arch.teethAngleArchEnableDefaults">();
    updateSecondArch_();

    if ( const auto& hs = MR::HistoryStore::getViewerInstance() )
    {
        historyConnection_ = hs->changedSignal.connect(
            [this]( const MR::HistoryStore&, MR::HistoryStore::ChangeType type, std::shared_ptr<MR::HistoryAction> )
            {
                if ( type == MR::HistoryStore::ChangeType::PostUndo || type == MR::HistoryStore::ChangeType::PostRedo )
                {
                    archFormEditorWidget_.updateToArchObjectState();
                    updateSecondArch_();
                    updatePlane_();
                    updateLines_();
                }
            } );
    }

    archFormEditorWidget_.onStartModifyCallback = [this]( const std::shared_ptr<IArchForm>& )
    {
        startTeethXf_ = getTeethXf_( teeth_ );
        secondArch_.reset();
        lines_.clear();
        if ( actualTeethXf_ != startTeethXf_ )
        {
            applyManualTransforms_( startTeethXf_ );
        }
        actualTeethXf_ = startTeethXf_;
    };

    archFormEditorWidget_.onProgressModifyCallback =
        [this]( const std::shared_ptr<IArchForm>&, const std::shared_ptr<IArchForm>& actualArchForm )
    {
        if ( !ImGui::IsKeyDown( ImGuiKey::ImGuiMod_Alt ) )
        {
            std::tie( actualTeethXf_, actualTeethT_ ) = calcTeethXfOnArch_( baseArchOf( actualArchForm ) );

            AppState::changeTeethXfWithGroupingXfSignals( teeth_ & getMovableFdis_(), actualTeethXf_, true );
        }
    };

    archFormEditorWidget_.onFinishModifyCallback =
        [this]( const std::shared_ptr<IArchForm>& startArchForm, const std::shared_ptr<IArchForm>& finalArchForm )
    {
        if ( !ImGui::IsKeyDown( ImGuiKey::ImGuiMod_Alt ) )
        {
            std::tie( actualTeethXf_, actualTeethT_ ) = calcTeethXfOnArch_( baseArchOf( finalArchForm ) );
            if ( changesApplyCallback_ )
            {
                changesApplyCallback_(
                    archFormEditorWidget_.getArchObj(), teeth_, startArchForm, startTeethXf_, actualTeethXf_ );
            }
        }
        else
        {
            if ( changesApplyCallback_ )
            {
                changesApplyCallback_(
                    archFormEditorWidget_.getArchObj(), teeth_, startArchForm, startTeethXf_, actualTeethXf_ );
            }
            std::tie( actualTeethXf_, actualTeethT_ ) = calcTeethXfOnArch_( baseArchOf( finalArchForm ) );
            applyManualTransforms_( actualTeethXf_ );
        }
        updateSecondArch_();
        updatePlane_();
    };

    updatePlane_();
}

TeethArchShapeWidget::~TeethArchShapeWidget()
{
    if ( onDestroy_ )
    {
        onDestroy_( archFormEditorWidget_.getArchObj() );
    }
}

bool TeethArchShapeWidget::isArchChanged() const
{
    return archFormEditorWidget_.getActualArchForm() != archFormEditorWidget_.getDefaultArchForm();
}

void TeethArchShapeWidget::resetToInitialState()
{
    const auto actualTeethXf = getTeethXf_( teeth_ );

    if ( actualTeethXf_ != actualTeethXf )
    { // teeth coordinates was changed
        applyManualTransforms_( actualTeethXf );
    }
    archFormEditorWidget_.switchToDefaultArchForm();
    updateSecondArch_();
}

void TeethArchShapeWidget::setAngleArchEnabled( const bool enable )
{
    angleArchEnabled_ = enable;
    updateSecondArch_();
}

void TeethArchShapeWidget::syncTeethXf_()
{
    startTeethXf_ = getTeethXf_( teeth_ );
    if ( actualTeethXf_ != startTeethXf_ )
        applyManualTransforms_( startTeethXf_ );
    actualTeethXf_ = startTeethXf_;
}

DentalContainer<MR::AffineXf3f> TeethArchShapeWidget::syncAndGetTeethXfOnEditedArch()
{
    syncTeethXf_();
    return calcTeethXfOnArch_( getWorkingArchForm() ).first;
}

bool TeethArchShapeWidget::rebuildArchFromTeeth()
{
    const auto teethXf = getTeethXf_( teeth_ );
    const auto workingArchForm = TeethArch::computeArch(
        DataModel::getActiveJawPair(), jawType_, toTransformedContainer( teethXf, archControlPoints_ ), archType_ );
    if ( !workingArchForm )
        return false;

    {
        // nested, so that closing the editor drops the arch and the baseline as it does after a drag, and keeps the
        // teeth
        SCOPED_HISTORY( "Arch laid anew" );
        const auto& archObj = archFormEditorWidget_.getArchObj();
        MR::AppendHistory<SI::HistoryActions::ArchChanged>( archObj, archObj->getArchForm() );
        MR::AppendHistory<EditorBaselineChanged>( weak_from_this(), baseline() );
    }
    setBaseline(
        { workingArchForm, teethXf,
          RedesignArch::findTeethArchCoords(
              workingArchForm, RedesignArch::findTeethArchPos( workingArchForm, teethXf, archControlPoints_ ) ) } );
    return true;
}

TeethArchShapeWidget::Baseline TeethArchShapeWidget::baseline() const
{
    return { defaultWorkingArchForm_, defaultTeethXf_, defaultTeethArchCoords_ };
}

void TeethArchShapeWidget::setBaseline( const Baseline& baseline )
{
    archFormEditorWidget_.resetArchForm( makeVisibleArch( baseline.workingArchForm ) );
    defaultWorkingArchForm_ = baseArchOf( archFormEditorWidget_.getDefaultArchForm() );
    defaultTeethXf_ = startTeethXf_ = actualTeethXf_ = baseline.teethXf;
    defaultTeethArchCoords_ = baseline.teethArchCoords;
    actualTeethT_ = {};
    for ( const auto& it : defaultTeethArchCoords_ )
        actualTeethT_[it.id()] = ( *it ).first;
    updateSecondArch_();
    updatePlane_();
}

void TeethArchShapeWidget::rotateTeethToSecondArch()
{
    syncTeethXf_();

    startTeethXf_ = actualTeethXf_ = calcTeethRotationOnSecondArch_( actualTeethXf_, true );
    for ( const auto& it : teeth_ )
    {
        const auto& toothXf = actualTeethXf_[it.id()];
        ( *it )->setXf( toothXf );
    }
    if ( changesApplyCallback_ )
    {
        changesApplyCallback_(
            archFormEditorWidget_.getArchObj(), teeth_, archFormEditorWidget_.getActualArchForm(), actualTeethXf_,
            actualTeethXf_ );
    }

    applyManualTransforms_( startTeethXf_ );

    updateLines_();
}

void TeethArchShapeWidget::setNumberOfShapeControls( const int numberOfShapeControls )
{
    archFormEditorWidget_.setNumberOfShapeControls( numberOfShapeControls );
    if ( secondArch_ )
    {
        secondArch_->setNumberOfShapeControls( numberOfShapeControls );
    }
}

void TeethArchShapeWidget::setShowPlane( bool showPlane )
{
    showPlane_ = showPlane;
    updatePlane_();
}

void TeethArchShapeWidget::updateSecondArch_()
{
    if ( !angleArchEnabled_ )
    {
        secondArch_.reset();
        updateLines_();
        return;
    }
    auto archForm = buildTeethAngleSupportArchForm_( getTeethXf_( teeth_ ) );
    if ( !archForm )
    {
        updateLines_();
        return;
    }
    secondArch_ = std::make_unique<EditableArchWidget>(
        viewer_, makeVisibleArch( archForm ),
        MR::Color( MLHelpers::getConfig<MR::Color, "technical.Arch.teethAngleColor">() ),
        archFormEditorWidget_.getNumberOfShapeControls(),
        DataModel::getJaw( DataModel::getActiveJawPair(), jawType_ ) );

    secondArch_->onStartModifyCallback = [this]( const std::shared_ptr<IArchForm>& )
    {
        startTeethXf_ = getTeethXf_( teeth_ );
        if ( actualTeethXf_ != startTeethXf_ )
        {
            applyManualTransforms_( startTeethXf_ );
        }
        actualTeethXf_ = startTeethXf_;
    };

    secondArch_->onProgressModifyCallback =
        [this]( const std::shared_ptr<IArchForm>&, const std::shared_ptr<IArchForm>& )
    {
        if ( !ImGui::IsKeyDown( ImGuiKey::ImGuiMod_Alt ) )
        {
            actualTeethXf_ = calcTeethRotationOnSecondArch_( startTeethXf_ );

            AppState::changeTeethXfWithGroupingXfSignals( teeth_ & getMovableFdis_(), actualTeethXf_, true );
        }

        updateLines_();
    };

    secondArch_->onFinishModifyCallback = [this]( const std::shared_ptr<IArchForm>&, const std::shared_ptr<IArchForm>& )
    {
        if ( !ImGui::IsKeyDown( ImGuiKey::ImGuiMod_Alt ) )
        {
            actualTeethXf_ = calcTeethRotationOnSecondArch_( startTeethXf_ );
            applyManualTransforms_( actualTeethXf_ );
            if ( changesApplyCallback_ )
            {
                changesApplyCallback_(
                    archFormEditorWidget_.getArchObj(), teeth_, archFormEditorWidget_.getActualArchForm(),
                    startTeethXf_, actualTeethXf_ );
            }
        }
    };

    updateLines_();
}

std::pair<DentalContainer<MR::AffineXf3f>, DentalContainer<float>> TeethArchShapeWidget::calcTeethXfOnArch_(
    const std::shared_ptr<IArchForm>& workingArchForm ) const
{
    auto [newXf, newT] = RedesignArch::moveTeethFromArchToArchWithExpanding(
        defaultWorkingArchForm_, defaultTeethArchCoords_, defaultTeethXf_ & getMovableFdis_(), workingArchForm );
    // set result as updated actual values
    auto resXf = actualTeethXf_;
    auto resT = actualTeethT_;
    for ( const auto& xf : newXf )
    {
        resXf[xf.id()] = xf.value();
        resT[xf.id()] = newT[xf.id()];
    }

    return { resXf, resT };
}

MR::Vector3f TeethArchShapeWidget::calcToothPosOnSecondArch_(
    const MR::Vector3f& mainArchPos, const MR::Vector3f& mainArchTangentNorm, const IArchForm& secondArchForm,
    const ToothID& tid ) const
{
    const MR::Vector3f secondArchPos = secondArchForm( actualTeethT_[tid] );
    const MR::Plane3f mainOrthoPlane = MR::Plane3f::fromDirAndPt( mainArchTangentNorm, mainArchPos );
    return mainOrthoPlane.project( secondArchPos );
}

DentalContainer<MR::AffineXf3f> TeethArchShapeWidget::calcTeethRotationOnSecondArch_(
    const DentalContainer<MR::AffineXf3f>& teethXf, bool direct )
{
    if ( !secondArch_ )
    {
        return teethXf;
    }
    DentalContainer<MR::AffineXf3f> outTeethXf = teethXf;
    const auto workingArchForm = getWorkingArchForm();
    const auto secondWorkingArchForm = baseArchOf( secondArch_->getActualArchForm() );
    const auto secondStartWorkingArchForm = baseArchOf( secondArch_->getStartArchForm() );
    for ( const auto& it : teeth_& getMovableFdis_() )
    {
        const auto& toothXf = teethXf[it.id()];
        const auto mainArchPos = ( *workingArchForm )( actualTeethT_[it.id()] );
        const auto mainArchTangentNorm = workingArchForm->tangentNorm( actualTeethT_[it.id()] );
        const auto toothPos = toothXf( ( *it )->getOrigin() );

        if ( direct )
        {
            const auto secondArchPosProj =
                calcToothPosOnSecondArch_( mainArchPos, mainArchTangentNorm, *secondWorkingArchForm, it.id() );

            const auto secondNorm = ( secondArchPosProj - mainArchPos ).normalized();
            const auto secondOuterNorm = MR::cross( secondNorm, mainArchTangentNorm ).normalized();
            const float secondArchSideFactor =
                ( getTeethArchShapeEditorProperties().archToAngleTeethArchDsitance < 0 ) ? -1.0f : 1.0f;

            const auto archToothXfRotation = XfUtils::alignTwoOrtogonalVectors(
                ( *it )->getBuccalDirection() * secondArchSideFactor,
                ( *it )->getOcclusalDirection() * secondArchSideFactor, -secondOuterNorm, -secondNorm );

            outTeethXf[it.id()] = MR::AffineXf3f::translation( toothPos ) * archToothXfRotation *
                MR::AffineXf3f::translation( -( *it )->getOrigin() );
        }
        else
        {
            const auto oldArchPosProj =
                calcToothPosOnSecondArch_( mainArchPos, mainArchTangentNorm, *secondStartWorkingArchForm, it.id() );
            const auto newArchPosProj =
                calcToothPosOnSecondArch_( mainArchPos, mainArchTangentNorm, *secondWorkingArchForm, it.id() );

            const auto oldNorm = ( oldArchPosProj - mainArchPos ).normalized();
            const auto newNorm = ( newArchPosProj - mainArchPos ).normalized();

            const auto oldOuterNorm = MR::cross( oldNorm, mainArchTangentNorm ).normalized();
            const auto newOuterNorm = MR::cross( newNorm, mainArchTangentNorm ).normalized();

            const auto deltaXf = XfUtils::alignTwoOrtogonalVectors( oldOuterNorm, oldNorm, newOuterNorm, newNorm );

            outTeethXf[it.id()] =
                MR::AffineXf3f::translation( toothPos ) * deltaXf * MR::AffineXf3f::translation( -toothPos ) * toothXf;
        }
    }
    return outTeethXf;
}

std::shared_ptr<IArchForm> TeethArchShapeWidget::buildTeethAngleSupportArchForm_(
    const DentalContainer<MR::AffineXf3f>& teethXf ) const
{
    const auto jawPair = DataModel::getActiveJawPair();
    const auto workingArchForm = getWorkingArchForm();
    auto newArchPlane = workingArchForm->getBasePlane();
    const auto jawOcclusalLocal = DataModel::getJawOcclusalDirectionLocal( jawPair, jawType_ );
    auto planeShift = getTeethArchShapeEditorProperties().archToAngleTeethArchDsitance *
        ( MR::dot( newArchPlane.n, jawOcclusalLocal ) < 0.0f ? 1.0f : -1.0f );

    // check if teeth was rotated within jaw
    auto averageToothDir = MR::Vector3f();
    for ( const auto& it : teeth_ )
    {
        const auto& toothXf = teethXf[it.id()];
        averageToothDir += toothXf.linearOnly( ( *it )->getOcclusalDirection() );
    }
    averageToothDir /= (float)teeth_.count();
    planeShift *= MR::dot( averageToothDir, jawOcclusalLocal ) < 0.f ? -1.f : 1.f;

    const auto planeToPlaneVector = newArchPlane.n * planeShift;
    newArchPlane.d += planeShift;
    DentalContainer<MR::Vector3f> centers;
    std::string errorText;
    const auto moveArchDir = planeToPlaneVector.normalized();
    for ( const auto& it : teeth_ )
    {
        const auto& toothXf = teethXf[it.id()];
        auto toothOcclusialDir = toothXf.linearOnly( ( *it )->getOcclusalDirection() );
        if ( MR::dot( planeToPlaneVector, toothOcclusialDir ) *
                 getTeethArchShapeEditorProperties().archToAngleTeethArchDsitance >=
             0 )
        {
            errorText += ( errorText.empty() ? "" : ", " ) + toString( it.id() );
            continue;
        }

        const auto diffDir = toothOcclusialDir - moveArchDir;
        float spread = MLHelpers::getConfig<float, "technical.Arch.AngleArchSpread">();
        if ( diffDir.length() > spread )
            toothOcclusialDir = ( moveArchDir + spread * diffDir.normalized() ).normalized();

        auto toothPos = toothXf( archControlPoints_[it.id()] );

        const MR::Vector3f mainArchPos = ( *workingArchForm )( actualTeethT_[it.id()] );
        const MR::Vector3f mainArchTangentNorm = workingArchForm->tangentNorm( actualTeethT_[it.id()] );
        const MR::Plane3f mainOrthoPlane = MR::Plane3f::fromDirAndPt( mainArchTangentNorm, mainArchPos );

        toothOcclusialDir =
            ( mainOrthoPlane.project( toothOcclusialDir ) - mainOrthoPlane.project( MR::Vector3f() ) ).normalized();

        if ( const auto intersectionOpt = MR::intersection( newArchPlane, MR::Line3f( toothPos, toothOcclusialDir ) ) )
        {
            centers[it.id()] = *intersectionOpt;
        }
        else
        {
            errorText += ( errorText.empty() ? "" : ", " ) + toString( it.id() );
            continue;
        }
    }
    if ( !errorText.empty() )
    {
        MR::RibbonNotification notification;
        notification.text = fmt::format( f_tr( "Teeth {} are rotated too much" ), errorText );
        MR::pushNotification( notification );
        centers = {};
        for ( const auto& it : teeth_ )
        {
            const auto& toothXf = teethXf[it.id()];
            const auto toothPos = toothXf( ( *it )->getOrigin() );
            centers[it.id()] = newArchPlane.project( toothPos );
        }
    }
    return TeethArch::computeArch( DataModel::getActiveJawPair(), jawType_, centers, archType_ );
}

void TeethArchShapeWidget::applyManualTransforms_( const DentalContainer<MR::AffineXf3f>& editedXf )
{
    DentalContainer<float> teethT;
    std::tie( defaultTeethXf_, teethT ) = RedesignArch::moveTeethFromArchToArchWithExpanding(
        getWorkingArchForm(), defaultTeethArchCoords_, editedXf, defaultWorkingArchForm_ );
}

void TeethArchShapeWidget::updatePlane_()
{
    if ( !showPlane_ )
    {
        if ( plane_ )
        {
            ( *plane_ )->setVisible( false );
        }
        return;
    }

    const auto& archForm = archFormEditorWidget_.getActualArchForm();
    const MR::Matrix3f basis = archForm->getBasis();
    const MR::Vector3f p0 = ( *archForm )( -1.0f );
    const MR::Vector3f p1 = ( *archForm )( 0.0f );
    const MR::Vector3f p2 = ( *archForm )( 1.0f );
    const float bounding = 10.f;
    const float h =
        std::max( std::abs( MR::dot( p0 - p1, basis.y ) ), std::abs( MR::dot( p2 - p1, basis.y ) ) ) + bounding;
    const float w =
        std::max( std::abs( MR::dot( p0 - p1, basis.x ) ), std::abs( MR::dot( p2 - p1, basis.x ) ) ) + bounding;
    const std::array<MR::Vector3f, 4> planePoints = {
        p1 - basis.y * bounding - basis.x * w, p1 - basis.y * bounding + basis.x * w, p1 + basis.y * h + basis.x * w,
        p1 + basis.y * h - basis.x * w };

    plane_ = makeAutoDetachObjectMesh(
        GeometryUtils::makeCircle(
            ( planePoints[0] + planePoints[2] ) * 0.5f,
            MR::cross( planePoints[0] - planePoints[1], planePoints[0] - planePoints[3] ).normalized(),
            ( planePoints[0] - planePoints[2] ).length() * 0.5f, 360 ) );

    ( *plane_ )->setAncillary( true );
    ( *plane_ )->setFrontColor( MR::Color( getTeethArchShapeEditorProperties().planeColor ), false );
    ( *plane_ )->setBackColor( MR::Color( getTeethArchShapeEditorProperties().planeColor ) );
    ( *plane_ )->setPickable( false );
    ( *plane_ )->setFlatShading( true );
    ( *plane_ )->setVisible( true );
    ( *plane_ )->setName( "ArchEditorHelpPlane" );
    DataModel::getJaw( DataModel::getActiveJawPair(), jawType_ )->addChild( *plane_ );
}

std::array<MR::Vector3f, 2> TeethArchShapeWidget::calcArchToArchLineEnds_( const ToothID& tid ) const
{
    const auto& visibleArchForm = *archFormEditorWidget_.getActualArchForm();
    const MR::Vector3f mainArchPos = visibleArchForm( actualTeethT_[tid] );
    const MR::Vector3f mainArchTangentNorm = visibleArchForm.tangentNorm( actualTeethT_[tid] );
    return {
        mainArchPos,
        calcToothPosOnSecondArch_( mainArchPos, mainArchTangentNorm, *secondArch_->getActualArchForm(), tid ) };
}

void TeethArchShapeWidget::updateLines_()
{
    if ( !secondArch_ )
    {
        lines_.clear();
        return;
    }
    const auto& jaw = DataModel::getJaw( DataModel::getActiveJawPair(), jawType_ );
    if ( lines_.size() != teeth_.count() )
    {
        lines_.clear();
        for ( const auto& tooth : teeth_ )
        {
            const auto tid = tooth.id();
            const auto lineEnds = calcArchToArchLineEnds_( tid );
            auto line = makeAutoDetachObjectLines( { lineEnds[0], lineEnds[1] }, true );
            ( *line )->setAncillary( true );
            ( *line )->setFrontColor(
                MR::Color( MLHelpers::getConfig<MR::Color, "technical.Arch.teethAngleColor">() ), false );
            ( *line )->setLineWidth( MLHelpers::getConfig<float, "technical.Arch.width">() );
            // a saved name must not follow the UI notation
            ( *line )->setName( "ArchToArchLine" + std::to_string( tid.fdi() ) );
            jaw->addChild( *line );
            lines_.push_back( line );
        }
    }
    else
    {
        auto it = lines_.begin();
        for ( const auto& tooth : teeth_ )
        {
            const auto lineEnds = calcArchToArchLineEnds_( tooth.id() );
            std::shared_ptr<MR::Polyline3> points = std::make_shared<MR::Polyline3>();
            points->addFromPoints( lineEnds.data(), lineEnds.size() );
            ( **it )->setPolyline( points );
            ++it;
        }
    }
}

std::shared_ptr<TeethArchShapeWidget> makeArchShapeWidget(
    ArchShapeWidgetMenuData& data, const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    // The arch of the editor runs through the crowns and not through the origins of the teeth: it stands
    // them face out on it, so it has to pass where their faces are
    const auto archControlPoints = TeethArch::teethArchPoints( teeth, TeethArch::ArchPointType::MostBuccalCrown );
    const auto getMovable = data.getMovable;
    const auto archType = data.archType;
    const auto jawType = data.jawType;
    const auto workingArchForm = TeethArch::computeArch(
        jawPair, jawType, toTransformedContainer( data.getTeethXf( teeth ), archControlPoints ), archType );
    // The editor clones the arch unconditionally, so a jaw too small to fit one is refused here.
    if ( !workingArchForm )
    {
        Logs::warn( "Arch shape widget: too few teeth to approximate the arch, not opening" );
        return {};
    }

    return std::make_shared<TeethArchShapeWidget>(
        data.viewer, jawType, teeth, data.changesApplyCallback, data.onDestroy, data.getTeethXf, archControlPoints,
        [jawType, getMovable]() -> DentalBitset { return getMovable( jawType ); }, archType, workingArchForm );
}

// draw functions ////////////////////////////////////-------------------------------------------------

const char* archTypeDisplayName( const ArchType archType )
{
    switch ( archType )
    {
    case ArchType::Bezier3:
        return "Bezier3";
    case ArchType::BSpline:
        return "B-Spline";
    case ArchType::Polynomial4Symmetric:
        return "Polynomial 4 (symmetric)";
    case ArchType::Polynomial4:
        return "Polynomial 4";
    }
    return "";
}

const std::vector<std::string>& archTypeDisplayNames()
{
    static const std::vector<std::string> names = []
    {
        std::vector<std::string> allNames;
        for ( const ArchType archType : magic_enum::enum_values<ArchType>() )
            allNames.push_back( archTypeDisplayName( archType ) );
        return allNames;
    }();
    return names;
}

// The curve the tools go by: the config value once it is read, then whatever the developer combo picks
ArchType& sessionToolCurve()
{
    static ArchType toolCurve = TeethArch::getArchToolsProperties().toolCurve;
    return toolCurve;
}

bool drawArchShapeWidgetArchModelCombo( ArchShapeWidgetMenuData& data )
{
    if ( const auto jawPair = DataModel::getActiveJawPair() )
    {
        int archModel = int( magic_enum::enum_index( data.archType ).value_or( 0 ) );
        const auto& archModels = archTypeDisplayNames();
        bool typeChanged = false;
        const auto archModelLabel = s_tr( "Arch Model" ) + "##archform";
        if ( SI::UI::combo( archModelLabel.c_str(), &archModel, archModels ) )
        {
            const auto newArchType = magic_enum::enum_values<ArchType>()[archModel];
            if ( newArchType != data.archType )
            {
                data.archType = newArchType;
                typeChanged = true;
            }
        }

        for ( const auto jawType : DataModel::getActiveJawTypes() )
        {
            auto& archShapeWidget = data.archShapeWidgets[jawType];
            if ( const auto teeth = data.teethGetter( jawPair, jawType ); !teeth.empty() )
            {
                bool state = archShapeWidget.operator bool();
                if ( state && typeChanged )
                {
                    archShapeWidget = makeArchShapeWidget( data, teeth, jawPair );
                }
            }
        }
        if ( DeveloperModePlugin::isDeveloperModeEnabled() )
        {
            int toolCurve = int( magic_enum::enum_index( sessionToolCurve() ).value_or( 0 ) );
            const auto toolCurveLabel = s_tr( "Tool curve" ) + "##archtools";
            if ( SI::UI::combo( toolCurveLabel.c_str(), &toolCurve, archTypeDisplayNames() ) )
                sessionToolCurve() = magic_enum::enum_values<ArchType>()[toolCurve];
        }
        return true;
    }
    return false;
}

// The editor of the arch is a tool of one jaw: with both of them chosen there is no single arch to put
// under the mouse, so the two buttons that open it say which jaw they want
static std::string sOneJawOnlyReason( const ArchShapeWidgetMenuData& data )
{
    return data.jawType == JawType::Unknown ? s_tr( "Choose one jaw to edit its arch." ) : std::string{};
}

bool drawArchShapeWidgetArchButton( ArchShapeWidgetMenuData& data, const float buttonWidth, const ArchButtonLook& look )
{
    if ( const auto& jawPair = DataModel::getActiveJawPair() )
    {
        if ( const auto teeth = data.teethGetter( jawPair, data.jawType ); !teeth.empty() )
        {
            const float menuScaling = MR::UI::scale();

            auto& archShapeWidget = data.archShapeWidgets[data.jawType];
            bool state = archShapeWidget.operator bool();
            const std::string label = look.caption.empty() ? s_tr( "Arch" ) : look.caption;
            const std::string disableReason = sOneJawOnlyReason( data );
            const std::string icon = look.iconSvg.empty() ? cArchIcon : look.iconSvg;
            // button only reports click, state is flipped here
            if ( SI::UI::buttonIconicSvg(
                     look.buttonType, icon, SI::UI::buttonIconSize(), label.c_str(), { buttonWidth, 32 * menuScaling },
                     _tr( "Fit teeth to the ideal arch form." ), disableReason.c_str(),
                     ImGuiHelpers::IconVAlign::Center, ImGuiKey_None, false, state ) )
            {
                state = !state;
                Logs::info( "Arch -- pressed" );
                if ( state )
                    archShapeWidget = makeArchShapeWidget( data, teeth, jawPair );
                else
                    archShapeWidget.reset();
                Logs::info( "Arch -- applied" );
            }
            return true;
        }
    }
    return false;
}

bool drawArchShapeWidgetArchButton( ArchShapeWidgetMenuData& data )
{
    return drawArchShapeWidgetArchButton( data, 180.f * MR::UI::scale() );
}

bool drawArchShapeWidgetRestoreButton( ArchShapeWidgetMenuData& data )
{
    if ( const auto jawPair = DataModel::getActiveJawPair() )
    {
        const char* tooltip = nullptr; // TODO: to be replaced
        const std::string jawGuiSuffix = toString( data.jawType );
        auto& archShapeWidget = data.archShapeWidgets[data.jawType];
        if ( const auto teeth = data.teethGetter( jawPair, data.jawType ); !teeth.empty() )
        {
            ImGui::SameLine();
            const std::string disableReason = !archShapeWidget ? s_tr( "Arch shape editor switched off" )
                : !archShapeWidget->isArchChanged()            ? s_tr( "Arch has no changes" )
                                                               : std::string{};
            if ( SI::UI::button(
                     SI::UI::ButtonType::Option, _tr( "Restore Arch" ), {}, tooltip, disableReason.c_str() ) )
            {
                if ( archShapeWidget )
                    archShapeWidget->resetToInitialState();
            }
            return true;
        }
    }
    return false;
}

bool drawArchShapeWidgetShowPlaneButton( ArchShapeWidgetMenuData& data )
{
    if ( const auto jawPair = DataModel::getActiveJawPair() )
    {
        auto& archShapeWidget = data.archShapeWidgets[data.jawType];
        if ( const auto teeth = data.teethGetter( jawPair, data.jawType ); !teeth.empty() )
        {
            const std::string jawGuiSuffix = toString( data.jawType );
            std::shared_ptr<int> disableLocker;
            if ( !archShapeWidget )
            {
                disableLocker = ImGuiHelpers::setItemDisable();
            }
            bool showPlane = archShapeWidget && archShapeWidget->isShowPlane();
            const auto showPlaneLabel = s_tr( "Show occlusal plane" ) + "##" + jawGuiSuffix;
            if ( SI::UI::checkbox( showPlaneLabel.c_str(), &showPlane ) )
            {
                archShapeWidget->setShowPlane( showPlane );
            }
            return true;
        }
    }
    return false;
}

bool drawArchShapeWidgetInterControlsSlider( const ArchShapeWidgetMenuData& data )
{
    const auto& properties = getTeethArchShapeEditorProperties();
    if ( const auto& jawPair = DataModel::getActiveJawPair() )
    {
        // Looked up and not taken by operator[], which would insert an empty one into the map: nothing
        // here writes into the data of the menu, the slider sets the count on the widget itself
        const auto widgetIt = data.archShapeWidgets.find( data.jawType );
        const std::shared_ptr<TeethArchShapeWidget> archShapeWidget =
            widgetIt == data.archShapeWidgets.end() ? nullptr : widgetIt->second;
        if ( const auto teeth = data.teethGetter( jawPair, data.jawType ); !teeth.empty() )
        {
            const std::string jawGuiSuffix = toString( data.jawType );
            // One lock and not two of them: each lowers the alpha to a third of what it was, and a
            // slider under both came out at a ninth - neither it nor its caption could be made out.
            // What it is for is told either way, with the reason it is off written under it
            const std::string tooltip = s_tr( "Adjust spacing or tension for arch fitting." );
            std::shared_ptr<int> disableLocker;
            if ( !archShapeWidget )
                disableLocker = ImGuiHelpers::setItemDisable( s_tr( "Turn on Arch to edit the arch shape." ), tooltip );
            else if ( data.archType == ArchType::BSpline )
                disableLocker =
                    ImGuiHelpers::setItemDisable( s_tr( "Not applicable to the B-Spline arch model." ), tooltip );
            int controlsCount =
                archShapeWidget ? archShapeWidget->getNumberOfShapeControls() : properties.defaultNumberOfShapeControls;
            const auto interControlsLabel = s_tr( "Inter Controls" ) + "##" + jawGuiSuffix;
            // As wide as the design draws it, with the caption beside it in what is left of the row
            ImGui::SetNextItemWidth( scaleScreenPoint( cSliderWidth ) );
            if ( SI::UI::slider(
                     interControlsLabel.c_str(), controlsCount, properties.minNumberOfShapeControls,
                     properties.maxNumberOfShapeControls ) )
            {
                archShapeWidget->setNumberOfShapeControls( controlsCount );
            }
            if ( ImGui::IsItemDeactivatedAfterEdit() )
                Logs::info( "Inter Controls slider set to {}", controlsCount );
            if ( !disableLocker )
                ImGuiHelpers::setEnabledTooltipIfHovered( tooltip.c_str() );
            return true;
        }
    }
    return false;
}

struct PlaceTeethByArchButton
{
    // drawn when the caller names none; none draws the caption alone
    const char* iconSvg;
    std::string label;
    std::string tooltip;
    ArchUtils::MovementType movementType;
    const char* logName;
    ArchButtonLook look;
};

// The tool's curve: through the initial teeth, or through the teeth as the open editor or the jaw stands them now
static void placeTeethByToolArch(
    ArchShapeWidgetMenuData& data, const PlaceTeethByArchButton& button,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    const auto teeth = data.teethGetter( jawPair, jawType );
    if ( teeth.empty() )
        return;
    const auto archShapeWidgetIt = data.archShapeWidgets.find( jawType );
    const std::shared_ptr<TeethArchShapeWidget> archShapeWidget =
        archShapeWidgetIt == data.archShapeWidgets.end() ? nullptr : archShapeWidgetIt->second;
    const auto movable = data.getMovable( jawType );
    std::shared_ptr<IArchForm> toolArch;
    // an arch the user has edited is what the teeth go to, and without stages there are no initial teeth to fit
    const bool byInitialTeeth =
        TeethArch::getArchToolsProperties().teethStage == TeethArch::ArchToolsTeethStage::Initial &&
        data.getInitialTeethXf && !( archShapeWidget && archShapeWidget->isArchChanged() );
    if ( byInitialTeeth )
    {
        toolArch = TeethArch::computeArch(
            jawPair, jawType,
            toTransformedContainer(
                data.getInitialTeethXf( teeth ),
                TeethArch::teethArchPoints( teeth, TeethArch::ArchPointType::MostBuccalCrown ) ),
            sessionToolCurve() );
    }
    else
    {
        const auto points = archShapeWidget
            ? toTransformedContainer(
                  archShapeWidget->syncAndGetTeethXfOnEditedArch(), archShapeWidget->getArchControlPoints() )
            : toTransformedContainer(
                  data.getTeethXf( teeth ),
                  TeethArch::teethArchPoints( teeth, TeethArch::ArchPointType::MostBuccalCrown ) );
        toolArch = TeethArch::fitToolArch( jawPair, jawType, points, movable, sessionToolCurve() );
    }
    if ( !toolArch )
    {
        Logs::warn(
            "{}: no arch for the tool to go by on the {} jaw: too few teeth or a degenerate row", button.logName,
            toString( jawType ) );
        return;
    }
    data.placeTeethByArch( toolArch, jawType, button.movementType, movable );
    // the arch of the editor is laid through the teeth, so it is laid anew where the tool has put them
    if ( archShapeWidget && !archShapeWidget->rebuildArchFromTeeth() )
        Logs::warn( "{}: the arch of the editor could not be laid through the teeth anew", button.logName );
}

static bool drawPlaceTeethByArchButton(
    ArchShapeWidgetMenuData& data, const PlaceTeethByArchButton& button, const float buttonWidth )
{
    if ( !data.placeTeethByArch )
        return false;

    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair || data.teethGetter( jawPair, data.jawType ).empty() )
        return false;

    const std::string label = button.look.caption.empty() ? button.label : button.look.caption;
    const MR::Vector2f buttonSize{ buttonWidth, 32 * MR::UI::scale() };
    const std::string icon =
        !button.look.iconSvg.empty() ? button.look.iconSvg : std::string( button.iconSvg ? button.iconSvg : "" );
    const bool pressed = icon.empty()
        ? SI::UI::button( button.look.buttonType, label.c_str(), buttonSize, button.tooltip.c_str() )
        : SI::UI::buttonIconicSvg(
              button.look.buttonType, icon, SI::UI::buttonIconSize(), label.c_str(), buttonSize,
              button.tooltip.c_str() );
    if ( pressed )
    {
        SET_BUSY_BLOCK;
        Logs::info( "{} -- pressed", button.logName );
        SCOPED_HISTORY( button.logName );
        const auto jawTypes =
            data.jawType == JawType::Unknown ? DataModel::getActiveJawTypes() : std::vector<JawType>{ data.jawType };
        for ( const JawType jawType : jawTypes )
            placeTeethByToolArch( data, button, jawPair, jawType );
        Logs::info( "{} -- applied", button.logName );
    }
    return true;
}

bool drawArchShapeWidgetArchShapeButton( ArchShapeWidgetMenuData& data, const ArchButtonLook& look )
{
    return drawPlaceTeethByArchButton(
        data,
        { cShapeToArchIcon, s_tr( "Shape" ),
          s_tr( "Fit selected teeth to the arch, moving and rotating them at once." ), ArchUtils::MovementType::Complex,
          "Arch Shape", look },
        180.f * MR::UI::scale() );
}

bool drawArchShapeWidgetRotateButton(
    ArchShapeWidgetMenuData& data, const float buttonWidth, const ArchButtonLook& look )
{
    return drawPlaceTeethByArchButton(
        data,
        { cAlignRotationsIcon, s_tr( "Rotate" ), s_tr( "Rotate selected teeth around their axis." ),
          ArchUtils::MovementType::Rotation, "Rotate to arch", look },
        buttonWidth );
}

bool drawArchShapeWidgetRotateButton( ArchShapeWidgetMenuData& data )
{
    return drawArchShapeWidgetRotateButton( data, 180.f * MR::UI::scale() );
}

bool drawArchShapeWidgetTranslateButton(
    ArchShapeWidgetMenuData& data, const float buttonWidth, const ArchButtonLook& look )
{
    return drawPlaceTeethByArchButton(
        data,
        { cTranslateToArchIcon, s_tr( "Translate" ), s_tr( "Move selected teeth without rotating." ),
          ArchUtils::MovementType::Translation, "Translate to arch", look },
        buttonWidth );
}

bool drawArchShapeWidgetTranslateButton( ArchShapeWidgetMenuData& data )
{
    return drawArchShapeWidgetTranslateButton( data, 180.f * MR::UI::scale() );
}

bool drawArchShapeTeethAngleButton( ArchShapeWidgetMenuData& data, const float buttonWidth, const ArchButtonLook& look )
{
    if ( const auto& jawPair = DataModel::getActiveJawPair() )
    {
        if ( const auto teeth = data.teethGetter( jawPair, data.jawType ); !teeth.empty() )
        {
            const auto& archShapeWidget = data.archShapeWidgets[data.jawType];
            const std::string tooltip = s_tr( "Adjust the tilt of selected teeth." );
            std::string disableReason = sOneJawOnlyReason( data );
            if ( disableReason.empty() && !archShapeWidget )
                disableReason = s_tr( "Turn on Arch to edit the arch shape." );

            const float menuScaling = MR::UI::scale();
            bool angleArchEnabled = archShapeWidget && archShapeWidget->isAngleArchEnabled();
            const std::string label = look.caption.empty() ? s_tr( "Angulation" ) : look.caption;
            const std::string icon = look.iconSvg.empty() ? cAngulationIcon : look.iconSvg;
            // button only reports click, state is flipped here
            if ( SI::UI::buttonIconicSvg(
                     look.buttonType, icon, SI::UI::buttonIconSize(), label.c_str(), { buttonWidth, 32 * menuScaling },
                     tooltip.c_str(), disableReason.c_str(), ImGuiHelpers::IconVAlign::Center, ImGuiKey_None, false,
                     angleArchEnabled ) )
            {
                angleArchEnabled = !angleArchEnabled;
                Logs::info( "Angulation -- pressed" );
                archShapeWidget->setAngleArchEnabled( angleArchEnabled );
                Logs::info( "Angulation -- applied" );
            }
            return true;
        }
    }
    return false;
}

bool drawArchShapeTeethAngleButton( ArchShapeWidgetMenuData& data )
{
    return drawArchShapeTeethAngleButton( data, 180.f * MR::UI::scale() );
}

bool drawArchShapeWidgetInclinateButton( ArchShapeWidgetMenuData& data )
{
    if ( const auto& jawPair = DataModel::getActiveJawPair() )
    {
        if ( const auto teeth = data.teethGetter( jawPair, data.jawType ); !teeth.empty() )
        {
            const char* tooltip = nullptr; // TODO: to be replaced
            std::string disableReason;

            const auto& archShapeWidget = data.archShapeWidgets[data.jawType];
            if ( !archShapeWidget )
                disableReason = s_tr( "Turn on Arch to edit the arch shape." );
            else if (
                const bool angleArchEnabled = archShapeWidget && archShapeWidget->isAngleArchEnabled();
                !angleArchEnabled )
                disableReason = s_tr( "Angle arch is disabled." );

            if ( SI::UI::button(
                     SI::UI::ButtonType::Option, _tr( "Inclinate to arch" ), {}, tooltip,
                     disableReason.empty() ? nullptr : disableReason.c_str() ) )
            {
                archShapeWidget->rotateTeethToSecondArch();
            }
            return true;
        }
    }
    return false;
}

bool drawArchShapeWidgetHelp( const ArchShapeWidgetMenuData& data )
{
    bool archShapeTip = false;
    if ( const auto& jawPair = DataModel::getActiveJawPair() )
    {
        if ( const auto teeth = data.teethGetter( jawPair, data.jawType ); !teeth.empty() )
        {
            archShapeTip = true;
        }
    }
    if ( archShapeTip )
        SI::UI::infoFrame( drawArchShapeWidgetHints );
    return archShapeTip;
}

void drawArchShapeWidgetHints()
{
    // Columns fit their content: keys follow longest caption by cell padding, still under one another
    if ( !ImGui::BeginTable( "##ArchShapeWidgetHints", 2, ImGuiTableFlags_SizingFixedFit ) )
        return;

    // What it does, then key in frame of design, and mouse button where a point is dragged with it
    const float innerSpacing = ImGui::GetStyle().ItemInnerSpacing.x;
    const auto drawHint = [innerSpacing]( const std::string& text, const std::string& key, const bool withMouse )
    {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex( 0 );
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( text.c_str() );

        ImGui::TableSetColumnIndex( 1 );
        SI::UI::hintKey( key );
        if ( !withMouse )
            return;
        ImGui::SameLine( 0.f, innerSpacing );
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( "+" );
        ImGui::SameLine( 0.f, innerSpacing );
        SI::UI::icon( SI::UI::cMouseLeftIcon );
    };

    drawHint( s_tr( "Move arch (central point):" ), "Shift", true );
    drawHint( s_tr( "Rotate arch (extreme point):" ), "Ctrl", true );
    drawHint( s_tr( "Ignore teeth:" ), PlatformUI::getAltButtonName(), false );
    drawHint( s_tr( "Show spheres through objects:" ), "`", false );
    ImGui::EndTable();
}

void drawArchShapeWidgetMenu( ArchShapeWidgetMenuData& data )
{
    // Buttons of the whole menu look alike; Final Position draws its own ones with a look of its own
    const ArchButtonLook look{ .buttonType = SI::UI::ButtonType::Option };
    const float buttonWidth = 180.f * MR::UI::scale();

    drawArchShapeWidgetShowPlaneButton( data );

    drawArchShapeWidgetArchModelCombo( data );
    drawArchShapeWidgetInterControlsSlider( data );

    drawArchShapeWidgetArchButton( data, buttonWidth, look );
    ImGui::SameLine();
    drawArchShapeTeethAngleButton( data, buttonWidth, look );

    drawArchShapeWidgetArchShapeButton( data, look );
    ImGui::SameLine();
    drawArchShapeWidgetRotateButton( data, buttonWidth, look );

    drawArchShapeWidgetTranslateButton( data, buttonWidth, look );

    drawArchShapeWidgetInclinateButton( data );
    ImGui::SameLine();
    drawArchShapeWidgetRestoreButton( data );

    drawArchShapeWidgetHelp( data );
}
