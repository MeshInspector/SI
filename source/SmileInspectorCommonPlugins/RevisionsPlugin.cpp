#include "RevisionsPlugin.h"

#include "CaseManagementWithProgress.h"
#include "DeveloperModePlugin.h"
#include "PluginsManager.h"
#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIShowModal.h"
#include "UIStyleGuards.h"
#include "UIUtils.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/RevisionsUtils.h"

#include "Utils/StringUtils.h"

#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonFontManager.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonRegisterItem.h"
#include "MRViewer/MRRibbonSchema.h"

#include <optional>

namespace
{

RevisionsPlugin* sInstance{ nullptr };

struct Icon
{
    MR::ImGuiImage* icon = nullptr;
    bool drawIcon = true;
    bool textColor = true;
};

bool sDrawButton(
    const std::string& label, const Icon& icon1, const Icon& icon2, const ImVec2& iconSize, const ImVec2& buttonSize,
    const MR::UI::ButtonIconCustomizationParams& params, bool& mouseRigtButtonPressed,
    const std::string& disableReason = {}, float* duration = nullptr, const Icon& iconEnd = { nullptr, false } )
{
    const bool disabled = !disableReason.empty();
    MR::UI::ButtonCustomizationParams baseParams;
    baseParams = params.baseParams;
    baseParams.enabled = !disabled;

    mouseRigtButtonPressed = false;
    const auto winPos = ImGui::GetWindowPos();
    const auto& style = ImGui::GetStyle();
    const ImVec4 multColor = ImGui::GetStyleColorVec4( ImGuiCol_Text );

    const auto startButtonPos = ImGui::GetCursorPos();
    ImVec2 endButtonPos( startButtonPos.x + buttonSize.x, startButtonPos.y + buttonSize.y );

    std::string buttonText = "##" + label;
    bool res = MR::UI::buttonEx( buttonText.c_str(), MR::Vector2f( buttonSize.x, buttonSize.y ), baseParams );
    ImGui::SameLine();

    if ( disabled )
        ImGuiHelpers::setDisabledTooltipIfHovered( disableReason.c_str() );
    else
    {
        if ( duration && ImGui::IsItemActive() )
        {
            *duration = ImGui::GetIO().MouseDownDuration[0];
        }
    }

    bool isHovered = ImGui::IsItemHovered();

    const auto startPosIcon = ImVec2(
        startButtonPos.x + style.ItemInnerSpacing.x, ( startButtonPos.y + endButtonPos.y - iconSize.y ) / 2.0f );

    auto startPosIcon2 = startPosIcon;

    float widthIcons = 0;
    if ( icon1.drawIcon && icon2.drawIcon )
    {
        startPosIcon2.x += iconSize.x;
        widthIcons += 2.f * iconSize.x;
    }
    else if ( icon1.drawIcon || icon2.drawIcon )
        widthIcons += iconSize.x;

    const auto startPosText = ImVec2(
        startPosIcon.x + style.ItemInnerSpacing.x + widthIcons,
        ( startButtonPos.y + endButtonPos.y - ImGui::GetFontSize() ) / 2.0f );

    ImVec2 startPosLastIcon = { 0.f, 0.f };
    if ( iconEnd.drawIcon )
    {
        startPosLastIcon = {
            endButtonPos.x - style.ItemInnerSpacing.x - iconSize.x,
            ( startButtonPos.y + endButtonPos.y - iconSize.y ) / 2.0f };
    }

    ImGui::BeginDisabled( disabled );

    if ( icon1.drawIcon )
    {
        ImGui::SetCursorPos( startPosIcon );
        if ( icon1.icon )
            ImGui::Image( *icon1.icon, { iconSize.x, iconSize.y }, icon1.textColor ? multColor : ImVec4{ 1, 1, 1, 1 } );
        else
            ImGui::Dummy( iconSize );
    }
    else
    {
        //        ImGui::Dummy( { 0.f, 0.f } );
    }

    if ( icon2.drawIcon )
    {
        ImGui::SetCursorPos( startPosIcon2 );
        if ( icon2.icon )
            ImGui::Image( *icon2.icon, { iconSize.x, iconSize.y }, icon2.textColor ? multColor : ImVec4{ 1, 1, 1, 1 } );
        else
            ImGui::Dummy( iconSize );
    }
    else
    {
        //        ImGui::Dummy( { 0.f, 0.f } );
    }

    ImGui::SameLine();

    if ( iconEnd.drawIcon )
        ImGui::PushClipRect( { winPos.x, winPos.y }, { winPos.x + startPosLastIcon.x, winPos.y + 100000 }, false );

    const ImU32 color = ImGui::GetColorU32( style.Colors[ImGuiCol_Text] );
    ImGui::GetWindowDrawList()->AddText(
        ImGui::GetFont(), ImGui::GetFontSize(),
        {
            winPos.x + startPosText.x,
            winPos.y + startPosText.y,
        },
        color, label.c_str() );

    if ( iconEnd.drawIcon )
    {
        ImGui::PopClipRect();
        ImGui::SetCursorPos( startPosLastIcon );
        if ( iconEnd.icon )
            ImGui::Image(
                *iconEnd.icon, { iconSize.x, iconSize.y }, iconEnd.textColor ? multColor : ImVec4{ 1, 1, 1, 1 } );
        else
            ImGui::Dummy( iconSize );
    }

    ImGui::EndDisabled();

    if ( !disabled && !res && isHovered && ImGui::IsMouseClicked( ImGuiMouseButton_Right ) )
    {
        mouseRigtButtonPressed = true;
    }
    return res;
}

struct Button
{
    std::string name;
    std::shared_ptr<MR::ImGuiImage> icon;
    std::function<void()> onPressed;
    std::string disableReason;
    MR::Color labelColor = MR::Color::black();
    bool skip = false;
};

// True when the whitelist of the request the case was opened with hides this jaw pair.
bool sIsJawPairBlockedByWhitelist( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    return jawPair && !CaseManagement::isRevisionAllowed( jawPair->getUid() );
}

std::string sDisableReasonOpen( const int jawPairIndex )
{
    if ( jawPairIndex == DataModel::Case::instance().getActiveJawPairIndex() )
        return s_tr( "Setup is already active." );

    return PluginsManager::isPluginDisabled( RevisionsPlugin::instance()->name() );
}

std::string sDisableReasonClone( const int jawPairIndex )
{
    if ( Application::isDoctorViewer() )
    {
        if ( DataModel::isRevisionCanBeUnlocked( DataModel::getJawPair( jawPairIndex ) ) )
            return s_tr( "Unable to clone editable setup" );
    }

    if ( const auto check = PluginsManager::checkSaveAvailable( false ); !check )
        return check.error();

    return {};
}

std::string sDisableReasonRename( const int jawPairIndex )
{
    if ( Application::isDoctorViewer() )
    {
        if ( !DataModel::isRevisionCanBeUnlocked( DataModel::getJawPair( jawPairIndex ) ) )
            return s_tr( "Unable to rename uneditable setup." );
    }
    return {};
}

std::string sDisableReasonSetAsMain( const int jawPairIndex )
{
    if ( DataModel::isMainJawPair( DataModel::getJawPair( jawPairIndex ) ) )
        return s_tr( "Setup is already the main one." );
    return {};
}

std::string sDisableReasonDelete( const int jawPairIndex )
{
    if ( Application::isDoctorViewer() )
    {
        if ( !DataModel::isRevisionCanBeUnlocked( DataModel::getJawPair( jawPairIndex ) ) )
            return s_tr( "Unable to delete uneditable setup." );
    }

    if ( jawPairIndex == DataModel::Case::instance().getActiveJawPairIndex() )
        return s_tr( "Can't delete active setup." );

    return {};
}

std::string sDisableReasonExport( const int jawPairIndex )
{
    if ( Application::isDoctorViewer() )
    {
        if ( !DataModel::isRevisionCanBeUnlocked( DataModel::getJawPair( jawPairIndex ) ) )
            return s_tr( "Unable to export uneditable setup." );
        if ( !DataModel::isRevisionLocked( DataModel::getJawPair( jawPairIndex ) ) )
            return s_tr( "Unable to export setup in editing mode." );
    }

    return {};
}

void sOpenSetup( const int jawPairIndex )
{
    MR::CommandLoop::appendCommand( [jawPairIndex]() { PluginsManager::openSetup( jawPairIndex ); } );
}

void sCloneSetup( const int jawPairIndex )
{
    if ( const auto check = PluginsManager::checkSaveAvailable( true ); !check )
    {
        Logs::error( "Can't clone jaw pair: {}", check.error() );
        return;
    }

    MR::CommandLoop::appendCommand(
        [jawPairIndex]()
        {
            const auto jawPair = DataModel::getJawPair( jawPairIndex );
            if ( !jawPair )
                return;

            if ( const auto cloned = DataModel::cloneRevisionByParentUid( jawPair->getUid() ); !cloned )
                HelpersUI::ImGuiShowModalDialog(
                    { .dialogType = HelpersUI::ModalDialogType::Error,
                      .name = s_tr( "Clone Setup" ),
                      .texts = { cloned.error() } } );
            else
                PluginsManager::autoSave( true );
        } );
}

void sDeleteSetup( const int jawPairIndex )
{
    MR::CommandLoop::appendCommand(
        [jawPairIndex]()
        {
            if ( jawPairIndex != DataModel::Case::instance().getActiveJawPairIndex() )
            {
                const auto name = DataModel::Case::instance().getJawPair( jawPairIndex )->name();
                DataModel::Case::instance().deleteJawPair( jawPairIndex );
                Logs::info( "Jaw pair {} was deleted", name );
                PluginsManager::autoSave( true );
            }
        } );
}

std::string sGetTimeText( const std::string& timestamp )
{
    int y, m, d;
    int H, M, S;
    int r = sscanf( timestamp.c_str(), "%d-%d-%dT%d:%d:%d", &y, &m, &d, &H, &M, &S );
    if ( r != 6 )
    {
        return timestamp;
    }
    return fmt::format( "{}-{:02}-{:02} {:02}:{:02}:{:02}", y, m, d, H, M, S );
}

std::string sGetRevisionNameFromFileName( const std::string& pathOnServer )
{
    if ( auto uid = CaseManagement::revisionUidFromFileName( pathOnServer ); !uid.empty() )
        return uid;
    return PathUtils::pathToString( PathUtils::stringToPath( pathOnServer ).filename().stem() );
}

bool sIsDrawCloneCurrentSetupButton()
{
    if ( Application::isDoctorViewer() )
        return false;
    return true;
}

bool sIsDrawExportSetupButton()
{
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
        return true;

    return false;
}

bool sIsDrawImportSetupButton()
{
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
        return true;

    return false;
}

void sDrawImportRevisionsDialogHeader( const std::string& label )
{
    ImGuiStyle& style = ImGui::GetStyle();

    const auto window = ImGui::GetCurrentWindow();
    // The font comes from the header style the caller holds, see SI::UI::cDialogHeaderStyle
    const auto backupPos = ImGui::GetCursorPos();

    ImGui::PushClipRect(
        { window->Pos.x, window->Pos.y }, { window->Pos.x + window->Size.x, window->Pos.y + window->Size.y }, false );

    ImGui::SetCursorPos( { style.WindowPadding.x, style.FramePadding.y } );
    ImGui::TextUnformatted( label.c_str(), strstr( label.c_str(), "##" ) );

    ImGui::SetCursorPos( backupPos );
    ImGui::PopClipRect();
}

} // namespace

