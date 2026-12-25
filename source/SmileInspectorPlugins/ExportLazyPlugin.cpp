#include "ExportLazyPlugin.h"

#include "CaseExportBilling.h"
#include "CutRootsByGingivaPlugin.h"
#include "ExportFilesNaming.h"
#include "ManualFillersPlugin.h"
#include "PointInterpolationWidgets.h"
#include "PrintingMeshHealer.h"
#include "SaveCasePlugin.h"

#include "SmileInspectorCommonPlugins/CaseManagementWithProgress.h"
#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/GingivaDeformPlugins.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/RibbonUtils.h"
#include "SmileInspectorCommonPlugins/SharedTextures.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/StagePlayerPlugin.h"
#include "SmileInspectorCommonPlugins/TeethMovementTableWidget.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DentalGeometry/CaseExport.h"
#include "DentalGeometry/FillerUtils.h"
#include "DentalGeometry/GingivaGeneration.h"
#include "DentalGeometry/PrintableModelUtils.h"

#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/ExportApproval.h"
#include "DataModelUtils/ExternalStorage.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/LibrariesFixtureBaseManager.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"

#include "DataModel/Aligner.h"
#include "DataModel/FakeGingiva.h"
#include "DataModel/GingivaType.h"
#include "DataModel/PrintableMatrix.h"
#include "DataModel/PrintableModel.h"
#include "DataModel/Stage.h"
#include "DataModel/Stages.h"
#include "DataModel/ToothChart.h"
#include "DataModel/ToothStagesUtils.h"
#include "DataModel/Veneer.h"

#include "Geometry/GeometryDumper.h"
#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/VectorUtils.h"

#include "Utils/execute.h"
#include "Utils/FileIO.h"
#include "Utils/IndexedDB.h"
#include "Utils/JsonUtils.h"
#include "Utils/MergeType.h"
#include "Utils/StringUtils.h"

#include "MRMesh/MRBestFit.h"
#include "MRMesh/MRConfig.h"
#include "MRMesh/MRFinally.h"
#include "MRMesh/MRMeshDecimate.h"
#include "MRMesh/MRMeshLoad.h"
#include "MRMesh/MRMeshSave.h"
#include "MRMesh/MRMeshSubdivide.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRSystem.h"
#include "MRMesh/MRZip.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRI18n.h"
#include "MRViewer/MRLocale.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRUITestEngine.h"
#include "MRViewer/MRUnits.h"

#ifdef EMSCRIPTEN
#include <emscripten.h>
#endif

namespace
{

const std::string EXPORT_LAZY_PLUGIN_NAME = "Export";

constexpr MR::Color CRITICAL_VIOLATION_MESSAGE_COLOR = MR::Color::red();
constexpr MR::Color VIOLATION_MESSAGE_COLOR = MR::Color::yellow();
constexpr MR::Color NO_VIOLATION_MESSAGE_COLOR = MR::Color::green();
constexpr MR::Color BACKGROUND_COLOR = MR::Color( 30, 30, 30 );
constexpr MR::Color ALT_BACKGROUND_COLOR = MR::Color( 70, 70, 70 );
constexpr ImVec2 VIOLATION_TABLE_SIZE = { 640.0f, 480.0f };
// The scroll of the five per-tooth tables of the scalloped trimline, unscaled px
constexpr float cScallopedTrimlineTablesHeightUnscaled = 320.f;
// How many lines of engraving the table of a fixture base shows before it scrolls
constexpr int cEngravingRowsShown = 4;
// Caption of engraving type button keeps only this from its sides: column stays narrow
constexpr float cEngravingTypePaddingXUnscaled = 2.f;
// What height of label is: not font size, whole text as tall as this
constexpr const char* cTextHeightTooltip = _t(
    "Height of the whole text, from the top of its tallest letter to the bottom of its lowest one, at most: where the text does not fit at it, it is made lower." );
// Make Hollow and Fill With Grid by the design, unscaled px; a longer caption widens them
constexpr float cHollowButtonsWidthUnscaled = 154.f;
// The wall thickness beside Make Hollow by the design, unscaled px: lower than the button
constexpr float cHollowSliderHeightUnscaled = 28.f;
// Rebuild Trimline / Reset Trimline by the design, unscaled px; a longer caption widens it
constexpr float cTrimlineButtonWidthUnscaled = 200.f;
// Above and below the checkbox in a cell of the export table, unscaled px: the box of 16 and these make the row of 27
// the design has
constexpr float cExportTableCellPaddingYUnscaled = 5.5f;
// Round the export table on its grey plate - over the buttons of the jaws, beside and under the grid, unscaled px
constexpr float cExportTablePlatePaddingUnscaled = 8.f;

// Names of the presets in clinical.Export.SettingsPresets, which xgettext does not scan, seeded here for extraction:
// the dialog shows the name of the config through s_tr and knows its own presets by them
constexpr const char* EXPORT_PRESET_PRINTABLE_MODEL_WITH_FILLERS = _t( "Printable Model With Fillers" );
// the doctor mode does not offer it
constexpr const char* EXPORT_PRESET_SIMPLE_PRINTABLE_MODEL = _t( "Simple Printable Model" );
constexpr const char* EXPORT_PRESET_DIRECT_PRINTED_ALIGNERS = _t( "Direct Printed Aligners" );

// What every text template takes (DataModel::templatePlaceholders) and how a value is formatted; a field adds its own
constexpr const char* TEMPLATE_PLACEHOLDERS_HINT = _t(
    "Placeholders: ${CaseName}, ${CaseCode}, ${ExternalId}, ${PatientFirstName}, ${PatientLastName}, ${PatientName}, "
    "${PatientInitials}, ${Stage}, ${MaxStage}, ${Jaw}, ${JawLetter}.\n"
    "A format follows a colon: ${Stage:02} - two digits, ${PatientLastName:digits:-5} - the last five digits, "
    "${PatientLastName:+3} - the first three characters, ${PatientLastName:nospaces:+3} - the same without spaces." );

// The tooltip of a template field: the common placeholders, then what is the field's own (translated)
void sTemplateTooltipIfHovered( const std::string& ownPart )
{
    // put together only when shown: every field asks every frame, a fixture base has a field per line
    if ( !ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) || ImGui::IsItemActive() )
        return;
    const std::string tooltip = s_tr( TEMPLATE_PLACEHOLDERS_HINT ) + "\n" + ownPart;
    ImGuiHelpers::setEnabledTooltipIfHovered( tooltip.c_str() );
}

ExportLazyPlugin* sInstance{ nullptr };

struct DragFloatSetup
{
    float min, max, step;
    MLHELPERS_REFLECTED(("Min", min)("Max", max)("Step", step))
};

std::vector<iExportChecker::Violation> checkViolations()
{
    const auto& checkersNames = MLHelpers::getConfig<std::vector<std::string>, "clinical.Export.Checkers">();
    std::vector<std::shared_ptr<iExportChecker>> checkers;
    for ( const auto& checkerName : checkersNames )
    {
        if ( auto checker = makeChecker( checkerName ) )
        {
            checkers.push_back( checker );
        }
        else
        {
            Logs::error( "Unknown export checker type: {}", checkerName );
        }
    }
    std::vector<iExportChecker::Violation> violations;
    for ( const auto& checker : checkers )
    {
        if ( auto violation = checker->run() )
        {
            violations.push_back( std::move( violation.value() ) );
        }
    }
    return violations;
}

// The icon of a preset of the config by its name; none for a preset the design draws none for
const char* sPresetIcon( const std::string& presetName )
{
    if ( presetName == EXPORT_PRESET_PRINTABLE_MODEL_WITH_FILLERS )
        return "export_preset_printable_model_with_fillers.svg";
    if ( presetName == EXPORT_PRESET_DIRECT_PRINTED_ALIGNERS )
        return "export_preset_aligners.svg";
    return nullptr;
}

// Width that takes the whole row, less the label drawn right of the item and whatever follows it
float sFullWidthWithLabel( const char* label, const float reserved = 0.f )
{
    return -( ImGui::CalcTextSize( label ).x + ImGui::GetStyle().ItemInnerSpacing.x + reserved );
}

std::string sFixtureBaseReapplyHint()
{
    return s_tr(
        "A model that already has a fixture base keeps it as it is. To change it: uncheck Add Fixture Base and press "
        "Apply All to remove it, then check it again, adjust it and press Apply All once more.\n"
        "Important: the fixture base settings are not saved with the case or a preset, and the offsets are reset "
        "when the Export dialog is closed." );
}

bool getSavedModel()
{
    return MR::Config::instance().getBool( "SmileInspector.plugins.Export.SavedModel" );
}

const std::vector<std::pair<std::string, ExportSettings>>& getExportSettingsPresets()
{
    return MLHelpers::getConfig<
        std::vector<std::pair<std::string, ExportSettings>>, "clinical.Export.SettingsPresets">();
}

const std::vector<DataModel::ScallopedTrimlineParams> getTrimlinePresets()
{
    return MLHelpers::getConfig<std::vector<DataModel::ScallopedTrimlineParams>, "clinical.Export.TrimlinePresets">();
}

const DragFloatSetup& getFillerVerticalScaleLimits()
{
    return MLHelpers::getConfig<DragFloatSetup, "technical.ExportPlugin.FillerVerticalScaleLimits">();
}

const DragFloatSetup& getFillerHorisontalCrownScaleLimits()
{
    return MLHelpers::getConfig<DragFloatSetup, "technical.ExportPlugin.FillerHorisontalCrownScaleLimits">();
}

const DragFloatSetup& getFillerHorisontalMarginScaleLimits()
{
    return MLHelpers::getConfig<DragFloatSetup, "technical.ExportPlugin.FillerHorisontalMarginScaleLimits">();
}

const DragFloatSetup& getFillerHorisontalRootScaleLimits()
{
    return MLHelpers::getConfig<DragFloatSetup, "technical.ExportPlugin.FillerHorisontalRootScaleLimits">();
}

const DragFloatSetup& getFillerLengthScaleLimits()
{
    return MLHelpers::getConfig<DragFloatSetup, "technical.ExportPlugin.FillerLengthScaleLimits">();
}

const DragFloatSetup& getExpandShrinkLimits()
{
    return MLHelpers::getConfig<DragFloatSetup, "technical.ExportPlugin.ExpandShrinkLimits">();
}

const DragFloatSetup& getExpandLimits()
{
    return MLHelpers::getConfig<DragFloatSetup, "technical.ExportPlugin.ExpandLimits">();
}

const std::vector<std::string>& getExportSettingsPresetsNames()
{
    static const std::vector<std::string> names = []
    {
        std::vector<std::string> keys;
        for ( const auto& [key, _] : getExportSettingsPresets() )
            keys.push_back( key );
        return keys;
    }();
    return names;
}

void setSavedModes( bool savedModels )
{
    MR::Config::instance().setBool( "SmileInspector.plugins.Export.SavedModel", savedModels );
    MR::Config::instance().writeToFile();
}

// bool getZipOption()
//{
// #ifdef EMSCRIPTEN
//     return true;
// #else
//     return MLHelpers::getConfig<bool, "technical.Export.ZipDesktop">();
// #endif
// }

std::string modelKindName( const ExportModelKind kind )
{
    switch ( kind )
    {
    case ExportModelKind::PrintableModel:
        return s_tr( "Printable Model" );
    case ExportModelKind::PrintableMatrix:
        return s_tr( "Printable Matrix" );
    case ExportModelKind::Aligner:
        return s_tr( "Aligner" );
    case ExportModelKind::Fillers:
        return s_tr( "Fillers" );
    }
    return {};
}

std::string jawName( const JawType jawType )
{
    switch ( jawType )
    {
    case JawType::Upper:
        return s_tr( "Upper jaw" );
    case JawType::Lower:
        return s_tr( "Lower jaw" );
    case JawType::Unknown:
        break;
    }
    return s_tr( "Unknown jaw" );
}

// The modal dialog neither scrolls nor limits its height, hence the cap on listed lines.
std::vector<std::string> makeFailedModelsSummary( const std::map<StageAndJaw, std::set<ExportModelKind>>& failedModels )
{
    const auto maxLines = static_cast<size_t>(
        std::max( 1, MLHelpers::getConfig<int, "technical.Export.MaxLinesInFailedModelsSummary">() ) );

    std::vector<std::string> texts{ s_tr( "The following models were not generated:" ) };
    size_t listedLines = 0;
    for ( const auto& [stageAndJaw, kinds] : failedModels )
    {
        if ( listedLines >= maxLines )
            break;
        ++listedLines;

        std::string kindsStr;
        for ( const auto kind : kinds )
        {
            if ( !kindsStr.empty() )
                kindsStr += ", ";
            kindsStr += modelKindName( kind );
        }

        // TRANSLATORS: one line of the post-export summary: stage number, jaw name, models that failed to generate
        texts.push_back(
            fmt::format(
                f_tr( "Stage {}, {}: {}" ), stageAndJaw.stageIndex, jawName( stageAndJaw.jawType ), kindsStr ) );
    }

    if ( failedModels.size() > maxLines )
    {
        texts.push_back(
            fmt::format( f_tr( "Shown: {} of {}. See the log for the full list." ), maxLines, failedModels.size() ) );
    }

    return texts;
}

// Chooses how the filler profile hanging outside the tooth is pulled back; returns true when the mode has changed.
bool drawFillerProfileProjectionMode( CaseExport::FillerProfileProjectionParams& profileProjection, float itemWidth )
{
    static const std::vector<std::string> modeNames{ _t( "Off" ), _t( "Initial contour" ), _t( "Finished filler" ) };
    static const std::vector<std::string> modeTooltips{
        _t( "Keep the filler profile as it is built." ),
        _t( "Pull the section contour onto the tooth before the filler body is built." ),
        _t( "Pull the sections of the finished filler onto the teeth, smoothed by the laplacian." ) };

    const auto domainId = MR::Locale::findDomain( SMILEINSPECTOR_I18N_DOMAIN );
    int mode = static_cast<int>( profileProjection.mode );
    ImGui::SetNextItemWidth( itemWidth );
    if ( !SI::UI::combo(
             _tr( "Profile Projection" ), &mode, MR::Locale::translateAll( modeNames, domainId ), true,
             MR::Locale::translateAll( modeTooltips, domainId ) ) )
        return false;

    profileProjection.mode = static_cast<CaseExport::FillerProfileProjectionMode>( mode );
    return true;
}

// Fine tuning of the profile projection, developer mode only; returns true when any of the params has changed.
bool drawFillerProfileProjectionTuning(
    CaseExport::FillerProfileProjectionParams& profileProjection, const float itemWidth )
{
    bool changed = false;

    ImGui::SetNextItemWidth( itemWidth );
    changed |= SI::UI::slider( _tr( "Max Protrusion, mm" ), profileProjection.maxProtrusion, 0.0f, 1.0f, "%.2f" );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "A profile point farther outside the tooth is pulled back." ) );

    ImGui::SetNextItemWidth( itemWidth );
    changed |= SI::UI::slider(
        _tr( "Max Projection Distance, mm" ), profileProjection.maxProjectionDistance, 0.5f, 10.0f, "%.2f" );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "How far the tooth surface is searched under a protruding point." ) );

    ImGui::SetNextItemWidth( itemWidth );
    changed |= SI::UI::slider( _tr( "Surface Inset, mm" ), profileProjection.surfaceInset, 0.0f, 1.0f, "%.2f" );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "How deep under the tooth surface a pulled point is placed." ) );

    if ( profileProjection.mode == CaseExport::FillerProfileProjectionMode::InitialContour )
    {
        ImGui::SetNextItemWidth( itemWidth );
        changed |= SI::UI::slider( _tr( "Contour Smoothing Margin" ), profileProjection.contourSmoothingMargin, 0, 10 );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Contour points on each side of a pulled one joining the relax." ) );

        ImGui::SetNextItemWidth( itemWidth );
        changed |= SI::UI::slider(
            _tr( "Contour Smoothing Iterations" ), profileProjection.contourSmoothingIterations, 0, 10 );
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Relax iterations over the pulled span of the contour." ) );
        return changed;
    }

    ImGui::SetNextItemWidth( itemWidth );
    changed |=
        SI::UI::slider( _tr( "Section Band Width, mm" ), profileProjection.sectionBandWidth, 0.1f, 5.0f, "%.2f" );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "How far from the filler section the profile is corrected. Too wide a band pulls the middle of the "
             "filler wall onto the teeth." ) );

    ImGui::SetNextItemWidth( itemWidth );
    changed |= SI::UI::slider( _tr( "Smoothing Hops" ), profileProjection.smoothingHops, 0, 20 );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Laplacian region width around the pulled points, in edges." ) );

    return changed;
}

// An offset of the scalloped trimline in a plain field of ours, dragged or typed into; no bounds, as the raw input it
// replaced had none
bool sOffsetField( const char* id, float& value )
{
    // three decimals as the raw input showed: a drag rounds what it stores to its format, and fewer would cut a
    // preset's 0.125 to 0.13 at the first touch
    return SI::UI::drag( id, value, 0.01f, 0.f, 0.f, "%.3f" );
}

} // namespace

struct ExportDialogStyle : public BaseDialogStyle
{
    ExportDialogStyle()
    {
        dialogWidth_ = MLHelpers::getConfig<float, "technical.ExportPlugin.DialogStyle.dialogWidth">();
        infoTooltipText_ = _t(
            "<b>What:</b><br><tab>Export printable models or ready-to-print aligners.<br><b>How:</b><br>"
            "<tab>1. By default, the software generates <b>Printable Models</b> for thermoforming.<br>"
            "<tab>2. Optionally, enable <b>Aligner generation</b> for direct 3D printing.<br>"
            "<tab>3. Choose between <b>Basic</b> or <b>Scalloped Trimline</b> — you can manually adjust the trimline "
            "if needed.<br>"
            "<tab>4. Use options like <b>Make Hollow</b>, <b>Heal Meshes</b>, or <b>Engraving</b>.<br>"
            "<tab>5. Click Fillers <b>Generate</b> to generate fillers.<br>"
            "<tab>6. Click <b>Export</b> to generate files for production or sharing.<br>" );
    }
};

ExportLazyPlugin::ExportLazyPlugin()
  : PluginParent( EXPORT_LAZY_PLUGIN_NAME, WorkflowType::Export, MR::StatePluginTabs::Other, "workflow_export" )
{
    assert( !sInstance );
    sInstance = this;
}

ExportLazyPlugin::~ExportLazyPlugin()
{
    assert( sInstance == this );
    sInstance = nullptr;
}

ExportLazyPlugin* ExportLazyPlugin::instance()
{
    return sInstance;
}

std::string ExportLazyPlugin::disableReason_() const
{
    const auto& jawPair = DataModel::getActiveJawPair();

    const auto& currentCaseType = jawPair->getCaseType();
    if ( DataModel::getGingivaTypeByCaseType( currentCaseType ) )
    {
        for ( const auto jawType : DataModel::getActiveJawTypes() )
        {
            if ( const auto checkGumExists = DataModel::checkGingivaExists( jawPair, jawType ); !checkGumExists )
            {
                return checkGumExists.error();
            }
        }
    }

    return {};
}

bool ExportLazyPlugin::action()
{
    if ( isEnabled() )
        return enable( false );

    if ( !DataModel::isMainJawPair( DataModel::getActiveJawPair() ) )
    {
        const std::string pluginName = HelpersUI::getPluginRibbonName( this );
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::YesNo,
              .name = pluginName + " " + s_tr( "Warning!" ),
              .texts = { { fmt::format(
                  f_tr( "Current setup '{}' is not main. Continue export?" ),
                  DataModel::getActiveJawPair()->getRevisionName() ) } },
              .okYesCallback = [this]() { enableExportAfterSaveCase_(); } } );
        return false;
    }
    return enableExportAfterSaveCase_();
}

bool ExportLazyPlugin::enableExportAfterSaveCase_()
{
#ifdef EMSCRIPTEN
    // saving case locally in wasm is not supported
    if ( !DataModel::isCaseOpenedFromCMS() )
    {
        return enable( true );
    }
#endif
    const bool forceSaveCaseBeforeOpenPlugin =
        MLHelpers::getConfig<bool, "technical.ExportPlugin.forceSaveCaseBeforeOpenPlugin">();
    if ( forceSaveCaseBeforeOpenPlugin )
    {
        if ( const auto savePlugin = MR::Viewer::instanceRef().getPluginInstance<SaveCasePlugin>() )
        {
            savePlugin->saveCase( [this]() { enable( true ); } );
            return false;
        }
    }
    return enable( true );
}

void ExportLazyPlugin::createDialogStyle_()
{
    style_ = std::make_unique<ExportDialogStyle>();
}

void ExportLazyPlugin::includeJawInExport_( const JawType jawType, const bool include )
{
    Logs::info( "Export jaw {}: {}", include ? "taken in" : "left out", toString( jawType ) );
    if ( printableModelsToExportStagesMap_.contains( jawType ) )
        printableModelsToExportStagesMap_[jawType].assign( maxStageIndex_ + 1, include );

    if ( addPrintableMatricesColumnToExportTable_ && printableMatricesToExportStagesMap_.contains( jawType ) )
        printableMatricesToExportStagesMap_[jawType].assign( maxStageIndex_ + 1, include );

    // a jaw comes back with its aligners only while they are generated; it leaves without them in any case
    if ( addAlignersColumnToExportTable_ && alignersToExportStagesMap_.contains( jawType ) &&
         ( !include || hasStep_( ExportStepType::GenerateAligner ) ) )
        alignersToExportStagesMap_[jawType].assign( maxStageIndex_ + 1, include );

    isApplied_ = false;
}

bool ExportLazyPlugin::jawInExport_( const JawType jawType ) const
{
    // the columns of the table this jaw has, each a stage a cell
    const auto anyTicked = [jawType]( const auto& stagesMap )
    {
        const auto it = stagesMap.find( jawType );
        return it != stagesMap.end() && std::ranges::any_of( it->second, []( const bool ticked ) { return ticked; } );
    };
    return anyTicked( printableModelsToExportStagesMap_ ) ||
        ( addPrintableMatricesColumnToExportTable_ && anyTicked( printableMatricesToExportStagesMap_ ) ) ||
        ( addAlignersColumnToExportTable_ && anyTicked( alignersToExportStagesMap_ ) );
}

void ExportLazyPlugin::drawInfoPanelContent_( ImGuiContext* ) const
{
    ImGui::AlignTextToFramePadding(); // align with pseudo button text
    ImGui::PushStyleVar( ImGuiStyleVar_ItemInnerSpacing, { 0.f, 0.f } );
    ImGui::Text( "%s", _tr( "Add extra point on trimline" ) );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Hold A + click to manually adjust the trimline shape." ) );
    ImGui::SameLine();
    SI::UI::hintKey( "A", {} );
    ImGui::SameLine();
    ImGui::Text( "%s", "+" );
    ImGui::SameLine();
    // whole pixels, as it is rasterized: a texture stretched over a fractional size comes out blurry
    const float iconSide = std::round( 18 * MR::UI::scale() );
    if ( const auto mouseTexture = HelpersUI::getLeftMouseButtonTexture( { iconSide, iconSide } ) )
        ImGui::Image( *mouseTexture, ImVec2{ iconSide, iconSide } );
    else
        ImGui::Dummy( ImVec2{ iconSide, iconSide } );
    ImGui::PopStyleVar();
}

void ExportLazyPlugin::applyLoadedFixtureBase_(
    const MR::Expected<Libraries::LoadedFixtureBase>& loaded, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !loaded )
    {
        Logs::error( "Fixture base not loaded: {}", loaded.error() );
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::Error,
              .name = s_tr( "Fixture base" ),
              .texts = { loaded.error() } } );
        return;
    }

    // what the json left out and was taken by default, said once rather than a dialog for each
    if ( !loaded->warnings.empty() )
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::Warning,
              .name = s_tr( "Fixture base" ),
              .texts = loaded->warnings } );

    if ( currentPreset_.fixtureBaseSettings )
        resetFixtureBaseData_();
    currentPreset_.fixtureBaseSettings = loaded->settings;
    currentPreset_.fixtureBaseSettings->placementOffsets = CaseExport::getDefaultFixtureBasePlacementOffsets();

    doShowFixtureBase_ = true;
    createFixtureBaseObjs_( jawPair );
    isApplied_ = false;
}

void ExportLazyPlugin::resetFixtureBaseData_()
{
    currentPreset_.fixtureBaseSettings.reset();

    resetFixtureBaseObjs_();

    doShowFixtureBase_ = false;
}

void ExportLazyPlugin::drawFixtureBaseUploadArchiveButton_(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const MR::Vector2f& buttonSize )
{
    const auto uploadArchiveLabel = s_tr( "Load library" ) + "##FixtureBaseArchiveUpload";
    if ( SI::UI::button( SI::UI::ButtonType::Tertiary, uploadArchiveLabel.c_str(), buttonSize ) )
    {
        MR::FileParameters zipParams;
        zipParams.filters.push_back( { _tr( "ZIP File" ), "*.zip" } );

        MR::openFileDialogAsync(
            [this, jawPair]( const std::filesystem::path& zipPath )
            {
                if ( zipPath.empty() )
                    return;
                addFixtureBaseFromDisk_( zipPath, jawPair );
            },
            zipParams );
    }
}

void ExportLazyPlugin::createFixtureBaseObjs_( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !currentPreset_.fixtureBaseSettings )
        return;

    // stage doesn't matter, since the target orientation is predefined
    const int activeStage = DataModel::StageController::instance().getActive().index;

    auto& settings = *currentPreset_.fixtureBaseSettings;
    for ( const auto& operationData : settings.operations )
    {
        for ( const JawType jawType : existingJawTypes_ )
        {
            const auto printableModel = DataModel::getPrintableModel( jawPair, { activeStage, jawType } );
            if ( !printableModel || !printableModel->getBasis() )
                continue;

            const MR::AffineXf3f worldToFixtureXf =
                XfUtils::worldToBasis( settings.facial, settings.occlusal, settings.origin );

            const auto& targetBasis = *printableModel->getBasis();

            const MR::AffineXf3f toTargetXf = CaseExport::getWorldToBasisXf( targetBasis ) * worldToFixtureXf.inverse();

            MR::Mesh fixtureMesh = operationData.mesh; // copy
            fixtureMesh.transform( toTargetXf );

            auto baseObj = std::make_shared<MR::ObjectMesh>();
            baseObj->setName(
                fmt::format( "Fixture Base {} {} jaw", toString( operationData.mergeType ), toString( jawType ) ) );
            baseObj->setMesh( std::make_shared<MR::Mesh>( std::move( fixtureMesh ) ) );

            {
                MR::Color color = printableModel->getFrontColor(); // default
                if ( operationData.mergeType == MergeType::Additive )
                    color = currentPreset_.fixtureBaseAppConfigParams.additiveObjColor;
                else if ( operationData.mergeType == MergeType::Subtractive )
                    color = currentPreset_.fixtureBaseAppConfigParams.subtractiveObjColor;
                baseObj->setFrontColor( color, false );
            }

            baseObj->setXf( getFixtureBaseObjXf_( *printableModel, jawType ) );
            baseObj->setVisible( doShowFixtureBase_ );
            baseObj->setAncillary( true );
            baseObj->setVisualizeProperty( true, MR::MeshVisualizePropertyType::FlatShading, MR::ViewportMask::all() );

            resetFixtureBaseObj_( operationData.mergeType, jawType );
            fixtureObjsMap_[operationData.mergeType][jawType] = baseObj;
            MR::SceneRoot::get().addChild( baseObj );
        }
    }
}

void ExportLazyPlugin::resetFixtureBaseObjs_()
{
    for ( const auto& [mergeType, jawObjsMap] : fixtureObjsMap_ )
    {
        for ( const auto& [jawType, obj] : jawObjsMap )
        {
            resetFixtureBaseObj_( mergeType, jawType );
        }
    }
}

void ExportLazyPlugin::changeFixtureBaseObjsVisibility_()
{
    for ( const auto& [mergeType, jawObjsMap] : fixtureObjsMap_ )
    {
        for ( const auto& [jawType, obj] : jawObjsMap )
        {
            if ( obj )
            {
                obj->setVisible( doShowFixtureBase_ );
            }
        }
    }
}

void ExportLazyPlugin::updateFixtureBaseObjsXf_( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !currentPreset_.fixtureBaseSettings )
        return;

    const int activeStage = DataModel::StageController::instance().getActive().index;
    for ( const auto& [mergeType, jawObjsMap] : fixtureObjsMap_ )
    {
        for ( const auto& [jawType, obj] : jawObjsMap )
        {
            const auto printableModel = DataModel::getPrintableModel( jawPair, { activeStage, jawType } );
            if ( obj && printableModel && printableModel->getBasis() )
                obj->setXf( getFixtureBaseObjXf_( *printableModel, jawType ) );
        }
    }
}

