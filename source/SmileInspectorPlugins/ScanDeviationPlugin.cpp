#include "ScanDeviationPlugin.h"

#include "SmileInspectorCommonPlugins/Gui2D.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "SmileInspectorBasicUtils/ScansColoringComputer.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "DataModel/FakeGingiva.h"
#include "DataModel/GingivaScan.h"
#include "DataModel/JawScan.h"
#include "DataModel/OriginalScan.h"
#include "DataModel/RealGingiva.h"
#include "DataModel/RoundingPrecision.h"
#include "DataModel/Tooth.h"

#include "Utils/StringUtils.h"

#include "MRMesh/MRMesh.h"
#include "MRViewer/MRPalette.h"
#include "MRViewer/MRRibbonRegisterItem.h"

namespace
{

// The scan of a jaw that @p model names, when it is there and has a mesh; teeth and gingiva are no single object
std::shared_ptr<DataModel::DentalMeshObject> sScanOf(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const ScanDeviationPlugin::Model model )
{
    std::shared_ptr<DataModel::DentalMeshObject> scan;
    if ( model == ScanDeviationPlugin::Model::OriginalScan )
        scan = DataModel::getOriginalScan( jawPair, jawType );
    else if ( model == ScanDeviationPlugin::Model::JawScan )
        scan = DataModel::getJawScan( jawPair, jawType );
    return scan && scan->meshPtr() ? scan : nullptr;
}

// Whether values kept per vertex, @p size of them, are of the mesh @p scan holds now: a vertex added or removed in
// another tool since makes them another mesh's, and reading them by the new vertices runs past their end
bool sFitsMesh( const size_t size, const DataModel::DentalMeshObject& scan )
{
    return scan.meshPtr() && size == scan.meshPtr()->topology.vertSize();
}

bool sIsTeethModel( const ScanDeviationPlugin::Model model )
{
    return model != ScanDeviationPlugin::Model::OriginalScan && model != ScanDeviationPlugin::Model::JawScan;
}

// The gingiva @p model means for one jaw
enum class GingivaKind
{
    Real,
    Fake,
    Scan
};

// The current gingiva of a jaw is the one of its type, the other one when that is not made, the gingiva scan
// when neither is; a gingiva named outright is that one, made or not
GingivaKind sGingivaKind(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const ScanDeviationPlugin::Model model )
{
    if ( model == ScanDeviationPlugin::Model::TeethAndRealGingiva )
        return GingivaKind::Real;
    if ( model == ScanDeviationPlugin::Model::TeethAndFakeGingiva )
        return GingivaKind::Fake;
    const bool real = DataModel::hasZeroStageGingiva( jawPair, jawType );
    const bool fake = DataModel::getFakeGingiva( jawPair, jawType ) != nullptr;
    const auto jaw = DataModel::getJaw( jawPair, jawType );
    const bool realIsCurrent = jaw && jaw->getGingivaType() == DataModel::GingivaType::RealGingiva;
    if ( real && ( realIsCurrent || !fake ) )
        return GingivaKind::Real;
    return fake ? GingivaKind::Fake : GingivaKind::Scan;
}

// The jaws the choice of the active jaw names: the plugin offers and measures what these have
std::vector<JawType> sChosenJaws()
{
    std::vector<JawType> jaws;
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
        if ( ActiveJaw::isChosen( jawType ) )
            jaws.push_back( jawType );
    return jaws;
}

// The gingiva that is the current one of every one of @p jaws with teeth, when it is one and the same and is
// made: the current gingiva is then that one under another name. Empty when they differ, or one has only its scan
std::optional<GingivaKind> sCurrentGingivaOfAllJaws(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<JawType>& jaws )
{
    std::optional<GingivaKind> common;
    for ( const auto jawType : jaws )
    {
        if ( !DataModel::hasTeeth( jawPair, jawType ) )
            continue;
        const auto kind = sGingivaKind( jawPair, jawType, ScanDeviationPlugin::Model::TeethAndCurrentGingiva );
        if ( kind == GingivaKind::Scan || ( common && *common != kind ) )
            return {};
        common = kind;
    }
    return common;
}

// Whether any of @p jaws has @p model. The teeth with the current gingiva are offered only where they say more
// than a gingiva named outright: the jaws differ in theirs, or one has none made and takes its scan
bool sHasModel(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ScanDeviationPlugin::Model model,
    const std::vector<JawType>& jaws )
{
    const auto withTeeth = [&jawPair]( const JawType jawType )
    {
        return DataModel::hasTeeth( jawPair, jawType );
    };
    const auto has = [&]( const JawType jawType )
    {
        if ( !sIsTeethModel( model ) )
            return sScanOf( jawPair, jawType, model ) != nullptr;
        if ( !withTeeth( jawType ) )
            return false;
        if ( model == ScanDeviationPlugin::Model::TeethAndRealGingiva )
            return DataModel::hasZeroStageGingiva( jawPair, jawType );
        if ( model == ScanDeviationPlugin::Model::TeethAndFakeGingiva )
            return DataModel::getFakeGingiva( jawPair, jawType ) != nullptr;
        return true;
    };
    if ( !std::any_of( jaws.begin(), jaws.end(), has ) )
        return false;
    return model != ScanDeviationPlugin::Model::TeethAndCurrentGingiva || !sCurrentGingivaOfAllJaws( jawPair, jaws );
}

// The models the map can be drawn on: the scans @p jaws have. A case made without keeping its original scans
// has none of those, and they are not offered
std::vector<ScanDeviationPlugin::Model> sBaseModels(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<JawType>& jaws )
{
    std::vector<ScanDeviationPlugin::Model> models;
    for ( const auto model : { ScanDeviationPlugin::Model::OriginalScan, ScanDeviationPlugin::Model::JawScan } )
        if ( sHasModel( jawPair, model, jaws ) )
            models.push_back( model );
    return models;
}

// The models the map on @p base can be measured to: every one @p jaws have but the base itself
std::vector<ScanDeviationPlugin::Model> sComparedModels(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ScanDeviationPlugin::Model base,
    const std::vector<JawType>& jaws )
{
    std::vector<ScanDeviationPlugin::Model> models;
    for ( const auto model :
          { ScanDeviationPlugin::Model::OriginalScan, ScanDeviationPlugin::Model::JawScan,
            ScanDeviationPlugin::Model::TeethAndCurrentGingiva, ScanDeviationPlugin::Model::TeethAndRealGingiva,
            ScanDeviationPlugin::Model::TeethAndFakeGingiva } )
        if ( model != base && sHasModel( jawPair, model, jaws ) )
            models.push_back( model );
    return models;
}

// A segmented setup is compared by what the treatment is planned on: its teeth, with the gingiva each jaw is set
// to - under its own name where that is one gingiva for all of @p jaws. @p models is not empty
ScanDeviationPlugin::Model sDefaultCompared(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<ScanDeviationPlugin::Model>& models,
    const std::vector<JawType>& jaws )
{
    auto preferred = ScanDeviationPlugin::Model::TeethAndCurrentGingiva;
    if ( const auto common = sCurrentGingivaOfAllJaws( jawPair, jaws ) )
        preferred = *common == GingivaKind::Real ? ScanDeviationPlugin::Model::TeethAndRealGingiva
                                                 : ScanDeviationPlugin::Model::TeethAndFakeGingiva;
    return std::find( models.begin(), models.end(), preferred ) != models.end() ? preferred : models.front();
}

std::string sModelName( const ScanDeviationPlugin::Model model )
{
    switch ( model )
    {
    case ScanDeviationPlugin::Model::OriginalScan:
        return s_tr( "Original Scan" );
    case ScanDeviationPlugin::Model::JawScan:
        return s_tr( "Jaw Scan" );
    case ScanDeviationPlugin::Model::TeethAndCurrentGingiva:
        return s_tr( "Teeth and Current Gingiva" );
    case ScanDeviationPlugin::Model::TeethAndRealGingiva:
        return s_tr( "Teeth and Real Gingiva" );
    case ScanDeviationPlugin::Model::TeethAndFakeGingiva:
        return s_tr( "Teeth and Fake Gingiva" );
    }
    MLHelpers::fatalError( "Scan deviation: unknown model" );
}

// Whether one jaw has @p model whole: the scan, or the teeth and the gingiva that goes with them. Teeth without
// their gingiva are no model to measure to: the gum of the scan would all read as cut away
bool sHasCompared(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const ScanDeviationPlugin::Model model )
{
    if ( !sIsTeethModel( model ) )
        return sScanOf( jawPair, jawType, model ) != nullptr;
    if ( !DataModel::hasTeeth( jawPair, jawType ) )
        return false;
    switch ( sGingivaKind( jawPair, jawType, model ) )
    {
    case GingivaKind::Real:
        return DataModel::hasZeroStageGingiva( jawPair, jawType );
    case GingivaKind::Fake:
        return DataModel::getFakeGingiva( jawPair, jawType ) != nullptr;
    case GingivaKind::Scan:
        break;
    }
    const auto gingivaScan = DataModel::getGingivaScan( jawPair, jawType );
    return gingivaScan && gingivaScan->meshPtr();
}

// The objects of the scene one jaw is measured to by @p model, to be shown over the map: the scan, or the teeth and
// the gingiva that goes with them - at stage 0, which the plugin holds while open. None when the jaw has not @p model
std::vector<std::shared_ptr<DataModel::DentalMeshObject>> sComparedObjects(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const ScanDeviationPlugin::Model model )
{
    std::vector<std::shared_ptr<DataModel::DentalMeshObject>> objects;
    if ( !sHasCompared( jawPair, jawType, model ) )
        return objects;
    if ( !sIsTeethModel( model ) )
    {
        objects.push_back( sScanOf( jawPair, jawType, model ) );
        return objects;
    }
    for ( const auto& item : DataModel::getTeeth( jawPair, jawType ) )
        if ( const std::shared_ptr<DataModel::Tooth>& tooth = *item )
            objects.push_back( tooth );
    switch ( sGingivaKind( jawPair, jawType, model ) )
    {
    case GingivaKind::Real:
        objects.push_back( DataModel::getRealGingiva( jawPair, jawType ) );
        break;
    case GingivaKind::Fake:
        objects.push_back( DataModel::getFakeGingiva( jawPair, jawType ) );
        break;
    case GingivaKind::Scan:
        objects.push_back( DataModel::getGingivaScan( jawPair, jawType ) );
        break;
    }
    std::erase( objects, nullptr );
    return objects;
}

// The gingiva that is the current one of a jaw now, for the line under the combo - whatever is chosen there. A jaw
// not segmented yet has its gum in the jaw scan
std::string sCurrentGingivaName( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    if ( !DataModel::hasTeeth( jawPair, jawType ) )
        return s_tr( "Jaw Scan" );
    switch ( sGingivaKind( jawPair, jawType, ScanDeviationPlugin::Model::TeethAndCurrentGingiva ) )
    {
    case GingivaKind::Real:
        return s_tr( "Real" );
    case GingivaKind::Fake:
        return s_tr( "Fake" );
    case GingivaKind::Scan:
        break;
    }
    return s_tr( "Gingiva Scan" );
}

// A combo of @p models with @p current chosen; the model the user has just chosen instead, if any
std::optional<ScanDeviationPlugin::Model> sModelCombo(
    const char* id, const std::vector<ScanDeviationPlugin::Model>& models, const ScanDeviationPlugin::Model current )
{
    if ( models.empty() )
        return {};
    std::vector<std::string> names;
    for ( const auto model : models )
        names.push_back( sModelName( model ) );
    const auto found = std::find( models.begin(), models.end(), current );
    const int was = found != models.end() ? int( found - models.begin() ) : 0;
    int index = was;
    if ( !SI::UI::combo( id, &index, names ) || index == was )
        return {};
    return models[index];
}

// What a scan is measured to, part by part
struct Targets
{
    std::vector<Coloring::DeviationTarget> parts;
    // the mesh of a part no object of the scene holds - the fake gingiva of stage 0 - kept while it is measured to
    std::shared_ptr<const MR::Mesh> generatedGingiva;
};

// The model of a jaw part by part: a scan of it, or its teeth where they stood at stage 0 with the gingiva the
// model names, of that stage too. Never the teeth and a scan of the jaw together: the scan lies under a tooth as
// it was, and being the nearest would hide whatever was done to the tooth
Targets sCollectTargets(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const ScanDeviationPlugin::Model model )
{
    Targets targets;
    const char* jawName = jawType == JawType::Upper ? "upper" : "lower";
    if ( !sIsTeethModel( model ) )
    {
        if ( const auto scan = sScanOf( jawPair, jawType, model ) )
            targets.parts.push_back( { scan->meshPtr(), scan->worldXf() } );
        Logs::info(
            "Scan deviation, {} jaw is compared with its {}: {}", jawName,
            model == ScanDeviationPlugin::Model::OriginalScan ? "original scan" : "jaw scan", !targets.parts.empty() );
        return targets;
    }

    for ( const auto& item : DataModel::getTeeth( jawPair, jawType ) )
    {
        const std::shared_ptr<DataModel::Tooth>& tooth = *item;
        if ( !tooth || !tooth->meshPtr() || !tooth->parent() )
            continue;
        targets.parts.push_back( { tooth->meshPtr(), tooth->parent()->worldXf() * tooth->getStages().getInitialXf() } );
    }
    const size_t teeth = targets.parts.size();

    const char* gingivaName = "none";
    const GingivaKind gingivaKind = sGingivaKind( jawPair, jawType, model );
    if ( gingivaKind == GingivaKind::Real )
    {
        const auto realGingiva = DataModel::getRealGingiva( jawPair, jawType );
        const auto zeroStage = realGingiva ? realGingiva->getZeroStage() : nullptr;
        if ( zeroStage && zeroStage->meshPtr() )
        {
            targets.parts.push_back( { zeroStage->meshPtr(), zeroStage->worldXf() } );
            gingivaName = "real gingiva of stage 0";
        }
    }
    else if ( gingivaKind == GingivaKind::Fake )
    {
        // the object of the scene holds the mesh of the stage shown: the one of stage 0 is made for the measuring
        if ( const auto fakeGingiva = DataModel::getFakeGingiva( jawPair, jawType ) )
        {
            if ( auto generated = fakeGingiva->generatePerStageMesh( 0 ) )
            {
                targets.generatedGingiva = std::make_shared<const MR::Mesh>( std::move( generated->mesh ) );
                targets.parts.push_back( { targets.generatedGingiva.get(), fakeGingiva->worldXf() } );
                gingivaName = "fake gingiva of stage 0";
            }
            else
                Logs::warn( "Scan deviation, {} jaw: no fake gingiva of stage 0: {}", jawName, generated.error() );
        }
    }
    else
    {
        const auto gingivaScan = DataModel::getGingivaScan( jawPair, jawType );
        if ( gingivaScan && gingivaScan->meshPtr() )
        {
            targets.parts.push_back( { gingivaScan->meshPtr(), gingivaScan->worldXf() } );
            gingivaName = "gingiva scan";
        }
    }
    Logs::info( "Scan deviation, {} jaw is compared with {} teeth and gingiva: {}", jawName, teeth, gingivaName );
    return targets;
}

} // namespace

