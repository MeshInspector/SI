#include "FakeGingivaDeformPlugin.h"

#include "DeveloperModePlugin.h"
#include "GingivaBaseEditor.h"
#include "PluginsManager.h"
#include "SIUIElements.h"
#include "UIUtils.h"

#include "SmileInspectorBasicUtils/ColorGingiva.h"
#include "SmileInspectorBasicUtils/GingivaUtils.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DentalGeometry/GingivaGeneration.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/Threading.h"

#include "DataModel/Aligner.h"
#include "DataModel/CaseObjects.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/GingivaType.h"
#include "DataModel/PrintableModel.h"

#include "Utils/FloatUtils.h"

#include "MRViewer/MRRibbonSchema.h"

//  #pragma optimize( "", off )

namespace
{

FakeGingivaDeformPlugin* sInstance{ nullptr };

std::string addSalt( const std::string label, const JawType jawType )
{
    return label + "##gingiva_" + toString( jawType );
}

bool sDrawDeformationSettings( FakeGingivaGeneratorParams& params, const JawType jawType )
{
    bool needUpdate = false;
    auto& toggles = params.heuristics.toggles;
    auto& settings = params.heuristics.settings;

    // clang-format off
    needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Inflation Margin" ), jawType ).c_str(), params.bezier1OffsetRatio_, 0.001f, -1.0f, 1.0f ) || needUpdate;
    needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Inflation Middle" ), jawType ).c_str(), params.bezier2OffsetRatio_, 0.001f, -1.0f, 1.0f ) || needUpdate;
    needUpdate = SI::UI::checkbox( addSalt( s_tr( "Enforce Arch Monotonic Curves" ), jawType ).c_str(), &toggles.archMonotonic ) || needUpdate;
    // Arch-monotonic settings are only meaningful for people who are actively tuning the
    // heuristic; hide the block from regular users entirely.
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        if ( auto archBlock = SI::UI::CollapsingBlock( addSalt( s_tr( "Enforce Arch Monotonic Settings" ), jawType ).c_str() ) )
        {
            ImGui::BeginDisabled( !toggles.archMonotonic );
            auto& archSettings = settings.archMonotonic;
            needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Max Iterations" ) + "##arch", jawType ).c_str(), archSettings.maxIterations, 1, 0, 50 ) || needUpdate;
            // shrinkFactor == 1.0 disables the shrink move. Allow the whole [0.1, 1.0] range.
            needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Shrink Factor" ) + "##arch", jawType ).c_str(), archSettings.shrinkFactor, 0.01f, 0.1f, 1.0f ) || needUpdate;
            needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Min Alpha" ) + "##arch", jawType ).c_str(), archSettings.minAlpha, 0.01f, 0.0f, 1.0f ) || needUpdate;
            // rotationStepDeg == 0 disables the rotate move. Range picked to span "gentle" ... "aggressive".
            needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Rotation Step deg" ) + "##arch", jawType ).c_str(), archSettings.rotationStepDeg, 0.1f, 0.0f, 30.0f ) || needUpdate;
            needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Max Rotation deg" ) + "##arch", jawType ).c_str(), archSettings.maxRotationDeg, 1.0f, 0.0f, 89.0f ) || needUpdate;
            needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "T Samples" ) + "##arch", jawType ).c_str(), archSettings.numTSamples, 1, 1, 32 ) || needUpdate;
            needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Merged Eps" ) + "##arch", jawType ).c_str(), archSettings.mergedEps, 1e-4f, 0.0f, 1.0f ) || needUpdate;
            ImGui::EndDisabled();
        }
    }

    needUpdate = SI::UI::checkbox( addSalt( s_tr( "Skip Crowded Tooth Sides" ), jawType ).c_str(), &params.crowdingGingiva.skipWallSlices ) || needUpdate;
    ImGuiHelpers::setEnabledTooltipIfHovered( s_tr(
        "A tooth pushed out of the arch sits too deep on its crowded side and pulls the gingiva into "
        "a dent there. With this on, that side of the tooth is treated as missing: the gingiva runs "
        "from one neighbour to the other instead of following the dent. It still stays attached to "
        "the crown itself." ).c_str() );
    {
        auto& detectionSettings = params.crowdingDetection;
        auto& gingivaSettings = params.crowdingGingiva;
        ImGui::BeginDisabled( !gingivaSettings.skipWallSlices );
        // Capped at 180 for the same reason as in the Export panel: past it every tooth is flagged.
        needUpdate = MR::UI::drag<MR::AngleUnit>( addSalt( s_tr( "Protrusion Angle" ) + "##crowding", jawType ).c_str(), detectionSettings.protrusionAngle, MR::PI_F / 180.f, 0.0f, MR::PI_F ) || needUpdate;
        needUpdate = SI::UI::checkbox( addSalt( s_tr( "Keep Bottom Monotonic" ) + "##crowding", jawType ).c_str(), &gingivaSettings.keepBottomMonotonic ) || needUpdate;
        needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Also Skip Points On Neighbours" ) + "##crowding", jawType ).c_str(), gingivaSettings.neighbourSlicesToSkip, 1, 0, 6 ) || needUpdate;

        // The three left behind /si shape the bridge itself; the ones above are what a technician
        // actually turns on a case.
        if ( DeveloperModePlugin::isDeveloperModeEnabled() )
        {
            if ( auto crowdingBlock = SI::UI::CollapsingBlock( addSalt( s_tr( "Skip Crowded Tooth Sides Settings" ), jawType ).c_str() ) )
            {
                needUpdate = SI::UI::checkbox( addSalt( s_tr( "Signed Protrusion Angle" ) + "##crowding", jawType ).c_str(), &detectionSettings.useSignedAngle ) || needUpdate;
                needUpdate = SI::UI::checkbox( addSalt( s_tr( "Hard Bridge" ) + "##crowding", jawType ).c_str(), &gingivaSettings.useHardSliceBridge ) || needUpdate;
                needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Bridge Ramp End T" ) + "##crowding", jawType ).c_str(), gingivaSettings.sliceBridgeRampEndT, 0.01f, 0.01f, 0.5f ) || needUpdate;
            }
        }
        ImGui::EndDisabled();
    }
    // clang-format on

    return needUpdate;
}