// The preview mesh is placed without the offset, so dragging moves the object and never copies the mesh
MR::AffineXf3f ExportLazyPlugin::getFixtureBaseObjXf_(
    const DataModel::PrintableModel& printableModel, const JawType jawType ) const
{
    const MR::AffineXf3f basisToModelXf = CaseExport::getWorldToBasisXf( *printableModel.getBasis() );
    const MR::AffineXf3f offsetXf =
        CaseExport::getFixtureBasePlacementOffsetXf( *currentPreset_.fixtureBaseSettings, jawType );
    return printableModel.worldXf() * basisToModelXf * offsetXf * basisToModelXf.inverse();
}

void ExportLazyPlugin::resetFixtureBaseObj_( const MergeType mergeType, const JawType jawType )
{
    if ( fixtureObjsMap_.contains( mergeType ) && fixtureObjsMap_.at( mergeType ).contains( jawType ) )
    {
        if ( auto& obj = fixtureObjsMap_.at( mergeType ).at( jawType ) )
        {
            obj->detachFromParent();
            obj.reset();
        }
    }
}

void ExportLazyPlugin::drawFixtureBaseUploadJsonButton_(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const MR::Vector2f& uploadButtonSize )
{
    const auto uploadJsonLabel = s_tr( "Load JSON" ) + "##FixtureBaseConfigUpload";
    if ( SI::UI::button( SI::UI::ButtonType::Standard, uploadJsonLabel.c_str(), uploadButtonSize ) )
    {
        MR::FileParameters jsonParams;
        jsonParams.filters.push_back( { _tr( "JSON File" ), "*.json" } );
        const std::filesystem::path jsonPath = MR::openFileDialog( jsonParams );
        if ( !jsonPath.empty() )
            addFixtureBaseFromDisk_( jsonPath, jawPair );
    }
}

void ExportLazyPlugin::addFixtureBaseFromDisk_(
    const std::filesystem::path& path, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !jawPair )
        return;
    // read first: a file that is no fixture base is not listed
    const auto loaded = Libraries::loadFixtureBaseFile( path, currentPreset_.fixtureBaseAppConfigParams );
    if ( loaded )
    {
        auto& manager = Libraries::LibrariesFixtureBase::instance();
        const auto added = manager.addFromDisk( path );
        fixtureBaseName_ = added.name;
    }
    applyLoadedFixtureBase_( loaded, jawPair );
}

void ExportLazyPlugin::drawFixtureBaseCombo_( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !jawPair )
        return;
    const auto available =
        Libraries::LibrariesFixtureBase::instance().getAvailableLibrariesForCaseType( jawPair->getCaseType() );
    // as wide as the font combo over it, whichever of the two below is drawn
    const float comboWidth = ImGuiHelpers::calcItemWidth( 2 );
    if ( available.empty() )
    {
        // shown disabled rather than hidden, so it is clear why there is nothing to pick
        const auto disabled = ImGuiHelpers::setItemDisable(
            s_tr( "No fixture base yet: none comes from the service for this case type. Load one from disk." ) );
        int none = -1;
        ImGui::SetNextItemWidth( comboWidth );
        SI::UI::combo( _tr( "Fixture base" ), &none, {} );
        return;
    }

    std::vector<std::string> names;
    names.reserve( available.size() );
    for ( const auto& fileInfo : available )
        names.push_back( fileInfo.name );

    // Nothing picked or loaded yet and the base is to be added: the default the manager names, without a click
    if ( !fixtureBaseDefaultTried_ && !currentPreset_.fixtureBaseSettings &&
         hasStep_( ExportStepType::AddFixtureBaseToPrintableModel ) )
    {
        fixtureBaseDefaultTried_ = true;
        const auto defaultName =
            Libraries::LibrariesFixtureBase::instance().defaultLibraryName( jawPair->getCaseType() );
        if ( const auto it = std::ranges::find( available, defaultName, &Libraries::LibraryFileInfo::name );
             it != available.end() )
        {
            fixtureBaseName_ = defaultName;
            Logs::info( "Fixture base picked by default: {}", defaultName );
            applyLoadedFixtureBase_(
                Libraries::loadFixtureBaseFile( it->path, currentPreset_.fixtureBaseAppConfigParams ), jawPair );
        }
    }

    const auto named = std::ranges::find( available, fixtureBaseName_, &Libraries::LibraryFileInfo::name );
    int index = named != available.end() ? int( named - available.begin() ) : -1;
    ImGui::SetNextItemWidth( comboWidth );
    if ( SI::UI::combo( _tr( "Fixture base" ), &index, names ) && index >= 0 && index < int( available.size() ) )
    {
        const auto& picked = available[index];
        fixtureBaseName_ = picked.name;
        Logs::info( "Fixture base picked: {}", picked.name );
        applyLoadedFixtureBase_(
            Libraries::loadFixtureBaseFile( picked.path, currentPreset_.fixtureBaseAppConfigParams ), jawPair );
    }
}

void ExportLazyPlugin::maybeDrawFixtureBaseUI_( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const bool needAddFixtureBase = hasStep_( ExportStepType::AddFixtureBaseToPrintableModel );
    if ( !needAddFixtureBase )
        ImGui::BeginDisabled();

    drawFixtureBaseUI_( jawPair );

    if ( !needAddFixtureBase )
        ImGui::EndDisabled();
}

void ExportLazyPlugin::maybeDrawFixtureBaseResetSettingsUI_( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    // Reset Settings drops the settings mid-frame, so EndDisabled has to follow what BeginDisabled saw
    const bool hasSettings = currentPreset_.fixtureBaseSettings.has_value();
    if ( !hasSettings )
        ImGui::BeginDisabled();

    // a gap over the two, as in the design: they reset what is above them rather than add to it; an empty item
    // gives one row's spacing, no more
    ImGui::Dummy( { 0.f, 0.f } );

    const MR::Vector2f resetButtonSize{ ImGuiHelpers::calcItemWidth( 2 ), 0 };
    const auto resetSettingsLabel = s_tr( "Reset Fixture Base" ) + "##FixtureBaseConfigReset";
    if ( SI::UI::button( SI::UI::ButtonType::Destructive, resetSettingsLabel.c_str(), resetButtonSize ) )
    {
        if ( currentPreset_.fixtureBaseSettings )
        {
            resetFixtureBaseData_();
            fixtureBaseName_.clear();

            isApplied_ = false;
        }
    }

    ImGui::SameLine();
    const auto resetOffsetsLabel = s_tr( "Reset Offsets" ) + "##FixtureBaseOffsetsReset";
    if ( SI::UI::button( SI::UI::ButtonType::Tertiary, resetOffsetsLabel.c_str(), resetButtonSize ) )
        resetFixtureBasePlacementOffsets_( jawPair );

    if ( !hasSettings )
        ImGui::EndDisabled();
}

void ExportLazyPlugin::drawFixtureBaseUI_( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    // Engravings of base, for this export only: row per line, side, type, depth and line height beside it. Rows are
    // archive's - engraving carries its box - so line is edited, none added; table shows four rows, scrolls further
    {
        auto* engravings =
            currentPreset_.fixtureBaseSettings ? &currentPreset_.fixtureBaseSettings->engravings : nullptr;

        // the borders, the ground and the padding of a table of a dialog, as the design draws them
        HelpersUI::WithStyle tableStyle( SI::UI::cDialogTableStyle );
        const float rowHeight = ImGui::GetFrameHeight() + ImGui::GetStyle().CellPadding.y * 2.f;
        const float headerHeight = ImGui::GetTextLineHeight() + ImGui::GetStyle().CellPadding.y * 2.f;

        // A column is as wide as the longest thing it holds, its header among them, and not a share of
        // the dialog: a share left the arrow of a combo and nothing else, once the dialog took the width
        // every other one has. The arrow is what a combo carries beside what it writes
        const auto columnWidth = []( const std::vector<std::string>& texts, const float extraWidth = 0.f )
        {
            float width = 0.f;
            for ( const auto& text : texts )
                width = std::max( width, ImGuiHelpers::calcButtonWidth( text, extraWidth, SI::UI::cDialogTableStyle ) );
            return width;
        };
        const float sideWidth =
            columnWidth( { _tr( "Side" ), s_tr( "Engraving side", "Top" ), s_tr( "Engraving side", "Bottom" ) } );
        // button that switches type is as wide as its longer caption with its narrow padding, header too
        float typeWidth = columnWidth( { _tr( "Type" ) } );
        {
            const HelpersUI::WithStyle look( SI::UI::getStyleButton( SI::UI::ButtonType::Option ) );
            ImGui::PushStyleVar(
                ImGuiStyleVar_FramePadding,
                { scaleScreenPoint( cEngravingTypePaddingXUnscaled ), ImGui::GetStyle().FramePadding.y } );
            MR_FINALLY
            {
                ImGui::PopStyleVar();
            };
            typeWidth =
                std::max( typeWidth, ImGuiHelpers::buttonCaptionWidth( { s_tr( "Add" ), s_tr( "Subtract" ) } ) );
        }
        const float depthWidth = columnWidth( { _tr( "Depth" ), "0.00 mm" } );
        const float heightWidth = columnWidth( { _tr( "Height" ), "0.00 mm" } );
        if ( SI::UI::beginDialogTable(
                 "##FixtureBaseEngravings", 5, ImGuiTableFlags_ScrollY,
                 { 0.f, headerHeight + rowHeight * cEngravingRowsShown }, headerHeight ) )
        {
            ImGui::TableSetupColumn( _tr( "Text" ), ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( _tr( "Side" ), ImGuiTableColumnFlags_WidthFixed, sideWidth );
            ImGui::TableSetupColumn( _tr( "Type" ), ImGuiTableColumnFlags_WidthFixed, typeWidth );
            ImGui::TableSetupColumn( _tr( "Depth" ), ImGuiTableColumnFlags_WidthFixed, depthWidth );
            ImGui::TableSetupColumn( _tr( "Height" ), ImGuiTableColumnFlags_WidthFixed, heightWidth );
            // the header stays while the rows scroll under it
            ImGui::TableSetupScrollFreeze( 0, 1 );
            ImGui::TableHeadersRow();

            for ( size_t i = 0; engravings && i < engravings->size(); ++i )
            {
                auto& engraving = ( *engravings )[i];
                const bool isTop = engraving.position == DataModel::FixtureBase::EngravingPosition::Top;
                for ( size_t k = 0; k < engraving.lines.size(); ++k )
                {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::SetNextItemWidth( -FLT_MIN );
                    const auto id = fmt::format( "##FixtureBaseEngraving{}_{}", i, k );
                    if ( SI::UI::inputText( id.c_str(), engraving.lines[k] ) )
                        isApplied_ = false;
                    sTemplateTooltipIfHovered(
                        s_tr( "Here ${Jaw} is the letter of the jaw, ${Stage} has no leading zero." ) );

                    ImGui::TableNextColumn();
                    MR::UI::alignTextToButton();
                    // what a cell writes is quieter than the header over it
                    ImGui::PushStyleColor(
                        ImGuiCol_Text, SI::UI::styleColor( SI::UI::cDialogTableStyle, "LabelColor" ) );
                    ImGui::TextUnformatted(
                        isTop ? _tr( "Engraving side", "Top" ) : _tr( "Engraving side", "Bottom" ) );
                    ImGui::PopStyleColor();

                    // side, type, depth and height are engraving's, not line's: they stand in row of its first line
                    if ( k > 0 )
                        continue;

                    // two types only: button names current one and switches to other, narrower than combo
                    ImGui::TableNextColumn();
                    const bool subtractive = engraving.mergeType == MergeType::Subtractive;
                    const std::string typeLabel = ( subtractive ? s_tr( "Subtract" ) : s_tr( "Add" ) ) +
                        "##FixtureBaseEngravingType" + std::to_string( i );
                    const std::string typeTooltip =
                        s_tr( "Add: letters raised over the plate. Subtract: letters cut into it. Click to switch." );
                    // unstyled button under look of Option: SI::UI::button pushes padding of its own over ours
                    bool typeClicked = false;
                    {
                        const HelpersUI::WithStyle look( SI::UI::getStyleButton( SI::UI::ButtonType::Option ) );
                        ImGui::PushStyleVar(
                            ImGuiStyleVar_FramePadding,
                            { scaleScreenPoint( cEngravingTypePaddingXUnscaled ), ImGui::GetStyle().FramePadding.y } );
                        MR_FINALLY
                        {
                            ImGui::PopStyleVar();
                        };
                        // the loader of a base takes no raised letters on its bottom; one that has them may go back
                        const std::string bottomReason = !isTop && subtractive
                            ? s_tr( "An engraving on the bottom of the base is cut into it only." )
                            : std::string{};
                        typeClicked = ImGuiHelpers::button(
                            typeLabel.c_str(), { ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight() },
                            typeTooltip.c_str(), bottomReason.empty() ? nullptr : bottomReason.c_str() );
                    }
                    if ( typeClicked )
                    {
                        engraving.mergeType = subtractive ? MergeType::Additive : MergeType::Subtractive;
                        isApplied_ = false;
                    }

                    ImGui::TableNextColumn();
                    ImGui::SetNextItemWidth( -FLT_MIN );
                    // our field of a number, in millimetres as the column was measured for ("0.00 mm")
                    const std::string depthFormat = fmt::format( "%.2f {}", _tr( "mm" ) );
                    if ( SI::UI::drag(
                             ( "##FixtureBaseEngravingDepth" + std::to_string( i ) ).c_str(), engraving.depth, 0.05f,
                             0.05f, 5.f, depthFormat.c_str() ) )
                        isApplied_ = false;
                    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "How deep the engraving cuts into the plate" ) );

                    // Line height: archive's, or what box gives when it has none. A most: text is brought down to
                    // box, long line to its width
                    ImGui::TableNextColumn();
                    ImGui::SetNextItemWidth( -FLT_MIN );
                    const float lines = float( engraving.lines.size() );
                    const float gap = currentPreset_.fixtureBaseAppConfigParams.distanceBetweenLines;
                    const float boxHeight = std::abs( engraving.topLeft.y - engraving.bottomRight.y );
                    const float boxLineHeight = lines > 1.f && gap < FLT_MAX
                        ? std::max( 0.f, ( boxHeight - ( lines - 1.f ) * gap ) / lines )
                        : boxHeight;
                    // box with less room than least height has nothing to set: 0 would flatten text
                    constexpr float cMinHeight = CaseExport::cMinTextHeight;
                    const bool heightRoom = boxLineHeight >= cMinHeight;
                    const auto heightState = ImGuiHelpers::setItemHoverabilityAndEnablement(
                        s_tr(
                            "Height of a line of the engraving, from the top of its tallest letter to the bottom of "
                            "its lowest one, at most. The text keeps within the box of the engraving on the base: a "
                            "long line is made lower to fit its width." ),
                        heightRoom ? std::string{}
                                   : s_tr( "The box of this engraving on the base leaves no room for its lines." ) );
                    float height = heightRoom
                        ? std::clamp( engraving.height.value_or( boxLineHeight ), cMinHeight, boxLineHeight )
                        : boxLineHeight;
                    if ( SI::UI::drag(
                             ( "##FixtureBaseEngravingHeight" + std::to_string( i ) ).c_str(), height, 0.05f,
                             heightRoom ? cMinHeight : 0.f, boxLineHeight, depthFormat.c_str() ) &&
                         heightRoom )
                    {
                        engraving.height = height;
                        isApplied_ = false;
                    }
                }
            }
            SI::UI::endDialogTable();
        }
        if ( !engravings || engravings->empty() )
            ImGui::TextDisabled( "%s", _tr( "No engraving is defined for this base" ) );
    }
    if ( drawFontCombo_( "##FixtureBase", currentPreset_.fixtureBaseAppConfigParams.fontPath ) )
        isApplied_ = false;

    drawFixtureBaseCombo_( jawPair );

    // a json naming meshes by paths on disk is a tool to build a base, not a way to deliver one
    const bool showJson = DeveloperModePlugin::isDeveloperModeEnabled();
    const MR::Vector2f uploadButtonSize{ ImGuiHelpers::calcItemWidth( showJson ? 2 : 1 ), style_->buttonHeight() };

    if ( showJson )
    {
        {
#ifdef __EMSCRIPTEN__
            const auto disabled = ImGuiHelpers::setItemDisable(
                s_tr( "Not available in the web version: a JSON names its meshes by paths on disk." ) );
#endif
            drawFixtureBaseUploadJsonButton_( jawPair, uploadButtonSize );
        }
        ImGui::SameLine();
    }

    drawFixtureBaseUploadArchiveButton_( jawPair, uploadButtonSize );

    const std::string text = currentPreset_.fixtureBaseSettings ? currentPreset_.fixtureBaseSettings->filename : "-";
    ImGui::Text( "%s: %s", _tr( "Settings" ), text.c_str() );

    drawFixtureBasePlacementOffsetsUI_( jawPair );

    maybeDrawFixtureBaseResetSettingsUI_( jawPair );
}

void ExportLazyPlugin::drawFixtureBasePlacementOffsetsUI_( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const bool hasSettings = currentPreset_.fixtureBaseSettings.has_value();
    if ( !hasSettings )
        ImGui::BeginDisabled();

    const std::string shiftXFormat = fmt::format( "X: %.1f {}", _tr( "mm" ) );
    const std::string shiftYFormat = fmt::format( "Y: %.1f {}", _tr( "mm" ) );
    const std::string angleFormat = fmt::format( "{}: %.1f°", _tr( "Angle" ) );

    bool changed = false;
    if ( ImGui::BeginTable( "##FixtureBaseOffsets", 4, ImGuiTableFlags_SizingStretchSame ) )
    {
        ImGui::TableSetupColumn( "##JawCaption", ImGuiTableColumnFlags_WidthFixed, 0.f );
        ImGui::TableSetupColumn( "##ShiftX", ImGuiTableColumnFlags_WidthStretch );
        ImGui::TableSetupColumn( "##ShiftY", ImGuiTableColumnFlags_WidthStretch );
        ImGui::TableSetupColumn( "##Rotation", ImGuiTableColumnFlags_WidthStretch );
        for ( const JawType jawType : existingJawTypes_ )
            changed |= drawFixtureBasePlacementOffsetRow_( jawType, shiftXFormat, shiftYFormat, angleFormat );
        ImGui::EndTable();
    }

    if ( !hasSettings )
        ImGui::EndDisabled();

    if ( changed )
    {
        updateFixtureBaseObjsXf_( jawPair );
        isApplied_ = false;
    }
}

bool ExportLazyPlugin::drawFixtureBasePlacementOffsetRow_(
    const JawType jawType, const std::string& shiftXFormat, const std::string& shiftYFormat,
    const std::string& angleFormat )
{
    const bool hasSettings = currentPreset_.fixtureBaseSettings.has_value();
    DataModel::FixtureBase::PlacementOffset offset;
    if ( hasSettings )
    {
        const auto& placementOffsets = currentPreset_.fixtureBaseSettings->placementOffsets;
        if ( const auto offsetIt = placementOffsets.find( jawType ); offsetIt != placementOffsets.end() )
            offset = offsetIt->second;
    }
    const std::string jawName = toString( jawType );

    ImGui::TableNextColumn();
    ImGuiHelpers::alignItemToRowCenter( scaleScreenPoint( SI::UI::cSliderHeight ), ImGui::GetTextLineHeight() );
    ImGui::TextUnformatted( jawType == JawType::Upper ? _tr( "Upper" ) : _tr( "Lower" ) );

    bool jawOffsetChanged = false;
    ImGui::TableNextColumn();
    ImGui::SetNextItemWidth( -FLT_MIN );
    jawOffsetChanged |= SI::UI::drag(
        ( "##FixtureBaseShiftX" + jawName ).c_str(), offset.shiftX, 0.1f, -30.f, 30.f, shiftXFormat.c_str() );
    ImGuiHelpers::setEnabledTooltipIfHovered( sFixtureBaseReapplyHint().c_str() );
    ImGui::TableNextColumn();
    ImGui::SetNextItemWidth( -FLT_MIN );
    jawOffsetChanged |= SI::UI::drag(
        ( "##FixtureBaseShiftY" + jawName ).c_str(), offset.shiftY, 0.1f, -30.f, 30.f, shiftYFormat.c_str() );
    ImGuiHelpers::setEnabledTooltipIfHovered( sFixtureBaseReapplyHint().c_str() );
    ImGui::TableNextColumn();
    ImGui::SetNextItemWidth( -FLT_MIN );
    jawOffsetChanged |= SI::UI::drag(
        ( "##FixtureBaseRotation" + jawName ).c_str(), offset.rotationAngleDegrees, 0.5f, -180.f, 180.f,
        angleFormat.c_str() );
    ImGuiHelpers::setEnabledTooltipIfHovered( sFixtureBaseReapplyHint().c_str() );

    if ( jawOffsetChanged && hasSettings )
        currentPreset_.fixtureBaseSettings->placementOffsets[jawType] = offset;
    return jawOffsetChanged && hasSettings;
}

void ExportLazyPlugin::resetFixtureBasePlacementOffsets_( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    auto defaultPlacementOffsets = CaseExport::getDefaultFixtureBasePlacementOffsets();
    if ( !currentPreset_.fixtureBaseSettings ||
         currentPreset_.fixtureBaseSettings->placementOffsets == defaultPlacementOffsets )
        return;

    currentPreset_.fixtureBaseSettings->placementOffsets = std::move( defaultPlacementOffsets );
    updateFixtureBaseObjsXf_( jawPair );
    isApplied_ = false;
}

void ExportLazyPlugin::drawModelsForPrintingSection_( const ImVec2& buttonSize, const bool withExpand )
{
    const float menuScaling = MR::UI::scale();
    const auto svgIconSize = SI::UI::buttonIconSize();

    // Make Hollow and Fill With Grid under it are one width: the design's, or the longer caption where it does not fit
    bool needMakeHollow = hasStep_( ExportStepType::MakeHollowPrintableModel );
    const auto makeHollowLabel = s_tr( "Make Hollow" ) + "##PrintableModel";
    const auto fillWithGridLabel = s_tr( "Fill With Grid" ) + "##PrintableModel";
    const MR::Vector2f hollowButtonSize{
        std::max(
            cHollowButtonsWidthUnscaled * menuScaling,
            SI::UI::buttonWidth(
                SI::UI::ButtonType::Option, std::vector<std::string>{ makeHollowLabel, fillWithGridLabel },
                svgIconSize ) ),
        buttonSize.y };
    if ( SI::UI::pushButtonIconicSvg(
             SI::UI::ButtonType::Option, "export_make_hollow.svg", svgIconSize, makeHollowLabel.c_str(),
             hollowButtonSize, needMakeHollow ) )
    {
        setStep_( ExportStepType::MakeHollowPrintableModel, needMakeHollow );
        isApplied_ = false;

        // EK: we want to have filledWithGrid option a default one for a hollow PM
        currentPreset_.hollowModelParams.filledWithGrid = needMakeHollow;
    }
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Create hollow models to reduce print material." ) );

    // the thickness of the wall beside the button that makes it, the grid that fills it below them
    ImGui::SameLine();
    {
        if ( !needMakeHollow )
            ImGui::BeginDisabled();

        // the rest of the row, less the caption in the font the slider writes it with; lower than the button and
        // centred on it
        ImGui::SetCursorPosY(
            ImGui::GetCursorPosY() + ( hollowButtonSize.y - scaleScreenPoint( cHollowSliderHeightUnscaled ) ) * 0.5f );
        const auto wallThicknessLabel = s_tr( "Wall Thickness, mm" ) + "##HollowPrintableModel";
        ImGui::SetNextItemWidth( -SI::UI::sliderCaptionWidth( wallThicknessLabel.c_str() ) );
        if ( SI::UI::slider(
                 wallThicknessLabel.c_str(), currentPreset_.hollowModelParams.wallThickness, 1.f, 3.f, "%.2f",
                 ImGuiSliderFlags_AlwaysClamp, cHollowSliderHeightUnscaled ) )
        {
            isApplied_ = false;
        }

        if ( !needMakeHollow )
            ImGui::EndDisabled();
    }

    {
        const auto stateHolder = ImGuiHelpers::setItemHoverabilityAndEnablement(
            s_tr( "Create hollow models with porous filling." ),
            needMakeHollow ? std::string{} : s_tr( "Model is not hollow." ) );
        if ( SI::UI::pushButtonIconicSvg(
                 SI::UI::ButtonType::Option, "export_fill_with_grid.svg", svgIconSize, fillWithGridLabel.c_str(),
                 hollowButtonSize, currentPreset_.hollowModelParams.filledWithGrid ) )
        {
            isApplied_ = false;
        }
    }

    if ( !withExpand )
        return;

    SI::UI::separator();

    bool needExpandShrink = hasStep_( ExportStepType::ExpandShrink );
    const auto expandShrinkLabel = s_tr( "Expand and Shrink" ) + "##ExportLazyPlugin";
    if ( SI::UI::pushButton( SI::UI::ButtonType::Option, expandShrinkLabel.c_str(), buttonSize, needExpandShrink ) )
    {
        setStep_( ExportStepType::ExpandShrink, needExpandShrink );
        isApplied_ = false;
    }
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Expand and shrink printable model to smooth surface." ) );

    ImGui::SameLine();

    bool needExpand = hasStep_( ExportStepType::Expand );
    const auto expandLabel = s_tr( "Expand" ) + "##ExportLazyPlugin";
    if ( SI::UI::pushButton( SI::UI::ButtonType::Option, expandLabel.c_str(), buttonSize, needExpand ) )
    {
        setStep_( ExportStepType::Expand, needExpand );
        isApplied_ = false;
    }
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Expand printable model to compensate shrinkage of printing." ) );
}

void ExportLazyPlugin::drawHealTab_( const ImVec2& buttonSize )
{
    const auto svgIconSize = SI::UI::buttonIconSize();

    // the healing over the whole width, what it heals under it: the tab has room for all, no list box to scroll
    bool needHealMeshes = hasStep_( ExportStepType::HealMeshForPrinting );
    const auto healMeshesLabel = s_tr( "Heal Meshes" ) + "##ExportLazyPlugin";
    if ( SI::UI::pushButtonIconicSvg(
             SI::UI::ButtonType::Option, "export_heal_meshes.svg", svgIconSize, healMeshesLabel.c_str(),
             { ImGui::GetContentRegionAvail().x, buttonSize.y }, needHealMeshes ) )
    {
        setStep_( ExportStepType::HealMeshForPrinting, needHealMeshes );
        isApplied_ = false;
    }
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Automatically repair small mesh issues before export." ) );

    auto& meshHealingSetup = currentPreset_.healersEnablement;
    bool changed = false;
    {
        // each one drawn: with || the boxes after the clicked one skipped that frame
        const auto enableHolder = ImGuiHelpers::setItemEnablement( hasStep_( ExportStepType::HealMeshForPrinting ) );
        changed |= SI::UI::checkbox( _tr( "Remove Small Components" ), &meshHealingSetup.components );
        changed |= SI::UI::checkbox( _tr( "Remove Holes" ), &meshHealingSetup.holes );
        changed |= SI::UI::checkbox( _tr( "Fix Disorientations" ), &meshHealingSetup.disorientation );
        changed |= SI::UI::checkbox( _tr( "Remove Small Tunnels" ), &meshHealingSetup.smallTunnes );
        changed |= SI::UI::checkbox( _tr( "Fix Self-Intersections" ), &meshHealingSetup.selfies );
        changed |= SI::UI::checkbox( _tr( "Fix Degeneracies" ), &meshHealingSetup.degeneracies );
    }
    if ( changed )
    {
        if ( !( meshHealingSetup.components || meshHealingSetup.degeneracies || meshHealingSetup.disorientation ||
                meshHealingSetup.holes || meshHealingSetup.selfies || meshHealingSetup.smallTunnes ) )
        {
            meshHealingSetup = {};
            setStep_( ExportStepType::HealMeshForPrinting, false );
        }
        isApplied_ = false;
    }
}