ScanDeviationPlugin::ScanDeviationPlugin() : PluginParent( "Scan Deviation" )
{}

std::string ScanDeviationPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    // by the setup whole: the jaw is chosen in the dialog, and one that has nothing says so there
    const auto jawPair = DataModel::getActiveJawPair();
    const std::vector<JawType> jaws{ JawType::Upper, JawType::Lower };
    const auto baseModels = sBaseModels( jawPair, jaws );
    if ( baseModels.empty() )
        return s_tr( "The setup has no scan to show the deviation on." );
    // a setup with its jaw scan alone: neither an original scan was kept, nor are there teeth yet
    if ( sComparedModels( jawPair, baseModels.front(), jaws ).empty() )
        return s_tr( "The setup has nothing to compare its scan with." );
    return {};
}

bool ScanDeviationPlugin::onSmilePluginEnable_()
{
    jawPair_ = DataModel::getActiveJawPair();
    if ( !jawPair_ )
        return false;

    settings_ = MLHelpers::getConfig<Settings, "technical.Plugins.ScanDeviation">();

    // opens on both jaws, measured and coloured alike, as Final Position does; a jaw chosen later narrows the map
    ActiveJaw::set( ActiveJaw::Choice::Both );
    // by what the jaws chosen have - by the setup whole when they have no scan, so that there is a base for the
    // visibility to hide the rest by. The original scan when the case has kept it: the map then tells of
    // everything done since the import
    chosenJaws_ = sChosenJaws();
    auto baseModels = sBaseModels( jawPair_, chosenJaws_ );
    if ( baseModels.empty() )
        baseModels = sBaseModels( jawPair_, { JawType::Upper, JawType::Lower } );
    if ( baseModels.empty() )
        return false;
    // measured at stage 0, and the model compared with is shown over the map there too: the stages stay on it while
    // the plugin is open, blocked - the plugins that switch or block them are its enemies (PluginsManager)
    auto& stages = DataModel::StageController::instance();
    if ( stages.isBlocked() )
    {
        Logs::warn( "Scan Deviation does not open: the stages are held by another tool" );
        return false;
    }
    stageBefore_ = stages.getActive();
    onBiteJumpStageBefore_ = jawPair_->isOnBiteJumpStage();
    if ( !stages.isInitialActive() || onBiteJumpStageBefore_ )
        (void)stages.switchTo( stages.getInitial() );
    stages.setBlocked( true );
    holdsStages_ = true;

    setBaseModel_( baseModels.front() );
    if ( const auto comparedModels = sComparedModels( jawPair_, baseModel_, chosenJaws_ ); !comparedModels.empty() )
        model_ = sDefaultCompared( jawPair_, comparedModels, chosenJaws_ );
    recalculate_();
    return true;
}

