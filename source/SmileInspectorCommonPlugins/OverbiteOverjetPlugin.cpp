#include "OverbiteOverjetPlugin.h"

#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIUtils.h"

#include "SmileInspectorBasicUtils/AppUtils.h"
#include "SmileInspectorBasicUtils/CameraUtils.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "DataModel/Arch.h"
#include "DataModel/SupplymentaryData.h"

#include "Geometry/ArchFormApproximation.h"

#include "MRMesh/MRArrow.h"
#include "MRMesh/MRExtractIsolines.h"
#include "MRMesh/MRMakePlane.h"
#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRMeshTrimWithPlane.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRVisualObject.h"
#include "MRViewer/MRImGuiMeasurementIndicators.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonSchema.h"

namespace
{

OverbiteOverjetPlugin* sInstance{ nullptr };

// Recursively sets ClippedByPlane property. Argument can be nullptr.
static void sSetClippingRecursive( MR::Object* obj, const bool clip, MR::ViewportMask = MR::ViewportMask::all() )
{
    if ( !obj )
    {
        return;
    }

    if ( auto* visualObj = dynamic_cast<MR::VisualObject*>( obj ) )
    {
        visualObj->setVisualizeProperty( clip, MR::VisualizeMaskType::ClippedByPlane, MR::ViewportMask::all() );
    }

    for ( auto& child : obj->children() )
    {
        sSetClippingRecursive( child.get(), clip );
    }
}

} // namespace

class OverbiteTrailModelInterface
{
public:
    virtual ~OverbiteTrailModelInterface() = default;
    virtual MR::Vector3f planeNormal( const float pos ) const = 0;
    virtual MR::Vector3f planeTowardDirection( const float pos ) const = 0;
    virtual MR::Vector3f pivotPoint( const float pos ) const = 0;
    virtual MR::Plane3f cuttingPlane( const float pos ) const
    {
        return MR::Plane3f::fromDirAndPt( planeNormal( pos ), pivotPoint( pos ) );
    }
    virtual float nearest( const MR::Vector3f& point ) = 0;
    virtual void update() = 0;

    static std::shared_ptr<DataModel::Jaw> referenceJaw()
    {
        auto jawPair = DataModel::getActiveJawPair();
        auto jaw = DataModel::getJaw( jawPair, JawType::Lower );
        if ( !jaw )
            jaw = DataModel::getJaw( jawPair, JawType::Upper );

        assert( jaw );

        return jaw;
    }
protected:
    // startOriginTooth/endOriginTooth/selectOriginTooth are used to select start and final teeth
    // for path origination (linear or archform based, depending from current model)
    // there is following logic:
    // we are trying to select canine teeth first as reference points to path
    // if they are not exist, then move to back posteriors
    // if they are not exist too, move over anteriors.

    ToothID startOriginTooth() const
    {
        std::vector prioritezedTeeth = { 33, 23, 34, 24, 35, 25, 36, 26, 37, 27, 38, 28 };
        return selectOriginTooth( prioritezedTeeth );
    }
    ToothID endOriginTooth() const
    {
        std::vector prioritezedTeeth = { 43, 13, 44, 14, 45, 15, 46, 16, 47, 17, 48, 18 };
        return selectOriginTooth( prioritezedTeeth );
    }

    static ToothID selectOriginTooth( const std::vector<int>& teeth )
    {
        const auto& jawPair = DataModel::getActiveJawPair();
        for ( auto id : teeth )
        {
            auto tooth = ToothID::fromFdi( id );
            if ( DataModel::getTooth( jawPair, tooth ) )
            {
                return tooth;
            }
        }
        return ToothID();
    }
};

class MidlineAlignedOverbiteTrailModel : public OverbiteTrailModelInterface
{
public:
    virtual ~MidlineAlignedOverbiteTrailModel() = default;
    virtual MR::Vector3f planeNormal( const float /*pos*/ ) const override
    {
        const auto& jawPair = DataModel::getActiveJawPair();
        const auto jaw = referenceJaw();
        const auto mesialDirectionLocal = cross(
            DataModel::getJawOcclusalDirectionLocal( jawPair, jaw->getJawType() ),
            DataModel::getJawFacialDirectionLocal( jawPair, jaw->getJawType() ) );
        return jaw->worldXf().linearOnly( mesialDirectionLocal ); // mesial as normal
    };

    virtual MR::Vector3f planeTowardDirection( const float /*pos*/ ) const override
    {
        const auto& jawPair = DataModel::getActiveJawPair();
        const auto jaw = referenceJaw();
        return -jaw->worldXf().linearOnly(
            DataModel::getJawFacialDirectionLocal( jawPair, jaw->getJawType() ) ); // facial axis as toward alignment
    };
    virtual MR::Vector3f pivotPoint( const float pos ) const override { return path_( ( pos / 2 ) + 0.5f ); };