bool sDrawDeformationSettingsAdvanced( FakeGingivaGeneratorParams& params, const JawType jawType )
{
    bool needUpdate = false;

    // clang-format off
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        needUpdate = SI::UI::checkbox( addSalt( s_tr( "Close Bottom" ), jawType ).c_str(), &params.closeBottom ) || needUpdate;
    }

    needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Margin X Res" ), jawType ).c_str(), params.marginGridResolution.x, 1, 4, 12 ) || needUpdate;
    needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Margin Y Res" ), jawType ).c_str(), params.marginGridResolution.y, 1, 4, 12 ) || needUpdate;
    needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Gap X Res" ), jawType ).c_str(), params.teethGapGridXResolution, 1, 3, 8 ) || needUpdate;
    needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Z Res" ), jawType ).c_str(), params.gingivaGridZResolution, 1, 5, 20 ) || needUpdate;

    needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "B1-z" ), jawType ).c_str(), params.bezier1ZRatio_, 0.01f, -1.0f, 1.0f ) || needUpdate;
    needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "B1-n" ), jawType ).c_str(), params.bezier1OffsetRatio_, 0.001f, -1.0f, 1.0f ) || needUpdate;
    needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "B2-z" ), jawType ).c_str(), params.bezier2ZRatio_, 0.01f, -1.0f, 1.0f ) || needUpdate;
    needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "B2-n" ), jawType ).c_str(), params.bezier2OffsetRatio_, 0.001f, -1.0f, 1.0f ) || needUpdate;
    needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Gaps Smooth" ), jawType ).c_str(), params.gapSmoothingRate_, 0.01f, 0.0f, 1.0f ) || needUpdate;

    float marginPivotSoftness = params.marginPivotSoftness.value_or( 0.f );
    if ( MR::UI::drag<MR::LengthUnit>( addSalt( s_tr( "Margin Corner Softness" ), jawType ).c_str(), marginPivotSoftness, 0.005f, 0.0f, 0.5f ) )
    {
        params.marginPivotSoftness = marginPivotSoftness;
        needUpdate = true;
    }
    ImGuiHelpers::setEnabledTooltipIfHovered( s_tr(
        "Above zero, each corner where the margin grid turns from the buccal or lingual side to the side facing "
        "a neighbour is the weighted mean of the margin points close to the extreme one, so two near-equal bumps "
        "no longer make the gingiva jump between stages. At zero the corner is the extreme point." ).c_str() );

    // clang-format on
    return needUpdate;
}