void ScanDeviationPlugin::followJawChoice_()
{
    // what the jaws chosen now have: a model they have not is left for one they have
    const auto baseModels = sBaseModels( jawPair_, chosenJaws_ );
    if ( !baseModels.empty() && std::find( baseModels.begin(), baseModels.end(), baseModel_ ) == baseModels.end() )
        setBaseModel_( baseModels.front() );
    const auto comparedModels = sComparedModels( jawPair_, baseModel_, chosenJaws_ );
    if ( !comparedModels.empty() &&
         std::find( comparedModels.begin(), comparedModels.end(), model_ ) == comparedModels.end() )
        model_ = sDefaultCompared( jawPair_, comparedModels, chosenJaws_ );
    // a jaw measured before to the same model keeps its map
    recalculate_( true );
    showScansOnly_();
}

bool ScanDeviationPlugin::onSmilePluginDisable_()
{
    // the stage shown before the plugin opened comes back
    if ( holdsStages_ )
    {
        auto& stages = DataModel::StageController::instance();
        stages.setBlocked( false );
        holdsStages_ = false;
        if ( onBiteJumpStageBefore_ )
            (void)stages.switchToFinal( true );
        else if ( stages.getActive().index != stageBefore_.index )
            (void)stages.switchTo( stageBefore_ );
    }
    restoreBaseLook_();
    jaws_.clear();
    colorMap_.reset();
    jawPair_.reset();
    return true;
}

