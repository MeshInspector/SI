#include "CaseInfoPlugin.h"

#include "CommentsWidget.h"
#include "LastActivityTime.h"
#include "SIUIElements.h"
#include "SmileBasePlugin.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIControls.h"
#include "UIStyleGuards.h"
#include "UIUtils.h"

#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/CommentsService.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"

#include "Settings/AppConfig.h"
#include "Utils/JsonReflections.h"
#include "Utils/StringUtils.h"

#include "MRMesh/MRConfig.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRSystemPath.h"
#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRRibbonFontManager.h"
#include "MRViewer/MRRibbonSchema.h"

#include <GLFW/glfw3.h>

#include <chrono>
#include <ctime>

namespace
{

CaseInfoPlugin* sInstance{ nullptr };

// the list of attached files: pushed where it can be, read where the drawing is by hand
constexpr char cAttachedFilesStyle[] = "CaseInfoAttachedFilesList";

constexpr const char* FILES_NOT_LOADED_FMT = _t( "The list of files could not be loaded: {}" );

// The date the case was created at in the CMS, as the dialog shows it: "2025-08-08 13:07:07", "-" when not known
std::string sCaseCreationDate( const std::string& createdAt )
{
    if ( createdAt.empty() )
        return "-";
    return Utils::Strings::formatTimeFromJSTime( createdAt, "%Y-%m-%d %H:%M:%S" );
}

} // namespace

struct AttachedFilesRendererControl : public HelpersUI::Control
{
    AttachedFilesRendererControl()
    {
        size_t h = static_cast<size_t>( linkIconSize() );

        const std::filesystem::path iconPath = ImGuiHelpers::getSvgFileByNameFromResource( u8"open_file_preview.svg" );

        // TODO: we need to listen for dpi change (may be check on predraw) and update textures to be of required size.
        linkIcon_ = ImGuiHelpers::loadSVG( iconPath, h, h );
        selectedLinkIcon_ = ImGuiHelpers::loadSVG( iconPath, h, h );
        selectedLinkIcon_ = ImGuiHelpers::composeSolidImageFromMask( selectedLinkIcon_, selectedColor() );
    }

    void readJson( const Json::Value& root ) override { HelpersUI::Control::readJson( root ); }

    float linkIconSize() const { return scaleScreenPoint( 16.f ); }
    // The icon is a mask repainted by hand, outside any ImGui slot, so the style is read, not pushed.
    MR::Color selectedColor() const { return SI::UI::styleColor( cAttachedFilesStyle, "SelectedIconColor" ); }

    // Asks for files of case without waiting: waiting request on main thread is synchronous XHR in wasm, which
    // throws out of application when network is gone. List fills page by page, as pages come
    void populate()
    {
        // list asked for is on its way
        if ( loading_ )
            return;
        // case that is not of cloud has no files there: no request, and no error of one to show
        if ( !DataModel::isCaseOpenedFromCMS() )
            return;
        loading_ = true;
        error_.clear();
        const std::weak_ptr<bool> alive = alive_;
        const auto attachedInfoPredicate = [this, alive]( const WebServices::CMSFileInfo& fileInfo )
        {
            // plugin makes new control each time it is enabled: this one may be gone by now
            if ( alive.expired() )
                return false;
            const std::filesystem::path path = PathUtils::stringToPath( fileInfo.key );
            const auto filename = Utils::Strings::toLowerAnsi( PathUtils::pathToString( path.filename() ) );
            const auto extension = Utils::Strings::toLowerAnsi( PathUtils::pathToString( path.extension() ) );
            if ( filename.find( "export" ) != std::string::npos )
            {
                return false;
            }
            std::string fileID = {};
            // check - can we show preview, if yes, than keep file info to invoke preview
            const auto previewedExtensions = { "webp", "jpg", "jpeg", "png" };

            for ( const auto& testedExtension : previewedExtensions )
            {
                if ( extension == testedExtension )
                    fileID = fileInfo.uid;
            }
            // at end of list, in order pages come - by key, as they are asked for: list sorted here would
            // reshuffle under reader with each page
            const bool listed = std::any_of(
                files_.begin(), files_.end(), [&fileInfo]( const auto& file ) { return file.first == fileInfo.key; } );
            if ( !listed )
            {
                files_.emplace_back( fileInfo.key, fileID );
                drawPage_();
            }

            return true;
        };

        CaseManagement::findCaseFilesOnServerAsync(
            DataModel::Case::instance().getCloudCMSId(), {}, attachedInfoPredicate,
            [this, alive]( const MR::Expected<std::vector<WebServices::CMSFileInfo>>& )
            {
                if ( alive.expired() )
                    return;
                loading_ = false;
                drawPage_();
            },
            WebServices::CaseFilesOrder::KeyAsc,
            [this, alive]( const std::string& error )
            {
                // page that failed ends listing: files of pages before it stay, with why the rest did not come
                if ( !alive.expired() )
                    error_ = error;
            } );
    }

