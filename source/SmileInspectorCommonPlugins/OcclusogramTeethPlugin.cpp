#include "OcclusogramTeethPlugin.h"

#include "Gui2D.h"
#include "TeethOcclusionTacker.h"
#include "UIUtils.h"

#include "SmileInspectorBasicUtils/AppUtils.h"
#include "SmileInspectorBasicUtils/ColorTeeth.h"
#include "SmileInspectorBasicUtils/ScansColoringComputer.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/Threading.h"

#include "DataModel/ToothOcclusion.h"

#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRPalette.h"
#include "MRViewer/MRRibbonSchema.h"
#include "MRViewer/MRViewer.h"

namespace
{

OcclusogramTeethPlugin* sInstance{ nullptr };

void sUpdateToothColor(
    const std::shared_ptr<DataModel::Tooth>& tooth, const std::optional<DataModel::ToothOcclusion>& toothOcclusion,
    const Coloring::DistanceColorMap& distanceColorMap )
{
    auto colorMap = MR::VertColors( tooth->meshPtr()->topology.vertSize(), Coloring::getColorToothDefault( tooth ) );

    if ( toothOcclusion )
    {
        const auto& distances = toothOcclusion->vertDistances;
        // distances of tooth's former mesh belong to other vertices: none coloured until they are measured anew
        if ( distances.size() == colorMap.size() )
        {
            for ( auto vertId = distances.beginId(); vertId < distances.endId(); ++vertId )
            {
                if ( distances[vertId] < toothOcclusion->distanceLimit )
                    colorMap[vertId] = distanceColorMap( distances[vertId] );
            }
        }
    }
    tooth->setVertsColorMap( std::move( colorMap ) );
}

} // namespace

OcclusogramTeethPlugin::OcclusogramTeethPlugin() : PluginParent( "Teeth Occlusogram" )
{
    sInstance = this;
}

OcclusogramTeethPlugin::~OcclusogramTeethPlugin()
{
    sInstance = {};
}

OcclusogramTeethPlugin* OcclusogramTeethPlugin::instance()
{
    return sInstance;
}

std::string OcclusogramTeethPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkScansFacialOcclusalAdjusted = DataModel::checkScansFacialOcclusalAdjusted();
         !checkScansFacialOcclusalAdjusted )
        return checkScansFacialOcclusalAdjusted.error();
    if ( const auto checkTeethExists = DataModel::checkTeethExists( DataModel::getActiveJawPair(), JawType::Unknown );
         !checkTeethExists )
        return checkTeethExists.error();
    if ( const auto checkTeethUpperExists =
             DataModel::checkTeethExists( DataModel::getActiveJawPair(), JawType::Upper );
         !checkTeethUpperExists )
        return checkTeethUpperExists.error();
    if ( const auto checkTeethLowerExists =
             DataModel::checkTeethExists( DataModel::getActiveJawPair(), JawType::Lower );
         !checkTeethLowerExists )
        return checkTeethLowerExists.error();

    return {};
}

void OcclusogramTeethPlugin::connectDataOnEnable_()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            // No need to process  Event::Type::JawXfChanged here due to OcclusionsTracker emmit
            // Event::Type::TeethOcclusalContactsChanged after contacts calculation finish
            if ( event.type() == Event::Type::TeethOcclusalContactsChanged )
            {
                if ( const auto eventData = reinterpret_cast<EventDataTeethChanged*>( event.data() ) )
                {
                    Logs::info(
                        "OcclusogramTeethPlugin::recolorTeeth_ teethIds count {}", eventData->toothIds.count() );
                    recolorTeeth_( DataModel::getActiveStageIndex(), eventData->toothIds, true, false );
                }
            }
            else if ( event.type() == Event::Type::TeethStatusChanged )
            {
                if ( const auto eventData = reinterpret_cast<EventDataTeethStatusChanged*>( event.data() ) )
                {
                    recolorTeeth_( DataModel::getActiveStageIndex(), eventData->oldStatuses.index(), false, false );
                }
            }
            else if ( event.type() == Event::Type::AnimationDataChanged )
            {
                const auto jawPair = jawPair_();
                if ( const auto eventData = reinterpret_cast<EventDataAnimation*>( event.data() );
                     eventData && jawPair )
                {
                    DentalBitset changedTeethIts = eventData->changedTeethIds;

                    if ( eventData->jawXfChanged.contains( JawType::Upper ) )
                        changedTeethIts = changedTeethIts |
                            DataModel::getTeethIdsPresented(
                                              jawPair, eventData->currentStage, JawType::Upper, toothType_ );
                    if ( eventData->jawXfChanged.contains( JawType::Lower ) )
                        changedTeethIts = changedTeethIts |
                            DataModel::getTeethIdsPresented(
                                              jawPair, eventData->currentStage, JawType::Lower, toothType_ );

                    recolorTeeth_( eventData->currentStage, changedTeethIts, true, true );
                }
            }
        } );
}

void OcclusogramTeethPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

bool OcclusogramTeethPlugin::onSmilePluginEnable_()
{
    setJawPair_( DataModel::getActiveJawPair() );
    TeethOcclusion::CachedTeethOcclusionTacker::instanceRef().start( toothType_ );

    // Color just after plugin enable, even if no connection is triggered
    for ( const auto& tooth : DataModel::getTeeth( jawPair_(), JawType::Unknown, toothType_ ) )
    {
        // backup tooth coloring
        teethOriginalColoring_[tooth.id()] =
            std::make_shared<ToothColoringBackup>( ToothColoringBackup{ ( *tooth )->getColoringType() } );
        ( *tooth )->setColoringType( MR::ColoringType::VertsColorMap );
    }

    applyMode_();
    return true;
}

bool OcclusogramTeethPlugin::onSmilePluginDisable_()
{
    // before the pair goes: an event handled after would find none
    dataConnection_.disconnect();
    TeethOcclusion::CachedTeethOcclusionTacker::instanceRef().stop();

    resetTeethColoring_();

    distanceColorMap_.reset();
    setJawPair_( {} );
    return true;
}

void OcclusogramTeethPlugin::preDraw_()
{
    HeatMap::drawLegend( distanceColorMap_->getPalette(), plugin_name, Occlusogram::getLegendWindowParams( true ) );

    // this code for restoring colormap after selection
    // todo: remove this code
    for ( const std::shared_ptr<DataModel::Tooth>& tooth :
          DataModel::getTeeth( jawPair_(), JawType::Unknown, toothType_ ) )
    {
        if ( !tooth->isSelected() && tooth->getColoringType() != MR::ColoringType::VertsColorMap )
            tooth->setColoringType( MR::ColoringType::VertsColorMap );
    }

    drawDistanceUnderCursor_();
}

void OcclusogramTeethPlugin::drawDistanceUnderCursor_() const
{
    if ( !MLHelpers::getConfig<bool, "technical.Plugins.OcclusogramTeeth.ShowValueUnderCursor">() )
        return;
    std::vector<const MR::ObjectMeshHolder*> teethObjects;
    std::vector<ToothID> teethIds;
    for ( const auto& tooth : DataModel::getTeeth( jawPair_(), JawType::Unknown, toothType_ ) )
    {
        teethObjects.push_back( ( *tooth ).get() );
        teethIds.push_back( tooth.id() );
    }
    const auto underCursor = HelpersUI::Gui2D::meshUnderCursor( teethObjects );
    if ( !underCursor )
        return;

    const MR::Mesh* mesh = teethObjects[underCursor->index]->meshPtr();
    const auto occlusion =
        TeethOcclusion::CachedTeethOcclusionTacker::instanceRef().getOcclusion( teethIds[underCursor->index] );
    if ( !occlusion || occlusion->vertDistances.size() != mesh->topology.vertSize() )
        return;

    // corner at limit or past it has no distance and stays uncoloured
    const auto distance = Coloring::blendColoredCorners(
        underCursor->point, mesh->topology,
        [&]( const MR::VertId v ) -> std::optional<float>
        {
            const float value = occlusion->vertDistances[v];
            return value < occlusion->distanceLimit ? std::optional<float>( value ) : std::nullopt;
        } );
    if ( !distance )
        return;
    ImGuiHelpers::distanceTooltipAtCursor( *distance );
}

