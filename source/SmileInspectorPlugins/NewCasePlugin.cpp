#include "NewCasePlugin.h"

#include "CloseCasePlugin.h"
#include "TeethRangeSelector.h"
#include "WorkflowPlugin.h"

#include "SmileInspectorCommonPlugins/CaseManagementWithProgress.h"
#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/OpenCasePlugin.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/UIControls.h"
#include "SmileInspectorCommonPlugins/UIStyle.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/PermissionsUtils.h"
#include "DataModelUtils/RecognizeFiles.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"

#include "DataModel/CBCTLoader.h"
#include "DataModel/SkullVoxels.h"
#include "DataModel/ToothChart.h"

#include "Settings/AppConfig.h"
#include "Utils/LastFolderHelper.h"
#include "Utils/StringUtils.h"

#include "MRMesh/MRConfig.h"
#include "MRMesh/MRIOFormatsRegistry.h"
#include "MRMesh/MRMeshLoad.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRSystemPath.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRMesh/MRZip.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonFontManager.h"
#include "MRViewer/MRRibbonIcons.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRUIStyle.h"
#include "MRVoxels/MRDicom.h"
#include "MRVoxels/MRObjectVoxels.h"

#include <cwctype>

namespace
{
// The `mobileTitle` label strings for this plugin's textInput controls are seeded for extraction in
// Utils/Dictionary.h (LABEL_*) and looked up at display in TextInputControl::draw via s_tr.

RibbonNewCasePlugin* sInstance{ nullptr };

constexpr char NEWCASE_DIALOG_ID[] = "Create New Case";
constexpr char NEWCASE_PLUGIN_NAME[] = "New Case";
constexpr char DEFAULT_CASE_NAME[] = "";
constexpr char INVALID_CASE_NAME_CHARACTERS[] = "\\/:*?\"<>|";

constexpr const char* cLastJawKey = "LastJawNewCase";
constexpr const char* cLastCBCTFolderKey = "LastCBCTFolderNewCase";
constexpr const char* cLastJawsFolderKey = "LastJawFolderKey";
constexpr const char* cLastSupplementaryKey = "LastSupplementaryKey";
constexpr const char* cLastCaseImportFolder = "LastCaseImportFolder";

constexpr char forbidAddFilesForCreateTooltip[] =
    "Case zip file is added in this form for import. Remove it from this form to allow to create new case";
constexpr char forbidAddFileForImportTooltip[] =
    "Some files are added in this form to create new case. Remove them from this form to allow import local case";
// import makes record of the case in CMS and saves it there: nothing to import while cases are made locally
constexpr const char* cImportToCmsOnly = _t( "A case is imported to CMS only" );

// The side of the icon in the disc of a drop zone, unscaled, and how much larger it is rasterized: a
// document the size it is drawn at gives a pixel per point, and the teeth of a jaw merge into a blob.
constexpr float cZoneIconSide = 24.f;
constexpr float cZoneIconOversample = 2.f;

// the pill under a drop zone that opens the file dialog, and the arrows that swap the two jaws
constexpr char cAttachButtonStyle[] = "NewCaseAttachButton";
constexpr char cSwapButtonStyle[] = "NewCaseSwapButton";

enum class CheckCaseName
{
    NONE,
    BLOCK, // block if case exists
    WARNING, // warning if case exists ( yes / cancel)
};

struct CustomDrawerControl : public HelpersUI::Control
{
    void readJson( const Json::Value& root ) override { HelpersUI::Control::readJson( root ); }

    void draw( const ImVec2& parentRect ) override
    {
        if ( hideCallback_ && hideCallback_() )
            return;

        if ( drawVisitor_ )
            drawVisitor_( { width( parentRect ), height( parentRect ) } );
    }

    void setDrawVisitor( std::function<void( const ImVec2& parentRect )> drawVisitor ) { drawVisitor_ = drawVisitor; }
private:
    std::function<void( const ImVec2& parentRect )> drawVisitor_;
};

struct CaseTypeControl : public CustomDrawerControl
{
    float height( const ImVec2& p ) const override
    {
        return scaleScreenPoint( std::invoke( heightImpl_, *this, p ) ) +
            ( additionalHeightProviderCallback_ ? additionalHeightProviderCallback_() : 0.f );
    }

    void setHeightAjuster( std::function<float()> ajuster ) { additionalHeightProviderCallback_ = ajuster; }
private:
    std::function<float()> additionalHeightProviderCallback_;
};

CheckCaseName sCheckBlockCreationIfCaseNameExists( const std::string& caseName, std::string& error )
{
    if ( caseName.empty() )
        return CheckCaseName::NONE;

    const auto blockTypeByName =
        MLHelpers::getConfig<CheckCaseName, "technical.NewCase.checkCaseWithSameNameExistsOnServer">();

    if ( blockTypeByName != CheckCaseName::NONE )
    {
        const auto& accountUid = WebServices::WebAuthorization::instance().getCredentials().permissions.accountUid;

        auto resSearch = WebServices::getCasesByName( caseName, accountUid );
        if ( resSearch && resSearch->size() > 0 )
        {
            error = fmt::format( f_tr( "Case with name '{}' already exists on server." ), caseName );
            return blockTypeByName;
        }
    }
    return CheckCaseName::NONE;
}

CheckCaseName sCheckBlockCreationIfCaseExternalIDExists( const std::string& externalID, std::string& error )
{
    if ( externalID.empty() )
        return CheckCaseName::NONE;

    const auto blockTypeByExternalId =
        MLHelpers::getConfig<CheckCaseName, "technical.NewCase.checkCaseWithSameExternalIdExistsOnServer">();

    if ( blockTypeByExternalId != CheckCaseName::NONE )
    {
        const auto& accountUid = WebServices::WebAuthorization::instance().getCredentials().permissions.accountUid;
        auto resSearch = WebServices::getCasesByExternalId( externalID, accountUid );
        if ( resSearch && resSearch->size() > 0 )
        {
            error = fmt::format( f_tr( "Case with external ID '{}' already exists on server." ), externalID );
            return blockTypeByExternalId;
        }
    }
    return CheckCaseName::NONE;
}

bool testFileExists( const std::filesystem::path& file )
{
    return !file.empty() && std::filesystem::exists( file ) && ( !std::filesystem::is_directory( file ) );
}

std::string getScanAreaLabel(
    const std::filesystem::path& filepath, const NewCaseDragDropTarget dropAreaType, const Utils::CaseType caseType )
{
    if ( filepath.empty() )
    {
        // A veneer case takes any file, so naming the mesh formats would only mislead
        if ( caseType == Utils::CaseType::Veneer )
            return _tr( NEWCASE_DIALOG_DROP_AREA_DRAG_FILE_TO_UPLOAD_IT );

        switch ( dropAreaType )
        {
        case NewCaseDragDropTarget::CBCT:
            return _tr( NEWCASE_DIALOG_DROP_AREA_TYPE_CBCT_FILES );
        case NewCaseDragDropTarget::SupplementaryFile:
            return _tr( NEWCASE_DIALOG_DROP_AREA_DROP_FILES_TO_UPLOAD_IT );
        case NewCaseDragDropTarget::ImportCase:
            return _tr( NEWCASE_DIALOG_DROP_AREA_IMPORT_CASE );
        default:
            return _tr( NEWCASE_DIALOG_DROP_AREA_TYPE_SCAN_FILES );
        };
        return _tr( NEWCASE_DIALOG_DROP_AREA_TYPE_SCAN_FILES );
    }
    return MR::utf8string( filepath.filename() );
}

void testFile(
    const std::filesystem::path fileForTest, std::set<std::filesystem::path>& files,
    std::set<std::filesystem::path>& recognizedUpper, std::set<std::filesystem::path>& recognizedLower )
{
    std::cout << MR::utf8string( fileForTest ) << std::endl;
    if ( std::filesystem::is_directory( fileForTest ) )
    {
        return;
    }
    if ( recognizeFileType( fileForTest ) )
    {
        files.insert( fileForTest );
        JawType jawType;
        if ( recognizeJawType( fileForTest, jawType ) )
        {
            if ( jawType == JawType::Upper )
                recognizedUpper.insert( fileForTest );
            else
                recognizedLower.insert( fileForTest );
        }
    }
}

void collectFiles(
    const std::filesystem::path& directory, std::set<std::filesystem::path>& files,
    std::set<std::filesystem::path>& recognizedUpper, std::set<std::filesystem::path>& recognizedLower )
{
    for ( const auto& elem : std::filesystem::directory_iterator( directory ) )
    {
        std::filesystem::path file = elem;
        testFile( file, files, recognizedUpper, recognizedLower );
    }
}

bool isUseCaseStandaloneLocal()
{
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
        return true;

    return CaseManagement::isUseCaseStandaloneLocal();
}

// Says in log, in English, that folder gave no CBCT, and returns translated words for user: those of Load CBCT Folder
std::string sCbctNotReadMessage( const std::filesystem::path& folder )
{
    const std::string path = PathUtils::pathToString( folder );
    Logs::error( "New case: no CBCT data read from {}", path );
    return fmt::format( f_tr( "No CBCT data read from {}" ), path );
}

bool sIsAllowUploadCBCTOnServer()
{
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
        return true;

    return MLHelpers::getConfig<bool, "technical.NewCase.allowUploadCBCTOnServer">();
}

bool sIsAllowImportCaseOnServer()
{
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
        return true;

    return MLHelpers::getConfig<bool, "technical.NewCase.allowImportCaseOnServer">();
}

bool sIsAllowLoadFromFolder()
{
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
        return true;

    return MLHelpers::getConfig<bool, "technical.NewCase.allowLoadFromFolder">();
}

// Whether the case is required to name its patient. Not a developer switch: an application that never
// asks for the patient fills them with a placeholder instead, see the case metadata below.
bool sIsRequiredPatientData()
{
    return MLHelpers::getConfig<bool, "technical.NewCase.requiredPatientData">();
}

} // namespace

struct NewCaseDialogStyle
{
    float veneerPresetButtonWidth() const { return scaleScreenPoint( veneerPresetButtonWidth_ ); };
    float veneerPresetButtonHeight() const { return scaleScreenPoint( veneerPresetButtonHeight_ ); };

    float dialogCornerRadius() const { return scaleScreenPoint( dialogCornerRadius_ ); };
    float paddingX() const { return scaleScreenPoint( paddingX_ ); };
    float paddingY() const { return scaleScreenPoint( paddingY_ ); };
    float typeButtonHeight() const { return scaleScreenPoint( typeButtonHeight_ ); };
    float typeButtonIconWidth() const { return typeButtonIconWidth_; };
    float typeButtonIconHeight() const { return typeButtonIconHeight_; };

    ImVec2 minimumWindowSize() const { return multiplyVecConst( minimumWindowSize_, MR::UI::scale() ); };
    ImVec2 maximumWindowSize() const { return multiplyVecConst( maximumWindowSize_, MR::UI::scale() ); };
    ImVec2 mediumWindowSize() const { return multiplyVecConst( mediumWindowSize_, MR::UI::scale() ); };

    ImVec2 attachButtonRect() const
    {
        return { scaleScreenPoint( attachButtonWidth_ ), scaleScreenPoint( attachButtonHeight_ ) };
    }
    // the outline of the dialog and of a drop zone, and the ground of a zone nothing has been put in
    MR::Color borderColor() const { return SI::UI::styleColor( SI::UI::cDialogBaseStyle, ImGuiCol_Border ); };
    MR::Color getBackgroundColor() const { return SI::UI::styleColor( SI::UI::cDropAreaStyle, ImGuiCol_FrameBg ); };
    // the two the zone icons are baked with: white for the one drawn over a tint, grey for the plain one
    MR::Color getActiveIconColor() const { return SI::UI::styleColor( SI::UI::cDropAreaStyle, "ActiveIconColor" ); };
    MR::Color getIconColor() const { return SI::UI::styleColor( SI::UI::cDropAreaStyle, "IconColor" ); };