class RevisionsDialogStyle : public BaseDialogStyle
{
public:
    RevisionsDialogStyle()
    {
        noTitleBar_ = MLHelpers::getConfig<bool, "technical.RevisionsPlugin.DialogStyle.noTitleBar">();
        dialogWidth_ = MLHelpers::getConfig<float, "technical.RevisionsPlugin.DialogStyle.dialogWidth">();
        popupWindowWidth_ = 120.f;
        popupInfoWindowWidth_ = 200.f;
    }
    // Named so that Begin gets the padding and the rounding of the design, not the ones of the base dialog:
    // the style is pushed over the content too, where it dresses the popup of the right mouse button
    std::string styleName() const override { return SI::UI::cRevisionsDialogStyle; }
    float popupWindowWidth() const { return popupWindowWidth_; }
    float popupInfoWindowWidth() const { return popupInfoWindowWidth_; }
    ImVec2 importRevisionsDialogWindowSize() const { return { 900.f, 400.f }; }
    // from base plugin
    static MR::Color getDialogHeaderColor() { return SI::UI::dialogHeaderColor(); }
    static MR::Color getBorderColor() { return SI::UI::styleColor( SI::UI::cDialogBaseStyle, ImGuiCol_Border ); }
    ImVec2 getFramePadding() const { return { 12.0f, 9.5f }; }
    ImVec2 getWindowsPadding() const { return { 12.f, 12.f }; }
    float getDialogCornerRadius() const { return 12.f; }
    MR::Color getTableBackground() const { return SI::UI::styleColor( SI::UI::cDialogTableStyle, ImGuiCol_FrameBg ); }
    static MR::Color getCurrentRevisionBtnColor()
    {
        return SI::UI::styleColor( SI::UI::cSetupsMenuStyle, ImGuiCol_Button );
    }
private:
    float popupWindowWidth_ = 0.f;
    float popupInfoWindowWidth_ = 0.f;
};