    virtual float nearest( const MR::Vector3f& point ) override
    {
        auto projectedPoint = path_.project( point );

        return ( ( projectedPoint - path_.p ).length() / ( path_( 1 ) - path_( 0 ) ).length() - 0.5f ) * 2.f;
    }

    virtual void update() override
    {
        const auto& jawPair = DataModel::getActiveJawPair();
        auto jaw = referenceJaw();

        MR::Vector3f startPoint;
        MR::Vector3f endPoint;

        auto startTooth = startOriginTooth();
        auto endTooth = endOriginTooth();

        if ( !startTooth.isValid() )
        {
            // absolutelly fallback case.
            startPoint = jaw->getWorldBox().min;
        }
        else
        {
            startPoint = DataModel::getTooth( jawPair, startTooth )->getWorldBox().center();
        }

        if ( !endTooth.isValid() )
        {
            // absolutelly fallback case.
            endPoint = jaw->getWorldBox().max;
        }
        else
        {
            endPoint = DataModel::getTooth( jawPair, endTooth )->getWorldBox().center();
        }

        path_ = MR::Line3f( startPoint, ( endPoint - startPoint ) );
    };
private:
    MR::Line3f path_;
};

class ArchformOverbiteTrailModel : public OverbiteTrailModelInterface
{
public:
    virtual ~ArchformOverbiteTrailModel() = default;
    virtual MR::Vector3f planeNormal( const float pos ) const override
    {
        const auto jaw = referenceJaw();
        return jaw->worldXf().linearOnly( -arch()->tangentNorm( control2arch( pos ) ) );
    };
    virtual MR::Vector3f planeTowardDirection( const float pos ) const override
    {
        const auto jaw = referenceJaw();
        // arch always in local coordinates!!!
        return jaw->worldXf().linearOnly( arch()->outerOrthoNorm( control2arch( pos ) ) );
    }

    virtual MR::Vector3f pivotPoint( const float pos ) const override
    {
        const auto jaw = referenceJaw();
        // arch always in local coordinates!!!
        return jaw->worldXf()( ( *arch() )( control2arch( pos ) ) );
    }
    virtual float nearest( const MR::Vector3f& point ) override
    {
        const auto jaw = referenceJaw();
        // arch always in local coordinates!!!
        const auto projectedPoint = arch()->getClosestPoint( jaw->worldXf().inverse()( point ) );
        return arch2control( projectedPoint );
    }

    virtual void update() override
    {
        const auto& jawPair = DataModel::getActiveJawPair();
        const auto& jaw = referenceJaw();
        // A jaw too small to fit an arch has no arch object at all.
        const auto& archObject = DataModel::getArch( jawPair, jaw->getJawType() );
        if ( !archObject )
            return;

        const auto archCurve = archObject->getArchForm();
        assert( archCurve );

        MR::Vector3f startPoint;
        MR::Vector3f endPoint;

        auto startTooth = startOriginTooth();
        auto endTooth = endOriginTooth();

        if ( !startTooth.isValid() )
        {
            // absolutelly fallback case.
            startPoint = jaw->getWorldBox().min;
        }
        else
        {
            startPoint = DataModel::getTooth( jawPair, startTooth )->getWorldBox().center();
        }

        if ( !endTooth.isValid() )
        {
            // absolutelly fallback case.
            endPoint = jaw->getWorldBox().max;
        }
        else
        {
            endPoint = DataModel::getTooth( jawPair, endTooth )->getWorldBox().center();
        }
        // arch always in local coordinates!!!
        constexpr float archCoordLim = 2.f;
        const float first =
            ( archCurve ) ? archCurve->getClosestPoint( jaw->worldXf().inverse()( startPoint ), &archCoordLim ) : 0;
        const float second =
            ( archCurve ) ? archCurve->getClosestPoint( jaw->worldXf().inverse()( endPoint ), &archCoordLim ) : 0;
        startOrigin = std::clamp( std::min( first, second ), 0.f, 1.f );
        endOrigin = std::clamp( std::max( first, second ), 0.f, 1.f );
    };

    static std::shared_ptr<IArchForm> arch()
    {
        const auto& jawPair = DataModel::getActiveJawPair();
        const auto& jaw = referenceJaw();
        const auto& arch = DataModel::getArch( jawPair, jaw->getJawType() );
        if ( arch )
        {
            const auto archCurve = DataModel::getArch( jawPair, jaw->getJawType() )->getArchForm();
            assert( archCurve );
            return archCurve;
        }
        return nullptr;
    }
private:
    float control2arch( const float& pos ) const
    {
        float controlRange = endOrigin - startOrigin;
        return startOrigin + controlRange * pos;
    }

    float arch2control( const float& pos ) const
    {
        float controlRange = endOrigin - startOrigin;

        return ( pos - startOrigin ) / controlRange;
    }

    float startOrigin = 0.f;
    float endOrigin = 1.f;
};