void ScanDeviationPlugin::setBaseModel_( const Model model )
{
    restoreBaseLook_();
    baseModel_ = model;
    jaws_.clear();
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        const auto scan = sScanOf( jawPair_, jawType, baseModel_ );
        if ( !scan )
            continue;
        JawMap jawMap;
        jawMap.jawType = jawType;
        jawMap.scan = scan;
        jawMap.coloringTypeBackup = scan->getColoringType();
        jawMap.colorsBackup = scan->getVertsColorMap();
        jaws_.push_back( std::move( jawMap ) );
    }
}

void ScanDeviationPlugin::restoreBaseLook_()
{
    for ( auto& jawMap : jaws_ )
        restoreLookOf_( jawMap );
}

void ScanDeviationPlugin::restoreLookOf_( const JawMap& jawMap )
{
    // the scan may have been changed in another tool since: colours of another mesh are not put on it
    if ( sFitsMesh( jawMap.colorsBackup.size(), *jawMap.scan ) )
    {
        jawMap.scan->setVertsColorMap( jawMap.colorsBackup );
        jawMap.scan->setColoringType( jawMap.coloringTypeBackup );
        return;
    }
    jawMap.scan->setVertsColorMap( {} );
    jawMap.scan->setColoringType(
        jawMap.coloringTypeBackup == MR::ColoringType::VertsColorMap ? MR::ColoringType::SolidColor
                                                                     : jawMap.coloringTypeBackup );
}

