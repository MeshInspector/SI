#include "ExportToViewerPlugin.h"

#include "SaveCasePlugin.h"

#include "SmileInspectorCommonPlugins/CaseManagementWithProgress.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "MRMesh/MRSystem.h"
#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRRibbonFontManager.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonRegisterItem.h"

namespace
{

ExportToViewerPlugin* sInstance{ nullptr };

void sDrawHeader()
{
    const auto font = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::BigSemiBold );
    if ( font )
        ImGui::PushFont( font, 0.f /*keep current size*/ );

    const auto cursorPos = ImGui::GetCursorPos();

    ImGui::SetCursorPos( ImVec2{ cursorPos.x + 5.f * MR::UI::scale(), cursorPos.y + 5.f * MR::UI::scale() } );

    ImGui::Text( "%s", _tr( "Choose Viewer & Setup" ) );

    if ( font )
        ImGui::PopFont();
}

void sDrawSwitcher( ExportToViewerPlugin::SwitcherMode& mode, const float heightUnscaled )
{
    // Unified segmented switcher; unscaled size, 0 width fills the available dialog width.
    int value = ( mode == ExportToViewerPlugin::SwitcherMode::Doctor ) ? 0 : 1;
    const std::vector<std::string> labels = { s_tr( "Doctor Viewer" ), s_tr( "Patient Viewer" ) };
    if ( SI::UI::modeSwitcher( "##ViewerModeSwitcher", labels, value, { 0.f, heightUnscaled } ) )
        mode =
            ( value == 0 ) ? ExportToViewerPlugin::SwitcherMode::Doctor : ExportToViewerPlugin::SwitcherMode::Patient;
}

void sDrawCommentDoctor( const ExportToViewerPlugin::SwitcherMode mode )
{
    if ( mode != ExportToViewerPlugin::SwitcherMode::Doctor )
        return;

    const ImVec2 iconSize = { 12.f * MR::UI::scale(), 14.f * MR::UI::scale() };
    const auto iconHelp = ImGuiHelpers::loadIconSVG( u8"comment_lightbulb.svg", iconSize );

    const auto cursorPos = ImGui::GetCursorPos();

    ImGui::Image( *iconHelp.get(), { iconSize.x, iconSize.y }, ImVec4{ 1, 1, 1, 1 } );

    ImGui::SetCursorPos( { cursorPos.x + iconSize.x + 5.f * MR::UI::scale(), cursorPos.y } );

    MR::UI::transparentTextWrapped(
        "%s", _tr( "Please note: the doctor will be asked to sign in to view & edit case." ) );
}

void sDrawCommentPatient( const ExportToViewerPlugin::SwitcherMode mode )
{
    if ( mode != ExportToViewerPlugin::SwitcherMode::Patient )
        return;

    {
        const auto cursorPos = ImGui::GetCursorPos();
        ImGui::SetCursorPos( ImVec2{ cursorPos.x, cursorPos.y + 5.f * MR::UI::scale() } );
    }

    const ImVec2 iconSize = { 12.f * MR::UI::scale(), 14.f * MR::UI::scale() };
    const auto iconHelp = ImGuiHelpers::loadIconSVG( u8"comment_exclamation.svg", iconSize );

    const auto cursorPos = ImGui::GetCursorPos();

    ImGui::Image( *iconHelp.get(), { iconSize.x, iconSize.y }, ImVec4{ 1, 1, 1, 1 } );

    ImGui::SetCursorPos( { cursorPos.x + iconSize.x + 5.f * MR::UI::scale(), cursorPos.y } );

    MR::UI::transparentTextWrapped( "%s", _tr( "Only one the selected setup will be visible to the patient." ) );
}

} // namespace

class ExportToViewerDialogStyle : public BaseDialogStyle
{
public:
    ExportToViewerDialogStyle()
    {
        noTitleBar_ = MLHelpers::getConfig<bool, "technical.ExportToViewerPlugin.DialogStyle.noTitleBar">();
        dialogWidth_ = MLHelpers::getConfig<float, "technical.ExportToViewerPlugin.DialogStyle.dialogWidth">();
    }

    // Named so that Begin gets the padding and the rounding of the design, not the ones of the base dialog
    std::string styleName() const override { return SI::UI::cExportToViewerDialogStyle; }

    float dialogWidth() const override
    {
        // Grow so the Doctor/Patient switcher labels fit (longer in some locales); never below config.
        const float switcherWidth =
            SI::UI::segmentedSwitcherPreferredWidth( { s_tr( "Doctor Viewer" ), s_tr( "Patient Viewer" ) } ) +
            2.f * ImGui::GetStyle().WindowPadding.x;
        return std::max( BaseDialogStyle::dialogWidth(), switcherWidth );
    }

