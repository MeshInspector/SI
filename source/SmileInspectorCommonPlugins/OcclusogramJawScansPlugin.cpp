#include "OcclusogramJawScansPlugin.h"

#include "Gui2D.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIUtils.h"

#include "SmileInspectorBasicUtils/ScansColoringComputer.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/Threading.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRViewer/MRPalette.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonSchema.h"
#include "MRViewer/MRViewer.h"

namespace
{

OcclusogramJawScansPlugin* sInstance{ nullptr };

MR::FaceColors vertColorsToFaceColors(
    const MR::VertColors& vertColors, const MR::MeshTopology& topo, const MR::Color& defaultColor )
{
    MR::FaceColors faceColors( topo.faceSize(), defaultColor );

    MR::BitSetParallelFor(
        topo.getValidFaces(),
        [&]( const MR::FaceId f )
        {
            MR::ThreeVertIds tv;
            topo.getTriVerts( f, tv );
            faceColors[f] = vertColors[tv[0]] / 3.f + vertColors[tv[1]] / 3.f + vertColors[tv[2]] / 3.f;
        } );

    return faceColors;
}

} // namespace

OcclusogramJawScansPlugin::OcclusogramJawScansPlugin() : PluginParent( "Jaw Scans Occlusogram" )
{
    sInstance = this;
}

OcclusogramJawScansPlugin::~OcclusogramJawScansPlugin()
{
    sInstance = nullptr;
}

OcclusogramJawScansPlugin* OcclusogramJawScansPlugin::instance()
{
    return sInstance;
}

std::string OcclusogramJawScansPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkScansFacialOcclusalAdjusted = DataModel::checkScansFacialOcclusalAdjusted();
         !checkScansFacialOcclusalAdjusted )
        return checkScansFacialOcclusalAdjusted.error();
    if ( const auto checkJawScansExists =
             DataModel::checkJawScanExists( DataModel::getActiveJawPair(), JawType::Unknown );
         !checkJawScansExists )
        return checkJawScansExists.error();
    if ( const auto checkJawScanUpperExists =
             DataModel::checkJawScanExists( DataModel::getActiveJawPair(), JawType::Upper );
         !checkJawScanUpperExists )
        return checkJawScanUpperExists.error();
    if ( const auto checkJawScanLowerExists =
             DataModel::checkJawScanExists( DataModel::getActiveJawPair(), JawType::Lower );
         !checkJawScanLowerExists )
        return checkJawScanLowerExists.error();

    return {};
}

void OcclusogramJawScansPlugin::updateColoring_()
{
    MR::VertColors vertColorsUpper =
        MR::VertColors( upperScan_->meshPtr()->topology.vertSize(), upperScan_->getFrontColor( false ) );
    MR::VertColors vertColorsLower =
        MR::VertColors( lowerScan_->meshPtr()->topology.vertSize(), lowerScan_->getFrontColor( false ) );
    // Need transform to world basis here for correct axis-aligned-bbox'es computations,
    // since bbox-es are aligned to world basis, not to global basis (while worldXf is transform to global basis)
    const MR::AffineXf3f upperToWorldTransform =
        DataModel::getGlobalFacialOcclusalBasisToWorldBasisTransform() * upperScan_->worldXf();
    const MR::AffineXf3f lowerToWorldTransform =
        DataModel::getGlobalFacialOcclusalBasisToWorldBasisTransform() * lowerScan_->worldXf();
    comp_->calculateColoring(
        *upperScan_->meshPtr(), *lowerScan_->meshPtr(), vertColorsUpper, vertColorsLower, upperToWorldTransform,
        lowerToWorldTransform );

    if ( coloringType_ == MR::ColoringType::VertsColorMap )
    {
        upperScan_->setVertsColorMap( vertColorsUpper );
        lowerScan_->setVertsColorMap( vertColorsLower );
    }
    else if ( coloringType_ == MR::ColoringType::FacesColorMap )
    {
        const MR::FaceColors faceColorsUpper = vertColorsToFaceColors(
            vertColorsUpper, upperScan_->meshPtr()->topology, upperScan_->getFrontColor( false ) );
        const MR::FaceColors faceColorsLower = vertColorsToFaceColors(
            vertColorsLower, lowerScan_->meshPtr()->topology, lowerScan_->getFrontColor( false ) );
        upperScan_->setFacesColorMap( faceColorsUpper );
        lowerScan_->setFacesColorMap( faceColorsLower );
    }
}

