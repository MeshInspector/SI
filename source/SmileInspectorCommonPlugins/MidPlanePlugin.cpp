#include "MidPlanePlugin.h"

#include "CirclePlaneGraphics.h"

#include "DataModelUtils/DataModelCheckers.h"

#include "MRMesh/MRSceneRoot.h"
#include "MRViewer/MRRibbonRegisterItem.h"

namespace
{

static MidPlanePlugin* sInstance{ nullptr };

struct MidPlaneGraphicsOptions
{
    float midPlaneRadius = FLT_MAX;
    MR::Vector4i midPlaneColor;
    MR::Vector4i midPlaneBorderColor;
    bool highlightBorders = false;
    int circlePlanePointsCount = 0;

    MLHELPERS_REFLECTED ( ("MidPlaneRadius", midPlaneRadius) ("MidPlaneColor", midPlaneColor)
                          ("MidPlaneBorderColor", midPlaneBorderColor) ("HighlightBorders", highlightBorders)
                          ("CirclePlanePointsCount", circlePlanePointsCount) )
};

static const MidPlaneGraphicsOptions& getMidPlaneGraphicsOptions()
{
    return MLHelpers::getConfig<MidPlaneGraphicsOptions, "technical.Plugins.MidPlanePlugin.GraphicsOptions">();
}
} // namespace

MidPlanePlugin::MidPlanePlugin() : PluginParent( "Show Midplane" )
{
    sInstance = this;
}

MidPlanePlugin::~MidPlanePlugin()
{
    sInstance = {};
}

MidPlanePlugin* MidPlanePlugin::instance()
{
    return sInstance;
}

bool MidPlanePlugin::onSmilePluginEnable_()
{
    const MidPlaneGraphicsOptions& options = getMidPlaneGraphicsOptions();
    CirclePlaneGraphics::Params params;
    params.radius = options.midPlaneRadius;
    params.pointsCount = options.circlePlanePointsCount;
    params.highlightBorder = options.highlightBorders;
    params.colors.color = MR::Color( options.midPlaneColor );
    params.colors.borderColor = MR::Color( options.midPlaneBorderColor );
    midPlaneGfx_ = std::make_shared<CirclePlaneGraphics>( params );

    // This is how we want jaws to be articulated.
    // Values do not change while application is active.
    const MR::Vector3f& globalOcclusal = DataModel::getGlobalOcclusalDirection();
    const MR::Vector3f& globalFacial = DataModel::getGlobalFacialDirection();
    const MR::Vector3f globalCenter; // just zero
    midPlaneGfx_->setPosition( globalCenter, MR::cross( globalFacial, globalOcclusal ) );

    MR::SceneRoot::get().addChild( midPlaneGfx_ );
    return true;
}

bool MidPlanePlugin::onSmilePluginDisable_()
{
    midPlaneGfx_->detachFromParent();
    midPlaneGfx_.reset();

    return true;
}

std::string MidPlanePlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();

    return {};
}

MR_REGISTER_RIBBON_ITEM( MidPlanePlugin )