    static MR::Color getCurrentRevisionBtnColor()
    {
        return SI::UI::styleColor( SI::UI::cSetupsMenuStyle, ImGuiCol_Button );
    }

    static MR::Color getDisabledCheckBoxColor()
    {
        return SI::UI::styleColor( SI::UI::cSetupsMenuStyle, ImGuiCol_TextDisabled );
    }
};

ExportToViewerPlugin::ExportToViewerPlugin() : SmileBasePlugin( "Export To Viewer" )
{
    sInstance = this;
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::CaseClosed )
            {
                revisionsToExport_.clear();
                switcherMode_ = SwitcherMode::Doctor;
                revisionUidForExportToPatientViewer_ = {};
            }
        } );
}

ExportToViewerPlugin::~ExportToViewerPlugin()
{
    sInstance = nullptr;
}

ExportToViewerPlugin* ExportToViewerPlugin::instance()
{
    return sInstance;
}

std::string ExportToViewerPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();

    if ( const auto checkCaseReadyToExportToViewer = DataModel::checkCaseReadyToExportToViewer();
         !checkCaseReadyToExportToViewer )
        return checkCaseReadyToExportToViewer.error();

    return {};
}

bool ExportToViewerPlugin::onSmilePluginEnable_()
{
    return true;
}

bool ExportToViewerPlugin::onSmilePluginDisable_()
{
    style_.reset();
    return true;
}

void ExportToViewerPlugin::createDialogStyle_()
{
    style_ = std::make_unique<ExportToViewerDialogStyle>();
}

const ExportToViewerDialogStyle& ExportToViewerPlugin::style() const
{
    return *std::dynamic_pointer_cast<ExportToViewerDialogStyle>( style_ );
}