void ExportLazyPlugin::drawFillersTab_( const ImVec2& buttonSize )
{
    const int stageIdx = DataModel::StageController::instance().getActive().index;

    const auto svgIconSize = SI::UI::buttonIconSize();
    bool needGenerateFillers = hasStep_( ExportStepType::GenerateFillers );
    const auto generateFillersLabel = s_tr( "Generate" ) + "##Fillers";
    if ( SI::UI::pushButtonIconicSvg(
             SI::UI::ButtonType::Option, "export_generate_fillers.svg", svgIconSize, generateFillersLabel.c_str(),
             buttonSize, needGenerateFillers ) )
    {
        setStep_( ExportStepType::GenerateFillers, needGenerateFillers );
        // if we disable generation, we also disable merging, and vice versa
        setStep_( ExportStepType::MergeFillersWithPrintableModel, needGenerateFillers );

        isApplied_ = false;
    }
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Create base fill material for aligner fit." ) );

    ImGui::SameLine();

    std::string mergeFillersError = !needGenerateFillers ? s_tr( "Fillers not created" ) : std::string{};
    bool needMergeFillers = hasStep_( ExportStepType::MergeFillersWithPrintableModel );
    const auto mergeFillersLabel = s_tr( "Merge" ) + "##Fillers";
    const bool hasMergeFillersError = !mergeFillersError.empty();
    if ( auto enablement = ImGuiHelpers::setItemEnablement( std::move( mergeFillersError ) );
         SI::UI::pushButtonIconicSvg(
             SI::UI::ButtonType::Option, "export_merge_fillers.svg", svgIconSize, mergeFillersLabel.c_str(), buttonSize,
             needMergeFillers ) )
    {
        setStep_( ExportStepType::MergeFillersWithPrintableModel, needMergeFillers );
        isApplied_ = false;
    }
    if ( !hasMergeFillersError )
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Merge filler areas into a single exportable model." ) );

    if ( auto manualFillersPlugin = ManualFillersPlugin::instance() )
    {
        SI::UI::sectionHeaderInline( _tr( "Manual Fillers" ) );
        bool manualFillersEnabled = manualFillersPlugin->isEnabled();

        // over the whole width, lit while the editor it opens is open
        const MR::Vector2f editManualFillersButtonSize{ ImGui::GetContentRegionAvail().x, buttonSize.y };
        const auto editManualFillersLabel = s_tr( "Edit Manual Fillers" ) + "##ExportLazyPluginManualFillers";
        if ( SI::UI::pushButton(
                 SI::UI::ButtonType::Option, editManualFillersLabel.c_str(), editManualFillersButtonSize,
                 manualFillersEnabled ) )
        {
            manualFillersPlugin->enable( manualFillersEnabled );
        }
    }

    const std::string optionsTab = s_tr( "Options" );
    const std::string autoGenerationTab = s_tr( "Auto Generation" );
    if ( !SI::UI::beginTabBar( "##FillersTabs", { optionsTab, autoGenerationTab } ) )
        return;

    if ( SI::UI::beginTabItem( optionsTab.c_str() ) )
    {
        ImGui::Text( "%s", _tr( "Profile transform presets:" ) );
        const MR::Vector2f fillerPresetButtonSize{
            ImGuiHelpers::calcItemWidth( static_cast<int>( fillerTransformPredefines_.size() ) ),
            24.f * MR::UI::scale() };
        // A preset is lit while the profile is its own: moving a value below puts it out, bringing it back lights it
        int chosenFillerPreset = -1;
        int presetIndex = 0;
        for ( const auto& fillerTransformPreset : fillerTransformPredefines_ )
        {
            if ( currentPreset_.fillerTransforms == fillerTransformPreset.second )
                chosenFillerPreset = presetIndex;
            ++presetIndex;
        }
        presetIndex = 0;
        for ( const auto& fillerTransformPreset : fillerTransformPredefines_ )
        {
            if ( presetIndex > 0 )
                ImGui::SameLine();

            if ( SI::UI::buttonUnique(
                     SI::UI::ButtonType::Option, fillerTransformPreset.first.c_str(), fillerPresetButtonSize,
                     chosenFillerPreset, presetIndex++ ) )
            {
                currentPreset_.fillerTransforms = fillerTransformPreset.second;
                currentPreset_.fillerTransformPreset = fillerTransformPreset.first;
                isApplied_ = false;
            }
        }
        ImGui::Text( "%s", _tr( "Profile transforms:" ) );
        const std::string fillerOptionsDisabledReason =
            needGenerateFillers ? std::string{} : s_tr( "No fillers generated in export." );
        // the combo of the profile projection and its developer tuning below, half the row
        const float fillersOptionSlidersWidth = ImGuiHelpers::calcItemWidth( 2 );
        // the five sliders of the profile one under another, one width: the rest of the row less the longest caption
        const std::string verticalScaleLabel = s_tr( "Vertical Scale" );
        const std::string crownScaleLabel = s_tr( "Horizontal Scale (Crown)" );
        const std::string marginScaleLabel = s_tr( "Horizontal Scale (Margin)" );
        const std::string rootScaleLabel = s_tr( "Horizontal Scale (Root)" );
        const std::string lengthScaleLabel = s_tr( "Length Scale" );
        const float profileSlidersWidth = -SI::UI::sliderCaptionWidth(
            { verticalScaleLabel, crownScaleLabel, marginScaleLabel, rootScaleLabel, lengthScaleLabel } );

        {
            const auto& fillerVerticalScaleLimits = getFillerVerticalScaleLimits();
            const auto tooltipHolder = ImGuiHelpers::setItemHoverabilityAndEnablement(
                s_tr( "Adjust the height of the filler." ), fillerOptionsDisabledReason );

            ImGui::SetNextItemWidth( profileSlidersWidth );
            if ( SI::UI::slider(
                     verticalScaleLabel.c_str(), currentPreset_.fillerTransforms.verticalScale,
                     fillerVerticalScaleLimits.min, fillerVerticalScaleLimits.max, "%.2f" ) )
            {
                isApplied_ = false;
            }
        }

        {
            const auto& fillerHorisontalCrownScaleLimits = getFillerHorisontalCrownScaleLimits();
            const auto tooltipHolder = ImGuiHelpers::setItemHoverabilityAndEnablement(
                s_tr( "Adjust the width of the top part of the filler." ), fillerOptionsDisabledReason );

            ImGui::SetNextItemWidth( profileSlidersWidth );
            if ( SI::UI::slider(
                     crownScaleLabel.c_str(), currentPreset_.fillerTransforms.crownHorisontalScale,
                     fillerHorisontalCrownScaleLimits.min, fillerHorisontalCrownScaleLimits.max, "%.2f" ) )
            {
                isApplied_ = false;
            }
        }

        {
            const auto& fillerHorisontalMarginScaleLimits = getFillerHorisontalMarginScaleLimits();
            const auto tooltipHolder = ImGuiHelpers::setItemHoverabilityAndEnablement(
                s_tr( "Adjust the width of the center part of the filler." ), fillerOptionsDisabledReason );

            ImGui::SetNextItemWidth( profileSlidersWidth );
            if ( SI::UI::slider(
                     marginScaleLabel.c_str(), currentPreset_.fillerTransforms.marginHorisontalScale,
                     fillerHorisontalMarginScaleLimits.min, fillerHorisontalMarginScaleLimits.max, "%.2f" ) )
            {
                isApplied_ = false;
            }
        }

        {
            const auto& fillerHorisontalRootScaleLimits = getFillerHorisontalRootScaleLimits();
            const auto tooltipHolder = ImGuiHelpers::setItemHoverabilityAndEnablement(
                s_tr( "Adjust the width of the bottom part of the filler." ), fillerOptionsDisabledReason );

            ImGui::SetNextItemWidth( profileSlidersWidth );
            if ( SI::UI::slider(
                     rootScaleLabel.c_str(), currentPreset_.fillerTransforms.rootHorisontalScale,
                     fillerHorisontalRootScaleLimits.min, fillerHorisontalRootScaleLimits.max, "%.2f" ) )
            {
                isApplied_ = false;
            }
        }

        {
            const auto& fillerLengthScaleLimits = getFillerLengthScaleLimits();
            const auto tooltipHolder = ImGuiHelpers::setItemHoverabilityAndEnablement(
                s_tr( "Adjust the length of the filler material." ), fillerOptionsDisabledReason );

            ImGui::SetNextItemWidth( profileSlidersWidth );
            if ( SI::UI::slider(
                     lengthScaleLabel.c_str(), currentPreset_.fillerTransforms.lengthScale, fillerLengthScaleLimits.min,
                     fillerLengthScaleLimits.max, "%.2f" ) )
            {
                isApplied_ = false;
            }
        }
        ImGui::Text( "%s", _tr( "Profile generation mode:" ) );
        {
            const auto tooltipHolder = ImGuiHelpers::setItemHoverabilityAndEnablement(
                s_tr( "Use full tooth contour as filler profile" ), fillerOptionsDisabledReason );
            if ( SI::UI::radioButton(
                     _tr( "Full Tooth" ), reinterpret_cast<int*>( &currentPreset_.fillerParams.generationMode_ ),
                     int( CaseExport::FillerGenerationMode::Contours ) ) )
            {
                isApplied_ = false;
            }
        }
        // Low profile mode is temporary hidden for further review
        /*
        {
            const auto tooltipHolder = ImGuiHelpers::setItemHoverabilityAndEnablement(
                "Use tooth without incisor area as filler profile", fillerOptionsDisabledReason );
            if ( SI::UI::radioButton(
                     "Tooth w/o incisor area", reinterpret_cast<int*>( &currentPreset_.fillerParams.generationMode_ ),
                     int( CaseExport::FillerGenerationMode::LowProfileContours ) ) )
                isApplied_ = false;
        }
        */
        {
            const auto tooltipHolder = ImGuiHelpers::setItemHoverabilityAndEnablement(
                s_tr( "Use convex hull over tooth as filler profile" ), fillerOptionsDisabledReason );
            if ( SI::UI::radioButton(
                     _tr( "Convex Hull Over Tooth" ),
                     reinterpret_cast<int*>( &currentPreset_.fillerParams.generationMode_ ),
                     int( CaseExport::FillerGenerationMode::ConvexHull ) ) )
            {
                isApplied_ = false;
            }
        }
        {
            const auto enablementHolder = ImGuiHelpers::setItemEnablement( fillerOptionsDisabledReason );
            if ( drawFillerProfileProjectionMode(
                     currentPreset_.fillerParams.profileProjection_, fillersOptionSlidersWidth ) )
            {
                isApplied_ = false;
            }
        }
        {
            const auto tooltipHolder = ImGuiHelpers::setItemHoverabilityAndEnablement(
                s_tr( "Enable occlusal overlap heal and tune detection force" ), fillerOptionsDisabledReason );
            if ( SI::UI::checkbox(
                     _tr( "Fix Occlusal Overlap" ), &currentPreset_.fillerParams.fixOcclusalSurfaceOverlap_ ) )
            {
                isApplied_ = false;
            }

            const float forceSliderWidth = ImGuiHelpers::calcItemWidth( 2 );
            ImGui::SetNextItemWidth( forceSliderWidth );
            const auto forceLabel = s_tr( "Force" ) + "##occlusal_tolerance";
            if ( SI::UI::slider(
                     forceLabel.c_str(), currentPreset_.fillerParams.occlusalSurfaceDetectionTolerance_, 0.0f, 1.f,
                     "%.2f" ) )
            {
                isApplied_ = false;
            }
        }

        if ( DeveloperModePlugin::isDeveloperModeEnabled() )
        {
            SI::UI::sectionHeaderInline( _tr( "Fillers Healing" ) );
            const auto enablementHolder = ImGuiHelpers::setItemEnablement( fillerOptionsDisabledReason );

            if ( SI::UI::checkbox(
                     _tr( "Relax Self-Intersections" ), &currentPreset_.fillerParams.relaxSelfIntersections_ ) )
            {
                isApplied_ = false;
            }
            ImGuiHelpers::setEnabledTooltipIfHovered(
                _tr( "Smooth the self-intersections left on the filler after all corrections." ) );

            if ( currentPreset_.fillerParams.profileProjection_.mode !=
                 CaseExport::FillerProfileProjectionMode::NoProjection )
            {
                SI::UI::sectionHeaderInline( _tr( "Profile Projection Tuning" ) );
                if ( drawFillerProfileProjectionTuning(
                         currentPreset_.fillerParams.profileProjection_, fillersOptionSlidersWidth ) )
                {
                    isApplied_ = false;
                }
            }
        }
        SI::UI::endTabItem();
    }

    if ( SI::UI::beginTabItem( autoGenerationTab.c_str() ) )
    {
        if ( DrawFillerRangeEditor( drawFillerRangeEditorState_, fillersSetup_, stageIdx ) )
        {
            if ( hasStep_( ExportStepType::GenerateFillers ) )
            {
                isApplied_ = false;
            }
        }
        SI::UI::endTabItem();
    }

    SI::UI::endTabBar();
}

void ExportLazyPlugin::drawEngravingTab_( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    // three tabs rather than three blocks under each other: all of them at once make the dialog too tall
    const std::string gingivaTab = s_tr( "Gingiva" );
    const std::string toothTab = s_tr( "Tooth" );
    const std::string fixtureBaseTab = s_tr( "Fixture Base" );
    if ( !SI::UI::beginTabBar( "##EngravingTabs", { gingivaTab, toothTab, fixtureBaseTab } ) )
        return;

    if ( SI::UI::beginTabItem( gingivaTab.c_str() ) )
    {
        bool needAddLabelOnGingiva = hasStep_( ExportStepType::AddLabelToPrintableModelOnGingiva );
        const auto addLabelOnGingivaLabel = s_tr( "Add Label on Gingiva" ) + "##ExportLazyPlugin";
        if ( SI::UI::checkbox( addLabelOnGingivaLabel.c_str(), &needAddLabelOnGingiva ) )
        {
            setStep_( ExportStepType::AddLabelToPrintableModelOnGingiva, needAddLabelOnGingiva );
            isApplied_ = false;
        }

        maybeDrawAddLabelOnGingivaUI_();
        SI::UI::endTabItem();
    }

    if ( SI::UI::beginTabItem( toothTab.c_str() ) )
    {
        bool needAddLabelOnTooth = hasStep_( ExportStepType::AddLabelToPrintableModelOnTooth );
        const auto addLabelOnToothLabel = s_tr( "Add Label on Tooth" ) + "##ExportLazyPlugin";
        if ( SI::UI::checkbox( addLabelOnToothLabel.c_str(), &needAddLabelOnTooth ) )
        {
            setStep_( ExportStepType::AddLabelToPrintableModelOnTooth, needAddLabelOnTooth );
            isApplied_ = false;
        }

        maybeDrawAddLabelOnToothUI_();
        SI::UI::endTabItem();
    }

    if ( SI::UI::beginTabItem( fixtureBaseTab.c_str() ) )
    {
        bool needAddFixtureBase = hasStep_( ExportStepType::AddFixtureBaseToPrintableModel );
        const auto addFixtureBaseLabel = s_tr( "Add Fixture Base" ) + "##ExportLazyPlugin";
        if ( SI::UI::checkbox( addFixtureBaseLabel.c_str(), &needAddFixtureBase ) )
        {
            setStep_( ExportStepType::AddFixtureBaseToPrintableModel, needAddFixtureBase );
            isApplied_ = false;

            doShowFixtureBase_ = needAddFixtureBase;
            changeFixtureBaseObjsVisibility_();
        }
        ImGuiHelpers::setEnabledTooltipIfHovered( sFixtureBaseReapplyHint().c_str() );

        ImGuiHelpers::sameLineInRightHalf( _tr( "Show in scene" ) );
        if ( !needAddFixtureBase )
            ImGui::BeginDisabled();
        // The tab and the checkbox beside it have said what is added; this one says where it is shown
        const auto showFixtureBaseLabel = s_tr( "Show in scene" ) + "##drawFixtureBaseUI_";
        if ( SI::UI::checkbox( showFixtureBaseLabel.c_str(), &doShowFixtureBase_ ) )
            changeFixtureBaseObjsVisibility_();
        if ( !needAddFixtureBase )
            ImGui::EndDisabled();

        maybeDrawFixtureBaseUI_( jawPair );
        SI::UI::endTabItem();
    }

    SI::UI::endTabBar();
}

void ExportLazyPlugin::drawActionButtons_(
    const bool webStorageAvailable, const bool localStorageAvailable, const bool full )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const auto caseType = jawPair ? jawPair->getCaseType() : Utils::CaseType::Invalid;
    const bool isOrtho = caseType == Utils::CaseType::Orthodontical;
    const bool isRetainer = caseType == Utils::CaseType::Retainer;

    SI::UI::separator();

    // Under every tab alike, Reset All takes the left half of the row: Apply All the right one and Export the row
    // below in the full form; the doctor mode has Export there and no Apply All - the export builds the models over
    // again with what is set anyway, so it asks nothing to be applied before it
    const bool withReset = isOrtho || isRetainer;
    if ( withReset )
    {
        const MR::Vector2f halfRowSize{ ImGuiHelpers::calcItemWidth( 2 ), style_->buttonHeight() };

        const auto resetAllLabel = s_tr( "Reset All" ) + "##ExportLazyPlugin";
        if ( SI::UI::button( SI::UI::ButtonType::Destructive, resetAllLabel.c_str(), halfRowSize ) )
        {
            Logs::info( "Reset All -- pressed" );
            // no steps left is no preset: its button or its line in the combo is not lit any more
            exportSettingsPresetIndex_ = -1;
            currentPreset_.steps.clear();
            currentPreset_.healersEnablement = {};
            setAlignerStagesForAllJaws_( false );

            // A retainer has no fillers and keeps its trimlines map: that is what its Reset All did
            if ( isOrtho )
            {
                fillersSetup_ = makeDefaultFillersSetup( jawPair );
                drawFillerRangeEditorState_ = {};

                changedTrimlinesMap_ = makeDefaultChangedTrimlinesMap( jawPair );
            }

            deleteData();

            exportDataSupplier_->clearStoredTrimlines();

            pipelineChanged_();
        }

        ImGui::SameLine();

        if ( full )
        {
            const std::string applyAllTooltipStr = s_tr( "Apply all current selections and settings." );
            const std::string cantApplyMessageStr =
                isApplied_ && engravingTextApplied_ ? s_tr( "Nothing to do" ) : std::string{};
            const char* applyAllTooltip = applyAllTooltipStr.c_str();
            const char* cantApplyMessage = cantApplyMessageStr.empty() ? nullptr : cantApplyMessageStr.c_str();
            const auto applyAllLabel = s_tr( "Apply All" ) + "##ExportLazyPlugin";
            if ( SI::UI::button(
                     SI::UI::ButtonType::Main, applyAllLabel.c_str(), halfRowSize, applyAllTooltip, cantApplyMessage ) )
            {
                Logs::info( "Apply All -- pressed" );
                confirmRootsCutIfNeeded_( []() { applyAllWithRootsCut_(); } );
            }
        }
    }

    std::string disableExportReason = ( full && !( isApplied_ && engravingTextApplied_ ) )
        ? s_tr( "Apply all changes first." )
        : ( !webStorageAvailable && !localStorageAvailable ) ? s_tr( "No available storages for export." )
                                                             : ExportApproval::getDisableReason();

    bool hasExportPermissions = checkExportPermissions_();

    if ( !hasExportPermissions )
    {
        disableExportReason = s_tr( "No permissions for export this product. Add permissions and then re-login" );
    }

    if ( CaseExportBilling::isChargeInProgress() )
    {
        disableExportReason = CaseExportBilling::chargeInProgressReason();
    }

    // the height of a dialog button, 32 by the design, in both forms: in the doctor mode on the row of Reset All,
    // taking the rest of it, in the full form a row of its own
    const auto exportButtonLabel = s_tr( "Export" ) + "##ExportLazyPlugin";
    if ( SI::UI::button(
             SI::UI::ButtonType::Main, exportButtonLabel.c_str(),
             { ImGui::GetContentRegionAvail().x, style_->buttonHeight() }, nullptr, disableExportReason.c_str() ) )
    {
        Logs::info( "Export::Export button pressed" );
        exportOrderedByTestEngine_ = MR::UI::TestEngine::wasFrameTriggered();
        if ( jawPair )
        {
            confirmRootsCutIfNeeded_(
                [caseType = jawPair->getCaseType()]()
                {
                    CaseExportBilling::chargeThenExport(
                        caseType,
                        []()
                        {
                            if ( const auto plugin = instance() )
                                plugin->startExport_();
                        } );
                } );
        }
    }
}

void ExportLazyPlugin::drawSimpleTab_(
    const ImVec2& buttonSize, const bool webStorageAvailable, const bool localStorageAvailable )
{
    // the names of the config, translated where the catalog knows them; the index is what the combo hands back
    std::vector<std::string> exportSettingsPresetsCaptions;
    for ( const auto& name : getExportSettingsPresetsNames() )
        exportSettingsPresetsCaptions.push_back( s_tr( name.c_str() ) );
    // under the same header as the preset buttons of the doctor form
    SI::UI::sectionHeaderInline( _tr( "Models for Printing" ) );
    const auto settingsPresetLabel = s_tr( "Settings Preset" ) + "##ExportLazyPlugin";
    if ( SI::UI::combo( settingsPresetLabel.c_str(), &exportSettingsPresetIndex_, exportSettingsPresetsCaptions ) )
    {
        if ( switchToPreset_( exportSettingsPresetIndex_ ) )
        {
            pipelineChanged_();
        }
    }

    if ( const auto& jawPair = DataModel::getActiveJawPair() )
    {
        const auto caseType = jawPair->getCaseType();
        if ( caseType == Utils::CaseType::Orthodontical || caseType == Utils::CaseType::Retainer )
        {
            // what is done to the models the preset above chose
            SI::UI::sectionHeaderInline( _tr( "Options" ) );
            // Expanding is a step of a treatment: a retainer never had the two buttons
            drawModelsForPrintingSection_( buttonSize, caseType == Utils::CaseType::Orthodontical );
        }
    }

    drawExportOptions_( webStorageAvailable, localStorageAvailable, true );
}

void ExportLazyPlugin::drawExportOptions_(
    const bool webStorageAvailable, const bool localStorageAvailable, const bool full )
{
    SI::UI::sectionHeaderInline( _tr( "Export Options" ) );

    {
        bool forceEnableLocalStorage = localStorageAvailable;
        std::string disableReason = ( !webStorageAvailable && localStorageAvailable )
            ? s_tr( "Local case can be saved only in local storage." )
            : !localStorageAvailable ? s_tr( "Local storage is not avaliable on your web browser." )
                                     : std::string{};
        const auto statusHolder = ImGuiHelpers::setItemHoverabilityAndEnablement(
            s_tr( "Save export data in local storage of device." ), std::move( disableReason ) );
        // where the export goes is not a part of the preset: the box keeps the preset chosen, a preset keeps the box
        SI::UI::checkbox(
            _tr( "To Local Storage" ),
            webStorageAvailable ? &currentPreset_.toLocalStorage : &forceEnableLocalStorage );
    }

    // There is no folder to open in a browser, so the box is not drawn there at all - it had been drawn
    // twice on the desktop instead, once for a veneer case and once for every case, the same label and the
    // same field both times
#ifndef EMSCRIPTEN
    // not a part of the preset either, the same as To Local Storage
    SI::UI::checkbox( _tr( "Open Folder After Export" ), &currentPreset_.openFolderAfterExport );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Automatically open the export folder when done." ) );
#endif // !EMSCRIPTEN

    // the doctor mode keeps the two above; what the rest say is kept as it is, only not shown
    if ( !full )
        return;

    SI::UI::checkbox( _tr( "Close Case After Export" ), &currentPreset_.closeCaseAfterExport );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Save and close the case when the export is done. If off, the case stays open and is not saved." ) );

    // a veneer case has no summary, and its export does not go through the target storage anyway
    if ( const auto& jawPair = DataModel::getActiveJawPair();
         jawPair && jawPair->getCaseType() != Utils::CaseType::Veneer )
    {
        SI::UI::checkbox( _tr( "Save Case Summary" ), &saveCaseSummaryHtml_ );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Put the case summary report into the export folder as CaseSummary_<case ID>.html." ) );
    }

    if ( SI::UI::checkbox( _tr( "Split up printable model" ), &currentPreset_.splitUpPrintableModel ) )
    {
        exportSettingsPresetIndex_ = -1;
    }
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Split the printable model into separate files during export." ) );
}