struct OverbiteOverjetDialogStyle : public BaseDialogStyle
{
    // color style
    MR::Color textColor = MR::Color::white();
    MR::Color planeColor = MR::Color::white();
    MR::Color planeBorderColor = MR::Color::white();
    MR::Color goodContourColor = MR::Color::white();
    MR::Color badContourColor = MR::Color::white();
    MR::Color infoColor = MR::Color::white();

    // style and sizes
    float dataRowWidth() const { return scaleScreenPoint( dataRowWidth_ ); };
    float dataRowHeight() const { return scaleScreenPoint( dataRowHeight_ ); };
    float contourWidth() const { return scaleScreenPoint( contourWidth_ ); }
    float planeSize() const { return scaleScreenPoint( planeSize_ ); }

    OverbiteOverjetDialogStyle()
    {
        textColor = MR::Color(
            MLHelpers::getConfig<MR::Color, "technical.Plugins.OverbiteOverjetPlugin.DialogStyle.textColor">() );
        planeColor = MR::Color(
            MLHelpers::getConfig<MR::Color, "technical.Plugins.OverbiteOverjetPlugin.DialogStyle.planeColor">() );
        planeBorderColor = MR::Color(
            MLHelpers::getConfig<MR::Color, "technical.Plugins.OverbiteOverjetPlugin.DialogStyle.planeBorderColor">() );
        goodContourColor = MR::Color(
            MLHelpers::getConfig<MR::Color, "technical.Plugins.OverbiteOverjetPlugin.DialogStyle.goodContourColor">() );
        badContourColor = MR::Color(
            MLHelpers::getConfig<MR::Color, "technical.Plugins.OverbiteOverjetPlugin.DialogStyle.badContourColor">() );
        infoColor = MR::Color(
            MLHelpers::getConfig<MR::Color, "technical.Plugins.OverbiteOverjetPlugin.DialogStyle.infoColor">() );

        dialogWidth_ = MLHelpers::getConfig<float, "technical.Plugins.OverbiteOverjetPlugin.DialogStyle.dialogWidth">();
        dataRowWidth_ =
            MLHelpers::getConfig<float, "technical.Plugins.OverbiteOverjetPlugin.DialogStyle.dataRowWidth">();
        dataRowHeight_ =
            MLHelpers::getConfig<float, "technical.Plugins.OverbiteOverjetPlugin.DialogStyle.dataRowHeight">();
        contourWidth_ =
            MLHelpers::getConfig<float, "technical.Plugins.OverbiteOverjetPlugin.DialogStyle.contourWidth">();

        planeSize_ = MLHelpers::getConfig<float, "technical.Plugins.OverbiteOverjetPlugin.DialogStyle.planeSize">();
    }
protected:
    float dataRowWidth_ = 0.f;
    float dataRowHeight_ = 0.f;
    float contourWidth_ = 0.f;
    float planeSize_ = 0.f;
};

OverbiteOverjetPlugin::OverbiteOverjetPlugin() : PluginParent( "Overbite Overjet" )
{
    sInstance = this;
}

OverbiteOverjetPlugin::~OverbiteOverjetPlugin() noexcept
{
    sInstance = nullptr;
}

OverbiteOverjetPlugin* OverbiteOverjetPlugin::instance()
{
    return sInstance;
}

std::string OverbiteOverjetPlugin::uiNameSource_() const
{
    // Named here and not by a ribbon item, which this one has none of
    return s_tr( "Overbite / Overjet" ) + MR::StateBasePlugin::UINameSuffix();
}

std::string OverbiteOverjetPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable.error();
    if ( const auto checkTeethExist = DataModel::checkBothJawsTeethExist( DataModel::getActiveJawPair() );
         !checkTeethExist )
        return checkTeethExist.error();

    if ( const auto checkScansFacialOcclusalAdjusted = DataModel::checkScansFacialOcclusalAdjusted();
         !checkScansFacialOcclusalAdjusted )
        return checkScansFacialOcclusalAdjusted.error();

    return {};
}