bool sDrawPostProcessingSettings( FakeGingivaGeneratorParams& params, const JawType jawType )
{
    bool needUpdate = false;
    auto& toggles = params.heuristics.toggles;
    auto& settings = params.heuristics.settings;

    // clang-format off
    needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Smooth level" ), jawType ).c_str(), params.postProcessParams.initialRelaxIters, 1, 0, 30 ) || needUpdate;
    needUpdate = SI::UI::checkbox( addSalt( s_tr( "Smooth Layer Rings" ), jawType ).c_str(), &toggles.smoothLayerRings ) || needUpdate;
    if ( auto smoothBlock = SI::UI::CollapsingBlock( addSalt( s_tr( "Smooth Layer Rings Settings" ), jawType ).c_str() ) )
    {
        ImGui::BeginDisabled( !toggles.smoothLayerRings );
        needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Smooth Iterations" ), jawType ).c_str(), settings.smoothLayerRings.iterations, 1, 1, 25 ) || needUpdate;
        needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Smooth Factor" ), jawType ).c_str(), settings.smoothLayerRings.factor, 0.01f, 0.0f, 1.0f ) || needUpdate;
        needUpdate = SI::UI::checkbox( addSalt( s_tr( "Do not use on last teeth" ), jawType ).c_str(), &settings.smoothLayerRings.skipLastTeeth ) || needUpdate;
        needUpdate = SI::UI::checkbox( addSalt( s_tr( "Keep Volume" ), jawType ).c_str(), &settings.smoothLayerRings.keepVolume ) || needUpdate;
        ImGui::EndDisabled();
    }

    // clang-format on

    return needUpdate;
}

bool sDrawPostProcessingSettingsAdvanced( FakeGingivaGeneratorParams& params, const JawType jawType )
{
    bool needUpdate = false;

    // clang-format off
    needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Selfis Check Iters" ), jawType ).c_str(), params.postProcessParams.selfisCheckIters, 1, 0, 20 ) || needUpdate;
    needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Selfis Expand Hops" ), jawType ).c_str(), params.postProcessParams.selfisExpandHops, 1, 0, 10 ) || needUpdate;
    needUpdate = MR::UI::drag<MR::NoUnit>( addSalt( s_tr( "Selfis Relax Iters" ), jawType ).c_str(), params.postProcessParams.selfisRelaxIters, 1, 0, 20 ) || needUpdate;

    // clang-format on
    return needUpdate;
}

// a jaw set to the real gingiva keeps its FakeGingiva object, but the real gingiva plugin serves it
std::vector<JawType> sCollectFakeGingivaJaws( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    std::vector<JawType> jawTypes = DataModel::getActiveJawTypes();
    const std::vector<JawType> realGingivaJawTypes =
        DataModel::getJawTypesWithGingivaType( jawPair, DataModel::GingivaType::RealGingiva );
    std::erase_if(
        jawTypes, [&realGingivaJawTypes]( const JawType jawType )
        { return std::ranges::find( realGingivaJawTypes, jawType ) != realGingivaJawTypes.end(); } );
    return jawTypes;
}

} // namespace

void FakeGingivaDeformPlugin::fillPresetFromConfig_( FakeGingivaGeneratorParams& params ) const
{
    params.heuristics.settings = heuristicsSettings_;
    params.crowdingDetection = crowdingDetectionSettings_;
    params.crowdingGingiva = crowdingGingivaSettings_;
    if ( !params.marginPivotSoftness )
        params.marginPivotSoftness = MLHelpers::getConfig<float, "technical.Gingiva.marginPivotSoftness">();
}