void ExportLazyPlugin::drawStagesTab_( const ImVec2& buttonSize )
{
    SI::UI::sectionHeaderInline( _tr( "Export Table" ) );
    if ( const auto& jawPair = DataModel::getActiveJawPair();
         jawPair && jawPair->getCaseType() == Utils::CaseType::Orthodontical )
    {
        if ( SI::UI::checkbox( _tr( "Initial Stage" ), &currentPreset_.processZeroStage ) )
        {
            exportSettingsPresetIndex_ = -1;
            if ( currentPreset_.processZeroStage )
            {
                if ( DataModel::StageController::instance().getActive() ==
                     DataModel::StageController::instance().getInitial() )

                {
                    pipelineChanged_();
                }
            }
            else
            {
                if ( DataModel::StageController::instance().getActive() ==
                     DataModel::StageController::instance().getInitial() )

                {
                    resetTrimlineWidgets_();
                }
                for ( const auto jawType : { JawType::Upper, JawType::Lower } )
                {
                    DataModel::removePrintableModel( jawPair, { 0, jawType } );
                    DataModel::removeAligner( jawPair, { 0, jawType } );
                    DataModel::removeFillers( jawPair, { 0, jawType } );
                }
                exportDataSupplier_->clearCachedData(
                    currentPreset_.exportFilenamePrefixTemplate, { { 0, JawType::Upper }, { 0, JawType::Lower } },
                    jawPair );
            }
        }
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Add initial stage of the case to the export data." ) );

        ImGuiHelpers::sameLineInRightHalf( _tr( "Skip Passive Stages" ) );
        if ( SI::UI::checkbox( _tr( "Skip Passive Stages" ), &currentPreset_.skipPassiveStages ) )
        {
            exportSettingsPresetIndex_ = -1;
            isApplied_ = false;
            if ( currentPreset_.skipPassiveStages )
                removePassiveStagesData_();
        }
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr(
            "Do not generate and export the models of a jaw on the stages where its treatment is already over." ) );
    }

    enum class ExportTableColumnType
    {
        PrintableModel,
        PrintableMatrix,
        Aligner
    };

    std::vector<ExportTableColumnType> exportTableJawColumns{ ExportTableColumnType::PrintableModel };
    if ( addPrintableMatricesColumnToExportTable_ )
    {
        exportTableJawColumns.emplace_back( ExportTableColumnType::PrintableMatrix );
    }
    if ( addAlignersColumnToExportTable_ )
    {
        exportTableJawColumns.emplace_back( ExportTableColumnType::Aligner );
    }

    // Translated column labels stored in locals so const char* returned from columnName stays valid for the scope.
    const std::string columnNamePM = s_tr( "Printable Model" );
    const std::string columnNameMatrix = s_tr( "Matrix" );
    const std::string columnNameAligner = s_tr( "Aligner" );
    const std::string columnNameDefault = s_tr( "Export Object" );
    const auto columnName = [&]( ExportTableColumnType columnType ) -> const char*
    {
        switch ( columnType )
        {
        case ExportTableColumnType::PrintableModel:
            return columnNamePM.c_str();
        case ExportTableColumnType::PrintableMatrix:
            return columnNameMatrix.c_str();
        case ExportTableColumnType::Aligner:
            return columnNameAligner.c_str();
        default:
            return columnNameDefault.c_str();
        }
    };

    const int columnsPerJawCount = static_cast<int>( exportTableJawColumns.size() );
    const int columnsCount = 1 + static_cast<int>( existingJawTypes_.size() ) * columnsPerJawCount;

    // One grey plate under the whole table, as the design has it: the buttons of the jaws, the captions of the columns
    // and the grid of white cells on it, the stage numbers on the plate itself left of the grid, as on the staging
    // table. The buttons and the captions start where the grid does - past the padding of the plate and the numbers
    const float stageNumberColumnWidth = 24.f * MR::UI::scale();
    const float platePadding = cExportTablePlatePaddingUnscaled * MR::UI::scale();
    const float tableShiftX = platePadding + stageNumberColumnWidth;

    // the plate goes under everything on it, and its height is known only at the end: drawn then, on the channel below.
    // A splitter of its own, not the list's: a widget on the plate may split the window's list for itself
    ImDrawList* plateDrawList = ImGui::GetWindowDrawList();
    const ImVec2 plateMin = ImGui::GetCursorScreenPos();
    const float plateWidth = ImGui::GetContentRegionAvail().x;
    ImDrawListSplitter plateSplitter;
    plateSplitter.Split( plateDrawList, 2 );
    plateSplitter.SetCurrentChannel( plateDrawList, 1 );
    ImGui::SetCursorPosY( ImGui::GetCursorPosY() + platePadding );

    {
        const float regionStartX = ImGui::GetCursorPosX();

        const float startX = regionStartX + tableShiftX;
        ImGui::SetCursorPosX( startX );

        // the grid ends the padding of the plate short of its right edge
        const float availW = ImGui::GetContentRegionAvail().x - platePadding;

        // the cells meet edge to edge, their lines drawn over the shared edges
        const float borderW = 0.f;

        const int jawColumnsCount = columnsCount - 1; // columns after the stage column
        if ( jawColumnsCount > 0 )
        {
            const float totalInnerBordersW = borderW * float( jawColumnsCount - 1 );
            const float cellW = ( availW - totalInnerBordersW ) / float( jawColumnsCount );

            // Where a column of the jaws stands across the screen: where the table put it the frame before - its
            // inner window and a scrollbar shift it, and nothing here can foretell either - or, before the table was
            // ever drawn, where it should come
            const float startScreenX = ImGui::GetCursorScreenPos().x;
            const auto columnX = [&]( const int column ) -> std::pair<float, float>
            {
                if ( int( exportTableColumnsX_.size() ) == jawColumnsCount )
                    return {
                        plateMin.x + exportTableColumnsX_[column].first,
                        plateMin.x + exportTableColumnsX_[column].second };
                const float minX = startScreenX + float( column ) * ( cellW + borderW );
                return { minX, minX + cellW };
            };

            // By the design a button over the columns of each jaw: on, every stage of it in the export; off, none.
            // A jaw of its own, not the active jaw of the application
            const float buttonsScreenY = ImGui::GetCursorScreenPos().y;
            for ( size_t i = 0; i < existingJawTypes_.size(); ++i )
            {
                const JawType jawType = existingJawTypes_[i];
                // exactly over the columns of its jaw: the outer edges are those of the grid, and between two buttons
                // a spacing is split, half off each
                const float halfGap = ImGui::GetStyle().ItemSpacing.x * 0.5f;
                const float leftX = columnX( int( i ) * columnsPerJawCount ).first + ( i > 0 ? halfGap : 0.f );
                const float rightX = columnX( int( i + 1 ) * columnsPerJawCount - 1 ).second -
                    ( i + 1 < existingJawTypes_.size() ? halfGap : 0.f );
                ImGui::SetCursorScreenPos( { leftX, buttonsScreenY } );
                // lit while any stage of the jaw is in the export, read from the table itself: unticking its last cell
                // by hand puts it out, and a press then ticks every stage again
                bool included = jawInExport_( jawType );
                const auto jawLabel =
                    ( jawType == JawType::Upper ? s_tr( "Upper jaw" ) : s_tr( "Lower jaw" ) ) + "##ExportJawColumns";
                if ( SI::UI::pushButton(
                         SI::UI::ButtonType::Option, jawLabel.c_str(), { rightX - leftX, 0.f }, included ) )
                    includeJawInExport_( jawType, included );
            }

            // the captions of the columns in the colour and the size of the staging table's numbers, bold
            const HelpersUI::WithStyle captionsStyle( SI::UI::cStageTableHeaderStyle );
            const float rowY = ImGui::GetCursorPosY();
            const float rowScreenY = ImGui::GetCursorScreenPos().y;

            int columnIndex = 0;
            for ( const JawType jawType : existingJawTypes_ )
            {
                (void)jawType;
                for ( const auto columnType : exportTableJawColumns )
                {
                    const char* label = columnName( columnType );
                    const auto [minX, maxX] = columnX( columnIndex );
                    const float textWidth = ImGui::CalcTextSize( label ).x;
                    ImGui::SetCursorScreenPos( { ( minX + maxX - textWidth ) * 0.5f, rowScreenY } );
                    ImGui::TextUnformatted( label );
                    ++columnIndex;
                }
            }

            ImGui::SetCursorPos( ImVec2( regionStartX, rowY + ImGui::GetTextLineHeightWithSpacing() ) );
        }
    }

    {
        // The look of the staging table, from the StageTable style: its plate, its grid lines, the active stage filled
        // as there; no rows of alternating ground, which that table has not either. No lines of ImGui's: they would
        // run round the stage numbers too, so the grid is drawn by hand round the cells of the jaws alone
        const ImGuiTableFlags tableFlags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;
        const auto stageTableColor = []( const ImGuiCol_ key )
        {
            return SI::UI::styleColor( SI::UI::cStageTableStyle, key ).getUInt32();
        };

        const float cellPaddingY = cExportTableCellPaddingYUnscaled * MR::UI::scale();
        ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, ImVec2( 0.0f, cellPaddingY ) );

        // The container of the table is clear and frameless: the plate under it is the grey one drawn below, and the
        // padding across is that of the plate, so the numbers and the grid keep the edges the buttons above keep
        ImGui::PushStyleVar( ImGuiStyleVar_ChildRounding, 0.f );
        ImGui::PushStyleVar( ImGuiStyleVar_ChildBorderSize, 0.f );
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( platePadding, 0.f ) );
        ImGui::PushStyleColor( ImGuiCol_ChildBg, 0u );

        // EK: to make table with rounded angles
        // As tall as the stages it lists, up to a share of the screen: two stages need no box of three
        // hundred. A row is a checkbox under the style of its own, not the frame of the dialog
        const float checkboxRowHeight = []
        {
            HelpersUI::WithStyle checkboxStyle( SI::UI::cCheckboxStyle );
            return ImGui::GetFrameHeight();
        }();
        const float tableRowHeight = checkboxRowHeight + 2.f * cellPaddingY;
        const float tableHeight =
            std::min( 300.f * MR::UI::scale(), float( maxStageIndex_ + 1 ) * tableRowHeight + 8.f * MR::UI::scale() );
        ImGui::BeginChild( "ExportTableContainer", ImVec2( 0, tableHeight ), true, ImGuiWindowFlags_NoScrollbar );

        // The scrollbar of the dialog's look, as the staging table has it: BeginTable opens the scrolled window and
        // that Begin is what draws the bar, so the look is pushed around this call alone
        bool tableOpen = false;
        {
            HelpersUI::WithStyle scrollbarStyle( SI::UI::cDialogScrollbarStyle );
            tableOpen = ImGui::BeginTable( "ExportTable##ExportLazyPlugin", columnsCount, tableFlags );
        }
        if ( tableOpen )
        {
            // the stage numbers, as wide as the room the buttons and captions over the table leave for them
            ImGui::TableSetupColumn( "##Stage", ImGuiTableColumnFlags_WidthFixed, stageNumberColumnWidth );

            for ( const JawType jawType : existingJawTypes_ )
            {
                const std::string jawStr = toString( jawType );
                for ( const auto columnType : exportTableJawColumns )
                {
                    const char* name = columnName( columnType );
                    ImGui::TableSetupColumn( fmt::format( "{}##{}_{}", name, name, jawStr ).c_str() );
                }
            }

            struct JawExportData
            {
                std::vector<bool>* printableVec = nullptr;
                std::vector<bool>* matrixVec = nullptr;
                std::vector<bool>* alignerVec = nullptr;
            };
            std::map<JawType, JawExportData> jawDataMap;
            for ( const JawType jawType : existingJawTypes_ )
            {
                JawExportData jawData;

                auto printableIt = printableModelsToExportStagesMap_.find( jawType );
                if ( printableIt != printableModelsToExportStagesMap_.end() )
                {
                    jawData.printableVec = &printableIt->second;
                }

                if ( addPrintableMatricesColumnToExportTable_ )
                {
                    auto matrixIt = printableMatricesToExportStagesMap_.find( jawType );
                    if ( matrixIt != printableMatricesToExportStagesMap_.end() )
                    {
                        jawData.matrixVec = &matrixIt->second;
                    }
                }

                if ( addAlignersColumnToExportTable_ )
                {
                    auto alignerIt = alignersToExportStagesMap_.find( jawType );
                    if ( alignerIt != alignersToExportStagesMap_.end() )
                    {
                        jawData.alignerVec = &alignerIt->second;
                    }
                }

                if ( jawData.printableVec || jawData.matrixVec || jawData.alignerVec )
                {
                    jawDataMap[jawType] = jawData;
                }
            }

            const float checkboxSize = ImGui::GetFrameHeight();
            const int activeStageIndex = DataModel::StageController::instance().getActive().index;
            // a cell is white; one of the active stage takes the tint of the staging table's active row over that
            // white, worked out here since a cell has room for one colour only
            const ImU32 cellColor = stageTableColor( ImGuiCol_FrameBg );
            const ImU32 activeCellColor = [&]
            {
                const ImVec4 under = ImGui::ColorConvertU32ToFloat4( cellColor );
                const ImVec4 tint = ImGui::ColorConvertU32ToFloat4( stageTableColor( ImGuiCol_TableRowBg ) );
                const float t = tint.w;
                return ImGui::ColorConvertFloat4ToU32(
                    { under.x + ( tint.x - under.x ) * t, under.y + ( tint.y - under.y ) * t,
                      under.z + ( tint.z - under.z ) * t, 1.f } );
            }();
            for ( int stageIndex = 0; stageIndex <= maxStageIndex_; ++stageIndex )
            {
                ImGui::TableNextRow();
                // the stage shown in the scene, filled as the staging table fills it
                if ( stageIndex == activeStageIndex )
                    ImGui::TableSetBgColor( ImGuiTableBgTarget_RowBg0, stageTableColor( ImGuiCol_TableRowBg ) );

                {
                    ImGui::TableSetColumnIndex( 0 );

                    // the number in the font and the colour of the stage numbers of the staging table
                    const HelpersUI::WithStyle numberStyle( SI::UI::cStageTableStyle );
                    const std::string stageText = fmt::format( "{}", stageIndex );
                    const ImVec2 stageTextSize = ImGui::CalcTextSize( stageText.c_str() );
                    // centred across its column and down the row of checkboxes
                    ImGui::SetCursorPos(
                        { ImGui::GetCursorPosX() + ( ImGui::GetContentRegionAvail().x - stageTextSize.x ) * 0.5f,
                          ImGui::GetCursorPosY() + std::max( 0.f, ( checkboxSize - stageTextSize.y ) * 0.5f ) } );
                    ImGui::TextUnformatted( stageText.c_str() );
                }

                int columnIndex = 1;
                for ( const JawType jawType : existingJawTypes_ )
                {
                    auto it = jawDataMap.find( jawType );
                    for ( const ExportTableColumnType columnType : exportTableJawColumns )
                    {
                        ImGui::TableSetColumnIndex( columnIndex++ );
                        if ( it != jawDataMap.end() )
                        {
                            const StageAndJaw stageJaw{ stageIndex, jawType };
                            std::vector<bool>* columnVec = nullptr;
                            switch ( columnType )
                            {
                            case ExportTableColumnType::PrintableModel:
                                columnVec = it->second.printableVec;
                                break;
                            case ExportTableColumnType::PrintableMatrix:
                                columnVec = it->second.matrixVec;
                                break;
                            case ExportTableColumnType::Aligner:
                                columnVec = it->second.alignerVec;
                                break;
                            default:
                                break;
                            }

                            if ( columnVec && stageIndex < columnVec->size() )
                            {
                                const bool isStagePassive =
                                    currentPreset_.skipPassiveStages && DataModel::isPassiveStage( stageJaw );
                                const bool doDisableCheckbox = isStagePassive ||
                                    ( columnType == ExportTableColumnType::Aligner &&
                                      !hasStep_( ExportStepType::GenerateAligner ) );
                                if ( doDisableCheckbox )
                                    ImGui::BeginDisabled();

                                bool value = ( *columnVec )[stageIndex] && !isStagePassive;
                                const std::string checkboxId = fmt::format(
                                    "##ExportTableCheckbox_{}_{}", toString( stageJaw ), columnName( columnType ) );
                                const float cellPaddingX = ImGui::GetStyle().CellPadding.x;
                                const float contentWidth = ImGui::GetContentRegionAvail().x;
                                const float totalCellWidth = contentWidth + cellPaddingX * 2.0f;
                                const float contentStartX = ImGui::GetCursorPosX();
                                const float cellStartX = contentStartX - cellPaddingX;
                                ImGui::SetCursorPosX( cellStartX + ( totalCellWidth - checkboxSize ) * 0.5f );
                                if ( SI::UI::checkbox( checkboxId.c_str(), &value ) )
                                {
                                    isApplied_ = false;
                                    ( *columnVec )[stageIndex] = value;
                                    Logs::debug(
                                        "Pressed {} checkbox in Export Table for: {}, current value: {}",
                                        columnName( columnType ), toString( stageJaw ), value );
                                }

                                if ( doDisableCheckbox )
                                {
                                    ImGui::EndDisabled();
                                    if ( isStagePassive )
                                    {
                                        ImGuiHelpers::setDisabledTooltipIfHovered( _tr(
                                            "The treatment of this jaw is already over on this stage, and passive stages are skipped." ) );
                                    }
                                    else
                                    {
                                        ImGuiHelpers::setDisabledTooltipIfHovered( _tr(
                                            "Press \"Generate Aligners\" button to change aligners' selection." ) );
                                    }
                                }
                            }
                        }
                    }
                }

                // The cells of the jaws white on the grey plate - the active stage tinted over the white as the staging
                // table tints it - and the grid round them, the column of the numbers left out, in the colour of the
                // staging table's lines. Drawn once the row is done, when its height is known; neighbours share an
                // edge, so a line is never doubled
                ImGuiTable* table = ImGui::GetCurrentTable();
                ImDrawList* drawList = ImGui::GetWindowDrawList();
                drawList->PushClipRect( table->InnerClipRect.Min, table->InnerClipRect.Max, false );
                // the columns as they came, for the buttons and the captions over the table to stand on next frame
                if ( stageIndex == 0 )
                    exportTableColumnsX_.resize( size_t( columnsCount - 1 ) );
                for ( int column = 1; column < columnsCount; ++column )
                {
                    if ( stageIndex == 0 )
                    {
                        const ImRect firstCell = ImGui::TableGetCellBgRect( table, column );
                        exportTableColumnsX_[size_t( column - 1 )] = {
                            firstCell.Min.x - plateMin.x, firstCell.Max.x - plateMin.x };
                    }
                    ImGui::TableSetBgColor(
                        ImGuiTableBgTarget_CellBg, stageIndex == activeStageIndex ? activeCellColor : cellColor,
                        column );
                    const ImRect cell = ImGui::TableGetCellBgRect( table, column );
                    drawList->AddRect( cell.Min, cell.Max, stageTableColor( ImGuiCol_TableBorderLight ) );
                }
                drawList->PopClipRect();
            }

            ImGui::EndTable();
        }
        ImGui::EndChild();

        ImGui::PopStyleColor(); // the clear container
        ImGui::PopStyleVar( 3 ); // its rounding, frame and padding

        ImGui::PopStyleVar(); // cell padding
    }

    // the plate under it all, from above the buttons to below the grid, under them on the channel below
    {
        const float plateBottom = ImGui::GetItemRectMax().y + platePadding;
        plateSplitter.SetCurrentChannel( plateDrawList, 0 );
        plateDrawList->AddRectFilled(
            plateMin, { plateMin.x + plateWidth, plateBottom },
            SI::UI::styleColor( SI::UI::cStageTableStyle, ImGuiCol_WindowBg ).getUInt32(),
            SI::UI::styleFloat( SI::UI::cStageTableStyle, "WindowRounding" ) );
        plateSplitter.Merge( plateDrawList );
        // the padding under the grid is the plate's, so what follows starts below it
        ImGui::Dummy( { 0.f, std::max( 0.f, platePadding - ImGui::GetStyle().ItemSpacing.y ) } );
    }

    if ( addPrintableMatricesColumnToExportTable_ )
    {
        const std::string matricesByAttachmentsLabel = s_tr( "Matrices by New Attachments" ) + "##ExportTable";
        if ( SI::UI::button(
                 SI::UI::ButtonType::Tertiary, matricesByAttachmentsLabel.c_str(),
                 { ImGuiHelpers::calcItemWidth( 1 ), style_->buttonHeight() },
                 _tr( "Check the Matrix column on every stage a new additive attachment appears on." ) ) )
        {
            selectMatrixStagesWithNewAdditiveAttachments_();
        }
    }

    drawAlignersSection_( buttonSize );
}

void ExportLazyPlugin::drawAdvancedTab_( const ImVec2& buttonSize )
{
    // The sliders of the tab, whichever block they stand in, one width: half the row, as the design draws them
    const float slidersWidth = ImGuiHelpers::calcItemWidth( 2 );

    {
        SI::UI::sectionHeaderInline( _tr( "Export Filename Prefix" ) );
        const float exportPrefixInputTextWidth = ImGuiHelpers::calcItemWidth( 1 );
        ImGui::SetNextItemWidth( exportPrefixInputTextWidth );
        if ( SI::UI::inputText( "##ExportFilenamePrefixTemplate", currentPreset_.exportFilenamePrefixTemplate ) )
        {
            isApplied_ = false;
        }
        sTemplateTooltipIfHovered( s_tr(
            "Also ${SetupName}, ${ContentType}, ${ShortContentType}; ${Stage} and ${MaxStage} have two digits here.\n"
            "${ContentType} is the full content name: PrintableModel, PrintableMatrix, Aligner, Trimline, ...\n"
            "${ShortContentType} is its short code: M for the matrix, A for the aligner, T_11 for a tooth, nothing "
            "for the printable model and the trimline.\n"
            "One of them is required, without a format: a format may make two files one name. Without either, "
            "_${ContentType} is added at the end." ) );
        if ( !CaseExport::hasContentTypePlaceholder( currentPreset_.exportFilenamePrefixTemplate ) )
            MR::UI::transparentTextWrapped(
                "%s",
                _tr( "No ${ContentType} or ${ShortContentType} without a format: _${ContentType} is added at "
                     "the end." ) );
    }

    drawExportModelFormatSelector_();

    {
        SI::UI::sectionHeaderInline( _tr( "Gingiva" ) );
        drawGingivaHeight_( JawType::Upper );
        drawGingivaHeight_( JawType::Lower );
    }

    {
        SI::UI::sectionHeaderInline( _tr( "Teeth Roots" ) );

        const auto cutRootsByGingivaLabel = s_tr( "Cut Roots By Gingiva" ) + "##ExportLazyPlugin";
        if ( SI::UI::checkbox( cutRootsByGingivaLabel.c_str(), &currentPreset_.cutTeethRootsByGingivaEnabled ) )
        {
            isApplied_ = false;
            exportSettingsPresetIndex_ = -1;
        }
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr(
            "Reshape teeth roots protruding the gingiva on any stage before the export, the same as the Cut Roots By Gingiva tool does." ) );
    }

    {
        SI::UI::sectionHeaderInline( _tr( "Attachments" ) );

        const auto correctAttachmentsFitLabel = s_tr( "Correct Attachments Fit" ) + "##ExportLazyPlugin";
        if ( SI::UI::checkbox( correctAttachmentsFitLabel.c_str(), &currentPreset_.correctAttachmentsFit ) )
        {
            isApplied_ = false;
            exportSettingsPresetIndex_ = -1;
        }
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Extrude the bottom of every additive attachment into its tooth before merging them, so that no "
                 "undercut is left between the attachment and the tooth." ) );
    }

    {
        SI::UI::sectionHeaderInline( _tr( "Hollow Model" ) );

        const auto stateHolder = ImGuiHelpers::setItemHoverabilityAndEnablement(
            s_tr( "Make hollow but with closed bottom." ),
            hasStep_( ExportStepType::MakeHollowPrintableModel ) ? std::string{} : s_tr( "Model is not hollow." ) );
        const auto closedHollowLabel = s_tr( "Closed" ) + "##HollowPrintableModel";
        if ( SI::UI::pushButton(
                 SI::UI::ButtonType::Standard, closedHollowLabel.c_str(), buttonSize,
                 currentPreset_.hollowModelParams.closed ) )
        {
            isApplied_ = false;
        }
    }

    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        {
            SI::UI::sectionHeaderInline( _tr( "Filled With Grid" ) );

            const auto stateHolder = ImGuiHelpers::setItemHoverabilityAndEnablement(
                s_tr( "Make TPMS-based scaffold generation." ),
                currentPreset_.hollowModelParams.filledWithGrid ? std::string{}
                                                                : s_tr( "Model is not selected to fill with grid." ) );

            const auto angularFrequencyLabel = s_tr( "Angular Frequency" ) + "##HollowPrintableModel";
            ImGui::SetNextItemWidth( slidersWidth );
            if ( SI::UI::slider(
                     angularFrequencyLabel.c_str(), currentPreset_.hollowModelParams.gridFrequency, 0.05f, 0.2f,
                     "%.2f" ) )
            {
                isApplied_ = false;
            }

            const auto isoLevelLabel = s_tr( "Iso-Level" ) + "##HollowPrintableModel";
            ImGui::SetNextItemWidth( slidersWidth );
            if ( SI::UI::slider( isoLevelLabel.c_str(), currentPreset_.hollowModelParams.gridIso, 0.3f, 0.7f, "%.2f" ) )
            {
                isApplied_ = false;
            }
        }
    }

    {
        SI::UI::sectionHeaderInline( _tr( "Expand/Shrink Printable Model" ) );

        const auto tooltipHolder = ImGuiHelpers::setItemHoverabilityAndEnablement(
            s_tr( "Adjust the offset of expanding and shrinking for model smoothing." ),
            hasStep_( ExportStepType::ExpandShrink ) ? std::string{}
                                                     : s_tr( "Expanding and shrinking switched off." ) );

        const auto& expandShrinkLimits = getExpandShrinkLimits();
        const auto offsetExpandShrinkLabel = s_tr( "Offset" ) + "##ExportLazyPluginExpandShrink";
        ImGui::SetNextItemWidth( slidersWidth );
        if ( SI::UI::slider(
                 offsetExpandShrinkLabel.c_str(), currentPreset_.expandShrinkParams.offset, expandShrinkLimits.min,
                 expandShrinkLimits.max, "%.2f" ) )
        {
            isApplied_ = false;
        }

        if ( DeveloperModePlugin::isDeveloperModeEnabled() )
        {
            const auto voxelSizeExpandShrinkLabel = s_tr( "Voxel Size" ) + "##ExportLazyPluginExpandShrink";
            ImGui::SetNextItemWidth( slidersWidth );
            if ( SI::UI::slider(
                     voxelSizeExpandShrinkLabel.c_str(), currentPreset_.expandShrinkParams.voxelSize, 0.1f, 0.5f,
                     "%.2f" ) )
            {
                isApplied_ = false;
            }
        }
    }

    {
        SI::UI::sectionHeaderInline( _tr( "Expand Printable Model" ) );

        const auto tooltipHolder = ImGuiHelpers::setItemHoverabilityAndEnablement(
            s_tr( "Adjust the offset of expanding of model to compensate shrinkage of printing." ),
            hasStep_( ExportStepType::Expand ) ? std::string{} : s_tr( "Expanding switched off." ) );

        const auto& expandLimits = getExpandLimits();
        const auto offsetExpandLabel = s_tr( "Offset" ) + "##ExportLazyPluginExpand";
        ImGui::SetNextItemWidth( slidersWidth );
        if ( SI::UI::slider(
                 offsetExpandLabel.c_str(), currentPreset_.expandParams.offset, expandLimits.min, expandLimits.max,
                 "%.2f" ) )
        {
            isApplied_ = false;
        }

        if ( DeveloperModePlugin::isDeveloperModeEnabled() )
        {
            const auto voxelSizeExpandLabel = s_tr( "Voxel Size" ) + "##ExportLazyPluginExpand";
            ImGui::SetNextItemWidth( slidersWidth );
            if ( SI::UI::slider(
                     voxelSizeExpandLabel.c_str(), currentPreset_.expandParams.voxelSize, 0.1f, 0.5f, "%.2f" ) )
            {
                isApplied_ = false;
            }
        }
    }

    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        SI::UI::sectionHeaderInline( _tr( "Aligners" ) );

        const auto tooltipHolder = ImGuiHelpers::setItemHoverabilityAndEnablement(
            s_tr( "Generate aligners for created printable models." ),
            hasStep_( ExportStepType::GenerateAligner ) ? std::string{} : s_tr( "Aligners generation switched off." ) );

        {
            const auto voxelSizeAlignersLabel = s_tr( "Voxel Size" ) + "##ExportLazyPluginAligners";
            ImGui::SetNextItemWidth( slidersWidth );
            if ( SI::UI::slider(
                     voxelSizeAlignersLabel.c_str(), currentPreset_.alignerParams.voxelSize, 0.1f, 0.5f, "%.2f" ) )
            {
                isApplied_ = false;
            }
        }
    }

#ifndef EMSCRIPTEN
    SI::UI::sectionHeaderInline( _tr( "Presets" ) );

    // over the whole width of the dialog, as the design draws it
    const MR::Vector2f saveSettingsToJsonButtonSize{ ImGui::GetContentRegionAvail().x, style_->buttonHeight() };
    if ( SI::UI::button( SI::UI::ButtonType::Option, _tr( "Save Settings to JSON" ), saveSettingsToJsonButtonSize ) )
    {
        MR::saveFileDialogAsync(
            [this]( const std::filesystem::path& path )
            {
                if ( !path.empty() )
                {
                    StageAndJaw dummyStageAndJaw{ 0, JawType::Upper };
                    const auto settings = getExportSettings_( dummyStageAndJaw );
                    const auto settingsJson = MLHelpers::JsonReflection::serializeObject( settings );
                    Utils::FileIO::saveJsonToFile( settingsJson, path );
                }
            },
            { .fileName = "ExportSettings.json", .filters = { { "", "json" } } } );
    }
#endif // !EMSCRIPTEN

    if ( !DeveloperModePlugin::isDeveloperModeEnabled() )
        return;

    SI::UI::sectionHeaderInline( _tr( "Developer" ) );

    static std::vector<std::string> systems = { "Local", "Global", "XYBase" };
    int sysIndex = 0; // Local coordinate system
    if ( currentPreset_.coordinateSystem == DataModel::PrintableModelCoordinateSystem::Global )
        sysIndex = 1;
    else if ( currentPreset_.coordinateSystem == DataModel::PrintableModelCoordinateSystem::XYBase )
        sysIndex = 2;

    if ( SI::UI::combo( _tr( "CoordinateSystem" ), &sysIndex, systems ) )
    {
        MLHelpers::JsonReflection::deserializeObject( currentPreset_.coordinateSystem, systems[sysIndex] );

        isApplied_ = false;
    }

    const bool canExport = exportAllowed_();
    if ( !canExport )
        ImGui::BeginDisabled();

    if ( SI::UI::checkbox( _tr( "Use Saved Models" ), &savedModels_ ) )
        setSavedModes( savedModels_ );

    const MR::Vector2f clearExportDataButtonSize{ ImGuiHelpers::calcItemWidth( 2 ), 0.f };
    const auto clearExportDataLabel = s_tr( "Clear Export Data" ) + "##ExportLazyPlugin";
    if ( SI::UI::button( SI::UI::ButtonType::Cancel, clearExportDataLabel.c_str(), clearExportDataButtonSize ) )
    {
        deleteData();
    }

    if ( !canExport )
        ImGui::EndDisabled();

    SI::UI::sectionHeaderInline( _tr( "Model Regions" ) );
    modelRegionsView_.drawUI();
}

void ExportLazyPlugin::drawTrimlineParametersTable_(
    const std::string& parameterName, DentalContainer<float>& parameterByTeeth )
{
    const int columnsNumber = 4;
    MR::UI::alignTextToButton();
    ImGui::Text( "%s", parameterName.c_str() );

    ImGui::SameLine();

    static std::unordered_map<std::string, float> paramsForAll;
    float& paramForAll = paramsForAll[parameterName];
    // a one-off action beside the table, no state to show
    const auto setAllLabel = s_tr( "Set All To" ) + "##" + parameterName;
    if ( SI::UI::button( SI::UI::ButtonType::Tertiary, setAllLabel.c_str(), { 0.f, 0.f } ) )
    {
        for ( const auto& it : parameterByTeeth )
        {
            parameterByTeeth[it.id()] = paramForAll;
        }
    }

    ImGui::SameLine();
    ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x );
    sOffsetField( ( "##commonParams" + parameterName ).c_str(), paramForAll );

    if ( ImGui::BeginTable(
             ( "Table" + parameterName ).c_str(), 2 * columnsNumber, ImGuiTableFlags_SizingStretchSame ) )
    {
        for ( int i = 0; i < columnsNumber; i++ )
        {
            ImGui::TableSetupColumn(
                ( "Label" + std::to_string( i ) ).c_str(), ImGuiTableColumnFlags_WidthFixed,
                0.0f ); // 0 = auto-fit to content
            ImGui::TableSetupColumn( ( "Input" + std::to_string( i ) ).c_str(), ImGuiTableColumnFlags_WidthStretch );
        }

        for ( const auto& it : parameterByTeeth )
        {
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            const std::string idStr = std::to_string( it.id().fdi() );
            ImGui::Text( "%s", toString( it.id() ).c_str() );

            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth( -FLT_MIN );
            sOffsetField( ( "##" + parameterName + "_" + idStr ).c_str(), parameterByTeeth[it.id()] );
        }

        ImGui::EndTable();
    }
}

