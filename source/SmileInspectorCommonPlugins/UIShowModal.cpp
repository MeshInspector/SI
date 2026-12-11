#include "UIShowModal.h"

#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIStyleGuards.h"
#include "UIUtils.h"

#include "DataModelUtils/i18n.h"
#include "DataModelUtils/WebServices/WebSettings.h"

#include "Utils/execute.h"

#include "MRViewer/ImGuiMenu.h"
#include "MRViewer/MRClipboard.h"
#include "MRViewer/MRColorTheme.h"
#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRViewerPlugin.h"

#include <deque>

namespace
{

constexpr float MENU_MAX_WIDTH = 440.f;
constexpr float BUTTON_WIDTH = 50.f;

class ModalDialogPlugin : public MR::ViewerPlugin, public MR::MultiListener<MR::PreDrawListener>
{
public:
    void setMessage( const HelpersUI::ModalDialogData& dialogData );
private:
    virtual void preDraw_() override;
    virtual void init( MR::Viewer* _viewer ) override;
    virtual void shutdown() override;

    // Waiting their turn, the one on screen at the front: what is asked for while a dialog is up is
    // shown after it rather than lost.
    std::deque<HelpersUI::ModalDialogData> queue_;
};

// A caller that forgot to clear its flag would push the same message every frame, so the queue holds a
// modest number of them and refuses a repeat of what is already waiting at the back.
constexpr size_t cMaxQueuedDialogs = 16;

void ModalDialogPlugin::setMessage( const HelpersUI::ModalDialogData& dialogData )
{
    if ( !queue_.empty() && queue_.back().name == dialogData.name && queue_.back().texts == dialogData.texts )
        return;

    if ( queue_.size() >= cMaxQueuedDialogs )
    {
        Logs::warn( "Modal dialog {} dropped: {} dialogs are already waiting", dialogData.name, queue_.size() );
        return;
    }

    queue_.push_back( dialogData );
}

void ModalDialogPlugin::init( MR::Viewer* _viewer )
{
    MR::ViewerPlugin::init( _viewer );
    connect( viewer );
}

void ModalDialogPlugin::shutdown()
{
    disconnect();
    // what the callbacks of a dialog never shown hold goes while the application still stands, not at static teardown
    queue_.clear();
}

void ModalDialogPlugin::preDraw_()
{
    if ( queue_.empty() )
        return;

    auto noCallbackDialogData = queue_.front();
    noCallbackDialogData.cancelCallback = noCallbackDialogData.noCallback = noCallbackDialogData.okYesCallback =
        nullptr;
    const auto continueShow = HelpersUI::ImGuiDrawModalDialog( noCallbackDialogData );
    if ( continueShow )
        return;

    // Taken off the queue before the callback runs: it may well put up a dialog of its own, and it has
    // to land behind this one rather than replace it.
    const HelpersUI::ModalDialogData dialogData = std::move( queue_.front() );
    queue_.pop_front();
    const size_t waiting = queue_.size();

    // run callbacks after close dialog!
    if ( continueShow.action == HelpersUI::ModalDialogAction::StopShowReasonPressedYesOk )
    {
        if ( dialogData.okYesCallback )
        {
            Logs::info( "Modal dialog {}: run okYesCallback", dialogData.name );
            dialogData.okYesCallback();
        }
    }
    else if ( continueShow.action == HelpersUI::ModalDialogAction::StopShowReasonPressedNo )
    {
        if ( dialogData.noCallback )
        {
            Logs::info( "Modal dialog {}: run noCallback", dialogData.name );
            dialogData.noCallback();
        }
    }
    else if (
        continueShow.action == HelpersUI::ModalDialogAction::StopShowReasonCancel ||
        continueShow.action == HelpersUI::ModalDialogAction::StopShowReasonFailed )
    {
        // call callback for reset data
        if ( dialogData.cancelCallback )
        {
            Logs::info( "Modal dialog {}: run cancelCallback", dialogData.name );
            dialogData.cancelCallback();
        }
    }

    // A dialog the callback asks for continues this one, so it goes ahead of whatever was already
    // waiting: a chain stays a chain instead of being split by unrelated dialogs in between.
    if ( queue_.size() > waiting )
        std::rotate( queue_.begin(), queue_.begin() + waiting, queue_.end() );
}

MRVIEWER_PLUGIN_REGISTRATION( ModalDialogPlugin )

constexpr char LINK_POPUP_NAME[] = " ##popup_link_viewer";

// unscaled px kept free on both sides of the link popup on narrow screens
constexpr float LINK_POPUP_SCREEN_MARGIN = 16.f;

// unscaled px: below this the link input is unreadable, so let the popup keep it and clip instead
constexpr float LINK_POPUP_MIN_INPUT_WIDTH = 60.f;

// Optional style for the link field: a skin defines it to repaint the input, without it the field
// keeps the frame colour of the current theme.
constexpr char LINK_POPUP_INPUT_STYLE[] = "LinkDialogInput";

// The caption of a modal dialog. The corners are not here: every window of the application is rounded by
// the same radius, applied to the ImGui style once in RibbonMenu::fixImGuiStyle_.
constexpr char MODAL_DIALOG_HEADER_STYLE[] = "ModalDialogHeader";

// Paddings of the link popup
constexpr char LINK_DIALOG_STYLE[] = "LinkDialog";

// The dialog holding the screen: ImGui::OpenPopup closes whatever popup is open, so two callers drawing
// at once would reopen each other's every frame. The id, not the name - dialogs may share a caption.
ImGuiID sModalDialogOnScreen = 0;

// Header pinned to the title bar area, drawn over the window padding.
void sDrawPopupHeader( const std::string& label )
{
    ImGuiStyle& style = ImGui::GetStyle();

    const auto window = ImGui::GetCurrentWindow();
    HelpersUI::WithStyle headerStyleGuard( MODAL_DIALOG_HEADER_STYLE );

    const auto backupPos = ImGui::GetCursorPos();

    ImGui::PushClipRect(
        { window->Pos.x, window->Pos.y }, { window->Pos.x + window->Size.x, window->Pos.y + window->Size.y }, false );

    ImGui::SetCursorPos( { style.WindowPadding.x, style.FramePadding.y } );
    ImGui::TextUnformatted( label.c_str(), strstr( label.c_str(), "##" ) );

    ImGui::SetCursorPos( backupPos );
    ImGui::PopClipRect();
}

// Link the dialog shows: of server when case has one, built from config otherwise. Logged once, as dialog opens
std::string sViewerLink(
    const HelpersUI::ViewerLinkKind kind, const WebServices::PatientService::UploadedPreview& preview, const bool log )
{
    const auto& code = DataModel::Case::instance().getCloudCMSId();
    if ( kind == HelpersUI::ViewerLinkKind::Patient )
    {
        // given by server only; token of the link stays out of log
        if ( log )
            Logs::info( "Link for patient of case {}: given by server", code );
        return preview.patientViewerLink;
    }

    const auto& serverLink = DataModel::Case::instance().getCaseMetadata().viewerLink;
    const std::string url =
        serverLink.empty() ? WebServices::getEnvironment().webViewerUrl + "?caseCode=" + code : serverLink;
    if ( log )
        Logs::info(
            "Link for doctor of case {}: {}, {}", code, serverLink.empty() ? "built from config" : "given by server",
            url );
    return url;
}

} // namespace