std::shared_ptr<DataModel::JawPair> OcclusogramTeethPlugin::jawPair_() const
{
    std::lock_guard lock( jawPairMutex_ );
    return jawPairGuarded_;
}

void OcclusogramTeethPlugin::setJawPair_( std::shared_ptr<DataModel::JawPair> jawPair )
{
    std::lock_guard lock( jawPairMutex_ );
    jawPairGuarded_ = std::move( jawPair );
}

void OcclusogramTeethPlugin::resetTeethColoring_()
{
    // restore original teeth coloring
    for ( const auto& tooth : DataModel::getTeeth( jawPair_(), JawType::Unknown, toothType_ ) )
    {
        if ( teethOriginalColoring_[tooth.id()] )
            ( *tooth )->setColoringType( teethOriginalColoring_[tooth.id()]->originalColoringType );
    }
}

void OcclusogramTeethPlugin::recolorTeeth_(
    const int stageIdx, const DentalBitset& teethIds, const bool doUpdateOcclusion, const bool force )
{
    const auto jawPair = jawPair_();
    if ( !jawPair )
        return;
    const auto allTeethIds = DataModel::getTeethIdsPresented( jawPair, stageIdx, JawType::Unknown, toothType_ );

    DentalBitset updatedTeethIds;
    if ( doUpdateOcclusion )
    {
        updatedTeethIds =
            TeethOcclusion::CachedTeethOcclusionTacker::instanceRef().updateOcclusions( teethIds, allTeethIds, force );

        Logs::debug(
            "updateOcclusions:{} requested teeth count:{}; updated teeth count: {} ", doUpdateOcclusion,
            teethIds.count(), updatedTeethIds.count() );
    }
    else
        updatedTeethIds = teethIds;

    // update teeth color in main thread
    if ( Threading::isMainThread() )
    {
        updateTeethColors_( updatedTeethIds );
    }
    else
    {
        MR::CommandLoop::appendCommand(
            [this, updatedTeethIds]()
            {
                if ( isActive() )
                    updateTeethColors_( updatedTeethIds );
            } );
    }
}

void OcclusogramTeethPlugin::updateTeethColors_( const DentalBitset& teethIds )
{
    for ( const auto tid : teethIds )
    {
        if ( const auto occlusion = TeethOcclusion::CachedTeethOcclusionTacker::instanceRef().getOcclusion( tid ) )
        {
            const auto tooth = DataModel::getTooth( jawPair_(), tid );
            sUpdateToothColor( tooth, occlusion, *distanceColorMap_ );
        }
    }
}

void OcclusogramTeethPlugin::setMode( const HeatMap::Mode mode )
{
    mode_ = mode;
    applyMode_();
}

void OcclusogramTeethPlugin::applyMode_()
{
    const auto visualModes = Occlusogram::getVisualModes( true );
    const auto& mode = visualModes.at( mode_ );

    if ( !distanceColorMap_ )
        distanceColorMap_ = std::make_unique<Coloring::DistanceColorMap>( mode.points, mode.paletteSetup.colors );

    distanceColorMap_->update(
        mode.points, mode.paletteSetup.discretization, mode.paletteSetup.filter, mode.paletteSetup.colors,
        mode.labelsDiscretization );

    TeethOcclusion::CachedTeethOcclusionTacker::instanceRef().updateSettings(
        5.0f, mode.points.rbegin()->first < 0.f ? 0.f : mode.points.rbegin()->first );

    // mode is kept while plugin is off; teeth are coloured only while it is on
    const auto jawPair = jawPair_();
    if ( !jawPair )
        return;
    const auto stageIdx = AppUtils::getCurrentStage();
    recolorTeeth_( stageIdx, DataModel::getTeethIds( jawPair, JawType::Unknown, toothType_ ), true, true );
}

MRVIEWER_PLUGIN_REGISTRATION( OcclusogramTeethPlugin )