void OverbiteOverjetPlugin::drawDialogContent_( ImGuiContext* )
{
    ImGui::TextColored( convertToIm( style()->textColor ), "%s", _tr( "Slice trail mode" ) );
    int trailMode = ( std::dynamic_pointer_cast<MidlineAlignedOverbiteTrailModel>( trailModel_ ) != nullptr ) ? 0 : 1;
    if ( SI::UI::radioButton( _tr( "Midline aligned" ), &trailMode, 0 ) )
    {
        setTrailMode( false );
    }
    if ( ArchformOverbiteTrailModel::arch() )
    {
        if ( ImGuiHelpers::fitsOnSameLine( _tr( "Arch follow" ) ) )
            ImGui::SameLine();
        if ( SI::UI::radioButton( _tr( "Arch follow" ), &trailMode, 1 ) )
        {
            setTrailMode( true );
        }
    }
    ImGui::NewLine();
    ImGui::Text( "%s", _tr( "Measurement position" ) );
    ImGui::SetNextItemWidth( style_->dialogWidth() - scaleScreenPoint( 30.f ) );
    float pos = planePosition_;
    bool planeUpdateRequired = false;
    if ( MR::UI::drag<MR::NoUnit>( "###overbitetrailpos", pos, 0.01f, -1.0f, 1.0f ) )
    {
        planeUpdateRequired = true;
    }

    if ( SI::UI::checkbox( _tr( "Show Plane" ), &showCuttingPlane ) )
    {
        planeUpdateRequired = true;
    }
    // layout decided before the tooltip: drawing it would clobber the last-item rect
    const bool viewSideFits = ImGuiHelpers::fitsOnSameLine( _tr( "View Other Side" ) );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Show the cutting plane in the scene." ) );
    if ( viewSideFits )
        ImGui::SameLine();
    if ( SI::UI::checkbox( _tr( "View Other Side" ), &cuttingPlaneViewSide ) )
    {
        planeUpdateRequired = true;
    }
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Look at the slice from the other side: the opposite half of the model stays visible." ) );

    if ( SI::UI::checkbox( _tr( "Camera Follows Slice" ), &autoFollowing ) )
    {
        planeUpdateRequired = true;
    }
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Aim the camera so that the slice lies in the screen plane." ) );
    if ( MR::UI::button( _tr( "Default Position" ) ) )
    {
        pos = getDefaultPosition();
        planeUpdateRequired = true;
    }
    if ( planeUpdateRequired )
        updatePlanePosition( pos );
}

void OverbiteOverjetPlugin::preDraw_()
{
    if ( needUpdate_ )
    {
        trailModel_->update();
        updatePlanePosition( planePosition_ );

        needUpdate_ = false;
    }

    MR::ViewportId newViewportId;
    if ( MR::Viewer::instanceRef().viewport_list.size() == 4 )
    {
        newViewportId = MR::Viewer::instanceRef().viewport_list[1].id;
    }
    else
    {
        newViewportId = MR::Viewer::instanceRef().viewport_list[0].id;
    }

    if ( viewport_ != newViewportId )
    {
        setClippingPlaneProperty( false );
        viewport_ = newViewportId;
        trailModel_->update();
        updatePlanePosition( planePosition_ );
        setClippingPlaneProperty( true );
        trackCamera(); // the camera aimed on enable belongs to the previously active viewport
    }
}

void OverbiteOverjetPlugin::postDraw_()
{
    updateVisualization2D();
}

bool OverbiteOverjetPlugin::onSmilePluginEnable_()
{
    viewport_ = viewer->viewport().id;
    // initial
    setClippingPlaneProperty( true );

    auto jawPair = DataModel::getActiveJawPair();
    bool setDefault = true;
    if ( jawPair )
    {
        auto serializedValue = jawPair->getOverbiteOverjetAnalysis();
        if ( serializedValue )
        {
            setTrailMode( serializedValue->isArchMode );
            planePosition_ = serializedValue->position;
            setDefault = false;
        }
    }

    if ( setDefault )
    {
        setTrailMode( false );
        planePosition_ = getDefaultPosition();
    }

    createPlane();
    updatePlanePosition( planePosition_ );

    return true;
}

void OverbiteOverjetPlugin::visibilityOnEnable_()
{
    // hide unnecessary 3D objects from scene
    Visibility::setOriginalScansVisible( false, DataModel::getActiveJawPair() );
    Visibility::setJawScansVisible( false, DataModel::getActiveJawPair() );
    Visibility::setGingivaScansVisible( false, DataModel::getActiveJawPair() );
    Visibility::setCrownsTreesVisible( false, DataModel::getActiveJawPair() );
    Visibility::setArchesVisible( false, DataModel::getActiveJawPair() );

    // and show valueable
    Visibility::setTeethTreesVisible( true, DataModel::getActiveJawPair() );
}

void OverbiteOverjetPlugin::connectDataOnEnable_()
{
    // subscribe on events to track teeth pos changes
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            // JawXfChanged: bite jump moves the jaw alone, so no tooth reports a move of its own
            if ( event.type() == Event::Type::TeethXfChanged || event.type() == Event::Type::JawPairChanged ||
                 event.type() == Event::Type::StageChanged || event.type() == Event::Type::TeethMeshChanged ||
                 event.type() == Event::Type::JawXfChanged )
            {
                // When setting stage this callback is sent for each tooth
                // We should do recalculations once for all.
                needUpdate_ = true;
            }
        } );
}

bool OverbiteOverjetPlugin::onSmilePluginDisable_()
{
    setClippingPlaneProperty( false );

    removePlane();

    return true;
}

void OverbiteOverjetPlugin::setCameraOnEnable_()
{
    trackCamera();
}

void OverbiteOverjetPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