bool FakeGingivaDeformPlugin::drawPresetButtons_(
    FakeGingivaGeneratorParams& params, const JawType jawType,
    std::optional<DataModel::GingivaBaseSettings>& presetBase )
{
    bool presetChosen = false;
    const float buttonWidth = ImGuiHelpers::calcItemWidth( (int)fakeGingivaParametersPresets_.presets.size() );
    const ImVec2 presetsButtonSize( buttonWidth, 32 * MR::UI::scale() );

    bool skipSameLine = true;
    for ( const auto& preset : fakeGingivaParametersPresets_.presets )
    {
        if ( skipSameLine )
            skipSameLine = false;
        else
            ImGui::SameLine();

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, addSalt( preset.first, jawType ).c_str(), presetsButtonSize ) )
        {
            params = preset.second.at( jawType );
            presetBase = params.deprecatedGingivaBase();
            if ( presetBase )
                SI::setJawBasis( *presetBase, jawPair_, jawType );
            presetChosen = true;
        }
    }
    return presetChosen;
}

bool FakeGingivaDeformPlugin::drawPerJawSettings_(
    FakeGingivaGeneratorParams& params, const JawType jawType, const SettingsGroup group,
    std::optional<DataModel::GingivaBaseSettings>& presetBase )
{
    SI::UI::sectionHeaderInline( fmt::format( f_tr( "{} jaw gingiva settings" ), toString( jawType ) ).c_str() );

    const bool isDeformation = group == SettingsGroup::Deformation;
    bool needUpdate = isDeformation && drawPresetButtons_( params, jawType, presetBase );

    const std::string basicLabel = fmt::format( f_tr( "Basic {} Gingiva Params" ), toString( jawType ) );
    if ( auto basicBlock = SI::UI::CollapsingBlock( basicLabel.c_str() ) )
    {
        needUpdate = ( isDeformation ? sDrawDeformationSettings( params, jawType )
                                     : sDrawPostProcessingSettings( params, jawType ) ) ||
            needUpdate;
        const std::string advancedLabel = fmt::format( f_tr( "Advanced {} Gingiva Params" ), toString( jawType ) );
        if ( auto advancedBlock = SI::UI::CollapsingBlock( advancedLabel.c_str() ) )
            needUpdate = ( isDeformation ? sDrawDeformationSettingsAdvanced( params, jawType )
                                         : sDrawPostProcessingSettingsAdvanced( params, jawType ) ) ||
                needUpdate;
    }

    return needUpdate;
}

struct FakeGingivaDeformStyle : public BaseDialogStyle
{
    FakeGingivaDeformStyle()
    {
        dialogWidth_ =
            MLHelpers::getConfig<float, "technical.Plugins.FakeGingivaDeformPlugin.DialogStyle.dialogWidth">();
    }
};

FakeGingivaDeformPlugin::FakeGingivaDeformPlugin() : PluginParent( "Fake Gingiva Deform Plugin" )
{
    sInstance = this;
}

FakeGingivaDeformPlugin::~FakeGingivaDeformPlugin()
{
    sInstance = nullptr;
}

FakeGingivaDeformPlugin* FakeGingivaDeformPlugin::instance()
{
    return sInstance;
}

std::string FakeGingivaDeformPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();

    if ( DataModel::getLibraryFromScene() )
        return s_tr( "No FakeGingiva need for Library" );

    if ( const auto checkTeethExists = DataModel::checkTeethExists( DataModel::getActiveJawPair() ); !checkTeethExists )
        return checkTeethExists.error();

    if ( sCollectFakeGingivaJaws( DataModel::getActiveJawPair() ).empty() )
        return s_tr( "Every jaw is set to the real gingiva" );

    const auto& currentCaseType = DataModel::getActiveJawPair()->getCaseType();
    const auto requestedCaseGingivaType = DataModel::getGingivaTypeByCaseType( currentCaseType );
    if ( ( requestedCaseGingivaType ) && ( *requestedCaseGingivaType == DataModel::GingivaType::FakeGingiva ) )
        return "";
    else
        return fmt::format(
            f_tr( "For current CaseType [{}] non-fake gingiva type [{}] is selected into config" ),
            MLHelpers::JsonReflection::serializeObject( currentCaseType ).toStyledString(),
            MLHelpers::JsonReflection::serializeObject( requestedCaseGingivaType ).toStyledString() );
}