void ScanDeviationPlugin::visibilityOnEnable_()
{
    // both jaws whole, whichever of them has the base model now: another base may be chosen later
    visibilityBackup_.clear();
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        const auto jaw = DataModel::getJaw( jawPair_, jawType );
        if ( !jaw )
            continue;
        for ( const auto& child : jaw->children() )
            visibilityBackup_.emplace_back( child, child->visibilityMask() );
    }
    showScansOnly_();
}

void ScanDeviationPlugin::showScansOnly_()
{
    // of each jaw its base model, and over it the model it is measured to, see-through: the map shows through where
    // that model has grown, and what it was measured to is seen. The rest goes
    restoreAlpha_();
    const auto toAlpha = []( const float opacity )
    {
        return uint8_t( std::lround( std::clamp( opacity, 0.f, 1.f ) * 255.f ) );
    };
    const auto teethAlpha = toAlpha( settings_.compareTeethOpacity );
    const auto restAlpha = toAlpha( settings_.compareGingivaOpacity );
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        const auto jaw = DataModel::getJaw( jawPair_, jawType );
        if ( !jaw )
            continue;
        std::vector<std::shared_ptr<MR::Object>> shown;
        if ( const auto scan = sScanOf( jawPair_, jawType, baseModel_ ) )
            shown.push_back( scan );
        const auto compared = sComparedObjects( jawPair_, jawType, model_ );
        for ( const auto& object : compared )
        {
            // shown by the child of the jaw that holds it - a tooth by the group of the teeth
            auto holder = std::static_pointer_cast<MR::Object>( object );
            while ( holder->parent() && holder->parent() != jaw.get() )
                holder = holder->parent()->getSharedPtr();
            shown.push_back( holder );
            if ( const auto visual = std::dynamic_pointer_cast<MR::VisualObject>( object ) )
            {
                alphaBackup_.emplace_back( visual, visual->getGlobalAlphaForAllViewports() );
                const bool isTooth = bool( std::dynamic_pointer_cast<DataModel::Tooth>( object ) );
                visual->setGlobalAlphaForAllViewports(
                    MR::ViewportProperty<uint8_t>( isTooth ? teethAlpha : restAlpha ) );
            }
        }
        for ( const auto& child : jaw->children() )
            child->setVisible( std::find( shown.begin(), shown.end(), child ) != shown.end() );
    }
}