    bool drawFileRecord( const std::string& fileName, bool selected, const std::string& fileUID, const float width )
    {
        float xPos = ImGui::GetCursorPosX();
        MR::UI::transparentText( "%s", fileName.c_str() );
        float iconOffset = scaleScreenPoint( 11.f );
        if ( !fileUID.empty() && linkIcon_ && selectedLinkIcon_ )
        {
            ImTextureID tex = selected ? selectedLinkIcon_->getImTextureId() : linkIcon_->getImTextureId();
            float imagePosX = xPos + width - iconOffset - linkIconSize();
            auto winPos = ImGui::GetWindowPos();
            ImGuiWindow* window = ImGui::GetCurrentWindow();

            ImVec2 iconPos = addVec( winPos, { imagePosX, ImGui::GetCursorPosY() } );
            ImVec2 iconMax = addVec( iconPos, { linkIconSize(), linkIconSize() } );

            window->DrawList->AddImage( tex, iconPos, iconMax, { 0.f, 1.f }, { 1.f, 0.f } );
        }
        return false;
    }

    void draw( const ImVec2& parentRect ) override
    {
        const float textRecordHeight = scaleScreenPoint( 16.f );
        const float textRecordInterlineOffset = scaleScreenPoint( 2.f );
        const float frameRadius = scaleScreenPoint( 6.f );

        // what pages brought so far is on screen with this frame: next page asks for its own
        pageFrameAsked_ = false;

        if ( !error_.empty() )
        {
            const HelpersUI::WithStyle errorStyle( SI::UI::cErrorLineStyle );
            ImGui::TextWrapped( "%s", fmt::format( f_tr( FILES_NOT_LOADED_FMT ), translateError( error_ ) ).c_str() );
        }

        float verticalSize = files_.size() * textRecordHeight;
        if ( files_.size() > 0 )
            verticalSize += ( files_.size() + 1 ) * textRecordInterlineOffset;
        else
            return;

        const MR::Color frameColor = SI::UI::styleColor( cAttachedFilesStyle, ImGuiCol_Border );
        ImVec2 winSize = { parentRect.x, std::min( parentRect.y, scaleScreenPoint( 100.f ) ) };
        ImVec2 winSizeScaled = { scaleScreenPoint( winSize.x ), scaleScreenPoint( winSize.y ) };
        ImGui::SetNextWindowSize( winSizeScaled );
        ImGui::SetNextWindowSizeConstraints( winSizeScaled, ImVec2( -1, -1 ) );
        ImGui::SetNextWindowBgAlpha( 0.0f );
        const float maxHeight = winSizeScaled.y - 2 * frameRadius - 2 * scaleScreenPoint( 1.0 ) /*frame*/;

        ImGui::BeginChild( "###AttachedFilesWindow", winSizeScaled, ImGuiChildFlags_NavFlattened );
        auto winPos = ImGui::GetWindowPos();
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        const ImRect controlAbsPos( winPos, addVec( winPos, winSizeScaled ) );

        auto drawList = window->DrawList;

        drawList->AddRectFilled(
            controlAbsPos.Min, controlAbsPos.Max, MR::Color::white().getUInt32(), frameRadius,
            ImDrawFlags_RoundCornersAll );

        drawList->AddRect(
            controlAbsPos.Min, controlAbsPos.Max, frameColor.getUInt32(), frameRadius, ImDrawFlags_RoundCornersAll );

        ImGui::SetCursorPos( { frameRadius, frameRadius } );
        {
            const auto useStyle = HelpersUI::WithStyle( cAttachedFilesStyle );
            ImVec2 recordSize = { winSizeScaled.x - scaleScreenPoint( 20.f ), textRecordHeight };

            if ( ImGui::BeginListBox(
                     "##CaseInfoAttachedFilesListbox",
                     ImVec2( -FLT_MIN, std::min( maxHeight, verticalSize * 1.5f ) ) ) )
            {
                for ( const auto& fileRecord : files_ )
                {
                    bool isSelected = selectedFileName_ == fileRecord.first;
                    const float xPos = ImGui::GetCursorPosX();
                    if ( ImGui::Selectable(
                             fmt::format( "###FILESID{}", fileRecord.first ).c_str(), isSelected,
                             ImGuiSelectableFlags_AllowOverlap ) )
                    {
                        selectedFileName_ = fileRecord.first;
                        isSelected = true;
                    }
                    ImGui::SameLine();
                    ImGui::SetCursorPosX( xPos );
                    drawFileRecord( fileRecord.first, isSelected, fileRecord.second, recordSize.y );
                }

                ImGui::EndListBox();
            }
        }
        ImGui::Dummy( ImVec2( 0, 0 ) );
        ImGui::EndChild();
    }
private:
    // Page of list comes between frames: frames to draw it are asked for, once per page whatever number of its files.
    // Empty event alone wakes loop but draws nothing in wasm; these frames are no work on case
    void drawPage_()
    {
        if ( pageFrameAsked_ )
            return;
        pageFrameAsked_ = true;
        LastActivityTime::redrawWithoutActivity();
    }