void ExportToViewerPlugin::drawDialogContent_( ImGuiContext* )
{
    const float menuScaling = MR::UI::scale();

    const auto iconSize = ImVec2{ 16.f * menuScaling, 16.f * menuScaling };
    //    const auto iconMain = ImGuiHelpers::loadIconSVG( u8"setup_main.svg", iconSize );
    const auto iconStatusApproved = ImGuiHelpers::loadIconSVG( SI::UI::cApprovedIcon, iconSize );
    const auto iconStatusRejected = ImGuiHelpers::loadIconSVG( SI::UI::cRejectedIcon, iconSize );

    const bool isDoctorMode = switcherMode_ == SwitcherMode::Doctor;

    sDrawHeader();
    sDrawSwitcher( switcherMode_, SI::UI::getSegmentedSwitcherHeightUnscaled() );

    sDrawCommentPatient( switcherMode_ );

    auto withStyle = HelpersUI::WithStyle( SI::UI::cExportToViewerDialogStyle );

    const auto& style = ImGui::GetStyle();

    // rows stand equally apart whichever viewer is chosen: radio buttons used to sit tighter than boxes
    ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, { style.CellPadding.x, style.CellPadding.y + 3.f * menuScaling } );

    // collect revisions ready to export
    std::optional<std::string> approvedSetupUid;
    std::optional<std::string> mainSetupUid;
    std::unordered_set<std::string> revisionsReadyToExport;
    std::map<std::string, std::string> revisionsNotReadyToExport;
    for ( int index = 0; index < DataModel::getJawPairCount(); ++index )
    {
        const auto& jawPair = DataModel::getJawPair( index );
        const auto checkReadyForExport = DataModel::checkRevisonReadyToExportToViewer( jawPair );
        const bool readyToExport = checkReadyForExport.has_value();
        if ( readyToExport )
            revisionsReadyToExport.insert( jawPair->getUid() );
        else
            revisionsNotReadyToExport[jawPair->getUid()] = checkReadyForExport.error();

        const bool main = DataModel::isMainJawPair( jawPair );
        const bool approved = jawPair->getRevisionStatus() == DataModel::RevisionStatus::Approved;

        if ( !approvedSetupUid && approved )
            approvedSetupUid = jawPair->getUid();
        if ( !mainSetupUid && main )
            mainSetupUid = jawPair->getUid();
    }

    // set default
    if ( !revisionUidForExportToPatientViewer_.empty() &&
         !revisionsReadyToExport.contains( revisionUidForExportToPatientViewer_ ) )
        revisionUidForExportToPatientViewer_ = {}; // reset if selected revision is no longer ready for export
    if ( revisionUidForExportToPatientViewer_.empty() )
    {
        // set approved setup as default if exists and ready for export
        if ( approvedSetupUid && revisionsReadyToExport.contains( *approvedSetupUid ) )
            revisionUidForExportToPatientViewer_ = *approvedSetupUid;
        // set approved setup as default if exists and ready for export
        else if ( mainSetupUid && revisionsReadyToExport.contains( *mainSetupUid ) )
            revisionUidForExportToPatientViewer_ = *mainSetupUid;
    }

    const std::string spaces( 1024, ' ' );
    if ( ImGui::BeginTable( "#table_export_revisions", 2, ImGuiTableFlags_NoSavedSettings ) )
    {
        ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthStretch );
        ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, 16.f * menuScaling );

        int jawPairIndex = 0;
        for ( const auto& jawPair : DataModel::Case::instance().getJawPairs() )
        {
            const auto jawPairUid = jawPair->getUid();
            const bool current = DataModel::Case::instance().getActiveJawPairIndex() == jawPairIndex;
            const bool main = DataModel::isMainJawPair( jawPair );
            const bool approved = jawPair->getRevisionStatus() == DataModel::RevisionStatus::Approved;
            const bool readyToExport = revisionsReadyToExport.contains( jawPairUid );

            auto label = jawPair->getRevisionName();
            if ( label.empty() )
                label = jawPair->name();
            label += spaces + fmt::format( "##checkbox_reviion_{}", jawPairIndex );

            ImGui::TableNextRow();

            ImGui::TableNextColumn();

            if ( current )
            {
                ImGui::TableSetBgColor(
                    ImGuiTableBgTarget_RowBg0, ExportToViewerPlugin::style().getCurrentRevisionBtnColor().getUInt32() );
            }

            // checkbox and radio button name their own font and colour: theirs is overridden, not wrapped
            const std::string rowStyle = main ? SI::UI::cMainSetupRowStyle : std::string{};

            if ( !revisionsToExport_.contains( jawPairUid ) )
                revisionsToExport_[jawPairUid] = main || approved; // select by default

            std::string disableReason;
            if ( !readyToExport )
            {
                revisionsToExport_[jawPairUid] = false; // can't select revision for export
                disableReason =
                    s_tr( REVISION_IS_NOT_READY_TO_EXPORT ) + " " + revisionsNotReadyToExport.at( jawPairUid );
            }

            bool disabled = !disableReason.empty();
            if ( isDoctorMode )
            {
                if ( disableReason.empty() && CaseManagement::isSaveViewerPreviewFileEveryCaseSaving() )
                {
                    revisionsToExport_[jawPairUid] = readyToExport; // select all revisions ready for export
                    disableReason = fmt::format(
                        f_tr(
                            "All setups available for export will be exported. To select specific setups uncheck parameter Setting-Features '{}'." ),
                        s_tr( REVISION_EXPORT_EVERY_SAVING ) );
                }

                disabled = !disableReason.empty();

                ImGui::BeginDisabled( disabled );

                if ( disabled && !revisionsToExport_[jawPairUid] )
                {
                    ImGui::PushStyleColor(
                        ImGuiCol_FrameBg, ExportToViewerPlugin::style().getDisabledCheckBoxColor().getUInt32() );
                }

                SI::UI::checkbox( label.c_str(), &revisionsToExport_[jawPairUid], rowStyle );

                if ( disabled && !revisionsToExport_[jawPairUid] )
                {
                    ImGui::PopStyleColor();
                }

                ImGui::EndDisabled();
            }
            else
            {
                ImGui::BeginDisabled( disabled );

                if ( disabled )
                {
                    ImGui::PushStyleColor(
                        ImGuiCol_FrameBg, ExportToViewerPlugin::style().getDisabledCheckBoxColor().getUInt32() );
                }

                int value = -1;
                if ( revisionUidForExportToPatientViewer_ == jawPairUid )
                    value = jawPairIndex;

                if ( SI::UI::radioButton( label.c_str(), &value, jawPairIndex, rowStyle ) )
                {
                    revisionUidForExportToPatientViewer_ = jawPairUid;
                }

                if ( disabled )
                {
                    ImGui::PopStyleColor();
                }

                ImGui::EndDisabled();
            }

            if ( disabled )
                ImGuiHelpers::setDisabledTooltipIfHovered( disableReason.c_str() );

            if ( ImGui::IsItemHovered() )
            {
                // Use ImGuiTableBgTarget_RowBg0 or RowBg1, doesn't matter much here
                ImGui::TableSetBgColor(
                    ImGuiTableBgTarget_RowBg0, style.Colors[ImGuiCol_ButtonHovered].operator MR::Color().getUInt32() );
            }

            ImGui::TableNextColumn();

            const auto iconStatus = approved                                          ? iconStatusApproved
                : jawPair->getRevisionStatus() == DataModel::RevisionStatus::Rejected ? iconStatusRejected
                                                                                      : nullptr;
            if ( iconStatus )
                ImGui::Image( *iconStatus.get(), { iconSize.x, iconSize.y }, ImVec4{ 1, 1, 1, 1 } );

            if ( jawPairIndex < DataModel::Case::instance().getJawPairs().size() - 1 )
            {
                ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, { 0.f, 1.f * menuScaling } );
                ImGui::TableNextRow();
                ImGui::Dummy( { 1.f, 1.f } );
                ImGui::PopStyleVar();
            }

            ++jawPairIndex;
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleVar();

    SI::UI::separator( /*compact=*/true );

    sDrawCommentDoctor( switcherMode_ );

    std::string disableReason;
    std::unordered_set<std::string> revisionsUidsToExport;
    if ( isDoctorMode )
    {
        for ( const auto& [uid, val] : revisionsToExport_ )
        {
            if ( val )
                revisionsUidsToExport.insert( uid );
        }

        const bool mainRevisionReadyForExport =
            revisionsUidsToExport.contains( DataModel::Case::instance().getMainJawPairUid() );

        const bool approvedRevisionReadyForExport =
            approvedSetupUid ? revisionsUidsToExport.contains( *approvedSetupUid ) : true;

        if ( const auto pluginSaveCase = SaveMenuItem::instance() )
            disableReason = pluginSaveCase->isAvailable( {} );
        if ( disableReason.empty() && revisionsUidsToExport.empty() )
            disableReason = s_tr( "No setups to export." );
        if ( disableReason.empty() && !mainRevisionReadyForExport )
        {
            disableReason = fmt::format(
                f_tr( "Main setup {} is not chosen to export." ),
                DataModel::getJawPairByUid( DataModel::Case::instance().getMainJawPairUid() )->getRevisionName() );
        }
        if ( disableReason.empty() && !approvedRevisionReadyForExport )
        {
            disableReason = fmt::format(
                f_tr( "Approved setup {} is not chosen to export." ),
                DataModel::getJawPairByUid( *approvedSetupUid )->getRevisionName() );
        }
    }
    else if ( revisionUidForExportToPatientViewer_.empty() )
    {
        disableReason = s_tr( "No setup chosen for export." );
    }
    {
        const float buttonWidth = ImGui::GetContentRegionAvail().x;
        const float buttonHeight = 32.f * menuScaling;
        if ( SI::UI::button(
                 SI::UI::ButtonType::Main, _tr( "Create link" ), { buttonWidth, buttonHeight }, nullptr,
                 disableReason.c_str() ) )
        {
            const auto callbackAfterSave = [this]()
            {
                if ( switcherMode_ == SwitcherMode::Patient )
                {
                    uploadedPreview_ = {};

                    const auto callbackSuccess = [this]( const WebServices::PatientService::UploadedPreview& uploaded )
                    {
                        showLinkToViwerDialog_ = true;
                        uploadedPreview_ = uploaded;
                    };

                    const auto callbackError = [this]( const std::string& error )
                    {
                        MR::pushNotification(
                            { .text = translateError( error ), .type = MR::NotificationType::Error } );
                        HelpersUI::ImGuiShowModalDialog( {
                            .dialogType = HelpersUI::ModalDialogType::Error,
                            .name = s_tr( "Export Setup Error!" ),
                            .texts = { translateError( error ) },
                        } );

                        showLinkToViwerDialog_ = false;
                    };

                    CaseManagement::savePreviewPatientWithProgress(
                        revisionUidForExportToPatientViewer_, callbackSuccess, callbackError );
                }
                else
                    showLinkToViwerDialog_ = true;
            };

            if ( const auto savePlugin = MR::Viewer::instanceRef().getPluginInstance<SaveCasePlugin>() )
            {
                if ( isDoctorMode )
                    savePlugin->saveCaseWithPreviewFile( revisionsUidsToExport, callbackAfterSave );
                else
                    savePlugin->saveCase( callbackAfterSave );
            }
        }
    }
    if ( showLinkToViwerDialog_ )
        showLinkToViwerDialog_ = HelpersUI::ImGuiDrawLinkToViewerDialog(
            switcherMode_ == SwitcherMode::Doctor ? HelpersUI::ViewerLinkKind::Doctor
                                                  : HelpersUI::ViewerLinkKind::Patient,
            uploadedPreview_ );
}

MR_REGISTER_RIBBON_ITEM( ExportToViewerPlugin )