void ExportLazyPlugin::drawTrimlineInterproximalParametersTable_(
    const std::string& parameterName, DentalContainer<std::optional<float>>& parameterByTeeth )
{
    const int columnsNumber = 4;
    MR::UI::alignTextToButton();
    ImGui::Text( "%s", parameterName.c_str() );

    ImGui::SameLine();

    static std::unordered_map<std::string, float> paramsForAll;
    float& paramForAll = paramsForAll[parameterName];
    // a one-off action beside the table, no state to show
    const auto setAllLabel = s_tr( "Set All To" ) + "##" + parameterName;
    if ( SI::UI::button( SI::UI::ButtonType::Tertiary, setAllLabel.c_str(), { 0.f, 0.f } ) )
    {
        for ( const auto& it : parameterByTeeth )
        {
            parameterByTeeth[it.id()] = paramForAll;
        }
    }

    ImGui::SameLine();
    ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x );
    sOffsetField( ( "##commonParams" + parameterName ).c_str(), paramForAll );

    if ( ImGui::BeginTable(
             ( "Table" + parameterName ).c_str(), 2 * columnsNumber, ImGuiTableFlags_SizingStretchSame ) )
    {
        for ( int i = 0; i < columnsNumber; i++ )
        {
            ImGui::TableSetupColumn(
                ( "Label" + std::to_string( i ) ).c_str(), ImGuiTableColumnFlags_WidthFixed,
                0.0f ); // 0 = auto-fit to content
            ImGui::TableSetupColumn( ( "Input" + std::to_string( i ) ).c_str(), ImGuiTableColumnFlags_WidthStretch );
        }

        for ( const auto& it : parameterByTeeth )
        {
            ImGui::TableNextColumn();
            const std::string idStr = std::to_string( it.id().fdi() );

            std::optional<float>& maybeParam = parameterByTeeth[it.id()];
            bool parameterEnabled = maybeParam.has_value();
            const std::string tooltip = parameterEnabled
                ? s_tr(
                      "Switch to automatic mode: the point position is determined by the tooth-gingiva "
                      "boundary in the interproximal region." )
                : s_tr( "Switch to mode with scallop depth calculated from the specified distance." );
            const float menuScaling = MR::UI::scale();
            const MR::Vector2f buttonSize = MR::Vector2f{ 18, 18 } * menuScaling;
            if ( SI::UI::pushButton(
                     SI::UI::ButtonType::Option, ( toString( it.id() ) + "##PlaceAttachmentsPlugin" + idStr ).c_str(),
                     buttonSize, parameterEnabled, tooltip.c_str() ) )
            {
                if ( parameterEnabled )
                {
                    maybeParam = 0.f;
                }
                else
                {
                    maybeParam = std::nullopt;
                }
            }

            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth( -FLT_MIN );

            if ( maybeParam.has_value() )
            {
                float value = maybeParam.value();
                if ( sOffsetField( ( "##" + parameterName + "_" + idStr ).c_str(), value ) )
                {
                    maybeParam = value;
                }
            }
            else
            {
                ImGui::Text( "------" );
            }
        }

        ImGui::EndTable();
    }
}

void ExportLazyPlugin::drawLastToothOffsetsTable_()
{
    const int columnsNumber = 2;

    ImGui::Text( "%s", _tr( "Last Tooth Offsets" ) );
    if ( ImGui::BeginTable( "Table_LastToothOffsets", 2 * columnsNumber, ImGuiTableFlags_SizingStretchSame ) )
    {
        for ( int i = 0; i < columnsNumber; i++ )
        {
            ImGui::TableSetupColumn(
                ( "Label" + std::to_string( i ) ).c_str(), ImGuiTableColumnFlags_WidthFixed,
                0.0f ); // 0 = auto-fit to content
            ImGui::TableSetupColumn( ( "Input" + std::to_string( i ) ).c_str(), ImGuiTableColumnFlags_WidthStretch );
        }

        for ( auto& it : currentPreset_.scallopedTrimlineParams.lastToothOffsets )
        {
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            const std::string idStr = toString( it.first );

            ImGui::Text( "%s", idStr.c_str() );

            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth( -FLT_MIN );
            sOffsetField( ( "##LastToothOffset_" + idStr ).c_str(), it.second );
        }

        ImGui::EndTable();
    }
}

void ExportLazyPlugin::drawSaveLoadPresetControls_( const float buttonWidth )
{
    const float captionPadding = 2.f * ImGui::GetStyle().FramePadding.x;
    const bool fullCaptionsFit = ImGui::CalcTextSize( _tr( "Save Preset" ) ).x + captionPadding <= buttonWidth &&
        ImGui::CalcTextSize( _tr( "Load Preset" ) ).x + captionPadding <= buttonWidth;
    const std::string saveCaption = fullCaptionsFit ? s_tr( "Save Preset" ) : s_tr( "Save" );
    const std::string loadCaption = fullCaptionsFit ? s_tr( "Load Preset" ) : s_tr( "Load" );

    const std::string postFix = "ScallopedTrimpline";
    if ( SI::UI::button(
             SI::UI::ButtonType::Tertiary, ( saveCaption + "##Save" + postFix ).c_str(), { buttonWidth, 0.f } ) )
    {
        Json::Value json = MLHelpers::JsonReflection::serializeObject( currentPreset_.scallopedTrimlineParams );

        MR::FileParameters params;
        params.filters.push_back( { _tr( "JSON File" ), "*.json" } );
        auto saveFilePath = MR::saveFileDialog( params );
        if ( saveFilePath.empty() )
        {
            return;
        }

        Utils::FileIO::saveJsonToFile( json, saveFilePath );
    }

    ImGui::SameLine();

    if ( SI::UI::button(
             SI::UI::ButtonType::Tertiary, ( loadCaption + "##Load" + postFix ).c_str(), { buttonWidth, 0.f } ) )
    {
        MR::FileParameters params;
        params.filters.push_back( { _tr( "JSON File" ), "*.json" } );
        auto openFilePath = MR::openFileDialog( params );
        if ( openFilePath.empty() )
        {
            return;
        }

        const auto jsonOpt = Utils::FileIO::loadJsonFromFile( openFilePath );
        if ( !jsonOpt )
        {
            return;
        }
        const auto& json = jsonOpt.value();

        // allowMissingItems: presets saved before SI-3567 do not contain "CrowdingCases".
        // Default-constructed crowding settings (all knobs off) are the right fallback.
        MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowMissingItems>(
            currentPreset_.scallopedTrimlineParams, json );
    }
}

void ExportLazyPlugin::maybeDrawAddLabelOnToothUI_()
{
    const bool disabled = !hasStep_( ExportStepType::AddLabelToPrintableModelOnTooth );
    if ( disabled )
        ImGui::BeginDisabled();

    {
        ImGui::SetNextItemWidth( sFullWidthWithLabel( _tr( "Text" ) ) );
        const auto textLabelOnToothLabel = s_tr( "Text" ) + "##LabelOnTooth";
        if ( SI::UI::inputText( textLabelOnToothLabel.c_str(), currentPreset_.labelOnToothParams.text ) )
        {
            isApplied_ = false;
        }
        sTemplateTooltipIfHovered( s_tr( "A tooth takes two characters at most." ) );
        SI::UI::separator();
        if ( drawFontCombo_( "##LabelOnTooth", currentPreset_.labelOnToothParams.fontPath ) )
            isApplied_ = false;
    }

    // Grouped by what they do in makeTextMeshOnTooth: how tall letters are - under font, as on Gingiva - where place
    // is looked for, how they stand. Control meaningless while one it hangs on is off is drawn off with it
    const float addLabelOnToothSlidersWidth = ImGuiHelpers::calcItemWidth( 2 );

    // How tall: the height of the place found, or the one given here
    const auto usePredefinedHeightLabel = s_tr( "Use Predefined Height" ) + "##AddLabelOnTooth";
    if ( SI::UI::checkbox( usePredefinedHeightLabel.c_str(), &currentPreset_.labelOnToothParams.usePredefinedHeight ) )
    {
        isApplied_ = false;
    }
    const bool usePredefinedHeight = currentPreset_.labelOnToothParams.usePredefinedHeight;

    {
        const auto enablement = ImGuiHelpers::setItemHoverabilityAndEnablement(
            s_tr( cTextHeightTooltip ),
            usePredefinedHeight
                ? std::string{}
                : s_tr( "Use Predefined Height is off: the letters take the height of the place found." ) );
        ImGui::SetNextItemWidth( addLabelOnToothSlidersWidth );
        const auto heightAddLabelLabel = s_tr( "Text Height, mm" ) + "##AddLabelOnTooth";
        if ( SI::UI::slider(
                 heightAddLabelLabel.c_str(), currentPreset_.labelOnToothParams.predefinedHeight,
                 CaseExport::cMinTextHeight, CaseExport::cMaxTextHeight, "%.2f" ) )
        {
            isApplied_ = false;
        }
    }

    // Where: the last teeth of the arch from the molars, and the sides of them
    ImGui::SetNextItemWidth( addLabelOnToothSlidersWidth );
    const auto toothCountToCheckLabel = s_tr( "Tooth Count to Check" ) + "##AddLabelOnTooth";
    if ( SI::UI::slider( toothCountToCheckLabel.c_str(), currentPreset_.labelOnToothParams.toothCountToCheck, 1, 4 ) )
    {
        isApplied_ = false;
    }

    const auto allowBuccalSideLabel = s_tr( "Allow Buccal Side" ) + "##AddLabelOnTooth";
    if ( SI::UI::checkbox( allowBuccalSideLabel.c_str(), &currentPreset_.labelOnToothParams.allowBuccalSide ) )
    {
        isApplied_ = false;

        if ( !currentPreset_.labelOnToothParams.allowBuccalSide )
        {
            currentPreset_.labelOnToothParams.allowLingualSide = true; // at least one of sides has to be switched on
            currentPreset_.labelOnToothParams.checkLingualSideFirst = true;
        }
    }

    const auto allowLingualSideLabel = s_tr( "Allow Lingual Side" ) + "##AddLabelOnTooth";
    if ( SI::UI::checkbox( allowLingualSideLabel.c_str(), &currentPreset_.labelOnToothParams.allowLingualSide ) )
    {
        isApplied_ = false;

        if ( !currentPreset_.labelOnToothParams.allowLingualSide )
        {
            currentPreset_.labelOnToothParams.allowBuccalSide = true; // at least one of sides has to be switched on
            currentPreset_.labelOnToothParams.checkLingualSideFirst = false;
        }
    }

    // The order of the sides counts only with a height given - the search then stops at the first lingual place it
    // fits, while without one every place is measured and the tallest taken - and only with both sides to choose from
    const bool bothSides =
        currentPreset_.labelOnToothParams.allowBuccalSide && currentPreset_.labelOnToothParams.allowLingualSide;
    {
        const auto enablement = ImGuiHelpers::setItemEnablement(
            !usePredefinedHeight ? s_tr(
                                       "Without a predefined height every place is measured and the tallest is taken, "
                                       "whatever side comes first." )
                : !bothSides     ? s_tr( "Only one side is allowed: there is no order to choose." )
                                 : std::string{} );
        const auto lingualSideFirstLabel = s_tr( "Lingual Side First" ) + "##AddLabelOnTooth";
        if ( SI::UI::checkbox(
                 lingualSideFirstLabel.c_str(), &currentPreset_.labelOnToothParams.checkLingualSideFirst ) )
        {
            isApplied_ = false;
        }
    }

    // How the letters stand: lowered to the bottom of the crown, and how far out of the tooth
    const auto shiftToCrownBottomLabel = s_tr( "Shift to Crown Bottom" ) + "##AddLabelOnTooth";
    if ( SI::UI::checkbox( shiftToCrownBottomLabel.c_str(), &currentPreset_.labelOnToothParams.shiftToCrownBottom ) )
    {
        isApplied_ = false;
    }

    ImGui::SetNextItemWidth( addLabelOnToothSlidersWidth );
    const auto extrusionLabel = s_tr( "Extrusion" ) + "##AddLabelOnTooth";
    if ( SI::UI::slider( extrusionLabel.c_str(), currentPreset_.labelOnToothParams.extrusion, 0.1f, 1.f, "%.2f" ) )
    {
        isApplied_ = false;
    }

    if ( disabled )
        ImGui::EndDisabled();
}

bool ExportLazyPlugin::drawFontCombo_( const char* id, std::filesystem::path& fontPath )
{
    auto names = fontNames_;
    const auto current = PathUtils::pathToString( fontPath.filename() );
    auto it = std::ranges::find( names, current );
    if ( it == names.end() )
        it = names.insert( names.begin(), current );
    int index = int( it - names.begin() );

    std::vector<std::string> captions;
    captions.reserve( names.size() );
    for ( const auto& name : names )
        captions.push_back( PathUtils::pathToString( std::filesystem::path( name ).stem() ) );

    ImGui::SetNextItemWidth( ImGuiHelpers::calcItemWidth( 2 ) );
    const auto label = s_tr( "Font" ) + id;
    if ( !SI::UI::combo( label.c_str(), &index, captions ) || index < 0 || index >= int( names.size() ) )
        return false;
    fontPath = names[index];
    return true;
}

void ExportLazyPlugin::maybeDrawAddLabelOnGingivaUI_()
{
    const bool disabled = !hasStep_( ExportStepType::AddLabelToPrintableModelOnGingiva );
    if ( disabled )
        ImGui::BeginDisabled();

    {
        ImGui::SetNextItemWidth( sFullWidthWithLabel( _tr( "Text" ) ) );
        const auto textLabelOnGingivaLabel = s_tr( "Text" ) + "##LabelOnGingiva";
        // the text is not a part of the preset: changing it keeps the preset chosen
        if ( SI::UI::inputText( textLabelOnGingivaLabel.c_str(), currentPreset_.labelOnGingivaParams.text ) )
            engravingTextApplied_ = false;
        sTemplateTooltipIfHovered( s_tr( "${Stage} and ${MaxStage} have two digits here." ) );
        // the line between the text and how it is written, as on the Tooth tab
        SI::UI::separator();
        if ( drawFontCombo_( "##LabelOnGingiva", currentPreset_.labelOnGingivaParams.fontPath ) )
            isApplied_ = false;
    }

    // How tall, as on Tooth: the height given here, or the largest that fits
    {
        auto& params = currentPreset_.labelOnGingivaParams;
        bool usePredefinedHeight = params.usePredefinedHeight.value_or( false );
        const auto usePredefinedHeightLabel = s_tr( "Use Predefined Height" ) + "##LabelOnGingiva";
        if ( SI::UI::checkbox( usePredefinedHeightLabel.c_str(), &usePredefinedHeight ) )
        {
            params.usePredefinedHeight = usePredefinedHeight;
            isApplied_ = false;
        }

        const auto enablement = ImGuiHelpers::setItemHoverabilityAndEnablement(
            s_tr( cTextHeightTooltip ) + "\n" +
                s_tr( "With Add Base a long text is made lower to keep within the length of the base." ),
            usePredefinedHeight ? std::string{}
                : params.addBase
                ? s_tr( "Use Predefined Height is off: on a base the text keeps its size, made lower to fit the base." )
                : s_tr( "Use Predefined Height is off: the letters take the largest height that fits." ) );
        float height = params.predefinedHeightOrDefault();
        ImGui::SetNextItemWidth( ImGuiHelpers::calcItemWidth( 2 ) );
        const auto heightLabel = s_tr( "Text Height, mm" ) + "##LabelOnGingiva";
        if ( SI::UI::slider(
                 heightLabel.c_str(), height, CaseExport::cMinTextHeight, CaseExport::cMaxTextHeight, "%.2f" ) )
        {
            params.predefinedHeight = height;
            isApplied_ = false;
        }
    }

    // After the text and its font, a line under them in the design: how the text stands on the gingiva - on it, or on
    // a plate raised from it
    const auto addBaseLabel = s_tr( "Add Base" ) + "##LabelOnGingiva";
    if ( SI::UI::checkbox( addBaseLabel.c_str(), &currentPreset_.labelOnGingivaParams.addBase ) )
        isApplied_ = false;

    const float labelOnGingivaItemWidth = ImGuiHelpers::calcItemWidth( 2 );
    ImGui::SetNextItemWidth( labelOnGingivaItemWidth );
    const auto sideLabel = s_tr( "Side" ) + "##LabelOnGingiva";
    int sideIndex = currentPreset_.labelOnGingivaParams.side == CaseExport::LabelOnGingivaSide::Left ? 1 : 0;
    const std::vector<std::string> sideNames = { s_tr( "Patient's right" ), s_tr( "Patient's left" ) };
    if ( SI::UI::combo( sideLabel.c_str(), &sideIndex, sideNames ) )
    {
        currentPreset_.labelOnGingivaParams.side =
            sideIndex == 1 ? CaseExport::LabelOnGingivaSide::Left : CaseExport::LabelOnGingivaSide::Right;
        isApplied_ = false;
    }
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "The patient's side of the model the label goes on." ) );

    const auto upsideDownLabel = s_tr( "Upside Down on Upper Jaw" ) + "##LabelOnGingiva";
    bool isUpperUpsideDown =
        currentPreset_.labelOnGingivaParams.upperOrientation == CaseExport::LabelOnUpperGingivaOrientation::UpsideDown;
    if ( SI::UI::checkbox( upsideDownLabel.c_str(), &isUpperUpsideDown ) )
    {
        currentPreset_.labelOnGingivaParams.upperOrientation = isUpperUpsideDown
            ? CaseExport::LabelOnUpperGingivaOrientation::UpsideDown
            : CaseExport::LabelOnUpperGingivaOrientation::Standard;
        isApplied_ = false;
    }
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr(
        "Turns the label on the upper jaw, and on its matrix, by 180 degrees in place. The label on the lower jaw is unchanged." ) );

    ImGui::SetNextItemWidth( labelOnGingivaItemWidth );
    const auto distanceFromBottomLabel = s_tr( "Distance from Bottom, mm" ) + "##LabelOnGingiva";
    if ( SI::UI::slider(
             distanceFromBottomLabel.c_str(), currentPreset_.labelOnGingivaParams.textDistanceFromBottom, 0.5f, 5.f,
             "%.2f" ) )
    {
        isApplied_ = false;
    }

    if ( disabled )
        ImGui::EndDisabled();
}

bool ExportLazyPlugin::checkExportPermissions_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( jawPair && jawPair->getCaseType() == Utils::CaseType::Retainer )
        return Permissions::isPermissionAvailable( "workflow_retainer_export" );
    return true;
}

bool ExportLazyPlugin::useLocalTargetStorage_() const
{
    return !isWebStorageAvailable() || currentPreset_.toLocalStorage;
}

void ExportLazyPlugin::drawGingivaHeight_( const JawType jawType )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !DataModel::getFakeGingiva( jawPair, jawType ) && !DataModel::hasZeroStageGingiva( jawPair, jawType ) )
        return;
    const DataModel::GingivaBaseSettings baseBeforeFrame = SI::getGingivaBaseOfJaw( jawPair, jawType );
    DataModel::GingivaBaseSettings base = baseBeforeFrame;
    ImGui::SetNextItemWidth( ImGuiHelpers::calcItemWidth( 2 ) );
    const std::string label =
        jawType == JawType::Upper ? s_tr( "Upper Gingiva Height" ) : s_tr( "Lower Gingiva Height" );
    // our field of a number, half the row, in millimetres whatever the units of the application
    const std::string gingivaHeightFormat = fmt::format( "%.1f {}", _tr( "mm" ) );
    if ( SI::UI::drag( label.c_str(), base.baseOcclusalShift, 0.1f, -30.f, -10.f, gingivaHeightFormat.c_str() ) )
    {
        gingivaBaseEdits_.recordEdit( jawPair, jawType, baseBeforeFrame );
        DataModel::setGingivaBase( jawPair, jawType, base );
        isApplied_ = false;
    }
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Gingiva base level, has to be negative." ) );
}

void ExportLazyPlugin::drawExportModelFormatSelector_()
{
    const auto& possibleExtensions = CaseExport::getExportModelPossibleExtensions();
    if ( possibleExtensions.empty() )
        return;

    SI::UI::sectionHeaderInline( _tr( "Model Format" ) );

    std::vector<std::string> displayNames;
    displayNames.reserve( possibleExtensions.size() );
    for ( const auto& extension : possibleExtensions )
    {
        std::string upperCasedExtension = extension;
        std::ranges::transform(
            upperCasedExtension, upperCasedExtension.begin(),
            []( const unsigned char symbol ) { return char( std::toupper( symbol ) ); } );
        displayNames.push_back( fmt::format( "{} (.{})", upperCasedExtension, extension ) );
    }

    const int extensionsCount = int( possibleExtensions.size() );
    const std::string currentExtension = CaseExport::getExportModelExtension();
    // a configured default outside the offered list leaves the combo empty rather than previewing another format
    int currentIndex = -1;
    for ( int i = 0; i < extensionsCount; ++i )
    {
        if ( possibleExtensions[i] == currentExtension )
        {
            currentIndex = i;
            break;
        }
    }

    // half the row, as the other combos of the dialog
    ImGui::SetNextItemWidth( ImGuiHelpers::calcItemWidth( 2 ) );
    if ( SI::UI::combo( "##ExportModelFormat", &currentIndex, displayNames ) && currentIndex >= 0 &&
         currentIndex < extensionsCount )
    {
        CaseExport::setExportModelExtension( possibleExtensions[currentIndex] );
        // the export cache indexes its files by names that carry the extension, so it has to be rebuilt
        isApplied_ = false;
    }
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr(
        "Format of the exported models, matrices, aligners and teeth. The choice is remembered between sessions." ) );
}
void ExportLazyPlugin::drawTrimlineTab_( ImGuiContext* ctx )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;

    const auto caseType = jawPair->getCaseType();
    const bool isOrtho = caseType == Utils::CaseType::Orthodontical;
    const bool isRetainer = caseType == Utils::CaseType::Retainer;

    // Everything trimline editing offers: the Show Upper / Show Lower visibility checkboxes, the
    // "Add extra point on trimline" hint and the Basic / Scalloped selector.
    if ( isOrtho || isRetainer )
    {
        const float centerPos = ImGui::GetContentRegionAvail().x / 2.f;

        bool isUpperVisible = showTrimlineUpper_;
        if ( SI::UI::checkbox( _tr( "Show Upper" ), &isUpperVisible ) )
        {
            showTrimlineUpper_ = isUpperVisible;
            applyTrimlineVisibilityForJaw_( JawType::Upper );
        }

        ImGui::SameLine();
        ImGui::SetCursorPosX( centerPos );

        bool isLowerVisible = showTrimlineLower_;
        if ( SI::UI::checkbox( _tr( "Show Lower" ), &isLowerVisible ) )
        {
            showTrimlineLower_ = isLowerVisible;
            applyTrimlineVisibilityForJaw_( JawType::Lower );
        }

        drawInfoPanel_( ctx );

        int trimlineType = static_cast<int>( currentPreset_.trimlineTypeActive );
        if ( SI::UI::radioButton(
                 _tr( "Basic Trimline" ), &trimlineType, static_cast<int>( TRIMLINE_USER_POINTS_TYPE::BASIC ) ) )
        {
            if ( currentPreset_.trimlineTypeActive != TRIMLINE_USER_POINTS_TYPE::BASIC )
            {
                currentPreset_.trimlineTypeActive = TRIMLINE_USER_POINTS_TYPE::BASIC;
                jawPair->setTrimlineUserPointsType( currentPreset_.trimlineTypeActive );
                trimlineRebuild_( jawPair, currentPreset_.trimlineTypeActive );
                isApplied_ = false;
            }
        }
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Use a flat, simple trimline." ) );

        ImGui::SameLine();
        ImGui::SetCursorPosX( centerPos );
        if ( SI::UI::radioButton(
                 _tr( "Scalloped Trimline" ), &trimlineType, static_cast<int>( getScallopedTrimlineType() ) ) )
        {
            if ( currentPreset_.trimlineTypeActive != getScallopedTrimlineType() )
            {
                currentPreset_.trimlineTypeActive = getScallopedTrimlineType();
                jawPair->setTrimlineUserPointsType( currentPreset_.trimlineTypeActive );
                trimlineRebuild_( jawPair, currentPreset_.trimlineTypeActive );
                isApplied_ = false;
            }
        }
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Use a curved trimline that follows the gingiva." ) );
    }
    // Rebuild / Reset button
    // 200 px by the design, or as wide as the caption where a language makes it longer
    const auto trimlineButtonSize = [this]( const std::string& label ) -> MR::Vector2f
    {
        return {
            std::max(
                scaleScreenPoint( cTrimlineButtonWidthUnscaled ),
                SI::UI::buttonWidth( SI::UI::ButtonType::Destructive, label ) ),
            style_->buttonHeight() };
    };
    if ( isOrtho )
    {
        const auto rebuildTrimlineLabel = s_tr( "Rebuild Trimline" ) + "##Trimline";
        if ( SI::UI::button(
                 SI::UI::ButtonType::Destructive, rebuildTrimlineLabel.c_str(),
                 trimlineButtonSize( rebuildTrimlineLabel ) ) )
        {
            const auto doRebuild = [this, jawPair]()
            {
                jawPair->setScallopedTrimlineParams( currentPreset_.scallopedTrimlineParams );
                trimlineRebuild_( jawPair, currentPreset_.trimlineTypeActive );
            };

            // Warn the user when mesh-mutating export steps are enabled (see hasTrimLineProblemStates_
            // for details). Rebuild may regenerate the printable model in that state, so let the user
            // opt in or cancel.
            const std::vector<std::string> enabledMutatingSteps = hasTrimLineProblemStates_();

            if ( !enabledMutatingSteps.empty() )
            {
                std::string stepsList = enabledMutatingSteps.front();
                for ( size_t i = 1; i < enabledMutatingSteps.size(); ++i )
                    stepsList += ", " + enabledMutatingSteps[i];

                HelpersUI::ImGuiShowModalDialog(
                    { .dialogType = HelpersUI::ModalDialogType::YesNo,
                      .name = s_tr( "Rebuild Trimline" ),
                      .texts = { { fmt::format(
                          f_tr(
                              "{} is enabled. Rebuilding the trimline may regenerate the printable model. "
                              "Continue?" ),
                          stepsList ) } },
                      .okYesCallback = doRebuild } );
            }
            else
            {
                doRebuild();
            }
        }
    }
    else if ( isRetainer )
    {
        const auto resetTrimlineRetainerLabel = s_tr( "Reset Trimline" ) + "##Trimline";
        if ( SI::UI::button(
                 SI::UI::ButtonType::Destructive, resetTrimlineRetainerLabel.c_str(),
                 trimlineButtonSize( resetTrimlineRetainerLabel ) ) )
        {
            trimlineRebuild_( jawPair, currentPreset_.trimlineTypeActive );
        }
    }
    if ( !isOrtho )
    {
        drawTrimlineSettings_();
        return;
    }

    const std::string settingsTab = s_tr( "Settings" );
    const std::string scallopedTab = s_tr( "Scalloped" );
    const std::string crowdingTab = s_tr( "Crowding" );
    if ( !SI::UI::beginTabBar( "##TrimlineTabs", { settingsTab, scallopedTab, crowdingTab } ) )
        return;

    if ( SI::UI::beginTabItem( settingsTab.c_str() ) )
    {
        drawTrimlineSettings_();
        SI::UI::endTabItem();
    }
    if ( SI::UI::beginTabItem( scallopedTab.c_str() ) )
    {
        drawScallopedTrimlineParameters_();
        SI::UI::endTabItem();
    }
    if ( SI::UI::beginTabItem( crowdingTab.c_str() ) )
    {
        auto& detection = currentPreset_.scallopedTrimlineParams.crowdingDetection;
        auto& trimline = currentPreset_.scallopedTrimlineParams.crowdingTrimline;

        SI::UI::checkbox( _tr( "Skip Strongly Protruding Teeth" ), &trimline.skipProtrudingTeeth );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Drop the buccal/lingual middle (and the corresponding interproximal points) of a "
                 "tooth whose middle-point triangle (prev, curr, next) has an angle below the "
                 "threshold. The skip is applied independently per traversal: the buccal pass uses "
                 "the buccal triangle; the lingual pass uses the lingual one." ) );

        // Everything below tunes the skip, and the trimline reads it only while the skip is on
        // (TrimlineDentalUtils, the crowding cases); the angle of the anchors, only with the anchors on as well
        const std::string skipOffReason = trimline.skipProtrudingTeeth
            ? std::string{}
            : s_tr( "Skip Strongly Protruding Teeth is off: no tooth is skipped." );
        const std::string anchorAngleOffReason = !skipOffReason.empty() ? skipOffReason
            : trimline.anchorNeighbourIpByAngle ? std::string{}
                                                : s_tr( "Anchor Neighbour IP By Angle is off: the angle is not used." );

        {
            const auto enablement = ImGuiHelpers::setItemEnablement( skipOffReason );
            ImGui::SetNextItemWidth( ImGuiHelpers::calcItemWidth( 2 ) );
            const auto protrusionSkipAngleLabel = s_tr( "Protrusion Skip Angle" ) + "##CrowdingCases";
            // Capped at 180: above it the reflex share passes the test too, so both sides of every
            // tooth get flagged and the trimline collapses onto itself.
            SI::UI::angleSlider( protrusionSkipAngleLabel.c_str(), detection.protrusionAngle, 0.f, MR::PI_F );
        }

        // Both of these are about how the test behaves rather than whether to run it at all.
        if ( DeveloperModePlugin::isDeveloperModeEnabled() )
        {
            const auto enablement = ImGuiHelpers::setItemEnablement( skipOffReason );
            SI::UI::checkbox( _tr( "Use Signed Protrusion Angle" ), &detection.useSignedAngle );
            ImGuiHelpers::setEnabledTooltipIfHovered(
                _tr( "When ON (recommended), the protrusion test combines the angle gate with a side "
                     "gate: the middle must lie on the WRONG side of the chord (prev, next) along "
                     "outDir for the path being tested. For the buccal path, 'wrong' = inward of the "
                     "chord; for the lingual path, 'wrong' = outward of the chord. This distinguishes "
                     "a buccally-displaced tooth (skip lingual only) from a lingually-displaced one "
                     "(skip buccal only) at otherwise-identical triangle sharpness.\n"
                     "When OFF, only the angle gate is used; the skip fires for any sharp turn "
                     "regardless of direction, which over-skips and cannot tell sides apart." ) );

            SI::UI::checkbox(
                _tr( "Preserve IP Anchors Across Skipped Tooth" ), &trimline.preserveIpAcrossSkippedTooth );
            ImGuiHelpers::setEnabledTooltipIfHovered(
                _tr( "When a tooth is skipped, the trimline normally runs straight from one neighbour "
                     "to the other. With this on, it still passes through the interproximal points next "
                     "to the skipped tooth, so it follows the gum line across the gap instead of "
                     "cutting across it." ) );
        }

        {
            const auto enablement = ImGuiHelpers::setItemEnablement( skipOffReason );
            SI::UI::checkbox( _tr( "Anchor Neighbour IP By Angle" ), &trimline.anchorNeighbourIpByAngle );
            ImGuiHelpers::setEnabledTooltipIfHovered(
                _tr( "All points of the skipped tooth are still dropped, but the two points next to "
                     "it on the neighbours are not lost: each is put back on that neighbour's margin, "
                     "at the angle set below from the middle of its side toward the gap. Overrides the "
                     "option above for that gap." ) );
        }

        {
            const auto enablement = ImGuiHelpers::setItemEnablement( anchorAngleOffReason );
            ImGui::SetNextItemWidth( ImGuiHelpers::calcItemWidth( 2 ) );
            const auto neighbourAnchorAngleLabel = s_tr( "Neighbour Anchor Angle" ) + "##CrowdingCases";
            SI::UI::angleSlider(
                neighbourAnchorAngleLabel.c_str(), trimline.neighbourAnchorAngle, 0.f, MR::PI_F / 2.f );
            ImGuiHelpers::setEnabledTooltipIfHovered(
                _tr( "0 keeps the point at the middle of the tooth side; larger angles move it along "
                     "the margin toward the gap. Above 90 degrees it stops moving, because the "
                     "direction leaves the side it started on." ) );
        }
        SI::UI::endTabItem();
    }

    SI::UI::endTabBar();
}