    // the icon on the attach pill: the brand means a file, the blue a folder
    MR::Color accentColor() const { return SI::UI::styleColor( cAttachButtonStyle, "IconColor" ); };
    MR::Color folderAccentColor() const { return SI::UI::styleColor( cAttachButtonStyle, "FolderIconColor" ); };
    // the icon of a zone once a scan is in it: Bright selected green of the design, the accent washed
    MR::Color selectedScanIconColor() const
    {
        return SI::UI::styleColor( SI::UI::cDropAreaStyle, "SelectedIconColor" );
    };
    // the name of a zone, and the line under it that says what may be dropped there
    MR::Color titleTextColor() const { return SI::UI::styleColor( SI::UI::cDropAreaStyle, ImGuiCol_Text ); };
    MR::Color subtitleTextColor() const { return SI::UI::styleColor( SI::UI::cDropAreaStyle, ImGuiCol_TextDisabled ); };
    // the ground of a zone once a scan is in it, the same swatch as the disc of an empty one
    MR::Color filledAreaColor() const { return SI::UI::styleColor( SI::UI::cDropAreaStyle, ImGuiCol_FrameBgActive ); };
    // the disc behind the icon: the accent at a tenth once a scan is in the zone, a grey while it is not
    MR::Color iconCircleColor( bool selected ) const
    {
        return SI::UI::styleColor( SI::UI::cDropAreaStyle, selected ? "DiscActiveColor" : "DiscColor" );
    }

    ImVec2 exclamationMarkIconSize() const { return { scaleScreenPoint( 16.f ), scaleScreenPoint( 16.f ) }; };

    std::shared_ptr<MR::ImGuiImage> upperJawTexture;
    std::shared_ptr<MR::ImGuiImage> lowerJawTexture;
    std::shared_ptr<MR::ImGuiImage> upperJawTextureActive;
    std::shared_ptr<MR::ImGuiImage> lowerJawTextureActive;
    std::shared_ptr<MR::ImGuiImage> jawScansFolderTexture;
    std::shared_ptr<MR::ImGuiImage> jawScansFolderTextureActive;
    std::shared_ptr<MR::ImGuiImage> cbctJawTexture;
    std::shared_ptr<MR::ImGuiImage> cbctJawTextureActive;
    std::shared_ptr<MR::ImGuiImage> exclamationMarkTexture;
    std::shared_ptr<MR::ImGuiImage> supplementaryFilesTexture;

    void loadTextures()
    {
        const auto activeColor = getActiveIconColor();
        const auto color = getIconColor();

        // Both come from the mask itself: composing the active one from the plain one would carry the
        // opacity of the plain colour into it, and the selected icon would be drawn half transparent.
        const auto composePair = [&]( const std::shared_ptr<MR::ImGuiImage>& mask,
                                      std::shared_ptr<MR::ImGuiImage>& plain, std::shared_ptr<MR::ImGuiImage>& active )
        {
            plain = ImGuiHelpers::composeSolidImageFromMask( mask, color, true );
            active = ImGuiHelpers::composeSolidImageFromMask( mask, activeColor, true );
        };

        // An icon of a zone is rasterized larger than it is drawn and in its own proportions, so that
        // the detail of the drawing survives the fitting rather than the size of its document deciding.
        const auto loadZoneIcon = []( const std::filesystem::path& name )
        {
            const auto file = ImGuiHelpers::getSvgFileByNameFromResource( name );
            const auto native = ImGuiHelpers::getSVGNativeSize( file );
            if ( !native || native->x <= 0.f || native->y <= 0.f )
                return ImGuiHelpers::loadSVG( file );

            const float fit =
                cZoneIconOversample * scaleScreenPoint( cZoneIconSide ) / std::max( native->x, native->y );
            return ImGuiHelpers::loadSVG( file, size_t( native->x * fit ), size_t( native->y * fit ) );
        };

        // TODO: we need to listen for dpi change (may be check on predraw) and update textures to be of required size.
        composePair( loadZoneIcon( u8"upper_jaw.svg" ), upperJawTexture, upperJawTextureActive );

        composePair( loadZoneIcon( u8"lower_jaw.svg" ), lowerJawTexture, lowerJawTextureActive );

        composePair( loadZoneIcon( u8"folder_CBCT.svg" ), cbctJawTexture, cbctJawTextureActive );

        composePair( loadZoneIcon( u8"folder_open.svg" ), jawScansFolderTexture, jawScansFolderTextureActive );

        supplementaryFilesTexture =
            ImGuiHelpers::composeSolidImageFromMask( loadZoneIcon( SI::UI::cSupplementaryFilesIcon ), color, true );

        exclamationMarkTexture = ImGuiHelpers::loadIconSVG( SI::UI::cInfoIcon, exclamationMarkIconSize() );
    }

    float veneerPresetButtonWidth_ = 0.f;
    float veneerPresetButtonHeight_ = 0.f;

    float dialogWidth_ = 0.f;
    float dialogHeight_ = 0.f;
    float dialogCornerRadius_ = 0.f;
    float paddingX_ = 0.f;
    float paddingY_ = 0.f;
    float typeButtonHeight_ = 0.f;
    float typeButtonIconWidth_ = 0.f;
    float typeButtonIconHeight_ = 0.f;
    float attachButtonWidth_ = 0.f;
    float attachButtonHeight_ = 0.f;

    MR::Vector2f minimumWindowSize_;
    MR::Vector2f maximumWindowSize_;
    MR::Vector2f mediumWindowSize_;

    MLHELPERS_REFLECTED(("dialogCornerRadius", dialogCornerRadius_)
        ("paddingX", paddingX_) ("paddingY", paddingY_) 
        ("typeButtonHeight", typeButtonHeight_) ("typeButtonIconWidth", typeButtonIconWidth_)
        ("typeButtonIconHeight", typeButtonIconHeight_)
        ("attachButtonWidth", attachButtonWidth_) ("attachButtonHeight", attachButtonHeight_)
        ("veneerPresetButtonWidth", veneerPresetButtonWidth_) ("veneerPresetButtonHeight", veneerPresetButtonHeight_)
        ("minimumWindowSize", minimumWindowSize_) ("maximumWindowSize", maximumWindowSize_)("mediumWindowSize", mediumWindowSize_)
    )
};

// Not in unnamed namespace above: NewCasePlugin.h declares CaseTypeCreationSettings at this scope, and one drawn
// here needs the style whole
///

class CaseTypeCreationSettings
{
public:
    virtual ~CaseTypeCreationSettings() = default;
    virtual void draw( const NewCaseDialogStyle&, const ImVec2& parentRect ) = 0;
    virtual float height() const = 0;
    virtual void setJawScanStatus( bool upperJawScanLoaded = false, bool lowerScanLoaded = false ) = 0;

    virtual void apply( std::shared_ptr<DataModel::JawPair> ) = 0;
};

class VeneerCaseCreationSettings : public CaseTypeCreationSettings
{
public:
    void draw( const NewCaseDialogStyle& style, const ImVec2& parentRect ) override
    {
        ImGui::NewLine();

        // draw exclamation
        std::string helperString = s_tr( "Choose a preset or select teeth manually" );
        ImGui::SetCursorPosX( style.paddingX() );
        float cursorPosY = ImGui::GetCursorPosY();

        ImVec2 iconSize = style.exclamationMarkIconSize();
        if ( style.exclamationMarkTexture )
            ImGui::Image( *style.exclamationMarkTexture, iconSize );
        else
            ImGui::Dummy( iconSize );
        ImVec2 textSize = ImGui::CalcTextSize( helperString.c_str() );

        ImGui::SameLine();
        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + ( iconSize.y - textSize.y ) / 2 );
        auto* loadedFont = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::Big );
        ImGui::PushFont( loadedFont, 0.f /*keep current size*/ );
        ImGui::TextColored( convertToIm( MR::Color::black() ), "%s", helperString.c_str() );
        ImGui::PopFont();

        ImGui::SetCursorPosY( cursorPosY + style.veneerPresetButtonHeight() * 1.5f /*extraspace for padding*/ );

        HelpersUI::WithStyle styleGuard( "NewCaseCaseSelectionButtonStyle" );

        ImGui::SetCursorPosX( style.paddingX() );
        const bool anyScanLoaded = upperScanLoaded_ || lowerScanLoaded_;
        rangeSelector_.drawPresetButtons(
            { style.veneerPresetButtonWidth(), style.veneerPresetButtonHeight() },
            anyScanLoaded ? std::string{} : s_tr( "Load at least one jaw scan to be able to set Veneer range" ) );

        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + style.paddingY() );

        // non-precise calculation, just to make decision
        const float chartWidth = parentRect.x - style.paddingX();
        if ( upperScanLoaded_ )
        {
            ImGui::SetCursorPosX( style.paddingX() );
            rangeSelector_.drawChartRow( JawType::Upper, chartWidth, ImGui::GetCursorPos() );
        }
        if ( lowerScanLoaded_ )
        {
            ImGui::SetCursorPosX( style.paddingX() );
            rangeSelector_.drawChartRow( JawType::Lower, chartWidth, ImGui::GetCursorPos() );
        }
        ImGui::NewLine();
    };
    float height() const override
    {
        return 2.5f * rowHeight_ + ( upperScanLoaded_ ? rowHeight_ : 0.f ) + ( lowerScanLoaded_ ? rowHeight_ : 0.f );
    };
    void setJawScanStatus( bool upperScanLoaded = false, bool lowerScanLoaded = false ) override
    {
        upperScanLoaded_ = upperScanLoaded;
        lowerScanLoaded_ = lowerScanLoaded;
    }

    void apply( std::shared_ptr<DataModel::JawPair> jawPair ) override
    {
        jawPair->product().setVeneersRange( JawType::Upper, rangeSelector_.range( JawType::Upper ) );
        jawPair->product().setVeneersRange( JawType::Lower, rangeSelector_.range( JawType::Lower ) );
    };
private:
    SI::UI::TeethRangeSelector rangeSelector_;

    float rowHeight_ = 105.f;

    bool upperScanLoaded_ = false;
    bool lowerScanLoaded_ = false;
};

void NewCasePlugin::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );
    connect( viewer );

    if ( const auto openCasePlugin = MR::Viewer::instanceRef().getPluginInstance<OpenCasePlugin>() )
        openCasePlugin->setOnCreateRefinement( [this]( const WebServices::CaseDataResult& parentCase )
                                               { showNewCaseDialogForRefinement( parentCase ); } );

    setCaseType_( MLHelpers::getConfig<Utils::CaseType, "technical.NewCase.defaultType">() );
}

void NewCasePlugin::shutdown()
{
    if ( const auto openCasePlugin = MR::Viewer::instanceRef().getPluginInstance<OpenCasePlugin>() )
        openCasePlugin->setOnCreateRefinement( nullptr );

    MR::ViewerPlugin::shutdown();
}

std::string NewCasePlugin::importForbiddenReason_()
{
    if ( !Permissions::isPermissionAvailable( "allow_export_to_cms" ) )
        return s_tr( "Not enough permissions for case Import" );
    if ( !allowAddFileForImportCase() )
        return s_tr( forbidAddFileForImportTooltip );
    if ( !isNeedToCreateCaseOnServer_() )
        return s_tr( cImportToCmsOnly );
    return {};
}

void NewCasePlugin::drawImportLocalCaseArea_( const ImVec2& rect )
{
    const std::string forbiddenReason = importForbiddenReason_();
    ImGui::BeginDisabled( !forbiddenReason.empty() );
    if ( drawJawScanButton_( NewCaseDragDropTarget::ImportCase, importFilePath_, rect ) )
    {
        MR::FileParameters params;
        params.filters.push_back( { s_tr( "ZIP File" ), "*.zip" } );
        params.baseFolder = LastFolderHelper::getLastFolder( cLastCaseImportFolder );

        MR::openFileDialogAsync(
            [this]( const std::filesystem::path& file )
            {
                if ( testFileExists( file ) )
                {
                    importFilePath_ = file;
                    updateFileInfo( importFilePath_, true );
                    updateCaseInfoOnImport( importFilePath_ );
                    LastFolderHelper::setLastFolder( cLastCaseImportFolder, file.parent_path() );
                }
            },
            params );
    }
    ImGui::EndDisabled();
    if ( !forbiddenReason.empty() )
        ImGuiHelpers::setDisabledTooltipIfHovered( forbiddenReason.c_str() );
}