RevisionsPlugin::RevisionsPlugin() : PluginParent( "Setups" )
{
    sInstance = this;
}

RevisionsPlugin::~RevisionsPlugin()
{
    sInstance = nullptr;
}

RevisionsPlugin* RevisionsPlugin::instance()
{
    return sInstance;
}

std::string RevisionsPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    return {};
}

bool RevisionsPlugin::onSmilePluginDisable_()
{
    resetRenaming_();
    return true;
}

void RevisionsPlugin::drawDialogContent_( ImGuiContext* )
{
    const float menuScaling = MR::UI::scale();

    const auto iconSize = ImVec2{ 16.f * menuScaling, 16.f * menuScaling };
    // const auto iconMain = ImGuiHelpers::loadIconSVG( "setup_main.svg", iconSize );
    const auto iconClone = ImGuiHelpers::loadIconSVG( "setup_current_clone.svg", iconSize );
    const auto iconStatusApproved = ImGuiHelpers::loadIconSVG( SI::UI::cApprovedIcon, iconSize );
    const auto iconStatusRejected = ImGuiHelpers::loadIconSVG( SI::UI::cRejectedIcon, iconSize );

    const auto winPos = ImGui::GetWindowPos();

    auto withStyle = HelpersUI::WithStyle( SI::UI::cRevisionsDialogStyle );

    const auto& style = ImGui::GetStyle();
    ImGui::PushStyleColor( ImGuiCol_Button, style.Colors[ImGuiCol_FrameBg] );
    ImGui::PushStyleColor( ImGuiCol_Border, style.Colors[ImGuiCol_FrameBg] );

    MR::UI::ButtonIconCustomizationParams params;
    params.baseParams.forceImGuiBackground = true;
    params.baseParams.forceImguiTextColor = true;

    // The work rect is the width the window really offers - the window padding and any scrollbar already
    // taken off - and NoPadOuterX keeps the table from insetting a row inside it, so a row stands exactly
    // where every other control of the dialog does. Asking the cell itself would feed the width back into
    // the column and collapse it.
    ImVec2 buttonSize = { ImGui::GetCurrentWindow()->WorkRect.GetWidth(), 24.f * menuScaling };

    if ( ImGui::BeginTable( "#table_revisions", 1, ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX ) )
    {
        int jawPairIndex = 0;
        for ( const auto& jawPair : DataModel::Case::instance().getJawPairs() )
        {
            // Bump index before skipping so it stays aligned with DataModel indices used by actions.
            if ( sIsJawPairBlockedByWhitelist( jawPair ) )
            {
                ++jawPairIndex;
                continue;
            }

            ImGui::TableNextRow();
            ImGui::TableNextColumn();

            // Where the row begins: the popup of the right mouse button opens level with it, and by the
            // time the click is known the cursor has already moved on to the row below
            const float rowTopY = ImGui::GetCursorPosY();

            const bool current = DataModel::Case::instance().getActiveJawPairIndex() == jawPairIndex;
            const bool main = DataModel::isMainJawPair( jawPair );
            if ( current )
            {
                ImGui::PushStyleColor(
                    ImGuiCol_Button, RevisionsPlugin::style().getCurrentRevisionBtnColor().getUInt32() );
            }
            // button draws its caption itself, so the style of the main setup wraps the call
            std::optional<HelpersUI::WithStyle> mainRowStyle;
            if ( main )
                mainRowStyle.emplace( SI::UI::cMainSetupRowStyle );

            auto label = jawPair->getRevisionName();
            if ( label.empty() )
                label = jawPair->name();

            bool isMouseRigtButtonPressed = false;
            float duration = 0.f;
            bool res = false;
            if ( isRenamingActive_() && indexRenameSetup_ == jawPairIndex )
            {
                drawRenaming_( jawPair );
            }
            else
            {
                const bool selected = selectedJawPairIndex_ == jawPairIndex;
                if ( selected )
                    ImGui::PushStyleColor( ImGuiCol_Button, style.Colors[ImGuiCol_ButtonHovered] );

                ImGui::BeginDisabled( isRenamingActive_() );

                const auto iconStatus = jawPair->getRevisionStatus() == DataModel::RevisionStatus::Approved
                    ? iconStatusApproved
                    : jawPair->getRevisionStatus() == DataModel::RevisionStatus::Rejected ? iconStatusRejected
                                                                                          : nullptr;
#ifndef VIEWER_ONLY
                // const Icon icon2 = { main ? iconMain.get() : nullptr, true };
                const Icon icon1 = { .icon = nullptr, .drawIcon = false };
                const Icon icon2 = { .icon = nullptr, .drawIcon = false };
                const Icon iconEnd = { .icon = iconStatus.get(), .drawIcon = true, .textColor = false };
#else
                const Icon icon1 = { .icon = iconStatus.get(), .drawIcon = true, .textColor = false };
                const Icon icon2 = { .icon = nullptr, .drawIcon = false };
                const Icon iconEnd = { .icon = nullptr, .drawIcon = false, .textColor = false };
#endif

                res = sDrawButton(
                    label, icon1, icon2, iconSize, buttonSize, params, isMouseRigtButtonPressed,
                    sDisableReasonOpen( -1 ), &duration, iconEnd );
                ImGui::EndDisabled();

                if ( selected )
                    ImGui::PopStyleColor();
            }

            mainRowStyle.reset();

            if ( current )
            {
                ImGui::PopStyleColor();
            }
            if ( isMouseRigtButtonPressed )
            {
                Logs::info( "Clicked Right Mouse button" );
                popupWinPos_ = {
                    ( winPos.x + ImGui::GetWindowSize().x ) / menuScaling, ( winPos.y + rowTopY ) / menuScaling };
                selectedJawPairIndex_ = jawPairIndex;
                showPopup_ = true;
            }
            if ( sDisableReasonRename( jawPairIndex ).empty() && duration > 0.5f ) // 0.5 sec
            {
                indexRenameSetup_ = jawPairIndex; // activate renaming when hold left mouse button more than 0.3 sec
                MR::getViewerInstance().incrementForceRedrawFrames( 1 );
            }
            else if ( res && !current )
            {
                const auto disableReasonOpen = sDisableReasonOpen( jawPairIndex );
                if ( disableReasonOpen.empty() )
                    sOpenSetup( jawPairIndex );
                else
                {
                    Logs::warn( "{}", disableReasonOpen );
                }
            }

            ++jawPairIndex;
        }

        if ( sIsDrawCloneCurrentSetupButton() || sIsDrawExportSetupButton() || sIsDrawImportSetupButton() )
        {
            // row of its own: padding of the row is the gap, the line adds none under it
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            SI::UI::separator( /*compact=*/true, /*spacingAfter=*/0.f );
        }

        ImGui::BeginDisabled( isRenamingActive_() );

        bool isMouseRigtButtonPressed = false;
        if ( sIsDrawCloneCurrentSetupButton() )
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();

            const Icon icon1 = { iconClone.get(), true };
            const Icon icon2 = { nullptr, false };

            if ( sDrawButton(
                     s_tr( "Clone current setup" ), icon1, icon2, iconSize, buttonSize, params,
                     isMouseRigtButtonPressed,
                     sDisableReasonClone( DataModel::Case::instance().getActiveJawPairIndex() ) ) )
            {
                sCloneSetup( DataModel::Case::instance().getActiveJawPairIndex() );
            }
        }

        if ( sIsDrawExportSetupButton() )
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();

            Icon icon1 = { nullptr, true };
            Icon icon2 = { nullptr, false };

            if ( sDrawButton(
                     s_tr( "Export current setup" ), icon1, icon2, iconSize, buttonSize, params,
                     isMouseRigtButtonPressed,
                     sDisableReasonExport( DataModel::Case::instance().getActiveJawPairIndex() ) ) )
            {
                if ( const auto& jawPair = DataModel::getActiveJawPair() )
                    CaseManagement::exportRevisionWithProgress( jawPair->getUid() );
            }
        }

        if ( sIsDrawImportSetupButton() )
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();

            Icon icon1 = { nullptr, true };
            Icon icon2 = { nullptr, false };

            if ( sDrawButton(
                     s_tr( "Import setup" ), icon1, icon2, iconSize, buttonSize, params, isMouseRigtButtonPressed ) )
            {
                revisionFiles_.clear();
                if ( auto res = CaseManagement::findCaseFiles( "_revision_" ) )
                {
                    revisionFiles_ = std::move( res.value() );
                }
                if ( revisionFiles_.empty() )
                {
                    HelpersUI::ImGuiShowModalDialog(
                        { .dialogType = HelpersUI::ModalDialogType::Ok,
                          .name = s_tr( "Import Setup" ),
                          .texts = { { s_tr( "No setups for importing" ) } } } );
                }
                else
                    showImportRevisionsDialog_ = true;
            }
        }

        ImGui::EndDisabled();

        ImGui::EndTable();
    }

    if ( ImGui::IsKeyPressed( ImGuiKey::ImGuiKey_Escape ) )
    {
        resetRenaming_();
    }

    drawPopup_();

    ImGui::PopStyleColor( 2 );

    drawImportRevisionsDialog_();
}