namespace HelpersUI
{

const std::string ModalDialogData::YES_BUTTON_NAME_DEFAULT = _t( "Yes" );
const std::string ModalDialogData::NO_BUTTON_NAME_DEFAULT = _t( "No" );
const std::string ModalDialogData::CANCEL_BUTTON_NAME_DEFAULT = _t( "Cancel" );

void CenteredModalHeader( const char* title )
{
    WithStyle headerStyleGuard( MODAL_DIALOG_HEADER_STYLE );

    ImVec2 textSize = ImGui::CalcTextSize( title );
    float popupWidth = ImGui::GetWindowWidth();

    // center horizontally, never left of the margin
    ImGui::SetCursorPosX( std::max( ImGui::GetStyle().WindowPadding.x, ( popupWidth - textSize.x ) * 0.5f ) );
    ImGui::TextUnformatted( title );
}

ResultModalDialog ImGuiDrawModalDialog( const ModalDialogData& data )
{
    const std::string title = data.name + "##popup";

    // the very id ImGui::OpenPopup below derives from the title, both seeded by the current window
    const ImGuiID titleId = ImGui::GetID( title.c_str() );

    bool justOpened = false;
    if ( !ImGui::IsPopupOpen( titleId, ImGuiPopupFlags_None ) )
    {
        // another dialog is on screen: keep the caller's state untouched and try again on the next frame
        if ( sModalDialogOnScreen != 0 && sModalDialogOnScreen != titleId &&
             ImGui::IsPopupOpen( sModalDialogOnScreen, ImGuiPopupFlags_None ) )
            return { ModalDialogAction::ContinueShow };

        ImGui::OpenPopup( title.c_str() );
        sModalDialogOnScreen = titleId;
        MR::getViewerInstance().incrementForceRedrawFrames();
        Logs::info(
            "Show modal dialog {}, dialog type {}", data.name,
            MLHelpers::JsonReflection::serializeObject( data.dialogType ).asString() );
        justOpened = true;
    }

    ResultModalDialog res;

    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();

    const float menuScaling = MR::UI::scale();

    const float p = ImGui::GetStyle().ItemSpacing.x;
    const float windowPadding = ImGui::GetStyle().WindowPadding.x;
    const float widthOne = BUTTON_WIDTH * menuScaling;
    // a caption of its own is measured as it is drawn: translated, in the font and padding of its button's type
    const float widthYes = data.yesButtonName == ModalDialogData::YES_BUTTON_NAME_DEFAULT
        ? widthOne
        : std::max( widthOne, SI::UI::buttonWidth( data.yesButtonType, s_tr( data.yesButtonName.c_str() ) ) );
    const float widthNo = data.noButtonName == ModalDialogData::NO_BUTTON_NAME_DEFAULT
        ? widthOne
        : std::max( widthOne, SI::UI::buttonWidth( data.noButtonType, s_tr( data.noButtonName.c_str() ) ) );
    const float widthCancel = data.cancelButtonName == ModalDialogData::CANCEL_BUTTON_NAME_DEFAULT
        ? widthOne
        : std::max( widthOne, SI::UI::buttonWidth( data.cancelButtonType, s_tr( data.cancelButtonName.c_str() ) ) );
    float widthAllButtons = widthOne;
    if ( data.dialogType == ModalDialogType::YesNo )
        widthAllButtons = widthYes + widthNo + p;
    else if ( data.dialogType == ModalDialogType::YesNoCancel )
        widthAllButtons = widthYes + widthNo + widthCancel + 2.f * p;

    const auto windowMaxWidth = MENU_MAX_WIDTH * menuScaling;
    auto windowSize = ImVec2{ 0.f, 0.f };

    auto maxTextSize = ImGui::CalcTextSize( data.name.c_str() ).x; // header
    for ( const auto& text : data.texts )
    {
        const auto textSize = ImGui::CalcTextSize( text.c_str() ).x;
        if ( textSize > maxTextSize )
            maxTextSize = textSize;
    }
    // the buttons sit on one row, so a dialog whose text is narrower than they are still has to hold them;
    // anything else keeps the window's own auto-fit, which a zero width leaves in charge
    if ( widthAllButtons > std::min( maxTextSize, windowMaxWidth ) )
        windowSize.x = widthAllButtons + 2.f * windowPadding;
    else if ( maxTextSize > windowMaxWidth )
        windowSize.x = windowMaxWidth;

    ImGui::SetNextWindowSize( windowSize, ImGuiCond_Always );
    ImGui::SetNextWindowPos( center, ImGuiCond_Appearing, ImVec2( 0.5f, 0.5f ) );

    // Focus only once when the popup is opened; do not steal OS focus every frame
    if ( justOpened )
        ImGui::SetNextWindowFocus();

    // NOTE: Removed MultiViewport::focus( ImGui::GetMainViewport() );
    //       It was forcing OS focus every frame and made the window "greedy".

    if ( ImGui::BeginModalNoAnimation(
             title.c_str(), nullptr,
             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar ) )
    {
        CenteredModalHeader( data.name.c_str() );

        res.action = ModalDialogAction::ContinueShow;

        for ( const auto& text : data.texts )
        {
            ImGuiHelpers::inputText( text, windowMaxWidth - 2.f * p );
        }

        windowSize = ImGui::GetWindowSize();
        ImGui::SetCursorPosX( std::max( windowPadding, ( windowSize.x - widthAllButtons ) * 0.5f ) );
        if ( data.dialogType == ModalDialogType::Ok || data.dialogType == ModalDialogType::Error ||
             data.dialogType == ModalDialogType::Info || data.dialogType == ModalDialogType::Warning )
        {
            if ( SI::UI::button( data.yesButtonType, _tr( "Ok" ), { widthOne, 0.f } ) ||
                 ImGui::IsKeyPressed( ImGuiKey_Enter ) )
            {
                res.action = ModalDialogAction::StopShowReasonPressedYesOk;
                Logs::info(
                    "Modal dialog {}, 'Ok' pressed{}", data.name, data.okYesCallback ? " run okYesCallback" : "" );
            }
        }
        else if ( data.dialogType == ModalDialogType::YesNo || data.dialogType == ModalDialogType::YesNoCancel )
        {
            if ( SI::UI::button( data.yesButtonType, _tr( data.yesButtonName.c_str() ), { widthYes, 0.f } ) ||
                 ImGui::IsKeyPressed( ImGuiKey_Enter ) )
            {
                res.action = ModalDialogAction::StopShowReasonPressedYesOk;
                Logs::info(
                    "Modal dialog {}, '{}' pressed{}", data.name, data.yesButtonName,
                    data.okYesCallback ? " run okYesCallback" : "" );
            }
            ImGui::SameLine( 0, p );
            if ( SI::UI::button( data.noButtonType, _tr( data.noButtonName.c_str() ), { widthNo, 0.f } ) )
            {
                res.action = ModalDialogAction::StopShowReasonPressedNo;
                Logs::info(
                    "Modal dialog {}, '{}' pressed{}", data.name, data.noButtonName,
                    data.noCallback ? " run noCallback" : "" );
            }
            if ( data.dialogType == ModalDialogType::YesNoCancel )
            {
                ImGui::SameLine( 0, p );
                if ( SI::UI::button(
                         data.cancelButtonType, _tr( data.cancelButtonName.c_str() ), { widthCancel, 0.f } ) )
                {
                    res.action = ModalDialogAction::StopShowReasonCancel;
                    Logs::info(
                        "Modal dialog {}, '{}' pressed{}", data.name, data.cancelButtonName,
                        data.cancelCallback ? " run cancelCallback" : "" );
                }
            }
        }

        bool cancel = false;
        if ( data.closeByEsc )
            cancel = ImGui::IsKeyPressed( ImGuiKey::ImGuiKey_Escape );
        if ( !cancel && data.closeByMouseClickedOutDialog )
        {
            if ( ImGui::IsMouseClicked( 0 ) )
            {
                cancel = !( ImGui::IsAnyItemHovered() || ImGui::IsWindowHovered( ImGuiHoveredFlags_AnyWindow ) );
            }
        }

        if ( cancel )
        {
            Logs::info( "Modal dialog {}, escaped{}", data.name, data.cancelCallback ? " run cancelCallback" : "" );
            res.action = ModalDialogAction::StopShowReasonCancel;
        }

        if ( !res ) // if not continue show
        {
            ImGui::CloseCurrentPopup();
            sModalDialogOnScreen = 0;
            Logs::info( "Modal dialog {} closed", data.name );
        }
        ImGui::EndPopup();
    }

    if ( res.action == ModalDialogAction::StopShowReasonPressedYesOk )
    {
        if ( data.okYesCallback )
        {
            data.okYesCallback();
        }
    }
    else if ( res.action == ModalDialogAction::StopShowReasonPressedNo )
    {
        if ( data.noCallback )
        {
            data.noCallback();
        }
    }
    else if (
        res.action == ModalDialogAction::StopShowReasonCancel || res.action == ModalDialogAction::StopShowReasonFailed )
    {
        // call callback for reset data
        if ( data.cancelCallback )
        {
            data.cancelCallback();
        }
    }

    return res;
}

ResultModalDialog ImGuiDrawModalDialog(
    const ModalDialogType dialogType, const std::string& name, const std::vector<std::string>& texts,
    const std::function<void()> okYesCallback, const std::function<void()> noCallback,
    const std::function<void()> cancelCallback )
{
    return ImGuiDrawModalDialog( { dialogType, name, texts, okYesCallback, noCallback, cancelCallback } );
}

ResultModalDialog ImGuiDrawModalDialog(
    const ModalDialogType dialogType, const std::string& name, const std::string& text,
    const std::function<void()> okYesCallback, const std::function<void()> noCallback,
    const std::function<void()> cancelCallback )
{
    return ImGuiDrawModalDialog(
        { dialogType, name, std::vector<std::string>{ text }, okYesCallback, noCallback, cancelCallback } );
}

void ImGuiShowModalDialog( const ModalDialogData& data )
{
    if ( const auto modalDialogPlugin = MR::Viewer::instanceRef().getPluginInstance<ModalDialogPlugin>() )
    {
        static const auto title = []( const ModalDialogType dialogType, const std::string& name )
        {
            if ( !name.empty() )
                return name;

            switch ( dialogType )
            {
            case ModalDialogType::Error:
                return s_tr( "Error" );
            case ModalDialogType::Warning:
                return s_tr( "Warning" );
            default:
                return s_tr( "Message" );
            }
        };
        ModalDialogData namedData = data;
        namedData.name = title( data.dialogType, data.name );
        modalDialogPlugin->setMessage( namedData );
    }
}

void ImGuiShowModalDialog(
    const ModalDialogType dialogType, const std::string& name, const std::string& text,
    const std::function<void()> okYesCallback, const std::function<void()> noCallback,
    const std::function<void()> cancelCallback )
{
    ImGuiShowModalDialog(
        { dialogType, name, std::vector<std::string>{ text }, okYesCallback, noCallback, cancelCallback } );
}

bool ImGuiDrawLinkToViewerDialog(
    const ViewerLinkKind kind, const WebServices::PatientService::UploadedPreview& preview )
{
    // Reset every frame: the popup itself flips it when closed by the cross, and Esc is handled below.
    bool show = true;

    if ( !ImGui::IsPopupOpen( LINK_POPUP_NAME ) )
    {
        ImGui::OpenPopup( LINK_POPUP_NAME );
        sViewerLink( kind, preview, /*log=*/true );
    }
    if ( ImGui::IsPopupOpen( LINK_POPUP_NAME ) )
    {
        // Pushed before the explicit style colors below, so that they are dropped first
        HelpersUI::WithStyle linkStyleGuard( LINK_DIALOG_STYLE );

        const auto& uiStyle = ImGui::GetStyle();

        const float menuScaling = MR::UI::scale();

        // On phones and tablets the viewport is narrower than the configured width: shrink to fit the
        // screen, the link input below gives up the space, the buttons keep their size.
        const float configuredWidth =
            MLHelpers::getConfig<float, "technical.ExportToViewerPlugin.DialogStyle.linkDialogWidth">() * menuScaling;
        const float availableWidth = ImGui::GetMainViewport()->Size.x - 2.f * LINK_POPUP_SCREEN_MARGIN * menuScaling;
        const ImVec2 windowSizeScaled{ std::min( configuredWidth, availableWidth ), 0.f };
        ImGui::SetNextWindowSize( windowSizeScaled, ImGuiCond_Always );

        // Centred on the app window and re-centred while open, so resizing keeps the popup in the middle.
        // The position is local: the helper adds the viewport origin itself, GetCenter() would add it twice.
        const ImVec2 viewportSize = ImGui::GetMainViewport()->Size;
        MR::ImGuiMV::SetNextWindowPosMainViewport(
            { viewportSize.x * 0.5f, viewportSize.y * 0.5f }, ImGuiCond_Always, { 0.5f, 0.5f } );

        // First, so that the frame colour pushed over it is the first to be popped below
        HelpersUI::WithStyle headerStyle( SI::UI::cDialogHeaderStyle );
        ImGui::PushStyleColor(
            ImGuiCol_FrameBg,
            MR::ColorTheme::getRibbonColor( MR::ColorTheme::RibbonColorsType::FrameBackground ).getUInt32() );

        const auto iconSize = ImVec2{ 16.f, 16.f } * menuScaling;
        const auto iconSuccess = ImGuiHelpers::loadIconSVG( u8"success.svg", iconSize );

        ImGui::GetCurrentContext()->DimBgRatio = 1.0f;
        if ( ImGui::BeginPopupModal( LINK_POPUP_NAME, &show, ImGuiWindowFlags_NoResize ) )
        {
            sDrawPopupHeader(
                kind == ViewerLinkKind::Doctor ? s_tr( "Link For Doctor Created" )
                                               : s_tr( "Link For Patient Created" ) );

            // A translated caption may not fit the width the design gives: measure each button under the
            // very style it is drawn with, the dialog font here is not the one the button carries.
            const std::string openCaption = s_tr( "Open" );
            const std::string copyCaption = s_tr( "Copy" );
            float openWidth = 47.f * menuScaling;
            float copyWidth = openWidth;
            {
                HelpersUI::WithStyle styleGuard( SI::UI::getStyleButton( SI::UI::ButtonType::Main ) );
                const float padding = 2.f * ImGui::GetStyle().FramePadding.x;
                openWidth = std::max( openWidth, ImGui::CalcTextSize( openCaption.c_str() ).x + padding );
                copyWidth = std::max( copyWidth, ImGui::CalcTextSize( copyCaption.c_str() ).x + padding );
            }

            const auto availRegion = ImGui::GetContentRegionAvail().x;
            const auto widthText = std::max(
                availRegion - iconSize.x - 2.f * uiStyle.ItemSpacing.x - openWidth - copyWidth - 4.0f * menuScaling,
                LINK_POPUP_MIN_INPUT_WIDTH * menuScaling );
            std::string url = sViewerLink( kind, preview, /*log=*/false );

            const auto cursorPos = ImGui::GetCursorPos();
            // icon
            {
                ImGui::SetCursorPosY( cursorPos.y + 3.f * menuScaling );
                ImGui::Image( *iconSuccess.get(), iconSize, ImVec4{ 1, 1, 1, 1 } );
                ImGui::SameLine();
                ImGui::SetCursorPosY( cursorPos.y );
            }
            // text
            {
                const auto& styleManager = HelpersUI::StyleManager::instance();
                HelpersUI::WithStyle inputStyleGuard(
                    styleManager.hasStyle( LINK_POPUP_INPUT_STYLE ) ? LINK_POPUP_INPUT_STYLE : "" );

                ImGui::SetNextItemWidth( widthText );
                MR::UI::inputText(
                    "##_link", const_cast<std::string&>( url ),
                    ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_AutoSelectAll );

                ImGui::SameLine();
                ImGui::SetCursorPosY( cursorPos.y );
            }

            if ( SI::UI::button( SI::UI::ButtonType::Main, openCaption.c_str(), { openWidth, 0 } ) )
            {
                Platform::openLink( url.c_str() );
            }

            ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { 4.0f * menuScaling, 0.f } );

            ImGui::SameLine();
            ImGui::SetCursorPosY( cursorPos.y );

            if ( SI::UI::button( SI::UI::ButtonType::Main, copyCaption.c_str(), { copyWidth, 0 } ) )
            {
#ifdef _WIN32
                (void)MR::SetClipboardText( url );
#else
                ImGui::SetClipboardText( url.c_str() );
#endif
            }

            ImGui::PopStyleVar( 1 );

            if ( ImGui::IsKeyPressed( ImGuiKey::ImGuiKey_Escape ) )
            {
                show = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor();
    }

    return show;
}

} // namespace HelpersUI