void NewCasePlugin::showNewCaseDialog()
{
    // reset data
    style_ = std::make_unique<NewCaseDialogStyle>(
        MLHelpers::getConfig<NewCaseDialogStyle, "technical.NewCaseDialogStyle">() );
    style_->loadTextures();

    upperScan_ = std::filesystem::path();
    lowerScan_ = std::filesystem::path();
    importFilePath_ = std::filesystem::path();
    cbctFolderPath_ = std::filesystem::path();
    uploadCBCTScan_ = MLHelpers::getConfig<bool, "technical.NewCase.uploadCBCTScanByDefault">();
    supplementaryFiles_.clear();
    error_.clear();
    dragTarget_ = NewCaseDragDropTarget::None;
    dragActive_ = false;

    newCaseDialogVisible_ = true;
    setCaseType_( MLHelpers::getConfig<Utils::CaseType, "technical.NewCase.defaultType">() );
    initialScansCleanUpSettings_ = CaseManagement::getInitialScansCleanUpSettingsDefault();
    updateFileInfo( {} );
    layout_ = std::make_unique<HelpersUI::FrameControl>();
    auto layoutPath = MR::SystemPath::getResourcesDirectory() / AppConfig::Files::layout();
    auto res = MR::deserializeJsonValue( layoutPath );
    if ( !res )
    {
        Logs::error( "NewCase: cannot load layout file: {}", MR::utf8string( layoutPath ) );
    }
    else
    {
        HelpersUI::Control::registerCustomControl(
            "toothChartStatic",
            [this]()
            {
                auto control = std::make_shared<CaseTypeControl>();
                control->setDrawVisitor( [this]( const ImVec2& parentRect )
                                         { drawCaseTypeSelectionArea_( parentRect ); } );
                control->setHeightAjuster(
                    [this]() { return ( caseSpecificSettings_ ) ? caseSpecificSettings_->height() : 0.f; } );
                return control;
            } );
        HelpersUI::Control::registerCustomControl(
            "upperJawLoadStatic",
            [this]()
            {
                auto control = std::make_shared<CustomDrawerControl>();
                control->setDrawVisitor( [this]( const ImVec2& rect )
                                         { drawJawLoadingArea_( JawType::Upper, rect ); } );
                return control;
            } );
        HelpersUI::Control::registerCustomControl(
            "lowerJawLoadStatic",
            [this]()
            {
                auto control = std::make_shared<CustomDrawerControl>();
                control->setDrawVisitor( [this]( const ImVec2& rect )
                                         { drawJawLoadingArea_( JawType::Lower, rect ); } );
                return control;
            } );
        HelpersUI::Control::registerCustomControl(
            "swapJawsStatic",
            [this]()
            {
                auto control = std::make_shared<CustomDrawerControl>();
                control->setDrawVisitor(
                    [this]( const ImVec2& rect )
                    {
                        const float scale = MR::UI::scale();
                        const ImVec2 rectScaled = { rect.x * scale, rect.y * scale };
                        const float radius = 16.f * scale;
                        const ImVec2 base = ImGui::GetCursorScreenPos();
                        const ImVec2 center = { base.x + rectScaled.x * 0.5f, base.y + rectScaled.y * 0.5f };
                        ImGui::SetCursorScreenPos( { center.x - radius, center.y - radius } );
                        const bool pressed =
                            ImGuiHelpers::invisibleButton( "##swapJaws", { radius * 2.f, radius * 2.f } );
                        const bool hovered = ImGui::IsItemHovered();

                        auto* drawList = ImGui::GetWindowDrawList();
                        if ( hovered ) // bare arrows per design; a soft plate under them only on hover
                            drawList->AddRectFilled(
                                { center.x - radius, center.y - radius }, { center.x + radius, center.y + radius },
                                SI::UI::styleColor( cSwapButtonStyle, ImGuiCol_ButtonHovered ).getUInt32(),
                                4.f * scale );

                        // two opposing arrows, in the Bright selected green of the design and in the
                        // proportions of the file: a drawing that is not square comes out stretched
                        const ImVec2 iconSize = { 20.f * scale, 16.f * scale };
                        if ( const auto arrows =
                                 ImGuiHelpers::loadIconSVG( "swap.svg", iconSize, style_->selectedScanIconColor() ) )
                        {
                            const ImVec2 iconMin = { center.x - iconSize.x * 0.5f, center.y - iconSize.y * 0.5f };
                            drawList->AddImage(
                                arrows->getImTextureId(), iconMin, { iconMin.x + iconSize.x, iconMin.y + iconSize.y } );
                        }

                        if ( pressed )
                        {
                            std::swap( upperScan_, lowerScan_ );
                            if ( caseSpecificSettings_ )
                                caseSpecificSettings_->setJawScanStatus( !upperScan_.empty(), !lowerScan_.empty() );
                        }
                        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Swap upper and lower jaw files" ) );
                    } );
                return control;
            } );
        HelpersUI::Control::registerCustomControl(
            "folderJawLoadStatic",
            [this]()
            {
                auto control = std::make_shared<CustomDrawerControl>();
                control->setDrawVisitor(
                    [this]( const ImVec2& rect )
                    {
                        if ( drawJawScansFolderButton_( scansFolderPath_, rect ) )
                        {
                            MR::openFolderDialogAsync(
                                [this]( const std::filesystem::path& folder )
                                {
                                    if ( !folder.empty() && std::filesystem::exists( folder ) &&
                                         std::filesystem::is_directory( folder ) )
                                    {
                                        LastFolderHelper::setLastFolder( cLastJawsFolderKey, folder );
                                        if ( loadIOScansFolder_( folder ) )
                                            scansFolderPath_ = folder;
                                    }
                                },
                                LastFolderHelper::getLastFolder( cLastJawsFolderKey ) );
                        }
                    } );
                control->setHideCallback( []() -> bool { return !sIsAllowLoadFromFolder(); } );
                return control;
            } );
        HelpersUI::Control::registerCustomControl(
            "cbctUploadField",
            [this]()
            {
                auto control = std::make_shared<CustomDrawerControl>();
                control->setDrawVisitor(
                    [this]( const ImVec2& rect )
                    {
                        if ( drawCBCTScanButton_( cbctFolderPath_, rect ) )
                        {
                            MR::openFolderDialogAsync(
                                [this]( const std::filesystem::path& folder )
                                {
                                    if ( !folder.empty() && std::filesystem::exists( folder ) &&
                                         std::filesystem::is_directory( folder ) )
                                    {
                                        // remembered either way: right folder is likely beside wrong one
                                        LastFolderHelper::setLastFolder( cLastCBCTFolderKey, folder );
                                        if ( MR::VoxelsLoad::isDicomFolder( folder ) )
                                            cbctFolderPath_ = folder;
                                        else
                                            error_ = sCbctNotReadMessage( folder );
                                    }
                                },
                                LastFolderHelper::getLastFolder( cLastCBCTFolderKey ) );
                        }
                    } );
                return control;
            } );
        HelpersUI::Control::registerCustomControl(
            "supplementaryData",
            [this]()
            {
                auto control = std::make_shared<CustomDrawerControl>();
                control->setDrawVisitor( [this]( const ImVec2& rect ) { drawSupplementaryData_( rect ); } );
                return control;
            } );

        auto hideImportCallback = []() -> bool
        {
            return !sIsAllowImportCaseOnServer();
        };
        HelpersUI::Control::registerCustomControl(
            "importLocalCaseArea",
            [this, hideImportCallback]()
            {
                auto control = std::make_shared<CustomDrawerControl>();
                control->setDrawVisitor( [this]( const ImVec2& rect ) { drawImportLocalCaseArea_( rect ); } );
                control->setHideCallback( hideImportCallback );
                control->setCollapseCallback( hideImportCallback );
                return control;
            } );

        layout_->readJson( res.value()["NewCaseDialogLayout"] );

        if ( auto tableProducts =
                 std::dynamic_pointer_cast<HelpersUI::Control>( layout_->findControl( "tableProducts" ) ) )
            tableProducts->setEnablementCallback(
                [this]()
                {
                    std::string disableReason =
                        allowAddFileForCreateCase() ? "" : s_tr( forbidAddFilesForCreateTooltip );
                    return disableReason;
                } );

        if ( auto separator =
                 std::dynamic_pointer_cast<HelpersUI::Control>( layout_->findControl( "separatorImport" ) ) )
            separator->setHideCallback( hideImportCallback );

        // Main layout: the "OR" before the inline import area collapses (reflows the scan row)
        // together with the import area when import isn't allowed.
        if ( auto orLabel = std::dynamic_pointer_cast<HelpersUI::Control>( layout_->findControl( "orImportLabel" ) ) )
            orLabel->setCollapseCallback( hideImportCallback );

        if ( auto separator =
                 std::dynamic_pointer_cast<HelpersUI::Control>( layout_->findControl( "separatorLoadFolder" ) ) )
            separator->setHideCallback( []() -> bool { return !sIsAllowLoadFromFolder(); } );

        if ( auto spacer =
                 std::dynamic_pointer_cast<HelpersUI::Control>( layout_->findControl( "spacerBeforeImport" ) ) )
            spacer->setHideCallback( hideImportCallback );

        if ( auto spacer =
                 std::dynamic_pointer_cast<HelpersUI::Control>( layout_->findControl( "spacerAfterImport" ) ) )
            spacer->setHideCallback( hideImportCallback );

        if ( auto closeButton =
                 std::dynamic_pointer_cast<HelpersUI::CloseButtonControl>( layout_->findControl( "closeButton" ) ) )
            closeButton->setOnPress( [this]() { hideDialog_(); } );

        if ( auto button =
                 std::dynamic_pointer_cast<HelpersUI::ButtonControl>( layout_->findControl( "createAlignersButton" ) ) )
        {
            button->setValueSource( (int*)&caseType_, int( Utils::CaseType::Orthodontical ) );
            button->setOnPress( [this]() { setCaseType_( Utils::CaseType::Orthodontical ); } );
        }

        if ( auto button =
                 std::dynamic_pointer_cast<HelpersUI::ButtonControl>( layout_->findControl( "veneerComboButton" ) ) )
        {
            button->setValueSource( (int*)&caseType_, int( Utils::CaseType::Veneer ) );
            button->setOnPress( [this]() { setCaseType_( Utils::CaseType::Veneer ); } );
        }

        if ( auto button =
                 std::dynamic_pointer_cast<HelpersUI::ButtonControl>( layout_->findControl( "retainerComboButton" ) ) )
        {
            button->setEnablementCallback(
                []()
                {
                    if ( !Permissions::isPermissionAvailable( "allow_retainer_workflow" ) )
                        return s_tr( "No permissions to produce Retainers" );
                    else
                        return std::string();
                } );
            button->setValueSource( (int*)&caseType_, int( Utils::CaseType::Retainer ) );
            button->setOnPress( [this]() { setCaseType_( Utils::CaseType::Retainer ); } );
        }
        if ( auto button = std::dynamic_pointer_cast<HelpersUI::ButtonControl>(
                 layout_->findControl( "nightguardsComboButton" ) ) )
        {
            button->setEnablementCallback(
                []()
                {
                    if ( !Permissions::isPermissionAvailable( "allow_nightguard_workflow" ) )
                        return s_tr( "No permissions to produce Nightguards" );
                    else
                        return std::string();
                } );
            button->setValueSource( (int*)&caseType_, int( Utils::CaseType::Nightguards ) );
            button->setOnPress( [this]() { setCaseType_( Utils::CaseType::Nightguards ); } );
        }

        if ( auto button = std::dynamic_pointer_cast<HelpersUI::ButtonControl>(
                 layout_->findControl( "refinementComboButton" ) ) )
        {
            button->setEnablementCallback(
                [this]()
                {
                    if ( caseType_ != Utils::CaseType::Orthodontical )
                        return s_tr( "Refinement is available for Aligners only" );
                    else
                        return std::string();
                } );
            button->setValueSource( &refinementButtonValue_, 1 );
            button->setOnPress(
                [this]()
                {
                    refinement_ = !refinement_;
                    refinementButtonValue_ = refinement_ ? 1 : 0;
                    if ( !refinement_ )
                        resetParentCase_();
                } );
        }

        // collapse, not hide: a hidden control still keeps its row (and its padding) in the card table
        const auto collapseParentCaseCallback = [this]()
        {
            return !refinement_;
        };

        for ( const auto* parentCaseId : { "parentCaseInputLabel", "tableParentCase" } )
        {
            if ( auto control = std::dynamic_pointer_cast<HelpersUI::Control>( layout_->findControl( parentCaseId ) ) )
                control->setCollapseCallback( collapseParentCaseCallback );
        }

        // in a refinement the patient always comes from the parent case, so it is never editable by hand
        const auto patientEnablementCallback = [this]()
        {
            if ( refinement_ )
                return s_tr( "Patient is taken from the parent case" );
            else
                return std::string();
        };

        for ( const auto* patientInputId : { "patientFirstNameInput", "patientLastNameInput" } )
        {
            if ( auto input = std::dynamic_pointer_cast<HelpersUI::Control>( layout_->findControl( patientInputId ) ) )
                input->setEnablementCallback( patientEnablementCallback );
        }

        // the name follows the patient, except where pinning it would trap the user
        if ( auto input = std::dynamic_pointer_cast<HelpersUI::Control>( layout_->findControl( "nameCaseInput" ) ) )
        {
            input->setEnablementCallback(
                [this]()
                {
                    if ( isCaseNamePinnedToParent_() )
                        return s_tr( "Name is taken from the parent case" );
                    else
                        return std::string();
                } );
        }

        if ( auto button =
                 std::dynamic_pointer_cast<HelpersUI::ButtonControl>( layout_->findControl( "loadParentCaseButton" ) ) )
        {
            button->setOnPress( [this]() { loadParentCase_(); } );
            button->setEnablementCallback(
                [this]()
                {
                    if ( parentCaseCode_().empty() )
                        return s_tr( "Enter the parent case code first" );
                    else
                        return malformedParentCaseCodeReason_();
                } );
        }

        if ( auto createLocallyCheckbox =
                 std::dynamic_pointer_cast<HelpersUI::CheckboxControl>( layout_->findControl( "createCaseLocally" ) ) )
        {
            createLocallyCheckbox->check( createCaseLocally_ );
            createLocallyCheckbox->setOnCheck( [this]( const bool val ) { createCaseLocally_ = val; } );
            createLocallyCheckbox->setHideCallback(
                []() { return !( isUseCaseStandaloneLocal() && CaseManagement::isUseCaseManagementServiceCloud() ); } );
            createLocallyCheckbox->setEnablementCallback(
                [this]()
                {
                    std::string disableReason =
                        allowAddFileForCreateCase() ? "" : s_tr( forbidAddFilesForCreateTooltip );
                    return disableReason;
                } );
        }

        if ( auto uploadCbctScanCheckbox = std::dynamic_pointer_cast<HelpersUI::CheckboxControl>(
                 layout_->findControl( "uploadCbctScanCheckBox" ) ) )
        {
            uploadCbctScanCheckbox->check( uploadCBCTScan_ );
            uploadCbctScanCheckbox->setOnCheck( [this]( const bool val ) { uploadCBCTScan_ = val; } );
            uploadCbctScanCheckbox->setHideCallback(
                [this]() { return !isNeedToCreateCaseOnServer_() || !sIsAllowUploadCBCTOnServer(); } );
        }

        if ( auto cancelButton =
                 std::dynamic_pointer_cast<HelpersUI::ButtonControl>( layout_->findControl( "cancelButton" ) ) )
            cancelButton->setOnPress( [this]() { hideDialog_(); } );

        if ( auto createButton =
                 std::dynamic_pointer_cast<HelpersUI::ButtonControl>( layout_->findControl( "createButton" ) ) )
        {
            createButton->setOnPress( [this]() { onCreateOrImport_(); } );
            createButton->setEnablementCallback(
                [this]()
                {
                    std::string disableReason;
                    if ( upperScan_.empty() && lowerScan_.empty() )
                    {
                        disableReason = Utils::Strings::appendNewLine(
                            disableReason, s_tr( "Required at least one of the Upper or Lower scans" ) );

                        if ( sIsAllowImportCaseOnServer() )
                        {
                            if ( importFilePath_.empty() )
                            {
                                disableReason += s_tr( " or case for import to CMS" );
                            }
                            else
                            {
                                disableReason.clear();
                            }
                        }
                    }
                    if ( getCaseName().empty() )
                        disableReason =
                            Utils::Strings::appendNewLine( disableReason, s_tr( "Required \"Name Your Case\" " ) );
                    if ( sIsRequiredPatientData() )
                    {
                        if ( getText( "patientFirstNameInput" ).empty() )
                            disableReason = Utils::Strings::appendNewLine(
                                disableReason, s_tr( "Required \"Patient First Name\"" ) );

                        if ( getText( "patientLastNameInput" ).empty() )
                            disableReason = Utils::Strings::appendNewLine(
                                disableReason, s_tr( "Required \"Patient Last Name\"" ) );
                    }

                    if ( refinement_ )
                    {
                        const auto parentCodeReason = parentCaseCode_().empty()
                            ? s_tr( "Required \"Parent case code\"" )
                            : malformedParentCaseCodeReason_();
                        if ( !parentCodeReason.empty() )
                            disableReason = Utils::Strings::appendNewLine( disableReason, parentCodeReason );
                    }

                    if ( !upperScan_.empty() && !lowerScan_.empty() && upperScan_.filename() == lowerScan_.filename() )
                        disableReason = Utils::Strings::appendNewLine(
                            disableReason, s_tr( "Upper and Lower jaw scans must be different files" ) );

                    return disableReason;
                } );
        }
        if ( auto loadFolderButton =
                 std::dynamic_pointer_cast<HelpersUI::ButtonControl>( layout_->findControl( "loadFolderButton" ) ) )
        {
            loadFolderButton->setOnPress(
                [this]()
                {
                    MR::openFolderDialogAsync(
                        [this]( const std::filesystem::path& folder )
                        {
                            if ( folder.empty() )
                                return;

                            LastFolderHelper::setLastFolder( cLastJawKey, folder );
                            loadIOScansFolder_( folder );
                        },
                        LastFolderHelper::getLastFolder( cLastJawKey ) );
                } );
            loadFolderButton->setEnablementCallback(
                [this]()
                {
                    std::string disableReason =
                        allowAddFileForCreateCase() ? "" : s_tr( forbidAddFilesForCreateTooltip );
                    return disableReason;
                } );
            loadFolderButton->setHideCallback( []() { return !DeveloperModePlugin::isDeveloperModeEnabled(); } );
        }
        if ( auto initialScansCleanupCheckBox = std::dynamic_pointer_cast<HelpersUI::CheckboxControl>(
                 layout_->findControl( "initialScansCleanupCheck" ) ) )
        {
            initialScansCleanupCheckBox->setEnablementCallback(
                [this]()
                {
                    std::string disableReason =
                        allowAddFileForCreateCase() ? "" : s_tr( forbidAddFilesForCreateTooltip );
                    return disableReason;
                } );
        }
        if ( auto loadSupplementaryFileButton = std::dynamic_pointer_cast<HelpersUI::ButtonControl>(
                 layout_->findControl( "loadSupplementaryFileButton" ) ) )
        {
            loadSupplementaryFileButton->setOnPress(
                [this]()
                {
                    MR::FileParameters params;
                    params.filters.push_back( { s_tr( "Any file" ), "*.*" } );
                    params.baseFolder = LastFolderHelper::getLastFolder( cLastSupplementaryKey );

                    MR::openFileDialogAsync(
                        [this]( const std::filesystem::path& file )
                        {
                            if ( file.empty() )
                                return;

                            const bool alreadyAdded = std::any_of(
                                supplementaryFiles_.begin(), supplementaryFiles_.end(),
                                [&file]( const std::filesystem::path& f ) { return f.filename() == file.filename(); } );

                            if ( alreadyAdded )
                            {
                                Logs::warn( "Duplicate supplementary file: {}", MR::utf8string( file.filename() ) );
                                MR::CommandLoop::appendCommand(
                                    [file]
                                    {
                                        MR::pushNotification(
                                            { .text = fmt::format(
                                                  f_tr( "File '{}' is already added." ),
                                                  MR::utf8string( file.filename() ) ),
                                              .type = MR::NotificationType::Warning } );
                                    } );

                                return;
                            }

                            supplementaryFiles_.push_back( file );
                            LastFolderHelper::setLastFolder( cLastSupplementaryKey, file.parent_path() );
                        },
                        params );
                } );
            loadSupplementaryFileButton->setEnablementCallback(
                [this]()
                {
                    std::string disableReason =
                        allowAddFileForCreateCase() ? "" : s_tr( forbidAddFilesForCreateTooltip );
                    return disableReason;
                } );
        }

        if ( auto caseNameInput =
                 std::dynamic_pointer_cast<HelpersUI::TextInputControl>( layout_->findControl( "nameCaseInput" ) ) )
        {
            caseNameInput->setFilter(
                []( ImWchar c )
                {
                    if ( !std::iswprint( c ) )
                        return true;

                    // convert unicode symbol to utf8
                    char w_buf[5];
                    std::string symbol = ImTextCharToUtf8( w_buf, (unsigned int)c );
                    const char* cmp = strstr( INVALID_CASE_NAME_CHARACTERS, symbol.c_str() );
                    Logs::trace( "{}", symbol );
                    return cmp != nullptr;
                } );
        }
        setCaseName( DEFAULT_CASE_NAME );
    }
}