void ScanDeviationPlugin::restoreAlpha_()
{
    for ( const auto& [visual, alpha] : alphaBackup_ )
        visual->setGlobalAlphaForAllViewports( alpha );
    alphaBackup_.clear();
}

void ScanDeviationPlugin::visibilityOnDisable_()
{
    restoreAlpha_();
    for ( const auto& [object, mask] : visibilityBackup_ )
        object->setVisibilityMask( mask );
    visibilityBackup_.clear();
}

void ScanDeviationPlugin::recalculate_( const bool onlyStale )
{
    for ( auto& jawMap : jaws_ )
    {
        // the jaws chosen alone: the other is not shown, and is measured when it is chosen
        if ( std::find( chosenJaws_.begin(), chosenJaws_.end(), jawMap.jawType ) == chosenJaws_.end() )
            continue;
        if ( onlyStale && jawMap.comparedWith == model_ )
            continue;
        jawMap.comparedWith = model_;
        jawMap.measured = sHasCompared( jawPair_, jawMap.jawType, model_ );
        if ( !jawMap.measured )
        {
            jawMap.deviations = {};
            jawMap.statistics = {};
            Logs::info(
                "Scan deviation, {} jaw is not measured: it has not the model chosen",
                jawMap.jawType == JawType::Upper ? "upper" : "lower" );
            continue;
        }
        const auto& mesh = *jawMap.scan->meshPtr();
        // held till the measuring is done: it owns the mesh of a gingiva made for it
        const Targets targets = sCollectTargets( jawPair_, jawMap.jawType, model_ );
        jawMap.deviations = Coloring::computeDeviations( mesh, jawMap.scan->worldXf(), targets.parts );
        jawMap.statistics = Coloring::computeDeviationStatistics( mesh, jawMap.deviations, settings_.tolerance );
        Logs::info(
            "Scan deviation, {} jaw: min {:.3f}, max {:.3f}, mean {:.3f} mm, {:.1f}% within {:.3f} mm",
            jawMap.jawType == JawType::Upper ? "upper" : "lower", jawMap.statistics.min, jawMap.statistics.max,
            jawMap.statistics.meanAbs, jawMap.statistics.withinTolerance * 100.f, settings_.tolerance );
    }
    applyMode_();
}

void ScanDeviationPlugin::applyMode_()
{
    const auto& mode = mode_ == HeatMap::Mode::Sharp ? settings_.visualModes.sharp : settings_.visualModes.smooth;
    colorMap_ = std::make_shared<Coloring::DistanceColorMap>( mode.points, mode.paletteSetup.colors );
    colorMap_->update(
        mode.points, mode.paletteSetup.discretization, mode.paletteSetup.filter, mode.paletteSetup.colors,
        mode.labelsDiscretization );

    for ( auto& jawMap : jaws_ )
    {
        // measured on a mesh another tool has changed since: the numbers are of another mesh, and the jaw waits for
        // Recalculate as one not measured
        if ( jawMap.measured && !sFitsMesh( jawMap.deviations.size(), *jawMap.scan ) )
        {
            jawMap.measured = false;
            jawMap.comparedWith.reset();
            jawMap.deviations = {};
            jawMap.statistics = {};
        }
        // a jaw that is not measured, or was to another model, looks as it did; the backup stays for the end
        if ( !jawMap.measured || jawMap.comparedWith != model_ )
        {
            restoreLookOf_( jawMap );
            continue;
        }
        jawMap.scan->setVertsColorMap(
            Coloring::colorDeviations( *jawMap.scan->meshPtr(), jawMap.deviations, *colorMap_ ) );
        jawMap.scan->setColoringType( MR::ColoringType::VertsColorMap );
    }
}