bool RevisionsPlugin::drawActiveRevisionButton( const ImVec2& buttonSize )
{
    auto withStyle = HelpersUI::WithStyle( "ActiveSetupButton" );

    const std::string disableReason = this->disableReason();

    const float menuScaling = MR::UI::scale();

    const auto iconSize = ImVec2{ 16.f * menuScaling, 16.f * menuScaling };
    //    const auto iconMain = ImGuiHelpers::loadIconSVG( "setup_main.svg", iconSize );
    const auto iconList = ImGuiHelpers::loadIconSVG( "setup_list.svg", iconSize );
    const auto iconStatusApproved = ImGuiHelpers::loadIconSVG( SI::UI::cApprovedIcon, iconSize );
    const auto iconStatusRejected = ImGuiHelpers::loadIconSVG( SI::UI::cRejectedIcon, iconSize );

    const auto& style = ImGui::GetStyle();
    ImGui::PushStyleColor( ImGuiCol_Button, style.Colors[ImGuiCol_FrameBg] );
    ImGui::PushStyleColor( ImGuiCol_Border, style.Colors[ImGuiCol_FrameBg] );

    MR::UI::ButtonIconCustomizationParams params;
    params.baseParams.forceImGuiBackground = true;
    params.baseParams.forceImguiTextColor = true;
    bool isMouseRightButtonPressed = false;
    bool res = false;

    if ( disableReason.empty() )
    {
        const auto jawPair = DataModel::getActiveJawPair();
        const bool main = DataModel::isMainJawPair( jawPair );

        const auto iconStatus = jawPair->getRevisionStatus() == DataModel::RevisionStatus::Approved ? iconStatusApproved
            : jawPair->getRevisionStatus() == DataModel::RevisionStatus::Rejected                   ? iconStatusRejected
                                                                                                    : nullptr;

        // button draws its caption itself, so the style of the main setup wraps the call
        HelpersUI::WithStyle mainRowStyle( main ? SI::UI::cMainSetupRowStyle : "" );

        const Icon icon1 = { iconStatus.get(), true, false };
        const Icon icon2 = { nullptr, false };
        const Icon icon3 = { iconList.get(), true };

        const std::string& label = DataModel::getActiveJawPair()->getRevisionName();
        float duration = 0.f;
        res = sDrawButton(
            label, icon1, icon2, iconSize, { buttonSize.x * menuScaling, buttonSize.y * menuScaling }, params,
            isMouseRightButtonPressed, {}, &duration, icon3 );
    }
    else
    {
        const Icon icon1 = { nullptr, false };
        const Icon icon2 = { nullptr, false };
        sDrawButton(
            disableReason, icon1, icon2, iconSize, { buttonSize.x * menuScaling, buttonSize.y * menuScaling }, params,
            isMouseRightButtonPressed, disableReason );
    }

    ImGui::PopStyleColor( 2 );
    return res;
}