bool OcclusogramJawScansPlugin::onSmilePluginEnable_()
{
    assert( DataModel::hasJawPairs() );
    const auto& activeJawPair = DataModel::getActiveJawPair();
    assert( activeJawPair.operator bool() );
    upperScan_ = DataModel::getJawScan( activeJawPair, JawType::Upper );
    lowerScan_ = DataModel::getJawScan( activeJawPair, JawType::Lower );
    assert( upperScan_.operator bool() );
    assert( lowerScan_.operator bool() );

    // backup oroiginal objects coloring
    upperColors_.colType = upperScan_->getColoringType();
    lowerColors_.colType = lowerScan_->getColoringType();
    if ( coloringType_ == MR::ColoringType::VertsColorMap )
    {
        upperColors_.vertColors = upperScan_->getVertsColorMap();
        lowerColors_.vertColors = lowerScan_->getVertsColorMap();
    }
    else if ( coloringType_ == MR::ColoringType::FacesColorMap )
    {
        upperColors_.faceColors = upperScan_->getFacesColorMap();
        lowerColors_.faceColors = lowerScan_->getFacesColorMap();
    }
    upperScan_->setColoringType( coloringType_ );
    lowerScan_->setColoringType( coloringType_ );

    {
        const MR::Vector3f worldBboxMinDeltaUpperScanMesh = {};
        const MR::Vector3f worldBboxMaxDeltaUpperScanMesh = MR::Vector3f::plusZ() * 100.f;
        const MR::Vector3f worldBboxMinDeltaLowerScanMesh = MR::Vector3f::minusZ() * 100.f;
        const MR::Vector3f worldBboxMaxDeltaLowerScanMesh = {};
        comp_ = std::make_shared<Coloring::ScansColoringComputerBBoxOptimized>(
            worldBboxMinDeltaUpperScanMesh, worldBboxMaxDeltaUpperScanMesh, worldBboxMinDeltaLowerScanMesh,
            worldBboxMaxDeltaLowerScanMesh );
        applyMode_();
    }

    updateColoring_();

    // Frame is asked for: scan may move after preDraw_ of this frame, with no input to draw next one
    const auto markStale = [this]()
    {
        if ( !coloringStale_.exchange( true ) && Threading::isMainThread() )
            MR::getViewerInstance().incrementForceRedrawFrames();
    };
    upperScanXfChanged_ = upperScan_->worldXfChangedSignal.connect( markStale );
    lowerScanXfChanged_ = lowerScan_->worldXfChangedSignal.connect( markStale );
    upperScanMeshChanged_ = upperScan_->meshChangedSignal.connect( [markStale]( uint32_t ) { markStale(); } );
    lowerScanMeshChanged_ = lowerScan_->meshChangedSignal.connect( [markStale]( uint32_t ) { markStale(); } );
    return true;
}

bool OcclusogramJawScansPlugin::onSmilePluginDisable_()
{
    // restore original objects coloring
    if ( coloringType_ == MR::ColoringType::VertsColorMap )
    {
        upperScan_->setVertsColorMap( upperColors_.vertColors );
        lowerScan_->setVertsColorMap( lowerColors_.vertColors );
    }
    else if ( coloringType_ == MR::ColoringType::FacesColorMap )
    {
        upperScan_->setFacesColorMap( upperColors_.faceColors );
        lowerScan_->setFacesColorMap( lowerColors_.faceColors );
    }
    upperScan_->setColoringType( upperColors_.colType );
    lowerScan_->setColoringType( lowerColors_.colType );

    upperScanXfChanged_.disconnect();
    lowerScanXfChanged_.disconnect();
    upperScanMeshChanged_.disconnect();
    lowerScanMeshChanged_.disconnect();
    coloringStale_ = false;
    // mode set while off is kept, scans are not coloured by it
    upperScan_.reset();
    lowerScan_.reset();
    return true;
}

void OcclusogramJawScansPlugin::preDraw_()
{
    if ( coloringStale_.exchange( false ) )
        updateColoring_();
    if ( comp_ && comp_->palette_ )
        HeatMap::drawLegend( *comp_->palette_, plugin_name, Occlusogram::getLegendWindowParams( false ) );
    for ( const std::shared_ptr<DataModel::JawScan>& jawScan : DataModel::getActiveJawScans() )
    {
        if ( jawScan && !jawScan->isSelected() && jawScan->getColoringType() != coloringType_ )
            jawScan->setColoringType( coloringType_ );
    }

    drawDistanceUnderCursor_();
}

void OcclusogramJawScansPlugin::drawDistanceUnderCursor_() const
{
    if ( !comp_ || !upperScan_ || !lowerScan_ ||
         !MLHelpers::getConfig<bool, "technical.Plugins.OcclusogramJawScans.ShowValueUnderCursor">() )
        return;
    const auto underCursor = HelpersUI::Gui2D::meshUnderCursor( { upperScan_.get(), lowerScan_.get() } );
    if ( !underCursor )
        return;
    const bool onUpper = underCursor->index == 0;

    // transforms as updateColoring_ takes them: to world basis, where boxes of computer are aligned
    const MR::AffineXf3f toWorld = DataModel::getGlobalFacialOcclusalBasisToWorldBasisTransform();
    const auto distance = comp_->distanceAt(
        underCursor->point, onUpper, *upperScan_->meshPtr(), *lowerScan_->meshPtr(), toWorld * upperScan_->worldXf(),
        toWorld * lowerScan_->worldXf() );
    if ( !distance )
        return;
    ImGuiHelpers::distanceTooltipAtCursor( *distance );
}

void OcclusogramJawScansPlugin::setMode( const HeatMap::Mode mode )
{
    mode_ = mode;
    applyMode_();
}

void OcclusogramJawScansPlugin::applyMode_()
{
    if ( !comp_ )
    {
        return;
    }
    const auto visualModes = Occlusogram::getVisualModes( false );
    const auto& mode = visualModes.at( mode_ );
    comp_->updateSettings(
        mode.points, mode.paletteSetup.discretization, mode.paletteSetup.filter, mode.paletteSetup.colors,
        mode.labelsDiscretization );
    if ( upperScan_ && lowerScan_ )
        updateColoring_();
}

MRVIEWER_PLUGIN_REGISTRATION( OcclusogramJawScansPlugin )