bool NewCasePlugin::loadIOScansFolder_( const std::filesystem::path& folder )
{
    std::error_code ec;
    if ( folder.empty() || !std::filesystem::is_directory( folder, ec ) )
        return false;

    std::set<std::filesystem::path> files, recognizedUpper, recognizedLower;
    files.clear();
    recognizedUpper.clear();
    recognizedLower.clear();
    collectFiles( folder, files, recognizedUpper, recognizedLower );

    const bool found = !recognizedUpper.empty() || !recognizedLower.empty();
    if ( found )
    {
        if ( !recognizedUpper.empty() )
            upperScan_ = *recognizedUpper.begin();
        if ( !recognizedLower.empty() )
            lowerScan_ = *recognizedLower.begin();

        updateFileInfo( folder );
    }
    return found;
}

void NewCasePlugin::updateMode_()
{
    bool allowScans = importFilePath_.empty();

    bool allowImport = upperScan_.empty() && lowerScan_.empty() && scansFolderPath_.empty() &&
        cbctFolderPath_.empty() && supplementaryFiles_.empty();

    if ( allowScans && allowImport )
    {
        mode_ = Mode::Unknown;
    }
    else if ( allowScans )
    {
        mode_ = Mode::Create;
    }
    else if ( allowImport )
    {
        mode_ = Mode::Import;
    }
    else
        assert( allowScans || allowImport );
}

bool NewCasePlugin::allowAddFileForCreateCase()
{
    return mode_ == Mode::Create || mode_ == Mode::Unknown;
}

bool NewCasePlugin::allowAddFileForImportCase()
{
    return mode_ == Mode::Import || mode_ == Mode::Unknown;
}

void NewCasePlugin::drawPendingModals_( const bool restoreDialogAfterClose )
{
    if ( !error_.empty() )
    {
        if ( !HelpersUI::ImGuiDrawModalDialog(
                 { .dialogType = HelpersUI::ModalDialogType::Error,
                   .name = s_tr( "Create New Case Error!" ),
                   .texts = { error_ } } ) )
        {
            error_.clear();
            if ( restoreDialogAfterClose )
                newCaseDialogVisible_ = true;
        }
        return;
    }
    if ( !warning_.empty() )
    {
        if ( !HelpersUI::ImGuiDrawModalDialog(
                 { .dialogType = HelpersUI::ModalDialogType::Warning,
                   .name = s_tr( "Create New Case Warning!" ),
                   .texts = { warning_ } } ) )
        {
            warning_.clear();
        }
    }
}

void NewCasePlugin::preDraw_()
{
    updateMode_();

    // while the dialog is up its own modals are nested inside it, so it stays visible behind them
    if ( !newCaseDialogVisible_ && ( !error_.empty() || !warning_.empty() ) )
    {
        drawPendingModals_( true );
        return;
    }

    if ( !newCaseDialogVisible_ || !style_ )
    {
        ImGuiHelpers::closePopup( NEWCASE_DIALOG_ID );
        return;
    }

    // Everything filled from the parent belongs to the code it was loaded from, so editing that code
    // invalidates it - and in a refinement the patient cannot be retyped by hand. Drop it all and let
    // Load fill it in again.
    if ( refinement_ )
    {
        if ( const auto parentCode = getText( "parentCaseCodeInput" ); parentCode != lastSeenParentCode_ )
        {
            lastSeenParentCode_ = parentCode;
            resetParentCase_();
        }
    }

    ImGui::EnqueuePopup( NEWCASE_DIALOG_ID );

    const auto useStyle = HelpersUI::WithStyle( "NewCaseWindow" );
    if ( dragActive_ )
        dragTarget_ = NewCaseDragDropTarget::Dialog; // will be overridden later cause it's immediate mode GUI

    // full-bleed: fill the whole viewport below the top ribbon tab bar; the dim veil covers the rest.
    // NB: anchor to the viewport position, not {0,0} - on Windows the main viewport is in screen coordinates
    const auto* mainViewport = ImGui::GetMainViewport();
    float topOffset = 0.f;
    if ( const auto ribbonMenu = MR::Viewer::instance()->getMenuPluginAs<MR::RibbonMenu>() )
        topOffset = float( ribbonMenu->getTopPanelHiddenHeight() ) * MR::UI::scale();

    const float windowWidth = mainViewport->Size.x;
    const float windowHeight = mainViewport->Size.y - topOffset;

    ImGui::SetNextWindowSize( { windowWidth, windowHeight } );
    ImGui::SetNextWindowPos( { mainViewport->Pos.x, mainViewport->Pos.y + topOffset } );

    const float menuScaling = MR::UI::scale();

    bool open = true;
    // the layout always spans the window: a cramped window is absorbed by the scroll area between the
    // header and the footer, so that Cancel and Create Case never leave the screen
    const float layoutHeightUnscaled = windowHeight / menuScaling;
    ImGuiWindowFlags dialogFlags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoScrollbar;

    if ( ImGui::BeginModalNoAnimation( NEWCASE_DIALOG_ID, &open, dialogFlags ) )
    {
        MR::UI::TestEngine::pushTree( NEWCASE_DIALOG_ID );

        // have to downscale rect
        layout_->draw( { windowWidth / menuScaling, layoutHeightUnscaled } );
        drawPendingModals_( false );
        MR::UI::TestEngine::popTree();

        ImGui::EndPopup();
    }
}