bool OverbiteOverjetPlugin::onMouseDown_( MR::MouseButton /*btn*/, int /*modifiers*/ )
{
    return false;
}

void OverbiteOverjetPlugin::createDialogStyle_()
{
    style_ = std::make_unique<OverbiteOverjetDialogStyle>();
}

float OverbiteOverjetPlugin::getDefaultPosition() const
{
    auto jawPair = DataModel::getActiveJawPair();
    std::vector initialTeeth = { 11, 21, 41, 31 };

    for ( auto fdi : initialTeeth )
    {
        auto crown = DataModel::getTooth( jawPair, ToothID::fromFdi( fdi ) );

        if ( crown )
        {
            auto toothCenter = crown->getWorldBox().center();
            return trailModel_->nearest( toothCenter );
        }
    }
    return 0.0f; // fallback
}

void OverbiteOverjetPlugin::createPlane()
{
    removePlane();

    auto jawPair = DataModel::getActiveJawPair();
    auto lowerJaw = DataModel::getJaw( jawPair, JawType::Lower );
    auto upperJaw = DataModel::getJaw( jawPair, JawType::Upper );

    MR::Vector3f pivotPoint = trailModel_->pivotPoint( this->planePosition_ );

    auto createBorder = [&]( const MR::Color& color, float width )
    {
        auto line = std::make_shared<MR::ObjectLines>();
        line->setAncillary( true );
        line->setFrontColor( color, false );
        line->setLineWidth( 1.5f );
        line->setVisualizeProperty( false, MR::VisualizeMaskType::DepthTest, viewport_ );

        auto activePolyline = std::make_shared<MR::Polyline3>();
        float halfWidth = width / 2;
        std::array<MR::Vector3f, 5> points = {
            MR::Vector3f{ -halfWidth, -halfWidth, 0.f }, MR::Vector3f{ halfWidth, -halfWidth, 0.f },
            MR::Vector3f{ halfWidth, halfWidth, 0.f }, MR::Vector3f{ -halfWidth, halfWidth, 0.f },
            MR::Vector3f{ -halfWidth, -halfWidth, 0.f } };

        activePolyline->addFromPoints( points.data(), points.size(), false );
        line->setPolyline( activePolyline );

        return line;
    };

    // create base object holder
    auto plane = std::make_shared<MR::ObjectMesh>();

    plane->setAncillary( true );
    plane->setFrontColor( style()->planeColor, false );
    plane->setBackColor( style()->planeColor );
    plane->setPickable( false );
    plane->setFlatShading( true );
    plane->setVisible( false );
    plane->setVisible( showCuttingPlane, viewport_ );
    plane->setVisualizeProperty( false, MR::VisualizeMaskType::DepthTest, viewport_ );
    plane->setName( "overBiteOverJet_cuttingPlane" );

    float width = 40.f;

    MR::Matrix3f identity =
        MR::Matrix3f::fromColumns( MR::Vector3f::plusX(), MR::Vector3f::plusY(), MR::Vector3f::plusZ() );
    MR::Vector3f xT = trailModel_->planeNormal( planePosition_ ).normalized();
    MR::Vector3f yT = trailModel_->planeTowardDirection( planePosition_ ).normalized();
    MR::Vector3f zT = MR::cross( xT, yT );

    MR::Matrix3f mT = MR::Matrix3f::fromColumns( xT, yT, zT );

    MR::Matrix3f rT = mT * identity.inverse();

    MR::Matrix3f verticalRotMatrix = MR::Matrix3f::rotation( MR::Vector3f::plusY(), (float)MR::PI / 2 );
    auto planeXform = MR::AffineXf3f::translation( pivotPoint ) * MR::AffineXf3f::linear( rT ) *
        MR::AffineXf3f::linear( verticalRotMatrix );

    auto rotMesh = MR::makePlane();
    for ( auto& p : rotMesh.points )
        p *= width;

    plane->addChild( createBorder( style()->planeBorderColor, width ) );
    plane->setMesh( std::make_shared<MR::Mesh>( rotMesh ) );

    cuttingPlane_ = plane;
    cuttingPlane_->setXf( planeXform );
    MR::SceneRoot::get().addChild( cuttingPlane_ );
}

void OverbiteOverjetPlugin::removePlane()
{
    if ( cuttingPlane_ )
    {
        cuttingPlane_->parent()->removeChild( cuttingPlane_ );
        cuttingPlane_ = nullptr;
    }

    if ( measurementVisualization_ )
    {
        measurementVisualization_->parent()->removeChild( measurementVisualization_ );
        measurementVisualization_ = nullptr;
    }
}

void OverbiteOverjetPlugin::setTrailMode( bool archMode )
{
    if ( archMode && ArchformOverbiteTrailModel::arch() )
        trailModel_ = std::make_shared<ArchformOverbiteTrailModel>();
    else
        trailModel_ = std::make_shared<MidlineAlignedOverbiteTrailModel>();

    trailModel_->update();
    updatePlanePosition( planePosition_ );
}