bool FakeGingivaDeformPlugin::onSmilePluginEnable_()
{
    jawPair_ = DataModel::getActiveJawPair();
    availableJawTypes_ = sCollectFakeGingivaJaws( jawPair_ );

    // set some default params
    std::unordered_map<JawType, bool> needUpdateJaw;
    for ( const auto jawType : availableJawTypes_ )
    {
        needUpdateJaw[jawType] = true;
    }

    addFakeGingivaIfNeededAndSetDeformer_();

    updateGingiva_( needUpdateJaw );

    connectToSignals_();

    const auto teeth = DataModel::getTeeth( jawPair_, JawType::Unknown, toothType_ );
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : teeth )
    {
        tooth->setVisualizePropertyMask(
            MR::MeshVisualizePropertyType::PolygonOffsetFromCamera, MR::ViewportMask::all() );
    }

    Logs::info( "Enable fake gingiva deformer" );
    return true;
}

bool FakeGingivaDeformPlugin::onSmilePluginDisable_()
{
    dataConnection_.disconnect();

    jawPair_ = nullptr;

    // default
    showEdges_ = false;
    flatShading_ = false;

    Logs::info( "Disable fake gingiva deformer" );
    return true;
}

void FakeGingivaDeformPlugin::preDraw_()
{
    flushPendingUpdatesNow();
}

void FakeGingivaDeformPlugin::flushPendingUpdatesNow()
{
    if ( !jawsToUpdateMap_.empty() )
    {
        updateGingiva_( jawsToUpdateMap_ );
        jawsToUpdateMap_.clear();
    }
}

void FakeGingivaDeformPlugin::createDialogStyle_()
{
    style_ = std::make_unique<FakeGingivaDeformStyle>();
}

void FakeGingivaDeformPlugin::drawDialogContent_( ImGuiContext* )
{
    drawDeformationParams();
    drawPostProcessingParams();
}

void FakeGingivaDeformPlugin::drawDeformationParams()
{
    drawDisplayControls_();
    SI::UI::sectionHeaderInline( _tr( "Fake gingiva shape" ) );
    drawJawsSettings_( SettingsGroup::Deformation );
}

void FakeGingivaDeformPlugin::drawPostProcessingParams()
{
    SI::UI::sectionHeaderInline( _tr( "Fake gingiva post-processing" ) );
    drawJawsSettings_( SettingsGroup::PostProcessing );
}

void FakeGingivaDeformPlugin::drawDisplayControls_()
{
    if ( DeveloperModePlugin::isDeveloperModeEnabled() ||
         MLHelpers::getConfig<bool, "technical.Plugins.FakeGingivaDeformPlugin.showMarginLineButton">() )
        if ( const auto marginPlugin = PluginsManager::getPluginByName( "Margin Line Editor" ) )
        {
            bool marginOn = marginPlugin->isActive();
            const MR::Vector2f buttonSize{ ImGuiHelpers::calcItemWidth( 1 ), 0.f };
            if ( SI::UI::pushButton( SI::UI::ButtonType::Standard, _tr( "Edit margin line" ), buttonSize, marginOn ) )
            {
                if ( marginOn )
                    PluginsManager::activatePlugin( marginPlugin );
                else if ( const auto statePlugin = dynamic_cast<MR::StateBasePlugin*>( marginPlugin ) )
                    statePlugin->enable( false );
            }
        }

    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        if ( SI::UI::checkbox( _tr( "Show Edges" ), &showEdges_ ) )
        {
            for ( const JawType jawType : DataModel::getActiveJawTypes() )
            {
                auto gingivaObj = DataModel::getFakeGingiva( jawPair_, jawType );
                if ( gingivaObj )
                    gingivaObj->setVisualizeProperty(
                        showEdges_, MR::MeshVisualizePropertyType::Edges, MR::ViewportMask::all() );

                for ( auto& [_, printableModelObj] : DataModel::getPrintableModelsMap( jawPair_, jawType ) )
                    if ( printableModelObj )
                        printableModelObj->setVisualizeProperty(
                            showEdges_, MR::MeshVisualizePropertyType::Edges, MR::ViewportMask::all() );

                for ( auto& [_, alignerObj] : DataModel::getAlignersMap( jawPair_, jawType ) )
                    if ( alignerObj )
                        alignerObj->setVisualizeProperty(
                            showEdges_, MR::MeshVisualizePropertyType::Edges, MR::ViewportMask::all() );
            }
        }
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "For fake gingivae, printable models and aligners." ) );

        if ( SI::UI::checkbox( _tr( "Flat Shading" ), &flatShading_ ) )
        {
            for ( const JawType jawType : DataModel::getActiveJawTypes() )
            {
                auto gingivaObj = DataModel::getFakeGingiva( jawPair_, jawType );
                if ( gingivaObj )
                    gingivaObj->setVisualizeProperty(
                        flatShading_, MR::MeshVisualizePropertyType::FlatShading, MR::ViewportMask::all() );

                for ( auto& [_, printableModelObj] : DataModel::getPrintableModelsMap( jawPair_, jawType ) )
                    if ( printableModelObj )
                        printableModelObj->setVisualizeProperty(
                            flatShading_, MR::MeshVisualizePropertyType::FlatShading, MR::ViewportMask::all() );

                for ( auto& [_, alignerObj] : DataModel::getAlignersMap( jawPair_, jawType ) )
                    if ( alignerObj )
                        alignerObj->setVisualizeProperty(
                            flatShading_, MR::MeshVisualizePropertyType::FlatShading, MR::ViewportMask::all() );
            }
        }
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "For fake gingivae, printable models and aligners." ) );
    }
}

