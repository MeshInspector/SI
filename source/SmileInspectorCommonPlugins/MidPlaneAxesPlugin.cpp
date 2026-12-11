#include "MidPlaneAxesPlugin.h"

#include "DataModelUtils/DataModelCheckers.h"

#include "MRMesh/MRArrow.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRSystemPath.h"
#include "MRSymbolMesh/MRObjectLabel.h"
#include "MRViewer/MRRibbonRegisterItem.h"

namespace
{

static MidPlaneAxesPlugin* sInstance{ nullptr };

struct MidPlaneAxesGraphicsOptions
{
    MR::Vector4i midPlaneColor;
    MR::Vector4i midPlaneBorderColor;
    bool highlightBorders = false;
    int circlePlanePointsCount = 0;
    MR::Vector4i occlusalAxisColor;
    MR::Vector4i facialAxisColor;
    float axesLengthQuotient = FLT_MAX;
    float axesThicknessQuotient = FLT_MAX;
    float axesConeSizeQuotient = FLT_MAX;
    float axesConeRadiusQuotient = FLT_MAX;

    MLHELPERS_REFLECTED ( ("OcclusalAxisColor", occlusalAxisColor)
                          ("FacialAxisColor", facialAxisColor)
                          ("AxesLengthQuotient", axesLengthQuotient)
                          ("AxesThicknessQuotient", axesThicknessQuotient)
                          ("AxesConeSizeQuotient", axesConeSizeQuotient)
                          ("AxesConeRadiusQuotient", axesConeRadiusQuotient) )
};

static const MidPlaneAxesGraphicsOptions& getMidPlaneAxesGraphicsOptions()
{
    return MLHelpers::getConfig<MidPlaneAxesGraphicsOptions, "technical.Plugins.MidPlaneAxesPlugin.GraphicsOptions">();
}

} // namespace

MidPlaneAxesPlugin::MidPlaneAxesPlugin() : PluginParent( "Show Midplane Axes" )
{
    sInstance = this;
}

MidPlaneAxesPlugin::~MidPlaneAxesPlugin()
{
    sInstance = {};
}

MidPlaneAxesPlugin* MidPlaneAxesPlugin::instance()
{
    return sInstance;
}

bool MidPlaneAxesPlugin::onSmilePluginEnable_()
{
    const MidPlaneAxesGraphicsOptions& options = getMidPlaneAxesGraphicsOptions();

    // This is how we want jaws to be articulated.
    // Values do not change while application is active.
    const MR::Vector3f& globalOcclusal = DataModel::getGlobalOcclusalDirection();
    const MR::Vector3f& globalFacial = DataModel::getGlobalFacialDirection();

    auto makeArrow = [&options]( const MR::Color& arrowColor, const MR::Vector3f& axisDir, const std::string& axisName )
    {
        const float radius =
            MLHelpers::getConfig<float, "technical.Plugins.MidPlanePlugin.GraphicsOptions.MidPlaneRadius">();
        const float arrowLength = radius * options.axesLengthQuotient;
        const float arrowThickness = options.axesThicknessQuotient * arrowLength;
        const float arrowConeSize = options.axesConeSizeQuotient * arrowLength;
        const float arrowConeRadius = options.axesConeRadiusQuotient * arrowLength;

        const MR::Vector3f axisEndPoint = arrowLength * axisDir;
        std::shared_ptr<MR::ObjectMesh> arrowGfx = std::make_shared<MR::ObjectMesh>();
        arrowGfx->setMesh(
            std::make_shared<MR::Mesh>(
                MR::makeArrow( MR::Vector3f(), axisEndPoint, arrowThickness, arrowConeRadius, arrowConeSize ) ) );
        arrowGfx->setFrontColor( arrowColor, false );
        arrowGfx->setAncillary( true );
        arrowGfx->setPickable( false );

        std::shared_ptr<MR::ObjectLabel> labelGfx = std::make_shared<MR::ObjectLabel>();
        MR::PositionedText txtOcclusal;
        txtOcclusal.position = axisEndPoint;
        txtOcclusal.text = axisName;
#ifdef VIEWER_ONLY
        labelGfx->setFontPath( Utils::Platform::findFontFile( u8"NotoSans-Regular.ttf" ) );
#endif
        labelGfx->setLabel( txtOcclusal );
        labelGfx->setVisualizeProperty( false, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
        labelGfx->setVisualizeProperty( true, MR::LabelVisualizePropertyType::Contour, MR::ViewportMask::all() );
        labelGfx->setAncillary( true );
        labelGfx->setPickable( false );

        arrowGfx->addChild( labelGfx );
        return arrowGfx;
    };

    MR::Color occlusalArrowColor = MR::Color( options.occlusalAxisColor );
    occlusalArrowGfx_ = makeArrow( occlusalArrowColor, globalOcclusal, "Cranium" );

    MR::Color facialArrowColor = MR::Color( options.facialAxisColor );
    facialArrowGfx_ = makeArrow( facialArrowColor, globalFacial, "Face" );

    MR::SceneRoot::get().addChild( occlusalArrowGfx_ );
    MR::SceneRoot::get().addChild( facialArrowGfx_ );
    return true;
}

bool MidPlaneAxesPlugin::onSmilePluginDisable_()
{
    occlusalArrowGfx_->detachFromParent();
    occlusalArrowGfx_.reset();

    facialArrowGfx_->detachFromParent();
    facialArrowGfx_.reset();

    return true;
}

std::string MidPlaneAxesPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();

    return {};
}

MR_REGISTER_RIBBON_ITEM( MidPlaneAxesPlugin )