MR::Vector3f OverbiteOverjetPlugin::sliceViewDirection() const
{
    const MR::Plane3f viewPlane = cuttingPlaneViewSide ? trailModel_->cuttingPlane( planePosition_ )
                                                       : -trailModel_->cuttingPlane( planePosition_ );
    return -viewPlane.n;
}

void OverbiteOverjetPlugin::trackCamera()
{
    const auto dir = sliceViewDirection();
    const auto up = CameraUtils::CameraDirection::getLeftView().up;
    const float cameraOffset = 10.f;

    // everything else (clipping, plane, 2D overlay) lives in viewport_, so aim that one — the active
    // viewport follows the mouse and in a quad layout is not the one showing the slice
    CameraUtils::setCamera( viewport_, dir, up, CameraUtils::defaultCameraFitScale() );
    auto cameraTranslation = viewer->viewport( viewport_ ).getParameters().cameraTranslation;
    cameraTranslation -= dir * cameraOffset;
    viewer->viewport( viewport_ ).setCameraTranslation( cameraTranslation );
}

void OverbiteOverjetPlugin::aimCameraAtSlice()
{
    // refit and camera offset are relative to the current camera, so they would drift it every drag frame
    CameraUtils::setCameraDirection( viewport_, sliceViewDirection(), CameraUtils::CameraDirection::getLeftView().up );
}

void OverbiteOverjetPlugin::updatePlanePosition( const float position, bool force )
{
    if ( planePosition_ != position || force )
    {
        planePosition_ = position;

        createPlane();
        updateMeasurement();

        MR::Viewport::Parameters params = viewer->viewport( viewport_ ).getParameters();
        if ( cuttingPlaneViewSide )
            params.clippingPlane = trailModel_->cuttingPlane( planePosition_ );
        else
            params.clippingPlane = -trailModel_->cuttingPlane( planePosition_ );

        viewer->viewport( viewport_ ).setParameters( params );

        if ( autoFollowing )
            aimCameraAtSlice();
    }
}

void OverbiteOverjetPlugin::setClippingPlaneProperty( bool enableClipping )
{
    auto jawPair = DataModel::getActiveJawPair();
    sSetClippingRecursive( jawPair.get(), enableClipping );
}