void FakeGingivaDeformPlugin::drawJawsSettings_( const SettingsGroup group )
{
    // the developer dialog draws both groups in one window, under the same block captions
    ImGui::PushID( static_cast<int>( group ) );
    bool needUpdate = false;
    std::unordered_map<JawType, bool> needUpdateJaws;
    for ( const auto jawType : availableJawTypes_ )
    {
        auto gingivaObj = DataModel::getFakeGingiva( jawPair_, jawType );
        if ( !gingivaObj )
            continue;
        auto params = gingivaObj->getGeneratorParams();
        const DataModel::GingivaBaseSettings jawBaseBefore = SI::getGingivaBaseOfJaw( jawPair_, jawType );

        std::optional<DataModel::GingivaBaseSettings> presetBase;
        auto paramsUpdated = drawPerJawSettings_( params, jawType, group, presetBase );
        needUpdate = paramsUpdated || needUpdate;
        if ( paramsUpdated )
        {
            needUpdateJaws[jawType] = true;
            gingivaObj->setGeneratorParams( params );
            // only a preset changes the base here: the base's own controls are the jaw's, in Settings
            if ( presetBase )
            {
                DataModel::setGingivaBase( jawPair_, jawType, *presetBase );
                commitGingivaBaseEdits( jawPair_, { { .jawType = jawType, .baseBeforeEdit = jawBaseBefore } } );
            }
        }
    }

    if ( needUpdate )
    {
        updateGingiva_( needUpdateJaws );
        // what a preset's GingivaBaseChanged queued for the next frame is built already
        for ( const auto& [jawType, _] : needUpdateJaws )
            jawsToUpdateMap_.erase( jawType );
    }
    ImGui::PopID();
}

void FakeGingivaDeformPlugin::drawDialog( ImGuiContext* ctx )
{
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        SmileBasePlugin::drawDialog( ctx );
    }
}