bool NewCasePlugin::drawActionButton_( const std::string& name, const MR::Vector2f& size )
{
    HelpersUI::WithStyle styleGuard( "NewCaseActionButton" );

    MR::Vector2f iconSize = { style_->typeButtonIconWidth(), style_->typeButtonIconHeight() };
    return ImGuiHelpers::plainButton( name.c_str(), convertToIm( size ) );
}

void NewCasePlugin::drawLabelForScanButton_(
    const std::string& label, const ImVec2& controlRect, bool bigText, float yOffset, const MR::Color& color )
{
    ImFont* loadedFont = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::Big );
    if ( bigText )
    {
        loadedFont = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::Headline );
    }
    ImGui::PushFont( loadedFont, 0.f /*keep current size*/ );
    std::string truncatedLabel = ImGuiHelpers::truncateText( label, controlRect.x, true );
    ImVec2 textSize = ImGui::CalcTextSize( truncatedLabel.c_str() );
    ImVec2 textPos = { ( controlRect.x - textSize.x ) / 2, yOffset };
    ImGui::SetCursorPosX( textPos.x );
    ImGui::TextColored( convertToIm( color ), "%s", truncatedLabel.c_str() );
    ImGui::PopFont();
};

bool NewCasePlugin::drawJawScanButton_(
    const NewCaseDragDropTarget dropAreaType, std::filesystem::path& scanFile, const ImVec2& controlRectUnscaled )
{
    const float menuScaling = MR::UI::scale();

    auto controlRect = controlRectUnscaled;
    controlRect.x = controlRect.x * menuScaling;
    controlRect.y = controlRect.y * menuScaling;

    const bool selected = !scanFile.empty();

    const auto dropTypeAsText = MLHelpers::JsonReflection::serializeObject( dropAreaType ).asString();
    ImTextureID texture = 0;
    ImVec2 imageSize;
    std::string label;
    std::string buttonLabel;
    bool supplementary = false;

    // The icon is fitted into a box of its own proportions, so its size is the image's own: a redrawn
    // icon then keeps its shape instead of being stretched to whatever the numbers beside it said.
    const auto takeIcon = [&]( const std::shared_ptr<MR::ImGuiImage>& image )
    {
        // an svg of an account that could not be read: the zone is drawn without its icon
        if ( !image )
            return;
        texture = image->getImTextureId();
        imageSize = { (float)image->getImageWidth(), (float)image->getImageHeight() };
    };

    if ( dropAreaType == NewCaseDragDropTarget::UpperScan )
    {
        label = s_tr( "Upper jaw" );
        buttonLabel = s_tr( "Choose file" ) + "##" + dropTypeAsText;
        takeIcon( selected ? style_->upperJawTextureActive : style_->upperJawTexture );
    }
    else if ( dropAreaType == NewCaseDragDropTarget::LowerScan )
    {
        label = s_tr( "Lower jaw" );
        buttonLabel = s_tr( "Choose file" ) + "##" + dropTypeAsText;
        takeIcon( selected ? style_->lowerJawTextureActive : style_->lowerJawTexture );
    }
    else if ( dropAreaType == NewCaseDragDropTarget::JawScans )
    {
        label = _tr( NEWCASE_DIALOG_DROP_AREA_HEADER_INTRAORAL_SCANS );
        buttonLabel = s_tr( "Choose folder" ) + "##" + dropTypeAsText;
        takeIcon( selected ? style_->jawScansFolderTextureActive : style_->jawScansFolderTexture );
    }
    else if ( dropAreaType == NewCaseDragDropTarget::CBCT )
    {
        label = _tr( NEWCASE_DIALOG_DROP_AREA_HEADER_CBCT_SCAN );
        buttonLabel = s_tr( "Choose folder" ) + "##" + dropTypeAsText;
        takeIcon( selected ? style_->cbctJawTextureActive : style_->cbctJawTexture );
    }
    else if ( dropAreaType == NewCaseDragDropTarget::SupplementaryFile )
    {
        label = _tr( NEWCASE_DIALOG_DROP_AREA_HEADER_SUPPLEMENTARY_FILES );
        takeIcon( style_->supplementaryFilesTexture );
        supplementary = true;
    }
    else if ( dropAreaType == NewCaseDragDropTarget::ImportCase )
    {
        label = s_tr( "Import Case" );
        buttonLabel = s_tr( "Choose file" ) + "##" + dropTypeAsText;
        takeIcon( selected ? style_->jawScansFolderTextureActive : style_->jawScansFolderTexture );
    }
    ImGui::SetNextWindowSize( controlRect );
    ImGui::SetNextWindowSizeConstraints( controlRect, ImVec2( -1, -1 ) );
    ImGui::SetNextWindowBgAlpha( 0.f );
    const std::string dropAreaWindowsID = fmt::format( "NewCasePlugin##DropArea{}", dropTypeAsText );

    ImGui::BeginChild( dropAreaWindowsID.c_str(), controlRect, false, ImGuiWindowFlags_NoScrollbar );

    const auto savedPos = ImGui::GetCursorPos();

    const float itemSpacingY = scaleScreenPoint( 14.f );
    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { 0.f, itemSpacingY } );

    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const auto dropAreaStart = ImGui::GetWindowPos();
    const ImRect bb( dropAreaStart, addVec( dropAreaStart, controlRect ) );

    // draw rounded rect
    {
        unsigned int areaBackgroundColor;
        bool renderBorder = true;
        bool hoveredByDrag = false;
        const auto dragPos = dragPos_ + MR::ImGuiMV::GetMainViewportShift();
        if ( dragActive_ && bb.Contains( dragPos ) )
            hoveredByDrag = true;

        if ( hoveredByDrag )
        {
            dragTarget_ = dropAreaType;

            areaBackgroundColor = style_->borderColor().getUInt32();
            renderBorder = true;
        }
        else
        {
            // filled state: light grey fill with the dashed border kept (per design)
            areaBackgroundColor =
                selected ? style_->filledAreaColor().getUInt32() : style_->getBackgroundColor().getUInt32();
            renderBorder = true;
        }
        const auto drawList = window->DrawList;
        drawList->AddRectFilled(
            bb.Min, bb.Max, areaBackgroundColor, style_->dialogCornerRadius(), ImDrawFlags_RoundCornersAll );

        if ( renderBorder )
        {
            // dashed rounded border, inset 1px so the child-window clip never cuts off the edges
            const ImVec2 borderMin = { bb.Min.x + 1.f, bb.Min.y + 1.f };
            const ImVec2 borderMax = { bb.Max.x - 1.f, bb.Max.y - 1.f };
            SI::UI::drawDashedRoundedRect(
                drawList, borderMin, borderMax, style_->borderColor().getUInt32(), style_->dialogCornerRadius(),
                scaleScreenPoint( 1.2f ), scaleScreenPoint( 5.f ), scaleScreenPoint( 4.f ) );
        }
    }

    // draw close button
    if ( selected && !supplementary )
    {
        const float closeButtonOffset = scaleScreenPoint( 10.f );

        ImVec2 closeButtonPos = {
            dropAreaStart.x + controlRect.x - closeButtonOffset * 2.5f, dropAreaStart.y + closeButtonOffset };
        ImVec2 closeButtonArea = { ImGui::GetFontSize(), ImGui::GetFontSize() }; // no sense to have exact size
        ImGui::SetNextWindowSize( closeButtonArea );
        ImGui::SetNextWindowSizeConstraints( closeButtonArea, ImVec2( -1, -1 ) );
        ImGui::SetNextWindowBgAlpha( 0.f );
        ImGui::SetNextWindowPos( closeButtonPos, ImGuiCond_Always );

        const std::string closeButtonAreaWindowsID =
            fmt::format( "NewCasePlugin##DropAreaCloseChild{}", dropTypeAsText );

        ImGui::BeginChild( closeButtonAreaWindowsID.c_str(), closeButtonArea, false, ImGuiWindowFlags_NoScrollbar );
        const ImGuiID id = window->GetID( fmt::format( "##NewCase{}JawSelectCloseButton", dropTypeAsText ).c_str() );
        if ( ImGui::CloseButton( id, addVec( closeButtonPos, { 0, 0 } ) ) )
        {
            scanFile.clear();

            if ( dropAreaType == NewCaseDragDropTarget::UpperScan || dropAreaType == NewCaseDragDropTarget::LowerScan )
            {
                if ( caseSpecificSettings_ )
                    caseSpecificSettings_->setJawScanStatus( !upperScan_.empty(), !lowerScan_.empty() );

                // reset IO scans folder
                scansFolderPath_.clear();
            }
        }
        ImGui::EndChild();
    }

    if ( !supplementary || supplementaryFiles_.empty() )
    {
        // Figma spec: 50px circle, 12px gap, ~16px semibold title, 4px gap, grey subtitle; block centered
        const float circleD = scaleScreenPoint( 50.f );
        const float gapIconText = scaleScreenPoint( 12.f );
        const float gapTitleSub = scaleScreenPoint( 4.f );
        ImFont* titleFont = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::BigSemiBold );
        const float titleFontSize = scaleScreenPoint( 16.f );
        const float subLineH = ImGui::GetFontSize();
        const float blockH = circleD + gapIconText + titleFontSize + gapTitleSub + subLineH;

        const float reservedBottom = supplementary ? 0.f : style_->attachButtonRect().y + 2.f * itemSpacingY;
        const float yTop = std::max( scaleScreenPoint( 16.f ), ( controlRect.y - reservedBottom - blockH ) * 0.5f );

        const ImVec2 circleCenter = { dropAreaStart.x + controlRect.x * 0.5f, dropAreaStart.y + yTop + circleD * 0.5f };
        window->DrawList->AddCircleFilled(
            circleCenter, circleD * 0.5f, style_->iconCircleColor( selected ).getUInt32() );

        // fit within 24px per Figma, preserving the texture's native aspect ratio (jaw icons are wide)
        if ( texture )
        {
            const float iconMaxSide = scaleScreenPoint( cZoneIconSide );
            const float iconFit = std::min( iconMaxSide / imageSize.x, iconMaxSide / imageSize.y );
            const ImVec2 zoneIconSize = { imageSize.x * iconFit, imageSize.y * iconFit };
            ImGui::SetCursorPosX( ( controlRect.x - zoneIconSize.x ) / 2 );
            ImGui::SetCursorPosY( yTop + ( circleD - zoneIconSize.y ) * 0.5f );
            {
                const ImVec2 iconScreenPos = ImGui::GetCursorScreenPos();
                window->DrawList->AddImage(
                    texture, iconScreenPos, { iconScreenPos.x + zoneIconSize.x, iconScreenPos.y + zoneIconSize.y },
                    { 0, 1 }, { 1, 0 },
                    selected ? style_->selectedScanIconColor().getUInt32() : style_->getActiveIconColor().getUInt32() );
                ImGui::Dummy( zoneIconSize );
            }
        }

        if ( titleFont )
        {
            const ImVec2 titlePx = titleFont->CalcTextSizeA( titleFontSize, FLT_MAX, 0.f, label.c_str() );
            window->DrawList->AddText(
                titleFont, titleFontSize,
                { dropAreaStart.x + ( controlRect.x - titlePx.x ) * 0.5f,
                  dropAreaStart.y + yTop + circleD + gapIconText },
                style_->titleTextColor().getUInt32(), label.c_str() );
        }

        ImGui::SetCursorPosY( yTop + circleD + gapIconText + titleFontSize + gapTitleSub );
        const std::string scanLabel = getScanAreaLabel( scanFile, dropAreaType, caseType_ );
        drawLabelForScanButton_( scanLabel, controlRect, false, 0.f, style_->subtitleTextColor() );
    }
    else if ( supplementary )
    {
        drawSupplementaryTable_( savedPos );
    }

    // draw attach button: colored icon (green = file picker, blue = folder picker) with dark label, per design
    bool pressed = false;
    if ( !supplementary )
    {
        ImGui::SetCursorPosX( ( controlRect.x - style_->attachButtonRect().x ) / 2 );
        ImGui::SetCursorPosY( controlRect.y - style_->attachButtonRect().y - itemSpacingY );

        const bool folderPicker =
            dropAreaType == NewCaseDragDropTarget::JawScans || dropAreaType == NewCaseDragDropTarget::CBCT;
        const unsigned int iconColor =
            folderPicker ? style_->folderAccentColor().getUInt32() : style_->accentColor().getUInt32();

        // same pill as ButtonControl's picker buttons; style supplies fill/hover/border/label colors
        const std::string visibleLabel = buttonLabel.substr( 0, buttonLabel.find( "##" ) );
        auto withStyle = HelpersUI::WithStyle( cAttachButtonStyle );
        pressed = HelpersUI::drawIconPillButton(
            "##" + buttonLabel, style_->attachButtonRect(), SI::UI::cAttachIcon, scaleScreenPoint( 16.f ), iconColor,
            visibleLabel );
    }

    ImGui::PopStyleVar();

    ImGui::EndChild();
    return pressed;
}