void ScanDeviationPlugin::preDraw_()
{
    if ( !colorMap_ )
        return;
    HeatMap::Settings legend;
    legend.labelsColor = settings_.labelsColor;
    legend.labelsBackgroundColor = settings_.labelsBackgroundColor;
    legend.legendWindowPos = settings_.legendWindowPos;
    legend.legendWindowSize = settings_.legendWindowSize;
    // a name of its own: under the name of the plugin the legend is drawn into the window of the dialog
    HeatMap::drawLegend( colorMap_->getPalette(), "##ScanDeviationLegend", HeatMap::placeLegendWindow( legend ) );

    // deviation at point under cursor
    if ( !settings_.showValueUnderCursor )
        return;
    std::vector<const MR::ObjectMeshHolder*> scans;
    std::vector<const JawMap*> maps;
    for ( const auto& jawMap : jaws_ )
    {
        if ( jawMap.measured && jawMap.comparedWith == model_ && jawMap.scan &&
             sFitsMesh( jawMap.deviations.size(), *jawMap.scan ) )
        {
            scans.push_back( jawMap.scan.get() );
            maps.push_back( &jawMap );
        }
    }
    const auto underCursor = HelpersUI::Gui2D::meshUnderCursor( scans );
    if ( !underCursor )
        return;
    const JawMap& jawMap = *maps[underCursor->index];
    ImGuiHelpers::distanceTooltipAtCursor(
        underCursor->point.interpolate( jawMap.scan->meshPtr()->topology, jawMap.deviations ) );
}