void OverbiteOverjetPlugin::measure(
    std::vector<OverbiteOverjetPlugin::AnalysisResult>& result, const MR::Plane3f& planeOfMeasurement,
    size_t measuresLimit /*= 1*/, OverbiteOverjetPlugin::AnalysisVisualizationData* visualization )
{
    // first of all, find teeth pair which is intersected by given plane
    result.clear();
    auto jawPair = DataModel::getActiveJawPair();
    const auto& occlusalDir = DataModel::getGlobalOcclusalDirection();
    auto occlusalPlane = MR::Plane3f::fromDirAndPt( occlusalDir, { 0, 0, 0 } );

    const DentalContainer<std::shared_ptr<DataModel::Tooth>> teeth =
        DataModel::getTeethPresented( jawPair, AppUtils::getCurrentStage(), JawType::Unknown );
    std::vector<ToothID> probableIntersectedTeeth;

    for ( auto tooth : teeth )
    {
        if ( !tooth.id().isIncisor() )
            continue;

        // rough check - whether bounding box is crossed by intersection plane
        MR::Box3f bb = tooth.value()->getWorldBox();
        int samesideCount = 0;
        for ( auto& corner : MR::getCorners( bb ) )
        {
            samesideCount += planeOfMeasurement.distance( corner ) > 0 ? 1 : -1;
        }
        if ( std::abs( samesideCount ) != 8 )
            probableIntersectedTeeth.push_back( tooth.id() );
    }
    std::map<ToothID, std::vector<MR::Vector3f>> contours;
    std::map<JawType, std::vector<ToothID>> teethWithContours;

    for ( auto& pt : probableIntersectedTeeth )
    {
        std::shared_ptr<DataModel::Tooth> tooth = DataModel::getTooth( jawPair, pt );
        const MR::Mesh& toothMesh = *tooth->meshPtr();
        const MR::AffineXf3f worldXf = tooth->worldXf();
        const MR::AffineXf3f worldXfInv = worldXf.inverse();
        MR::Plane3f planeTransformed = MR::transformed( planeOfMeasurement, worldXfInv );
        MR::PlaneSections sections = MR::extractPlaneSections( toothMesh, planeTransformed );

        for ( auto& section : sections )
        {
            std::vector<MR::Vector3f> points;
            points.reserve( section.size() );

            for ( const auto& s : section )
            {
                points.emplace_back( worldXf( toothMesh.edgePoint( s ) ) );
            }
            contours[pt] = std::move( points );
            teethWithContours[pt.jawType()].push_back( pt );
        }
    }
    // match teeth pairs for analysis
    std::vector<std::pair<ToothID, ToothID>> toothPairs;
    auto pairedTooth = [&toothPairs]( const ToothID tooth )
    {
        for ( const auto& pair : toothPairs )
            if ( pair.first == tooth || pair.second == tooth )
                return true;

        return false;
    };

    auto upperTeethWithCountours = teethWithContours.find( JawType::Upper );
    auto lowerTeethWithCountours = teethWithContours.find( JawType::Lower );
    // dummy matching strategy as first attempt
    if ( upperTeethWithCountours != teethWithContours.end() && lowerTeethWithCountours != teethWithContours.end() )
    {
        for ( auto& upperTooth : upperTeethWithCountours->second )
        {
            for ( auto& lowerTooth : lowerTeethWithCountours->second )
            {
                toothPairs.push_back( std::make_pair( upperTooth, lowerTooth ) );
            }
        }
    }

    // analyse teeth pairs
    for ( const auto& toothPair : toothPairs )
    {
        const auto& upperContour = contours[toothPair.first];
        const auto& lowerContour = contours[toothPair.second];

        AnalysisResult pairAnalysisResult;
        pairAnalysisResult.upperTooth = toothPair.first;
        pairAnalysisResult.lowerTooth = toothPair.second;
        MR::Vector3f upperLowestPoint = *upperContour.begin();
        MR::Vector3f lowerUpperPoint = *lowerContour.begin();

        float upperLowestDistance = FLT_MAX;
        float lowerUpperDistance = -FLT_MAX;

        for ( const auto& upperPoint : upperContour )
        {
            const auto distance = occlusalPlane.distance( upperPoint );
            if ( distance < upperLowestDistance )
            {
                upperLowestDistance = distance;
                upperLowestPoint = upperPoint;
            }
        }

        for ( const auto& lowerPoint : lowerContour )
        {
            const auto distance = occlusalPlane.distance( lowerPoint );
            if ( distance > lowerUpperDistance )
            {
                lowerUpperDistance = distance;
                lowerUpperPoint = lowerPoint;
            }
        }

        MR::Plane3f upperLowestPlane = MR::Plane3f::fromDirAndPt( occlusalPlane.n, upperLowestPoint );
        MR::Plane3f lowerUpperPlane = MR::Plane3f::fromDirAndPt( occlusalPlane.n, lowerUpperPoint );

        pairAnalysisResult.overjetLine = std::make_pair( lowerUpperPoint, lowerUpperPlane.project( upperLowestPoint ) );

        pairAnalysisResult.overbiteLine =
            std::make_pair( lowerUpperPoint, upperLowestPlane.project( lowerUpperPoint ) );

        result.push_back( pairAnalysisResult );
        if ( result.size() == measuresLimit )
            break;
    }

    // prepare data for visualization, if requried
    if ( visualization )
    {
        visualization->badContours.clear();
        visualization->goodContours.clear();
        for ( auto& [tooth, contour] : contours )
        {
            bool isBadRegion = !pairedTooth( tooth );
            if ( !isBadRegion )
            {
                isBadRegion = true;
                for ( const auto& measurement : result )
                {
                    isBadRegion = ( measurement.lowerTooth != tooth ) && ( measurement.upperTooth != tooth );
                    if ( isBadRegion == false )
                        break;
                }
            }

            if ( isBadRegion )
            {
                // fill unmatched contours for visualization
                visualization->badContours.push_back( contour );
            }
            else
            {
                // fill matched contours for visualization
                visualization->goodContours.push_back( contour );
            }
        }
    }
}

void OverbiteOverjetPlugin::updateMeasurement()
{
    measure( results_, trailModel_->cuttingPlane( planePosition_ ), 1, &visualization_ );

    if ( !results_.empty() )
    {
        const auto& result = results_[0];
        const auto& jawPair = DataModel::getActiveJawPair();
        DataModel::OverbiteOverjetAnalysis serializedResult;
        serializedResult.isArchMode =
            std::dynamic_pointer_cast<MidlineAlignedOverbiteTrailModel>( trailModel_ ) == nullptr;
        serializedResult.lowerTooth = result.lowerTooth;
        serializedResult.upperTooth = result.upperTooth;
        serializedResult.position = planePosition_;
        serializedResult.overbiteStartPoint = result.overbiteLine.first;
        serializedResult.overbiteEndPoint = result.overbiteLine.second;
        serializedResult.overjetStartPoint = result.overjetLine.first;
        serializedResult.overjetEndPoint = result.overjetLine.second;
        serializedResult.overbiteValue = result.overbiteValue();
        serializedResult.overjetValue = result.overjetValue();
        jawPair->setOverbiteOverjetAnalysis( serializedResult );
    };
    updateContoursVisualization();
}