bool FakeGingivaDeformPlugin::addFakeGingivaIfNeededAndSetDeformer_()
{
    bool created = false;

    DataModel::GingivaMeshDeformerFunc deformer = [jawPair = jawPair_, toothType = toothType_](
                                                      const JawType jawType, const int stage,
                                                      const bool isRealTime ) -> MR::Expected<DataModel::GingivaResult>
    {
        if ( const auto fakeGingiva = DataModel::getFakeGingiva( jawPair, jawType ) )
        {
            Logs::trace( "Fake gingiva deformer: {} jaw, stage {}, generating", toString( jawType ), stage );
            const auto teeth = DataModel::getTeethPresented( jawPair, stage, jawType, toothType );
            const auto teethTransforms = DataModel::calcTeethStageOrCurrentTransforms( jawPair, teeth.index(), stage );

            if ( fakeGingiva->getMargins().empty() )
            {
                const auto allTeeth = DataModel::getTeeth( jawPair, jawType, DataModel::ExactToothType::Any );
                fakeGingiva->setMargins( SI::calculateMargins( allTeeth ) );
            }

            return SI::generateFakeGingivaMesh(
                jawPair, jawType, fakeGingiva->getMargins(), fakeGingiva->getGeneratorParams(), teeth, teethTransforms,
                isRealTime );
        }
        else
        {
            Logs::warn( "unable to find FakeGingiva object for generate mesh" );
            return MR::unexpected( "unable to find FakeGingiva object for generate mesh" );
        }
    };

    fakeGingivaParametersPresets_ = getFakeGingivaPresets();
    // Copy the shared numeric tuning out of the config registry into our plugin-owned,
    // non-static member. Doing it here (rather than caching a static reference) keeps the
    // copy fresh for every plugin-enable cycle and avoids coupling the plugin's lifetime to
    // the config system's internal caches.
    heuristicsSettings_ = MLHelpers::getConfig<
        FakeGingivaAdditionalProcessing::Settings, "technical.Gingiva.FakeGingivaAdditionalProcessing">();

    crowdingDetectionSettings_ =
        MLHelpers::getConfig<DataModel::CrowdingDetectionSettings, "technical.Gingiva.CrowdingDetection">();
    crowdingGingivaSettings_ =
        MLHelpers::getConfig<DataModel::CrowdingGingivaSettings, "technical.Gingiva.CrowdingSlices">();

    for ( auto& [presetName, preset] : fakeGingivaParametersPresets_.presets )
    {
        for ( auto& [jawType, jawParams] : preset )
        {
            fillPresetFromConfig_( jawParams );
            if ( !jawParams.deprecatedGingivaBase() )
                Logs::error(
                    "Fake gingiva preset '{}' has no gingiva base for the {} jaw: baseOcclusalShift, baseWidth and "
                    "baseLingualShift are all needed",
                    presetName, toString( jawType ) );
        }
    }

    auto deformerParams = getDefaultFakeGingivaPreset();
    for ( auto& [_jawType, jawParams] : deformerParams )
        fillPresetFromConfig_( jawParams );

    for ( const JawType jawType : availableJawTypes_ )
    {
        std::shared_ptr<DataModel::FakeGingiva> fakeGingiva;
        if ( auto gingivaFromCase = DataModel::getFakeGingiva( jawPair_, jawType ) )
        {
            fakeGingiva = gingivaFromCase;
            // a no-op after the case upgrade, and setGeneratorParams below would otherwise drop a base it missed
            DataModel::takeDeprecatedGingivaBase( jawPair_, jawType );
            auto currentParams = fakeGingiva->getGeneratorParams();
            // Numeric tuning is not serialized into the case, so any values deserialized
            // into `currentParams.heuristics.settings` are stale C++ defaults. Overwrite them with
            // the currently-configured values. The crowding structs are unreflected for the same
            // reason, so they come from the config too -- which also means a change made in the
            // panel lasts until the plugin is next enabled, not across sessions.
            currentParams.heuristics.settings = heuristicsSettings_;
            currentParams.crowdingDetection = crowdingDetectionSettings_;
            currentParams.crowdingGingiva = crowdingGingivaSettings_;
            fakeGingiva->setGeneratorParams( currentParams );
            deformerParams[jawType] = currentParams;
            created = true;
        }
        else if ( DataModel::getJaw( jawPair_, jawType ).operator bool() )
        {
            if ( const auto checkTeethExists = DataModel::checkTeethExists( jawPair_, jawType ); !checkTeethExists )
            {
                Logs::warn( "{}", checkTeethExists.error() );
                continue;
            }

            // no event: the gingiva is built below; a base of no width, from a preset without one, is not kept
            const DataModel::GingivaBaseSettings defaultBase = SI::getGingivaBaseOfJaw( jawPair_, jawType );
            const auto jaw = DataModel::getJaw( jawPair_, jawType );
            if ( jaw && !jaw->getGingivaBase() && defaultBase.baseWidth > 0.f )
                jaw->setGingivaBase( defaultBase );
            fakeGingiva = std::make_shared<DataModel::FakeGingiva>();
            fakeGingiva->setName( "Fake Gingiva" );

            addFakeGingiva( jawPair_, jawType, fakeGingiva ); // to DataModel
            // a jaw switched from the real gingiva before it had a fake one hands it the visibility of the real one
            if ( DataModel::getRealGingiva( jawPair_, jawType ) )
            {
                fakeGingiva->setVisible( false );
                Visibility::showGingivaOfJawType( jawPair_, jawType );
            }
            fakeGingiva->setGeneratorParams( deformerParams.at( jawType ) );
            created = true;
        }
        // Neither branch above has it when the jaw itself is absent
        if ( !fakeGingiva )
            continue;

        fakeGingiva->setThreadSafeGingivaDeformer( deformer );

        if ( fakeGingiva->getMargins().empty() )
        {
            // calculation for all existing teeth (for extracted as well), since they might be useful later (after
            // unextraction)
            fakeGingiva->setMargins( SI::calculateMargins( DataModel::getTeeth( jawPair_, jawType, toothType_ ) ) );
        }
    }
    return created;
}