    // key of file on server and uid of one that can be previewed, by key as server lists them
    std::vector<std::pair<std::string, std::string>> files_;
    bool loading_ = false; // list of files is on its way
    std::string error_; // why page of list did not come, untranslated; empty while none failed
    bool pageFrameAsked_ = false; // frames for page are asked for and not drawn yet
    // gone with control: page of list asked by control that is no more finds it expired
    std::shared_ptr<bool> alive_ = std::make_shared<bool>( true );
    std::string selectedFileName_ = {};
    std::shared_ptr<MR::ImGuiImage> linkIcon_;
    std::shared_ptr<MR::ImGuiImage> selectedLinkIcon_;
};

struct CaseInfoDialogStyle : public BaseDialogStyle
{
    CaseInfoDialogStyle()
    {
        // infoTooltipText_ stays empty on purpose: this dialog shows no help icon
        dialogWidth_ = MLHelpers::getConfig<float, "technical.Plugins.CaseInfoPlugin.DialogStyle.dialogWidth">();
        dialogHeight_ = MLHelpers::getConfig<float, "technical.Plugins.CaseInfoPlugin.DialogStyle.dialogHeight">();
        isResizable_ = true;
    }

    std::string styleName() const override { return SI::UI::cDialogWindowNoOutlineStyle; }
    float dialogHeight() const { return scaleScreenPoint( dialogHeight_ ); };
private:
    float dialogHeight_ = 0.f;
};

CaseInfoPlugin::CaseInfoPlugin() : PluginParent( "Case info" )
{
    sInstance = this;
}

CaseInfoPlugin::~CaseInfoPlugin()
{
    sInstance = nullptr;
}

CaseInfoPlugin* CaseInfoPlugin::instance()
{
    return sInstance;
}

std::string CaseInfoPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();

    return {};
}

