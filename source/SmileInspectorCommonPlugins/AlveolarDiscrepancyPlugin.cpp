#include "AlveolarDiscrepancyPlugin.h"

#include "GuiViewPortLimitation.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIUtils.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DataModelCheckers.h"

#include "DentalGeometry/ToothLandmarkUtils.h"

#include "Geometry/MeshGeometryUtils.h"

#include "MRCommonPlugins/ViewerButtons/MRSceneControlMenuItems.h"

#include "MRMesh/MRExtractIsolines.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRPolyline.h"
#include "MRViewer/MRImGuiMeasurementIndicators.h"
#include "MRViewer/MRRibbonSchema.h"

namespace
{

AlveolarDiscrepancyPlugin* sInstance{ nullptr };

} // namespace

AlveolarDiscrepancyPlugin::AlveolarDiscrepancyPlugin() : PluginParent( "Alveolar Discrepancy" )
{
    sInstance = this;
}

AlveolarDiscrepancyPlugin::~AlveolarDiscrepancyPlugin() noexcept
{
    sInstance = nullptr;
}

AlveolarDiscrepancyPlugin* AlveolarDiscrepancyPlugin::instance()
{
    return sInstance;
}

std::string AlveolarDiscrepancyPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable.error();

    const auto& jawPair = DataModel::getActiveJawPair();
    if ( const auto checkTeethExist = DataModel::checkTeethExists( jawPair ); !checkTeethExist )
        return checkTeethExist.error();

    if ( const auto checkScansFacialOcclusalAdjusted = DataModel::checkScansFacialOcclusalAdjusted();
         !checkScansFacialOcclusalAdjusted )
        return checkScansFacialOcclusalAdjusted.error();

    return "";
}

void AlveolarDiscrepancyPlugin::preDraw_()
{
    alveolarDiscrepancyCalculator_->processQueuedChanges();
}

void AlveolarDiscrepancyPlugin::drawDialogContent_( ImGuiContext* )
{
    const std::map<JawType, AlveolarDiscrepancyCalculator::AlveolarData>& dataMap =
        alveolarDiscrepancyCalculator_->getCalculatedData();

    for ( const auto& [jawType, alveolarData] : dataMap )
    {
        if ( !alveolarData.measured )
            continue;
        // toString() returns an internal magic_enum id; reuse the existing labels, colon added here
        MR::UI::transparentText( "%s:", jawType == JawType::Upper ? _tr( "Upper jaw" ) : _tr( "Lower jaw" ) );
        ImGui::Text( "%s: %.2f", _tr( "Required length" ), alveolarData.requiredLength );
        ImGui::Text( "%s: %.2f", _tr( "Available length" ), alveolarData.availableLength );
        ImGui::Text( "%s (%.2f)", alveolarData.diagnosis.c_str(), alveolarData.delta );
    }
}

void AlveolarDiscrepancyPlugin::postDraw_()
{
    updateVisualization2D_();
}

void AlveolarDiscrepancyPlugin::visibilityOnEnable_()
{
    Visibility::setOriginalScansVisible( false, DataModel::getActiveJawPair() );
    Visibility::setJawScansVisible( false, DataModel::getActiveJawPair() );
    Visibility::setGingivaScansVisible( false, DataModel::getActiveJawPair() );
    Visibility::setCrownsTreesVisible( false, DataModel::getActiveJawPair() );
    Visibility::setArchesVisible( false, DataModel::getActiveJawPair() );

    Visibility::setTeethTreesVisible( true, DataModel::getActiveJawPair() );
}

void AlveolarDiscrepancyPlugin::viewportOnEnable_()
{
    const auto plugin2horView =
        MR::RibbonSchemaHolder::schema()
            .items[ImGuiHelpers::isCompactMode() ? "Horizontal Viewports" : "Vertical Viewports"]
            .item;
    plugin2horView->action();
}

bool AlveolarDiscrepancyPlugin::onSmilePluginEnable_()
{
    alveolarDiscrepancyCalculator_ = AlveolarDiscrepancyCalculator::getSharedCalculator();
    return true;
}

bool AlveolarDiscrepancyPlugin::onSmilePluginDisable_()
{
    alveolarDiscrepancyCalculator_.reset();
    return true;
}

void AlveolarDiscrepancyPlugin::updateVisualization2D_()
{
    const auto& jawPair = DataModel::getActiveJawPair();

    ImDrawList* const drawList = ImGui::GetBackgroundDrawList();
    MR::ImGuiMeasurementIndicators::Params requiredParams;
    requiredParams.list = drawList;
    requiredParams.colorMain = MR::Color::red();

    MR::ImGuiMeasurementIndicators::Params availableParams;
    availableParams.list = drawList;
    availableParams.colorMain = MR::Color::green();

    const std::map<JawType, AlveolarDiscrepancyCalculator::AlveolarData>& dataMap =
        alveolarDiscrepancyCalculator_->getCalculatedData();

    for ( const MR::Viewport& viewport : viewer->viewport_list )
    {
        HelpersUI::LimitImGuiToViewport limit( viewport, { drawList } );

        for ( const auto& [jawType, data] : dataMap )
        {
            if ( !data.measured || !Visibility::isJawVisible( jawPair, jawType, viewport.id ) )
                continue;
            // points are in jaw's frame
            const auto jaw = DataModel::getJaw( jawPair, jawType );
            const MR::AffineXf3f jawXf = jaw ? jaw->worldXf() : MR::AffineXf3f{};

            for ( const auto& [tid, pair] : data.landmarksMap )
            {
                const auto tooth = DataModel::getTooth( jawPair, tid );
                if ( !pair || !tooth || !tooth->globalVisibility( viewport.id ) )
                    continue;

                MR::ImGuiMeasurementIndicators::line(
                    MR::ImGuiMeasurementIndicators::Element::both, requiredParams,
                    transformToScreenCoords( viewport, jawXf( pair->mesialPoint ) ),
                    transformToScreenCoords( viewport, jawXf( pair->distalPoint ) ) );
            }

            if ( data.pointsToCompareWith.size() > 1 )
            {
                for ( auto it = data.pointsToCompareWith.begin(); std::next( it ) != data.pointsToCompareWith.end();
                      ++it )
                {
                    MR::ImGuiMeasurementIndicators::line(
                        MR::ImGuiMeasurementIndicators::Element::both, availableParams,
                        transformToScreenCoords( viewport, jawXf( *it ) ),
                        transformToScreenCoords( viewport, jawXf( *std::next( it ) ) ) );
                }
            }
            else
            {
                // EK: possible, not an error
                Logs::warn( "AlveolarDiscrepancyPlugin:: Not enough comparing points to draw the 2D-line." );
            }
        }
    }
}

MR_REGISTER_RIBBON_ITEM( AlveolarDiscrepancyPlugin )