void ScanDeviationPlugin::drawDialogContent_( ImGuiContext* )
{
    // the chosen jaw is the one shown: the choice itself hides the other
    drawActiveJawHeader_( s_tr( "Choose which jaw to show the deviation map on." ) );
    if ( const auto chosenJaws = sChosenJaws(); chosenJaws != chosenJaws_ )
    {
        chosenJaws_ = chosenJaws;
        followJawChoice_();
    }

    // both combos offer what the jaws chosen have
    SI::UI::sectionHeader( _tr( "Base Model" ) );
    if ( const auto chosen =
             sModelCombo( "##ScanDeviationBaseModel", sBaseModels( jawPair_, chosenJaws_ ), baseModel_ ) )
    {
        setBaseModel_( *chosen );
        // the new base cannot be compared with itself
        const auto comparedModels = sComparedModels( jawPair_, baseModel_, chosenJaws_ );
        if ( !comparedModels.empty() &&
             std::find( comparedModels.begin(), comparedModels.end(), model_ ) == comparedModels.end() )
            model_ = sDefaultCompared( jawPair_, comparedModels, chosenJaws_ );
        recalculate_();
        showScansOnly_();
    }

    SI::UI::sectionHeader( _tr( "Compare With" ) );
    if ( const auto chosen =
             sModelCombo( "##ScanDeviationModel", sComparedModels( jawPair_, baseModel_, chosenJaws_ ), model_ ) )
    {
        model_ = *chosen;
        recalculate_();
        // the model shown over the map is the one chosen now
        showScansOnly_();
    }
    // the gingiva that is the current one of each jaw now: it may differ between the jaws. Both lines always,
    // whatever is chosen and shown - the dialog keeps its height
    SI::UI::hintText(
        fmt::format( f_tr( "Current gingiva, upper jaw: {}" ), sCurrentGingivaName( jawPair_, JawType::Upper ) ) );
    SI::UI::hintText(
        fmt::format( f_tr( "Current gingiva, lower jaw: {}" ), sCurrentGingivaName( jawPair_, JawType::Lower ) ) );

    SI::UI::sectionHeader( _tr( "Visualization Mode" ) );
    int modeIdx = mode_ == HeatMap::Mode::Sharp ? 1 : 0;
    // unscaled; 0 width fills available
    const MR::Vector2f switcherSize = { 0.f, SI::UI::getSegmentedSwitcherHeightUnscaled() };
    if ( SI::UI::modeSwitcher(
             "##ScanDeviationMode",
             { std::string( s_tr( "Deviation visualization", "Smooth" ) ),
               std::string( s_tr( "Deviation visualization", "Sharp" ) ) },
             modeIdx, switcherSize, {},
             { std::string( s_tr( "Colour the deviation as a continuous gradient." ) ),
               std::string( s_tr( "Colour the deviation in bands: within the tolerance, above it, below it." ) ) } ) )
    {
        mode_ = modeIdx == 1 ? HeatMap::Mode::Sharp : HeatMap::Mode::Smooth;
        applyMode_();
    }

    SI::UI::sectionHeader( fmt::format( f_tr( "Deviation from {}" ), sModelName( baseModel_ ) ) );
    const int precision = DataModel::precisionTranslationDefault();
    const std::string millimetres = " " + std::string( s_tr( "mm" ) );
    // one table, a column a jaw, shown or not: the choice of the jaw does not change the height of the dialog
    const JawMap* upperMap = nullptr;
    const JawMap* lowerMap = nullptr;
    for ( const auto& jawMap : jaws_ )
        if ( jawMap.measured && jawMap.comparedWith == model_ )
            ( jawMap.jawType == JawType::Upper ? upperMap : lowerMap ) = &jawMap;
    // a jaw without the base model or the model to measure to, or not chosen since they were, has no numbers
    const auto distance = [&]( const JawMap* jawMap, const float Coloring::DeviationStatistics::* value )
    {
        return jawMap ? Utils::Strings::roundToString( jawMap->statistics.*value, millimetres, precision )
                      : std::string( "-" );
    };
    const auto share = []( const JawMap* jawMap )
    {
        return jawMap ? Utils::Strings::roundToString( jawMap->statistics.withinTolerance * 100.f, "%", 1 )
                      : std::string( "-" );
    };
    const std::vector<std::array<std::string, 3>> rows = {
        { std::string(), s_tr( "Upper" ), s_tr( "Lower" ) },
        { s_tr( "Minimum" ), distance( upperMap, &Coloring::DeviationStatistics::min ),
          distance( lowerMap, &Coloring::DeviationStatistics::min ) },
        { s_tr( "Maximum" ), distance( upperMap, &Coloring::DeviationStatistics::max ),
          distance( lowerMap, &Coloring::DeviationStatistics::max ) },
        { s_tr( "Mean" ), distance( upperMap, &Coloring::DeviationStatistics::meanAbs ),
          distance( lowerMap, &Coloring::DeviationStatistics::meanAbs ) },
        { fmt::format(
              f_tr( "Within {}" ), Utils::Strings::roundToString( settings_.tolerance, millimetres, precision ) ),
          share( upperMap ), share( lowerMap ) } };
    // the columns fill the dialog, equal where the widest text of each fits its share - as the rows of buttons
    // are laid out; left to itself, a table in a window that sizes itself huddles to the left
    std::vector<std::string> widest( 3 );
    for ( const auto& row : rows )
        for ( size_t column = 0; column < row.size(); ++column )
            if ( ImGui::CalcTextSize( row[column].c_str() ).x > ImGui::CalcTextSize( widest[column].c_str() ).x )
                widest[column] = row[column];
    const auto columnWidths = ImGuiHelpers::calcButtonColumnWidths( widest );
    if ( ImGui::BeginTable(
             "##ScanDeviationStatistics", 3, ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX ) )
    {
        for ( const float width : columnWidths )
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, width );
        for ( const auto& row : rows )
            for ( const auto& text : row )
            {
                ImGui::TableNextColumn();
                ImGui::TextUnformatted( text.c_str() );
            }
        ImGui::EndTable();
    }
    // above zero the base lies outside the other model: taken off since, unless the base is the later of the two
    const bool baseIsLater = baseModel_ == Model::JawScan && model_ == Model::OriginalScan;
    SI::UI::hintText(
        baseIsLater ? s_tr( "Above zero: material was added." ) : s_tr( "Above zero: material was removed." ) );
    SI::UI::hintText(
        baseIsLater ? s_tr( "Below zero: material was removed." ) : s_tr( "Below zero: material was added." ) );

    const std::string recalculateLabel = s_tr( "Recalculate" );
    const std::string recalculateTooltip = s_tr( "Measure the model again after it was changed." );
    if ( SI::UI::button( SI::UI::ButtonType::Main, recalculateLabel.c_str(), {}, recalculateTooltip.c_str() ) )
        recalculate_();
}

MR_REGISTER_RIBBON_ITEM( ScanDeviationPlugin )