void OverbiteOverjetPlugin::updateContoursVisualization()
{
    if ( measurementVisualization_ )
        measurementVisualization_->parent()->removeChild( measurementVisualization_ );

    measurementVisualization_ = std::make_shared<MR::ObjectMesh>();

    measurementVisualization_->setAncillary( true );
    measurementVisualization_->setFrontColor( style()->goodContourColor, false );
    measurementVisualization_->setBackColor( style()->goodContourColor );
    measurementVisualization_->setPickable( false );
    measurementVisualization_->setFlatShading( true );
    measurementVisualization_->setVisible( false );
    measurementVisualization_->setVisible( true, viewport_ );
    measurementVisualization_->setVisualizeProperty( false, MR::VisualizeMaskType::DepthTest, viewport_ );
    measurementVisualization_->setName( "overBiteOverJet_curvesVisualization" );

    auto makeVisuzalization = [&]( const std::vector<MR::Vector3f>& contour, const MR::Color& color )
    {
        auto contourViz = std::make_shared<MR::ObjectLines>();
        contourViz->setAncillary( true );
        contourViz->setFrontColor( color, false );
        contourViz->setLineWidth( style()->contourWidth() );
        contourViz->setVisualizeProperty( false, MR::VisualizeMaskType::DepthTest, viewport_ );

        auto activePolyline = std::make_shared<MR::Polyline3>();
        activePolyline->addFromPoints( contour.data(), contour.size(), false );
        contourViz->setPolyline( activePolyline );
        measurementVisualization_->addChild( contourViz );
    };

    for ( const auto& contour : visualization_.goodContours )
        makeVisuzalization( contour, style()->goodContourColor );

    for ( const auto& contour : visualization_.badContours )
        makeVisuzalization( contour, style()->badContourColor );
    MR::SceneRoot::get().addChild( measurementVisualization_ );
}

void OverbiteOverjetPlugin::updateVisualization2D()
{
    size_t analysisNumber = 1;
    MR::ImGuiMeasurementIndicators::Params params;
    params.colorMain = style()->infoColor;
    params.colorText = style()->infoColor;

    MR::ImGuiMeasurementIndicators::Params axisParams;
    axisParams.colorMain = style()->infoColor;
    axisParams.width = 0.2f;

    for ( const auto& analysis : results_ )
    {
        auto jaw = OverbiteTrailModelInterface::referenceJaw();

        std::string overbiteText = fmt::format( "{:.2f} mm", analysis.overbiteValue() );
        std::string overjetText = fmt::format( "{:.2f} mm", analysis.overjetValue() );
        if ( results_.size() > 1 )
        {
            overbiteText = fmt::format( "#{}: {}", analysisNumber, overbiteText );
            overjetText = fmt::format( "#{}: {}", analysisNumber, overjetText );
        }

        // points in global coordinates !!!
        const auto& obStart = analysis.overbiteLine.first;
        const auto& obEnd = analysis.overbiteLine.second;

        const auto& ojStart = analysis.overjetLine.first;
        const auto& ojEnd = analysis.overjetLine.second;

        const auto distantPoint = ojStart + ( ( ojEnd - ojStart ) + ( obEnd - obStart ) );

        MR::ImGuiMeasurementIndicators::Text overbiteLabel = overbiteText;
        // overbiteLabel.defaultFont = ImGui::GetFont(); // Use font from current style
        MR::ImGuiMeasurementIndicators::Text overjetLabel = overjetText;
        // overbiteLabel.defaultFont = ImGui::GetFont(); // Use font from current style

        MR::ImGuiMeasurementIndicators::line(
            MR::ImGuiMeasurementIndicators::Element::both, axisParams,
            transformToScreenCoords( viewer->viewport( viewport_ ), obStart ),
            transformToScreenCoords( viewer->viewport( viewport_ ), obEnd ) );

        MR::ImGuiMeasurementIndicators::line(
            MR::ImGuiMeasurementIndicators::Element::both, axisParams,
            transformToScreenCoords( viewer->viewport( viewport_ ), ojStart ),
            transformToScreenCoords( viewer->viewport( viewport_ ), ojEnd ) );

        MR::ImGuiMeasurementIndicators::distance(
            MR::ImGuiMeasurementIndicators::Element::both, params,
            transformToScreenCoords( viewer->viewport( viewport_ ), obEnd ),
            transformToScreenCoords( viewer->viewport( viewport_ ), distantPoint ), overjetLabel );

        MR::ImGuiMeasurementIndicators::distance(
            MR::ImGuiMeasurementIndicators::Element::both, params,
            transformToScreenCoords( viewer->viewport( viewport_ ), ojEnd ),
            transformToScreenCoords( viewer->viewport( viewport_ ), distantPoint ), overbiteLabel );

        analysisNumber++;
    }
}

std::shared_ptr<OverbiteOverjetDialogStyle> OverbiteOverjetPlugin::style() const
{
    return std::dynamic_pointer_cast<OverbiteOverjetDialogStyle>( style_ );
}

MR_REGISTER_RIBBON_ITEM( OverbiteOverjetPlugin )