bool RevisionsPlugin::isRenamingActive_() const
{
    return indexRenameSetup_ >= 0;
}

void RevisionsPlugin::drawRenaming_( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto& style = ImGui::GetStyle();
    ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 1 );
    ImGui::PushStyleColor( ImGuiCol_Border, style.Colors[ImGuiCol_ButtonHovered] );
    if ( !renamed_ )
        renamed_ = jawPair->getRevisionName();

    std::array<char, 1024> buffer;
    buffer.fill( 0 );
    renamed_->copy( buffer.data(), renamed_->length(), 0 );
    if ( ImGui::InputTextEx(
             "##input_revision_rename", 0, buffer.data(), (int)buffer.size(), ImVec2{ 0.f, 24.f * MR::UI::scale() },
             0 ) )
    {
        *renamed_ = buffer.data();
    }

    if ( ImGui::IsItemDeactivatedAfterEdit() )
    {
        if ( DataModel::getJawPairByRevisionName( *renamed_ ) )
        {
            Logs::error( "Revision with name {} alreaady exists", *renamed_ );
        }
        else
        {
            Logs::info( "Revision with name {} renamed to {}", jawPair->getRevisionName(), *renamed_ );
            jawPair->setRevisionName( *renamed_ );
        }
        resetRenaming_();
    }
    else if ( ImGui::IsItemDeactivated() )
    {
        resetRenaming_();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

void RevisionsPlugin::resetRenaming_()
{
    renamed_.reset();
    indexRenameSetup_ = -1;
}

void RevisionsPlugin::closePopup_()
{
    showPopup_ = false;
    selectedJawPairIndex_ = -1;
    selectedPopupIndex_ = -1;
    ImGui::CloseCurrentPopup();
}

void RevisionsPlugin::drawPopup_()
{
    if ( !showPopup_ )
        return;

    const std::string nameWindow = "##RevisionsPopup";
    bool menuOpened = ImGui::IsPopupOpen( nameWindow.c_str() );

    if ( !menuOpened )
    {
        ImGui::OpenPopup( nameWindow.c_str() );
        if ( !ImGui::IsPopupOpen( nameWindow.c_str() ) )
        {
            closePopup_();
            return;
        }
    }

    const float menuScaling = MR::UI::scale();
    const auto& style = ImGui::GetStyle();

    const auto winWidth = RevisionsPlugin::style().popupWindowWidth();
    const auto iconSize = ImVec2{ 16.f * menuScaling, 16.f * menuScaling };

    const auto iconMain = ImGuiHelpers::loadIconSVG( "setup_main.svg", iconSize );
    const auto iconOpen = ImGuiHelpers::loadIconSVG( "setup_open.svg", iconSize );
    const auto iconClone = ImGuiHelpers::loadIconSVG( SI::UI::cCopyIcon, iconSize );
    const auto iconRename = ImGuiHelpers::loadIconSVG( SI::UI::cRenameIcon, iconSize );
    const auto iconInfo = ImGuiHelpers::loadIconSVG( SI::UI::cInfoIcon, iconSize );
    const auto iconDelete = ImGuiHelpers::loadIconSVG( SI::UI::cDeleteIcon, iconSize );
    const auto disableReasonOpen = sDisableReasonOpen( selectedJawPairIndex_ );
    const auto disableReasonClone = sDisableReasonClone( selectedJawPairIndex_ );
    const auto disableReasonRename = sDisableReasonRename( selectedJawPairIndex_ );
    const auto disableReasonDelete = sDisableReasonDelete( selectedJawPairIndex_ );
    const auto disableReasonSetAsMain = sDisableReasonSetAsMain( selectedJawPairIndex_ );
    const bool skipInViewer = Application::isDoctorViewer();
    std::vector<Button> buttons = {
        { _t( "Open" ), iconOpen, [jawPairIndex = selectedJawPairIndex_]() { sOpenSetup( jawPairIndex ); },
          disableReasonOpen },
        { _t( "Clone" ), iconClone, [jawPairIndex = selectedJawPairIndex_]() { sCloneSetup( jawPairIndex ); },
          disableReasonClone, MR::Color::black() },
        { _t( "Rename" ), iconRename,
          [this]()
          {
              indexRenameSetup_ = selectedJawPairIndex_;
              closePopup_();
          },
          disableReasonRename },
        { _t( "Set as main" ), iconMain,
          [this, jawPairIndex = selectedJawPairIndex_]()
          {
              const auto jawPair = DataModel::getJawPair( jawPairIndex );
              if ( !jawPair )
                  return;
              DataModel::Case::instance().setMainJawPairUid( jawPair->getUid() );
              Logs::info( "Revision {} is the main one now", jawPair->getRevisionName() );
              // Popup stands over the row that changes, as it does for Rename and Delete
              closePopup_();
          },
          disableReasonSetAsMain, MR::Color::black(), skipInViewer },
        { _t( "Info" ), iconInfo,
          [this, menuScaling]()
          {
              winPosInfoPopup_ = {
                  popupWinPos_.x + ImGui::GetWindowSize().x / menuScaling,
                  popupWinPos_.y + ImGui::GetCursorPosY() / menuScaling };
              showInfoPopup_ = true;
          } },
        { _t( "Delete" ), iconDelete,
          [this]()
          {
              sDeleteSetup( selectedJawPairIndex_ );
              closePopup_();
          },
          disableReasonDelete, MR::Color::red(), skipInViewer },
    };

    // the label is drawn right of the icon, so the popup has to fit the widest translation;
    // the configured width is only a lower bound
    float availRegionX = winWidth * menuScaling - 2.f * style.FramePadding.x - 2.f * style.CellPadding.x;
    for ( const auto& button : buttons )
    {
        if ( button.skip )
            continue;
        const float labelRegionX =
            ImGui::CalcTextSize( _tr( button.name.c_str() ) ).x + iconSize.x + 3.f * style.ItemInnerSpacing.x;
        if ( labelRegionX > availRegionX )
            availRegionX = labelRegionX;
    }
    ImVec2 buttonSize = { availRegionX, 24.f * menuScaling };

    MR::UI::ButtonIconCustomizationParams params;
    params.baseParams.forceImGuiBackground = true;
    params.baseParams.forceImguiTextColor = true;

    ImGuiWindowFlags window_flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_Popup |
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoMove;

    ImGui::SetNextWindowPos( { popupWinPos_.x * menuScaling, popupWinPos_.y * menuScaling } );
    ImGui::SetNextWindowSize(
        ImVec2( availRegionX + 2.f * style.FramePadding.x + 2.f * style.CellPadding.x, 0.f ), ImGuiCond_Appearing );

    ImGui::Begin( nameWindow.c_str(), NULL, window_flags );
    if ( ImGui::BeginTable( "#table_revisions_popup", 1, ImGuiTableFlags_NoSavedSettings ) )
    {
        bool isMouseRigtButtonPressed = false;
        int index = 0;
        for ( const auto& button : buttons )
        {
            if ( button.skip )
                continue;

            // Row of its own: drawn in the cell of a button, it made that row taller than every other.
            // Padding of the row is the gap around the line, the same above it and below
            if ( button.name == "Info" || button.name == "Delete" )
            {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                SI::UI::separator( /*compact=*/true, /*spacingAfter=*/0.f );
            }

            ImGui::TableNextRow();
            ImGui::TableNextColumn();

            ImGui::PushStyleColor( ImGuiCol_Text, button.labelColor.getUInt32() );

            const bool hovered = selectedPopupIndex_ == index;
            if ( hovered )
                ImGui::PushStyleColor( ImGuiCol_Button, style.Colors[ImGuiCol_ButtonHovered] );

            const Icon icon1 = { button.icon.get(), true };
            const Icon icon2 = { nullptr, false };
            if ( sDrawButton(
                     _tr( button.name.c_str() ), icon1, icon2, iconSize, buttonSize, params, isMouseRigtButtonPressed,
                     button.disableReason ) )
            {
                if ( button.onPressed )
                    button.onPressed();
                if ( button.name == "Info" )
                    selectedPopupIndex_ = index;
            }
            if ( hovered )
                ImGui::PopStyleColor();

            ImGui::PopStyleColor();

            ++index;
        }

        ImGui::EndTable();
    }
    drawPopupInfo_();

    ImGui::EndPopup();

    bool cancel = ImGui::IsKeyPressed( ImGuiKey::ImGuiKey_Escape );
    if ( !cancel )
        cancel = ( ImGui::IsMouseClicked( 0 ) || ImGui::IsMouseClicked( 1 ) ) &&
            !( ImGui::IsAnyItemHovered() || ImGui::IsWindowHovered( ImGuiHoveredFlags_AnyWindow ) );
    if ( cancel )
    {
        closePopup_();
    }
}

void RevisionsPlugin::closePopupInfo_()
{
    showInfoPopup_ = false;
    selectedPopupIndex_ = -1;
    ImGui::CloseCurrentPopup();
}

void RevisionsPlugin::drawPopupInfo_()
{
    if ( !showInfoPopup_ || selectedJawPairIndex_ < 0 )
        return;

    const std::string nameWindow = "##RevisionsInfoPopup";
    bool menuOpened = ImGui::IsPopupOpen( nameWindow.c_str() );

    if ( !menuOpened )
    {
        ImGui::OpenPopup( nameWindow.c_str() );
        if ( !ImGui::IsPopupOpen( nameWindow.c_str() ) )
        {
            closePopupInfo_();
            return;
        }
    }

    const float menuScaling = MR::UI::scale();

    const auto winWidth = RevisionsPlugin::style().popupInfoWindowWidth();

    ImGuiWindowFlags window_flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_Popup |
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoMove;

    ImGui::SetNextWindowPos( { winPosInfoPopup_.x * menuScaling, winPosInfoPopup_.y * menuScaling } );
    ImGui::SetNextWindowSize( ImVec2( winWidth, 0.f ), ImGuiCond_Appearing );

    const auto& jawPair = DataModel::getJawPair( selectedJawPairIndex_ );

    ImGui::Begin( nameWindow.c_str(), NULL, window_flags );
    if ( ImGui::BeginTable( "#table_revisions_info_popup", 2, ImGuiTableFlags_NoSavedSettings ) )
    {
        ImGui::TableNextRow();
        {
            ImGui::TableNextColumn();
            ImGui::Text( "%s", _tr( "Status:" ) );
            ImGui::TableNextColumn();
            const auto status = MLHelpers::JsonReflection::serializeObject( jawPair->getRevisionStatus() ).asString();
            ImGui::Text( "%s", status.c_str() );
        }
        ImGui::TableNextRow();
        {
            ImGui::TableNextColumn();
            ImGui::Text( "%s", _tr( "Parent setup:" ) );
            ImGui::TableNextColumn();
            const auto parentSetup = DataModel::getParentJawPair( jawPair );
            ImGui::Text( "%s", parentSetup ? parentSetup->getRevisionName().c_str() : _tr( "No" ) );
        }
        ImGui::TableNextRow();
        {
            ImGui::TableNextColumn();
            ImGui::Text( "%s", _tr( "Uid:" ) );
            ImGui::TableNextColumn();
            ImGui::Text( "%s", jawPair->getUid().c_str() );
        }
        ImGui::TableNextRow();
        {
            ImGui::TableNextColumn();
            ImGui::Text( "%s", _tr( "Created:" ) );
            ImGui::TableNextColumn();
            ImGui::Text( "%s", Utils::Strings::iso8601UtcToLocalTime( jawPair->getTimeCreated() ).c_str() );
        }
        ImGui::EndTable();
    }
    ImGui::EndPopup();

    bool cancel = ImGui::IsKeyPressed( ImGuiKey::ImGuiKey_Escape );
    if ( !cancel )
        cancel = ( ImGui::IsMouseClicked( 0 ) || ImGui::IsMouseClicked( 1 ) ) &&
            !( ImGui::IsAnyItemHovered() || ImGui::IsWindowHovered( ImGuiHoveredFlags_AnyWindow ) );
    if ( cancel )
    {
        closePopupInfo_();
    }
}

void RevisionsPlugin::createDialogStyle_()
{
    style_ = std::make_unique<RevisionsDialogStyle>();
}

const RevisionsDialogStyle& RevisionsPlugin::style() const
{
    return *std::dynamic_pointer_cast<RevisionsDialogStyle>( style_ );
}

void RevisionsPlugin::drawImportRevisionsDialog_()
{
    if ( !showImportRevisionsDialog_ )
    {
        ImGuiHelpers::closePopup( " ##popup" );
        return;
    }

    if ( showImportRevisionsDialog_ && !ImGui::IsPopupOpen( " ##popup" ) )
    {
        ImGui::OpenPopup( " ##popup" );
    }

    if ( ImGui::IsPopupOpen( " ##popup" ) )
    {
        const ImVec2 windowSize = style().importRevisionsDialogWindowSize();

        const float menuScaling = MR::UI::scale();
        const ImVec2 windowSizeScaled{ windowSize.x * menuScaling, windowSize.y * menuScaling };
        ImGui::SetNextWindowSize( windowSizeScaled, ImGuiCond_Always );

        ImGui::PushStyleVar(
            ImGuiStyleVar_ItemSpacing,
            { MR::cDefaultItemSpacing * menuScaling, MR::cDefaultItemSpacing * menuScaling } );
        ImGui::PushStyleVar(
            ImGuiStyleVar_WindowPadding,
            { style().getWindowsPadding().x * menuScaling, style().getWindowsPadding().y * menuScaling } );
        ImGui::PushStyleVar( ImGuiStyleVar_WindowRounding, style().getDialogCornerRadius() * menuScaling );
        ImGui::PushStyleVar(
            ImGuiStyleVar_FramePadding,
            { style().getFramePadding().x * menuScaling, style().getFramePadding().y * menuScaling } );

        // First, so that the border pushed over it is the first to be popped below
        HelpersUI::WithStyle headerStyle( SI::UI::cDialogHeaderStyle );
        ImGui::PushStyleColor( ImGuiCol_Border, style().getBorderColor().getUInt32() );

        ImGui::GetCurrentContext()->DimBgRatio = 1.0f;
        if ( ImGui::BeginPopupModal( " ##popup", &showImportRevisionsDialog_, ImGuiWindowFlags_NoResize ) )
        {
            sDrawImportRevisionsDialogHeader( s_tr( "Import Setup" ) );
            drawImportRevisionsDialogContent_( { windowSize.x, ImGui::GetContentRegionAvail().y / menuScaling } );

            if ( ImGui::IsKeyPressed( ImGuiKey::ImGuiKey_Escape ) )
            {
                showImportRevisionsDialog_ = false;
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }

        ImGui::PopStyleColor();
        ImGui::PopStyleVar( 4 );
    }
}

void RevisionsPlugin::drawImportRevisionsDialogContent_( const ImVec2& windowSizeUnscaled )
{
    auto defaultFont = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::Default );
    if ( defaultFont )
        ImGui::PushFont( defaultFont, 0.f /*keep current size*/ );

    const float menuScaling = MR::UI::scale();
    const float buttonHeight = 24.f;

    ImGuiStyle& style = ImGui::GetStyle();
    ImVec2 windowSize = {
        windowSizeUnscaled.x * menuScaling - 2.f * style.FramePadding.x, windowSizeUnscaled.y * menuScaling };

    ImGui::PushStyleColor( ImGuiCol_FrameBg, RevisionsPlugin::style().getTableBackground().getUInt32() );
    ImGui::PushStyleColor( ImGuiCol_TableBorderStrong, RevisionsPlugin::style().getBorderColor().getUInt32() );
    ImGui::PushStyleColor( ImGuiCol_TableBorderLight, RevisionsPlugin::style().getBorderColor().getUInt32() );

    ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, { 4 * menuScaling, 1.5f * menuScaling } );

    const float desiredRawHeightWithCellPaddings = buttonHeight * menuScaling + 2.f * style.CellPadding.y;
    const float desiredRawHeightWithoutCellPaddings = buttonHeight * menuScaling;

    const auto drawList = ImGui::GetWindowDrawList();
    const ImVec2 cursorPos = ImGui::GetCursorPos();
    {
        const ImVec2 drawAreaPos = ImGui::GetWindowPos() + cursorPos; // in absolute coordinates
        ImRect bbox = { drawAreaPos, addVec( drawAreaPos, { windowSize.x, windowSize.y } ) };
        drawList->AddRectFilled( bbox.Min, bbox.Max, ImGui::GetColorU32( ImGuiCol_FrameBg ), style.FrameRounding );
    }
    ImGui::SetCursorPos( { cursorPos.x + style.FramePadding.x, cursorPos.y + style.FramePadding.y } );

    ImGui::BeginChild(
        "##child_group_revisions_list",
        { windowSize.x - 2.f * style.FramePadding.x, windowSize.y - 2.f * style.FramePadding.y },
        ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar );

    static const auto drawTextInCell = []( const std::string& text, const bool centerByX = false )
    {
        ImGui::TableNextColumn();
        if ( text.empty() )
            return;

        if ( centerByX )
        {
            const auto width = ImGui::CalcTextSize( text.c_str() ).x;
            ImGui::SetCursorPosX(
                ImGui::GetCursorPosX() + ( ImGui::GetContentRegionAvail().x - width ) * .5f ); // Adjust for text width
        }

        ImGui::Text( "%s", text.c_str() );
    };

    static auto getAvailWidth = []( const float availWidth, const float cellPadding,
                                    const std::vector<float>& fixedWidths, const int countColumns )
    {
        float availRegionX = availWidth;
        for ( size_t index = 0; index < fixedWidths.size(); ++index )
            availRegionX -= fixedWidths[index];
        availRegionX -= countColumns * 2.f * cellPadding;
        return availRegionX;
    };

    constexpr int countColumns = 3;
    constexpr int countColumnsHeaderTable = countColumns + 1; // all plus Import
    static const std::array<std::string, countColumnsHeaderTable> headers = {
        s_tr( "Setup Name" ), s_tr( "Path" ), s_tr( "Created" ), " " };

    const auto widthTime = ImGui::CalcTextSize( " 2025-09-30 00-00-00 " ).x;
    const auto widthImport = ImGui::CalcTextSize( _tr( "Import" ) ).x + 2.f * style.FramePadding.x;
    if ( ImGui::BeginTable( "#revisions_list_table_header", countColumnsHeaderTable, ImGuiTableFlags_NoSavedSettings ) )
    {
        const std::vector<float> fixedColumns = { widthTime, widthImport };
        const auto availRegionX = getAvailWidth(
            ImGui::GetContentRegionAvail().x - style.CellPadding.x, style.CellPadding.x, fixedColumns,
            countColumnsHeaderTable );

        const auto font = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::SemiBold );
        if ( font )
            ImGui::PushFont( font, 0.f /*keep current size*/ );

        // Widths are specified _without_ CellPadding. If you specify a width of 100.0f, the column will be cover
        // (100.0f + Padding * 2.0f)

        ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, availRegionX * 0.2f );
        ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, availRegionX * 0.8f );
        ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, widthTime );
        ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, widthImport );

        ImGui::TableNextRow();

        for ( auto& header : headers )
            drawTextInCell( header, true );

        if ( font )
            ImGui::PopFont();

        ImGui::EndTable();
    }

    if ( ImGui::BeginTable(
             "#revisions_list_table_container", 2, ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_ScrollY ) )
    {
        {
            const auto availRegionX = ImGui::GetContentRegionAvail().x - widthImport - 4.f * style.CellPadding.x;

            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, availRegionX );
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, widthImport + 2.f * style.CellPadding.x );
        }

        ImGui::TableNextColumn();

        // calculate cell padding that text align by center of y
        const auto fontSize = ImGui::GetCurrentContext()->FontSize;
        const auto cellPaddingY = ( desiredRawHeightWithCellPaddings - fontSize ) * 0.5f;
        ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, { style.CellPadding.x, cellPaddingY } );

        if ( ImGui::BeginTable(
                 "#cases_list_table", countColumns,
                 ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_Borders | ImGuiTableFlags_Resizable ) )
        {
            const std::vector<float> fixedColumns = { widthTime };
            const auto availRegionX =
                getAvailWidth( ImGui::GetContentRegionAvail().x, style.CellPadding.x, fixedColumns, countColumns );

            ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, availRegionX * 0.2f );
            ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, availRegionX * 0.8f );
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthStretch, widthTime );

            for ( auto& desc : revisionFiles_ )
            {
                ImGui::TableNextRow();
                ImGui::TableSetBgColor( ImGuiTableBgTarget_RowBg0, MR::Color::white().getUInt32() );

                drawTextInCell( sGetRevisionNameFromFileName( desc.key ), true );
                drawTextInCell( desc.key );

                drawTextInCell( sGetTimeText( desc.createdAt ), true );
            }
            ImGui::EndTable();
        }

        ImGui::PopStyleVar( 1 );

        ImGui::TableNextColumn();
        if ( ImGui::BeginTable( "#revisions_list_table_buttons", 1, ImGuiTableFlags_NoSavedSettings ) )
        {
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, widthImport );

            int num = 0;
            for ( auto& desc : revisionFiles_ )
            {
                ++num;

                ImGui::TableNextRow();
                ImGui::TableNextColumn();

                std::string disableReason;
                std::string tooltip;

                const std::string bthOpenName =
                    fmt::format( "{}##{}{}", _tr( "Import" ), num, "[permission_cms_cases_read]" );

                if ( SI::UI::button(
                         SI::UI::ButtonType::Main, bthOpenName.c_str(),
                         { widthImport, desiredRawHeightWithoutCellPaddings }, tooltip.c_str(),
                         disableReason.c_str() ) )
                {
                    importRevisionFile_( desc );
                }
            }
            ImGui::EndTable();
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();

    ImGui::PopStyleVar( 1 );
    ImGui::PopStyleColor( 3 );

    if ( defaultFont )
        ImGui::PopFont();
}

void RevisionsPlugin::importRevisionFile_( const WebServices::CMSFileInfo& desc )
{
    showImportRevisionsDialog_ = false;

    const auto callbackSuccess = [this]()
    {
        revisionFiles_.clear();
    };
    const auto callbackError = [file = desc.key]( const std::string& error )
    {
        MR::pushNotification( { .text = error, .type = MR::NotificationType::Error } );
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::Ok,
              .name = s_tr( "Import Setup Error!" ),
              .texts = { { fmt::format( f_tr( "Import setup file {} error: {}" ), file, error ) } } } );
    };
    CaseManagement::importRevisionWithProgress( desc, callbackSuccess, callbackError );
}

MR_REGISTER_RIBBON_ITEM( RevisionsPlugin )