bool NewCasePlugin::drawJawScansFolderButton_(
    std::filesystem::path& jawScansFolder, const ImVec2& controlRectUnscaled )
{
    bool forbidAddFileForCreate = !allowAddFileForCreateCase();
    ImGui::BeginDisabled( forbidAddFileForCreate );
    bool res = drawJawScanButton_( NewCaseDragDropTarget::JawScans, jawScansFolder, controlRectUnscaled );
    ImGui::EndDisabled();
    if ( forbidAddFileForCreate )
        ImGuiHelpers::setDisabledTooltipIfHovered( _tr( forbidAddFilesForCreateTooltip ) );
    return res;
}

bool NewCasePlugin::drawCBCTScanButton_( std::filesystem::path& cbctFolder, const ImVec2& controlRectUnscaled )
{
    bool forbidAddFileForCreate = !allowAddFileForCreateCase();
    ImGui::BeginDisabled( forbidAddFileForCreate );
    bool res = drawJawScanButton_( NewCaseDragDropTarget::CBCT, cbctFolder, controlRectUnscaled );
    ImGui::EndDisabled();
    if ( forbidAddFileForCreate )
        ImGuiHelpers::setDisabledTooltipIfHovered( _tr( forbidAddFilesForCreateTooltip ) );
    return res;
}

void NewCasePlugin::drawSupplementaryTable_( const ImVec2& pos )
{
    const float menuScaling = MR::UI::scale();

    const ImVec2 startOffset = { 16 * menuScaling, 16 * menuScaling };
    ImGui::SetCursorPos( addVec( pos, startOffset ) );

    if ( ImGui::BeginTable( "#supplementaryFilesTable", 2, ImGuiTableFlags_NoSavedSettings ) )
    {
        const float p = ImGui::GetStyle().CellPadding.x;
        const ImVec2 iconButtonRectSize = { 20 * menuScaling, 20 * menuScaling };
        const float iconButtonColumnSize = iconButtonRectSize.x + 2 * p + startOffset.x;

        ImGui::TableSetupColumn(
            "", ImGuiTableColumnFlags_WidthFixed, ImGui::GetContentRegionAvail().x - iconButtonColumnSize );
        ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, iconButtonColumnSize );

        // in text colour, as png icon was: red of file would shout in list
        const ImVec4 textColor = ImGui::GetStyleColorVec4( ImGuiCol_Text );
        const MR::Color removeIconColor( textColor.x, textColor.y, textColor.z, textColor.w );
        const MR::Vector2f removeIconSize{ 16 * menuScaling, 16 * menuScaling };

        int count = 0;
        int indexForRemove = -1;
        for ( const auto& file : supplementaryFiles_ )
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text( "%s", MR::utf8string( file.filename() ).c_str() );
            ImGui::TableNextColumn();

            if ( ImGuiHelpers::buttonIconicSvg(
                     SI::UI::cDeleteIcon, removeIconSize, fmt::format( "##{}", count ).c_str(), iconButtonRectSize,
                     nullptr, nullptr, {}, ImGuiHelpers::IconVAlign::Center, ImGuiKey_None, false, removeIconColor ) )
            {
                indexForRemove = count;
            }
            count++;
        }
        if ( indexForRemove >= 0 )
        {
            supplementaryFiles_.erase( supplementaryFiles_.begin() + indexForRemove );
        }
        ImGui::EndTable();
    }
}

void NewCasePlugin::drawSupplementaryData_( const ImVec2& controlRectUnscaled )
{
    bool forbidAddFileForCreate = !allowAddFileForCreateCase();
    ImGui::BeginDisabled( forbidAddFileForCreate );
    std::filesystem::path path;
    drawJawScanButton_( NewCaseDragDropTarget::SupplementaryFile, path, controlRectUnscaled );
    ImGui::EndDisabled();
    if ( forbidAddFileForCreate )
        ImGuiHelpers::setDisabledTooltipIfHovered( _tr( forbidAddFilesForCreateTooltip ) );
}

void NewCasePlugin::drawJawLoadingArea_( const JawType jawType, const ImVec2& rect )
{
    bool forbidAddFileForCreate = !allowAddFileForCreateCase();
    ImGui::BeginDisabled( forbidAddFileForCreate );
    auto& scan = ( jawType == JawType::Upper ? upperScan_ : lowerScan_ );
    if ( drawJawScanButton_(
             jawType == JawType::Upper ? NewCaseDragDropTarget::UpperScan : NewCaseDragDropTarget::LowerScan, scan,
             rect ) )
    {
        MR::FileParameters params;
        params.filters.push_back( { s_tr( "Any file" ), "*.*" } );
        params.filters.push_back( { s_tr( "STL File" ), "*.stl" } );
        params.filters.push_back( { s_tr( "Polygon File Format (.ply)" ), "*.ply" } );
        params.filters.push_back( { s_tr( "Compact triangle-based mesh (.ctm)" ), "*.ctm" } );
        params.filters.push_back( { s_tr( "OBJ Geometry Format(.obj)" ), "*.obj" } );
        params.baseFolder = LastFolderHelper::getLastFolder( cLastJawKey );

        MR::openFileDialogAsync(
            [this, &scan]( const std::filesystem::path& file )
            {
                if ( testFileExists( file ) )
                {
                    scan = file;
                    updateFileInfo( file );

                    LastFolderHelper::setLastFolder( cLastJawKey, file.parent_path() );
                }
            },
            params );
    }
    ImGui::EndDisabled();
    if ( forbidAddFileForCreate )
        ImGuiHelpers::setDisabledTooltipIfHovered( _tr( forbidAddFilesForCreateTooltip ) );
}

void NewCasePlugin::drawCaseTypeSelectionArea_( const ImVec2& parentRect )
{
    if ( caseSpecificSettings_ )
    {
        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + style_->paddingY() * 0.5f );
        caseSpecificSettings_->draw( *style_, parentRect );
    }
    ImGui::SetCursorPosX( style_->paddingX() );
}

std::string NewCasePlugin::getText( const std::string& controlID ) const
{
    auto control = std::dynamic_pointer_cast<HelpersUI::TextInputControl>( layout_->findControl( controlID ) );
    if ( control )
        return control->getText();

    return "";
}

bool NewCasePlugin::setText( const std::string& controlID, const std::string& text ) const
{
    if ( auto control = std::dynamic_pointer_cast<HelpersUI::TextInputControl>( layout_->findControl( controlID ) ) )
    {
        control->setText( text );
        return true;
    }
    return false;
}

MR::Expected<std::string> NewCasePlugin::updateCaseStrategyAndRestrictions_()
{
    treatmentPlanStrategy_ = {};
    treatmentRestrictions_.clear();
    stageRestrictions_.clear();

    const auto& treatmentPlanStrategy = DataModel::readDefaultStageRestrictionsPreset();
    if ( const auto names = DataModel::readStageRestrictionPresetNames();
         std::find( names.begin(), names.end(), treatmentPlanStrategy ) == names.end() )
    {
        const std::string formats = std::accumulate(
            names.begin(), names.end(), std::string(),
            []( std::string a, const std::string& b )
            {
                if ( !a.empty() )
                {
                    a += ", ";
                }
                return a + b;
            } );
        return MR::unexpected(
            fmt::format(
                f_tr( "Wrong default case type; type: {}, avaliable: [{}]" ), treatmentPlanStrategy, formats ) );
    }
    auto stageRestrictions = DataModel::readStageRestrictions( treatmentPlanStrategy );
    if ( !stageRestrictions.has_value() )
    {
        return MR::unexpected( stageRestrictions.error() );
    }
    const std::string treatmentRestrictionsProfile = "Normal";
    auto treatmentRestrictions = DataModel::readTreatmentRestrictions( treatmentRestrictionsProfile );
    if ( !treatmentRestrictions.has_value() )
    {
        return MR::unexpected( treatmentRestrictions.error() );
    }
    treatmentPlanStrategy_ = treatmentPlanStrategy;
    treatmentRestrictions_ = treatmentRestrictions.value();
    stageRestrictions_ = stageRestrictions.value();
    return {};
}

void NewCasePlugin::createCaseFiles_(
    const bool onServer, const std::vector<CaseManagement::Scan>& scans, const bool uploadScans,
    const bool uploadCBCTScans )
{
    std::optional<CaseManagement::CbctUploadData> cbctData;
    if ( onServer && uploadCBCTScans && !cbctFolderPath_.empty() )
    {
        const auto callbackUploadCBCTError = []( const std::string& error )
        {
            MR::pushNotification( { .text = error, .type = MR::NotificationType::Error } );
        };
        cbctData = CaseManagement::CbctUploadData{
            .cbctDataName = cbctFolderPath_.stem(),
            .cbctDataPath = cbctFolderPath_,
            .callbackError = callbackUploadCBCTError };
    }
    const auto callbackSuccess = [this]()
    {
        onCaseCreated_();
    };
    const auto callbackError = [this, onServer]( const std::string& error )
    {
        if ( onServer )
        {
            DataModel::Case::instance().reset();
            MR::pushNotification( { .text = error, .type = MR::NotificationType::Error } );
            error_ = error;
        }
        else
        {
            // if we cant't save files to case folder ( eq user has no permissions ) user can save file via "Save As"
            // later
            warning_ = error;
            MR::pushNotification( { .text = error, .type = MR::NotificationType::Warning } );
            onCaseCreated_();
        }
    };
    CaseManagement::createCaseWithProgress(
        onServer, scans, uploadScans, cbctData, supplementaryFiles_, callbackSuccess, callbackError );
}

bool NewCasePlugin::isNeedToCreateCaseOnServer_() const
{
    bool createCaseOnServer = CaseManagement::isUseCaseManagementServiceCloud();
    if ( createCaseOnServer && isUseCaseStandaloneLocal() )
        createCaseOnServer = !createCaseLocally_;
    return createCaseOnServer;
}

void NewCasePlugin::onCreateOrImport_()
{
    const auto task = [this]()
    {
        if ( importFilePath_.empty() )
            onCreate_();
        else
            onImport_();
    };

    bool showModal = false;
    const bool createCaseOnServer = isNeedToCreateCaseOnServer_();
    if ( createCaseOnServer )
    {
        std::string error;
        auto blockType = sCheckBlockCreationIfCaseNameExists( getCaseName(), error );
        if ( blockType == CheckCaseName::NONE )
        {
            blockType = sCheckBlockCreationIfCaseExternalIDExists( getText( "externalIDInput" ), error );
        }

        if ( blockType != CheckCaseName::NONE )
        {
            showModal = true;
            if ( blockType == CheckCaseName::BLOCK )
                error_ = error;
            else
            {
                newCaseDialogVisible_ = false;
                HelpersUI::ImGuiShowModalDialog(
                    { .dialogType = HelpersUI::ModalDialogType::YesNo,
                      .name = s_tr( "Create New Case Warning!" ),
                      .texts = { { error }, { s_tr( "Continue case creation ?" ) } },
                      .okYesCallback = task,
                      .noCallback = [this]() { newCaseDialogVisible_ = true; } } );
            }
        }
    }
    if ( !showModal )
        task();
}