void ExportLazyPlugin::drawScallopedTrimlineParameters_()
{
    std::vector<DataModel::ScallopedTrimlineParams> trimlinePresets = getTrimlinePresets();

    std::vector<std::string> presetNames;
    for ( const auto& preset : trimlinePresets )
        presetNames.push_back( preset.name );

    ImGui::SetNextItemWidth( ImGuiHelpers::calcItemWidth( 2 ) );
    if ( SI::UI::combo( "##comboScallopedTrimlinePresets", &selectedScallopedTrimlinePreset_, presetNames ) )
    {
        if ( trimlinePresets.size() > selectedScallopedTrimlinePreset_ )
            currentPreset_.scallopedTrimlineParams = trimlinePresets[selectedScallopedTrimlinePreset_];
    }
    const float comboHeight = ImGui::GetItemRectSize().y;

    ImGui::SameLine();
    drawSaveLoadPresetControls_( ImGuiHelpers::calcItemWidth( 2 ) );
    const float buttonHeight = ImGui::GetItemRectSize().y;

    const float freedRowHeight = std::min( comboHeight, buttonHeight ) + ImGui::GetStyle().ItemSpacing.y;

    // Five tables of a tooth a row would stand a screen tall on their own: they scroll inside a child of
    // one height, so the tab keeps one
    ImGui::BeginChild(
        "##ScallopedTrimlineTables",
        ImVec2( 0.f, cScallopedTrimlineTablesHeightUnscaled * MR::UI::scale() + freedRowHeight ),
        ImGuiChildFlags_None );

    drawTrimlineParametersTable_(
        s_tr( "Tooth Middle Offsets Lingual" ), currentPreset_.scallopedTrimlineParams.toothMiddleOffsetsLingual );
    drawTrimlineParametersTable_(
        s_tr( "Tooth Middle Offsets Buccal" ), currentPreset_.scallopedTrimlineParams.toothMiddleOffsetsBuccal );
    drawTrimlineInterproximalParametersTable_(
        s_tr( "Interproximal Offsets Lingual" ), currentPreset_.scallopedTrimlineParams.interproximalOffsetsLingual );
    drawTrimlineInterproximalParametersTable_(
        s_tr( "Interproximal Offsets Buccal" ), currentPreset_.scallopedTrimlineParams.interproximalOffsetsBuccal );

    drawLastToothOffsetsTable_();

    ImGui::EndChild();
}

void ExportLazyPlugin::drawTrimlineSettings_()
{
    if ( !trimlineWidgetsMap_.empty() )
    {
        const auto splinesTrimline =
            std::dynamic_pointer_cast<SplineTrimlineWidget>( trimlineWidgetsMap_.begin()->second );
        if ( splinesTrimline && DeveloperModePlugin::isDeveloperModeEnabled() )
        {
            bool depthTesth = splinesTrimline->getDepthTest();
            if ( SI::UI::checkbox( _tr( "Depth Test For Trimline" ), &depthTesth ) )
            {
                for ( const auto& it : trimlineWidgetsMap_ )
                {
                    const auto widget = std::dynamic_pointer_cast<SplineTrimlineWidget>( it.second );
                    widget->setDepthTest( depthTesth );
                }
            }
            ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Ensure trimline depth follows gingiva more accurately." ) );
        }

        {
            if ( SI::UI::checkbox(
                     _tr( "Project Trimline Onto Mesh" ), &currentPreset_.projectSplineTrimlineOntoMesh ) )
            {
                for ( const auto& it : trimlineWidgetsMap_ )
                {
                    const auto widget = std::dynamic_pointer_cast<SplineTrimlineWidget>( it.second );
                    widget->setProjectInterpolationOntoMeshFlag( currentPreset_.projectSplineTrimlineOntoMesh );
                }
            }

            {
                SI::UI::checkbox( _tr( "Export Trimline Normals" ), &currentPreset_.exportTrimlineNormals );

                const float trimlineAveragingSliderWidth = ImGuiHelpers::calcItemWidth( 2 );
                ImGui::SetNextItemWidth( trimlineAveragingSliderWidth );
                const auto averagingLabel = s_tr( "Averaging" ) + "##TrimlineNormalsExpandHops";
                if ( SI::UI::slider( averagingLabel.c_str(), currentPreset_.trimlineNormalAveragingHops, 0, 10 ) )
                {
                    for ( const auto& it : trimlineWidgetsMap_ )
                    {
                        const auto widget = std::dynamic_pointer_cast<SplineTrimlineWidget>( it.second );
                        widget->setNormalAveragingHops( currentPreset_.trimlineNormalAveragingHops );
                    }
                }

                ImGuiHelpers::setEnabledTooltipIfHovered( _tr(
                    "Make a spot of a radius equal to this amount of faces and compute average normal for that spot (0 == face normal)" ) );

                // read only with the trimline projected onto the mesh: without it the normals are interpolated by the
                // key points anyway (PointInterpolationWidgets)
                {
                    const auto enablement = ImGuiHelpers::setItemEnablement(
                        currentPreset_.projectSplineTrimlineOntoMesh
                            ? std::string{}
                            : s_tr(
                                  "Without projection onto the mesh the normals are always interpolated by the key "
                                  "points." ) );
                    const auto interpolateLabel = s_tr( "Interpolate Normals By Key Points" ) + "##Trimline";
                    if ( SI::UI::checkbox( interpolateLabel.c_str(), &currentPreset_.interpolateNormalsByKeyPoints ) )
                    {
                        for ( const auto& it : trimlineWidgetsMap_ )
                        {
                            const auto widget = std::dynamic_pointer_cast<SplineTrimlineWidget>( it.second );
                            widget->setInterpolateNormalsFromKeyPointsFlag(
                                currentPreset_.interpolateNormalsByKeyPoints );
                        }
                    }
                }

                ImGui::SetNextItemWidth( trimlineAveragingSliderWidth );
                const auto normalSmoothnessLabel = s_tr( "Normal Smoothness" ) + "##TrimlineNormalSmoothingWindow";
                if ( SI::UI::slider(
                         normalSmoothnessLabel.c_str(), currentPreset_.trimlineNormalSmoothingWindow, 0, 15 ) )
                {
                    for ( const auto& it : trimlineWidgetsMap_ )
                    {
                        const auto widget = std::dynamic_pointer_cast<SplineTrimlineWidget>( it.second );
                        widget->setNormalSmoothingWindow( currentPreset_.trimlineNormalSmoothingWindow );
                    }
                }

                const auto limitTrimlineNormalsLabel =
                    s_tr( "Limit Trimline Normals" ) + "##TrimlineNormalAngleLimitsEnabled";
                if ( SI::UI::checkbox(
                         limitTrimlineNormalsLabel.c_str(), &currentPreset_.trimlineNormalAngleLimits.enabled ) )
                {
                    for ( const auto& it : trimlineWidgetsMap_ )
                    {
                        const auto widget = std::dynamic_pointer_cast<SplineTrimlineWidget>( it.second );
                        widget->setTrimlineNormalLimits( currentPreset_.trimlineNormalAngleLimits );
                    }
                }

                // The two limits are one range, the min never past the max, and read only while the limit is on
                {
                    auto& limits = currentPreset_.trimlineNormalAngleLimits;
                    const auto enablement = ImGuiHelpers::setItemEnablement(
                        limits.enabled ? std::string{}
                                       : s_tr( "Limit Trimline Normals is off: the normals keep their angles." ) );
                    ImGui::SetNextItemWidth( trimlineAveragingSliderWidth );
                    const auto angleLimitsLabel = s_tr( "Angle Limits" ) + "##TrimlineNormalsAngleLimits";
                    if ( SI::UI::rangeSlider(
                             angleLimitsLabel.c_str(), limits.minAngleDeg, limits.maxAngleDeg, 0.0f, 180.0f, "%.0f" ) )
                    {
                        for ( const auto& it : trimlineWidgetsMap_ )
                        {
                            const auto widget = std::dynamic_pointer_cast<SplineTrimlineWidget>( it.second );
                            widget->setTrimlineNormalLimits( limits );
                        }
                    }
                }
            }

            if ( SI::UI::checkbox( _tr( "Show Trimline Normals" ), &showTrimlineNormals_ ) )
            {
                for ( const auto& it : trimlineWidgetsMap_ )
                {
                    const auto widget = std::dynamic_pointer_cast<SplineTrimlineWidget>( it.second );
                    widget->setNormalsShown( showTrimlineNormals_ );
                }
            }
        }
    }

    // File extension combos
    {
        const std::unordered_map<std::string, std::string> displayNamesMap{
            { "pts", "PTS (.pts)" }, { "txt", "Text (.txt)" }, { "xyzn", "XYZN (.xyzn)" } };

        if ( currentPreset_.exportTrimlineNormals )
        {
            if ( !currentPreset_.trimlineWithNormalsPossibleFileExtensions.empty() )
            {
                std::vector<std::string> displayNames;
                displayNames.reserve( currentPreset_.trimlineWithNormalsPossibleFileExtensions.size() );
                for ( const auto& ext : currentPreset_.trimlineWithNormalsPossibleFileExtensions )
                {
                    if ( displayNamesMap.contains( ext ) )
                        displayNames.push_back( displayNamesMap.at( ext ) );
                    else
                        displayNames.push_back( ext );
                }

                const int availableExtensionsCount =
                    static_cast<int>( currentPreset_.trimlineWithNormalsPossibleFileExtensions.size() );
                int currentIndex = 0;
                for ( int i = 0; i < availableExtensionsCount; ++i )
                {
                    if ( currentPreset_.trimlineWithNormalsPossibleFileExtensions[i] ==
                         currentPreset_.trimlineWithNormalsFileExtension )
                    {
                        currentIndex = i;
                        break;
                    }
                }

                currentIndex = std::clamp( currentIndex, 0, availableExtensionsCount - 1 );
                const auto trimlineWithNormalsLabel = s_tr( "Trimline With Normals Format" ) + "##ExportLazyPlugin";
                ImGui::SetNextItemWidth( ImGuiHelpers::calcItemWidth( 2 ) );
                if ( SI::UI::combo( trimlineWithNormalsLabel.c_str(), &currentIndex, displayNames ) )
                {
                    currentIndex = std::clamp( currentIndex, 0, availableExtensionsCount - 1 );
                    currentPreset_.trimlineWithNormalsFileExtension =
                        currentPreset_.trimlineWithNormalsPossibleFileExtensions[currentIndex];
                }
            }
        }
        else
        {
            if ( !currentPreset_.trimlinePossibleFileExtensions.empty() )
            {
                std::vector<std::string> displayNames;
                displayNames.reserve( currentPreset_.trimlinePossibleFileExtensions.size() );
                for ( const auto& ext : currentPreset_.trimlinePossibleFileExtensions )
                {
                    if ( displayNamesMap.contains( ext ) )
                        displayNames.push_back( displayNamesMap.at( ext ) );
                    else
                        displayNames.push_back( ext );
                }

                const int availableExtensionsCount =
                    static_cast<int>( currentPreset_.trimlinePossibleFileExtensions.size() );
                int currentIndex = 0;
                for ( int i = 0; i < availableExtensionsCount; ++i )
                {
                    if ( currentPreset_.trimlinePossibleFileExtensions[i] == currentPreset_.trimlineFileExtension )
                    {
                        currentIndex = i;
                        break;
                    }
                }

                currentIndex = std::clamp( currentIndex, 0, availableExtensionsCount - 1 );
                const auto trimlineFormatLabel = s_tr( "Trimline Format" ) + "##ExportLazyPlugin";
                ImGui::SetNextItemWidth( ImGuiHelpers::calcItemWidth( 2 ) );
                if ( SI::UI::combo( trimlineFormatLabel.c_str(), &currentIndex, displayNames ) )
                {
                    currentIndex = std::clamp( currentIndex, 0, availableExtensionsCount - 1 );
                    currentPreset_.trimlineFileExtension = currentPreset_.trimlinePossibleFileExtensions[currentIndex];
                }
            }
        }
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Choose export format: PTS, TXT, or XYZN." ) );
    }

    // Developer-mode widget tuning sliders
    if ( DeveloperModePlugin::isDeveloperModeEnabled() && !trimlineWidgetsMap_.empty() )
    {
        const float trimlineSlidersWidth = ImGuiHelpers::calcItemWidth( 2 );

        if ( const auto splinesTrimline =
                 std::dynamic_pointer_cast<SplineTrimlineWidget>( trimlineWidgetsMap_.begin()->second ) )
        {
            {
                float samplingStep = splinesTrimline->getSplineSamplingStep();
                ImGui::SetNextItemWidth( trimlineSlidersWidth );
                if ( SI::UI::slider( _tr( "sampling step" ), samplingStep, 0.01f, 10.f, "%.2f" ) )
                {
                    for ( const auto& it : trimlineWidgetsMap_ )
                    {
                        const auto widget = std::dynamic_pointer_cast<SplineTrimlineWidget>( it.second );
                        widget->setSplineSamplingStep( samplingStep );
                    }
                }
            }
            {
                float pointSize = splinesTrimline->getPointSize();
                ImGui::SetNextItemWidth( trimlineSlidersWidth );
                if ( SI::UI::slider( _tr( "point size" ), pointSize, 1.f, 50.f, "%.0f" ) )
                {
                    for ( const auto& it : trimlineWidgetsMap_ )
                    {
                        const auto widget = std::dynamic_pointer_cast<SplineTrimlineWidget>( it.second );
                        widget->setPointSize( pointSize );
                    }
                }
            }
            {
                float lineWidth = splinesTrimline->getLineWidth();
                ImGui::SetNextItemWidth( trimlineSlidersWidth );
                if ( SI::UI::slider( _tr( "line width" ), lineWidth, 1.f, 25.f, "%.0f" ) )
                {
                    for ( const auto& it : trimlineWidgetsMap_ )
                    {
                        const auto widget = std::dynamic_pointer_cast<SplineTrimlineWidget>( it.second );
                        widget->setLineWidth( lineWidth );
                    }
                }
            }
            {
                float splineControlStability = splinesTrimline->getSplineControlStability();
                ImGui::SetNextItemWidth( trimlineSlidersWidth );
                if ( SI::UI::slider( _tr( "spline control stability" ), splineControlStability, 0.01f, 1.5f, "%.2f" ) )
                {
                    for ( const auto& it : trimlineWidgetsMap_ )
                    {
                        const auto widget = std::dynamic_pointer_cast<SplineTrimlineWidget>( it.second );
                        widget->setSplineControlStability( splineControlStability );
                    }
                }
            }
        }
    }
}

void ExportLazyPlugin::drawDialogContent_( ImGuiContext* ctx )
{
    const float menuScaling = MR::UI::scale();
    const float buttonWidth = ImGuiHelpers::calcItemWidth( 2 );
    const ImVec2 buttonSize( buttonWidth, 32 * menuScaling );

    if ( !isApplied_ )
    { // user changed something manually, reset preset selection
        exportSettingsPresetIndex_ = -1;
    }

    // Dropped the moment the mode goes off, whatever tab is open: the colouring is on the scene, not in a tab
    if ( !DeveloperModePlugin::isDeveloperModeEnabled() )
        modelRegionsView_.reset();

    const auto& jawPair = DataModel::getActiveJawPair();
    const auto caseType = jawPair ? jawPair->getCaseType() : Utils::CaseType::Invalid;
    const bool isOrtho = caseType == Utils::CaseType::Orthodontical;
    const bool isRetainer = caseType == Utils::CaseType::Retainer;

    struct Tab
    {
        std::string caption;
        std::function<void()> body;
    };
    std::vector<Tab> tabs;
    // Once a frame for the two tabs that ask: on the web the local one is a call into the browser
    const bool webStorageAvailable = isWebStorageAvailable();
    const bool localStorageAvailable = isLocalStorageAvailable();

    if ( !isFullInterface_() )
    {
        drawDoctorForm_( webStorageAvailable, localStorageAvailable );
        drawActionButtons_( webStorageAvailable, localStorageAvailable, false );
        return;
    }

    tabs.push_back(
        { s_tr( "Simple" ), [&] { drawSimpleTab_( buttonSize, webStorageAvailable, localStorageAvailable ); } } );
    // short caption: seven tabs share bar of fixed width
    if ( isOrtho || isRetainer )
        tabs.push_back( { s_tr( "Heal" ), [&] { drawHealTab_( buttonSize ); } } );
    if ( isOrtho )
        tabs.push_back( { s_tr( "Fillers" ), [&] { drawFillersTab_( buttonSize ); } } );
    if ( isOrtho || isRetainer )
        tabs.push_back( { s_tr( "Engraving" ), [&] { drawEngravingTab_( jawPair ); } } );
    tabs.push_back( { s_tr( "Trimline" ), [&] { drawTrimlineTab_( ctx ); } } );
    tabs.push_back( { s_tr( "Stages" ), [&] { drawStagesTab_( buttonSize ); } } );
    tabs.push_back( { s_tr( "Advanced" ), [&] { drawAdvancedTab_( buttonSize ); } } );

    std::vector<std::string> captions;
    captions.reserve( tabs.size() );
    for ( const auto& tab : tabs )
        captions.push_back( tab.caption );

    if ( SI::UI::beginTabBar( "##ExportTabs", captions ) )
    {
        for ( const auto& tab : tabs )
        {
            if ( SI::UI::beginTabItem( tab.caption.c_str() ) )
            {
                tab.body();
                SI::UI::endTabItem();
            }
        }

        SI::UI::endTabBar();
    }

    drawActionButtons_( webStorageAvailable, localStorageAvailable, true );
}

void ExportLazyPlugin::drawDoctorForm_( const bool webStorageAvailable, const bool localStorageAvailable )
{
    // The presets of the config as buttons, one of them on, two to a row; the bare printable model is a preset of
    // the full form
    SI::UI::sectionHeaderInline( _tr( "Models for Printing" ) );
    const auto& presetNames = getExportSettingsPresetsNames();
    const MR::Vector2f presetButtonSize{ ImGuiHelpers::calcItemWidth( 2 ), style_->buttonHeight() };
    const auto iconSize = SI::UI::buttonIconSize();
    // none is on after a change of the settings by hand, mostly in the full form: say what a press does to it
    const std::string changedTooltip = exportSettingsPresetIndex_ < 0
        ? s_tr( "The export settings were changed. Choosing a preset resets them to the preset's own." )
        : std::string{};
    const char* tooltip = changedTooltip.empty() ? nullptr : changedTooltip.c_str();
    int drawn = 0;
    for ( int i = 0; i < int( presetNames.size() ); ++i )
    {
        if ( presetNames[i] == EXPORT_PRESET_SIMPLE_PRINTABLE_MODEL )
            continue;
        if ( drawn++ % 2 == 1 )
            ImGui::SameLine();
        // the name of the config, translated, as the combo of the full form shows it
        const auto label = s_tr( presetNames[i].c_str() ) + "##DoctorPreset" + std::to_string( i );
        int chosen = exportSettingsPresetIndex_;
        const char* icon = sPresetIcon( presetNames[i] );
        const bool pressed = icon
            ? SI::UI::buttonIconicUniqueSvg(
                  SI::UI::ButtonType::Option, icon, iconSize, label.c_str(), presetButtonSize, chosen, i, tooltip )
            : SI::UI::buttonUnique( SI::UI::ButtonType::Option, label.c_str(), presetButtonSize, chosen, i, tooltip );
        if ( pressed && switchToPreset_( i ) )
            pipelineChanged_();
    }

    // the label is engraved on the gingiva of a model, which only these two case types print
    if ( const auto& jawPair = DataModel::getActiveJawPair(); jawPair &&
         ( jawPair->getCaseType() == Utils::CaseType::Orthodontical ||
           jawPair->getCaseType() == Utils::CaseType::Retainer ) )
        drawDoctorEngraving_();

    drawExportOptions_( webStorageAvailable, localStorageAvailable, false );
}

void ExportLazyPlugin::drawDoctorEngraving_()
{
    SI::UI::sectionHeaderInline( _tr( "Engraving" ) );

    // The text of the label on the gingiva put together from what the doctor ticks, in the order of the list, where
    // the full form has a field to write it in. What is ticked is read back from the text every frame
    struct Part
    {
        const char* key;
        const char* written; // how a tick writes it: the stages with their two digits stated
        std::string caption;
    };
    const std::vector<Part> parts = {
        { "CaseName", "${CaseName}", s_tr( "CaseName" ) },
        { "PatientInitials", "${PatientInitials}", s_tr( "Patient Initials" ) },
        { "Stage", "${Stage:02}", s_tr( "Stage number" ) },
        { "MaxStage", "${MaxStage:02}", s_tr( "Max stage number" ) },
        { "Jaw", "${Jaw}", s_tr( "Jaw" ) },
        { "JawLetter", "${JawLetter}", s_tr( "Jaw letter" ) } };
    std::string& text = currentPreset_.labelOnGingivaParams.text;
    std::vector<std::string> captions;
    std::vector<bool> checked;
    // each part as the text writes it now, with its format: a tick elsewhere keeps an account's ${Stage:03}
    std::vector<std::string> present;
    for ( const auto& part : parts )
    {
        captions.push_back( part.caption );
        // with or without a format: ${Stage} and ${Stage:02} are both the stage
        const std::string key = std::string( "${" ) + part.key;
        auto start = text.find( key + "}" );
        if ( start == std::string::npos )
            start = text.find( key + ":" );
        const auto end = start == std::string::npos ? std::string::npos : text.find( '}', start );
        // an unclosed one - "${Stage:02 ${CaseName}" - is not taken for the stage up to the brace of the next
        const bool closed = end != std::string::npos && text.find( "${", start + 2 ) >= end;
        present.push_back( closed ? text.substr( start, end - start + 1 ) : std::string{} );
        checked.push_back( !present.back().empty() );
    }

    // the combo takes what the button leaves of the row; the button is as wide as the longer of its two captions
    const std::vector<std::string> engraveCaptions = { s_tr( "Add Engrave" ), s_tr( "Remove Engrave" ) };
    const auto engraveLabel =
        engraveCaptions[hasStep_( ExportStepType::AddLabelToPrintableModelOnGingiva ) ? 1 : 0] + "##DoctorEngrave";
    const float buttonWidth = SI::UI::buttonWidth( SI::UI::ButtonType::Secondary, engraveCaptions );
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    ImGui::SetNextItemWidth( std::max( 0.f, ImGui::GetContentRegionAvail().x - buttonWidth - spacing ) );
    bool listOpen = false;
    if ( SI::UI::comboCheckboxes( "##DoctorEngraving", captions, checked, s_tr( "Not selected" ), &listOpen ) )
    {
        std::string built;
        for ( size_t i = 0; i < parts.size(); ++i )
            if ( checked[i] )
                built += ( built.empty() ? "" : " " ) + ( present[i].empty() ? parts[i].written : present[i] );
        text = built;
        engravingTextApplied_ = false;
        engravingTextChanged_ = true;
    }
    // The models are built again once the list is closed, not at every tick, and only while the label is on them
    if ( engravingTextChanged_ && !listOpen )
    {
        engravingTextChanged_ = false;
        if ( hasStep_( ExportStepType::AddLabelToPrintableModelOnGingiva ) )
            pipelineChanged_();
    }

    // Right-aligned: SameLine counts its offset from the window and not from the content, hence the cursor. Turns
    // the label on and off; nothing to engrave while nothing is ticked
    const float contentRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    ImGui::SameLine( contentRight - buttonWidth );
    const bool engraving = hasStep_( ExportStepType::AddLabelToPrintableModelOnGingiva );
    const std::string nothingTicked = !engraving && text.empty() ? s_tr( "Choose what to engrave first." ) : "";
    if ( SI::UI::button(
             SI::UI::ButtonType::Secondary, engraveLabel.c_str(), { buttonWidth, style_->buttonHeight() },
             _tr( "Engrave the chosen text on the gingiva of every printable model." ), nothingTicked.c_str() ) )
    {
        setStep_( ExportStepType::AddLabelToPrintableModelOnGingiva, !engraving );
        Logs::info( "Export: engraving on the gingiva {}", engraving ? "removed" : "added" );
        // the label comes onto the models or off them at once
        pipelineChanged_();
    }
}

