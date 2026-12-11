#ifdef _WIN32
#include "SubmitBugPlugin.h"

#include "SmileInspectorCommonPlugins/AutosavePlugin.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "SmileInspectorBasicUtils/PlatformUI.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/i18n.h"

#include "MRMesh/MRSystem.h"
#include "MRViewer/MRRibbonFontManager.h"
#include "MRViewer/MRRibbonSchema.h"

namespace
{

struct SubmitBugDialogStyle
{
    MR::Color getDialogHeaderColor() { return SI::UI::dialogHeaderColor(); }
    MR::Color getBorderColor() { return SI::UI::styleColor( SI::UI::cDialogBaseStyle, ImGuiCol_Border ); }
    float getDialogCornerRadius() const
    {
        return MLHelpers::getConfig<float, "technical.OpenCaseDialogStyle.dialogCornerRadius">();
    }
    float getButtonHeight() const
    {
        return MLHelpers::getConfig<float, "technical.OpenCaseDialogStyle.buttonHeight">();
    }
};

SubmitBugDialogStyle& getDialogStyle()
{
    static SubmitBugDialogStyle style;
    return style;
}

} // namespace

SubmitBugPlugin::SubmitBugPlugin() : SmileBasePlugin( "Submit Bug", WorkflowType::None, MR::StatePluginTabs::Test )
{}

SubmitBugPlugin::~SubmitBugPlugin()
{}

void SubmitBugPlugin::drawDialog( ImGuiContext* )
{
    float menuScaling = MR::UI::scale();
    auto& viewerRef = MR::Viewer::instanceRef();
    auto menuWidth = 420.0f * menuScaling;
    float menuHeight = 450.0f * menuScaling;
    if ( !responseLabelText_.empty() )
    {
        menuHeight = 100.0f * menuScaling;
    }
    ImVec2 windowSize( menuWidth, menuHeight );
    auto origin = ImVec2(
        ( viewerRef.framebufferSize.x - windowSize.x ) / 2.f, ( viewerRef.framebufferSize.y - windowSize.y ) / 2.f );
    MR::ImGuiMV::SetNextWindowPosMainViewport( origin, ImGuiCond_Always );
    ImGui::SetNextWindowSize( windowSize, ImGuiCond_Always );
    ImGui::SetNextWindowSizeConstraints( ImVec2( -1, -1 ), ImVec2( -1, -1 ) );

    ImGui::PushStyleVar( ImGuiStyleVar_WindowRounding, getDialogStyle().getDialogCornerRadius() * menuScaling );
    MLHELPERS_FINALLY( ImGui::PopStyleVar(); );

    // First, so that the border pushed over it is the first to be popped
    HelpersUI::WithStyle headerStyle( SI::UI::cDialogHeaderStyle );
    ImGui::PushStyleColor( ImGuiCol_Border, getDialogStyle().getBorderColor().getUInt32() );
    MLHELPERS_FINALLY( ImGui::PopStyleColor(); );

    ImGui::GetCurrentContext()->DimBgRatio = 1.0f;

    auto flags = ImGuiWindowFlags_None;
    const auto popUpID = s_tr( "Submit bug" ) + "##fields";
    if ( !ImGui::IsPopupOpen( popUpID.c_str() ) )
    {
        ImGui::OpenPopup( popUpID.c_str() );
    }

    if ( ImGui::BeginPopupModal( popUpID.c_str(), &dialogIsOpen_, flags ) )
    {
        ImGui::Spacing();
        if ( responseLabelText_.empty() )
        {
            drawSubmitBugContent_( getDialogStyle().getButtonHeight() );
        }
        else
        {
            if ( issue_.self.empty() )
            {
                ImGui::TextWrapped( "%s", responseLabelText_.c_str() );
            }
            else
            {
                const ImVec4 linksColor = MR::Color( 108, 108, 255, 255 );
                std::string link = issue_.self;
                if ( ImGui::Link( link.c_str(), ImGui::GetColorU32( linksColor ) ) )
                    MR::OpenLink( link );
            }
        }

        ImGui::EndPopup();
    }
}

bool SubmitBugPlugin::onEnable()
{
    canSaveCase_ = false;
    attachSceneObjects_ = false;
    constexpr bool runDataModelCheckers = true;
    if ( const auto check = PluginsManager::checkSaveAvailable( runDataModelCheckers ) )
    {
        canSaveCase_ = true;
    }
    responseLabelText_.clear();
    return true;
}

bool SubmitBugPlugin::onDisable()
{
    return true;
}

void SubmitBugPlugin::drawSubmitBugContent_( const float buttonHeight )
{
    auto inputHeight = buttonHeight * MR::UI::scale();
    auto menuWidth = 400.0f * MR::UI::scale();
    auto menuHeight = 300.0f * MR::UI::scale();
    static ImGuiInputTextFlags flags = ImGuiInputTextFlags_None;

    ImGui::Text( "%s", _tr( "Summary" ) );
    MR::UI::inputText( "##Summary", summary_ );
    ImGui::Text( "%s", _tr( "Description" ) );
    MR::UI::inputTextMultiline( "##Description", description_, { menuWidth, menuHeight }, flags );

    bool noCaseOpened = !DataModel::isCaseOpened();

    ImGui::BeginDisabled( noCaseOpened );
    SI::UI::checkbox( _tr( "Attach current case" ), &attachSceneObjects_ );
    if ( noCaseOpened )
        ImGuiHelpers::setDisabledTooltipIfHovered( _tr( "A case needs to be open to attach" ) );
    ImGui::EndDisabled();

    ImGui::SameLine();
    if ( SI::UI::button( SI::UI::ButtonType::Main, _tr( "Submit bug" ), { -1, inputHeight } ) )
    {
#ifdef _WIN32
        SET_BUSY_BLOCK;
        JiraBugProject project = MLHelpers::getConfig<JiraBugProject, "technical.SubmitBugPlugin.JiraCredentials">();
        // Endpoint defaults live in the struct; the config ships them empty and may override.
        const JiraBugProject projectDefaults;
        if ( project.projectKey.empty() )
            project.projectKey = projectDefaults.projectKey;
        if ( project.jiraBaseUrl.empty() )
            project.jiraBaseUrl = projectDefaults.jiraBaseUrl;
        const BugReport report{
            .summary = summary_,
            .description = description_,
            .productInfo = Application::productInfo(),
            // the open case's own copy, or with none open the work a crash left - another window's is not ours to send
            .autosaveCopy = AutosavePlugin::backupToAttach(),
            .attachCaseDataToBug = attachSceneObjects_,
            .saveCaseForAttachment = canSaveCase_ };
        if ( auto sbRes = submitBug( project, report ) )
        {
            issue_ = sbRes.value();
            issue_.self = project.jiraBaseUrl + "/browse/" + issue_.key;
            std::string status = issue_.id + " " + issue_.key + " " + issue_.self;
            Logs::info( "Created issue: {}", issue_.key );
            responseLabelText_ = status;
            summary_.clear();
            description_.clear();
        }
        else
        {
            responseLabelText_ = sbRes.error();
            Logs::error( "Submit Bug error: {}", responseLabelText_ );
        }
#else
        responseLabelText_ = "Available for Windows desktop build only";
#endif // _WIN32
    }
}

MR_REGISTER_RIBBON_ITEM( SubmitBugPlugin )
#endif // EMSCRIPTEN