void NewCasePlugin::onCreate_()
{
    unsigned int numTasks = 0;
    if ( testFileExists( upperScan_ ) || testFileExists( lowerScan_ ) )
    {
        numTasks = 1;
    }
    if ( numTasks == 0 )
    {
        error_ = s_tr( "No input data provided" );
        return;
    }
    // empty folder or one with no DICOM file: told at once, dialog stays for another folder to be chosen
    if ( !cbctFolderPath_.empty() && !MR::VoxelsLoad::isDicomFolder( cbctFolderPath_ ) )
    {
        error_ = sCbctNotReadMessage( cbctFolderPath_ );
        return;
    }
    if ( !cbctFolderPath_.empty() )
        ++numTasks;

    if ( const auto resUpdateStrategy = updateCaseStrategyAndRestrictions_(); !resUpdateStrategy )
    {
        error_ = resUpdateStrategy.error();
        return;
    }

    const bool createCaseOnServer = isNeedToCreateCaseOnServer_();
    const bool uploadCBCTOnServer = createCaseOnServer && uploadCBCTScan_;

    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Load scans" ),
        [this, createCaseOnServer, uploadCBCTOnServer]() -> std::function<void()>
        {
            CaseManagement::PrepareScansResult preparedScans;
            std::string error;

            const auto progress = MR::ProgressBar::callBackSetProgress;

            MR::ProgressBar::nextTask( _tr( "Prepare jaw scans" ) );
            {
                auto prepareScansResult = CaseManagement::prepareScans(
                    caseType_, upperScan_, lowerScan_, initialScansCleanUpSettings_.applyByDefault,
                    initialScansCleanUpSettings_, progress );

                if ( prepareScansResult )
                    preparedScans = std::move( prepareScansResult.value() );
                else
                    error = prepareScansResult.error();
            }

            std::shared_ptr<DataModel::SkullVoxels> skullObject;
            if ( error.empty() && !cbctFolderPath_.empty() )
            {
                MR::ProgressBar::nextTask( _tr( "Loading CBCT data" ) );
                // Currently it is assumed technician can give folder exactly. But sometimes it is not!
                // We may need to inspect and delecyt first;
                skullObject = Utils::loadCBCTDataAndCreateSkullObject( cbctFolderPath_, 1, progress );
            }
            // folder was given and nothing came of it: case is not made without CBCT user asked for.
            // Loading that was canceled comes to nothing too, and is no error
            const bool cbctNotRead =
                error.empty() && !cbctFolderPath_.empty() && !skullObject && !MR::ProgressBar::isCanceled();

            return [this, createCaseOnServer, preparedScans, skullObject, uploadCBCTOnServer, error, cbctNotRead]()
            {
                if ( !error.empty() )
                {
                    error_ = error;
                    return;
                }
                if ( cbctNotRead )
                {
                    error_ = sCbctNotReadMessage( cbctFolderPath_ );
                    return;
                }
                if ( !preparedScans.scans.empty() )
                {
                    auto defaultToothChart =
                        MLHelpers::getConfig<DataModel::ToothChart, "personal.DefaultToothChart">();
                    const bool keepOriginalScansInCase =
                        MLHelpers::getConfig<bool, "technical.NewCase.keepOriginalScansInCase">();

                    DataModel::CaseMetadata caseMetadata;
                    caseMetadata.caseName = getCaseName();
                    caseMetadata.caseType = caseType_;
                    caseMetadata.doctorFirstName = getText( "doctorFirstNameInput" );
                    caseMetadata.doctorLastName = getText( "doctorLastNameInput" );
                    caseMetadata.patientFirstName = getText( "patientFirstNameInput" );
                    caseMetadata.patientLastName = getText( "patientLastNameInput" );
                    // The server wants the fields filled even where the application does not ask for them
                    if ( !sIsRequiredPatientData() )
                    {
                        if ( caseMetadata.patientFirstName.empty() )
                            caseMetadata.patientFirstName = "-";
                        if ( caseMetadata.patientLastName.empty() )
                            caseMetadata.patientLastName = "-";
                    }
                    caseMetadata.externalId = getText( "externalIDInput" );
                    caseMetadata.comment = getText( "commentInput" );
                    if ( refinement_ )
                        caseMetadata.parentCaseCMSId = parentCaseCode_();

                    if ( CaseManagement::createCaseFromScans(
                             getCaseName(), std::move( caseMetadata ), preparedScans, std::move( defaultToothChart ),
                             keepOriginalScansInCase, treatmentPlanStrategy_, treatmentRestrictions_,
                             stageRestrictions_ ) )
                    {
                        const auto& jawPair = DataModel::getActiveJawPair();
                        if ( caseSpecificSettings_ )
                            caseSpecificSettings_->apply( jawPair );

                        if ( skullObject )
                            DataModel::setCaseCBCT( { .folder = cbctFolderPath_ }, skullObject );
                        Visibility::setJawScansVisible( false, jawPair );

                        if ( !createCaseOnServer )
                        {
                            // if case opened locally save path to it
                            DataModel::Case::instance().setCaseFolder( suggestedCasePath_ );
                        }
                        createCaseFiles_(
                            createCaseOnServer, preparedScans.scans, true,
                            skullObject.operator bool() && uploadCBCTOnServer );
                    }
                }
            };
        },
        numTasks );
    hideDialog_();
}

void NewCasePlugin::onImport_()
{
    if ( !testFileExists( importFilePath_ ) )
    {
        // error_ is shown whether dialog is up or hidden behind question about name, and brings dialog back
        const std::string path = PathUtils::pathToString( importFilePath_ );
        Logs::error( "Import file does not exist or is inaccessible: {}", path );
        error_ = fmt::format( f_tr( "File {} not found" ), path );
        return;
    }
    // zone takes no file then: said once more for whoever starts import another way
    if ( const std::string forbiddenReason = importForbiddenReason_(); !forbiddenReason.empty() )
    {
        Logs::error( "Import of case is asked for where it is not allowed: no permission, or cases are made locally" );
        error_ = forbiddenReason;
        return;
    }

    auto importFile = importFilePath_;
    const auto callbackSuccess = [this]()
    {
        LastFolderHelper::setLastFolder( KEY_LAST_CASE_ZIP, importFilePath_.parent_path() );
        // lock of the file is of case it was saved from: what is imported is a copy, with record of its own
        if ( DataModel::isCaseOpened() )
        {
            DataModel::Case& theCase = DataModel::Case::instance();
            theCase.lock( false );
            theCase.setCaseName( getCaseName() );
            if ( auto str = getText( "doctorFirstNameInput" ); !str.empty() )
                theCase.setDoctorFirstName( str );
            if ( auto str = getText( "doctorLastNameInput" ); !str.empty() )
                theCase.setDoctorLastName( str );
            if ( auto str = getText( "patientFirstNameInput" ); !str.empty() )
                theCase.setPatientFirstName( str );
            if ( auto str = getText( "patientLastNameInput" ); !str.empty() )
                theCase.setPatientLastName( str );

            if ( !sIsRequiredPatientData() )
            {
                if ( theCase.getPatientFirstName().empty() )
                    theCase.setPatientFirstName( "-" );
                if ( theCase.getPatientLastName().empty() )
                    theCase.setPatientLastName( "-" );
            }

            if ( auto str = getText( "externalIDInput" ); !str.empty() )
                theCase.setExternalId( str );
            if ( auto str = getText( "commentInput" ); !str.empty() )
                theCase.setComment( str );

            // From here on, as a new case is made: record in CMS with the lock, case file saved, IN_PROGRESS - on a
            // worker behind progress of its own, and CaseOpened once all of it is done. A failure drops the case.
            // Unlike a new one the case is a finished one, so what a save puts beside case file is saved then too
            theCase.setCaseStatus( CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::IN_PROGRESS ) );
            // code the file was saved with is of another record: with no folder the case would pass for that one
            // of CMS until its own code comes
            theCase.setCloudCMSId( {} );
            theCase.invalidateCaseFolder();
            CaseManagement::createCaseWithProgress(
                /*onServer=*/true, /*scans=*/{}, /*uploadScans=*/false, /*cbctData=*/{}, /*supplementaryFiles=*/{},
                []()
                {
                    DataModel::signal()( Event::Type::CaseOpened );
                    // after CaseOpened: preview file, where config asks for it, and screenshots are made of scene
                    // its subscribers set up. Case file is on server already and is not sent again
                    CaseManagement::saveCaseWithProgress(
                        { .saveViewerPreviewFile = CaseManagement::isSaveViewerPreviewFileEveryCaseSaving(),
                          .previews = CaseManagement::Previews::OnSave,
                          .saveCaseFile = false },
                        []() { MR::getViewerInstance().getGlobalHistoryStore()->setSavedState(); },
                        []( const std::string& error ) { CaseManagement::showSaveError( error ); } );
                },
                [this]( const std::string& error )
                {
                    DataModel::Case::instance().reset();
                    MR::pushNotification( { .text = error, .type = MR::NotificationType::Error } );
                    error_ = error;
                } );
        }
        else
        {
            // file was read and holds no jaws: nothing to import, and no case is left open locally
            Logs::error( "Import of case: file holds no case, {}", PathUtils::pathToString( importFilePath_ ) );
            DataModel::Case::instance().reset();
            error_ = s_tr( CHECKER_NO_CASE_OPENED );
        }
    };
    const auto callbackError = [this]( const std::string& error )
    {
        MR::pushNotification( { .text = error, .type = MR::NotificationType::Error } );
        error_ = error;
    };
    // CaseOpened is sent once, when case is made in CMS - not when file has been read
    CaseManagement::openCaseLocalWithProgress(
        importFilePath_, callbackSuccess, callbackError, /*sendCaseOpened=*/false );
    hideDialog_();
}

void NewCasePlugin::onCaseCreated_() const
{
    DataModel::signal()( Event::Type::CaseOpened );

    if ( auto* workflowPlugin = WorkflowPlugin::instance() )
    {
        if ( MLHelpers::getConfig<bool, "technical.NewCase.autoPressNextButton">() &&
             workflowPlugin->isAvailable( {} ).empty() )
        {
            workflowPlugin->action();
        }
    }
}

void NewCasePlugin::dragEntrance_( bool enter )
{
    if ( newCaseDialogVisible_ )
        dragActive_ = enter;
}

bool NewCasePlugin::dragOver_( int x, int y )
{
    dragPos_ = { (float)x, (float)y };
    return dragActive_;
}

bool NewCasePlugin::onDragEnd_( MR::MouseButton /*button*/, int /*modifiers*/ )
{
    dragActive_ = false;
    return false;
}

bool NewCasePlugin::dragDrop_( const std::vector<std::filesystem::path>& paths )
{
    dragActive_ = false;

    if ( !newCaseDialogVisible_ )
        return false;

    if ( dragTarget_ == NewCaseDragDropTarget::Dialog )
    {
        // "Smart mode"
        std::set<std::filesystem::path> files, recognizedUpper, recognizedLower;

        for ( const auto& path : paths )
        {
            if ( std::filesystem::is_directory( path ) )
            {
                collectFiles( path, files, recognizedUpper, recognizedLower );

                // Note: in general we may need recursive search
                // Because sometimes it is hard for user to understand where data is located exactly.
                if ( cbctFolderPath_.empty() && MR::VoxelsLoad::isDicomFolder( path ) )
                {
                    cbctFolderPath_ = path;
                }
            }
            else
                testFile( path, files, recognizedUpper, recognizedLower );
        }

        if ( !recognizedUpper.empty() )
        {
            upperScan_ = *recognizedUpper.begin();
            updateFileInfo( upperScan_ );
        }
        if ( !recognizedLower.empty() )
        {
            lowerScan_ = *recognizedLower.begin();
            updateFileInfo( lowerScan_ );
        }
    }
    if ( dragTarget_ == NewCaseDragDropTarget::LowerScan )
    {
        lowerScan_ = *paths.begin();
        updateFileInfo( lowerScan_ );
    }
    if ( dragTarget_ == NewCaseDragDropTarget::UpperScan )
    {
        upperScan_ = *paths.begin();
        updateFileInfo( upperScan_ );
    }
    if ( dragTarget_ == NewCaseDragDropTarget::JawScans )
    {
        auto path = *paths.begin();
        if ( scansFolderPath_.empty() && loadIOScansFolder_( path ) )
        {
            scansFolderPath_ = path;
        }
    }
    // zone is drawn disabled while a case is imported, and still names itself as target of drop
    if ( dragTarget_ == NewCaseDragDropTarget::CBCT && allowAddFileForCreateCase() )
    {
        auto path = *paths.begin();
        // folder dropped on CBCT zone is meant as CBCT: one with no DICOM file is told, not dropped in silence
        if ( !MR::VoxelsLoad::isDicomFolder( path ) )
            error_ = sCbctNotReadMessage( path );
        else if ( cbctFolderPath_.empty() )
            cbctFolderPath_ = path;
    }
    if ( dragTarget_ == NewCaseDragDropTarget::SupplementaryFile )
    {
        for ( const auto& file : paths )

        {
            if ( std::filesystem::is_directory( file ) )
            {
                for ( const auto& entry : std::filesystem::directory_iterator( file ) )
                    if ( !std::filesystem::is_directory( entry ) )
                        supplementaryFiles_.push_back( entry.path() );
                continue;
            }

            const bool alreadyAdded = std::any_of(
                supplementaryFiles_.begin(), supplementaryFiles_.end(),
                [&file]( const std::filesystem::path& f ) { return f.filename() == file.filename(); } );

            if ( !alreadyAdded )
                supplementaryFiles_.push_back( file );

            else
                Logs::warn( "Duplicate supplementary file: {}", MR::utf8string( file.filename() ) );
            MR::pushNotification(
                { .text = fmt::format( f_tr( "File '{}' is already added." ), MR::utf8string( file.filename() ) ),
                  .type = MR::NotificationType::Warning } );
        }
    }

    // disabled zone still names itself as target of drop: file is taken only where button of zone would take one
    if ( dragTarget_ == NewCaseDragDropTarget::ImportCase && importForbiddenReason_().empty() )
    {
        if ( paths.size() == 1 )
        {
            const auto& inputFile = paths.front();
            if ( PathUtils::hasExtension( inputFile, PathUtils::FileExtension::Zip ) )
            {
                importFilePath_ = inputFile;
                updateFileInfo( importFilePath_, true );
                updateCaseInfoOnImport( importFilePath_ );
            }
        }
    }

    if ( dragTarget_ != NewCaseDragDropTarget::None )
        MR::getViewerInstance().postEmptyEvent();

    dragTarget_ = NewCaseDragDropTarget::None;
    return false;
}