void FakeGingivaDeformPlugin::connectToSignals_()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::GingivaBaseChanged )
            {
                jawsToUpdateMap_[static_cast<EventDataGingivaBaseChanged*>( event.data() )->jawType] = true;
                return;
            }
            const DentalBitset changedIds = collectTeethGingivaFollows( event, jawPair_, toothType_ );
            if ( !changedIds.empty() )
            {
                // signal may be obtained from animation
                std::unordered_map<JawType, bool> needUpdateJaws;
                for ( ToothID id : changedIds )
                    needUpdateJaws[id.jawType()] = true;

                // mesh/crown-split change invalidates the cached margins; drop them for the affected jaws
                if ( event.type() == Event::Type::TeethMeshChanged || event.type() == Event::Type::TeethCrownChanged )
                    for ( const auto& [jawType, needUpdate] : needUpdateJaws )
                        if ( needUpdate )
                            if ( const auto fakeGingiva = DataModel::getFakeGingiva( jawPair_, jawType ) )
                                fakeGingiva->setMargins( {} );

                // we prepare gingiva data for update in separate thread and flush data in main thread
                if ( !Threading::isMainThread() )
                {
                    updateGingiva_( needUpdateJaws );
                }
                else
                {
                    if ( needUpdateJaws.contains( JawType::Upper ) )
                        jawsToUpdateMap_[JawType::Upper] = true;

                    if ( needUpdateJaws.contains( JawType::Lower ) )
                        jawsToUpdateMap_[JawType::Lower] = true;
                }
            }
        } );
}

void FakeGingivaDeformPlugin::updateGingiva_( const std::unordered_map<JawType, bool>& jawsToUpdateMap )
{
    std::vector<GingivaData> gingivaDatas;
    for ( const JawType jawType : availableJawTypes_ )
    {
        if ( !jawsToUpdateMap.contains( jawType ) || !jawsToUpdateMap.at( jawType ) )
            continue;

        const auto gingivaObj = DataModel::getFakeGingiva( jawPair_, jawType );
        if ( !gingivaObj )
        {
            Logs::error( "FakeGingivaDeformPlugin::updateGingiva_: no gingiva" );
            continue;
        }
        // Traced per step: SI-4255 hung somewhere between one jaw's mesh and the next one's, and the
        // generation itself logs nothing until the margin ranges are in
        Logs::trace( "updateGingiva_: {} jaw, collecting teeth", toString( jawType ) );
        const int currentStageIndex = DataModel::getActiveStageIndex();
        const bool colorize = Coloring::isColorizeGingiva();
        const auto teeth = DataModel::getTeethPresented( jawPair_, currentStageIndex, jawType, toothType_ );
        const auto teethTransforms =
            DataModel::calcTeethStageOrCurrentTransforms( jawPair_, teeth.index(), std::nullopt );

        Logs::trace( "updateGingiva_: {} jaw, stage {}, generating", toString( jawType ), currentStageIndex );
        auto res = generateFakeGingivaData( jawPair_, jawType, teeth, teethTransforms, gingivaObj, colorize, true );
        if ( !res )
        {
            Logs::error( "generateFakeGingivaMesh failed for jaw: {}, error: {}.", toString( jawType ), res.error() );
            continue;
        }
        gingivaDatas.push_back( std::move( *res ) );
    }

    Logs::trace( "updateGingiva_: flushing {} jaws", gingivaDatas.size() );
    flushGingivaDataOnMainThread( std::move( gingivaDatas ) );
}

MR_REGISTER_RIBBON_ITEM( FakeGingivaDeformPlugin )