// Drawn for every case type, so the ones that wear no aligner are told apart here - a retainer wears
// one as an orthodontical treatment does, and the generator knows nothing of the difference between them
void ExportLazyPlugin::drawAlignersSection_( const ImVec2& buttonSize )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;
    const auto caseType = jawPair->getCaseType();
    if ( caseType != Utils::CaseType::Orthodontical && caseType != Utils::CaseType::Retainer )
        return;

    // no heading of its own in the design: the sliders follow the export table and its matrices button
    const float alignerSlidersWidth = ImGuiHelpers::calcItemWidth( 2 );
    ImGui::SetNextItemWidth( alignerSlidersWidth );
    const auto thicknessAlignerLabel = s_tr( "Thickness" ) + "##Aligner";
    if ( SI::UI::slider( thicknessAlignerLabel.c_str(), currentPreset_.alignerParams.thickness, 0.5f, 1.f, "%.2f" ) )
    {
        isApplied_ = false;
    }

    ImGui::SetNextItemWidth( alignerSlidersWidth );
    const auto extraPosteriorThicknessLabel = s_tr( "Extra Posterior Thickness" ) + "##Aligner";
    if ( SI::UI::slider(
             extraPosteriorThicknessLabel.c_str(), currentPreset_.alignerParams.extraPosteriorThickness, 0.f, 1.f,
             "%.2f" ) )
    {
        isApplied_ = false;
    }

    bool needGenerateAligners = hasStep_( ExportStepType::GenerateAligner );
    const auto generateAlignersLabel = s_tr( "Generate" ) + "##Aligners";
    // over the whole width of the dialog, as in the design
    if ( SI::UI::pushButtonIconicSvg(
             SI::UI::ButtonType::Option, "export_generate_aligners.svg", SI::UI::buttonIconSize(),
             generateAlignersLabel.c_str(), { ImGui::GetContentRegionAvail().x, buttonSize.y }, needGenerateAligners ) )
    {
        setStep_( ExportStepType::GenerateAligner, needGenerateAligners );
        isApplied_ = false;
        setAlignerStagesForAllJaws_( needGenerateAligners );
    }
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Export aligner STL files for 3D printing." ) );
}
void ExportLazyPlugin::drawDialog( ImGuiContext* ctx )
{
    PluginParent::drawDialog( ctx );
}

void ExportLazyPlugin::preDraw_()
{
    if ( gingivaBaseEdits_.commitReleasedEdits() )
        if ( const auto& jawPair = DataModel::getActiveJawPair() )
            exportDataSupplier_->clearCachedData(
                currentPreset_.exportFilenamePrefixTemplate, listStagesAndJaws_( jawPair ), jawPair );
    if ( pendingSync_ != PendingSync::None )
    {
        // ordering a ProgressBar task while the previous one is still alive replaces a joinable std::thread =>
        // std::terminate
        if ( MR::ProgressBar::isOrdered() )
            return;
        const bool keepManualFillersOpen = pendingSync_ == PendingSync::StageSwitch;
        pendingSync_ = PendingSync::None;
        pipelineChanged_( {}, false, keepManualFillersOpen );
    }
}

bool ExportLazyPlugin::drawDialogAndCalculateCriticalViolations( float /*systemScale*/ )
{
    ImGui::BeginChild( "TableScrollArea", VIOLATION_TABLE_SIZE, true );
    MLHELPERS_FINALLY(ImGui::EndChild(););

    const bool hasCriticalViolation = std::any_of(
        violations_.begin(), violations_.end(),
        []( const iExportChecker::Violation& violation ) { return violation.critical; } );

    if ( ImGui::BeginTable( "ViolationTable##ExportLazyPlugin", 1, ImGuiTableFlags_RowBg ) )
    {
        MLHELPERS_FINALLY(ImGui::EndTable(););
        ImGui::PushStyleColor( ImGuiCol_TableRowBg, BACKGROUND_COLOR.getUInt32() );
        ImGui::PushStyleColor( ImGuiCol_TableRowBgAlt, ALT_BACKGROUND_COLOR.getUInt32() );
        if ( violations_.empty() )
        {
            ImGui::TableNextColumn();
            ImGui::PushStyleColor( ImGuiCol_Text, NO_VIOLATION_MESSAGE_COLOR.getUInt32() );
            ImGui::Text( "%s", _tr( "No Violations" ) );
            ImGui::PopStyleColor();
            ImGui::TableNextRow();
        }
        for ( const auto& violation : violations_ )
        {
            ImGui::TableNextColumn();
            const auto& color = violation.critical ? CRITICAL_VIOLATION_MESSAGE_COLOR : VIOLATION_MESSAGE_COLOR;
            ImGui::PushStyleColor( ImGuiCol_Text, color.getUInt32() );
            ImGui::Text( "%s", violation.description.c_str() );
            ImGui::PopStyleColor();
            ImGui::TableNextRow();
        }
        ImGui::PopStyleColor();
        ImGui::PopStyleColor();
    }

    return hasCriticalViolation;
}

void ExportLazyPlugin::exportVeneer_() const
{
    std::filesystem::path exportFolder = DataModel::Case::instance().getCasePath();
    if ( ( !std::filesystem::is_directory( exportFolder ) ) && ( std::filesystem::exists( exportFolder ) ) )
        exportFolder = exportFolder.parent_path();

    bool exportedAny = false;
    for ( const auto jawType : DataModel::getActiveJawTypes() )
    {
        auto data = std::dynamic_pointer_cast<DataModel::Veneer>(
            DataModel::getVeneer( DataModel::getActiveJawPair(), jawType )->clone() );
        if ( currentPreset_.coordinateSystem == DataModel::PrintableModelCoordinateSystem::XYBase )
        {
            CaseExport::convertToXYBase( data, DataModel::getActiveJawPair(), jawType );
        }
        else if ( currentPreset_.coordinateSystem == DataModel::PrintableModelCoordinateSystem::Global )
        {
            CaseExport::convertToGlobalCoordinates( data, DataModel::getActiveJawPair(), jawType );
        }

        auto baseName = PathUtils::pathToString( DataModel::Case::instance().getCaseFileName() );
        if ( baseName.empty() )
        {
            baseName = PathUtils::sanitizeFilename( DataModel::Case::instance().getCaseName() );
        }
        std::filesystem::path filename( baseName + "_Veneer_" + toString( jawType ) + ".stl" );

        // show save dialog here
        MR::FileParameters params;
        params.baseFolder = exportFolder;
        params.filters.push_back( { _tr( "STL File" ), "*.stl" } );
        params.fileName = PathUtils::pathToString( filename, false );

        auto exportFile = MR::saveFileDialog( params );
        if ( exportFile.empty() )
        {
            break;
        }
        if ( data->meshPtr() )
        {
            auto res = MR::MeshSave::toBinaryStl( *( data->meshPtr() ), exportFile );
            if ( !res.has_value() )
            {
                Logs::error(
                    "Failed to save veneer mesh; path: {}, error: {}", PathUtils::pathToString( exportFile ),
                    res.error() );
                break;
            }
            exportedAny = true;
        }
        MR::pushNotification(
            { .text = s_tr( "Case exported to file: " ) + PathUtils::pathToString( exportFile ),
              .type = MR::NotificationType::Info } );
        exportFolder = exportFile.parent_path();
    }

    if ( currentPreset_.openFolderAfterExport && exportedAny )
    {
        Platform::openFolderInFileExplorer( exportFolder );
    }
}

void ExportLazyPlugin::deleteData()
{
    DataModel::removeStages( DataModel::getActiveJawPair(), JawType::Upper );
    DataModel::removeStages( DataModel::getActiveJawPair(), JawType::Lower );
}

bool ExportLazyPlugin::exportAllowed_() const
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const auto& avalableJaws = DataModel::getActiveJawTypes();
    if ( jawPair->getCaseType() == Utils::CaseType::Veneer )
    {
        bool hasAnyVeneer = false;

        for ( const auto jawType : avalableJaws )
        {
            if ( ( hasAnyVeneer = bool( DataModel::getVeneer( jawPair, jawType ) ) ) )
                break;
        }

        return hasAnyVeneer;
    }

    return DataModel::checkPrintableModelExists( jawPair ).operator bool();
}

void ExportLazyPlugin::setupVisibility_( bool useDefault /*= false */ )
{
    bool exportExists = false;

    for ( const auto& jaw : DataModel::getActiveJaws() )
    {
        if ( jaw->find<DataModel::Stages>() )
        {
            exportExists = true;
            break;
        }
    }

    // if we have export data - show it, show default teeth otherwise
    bool showTeeth = useDefault ? true : !( exportExists );

    if ( const auto& activeJawPair = DataModel::getActiveJawPair() )
    {
        Visibility::setJawsVisible( true, activeJawPair );

        Visibility::setGingivaScansVisible( false, activeJawPair );
        Visibility::setJawScansVisible( false, activeJawPair );
        Visibility::setCrownsTreesVisible( false, activeJawPair );
        Visibility::setOriginalScansVisible( false, activeJawPair );
        Visibility::setArchesVisible( false, activeJawPair );

        Visibility::setGingivasVisible( showTeeth, activeJawPair );
        Visibility::setTeethTreesVisible( showTeeth, activeJawPair );
        Visibility::setPonticsTreesVisible( showTeeth, activeJawPair );

        for ( auto stage : DataModel::getStageMap( activeJawPair ) )
        {
            for ( auto child : stage.second->children() )
            {
                // EK: matrix is derived from the model, so do check first
                if ( const auto maybeMatrixObject = std::dynamic_pointer_cast<DataModel::PrintableMatrix>( child ) )
                {
                    maybeMatrixObject->setVisible( false );
                }
                else if ( const auto maybeModelObject = std::dynamic_pointer_cast<DataModel::PrintableModel>( child ) )
                {
                    maybeModelObject->setVisible( !useDefault );
                }

                if ( const auto maybeAligner = std::dynamic_pointer_cast<DataModel::Aligner>( child ) )
                {
                    maybeAligner->setVisible( true );
                }
            }
        }
    }
}

void ExportLazyPlugin::syncExportDataVisibility_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
    {
        Logs::error( "Jaw pair not exists" );
        return;
    }
    for ( const auto& exportedStageObject : DataModel::getStageMap( jawPair ) )
    {
        exportedStageObject.second->setVisible( false );
    }
    resetTrimlineWidgets_();
    const auto activeStageMap =
        DataModel::getStageMap( jawPair, JawType::Unknown, DataModel::StageController::instance().getActive().index );
    for ( const auto& exportedStageObject : activeStageMap )
    {
        exportedStageObject.second->setVisible( true );
        for ( auto& child : exportedStageObject.second->children() )
        {
            // EK: matrix is derived from the model, so do check first
            if ( const auto maybeMatrixObject = std::dynamic_pointer_cast<DataModel::PrintableMatrix>( child ) )
            {
                maybeMatrixObject->setVisible( false );
            }
            else if ( const auto maybeModelObject = std::dynamic_pointer_cast<DataModel::PrintableModel>( child ) )
            {
                if ( const auto& trimline = maybeModelObject->getTrimline(); !trimline.empty() )
                {
                    auto trimlineWidget = createTrimlineWidget_( maybeModelObject );
                    const auto onContourChangedCustomCallback =
                        [this, trimlineWidget, maybeModelObject, stageAndJaw = exportedStageObject.first]( bool )
                    {
                        auto trimline = trimlineWidget->get();
                        maybeModelObject->setTrimline( std::move( trimline ) );
                        isApplied_ = false;

                        // Saved with the case, so the pipeline keeps this contour in later sessions too.
                        maybeModelObject->setTrimlineEdited( true );
                        changedTrimlinesMap_[stageAndJaw] = true;
                    };
                    trimlineWidget->start(
                        maybeModelObject, &trimline, false, onContourChangedCustomCallback,
                        []( const std::shared_ptr<MR::VisualObject>& ) { return false; } );
                    trimlineWidgetsMap_[exportedStageObject.first] = trimlineWidget;
                    applyTrimlineVisibilityForJaw_( exportedStageObject.first.jawType );
                }
            }

            if ( const auto exportAligner = std::dynamic_pointer_cast<DataModel::Aligner>( child ) )
            {
                exportAligner->setVisible( true );
            }
        }
    }
}

void ExportLazyPlugin::removePassiveStagesData_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;

    std::vector<StageAndJaw> passiveStagesAndJaws;
    for ( const JawType jawType : existingJawTypes_ )
    {
        for ( int stageIndex = 0; stageIndex <= maxStageIndex_; ++stageIndex )
        {
            const StageAndJaw stageAndJaw{ stageIndex, jawType };
            if ( !DataModel::isPassiveStage( stageAndJaw ) )
                continue;

            passiveStagesAndJaws.push_back( stageAndJaw );
            DataModel::removePrintableModel( jawPair, stageAndJaw );
            DataModel::removePrintableMatrix( jawPair, stageAndJaw );
            DataModel::removeAligner( jawPair, stageAndJaw );
            DataModel::removeFillers( jawPair, stageAndJaw );
        }
    }

    if ( passiveStagesAndJaws.empty() )
        return;

    exportDataSupplier_->clearCachedData( currentPreset_.exportFilenamePrefixTemplate, passiveStagesAndJaws, jawPair );

    for ( const auto& stageAndJaw : passiveStagesAndJaws )
    {
        const auto widgetIt = trimlineWidgetsMap_.find( stageAndJaw );
        if ( widgetIt == trimlineWidgetsMap_.end() )
            continue;

        widgetIt->second->stop();
        trimlineWidgetsMap_.erase( widgetIt );
    }
}

std::vector<StageAndJaw> ExportLazyPlugin::listStagesAndJaws_(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int stageIndex, JawType jawType ) const
{
    auto caseType = DataModel::getActiveJawPair()->getCaseType();
    if ( caseType == Utils::CaseType::Retainer )
    {
        return DataModel::listStagesAndJaws( jawPair, jawType, 0, 0 );
    }
    // from first to last stage by default
    int firstStageIndex = 1;
    int lastStageIndex = DataModel::StageController::instance().getFinal().index;
    if ( currentPreset_.processZeroStage )
    { // if we need to process 0 stage
        firstStageIndex = 0;
    }
    if ( stageIndex >= 0 )
    { // if we need to process only one stage
        lastStageIndex = firstStageIndex = stageIndex;
        if ( stageIndex == 0 && !currentPreset_.processZeroStage )
        { // if we need to process 0 stage but it is disabled
            return {};
        }
    }
    std::vector<StageAndJaw> stagesAndJaws =
        DataModel::listStagesAndJaws( jawPair, jawType, firstStageIndex, lastStageIndex );

    if ( currentPreset_.skipPassiveStages )
    {
        std::erase_if( stagesAndJaws, []( const StageAndJaw& sj ) { return DataModel::isPassiveStage( sj ); } );
    }

    std::erase_if(
        stagesAndJaws,
        [&]( const StageAndJaw& sj )
        {
            auto isEnabled = []( const auto& map, JawType jaw, int stageIndex ) -> bool
            {
                if ( stageIndex < 0 )
                    return false;

                const auto it = map.find( jaw );
                if ( it == map.end() )
                    return false;

                const auto idx = static_cast<size_t>( stageIndex );
                const auto& v = it->second;
                if ( idx >= v.size() )
                    return false;

                return v[idx];
            };

            const bool model = isEnabled( printableModelsToExportStagesMap_, sj.jawType, sj.stageIndex );
            const bool matrix = isEnabled( printableMatricesToExportStagesMap_, sj.jawType, sj.stageIndex );

            return !model && !matrix;
        } );

    return stagesAndJaws;
}

void ExportLazyPlugin::trimlineRebuild_(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const TRIMLINE_USER_POINTS_TYPE trimlineType )
{
    resetTrimlineWidgets_();
    const auto tasks = listStagesAndJaws_( jawPair, DataModel::StageController::instance().getActive().index );
    if ( tasks.empty() )
    {
        Logs::error( "No stages and jaws to process (trimlineRebuild_)" );
        return;
    }
    // Only invalidate cached trimlines for the stages we are about to recompute.
    exportDataSupplier_->clearStoredTrimlines( tasks );

    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Rebuilding trimline" ),
        [this, jawPair, tasks, trimlineType]()
        {
            std::map<StageAndJaw, bool> resultsMap;
            for ( const auto& task : tasks )
            {
                MR::ProgressBar::nextTask(
                    fmt::format( f_tr( "{} jaw, stage {}" ), toString( task.jawType ), task.stageIndex ).c_str() );

                if ( const auto printableModel = DataModel::getPrintableModel( jawPair, task ) )
                {
                    bool trimlineUpdated = false;
                    if ( trimlineType == TRIMLINE_USER_POINTS_TYPE::BASIC )
                    {
                        Logs::trace( "ExportLazyPlugin::trimlineRebuild_: doing basic trimline" );
                        trimlineUpdated = CaseExport::computeAndSetPrintableModelTrimline(
                            jawPair, task, printableModel, trimlineType, currentPreset_.scallopedTrimlineParams );
                    }
                    else if ( trimlineType == TRIMLINE_USER_POINTS_TYPE::SCALLOPED )
                    {
                        Logs::trace( "ExportLazyPlugin::trimlineRebuild_: doing Scalloped trimline" );
                        trimlineUpdated = CaseExport::computeAndSetPrintableModelTrimline(
                            jawPair, task, printableModel, trimlineType, currentPreset_.scallopedTrimlineParams );
                    }
                    else if ( trimlineType == TRIMLINE_USER_POINTS_TYPE::SCALLOPED_BY_DIRS )
                    {
                        Logs::trace( "ExportPlugin::trimlineRebuild_: doing Scalloped trimline (SCALLOPED_BY_DIRS)" );
                        trimlineUpdated = CaseExport::computeAndSetPrintableModelTrimline(
                            jawPair, task, printableModel, trimlineType, currentPreset_.scallopedTrimlineParams );
                    }
                    else if ( trimlineType == TRIMLINE_USER_POINTS_TYPE::SCALLOPED_BY_TEETH )
                    {
                        Logs::trace( "ExportPlugin::trimlineRebuild_: doing Scalloped trimline (SCALLOPED_BY_TEETH)" );
                        trimlineUpdated = CaseExport::computeAndSetPrintableModelTrimline(
                            jawPair, task, printableModel, trimlineType, currentPreset_.scallopedTrimlineParams );
                    }
                    else if ( trimlineType == TRIMLINE_USER_POINTS_TYPE::SCALLOPED_BY_MARKED_PRINTABLE_MODEL )
                    {
                        Logs::trace(
                            "ExportPlugin::trimlineRebuild_: doing Scalloped trimline (SCALLOPED_BY_MARKED_PRINTABLE_MODEL)" );
                        trimlineUpdated = CaseExport::computeAndSetPrintableModelTrimline(
                            jawPair, task, printableModel, trimlineType, currentPreset_.scallopedTrimlineParams );
                    }
                    else if ( trimlineType == TRIMLINE_USER_POINTS_TYPE::SCALLOPED_PARAMETRISED )
                    {
                        Logs::trace(
                            "ExportPlugin::trimlineRebuild_: doing Scalloped trimline (SCALLOPED_BY_MARKED_PRINTABLE_MODEL)" );
                        trimlineUpdated = CaseExport::computeAndSetPrintableModelTrimline(
                            jawPair, task, printableModel, trimlineType, currentPreset_.scallopedTrimlineParams );
                    }
                    else
                    {
                        Logs::error(
                            "ExportLazyPlugin::trimlineRebuild_: unexpected option for trimlineType {}",
                            int( trimlineType ) );
                        assert( false );
                        break;
                    }
                    // Rebuild hands the contour back to the pipeline, so both hand-moved flags go.
                    if ( trimlineUpdated )
                    {
                        printableModel->setTrimlineEdited( false );
                        changedTrimlinesMap_[task] = false;
                    }

                    resultsMap[task] = trimlineUpdated;
                }
                if ( MR::ProgressBar::isCanceled() )
                {
                    resultsMap.clear();
                    break;
                }
            }
            return [this, jawPair, resultsMap]()
            {
                if ( MR::ProgressBar::isCanceled() )
                {
                    Logs::info( "Canceled" );
                    return;
                }

                bool anyRebuildFailed = false;
                for ( const auto& it : resultsMap )
                {
                    const auto& task = it.first;
                    const bool trimlineUpdated = it.second;

                    if ( !trimlineUpdated )
                        anyRebuildFailed = true;

                    if ( trimlineUpdated )
                    {
                        if ( const auto printableModel = DataModel::getPrintableModel( jawPair, task ) )
                        {
                            auto trimlineWidget = createTrimlineWidget_( printableModel );
                            const auto onContourChangedCustomCallback =
                                [this, trimlineWidget, printableModel, task]( bool )
                            {
                                auto trimLine = trimlineWidget->get();
                                printableModel->setTrimline( std::move( trimLine ) );
                                isApplied_ = false;

                                // Same as the widget set up on entry: an edit here has to outlive the export too.
                                printableModel->setTrimlineEdited( true );
                                changedTrimlinesMap_[task] = true;
                            };
                            const auto trimline = printableModel->getTrimline();
                            trimlineWidget->start( printableModel, &trimline, false, onContourChangedCustomCallback );
                            trimlineWidgetsMap_[task] = trimlineWidget;
                            applyTrimlineVisibilityForJaw_( task.jawType );
                        }
                    }
                }

                if ( anyRebuildFailed )
                {
                    // computeAndSetPrintableModelTrimline failed for at least one stage. Most often this
                    // happens when the on-screen PM was previously replaced by a hollow version through
                    // Apply All (Hollow + Heal): regions.inner covers most faces, allowedRegion shrinks
                    // to (near-)empty, every findProjection inside collectPoints fails, and the trimline
                    // can't be built. Fall back to running the export pipeline (Apply All semantics) —
                    // its setTrimline lambda restores the trimline points from the supplier cache and
                    // the regular widget-setup path recreates the trimline visualization, exactly as the
                    // user experiences when they manually press Apply All to recover.
                    Logs::warn(
                        "trimlineRebuild_: rebuild failed for at least one stage; running pipelineChanged_ "
                        "as Apply-All-equivalent fallback to restore trimline visualization." );
                    pipelineChanged_( {} );
                }
            };
        },
        int( tasks.size() ) );
}

void ExportLazyPlugin::visibilityOnEnable_()
{
    setupVisibility_();
    syncExportDataVisibility_();
}

void ExportLazyPlugin::connectDataOnEnable_()
{
    // subscribe on events to track teeth pos changes
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            // this signal may be obtained from not main thread (for example when stage player is playing)
            // should sync data in main thread in preDraw_ this code fix SI-1095: application crashes after
            // several times player playbacks
            if ( event.type() == Event::Type::StageChanged && !DataModel::StageController::instance().isPlaying() )
            {
                // Bite jump stage keeps the index of the final one, so entering and leaving it reports a
                // stage change where nothing exported moved: the jump is between the jaws, printable
                // models of each are without it
                const auto eventData = reinterpret_cast<EventDataStageChanged*>( event.data() );
                const bool sameStage =
                    eventData && eventData->oldStage == DataModel::StageController::instance().getActive();
                if ( !sameStage )
                    pendingSync_ = PendingSync::StageSwitch;
            }
            if ( event.type() == Event::Type::DentalGeometryChanged )
            {
                if ( const auto eventData = reinterpret_cast<EventDataDentalGeometryChanged*>( event.data() ) )
                {
                    updateTrimline_( eventData->dentalMeshObject );
                }
            }
            if ( event.type() == Event::Type::CaseClosed || event.type() == Event::Type::JawPairChanged )
            {
                exportDataSupplier_.reset();
                // Trimline visibility persists across stages by design, but not across cases: the next
                // case may have no control to bring a hidden trimline back.
                showTrimlineUpper_ = true;
                showTrimlineLower_ = true;
            }

            if ( event.type() == Event::Type::ManualFillerChanged )
            {
                isApplied_ = false;
            }
        } );
}

int ExportLazyPlugin::getDefaultTrimlinePresetIndex_(
    const std::vector<DataModel::ScallopedTrimlineParams>& presets ) const
{
    assert( !presets.empty() );
    const auto defaultPresetName = MLHelpers::getConfig<std::string, "clinical.Export.DefaultTrimLinePreset">();
    const auto it = std::find_if(
        presets.begin(), presets.end(), [&]( const auto& preset ) { return preset.name == defaultPresetName; } );
    if ( it == presets.end() )
    {
        Logs::error(
            "Default trimline preset '{}' (clinical.Export.DefaultTrimLinePreset) not found in "
            "clinical.Export.TrimlinePresets; falling back to '{}'",
            defaultPresetName, presets.front().name );
        return 0;
    }
    return static_cast<int>( std::distance( presets.begin(), it ) );
}

bool ExportLazyPlugin::onSmilePluginEnable_()
{
    // Export plugin does heavy calculations on each stage switch,
    // that is why we only switch active stage on mouse release
    if ( const auto stagePlayerPlugin = StagePlayerPlugin::instance() )
        stagePlayerPlugin->setSwitchStageOnMouseRelease( true );

    const auto& jawPair = DataModel::getActiveJawPair();

    fixtureBaseDefaultTried_ = false;
    fontNames_ = Utils::Platform::listFontFiles();

    fillersSetup_ = makeDefaultFillersSetup( jawPair );
    drawFillerRangeEditorState_ = {};

    changedTrimlinesMap_ = makeDefaultChangedTrimlinesMap( jawPair );

    deleteData();

    currentPreset_.scallopedTrimlineParams = jawPair->getScallopedTrimlineParams();
    bool isTrimlinePresetEmpty = currentPreset_.scallopedTrimlineParams.toothMiddleOffsetsLingual.empty() &&
        currentPreset_.scallopedTrimlineParams.toothMiddleOffsetsBuccal.empty() &&
        currentPreset_.scallopedTrimlineParams.interproximalOffsetsLingual.empty() &&
        currentPreset_.scallopedTrimlineParams.interproximalOffsetsBuccal.empty();

    if ( isTrimlinePresetEmpty ) // jawPair contains empty parameters
    {
        const auto trimlinePresets = getTrimlinePresets();
        if ( !trimlinePresets.empty() )
        {
            selectedScallopedTrimlinePreset_ = getDefaultTrimlinePresetIndex_( trimlinePresets );
            currentPreset_.scallopedTrimlineParams = trimlinePresets[selectedScallopedTrimlinePreset_];
        }
    }

    savedModels_ = getSavedModel();
    currentPreset_.openFolderAfterExport = MLHelpers::getConfig<bool, "technical.Export.openFileDialogAfterExport">();
    currentPreset_.closeCaseAfterExport = MLHelpers::getConfig<bool, "technical.Export.closeCaseAfterExport">();
    saveCaseSummaryHtml_ = MLHelpers::getConfig<bool, "technical.Export.saveCaseSummaryHtml">();
#ifdef EMSCRIPTEN
    // unable to open case folder into EMSCRIPTEN for now.
    currentPreset_.openFolderAfterExport = false;
#endif // EMSCRIPTEN

    violations_ = checkViolations();
    pendingSync_ = PendingSync::None;

    useSplinesTrimlineInterpolation_ =
        MLHelpers::getConfig<bool, "technical.Export.TrimlineOptions.UseSplinesTrimlineInterpolation">();

    addPrintableMatricesColumnToExportTable_ =
        MLHelpers::getConfig<bool, "technical.Export.DoAddPrintableMatricesColumnToExportTable">();
    selectMatrixStagesWithNewAdditiveAttachmentsOnEnable_ =
        MLHelpers::getConfig<bool, "technical.Export.DoSelectPrintableMatrixStagesWithNewAdditiveAttachments">();
    addAlignersColumnToExportTable_ = MLHelpers::getConfig<bool, "technical.Export.DoAddAlignersColumnToExportTable">();

    DataModel::lockRevision(
        DataModel::getActiveJawPair(), MLHelpers::getConfig<bool, "technical.Export.lockTreatmentPlanOnExport">() );
    if ( jawPair )
    {
        switch ( jawPair->getCaseType() )
        {
        case Utils::CaseType::Orthodontical:
            break;
        case Utils::CaseType::Retainer:
            currentPreset_.processZeroStage = true;
            break;
        case Utils::CaseType::Veneer:
            break;
        default:
            Logs::error( "Unknown case type" );
            return false;
            break;
        }

        currentPreset_.trimlineTypeActive = jawPair->getTrimlineUserPointsType();
    }

    existingJawTypes_ = DataModel::getActiveJawTypes();

    exportDataSupplier_ = std::make_unique<ExportDataSupplier>();
    fillerTransformPredefines_["Default"] =
        MLHelpers::getConfig<CaseExport::FillerTransforms, "clinical.Export.FillerPresets.Default">();
    fillerTransformPredefines_["Full"] =
        MLHelpers::getConfig<CaseExport::FillerTransforms, "clinical.Export.FillerPresets.Full">();
    fillerTransformPredefines_["Trapezoid"] =
        MLHelpers::getConfig<CaseExport::FillerTransforms, "clinical.Export.FillerPresets.Trapezoid">();
    fillerTransformPredefines_["Low"] =
        MLHelpers::getConfig<CaseExport::FillerTransforms, "clinical.Export.FillerPresets.Low">();
    if ( exportSettingsPresetIndex_ == std::numeric_limits<int>::min() )
    {
        if ( switchToPreset_( 0 ) )
        {
            isApplied_ = true;
        }
    }

    createFixtureBaseObjs_( jawPair );

    GingivaDeformPlugins::enable( false );

    {
        maxStageIndex_ = DataModel::StageController::instance().getFinal().index;

        for ( const JawType jawType : existingJawTypes_ )
        {
            printableModelsToExportStagesMap_.emplace( jawType, std::vector<bool>( maxStageIndex_ + 1, true ) );

            if ( addPrintableMatricesColumnToExportTable_ )
            {
                printableMatricesToExportStagesMap_.emplace( jawType, std::vector<bool>( maxStageIndex_ + 1, false ) );
            }

            if ( addAlignersColumnToExportTable_ )
            {
                alignersToExportStagesMap_.emplace( jawType, std::vector<bool>( maxStageIndex_ + 1, false ) );
            }
        }

        if ( selectMatrixStagesWithNewAdditiveAttachmentsOnEnable_ )
        {
            selectMatrixStagesWithNewAdditiveAttachments_();
        }
    }

    if ( ExportApproval::onExportEntered( "Export" ) )
        HelpersUI::ImGuiShowModalDialog(
            HelpersUI::ModalDialogType::Warning, {}, ExportApproval::getUnapprovedWarning() );

    return true;
}