std::string NewCasePlugin::getCaseName() const
{
    if ( layout_ )
    {
        auto caseNameInput =
            std::dynamic_pointer_cast<HelpersUI::TextInputControl>( layout_->findControl( "nameCaseInput" ) );
        if ( caseNameInput )
            return caseNameInput->getText();
    }
    return "";
}

void NewCasePlugin::setCaseName( const std::string& newName )
{
    if ( layout_ )
    {
        auto caseNameInput =
            std::dynamic_pointer_cast<HelpersUI::TextInputControl>( layout_->findControl( "nameCaseInput" ) );
        if ( caseNameInput )
            caseNameInput->setText( newName );
    }
}

void NewCasePlugin::updateFileInfo( const std::filesystem::path& path, bool forceUseFileName )
{
    const bool forceUseFileNameFromSetting =
        MLHelpers::getConfig<bool, "technical.NewCase.forceUseFileNameInsteadFolderNameForCreatedCaseName">();
    forceUseFileName |= forceUseFileNameFromSetting;
    if ( std::filesystem::is_directory( path ) )
        suggestedCasePath_ = path;
    else
        suggestedCasePath_ = path.parent_path();

    if ( forceUseFileName )
        suggestedCaseName_ = path.has_filename() ? MR::utf8string( path.stem() ) : "";
    else
        suggestedCaseName_ = suggestedCasePath_.has_filename() ? MR::utf8string( suggestedCasePath_.filename() ) : "";

    // a dropped scan may not rename what the parent case named, and the field is not there to fix it
    if ( !isCaseNamePinnedToParent_() &&
         ( forceUseFileName || getCaseName().empty() || getCaseName() == DEFAULT_CASE_NAME ) )
        setCaseName( suggestedCaseName_ ); // do not update case id if user typed it manually
    if ( caseSpecificSettings_ )
        caseSpecificSettings_->setJawScanStatus( !upperScan_.empty(), !lowerScan_.empty() );
}

void NewCasePlugin::updateCaseInfoOnImport( const std::filesystem::path& path )
{
    const bool forceUseFileName =
        MLHelpers::getConfig<bool, "technical.NewCase.forceUseFileNameAsCaseNameForImportedCase">();
    if ( const auto info = DataModel::readCaseInfo( path ); info && info->metadata )
    {
        const DataModel::CaseMetadata& metadata = *info->metadata;
        if ( !metadata.caseName.empty() )
        {
            if ( !forceUseFileName )
            {
                setCaseName( metadata.caseName );
            }
        }
        if ( !metadata.doctorLastName.empty() )
            setText( "doctorLastNameInput", metadata.doctorLastName );
        if ( !metadata.doctorFirstName.empty() )
            setText( "doctorFirstNameInput", metadata.doctorFirstName );
        if ( !metadata.patientLastName.empty() )
            setText( "patientLastNameInput", metadata.patientLastName );
        if ( !metadata.patientFirstName.empty() )
            setText( "patientFirstNameInput", metadata.patientFirstName );
        if ( !metadata.externalId.empty() )
            setText( "externalIDInput", metadata.externalId );
        if ( !metadata.comment.empty() )
            setText( "commentInput", metadata.comment );
    }
    else
        Logs::warn( "No case info in imported {}", PathUtils::pathToString( path ) );
}

void NewCasePlugin::setCaseType_( const Utils::CaseType caseType )
{
    if ( caseType_ != caseType )
    {
        caseType_ = caseType;
        Logs::info( "Selected case type: {}", magic_enum::enum_name( caseType ) );
    }

    // Refinement only pairs with Aligners, so switching to any other product drops it. Guarded by
    // refinement_ so that re-pressing the same product does not wipe manually entered fields.
    if ( caseType_ != Utils::CaseType::Orthodontical && refinement_ )
    {
        refinement_ = false;
        refinementButtonValue_ = 0;
        resetParentCase_();
    }

    // Sync caseSpecificSettings_ with caseType_ on every call so that direct writes
    // to caseType_ via button setValueSource get reconciled when the press callback fires.
    if ( caseType_ == Utils::CaseType::Veneer )
    {
        if ( !caseSpecificSettings_ )
        {
            caseSpecificSettings_ = std::make_unique<VeneerCaseCreationSettings>();
            caseSpecificSettings_->setJawScanStatus( !upperScan_.empty(), !lowerScan_.empty() );
        }
    }
    else if ( caseSpecificSettings_ )
    {
        caseSpecificSettings_.reset();
    }
}

void NewCasePlugin::showNewCaseDialogForRefinement( const WebServices::CaseDataResult& parentCase )
{
    showNewCaseDialog();
    if ( !newCaseDialogVisible_ )
        return;

    setCaseType_( Utils::CaseType::Orthodontical );
    refinement_ = true;
    refinementButtonValue_ = 1;

    setText( "parentCaseCodeInput", parentCase.code );
    // seed the tracker, otherwise the first frame would read this as a user edit and wipe the fields below
    lastSeenParentCode_ = parentCase.code;
    setText( "patientFirstNameInput", parentCase.patientFirstName.value_or( "" ) );
    setText( "patientLastNameInput", parentCase.patientLastName.value_or( "" ) );
    setText( "doctorFirstNameInput", parentCase.doctorFirstName.value_or( "" ) );
    setText( "doctorLastNameInput", parentCase.doctorLastName.value_or( "" ) );
    loadedParentCaseName_ = parentCase.caseName.value_or( "" );
    setCaseName( loadedParentCaseName_ );
    loadedParentCode_ = parentCase.code;
    Logs::info( "New case dialog opened as a refinement of case {}", parentCase.code );
}

void NewCasePlugin::loadParentCase_()
{
    const auto parentCode = parentCaseCode_();
    // a failed Load must not leave the patient of a previously loaded parent in the fields
    const auto caseInfo = WebServices::getCaseInfo( parentCode );
    if ( !caseInfo )
    {
        Logs::error( "Failed to load parent case {}", parentCode );
        error_ = caseInfo.error();
        resetParentCase_();
        return;
    }

    if ( const auto supported = CaseManagement::checkCaseSupportRefinement( *caseInfo, Application::type() );
         !supported )
    {
        Logs::error( "Parent case {} cannot be refined", parentCode );
        error_ = supported.error();
        resetParentCase_();
        return;
    }

    setText( "patientFirstNameInput", caseInfo->patientFirstName.value_or( "" ) );
    setText( "patientLastNameInput", caseInfo->patientLastName.value_or( "" ) );
    setText( "doctorFirstNameInput", caseInfo->doctorFirstName.value_or( "" ) );
    setText( "doctorLastNameInput", caseInfo->doctorLastName.value_or( "" ) );
    loadedParentCaseName_ = caseInfo->caseName.value_or( "" );
    setCaseName( loadedParentCaseName_ );
    loadedParentCode_ = parentCode;
    Logs::info( "Loaded patient, doctor and case name from parent case {}", parentCode );
}

std::string NewCasePlugin::parentCaseCode_() const
{
    return Utils::Strings::trimAscii( getText( "parentCaseCodeInput" ) );
}

std::string NewCasePlugin::malformedParentCaseCodeReason_() const
{
    const auto parentCode = parentCaseCode_();
    if ( parentCode.empty() || WebServices::isWellFormedCaseCode( parentCode ) )
        return {};
    return s_tr( "Parent case code may contain only letters, digits, \"-\" and \"_\"" );
}

void NewCasePlugin::resetParentCase_()
{
    loadedParentCode_.clear();
    setText( "patientFirstNameInput", {} );
    setText( "patientLastNameInput", {} );
    setText( "doctorFirstNameInput", {} );
    setText( "doctorLastNameInput", {} );
    // Only the name the parent actually put there. This also runs when refinement is switched off or
    // the product changed, and a name typed by hand into an unpinned field belongs to the user.
    if ( !loadedParentCaseName_.empty() && getCaseName() == loadedParentCaseName_ )
        setCaseName( {} );
    loadedParentCaseName_.clear();
}

bool NewCasePlugin::isCaseNamePinnedToParent_() const
{
    if ( !refinement_ )
        return false;
    // Before Load the name is the parent's as well, just an unknown one, so there is nothing to type
    // in yet - and whatever were typed would be dropped the moment a parent arrives.
    if ( loadedParentCode_.empty() )
        return true;
    // Released only where staying pinned would trap the user: a parent with no name would leave the
    // field blocked and empty with Create refused, and BLOCK would refuse the copied name itself.
    return !loadedParentCaseName_.empty() &&
        MLHelpers::getConfig<CheckCaseName, "technical.NewCase.checkCaseWithSameNameExistsOnServer">() !=
        CheckCaseName::BLOCK;
}

void NewCasePlugin::hideDialog_()
{
    newCaseDialogVisible_ = false;
}

RibbonNewCasePlugin::RibbonNewCasePlugin()
  : RibbonMenuItem( NEWCASE_PLUGIN_NAME ), Permissions::PermissionChecker( "allow_create_new_case" )
{
    sInstance = this;
}

RibbonNewCasePlugin::~RibbonNewCasePlugin()
{
    sInstance = nullptr;
}

RibbonNewCasePlugin* RibbonNewCasePlugin::instance()
{
    return sInstance;
}

bool RibbonNewCasePlugin::action()
{
    if ( const auto pluginNewCase = MR::Viewer::instanceRef().getPluginInstance<NewCasePlugin>() )
    {
        if ( const auto pluginCloseCase = MR::Viewer::instanceRef().getPluginInstance<CloseCasePlugin>() )
        {
            Logs::info( "Close previous case before open next one" );
            pluginCloseCase->closeCase( [pluginNewCase]() { pluginNewCase->showNewCaseDialog(); } );
        }
        else
            pluginNewCase->showNewCaseDialog();
        return true;
    }
    return false;
}

std::string RibbonNewCasePlugin::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    if ( !Application::isInitialized() )
        return s_tr( APPLICATION_IS_NOT_INITIALIZED );

    if ( auto blocked = RibbonOpenCasePlugin::caseOpeningBlockedReason(); !blocked.empty() )
        return blocked;

    if ( !MR::Viewer::instanceRef().getPluginInstance<NewCasePlugin>() )
    {
        return s_tr( "Plugin not found" );
    }

    if ( !isUseCaseStandaloneLocal() && !CaseManagement::isUseCaseManagementServiceCloud() )
        return s_tr( "Disallowed creating case in the config." );

    if ( const auto checkPermissions = checkPermission(); !checkPermissions )
        return checkPermissions.error();

    if ( !isUseCaseStandaloneLocal() )
    {
        if ( const auto checkWriteToCMSPermission = Permissions::checkPermission( "cms_cases_write" );
             !checkWriteToCMSPermission )
            return checkWriteToCMSPermission.error();
    }
    return {};
}

bool RibbonNewCasePlugin::blocking() const
{
    // we close all plugins before creating new case in action()
    return false;
}

MRVIEWER_PLUGIN_REGISTRATION( NewCasePlugin ) MR_REGISTER_RIBBON_ITEM( RibbonNewCasePlugin )