void CaseInfoPlugin::drawDialogContent_( ImGuiContext* )
{
    const float menuScaling = MR::UI::scale();

    auto withStyle = HelpersUI::WithStyle( "CaseInfoDialog" );

    minimumSize_ = { getStyle().dialogWidth(), getStyle().dialogHeight() };
    commentsServiceAvailable_ = DataModel::isCaseOpenedFromCMS();

    if ( auto label =
             std::dynamic_pointer_cast<HelpersUI::LabelControl>( layout_->findControl( "ci_doctorDataLabel" ) ) )
        label->setText(
            fmt::format(
                "{} {}", DataModel::Case::instance().getCaseMetadata().doctorFirstName,
                DataModel::Case::instance().getCaseMetadata().doctorLastName )
                .c_str()

        );

    if ( auto label =
             std::dynamic_pointer_cast<HelpersUI::LabelControl>( layout_->findControl( "ci_caseIDDataLabel" ) ) )
        label->setText(
            DataModel::Case::instance().getCloudCMSId().c_str()

        );

    if ( auto label =
             std::dynamic_pointer_cast<HelpersUI::LabelControl>( layout_->findControl( "ci_patientDataLabel" ) ) )
        label->setText(
            fmt::format(
                "{} {}", DataModel::Case::instance().getCaseMetadata().patientFirstName,
                DataModel::Case::instance().getCaseMetadata().patientLastName )
                .c_str() );

    if ( auto label =
             std::dynamic_pointer_cast<HelpersUI::LabelControl>( layout_->findControl( "ci_createdDataLabel" ) ) )
        label->setText( sCaseCreationDate( DataModel::Case::instance().getCaseMetadata().createdAt ) );

    layout_->draw(
        { ( ImGui::GetWindowWidth() - ImGui::GetCursorPosX() ) / menuScaling,
          ( ImGui::GetWindowHeight() - ImGui::GetCursorPosY() ) / menuScaling } );

    caseFilesRenderer_->draw(
        { ( ImGui::GetWindowWidth() - 2 * ImGui::GetCursorPosX() ) / menuScaling, 200.f / menuScaling } );
    ImGui::PushStyleColor( ImGuiCol_Separator, ImGui::GetStyle().Colors[ImGuiCol_Border] );

    const auto currentTextAlign = ImGui::GetStyle().SeparatorTextAlign;
    const auto currentTextBorderSize = ImGui::GetStyle().SeparatorTextBorderSize;
    const auto currentTextPadding = ImGui::GetStyle().SeparatorTextPadding;

    ImGui::GetStyle().SeparatorTextAlign = { 0.f, 0.5f };
    ImGui::GetStyle().SeparatorTextPadding = { 0.f, 0.0f };

    ImGui::GetStyle().SeparatorTextBorderSize = 1;
    ImGui::SeparatorText( _tr( LABEL_COMMENTS ) );
    ImGui::GetStyle().SeparatorTextAlign = currentTextAlign;
    ImGui::GetStyle().SeparatorTextBorderSize = currentTextBorderSize;
    ImGui::GetStyle().SeparatorTextPadding = currentTextPadding;
    ImGui::PopStyleColor( 1 );

    widget_->draw(
        { ( ImGui::GetWindowWidth() - ImGui::GetCursorPosX() ),
          ( ImGui::GetWindowHeight() - ImGui::GetCursorPosY() ) } );
}

const CaseInfoDialogStyle& CaseInfoPlugin::getStyle() const
{
    return *( dynamic_cast<const CaseInfoDialogStyle*>( style_.get() ) );
}

void CaseInfoPlugin::updateCaseInfo()
{
    // The card itself - doctor, patient, the date of creation - the dialog draws from the metadata of the case, which
    // opening the case filled from the server; no request of its own, so nothing writes the case behind a worker
    if ( this->caseFilesRenderer_ )
        caseFilesRenderer_->populate();
}

bool CaseInfoPlugin::onSmilePluginEnable_()
{
    Logs::info( "CaseInfoPlugin enabled" );
    CommentsService::instance().addListener( name(), &CommentsWidget::redrawForReceivedComments );
    updateCaseInfo();
    return true;
}

void CaseInfoPlugin::createDialogStyle_()
{
    style_ = std::make_unique<CaseInfoDialogStyle>();
    widget_ = std::make_unique<CommentsWidget>();

    caseFilesRenderer_ = std::make_shared<AttachedFilesRendererControl>();

    layout_ = std::make_shared<HelpersUI::FrameControl>();
    auto res = MR::deserializeJsonValue( MR::SystemPath::getResourcesDirectory() / AppConfig::Files::layout() );

    // files of case are asked for by onSmilePluginEnable_, which follows: once per enabling, not twice
    layout_->readJson( res.value()["CaseInfoDialog"] );
}

void CaseInfoPlugin::drawDialog( ImGuiContext* ctx )
{
    style_->setFullScreen( ImGuiHelpers::isCompactMode() );
    SmileBasePlugin::drawDialog( ctx );
}

bool CaseInfoPlugin::onSmilePluginDisable_()
{
    Logs::info( "CaseInfoPlugin disabled" );
    CommentsService::instance().removeListener( name() );

    return true;
}

bool CaseInfoPlugin::onKeyUp_( int key, int modifier )
{
    if ( key == GLFW_KEY_ENTER && ( modifier & GLFW_MOD_CONTROL ) )
    {
        widget_->trySend();
        return true;
    }

    return false;
}

MR_REGISTER_RIBBON_ITEM( CaseInfoPlugin )