void ExportLazyPlugin::switchStageOnEnable_()
{
    auto& stageController = DataModel::StageController::instance();
    auto caseType = DataModel::getActiveJawPair()->getCaseType();
    if ( caseType == Utils::CaseType::Retainer )
    {
        if ( !stageController.isInitialActive() )
        {
            (void)stageController.switchTo( stageController.getInitial() );
        }
    }
    else if ( !stageController.isFinalActive() )
    {
        (void)stageController.switchTo( stageController.getFinal() ); // TODO: process potential error
    }
    // last word on purpose: the switchTo above already reported a stage change through the handler
    pendingSync_ = PendingSync::EnterExport;
}

void ExportLazyPlugin::switchStageOnDisable_()
{
    auto& stageController = DataModel::StageController::instance();
    if ( !stageController.isInitialActive() )
    {
        (void)stageController.switchTo( stageController.getInitial() ); // TODO: process potential error
    }
}

void ExportLazyPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

void ExportLazyPlugin::visibilityOnDisable_()
{
    setupVisibility_( true );
}

void ExportLazyPlugin::resetTrimlineWidgets_()
{
    for ( const auto& it : trimlineWidgetsMap_ )
    {
        const auto& widget = it.second;
        widget->stop();
    }
    trimlineWidgetsMap_.clear();
}

std::shared_ptr<IPointInterpolationWidget> ExportLazyPlugin::createTrimlineWidget_(
    const std::shared_ptr<DataModel::PrintableModel>& printableModel ) const
{
    if ( !useSplinesTrimlineInterpolation_ )
        return std::make_shared<ContourWidget>();

    auto splineTrimlineWidget = std::make_shared<SplineTrimlineWidget>();
    splineTrimlineWidget->setAllowedRegion(
        TrimlineExportUtils::getPrintableModelAllowedRegionForTrimline( printableModel ) );
    splineTrimlineWidget->setProjectInterpolationOntoMeshFlag( currentPreset_.projectSplineTrimlineOntoMesh );
    splineTrimlineWidget->setInterpolateNormalsFromKeyPointsFlag( currentPreset_.interpolateNormalsByKeyPoints );
    splineTrimlineWidget->setForceUpdateWithProjection( currentPreset_.forceUpdateTrimlineInCaseOfProjection );
    splineTrimlineWidget->setNormalAveragingHops( currentPreset_.trimlineNormalAveragingHops );
    splineTrimlineWidget->setNormalSmoothingWindow( currentPreset_.trimlineNormalSmoothingWindow );
    splineTrimlineWidget->setTrimlineNormalLimits( currentPreset_.trimlineNormalAngleLimits );
    // SI-3474: keep the "Show Trimline Normals" visual state consistent across re-creation.
    splineTrimlineWidget->setNormalsShown( showTrimlineNormals_ );
    if ( printableModel && printableModel->getBasis() )
        splineTrimlineWidget->setUpDirection( printableModel->getBasis()->occlusalDir );
    return splineTrimlineWidget;
}

void ExportLazyPlugin::applyTrimlineVisibilityForJaw_( JawType jaw )
{
    const auto mask = trimlineShownForJaw_( jaw ) ? MR::ViewportMask::all() : MR::ViewportMask{};
    for ( auto& [key, widget] : trimlineWidgetsMap_ )
        if ( key.jawType == jaw && widget )
            widget->setVisibilityMask( mask );
}

void ExportLazyPlugin::updateTrimline_( const DataModel::DentalMeshObject* dentalMeshObject )
{
    if ( const auto printableModel = dynamic_cast<const DataModel::PrintableModel*>( dentalMeshObject ) )
    {
        for ( const auto& it : trimlineWidgetsMap_ )
        {
            const auto& widget = it.second;
            if ( widget->getObject().get() == printableModel )
            {
                const auto trimline = printableModel->getTrimline();
                widget->update( &trimline );
            }
        }
    }
}

bool ExportLazyPlugin::onSmilePluginDisable_()
{
    gingivaBaseEdits_.commitPendingEdits();
    violations_.clear();
    modelRegionsView_.reset();
    resetTrimlineWidgets_();
    deleteData();
    if ( exportDataSupplier_ )
    {
        // Gingiva is rebuilt after deinit thread is done, not beside it (SI-4255)
        exportDataSupplier_->deinitExternalStorages(
            [this]()
            {
                exportDataSupplier_.reset();
                GingivaDeformPlugins::enable( true );
            } );
    }
    else
        GingivaDeformPlugins::enable( true );

    resetFixtureBaseObjs_();
    if ( currentPreset_.fixtureBaseSettings )
        currentPreset_.fixtureBaseSettings->placementOffsets = CaseExport::getDefaultFixtureBasePlacementOffsets();

    if ( auto manualFillersPlugin = ManualFillersPlugin::instance() )
    {
        manualFillersPlugin->enable( false );
    }

    maxStageIndex_ = 0;
    printableModelsToExportStagesMap_.clear();
    printableMatricesToExportStagesMap_.clear();
    alignersToExportStagesMap_.clear();

    if ( const auto stagePlayerPlugin = StagePlayerPlugin::instance() )
        stagePlayerPlugin->setSwitchStageOnMouseRelease( false );

    return true;
}

void ExportLazyPlugin::pipelineChanged_(
    std::function<void( std::shared_ptr<ExportContext> context )> callback, const bool toTargetStorage /*= false*/,
    const bool keepManualFillersOpen /*= false*/ )
{
    isApplied_ = true;
    engravingTextApplied_ = true;

    bool restoreManualFillers = false;
    if ( auto manualFillersPlugin = ManualFillersPlugin::instance() )
    {
        restoreManualFillers = keepManualFillersOpen && manualFillersPlugin->isEnabled();
        if ( restoreManualFillers )
            manualFillersPlugin->keepStateOnNextReopen();
        manualFillersPlugin->enable( false );
    }

    UpdateExportSettingsTask task;
    task.jawPair = DataModel::getActiveJawPair();
    task.callback = [this, callback, restoreManualFillers]( std::shared_ptr<ExportContext> context )
    {
        setupVisibility_();
        syncExportDataVisibility_();

        // reopened after setupVisibility_ so that the editor re-applies its own view over the rebuilt models
        if ( restoreManualFillers )
        {
            if ( auto manualFillersPlugin = ManualFillersPlugin::instance() )
                manualFillersPlugin->enable( true );
        }

        auto runCallbackOnSuccess = [this, context, callback]()
        {
            if ( context->broken )
            {
                isApplied_ = false;
            }
            else if ( callback )
            {
                callback( context );
            }
        };

        if ( context->error )
        {
            // the full error is in the log; a full quota is what the user can do something about
            const std::string errorStr = context->error->find( IndexedDB::QUOTA_EXCEEDED_ERROR ) != std::string::npos
                ? s_tr(
                      "There is not enough browser storage. Let the exports in other tabs finish, or free some disk "
                      "space, and try again." )
                : context->error.value();
            MR::CommandLoop::appendCommand(
                [errorStr, runCallbackOnSuccess]()
                {
                    HelpersUI::ImGuiShowModalDialog(
                        HelpersUI::ModalDialogType::Ok, s_tr( "Export error" ), s_tr( "Export stopped. " ) + errorStr,
                        [runCallbackOnSuccess]() { runCallbackOnSuccess(); } );
                } );
        }
        else if ( !context->failedModels.empty() || context->caseSummaryFailed )
        {
            std::vector<std::string> texts;
            if ( !context->failedModels.empty() )
                texts = makeFailedModelsSummary( context->failedModels );
            if ( context->caseSummaryFailed )
                texts.push_back( s_tr( "The case summary was not saved. See the log for details." ) );
            MR::CommandLoop::appendCommand(
                [texts = std::move( texts ), runCallbackOnSuccess]()
                {
                    HelpersUI::ImGuiShowModalDialog(
                        { .dialogType = HelpersUI::ModalDialogType::Ok,
                          .name = s_tr( "Export incomplete" ),
                          .texts = texts,
                          .okYesCallback = [runCallbackOnSuccess]() { runCallbackOnSuccess(); } } );
                } );
        }
        else
        {
            runCallbackOnSuccess();
        }
    };

    task.toTargetStorage = toTargetStorage;
    task.useLocalTargetStorage = useLocalTargetStorage_();
    task.saveCaseSummaryHtml = saveCaseSummaryHtml_;
    const auto targetStagesAndJaws = toTargetStorage
        ? listStagesAndJaws_( DataModel::getActiveJawPair() )
        : listStagesAndJaws_( DataModel::getActiveJawPair(), DataModel::StageController::instance().getActive().index );
    for ( const auto& stageAndJaw : targetStagesAndJaws )
    {
        task.targets.emplace( stageAndJaw, getExportSettings_( stageAndJaw ) );
    }
    exportDataSupplier_->updateExportDataAsync( currentPreset_.exportFilenamePrefixTemplate, std::move( task ) );
}

void ExportLazyPlugin::startExport_()
{
    // The charge is asynchronous, so the plugin may have been closed while it was in flight.
    if ( !isEnabled() )
    {
        Logs::warn( "Export plugin was closed while the export was being charged, the export is not started" );
        return;
    }

    const auto jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;

    if ( jawPair->getCaseType() == Utils::CaseType::Veneer )
    {
        exportVeneer_();
        return;
    }

    cutRootsIfNeededThen_(
        []()
        {
            if ( const auto plugin = instance() )
                plugin->pipelineChangedForFinalExport_();
        } );
}

void ExportLazyPlugin::applyAll_()
{
    pipelineChanged_();

    changedTrimlinesMap_ = makeDefaultChangedTrimlinesMap( DataModel::getActiveJawPair() );

    doShowFixtureBase_ = false;
    changeFixtureBaseObjsVisibility_();
}

bool ExportLazyPlugin::isRootsCutEnabled_() const
{
    if ( !currentPreset_.cutTeethRootsByGingivaEnabled )
        return false;

    // the veneer export goes its own way and never reaches the cut, so it must not be confirmed for it either
    const auto jawPair = DataModel::getActiveJawPair();
    return jawPair && jawPair->getCaseType() != Utils::CaseType::Veneer;
}

void ExportLazyPlugin::confirmRootsCutIfNeeded_( std::function<void()> onConfirmed )
{
    if ( !isRootsCutEnabled_() )
    {
        onConfirmed();
        return;
    }

    // the option can also come from a saved preset, and nothing is charged until it is confirmed
    HelpersUI::ImGuiShowModalDialog(
        { .dialogType = HelpersUI::ModalDialogType::YesNo,
          .name = s_tr( "Cut Roots By Gingiva" ),
          .texts = { s_tr(
              "Teeth roots will be reshaped to stay under the gingiva. Undo is possible until the case is saved, after that the roots can only be brought back by attaching CT roots again. Continue?" ) },
          .okYesCallback = std::move( onConfirmed ) } );
}

void ExportLazyPlugin::applyAllWithRootsCut_()
{
    cutRootsIfNeededThen_(
        []()
        {
            if ( const auto plugin = instance() )
                plugin->applyAll_();
        } );
}

void ExportLazyPlugin::cutRootsIfNeededThen_( const std::function<void()>& onReady )
{
    const auto plugin = instance();
    if ( !plugin )
        return;

    if ( !plugin->isRootsCutEnabled_() )
    {
        onReady();
        return;
    }

    startRootsCut_( onReady );
}

void ExportLazyPlugin::startRootsCut_( const std::function<void()>& onReady )
{
    CutRootsByGingivaPlugin::order(
        [onReady]( const MR::Expected<void>& result )
        {
            if ( !result )
            {
                Logs::warn(
                    "Cutting roots by gingiva did not succeed, the export is not continued with the old roots" );
                return;
            }
            rebuildAfterRootsCut_( onReady );
        } );
}

void ExportLazyPlugin::rebuildAfterRootsCut_( const std::function<void()>& onReady )
{
    // the plugin could have been closed while the roots were being cut
    const auto plugin = instance();
    if ( !plugin )
        return;

    const auto jawPair = DataModel::getActiveJawPair();
    // the export settings have not changed, but the teeth did, so the cached models must not be reused
    plugin->exportDataSupplier_->invalidateCachedSettings( plugin->listStagesAndJaws_( jawPair ) );
    // the stored trimlines are kept on purpose: the cut moves the root only, the crown and the marginline stay put
    onReady();
}

void ExportLazyPlugin::pipelineChangedForFinalExport_()
{
    pipelineChanged_(
        [this]( std::shared_ptr<ExportContext> context )
        {
            if ( context->canceled )
            {
                return;
            }
            const bool closeCaseAfterExport = currentPreset_.closeCaseAfterExport;
            const auto finishExportFunc = [this, closeCaseAfterExport]( const std::function<void()>& cb = {} )
            {
                MR::CommandLoop::appendCommand(
                    [this, cb, closeCaseAfterExport]()
                    {
                        exportDataSupplier_->deinitExternalStorages(
                            [this, cb, closeCaseAfterExport]()
                            {
                                exportDataSupplier_.reset();
                                MR::CommandLoop::appendCommand(
                                    [this, cb, closeCaseAfterExport]()
                                    {
                                        if ( !closeCaseAfterExport )
                                        {
                                            Logs::info(
                                                "Keep case opened after Export Plugin finish "
                                                "(Close Case After Export is off)" );
                                            if ( !enable( false ) )
                                            {
                                                // a close dialog is up; it runs the callback once the plugin closes
                                                setCallbackAfterDisable( cb );
                                                return;
                                            }
                                            if ( cb )
                                            {
                                                cb();
                                            }
                                            return;
                                        }

                                        Logs::info( "Close case after Export Plugin finish" );

                                        DataModel::Case::instance().lock( false );

                                        PluginsManager::disableAllPlugins(
                                            [cb]()
                                            {
                                                // saved and closed with the status DONE behind one progress dialog;
                                                // a save that failed closes the case all the same once its error is
                                                // read, as it always did
                                                CaseManagement::saveAndCloseCaseWithProgress(
                                                    { .saveViewerPreviewFile =
                                                          CaseManagement::isSaveViewerPreviewFileEveryCaseSaving(),
                                                      .previews = CaseManagement::Previews::OnSave },
                                                    true, CaseManagement::CaseStatus::DONE, cb,
                                                    [cb]( const std::string& error )
                                                    {
                                                        SaveCasePlugin::showSaveError(
                                                            error,
                                                            [cb]()
                                                            {
                                                                CaseManagement::closeCaseWithProgress(
                                                                    true, CaseManagement::CaseStatus::DONE, cb );
                                                            } );
                                                    } );
                                            },
                                            PluginsManager::getPluginsNotDisabledWhenClosingCase() );
                                    } );
                            } );
                    } );
            };
#ifdef EMSCRIPTEN
            // the browser has already written the files into the folder the user picked at the start
            const bool copyToLocalFolder = false;
#else
            const bool copyToLocalFolder = useLocalTargetStorage_();
#endif // EMSCRIPTEN
            if ( copyToLocalFolder )
            {
                // MeshLib answers a file dialog from the paths a test staged only in a frame the test engine
                // marked, and this one is frames away from the press that ordered the export
                if ( exportOrderedByTestEngine_ )
                    MR::UI::TestEngine::markFrameTriggered();
                MR::openFolderDialogAsync(
                    [this, context, finishExportFunc]( const std::filesystem::path& path )
                    {
                        if ( !path.empty() )
                        {
                            std::error_code ec;

                            const auto src = context->getExportTarget()->getLocalStorage().getFolderPath();
                            const auto dst = path;

                            std::filesystem::copy(
                                src, dst,
                                std::filesystem::copy_options::overwrite_existing |
                                    std::filesystem::copy_options::recursive,
                                ec );

                            if ( ec )
                            {
                                Logs::error(
                                    "ExportLazyPlugin: failed to copy '{}' -> '{}': {} ({})",
                                    PathUtils::pathToString( src ), PathUtils::pathToString( dst ),
                                    MR::systemToUtf8( ec.message() ), ec.value() );
                                return;
                            }

                            if ( currentPreset_.openFolderAfterExport )
                            {
                                Platform::openFolderInFileExplorer( path );
                            }
                        }
                        finishExportFunc();
                    } );
            }
            else
            {
                if ( DataModel::isCaseOpenedFromCMS() )
                {
                    const auto url = CaseManagement::casePortalUrl( DataModel::Case::instance().getCloudCMSId() );
                    const HelpersUI::ModalDialogData savedToCloudDialogData{
                        .dialogType = HelpersUI::ModalDialogType::YesNo,
                        .name = s_tr( "Open Portal" ),
                        .texts = { fmt::format(
                            f_tr(
                                "Your {} was exported successfully. You can access and download the files in the Case Portal." ),
                            DataModel::Case::instance().getCaseName() ) },
                        .okYesCallback = nullptr,
                        .noCallback = [url]() { MR::OpenLink( url.c_str() ); },
                        .cancelCallback = nullptr,
                        .yesButtonName = s_tr( "Close" ),
                        .noButtonName = s_tr( "Open Case Portal" ),
                        .closeByEsc = false,
                        .closeByMouseClickedOutDialog = false };
                    const auto openCasePortal = [savedToCloudDialogData]()
                    {
                        HelpersUI::ImGuiShowModalDialog( savedToCloudDialogData );
                    };
                    finishExportFunc( openCasePortal );
                }
                else
                {
                    finishExportFunc();
                }
            }
        },
        true );
}

ExportSettings ExportLazyPlugin::getExportSettings_( const StageAndJaw stageAndJaw )
{
    // Start from the current preset (every setting that's editable in UI already lives there)
    // and layer on per-stage data that is not part of a preset.
    ExportSettings settings = currentPreset_;

    settings.steps = getAppliedExportSteps_( stageAndJaw );
    // the flag only picks the stages to build, so it must stay equal for every target and not invalidate their cache
    settings.skipPassiveStages = false;
    settings.exportPrintableModelToTargetStorage =
        printableModelsToExportStagesMap_.at( stageAndJaw.jawType )[stageAndJaw.stageIndex];

    if ( auto widget = TeethMovementTableWidget::instance() )
    {
        settings.toothTransformDeltaMode = widget->getMode();
    }

    settings.fillersSetup = fillersSetup_.at( stageAndJaw );
    settings.changedTrimline = changedTrimlinesMap_.at( stageAndJaw );
    settings.manualFillersInfo = CaseExport::generateManualFillersInfo( DataModel::getActiveJawPair(), stageAndJaw );

    return settings;
}

bool ExportLazyPlugin::hasStep_( ExportStepType step ) const
{
    return hasStep( currentPreset_, step );
}

void ExportLazyPlugin::setStep_( ExportStepType step, bool enabled )
{
    auto it = std::find( currentPreset_.steps.begin(), currentPreset_.steps.end(), step );
    if ( enabled )
    {
        if ( it == currentPreset_.steps.end() )
            currentPreset_.steps.push_back( step );
    }
    else
    {
        if ( it != currentPreset_.steps.end() )
            currentPreset_.steps.erase( it );
    }
}

std::vector<std::string> ExportLazyPlugin::hasTrimLineProblemStates_() const
{
    std::vector<std::string> enabledMutatingSteps;
    if ( hasStep_( ExportStepType::HealMeshForPrinting ) )
        enabledMutatingSteps.emplace_back( s_tr( "Heal Meshes" ) );
    if ( hasStep_( ExportStepType::ExpandShrink ) )
        enabledMutatingSteps.emplace_back( s_tr( "Expand and Shrink" ) );
    if ( hasStep_( ExportStepType::Expand ) )
        enabledMutatingSteps.emplace_back( s_tr( "Expand" ) );
    return enabledMutatingSteps;
}

bool ExportLazyPlugin::switchToPreset_( const int presetIndex )
{
    // the first preset of the session, read when the dialog opens: the only one to bring where the export goes
    const bool firstRead = exportSettingsPresetIndex_ == std::numeric_limits<int>::min();
    exportSettingsPresetIndex_ = -1;
    const auto& presets = getExportSettingsPresets();
    if ( presetIndex < 0 || presetIndex >= static_cast<int>( presets.size() ) )
    {
        Logs::debug( "Preset index is out of range; index: {}, total: {}", presetIndex, presets.size() );
        return false;
    }
    exportSettingsPresetIndex_ = presetIndex;

    // scallopedTrimlineParams is case-derived (comes from the jaw pair) and not serialized into presets,
    // so preserve the current value through a preset swap.
    auto savedScallopedTrimlineParams = std::move( currentPreset_.scallopedTrimlineParams );
    const bool savedCloseCaseAfterExport = currentPreset_.closeCaseAfterExport;
    const bool savedToLocalStorage = currentPreset_.toLocalStorage;
    const bool savedOpenFolderAfterExport = currentPreset_.openFolderAfterExport;

    currentPreset_ = presets[presetIndex].second;
    if ( !currentPreset_.fixtureBaseSettings )
        resetFixtureBaseObjs_();
    currentPreset_.scallopedTrimlineParams = std::move( savedScallopedTrimlineParams );
    currentPreset_.closeCaseAfterExport = savedCloseCaseAfterExport;
    // where the export goes and what follows it are the user's, not the preset's, once the dialog has been opened
    if ( !firstRead )
    {
        currentPreset_.toLocalStorage = savedToLocalStorage;
        currentPreset_.openFolderAfterExport = savedOpenFolderAfterExport;
    }

    // Retainer cases always include the initial stage.
    if ( DataModel::getActiveJawPair()->getCaseType() == Utils::CaseType::Retainer )
        currentPreset_.processZeroStage = true;

    // Resolve named filler-transforms preset to the actual transforms.
    if ( currentPreset_.fillerTransformPreset.has_value() )
    {
        auto it = fillerTransformPredefines_.find( currentPreset_.fillerTransformPreset.value() );
        if ( it != fillerTransformPredefines_.end() )
            currentPreset_.fillerTransforms = it->second;
    }

    if ( auto widget = TeethMovementTableWidget::instance() )
        widget->setMode( currentPreset_.toothTransformDeltaMode );

    // Sync the per-stage aligner table with the preset's steps: getAppliedExportSteps_ gates
    // GenerateAligner on BOTH hasStep_(GenerateAligner) and alignersToExportStagesMap_[jaw][stage].
    setAlignerStagesForAllJaws_( hasStep_( ExportStepType::GenerateAligner ) );

    // a preset can bring the flag in already on, and the data left from before would be exported despite it
    if ( currentPreset_.skipPassiveStages )
        removePassiveStagesData_();

    return true;
}

void ExportLazyPlugin::selectMatrixStagesWithNewAdditiveAttachments_()
{
    if ( !addPrintableMatricesColumnToExportTable_ )
        return;

    const auto& jawPair = DataModel::getActiveJawPair();
    bool anyStageSelected = false;
    for ( const JawType jawType : existingJawTypes_ )
    {
        const auto matrixStagesIt = printableMatricesToExportStagesMap_.find( jawType );
        if ( matrixStagesIt == printableMatricesToExportStagesMap_.end() )
            continue;

        auto& matrixStages = matrixStagesIt->second;
        for ( const int stageIndex : DataModel::listStagesWithNewAdditiveAttachments( jawPair, jawType ) )
        {
            if ( stageIndex >= 0 && stageIndex < static_cast<int>( matrixStages.size() ) && !matrixStages[stageIndex] )
            {
                matrixStages[stageIndex] = true;
                anyStageSelected = true;
            }
        }
    }

    if ( anyStageSelected )
        isApplied_ = false;
}

void ExportLazyPlugin::setAlignerStagesForAllJaws_( bool enabled )
{
    for ( const JawType jawType : existingJawTypes_ )
    {
        auto it = alignersToExportStagesMap_.find( jawType );
        if ( it != alignersToExportStagesMap_.end() )
            it->second.assign( maxStageIndex_ + 1, enabled );
    }
}

std::vector<ExportStepType> ExportLazyPlugin::getAppliedExportSteps_( const StageAndJaw stageAndJaw ) const
{
    // Per-stage toggles live outside currentPreset_ (they're driven by the stage table, not a preset),
    // so we compose the final per-stage step list here from currentPreset_.steps + those flags.
    std::vector<ExportStepType> appliedExportSteps;

    const bool generatePrintableModel =
        printableModelsToExportStagesMap_.at( stageAndJaw.jawType )[stageAndJaw.stageIndex];
    const bool generatePrintableMatrix =
        printableMatricesToExportStagesMap_.at( stageAndJaw.jawType )[stageAndJaw.stageIndex];
    const bool generateAligner = alignersToExportStagesMap_.at( stageAndJaw.jawType )[stageAndJaw.stageIndex];

    appliedExportSteps.push_back( ExportStepType::GeneratePrintableModel );

    // the matrix keeps no pressure points, so it is generated apart and repeats the model steps below
    if ( generatePrintableMatrix )
    {
        appliedExportSteps.push_back( ExportStepType::GeneratePrintableMatrix );
    }

    if ( hasStep_( ExportStepType::GenerateFillers ) )
    {
        appliedExportSteps.push_back( ExportStepType::GenerateFillers );
    }

    appliedExportSteps.push_back( ExportStepType::GenerateManualFillers );

    if ( hasStep_( ExportStepType::MergeFillersWithPrintableModel ) )
    {
        appliedExportSteps.push_back( ExportStepType::MergeFillersWithPrintableModel );
    }

    // must follow the fillers merge (else a filler refills the recess) and precede the aligner (which needs them)
    appliedExportSteps.push_back( ExportStepType::SubtractAttachmentsFromPrintableModel );

    // after the fillers and the pressure points, before hollowing and offsetting spoil the regions
    appliedExportSteps.push_back( ExportStepType::ComputeTrimline );

    if ( hasStep_( ExportStepType::MakeHollowPrintableModel ) )
    {
        appliedExportSteps.push_back( ExportStepType::MakeHollowPrintableModel );
    }

    // after fillers merge but before aligners
    if ( hasStep_( ExportStepType::ExpandShrink ) )
    {
        appliedExportSteps.push_back( ExportStepType::ExpandShrink );
    }

    if ( hasStep_( ExportStepType::GenerateAligner ) && generateAligner )
    {
        appliedExportSteps.push_back( ExportStepType::GenerateAligner );
    }

    // after aligners
    if ( hasStep_( ExportStepType::Expand ) )
    {
        appliedExportSteps.push_back( ExportStepType::Expand );
    }

    // EK: I think it's best to heal meshes before any further labels and bases related boolean operations
    if ( hasStep_( ExportStepType::HealMeshForPrinting ) )
    {
        appliedExportSteps.push_back( ExportStepType::HealMeshForPrinting );
    }

    // EK: if we want to transfer label from model to aligner, it has to be done explicitly, not via the PM
    if ( hasStep_( ExportStepType::AddLabelToPrintableModelOnTooth ) )
    {
        appliedExportSteps.push_back( ExportStepType::AddLabelToPrintableModelOnTooth );
    }

    if ( hasStep_( ExportStepType::AddFixtureBaseToPrintableModel ) )
    {
        appliedExportSteps.push_back( ExportStepType::AddFixtureBaseToPrintableModel );
    }

    // engravings go last, after the fixture base and the rest of the boolean operations on the model
    if ( hasStep_( ExportStepType::AddLabelToPrintableModelOnGingiva ) )
    {
        if ( generatePrintableMatrix )
        {
            appliedExportSteps.push_back( ExportStepType::AddLabelToPrintableMatrixOnGingiva );
        }

        if ( generatePrintableModel )
        {
            appliedExportSteps.push_back( ExportStepType::AddLabelToPrintableModelOnGingiva );
        }
    }

    // EK: transform to target basis is applied at save time when exporting to target storage, not as a pipeline step

    return appliedExportSteps;
}

Workflow::IWorkflowState::Work ExportLazyPlugin::hasWork( const std::shared_ptr<DataModel::JawPair>& /*jawPair*/ )
{
    return { isAvailable(), {} };
}

MR_REGISTER_RIBBON_ITEM( ExportLazyPlugin );
