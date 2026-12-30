#include "AboutPlugin.h"

#include "SmileInspectorCommonPlugins/SIUIElements.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"

#include "MRMesh/MRLog.h"
#include "MRMesh/MRSystem.h"
#include "MRMesh/MRSystemPath.h"
#include "MRPch/MRJson.h"
#include "MRPch/MRSpdlog.h"
#include "MRPch/MRTBB.h"
#include "MRPch/MRWasm.h"
#include "MRViewer/MRClipboard.h"
#include "MRViewer/MRColorTheme.h"
#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRGetSystemInfoJson.h"
#include "MRViewer/MRGladGlfw.h"
#include "MRViewer/MRGLMacro.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRUITestEngine.h"

#include <filesystem>

#ifdef _WIN32
#include <shlobj.h>
#include <windows.h>
#include <shellapi.h>
#include <psapi.h>
#endif

using namespace MR;

// the three colours of the dialog, read rather than pushed: a link asks for its own colour, and the
// two texts are handed down to the drawing of the third-party table
constexpr char cAboutDialogStyle[] = "AboutDialog";

static AboutPlugin* sInstance{ nullptr };
AboutPlugin::AboutPlugin() : PluginParent( "About Smile Inspector" )
{
    sInstance = this;
}

AboutPlugin::~AboutPlugin()
{
    sInstance = nullptr;
}

AboutPlugin* AboutPlugin::instance()
{
    return sInstance;
}

void openPath( const std::filesystem::path& path )
{
#ifdef _WIN32
    ShellExecuteW( NULL, NULL, utf8ToWide( utf8string( path ).c_str() ).c_str(), NULL, NULL, SW_SHOWNORMAL );
#else
#if defined __APPLE__
    auto openres = system( ( "open " + utf8string( path ) ).c_str() );
#else
    auto openres = system( ( "xdg-open " + utf8string( path ) ).c_str() );
#endif
    if ( openres == -1 )
    {
        spdlog::warn( "Error opening " + utf8string( path ) );
    }
#endif // _WIN32
}

void createLibDescription(
    const ImVec2 alignment, const std::string& title, const std::string& description, const std::string& link,
    float menuScaling, const ImVec4& textColor, const ImVec4& secondaryTextColor )
{
    const auto id = ImGui::GetID( ( title + description ).c_str() );
    std::string itemid = "##" + std::to_string( id );

    if ( ImGui::BeginChild( id, alignment ) )
    {
        auto font = RibbonFontManager::getFontByTypeStatic( RibbonFontManager::FontType::SemiBold );
        if ( font )
            ImGui::PushFont( font, 0.f /*keep current size*/ );
        ImGui::TextColored( textColor, "%s", title.c_str() );
        if ( font )
            ImGui::PopFont();

        ImGui::PushStyleColor( ImGuiCol_Text, secondaryTextColor );
        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + 2.0f * menuScaling );
        ImGui::TextWrapped( "%s", description.c_str() );
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();

    if ( ImGui::IsWindowHovered() )
    {
        ImGui::PushStyleVar( ImGuiStyleVar_ChildBorderSize, 2.f );
        ImGui::PopStyleVar();
    }

    ImGui::PushStyleVar(
        ImGuiStyleVar_WindowPadding, { cDefaultWindowPaddingX * menuScaling, cDefaultWindowPaddingY * menuScaling } );
    SI::UI::setInfoTooltipIfHovered( _tr( "Click to open" ) );
    ImGui::PopStyleVar();

    if ( ImGui::IsItemClicked() )
        OpenLink( link );
}

void createOpenButton( const std::string& buttonText, const ImVec2& buttonSize, const std::filesystem::path& path )
{
    ImGui::PushID( utf8string( path ).c_str() );
    if ( UI::button( buttonText.c_str(), buttonSize ) )
        openPath( path );

    ImGui::PopID();
}

void sameLineFromRight( float shift )
{
    ImGui::SameLine( 0.0f, 0.0f );
    ImGui::SameLine( 0.0f, ImGui::GetContentRegionAvail().x - shift );
}

#ifndef __EMSCRIPTEN__
void drawModalCopyButton_( const std::string& name, const std::string& line )
{
    const float menuScaling = MR::UI::scale();

    const uint32_t picColor = ColorTheme::getRibbonColor( ColorTheme::RibbonColorsType::TabClicked ).getUInt32();
    const uint32_t bgColor = ColorTheme::getRibbonColor( ColorTheme::RibbonColorsType::ModalBackground ).getUInt32();

    ImGui::PushStyleColor( ImGuiCol_Button, 0 );
    ImGui::PushStyleColor( ImGuiCol_Border, 0 );

    auto drawList = ImGui::GetWindowDrawList();
    const auto pos = ImGui::GetCursorScreenPos();
    const float buttonSize = 24.0f * menuScaling;
    const std::string copyButtonName = "Copy " + name;
    if ( ImGuiHelpers::plainButton(
             ( std::string( "##CopyButton" ) + name ).c_str(), ImVec2( buttonSize, buttonSize ),
             copyButtonName.c_str() ) )
    {
        if ( name.find( "dir" ) == std::string::npos && name.find( "file" ) == std::string::npos )
            (void)SetClipboardText( name + " " + line ); // TODO: process potential error
        else
            (void)SetClipboardText( line );
    }
    UI::setTooltipIfHovered( _tr( "Copy to Clipboard" ) );

    drawList->AddRectFilled(
        { pos.x + 5.0f / 24.0f * buttonSize, pos.y + 8.0f / 24.0f * buttonSize },
        { pos.x + 14.0f / 24.0f * buttonSize, pos.y + 20.0f / 24.0f * buttonSize }, bgColor, 2.0f * menuScaling );
    drawList->AddRect(
        { pos.x + 5.0f / 24.0f * buttonSize, pos.y + 8.0f / 24.0f * buttonSize },
        { pos.x + 14.0f / 24.0f * buttonSize, pos.y + 20.0f / 24.0f * buttonSize }, picColor, 2.0f * menuScaling, 0,
        menuScaling );
    drawList->AddRectFilled(
        { pos.x + 9.0f / 24.0f * buttonSize, pos.y + 4.0f / 24.0f * buttonSize },
        { pos.x + 18.0f / 24.0f * buttonSize, pos.y + 16.0f / 24.0f * buttonSize }, bgColor, 2.0f * menuScaling );
    drawList->AddRect(
        { pos.x + 9.0f / 24.0f * buttonSize, pos.y + 4.0f / 24.0f * buttonSize },
        { pos.x + 18.0f / 24.0f * buttonSize, pos.y + 16.0f / 24.0f * buttonSize }, picColor, 2.0f * menuScaling, 0,
        menuScaling );

    ImGui::PopStyleColor( 2 );
}
#endif

void showSystemInfo()
{
    const float menuScaling = MR::UI::scale();

    auto& viewerRef = Viewer::instanceRef();
    const float menuWidth = 570 * menuScaling;
#ifndef __EMSCRIPTEN__
    const float menuHeight = 711 * menuScaling;
#else
    const float menuHeight = 551 * menuScaling;
#endif

    const ImVec2 windowSize{ menuWidth, menuHeight };
    const ImVec2 origin{
        ( viewerRef.framebufferSize.x - windowSize.x ) / 2.f, ( viewerRef.framebufferSize.y - windowSize.y ) / 2.f };
    ImGui::SetNextWindowPos( origin, ImGuiCond_Appearing );
    ImGui::SetNextWindowSize( windowSize, ImGuiCond_Appearing );
    ImGui::SetNextWindowSizeConstraints( windowSize, ImVec2( windowSize.x, -1 ) );

    const float cSystemInfoWindowPadding = 24.0f * menuScaling;
    ImGui::PushStyleVar(
        ImGuiStyleVar_WindowPadding, { cSystemInfoWindowPadding, cModalWindowPaddingY * menuScaling } );
    const auto flags = ImGuiWindowFlags_NoTitleBar;
    if ( !ImGui::BeginModalNoAnimation( "System Info", nullptr, flags ) )
        return ImGui::PopStyleVar();

    auto menu = getViewerInstance().getMenuPlugin();
    if ( !menu )
        return ImGui::PopStyleVar();

    const auto& style = ImGui::GetStyle();
    auto headlineFont = RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::Headline );
    if ( headlineFont )
    {
        ImGui::PushFont( headlineFont, headlineFont->LegacySize * 0.75f );
    }

    ImGui::Text( "%s", _tr( "System Information" ) );
    if ( headlineFont )
    {
        ImGui::PopFont();
    }

    Json::Value root = GetSystemInfoJson();
#ifndef __EMSCRIPTEN__
    const float copyButtonPadding = 21.5f * menuScaling;
    sameLineFromRight(
        ImGui::CalcTextSize( _tr( "Copy to Clipboard" ) ).x + 2.0f * copyButtonPadding + 40.f * menuScaling );
    // "- 4.0f * menuScaling" eliminates shift of the font
    ImGui::SetCursorPosY( style.WindowPadding.y - 4.0f * menuScaling );
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { copyButtonPadding, style.FramePadding.y } );
    if ( UI::button( _tr( "Copy to Clipboard" ) ) )
        (void)SetClipboardText( root.toStyledString() ); // TODO: process potential error
    ImGui::PopStyleVar();
#endif

    sameLineFromRight( 24.0f * menuScaling );
    ImGui::SetCursorPosY( style.WindowPadding.y - 2.0f * menuScaling );
    ImGui::ModalExitButton();

    ImGui::SetCursorPosY( ImGui::GetCursorPosY() + 2.0f * cDefaultItemSpacing * menuScaling );
    ImGui::Text( "%s %s", Application::name().c_str(), Application::version().c_str() );

    ImGui::SetCursorPosY( ImGui::GetCursorPosY() + 2.0f * cDefaultItemSpacing * menuScaling );

    const float cSystemInfoHeight = 0; // means auto-detect
    const float cSystemInfoWidth = menuWidth - 2.0f * cSystemInfoWindowPadding;
    ImGui::BeginChild( "SystemInformation", ImVec2( cSystemInfoWidth, cSystemInfoHeight ) );

    auto addReadOnlyLine =
        [&]( const std::string& name, const std::string& line, std::function<void()> onClickLink = {} )
    {
        ImGui::PushStyleColor( ImGuiCol_Text, Color::gray().getUInt32() );
        ImGui::PushStyleVar(
            ImGuiStyleVar_FramePadding, { 1.5f * cButtonPadding * menuScaling, cButtonPadding * menuScaling } );
        // read only so const_sast should be ok
        UI::inputText(
            ( "##" + name ).c_str(), const_cast<std::string&>( line ),
            ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_AutoSelectAll );
        ImGui::SameLine( 0, 1.5f * style.ItemInnerSpacing.x );
        ImGui::PopStyleColor();
        if ( !onClickLink )
            ImGui::Text( "%s", name.c_str() );
        else if ( ImGui::Link( name.c_str() ) )
            onClickLink();
        ImGui::PopStyleVar();

#ifndef __EMSCRIPTEN__
        sameLineFromRight( 30.0f * menuScaling );
        drawModalCopyButton_( name, line );
#endif
    };
    auto addReadOnlyLineFromJson =
        [&]( const std::string& name, const Json::Value& val, std::function<void()> onClickLink = {} )
    {
        if ( !val.isString() )
            return;
        addReadOnlyLine( name, val.asString(), onClickLink );
    };

    const auto itemWidth = 300.0f * menuScaling;

    ImGui::PushItemWidth( itemWidth - style.IndentSpacing );
#ifndef __EMSCRIPTEN__
    addReadOnlyLineFromJson( _tr( "Operating System" ), root["OS Version"] );
    UI::separator( _tr( "Files and Directories" ) );
    addReadOnlyLine(
        _tr( "Resources Directory" ), utf8string( SystemPath::getResourcesDirectory() ),
        []() { OpenDocument( SystemPath::getResourcesDirectory() ); } );
    addReadOnlyLine(
        _tr( "Config Directory" ), utf8string( getUserConfigDir() ), []() { OpenDocument( getUserConfigDir() ); } );
    addReadOnlyLine(
        _tr( "Log File" ), utf8string( Logger::instance().getLogFileName() ),
        []() { OpenDocument( Logger::instance().getLogFileName().parent_path() ); } );
#endif

    auto cpu = root["CPU Info"];
    if ( cpu.isObject() )
    {
        UI::separator( _tr( "CPU" ) );
        addReadOnlyLineFromJson( _tr( "Model Name" ), cpu["CPU"] );
        addReadOnlyLine( _tr( "Concurrent Threads" ), fmt::format( "{}", cpu["Concurrent threads"].asUInt64() ) );
    }

    auto graphics = root["Graphics Info"];
    if ( graphics.isObject() )
    {
        UI::separator( _tr( "Graphics" ) );
        addReadOnlyLineFromJson( _tr( "OpenGL Vendor" ), graphics["OpenGL Vendor"] );
        addReadOnlyLineFromJson( _tr( "OpenGL Renderer" ), graphics["OpenGL Renderer"] );
        addReadOnlyLineFromJson( _tr( "OpenGL Version" ), graphics["OpenGL Version"] );
        auto msaa = graphics["MSAA"].asString();
        if ( msaa == "0" )
            msaa = s_tr( "Off" );
        else
            msaa = "x" + msaa;
        addReadOnlyLine( _tr( "MSAA" ), msaa );
        addReadOnlyLineFromJson( _tr( "CUDA Versions" ), graphics["CUDA Versions"] );
        addReadOnlyLineFromJson( _tr( "CUDA Compute Capability" ), graphics["CUDA Compute Capability"] );
        addReadOnlyLineFromJson( _tr( "CUDA Memory" ), graphics["CUDA memory"] );
    }

    auto window = root["Window Info"];
    if ( window.isObject() )
    {
        UI::separator( _tr( "Display" ) );
        addReadOnlyLineFromJson( _tr( "Framebuffer Size" ), window["Framebuffer size"] );
        addReadOnlyLineFromJson( _tr( "Window Size" ), window["Window size"] );
        addReadOnlyLineFromJson( _tr( "Pixel Ratio" ), window["Pixel ratio"] );
        addReadOnlyLineFromJson( _tr( "System Scaling" ), window["System scaling"] );
        addReadOnlyLineFromJson( _tr( "Menu Scaling" ), window["Menu scaling"] );
    }

    auto memory = root["Memory Info"];
    if ( memory.isObject() )
    {
        UI::separator( _tr( "System Memory" ) );
        addReadOnlyLineFromJson( _tr( "Virtual Memory Total" ), memory["Virtual memory total"] );
        addReadOnlyLineFromJson( _tr( "Virtual Memory Available" ), memory["Virtual memory available"] );
        addReadOnlyLineFromJson( _tr( "Physical Memory Total" ), memory["Physical memory total"] );
        addReadOnlyLineFromJson( _tr( "Physical Memory Available" ), memory["Physical memory available"] );
    }

    auto procMem = root["Process Memory"];
    if ( procMem.isObject() )
    {
        UI::separator( _tr( "Process Memory" ) );
        addReadOnlyLineFromJson( _tr( "Peak Virtual Memory" ), procMem["Peak virtual memory"] );
        addReadOnlyLineFromJson( _tr( "Current Virtual Memory" ), procMem["Current virtual memory"] );
        addReadOnlyLineFromJson( _tr( "Peak Physical Memory" ), procMem["Peak physical memory"] );
        addReadOnlyLineFromJson( _tr( "Current Physical Memory" ), procMem["Current physical memory"] );
    }

    if ( const auto& inst = HistoryStore::getViewerInstance() )
    {
        UI::separator( _tr( "History Store Memory" ) );
        addReadOnlyLineFromJson( _tr( "Currently Used" ), bytesString( inst->calcUsedMemory() ) );
        addReadOnlyLineFromJson( _tr( "Maximum Limit" ), bytesString( inst->getMemoryLimit() ) );
    }

    ImGui::PopItemWidth();

    ImGui::Dummy( {} );
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::EndPopup();
}

void drawUserInformationBlock( float menuScaling, const ImVec4& blockBgColor )
{
    const auto email = WebServices::WebAuthorization::instance().signedInEmail();
    if ( email.empty() )
        return;

    auto context = ImGui::GetCurrentContext();
    auto window = context->CurrentWindow;
    auto drawList = ImGui::GetWindowDrawList();
    const auto userBlockHeight = 58 * menuScaling;
    // draw user area
    ImGui::PushClipRect( window->InnerRect.Min, window->InnerRect.Max, false );

    auto startLocalPos = ImGui::GetCursorPos();
    auto startPos = ImGui::GetCursorScreenPos();
    startPos.x = window->InnerRect.Min.x;
    auto maxCorner = startPos;
    maxCorner.x += window->SizeFull.x;
    maxCorner.y += userBlockHeight;
    drawList->AddRectFilled( startPos, maxCorner, ImGui::GetColorU32( blockBgColor ) );

    const float cAvatarRadius = 12 * menuScaling;
    const ImVec2 centerPos = ImVec2(
        startPos.x + window->WindowPadding.x + cDefaultItemSpacing * menuScaling + cAvatarRadius,
        startPos.y + userBlockHeight * 0.5f );
    const auto bgColor = ColorTheme::getRibbonColor( ColorTheme::RibbonColorsType::ToolbarClicked ).getUInt32();
    const auto borderColor = ColorTheme::getRibbonColor( ColorTheme::RibbonColorsType::TabClicked ).getUInt32();

    drawList->AddCircleFilled( centerPos, cAvatarRadius, bgColor );
    drawList->AddCircle( centerPos, cAvatarRadius, borderColor, 0, menuScaling );

    const float cHeadRadius = cAvatarRadius * 0.25f;
    const ImVec2 headCenterPos = ImVec2( centerPos.x, centerPos.y - cHeadRadius - menuScaling );
    drawList->AddCircle( headCenterPos, cHeadRadius, ImGui::GetColorU32( ImGuiCol_Text ), 0, menuScaling );
    const auto bodyMinCorner = ImVec2( centerPos.x - 2.0f * cHeadRadius - menuScaling, centerPos.y + menuScaling );
    const auto bodyMaxCorner =
        ImVec2( centerPos.x + 2.0f * cHeadRadius + menuScaling, centerPos.y + 3.0f * menuScaling + cHeadRadius );
    drawList->AddRect(
        bodyMinCorner, bodyMaxCorner, ImGui::GetColorU32( ImGuiCol_Text ), cHeadRadius, ImDrawFlags_RoundCornersTop,
        menuScaling );
    drawList->AddLine(
        ImVec2( bodyMinCorner.x, bodyMaxCorner.y - 1 ), ImVec2( bodyMaxCorner.x - 1, bodyMaxCorner.y - 1 ), bgColor,
        menuScaling );

    ImGui::SetCursorPosY( startLocalPos.y + ( userBlockHeight - ImGui::GetFontSize() ) * 0.5f );
    ImGui::SetCursorPosX( 60 * menuScaling );

    if ( email.size() <= 33 )
    {
        ImGui::Text( "%s", email.c_str() );
    }
    else
    {
        auto shortEmail = email.substr( 0, 30 ) + "...";
        ImGui::Link( shortEmail.c_str(), ImGui::GetColorU32( ImGuiCol_Text ) );
        UI::setTooltipIfHovered( email );
    }
    ImGui::SetCursorPos( startLocalPos );

    ImGui::PopClipRect();
    ImGui::SetCursorPosY( startLocalPos.y + userBlockHeight );
}

void AboutPlugin::drawDialog( ImGuiContext* )
{
    const float menuScaling = MR::UI::scale();

    const ImVec4 textColor = SI::UI::styleColor( cAboutDialogStyle, ImGuiCol_Text );
    const ImVec4 secondaryTextColor = SI::UI::styleColor( cAboutDialogStyle, ImGuiCol_TextDisabled );
    const ImVec4 linksColor = SI::UI::styleColor( cAboutDialogStyle, "LinkColor" );

    const auto& style = ImGui::GetStyle();
    auto& viewerRef = Viewer::instanceRef();
    auto menuWidth = 600.0f * menuScaling;
    auto menuHeight = 552.0f * menuScaling;
    ImVec2 windowSize( menuWidth, menuHeight );
    auto origin = ImVec2(
        ( viewerRef.framebufferSize.x - windowSize.x ) / 2.f, ( viewerRef.framebufferSize.y - windowSize.y ) / 2.f );
    ImGui::SetNextWindowPos( origin, ImGuiCond_Appearing );
    ImGui::SetNextWindowSize( windowSize, ImGuiCond_Appearing );
    ImGui::SetNextWindowSizeConstraints( windowSize, ImVec2( windowSize.x, -1 ) );

    auto flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar;

    constexpr char popUpID[] = "About Window##popupid";

    if ( !inited_ )
    {
        if ( !ImGui::IsPopupOpen( popUpID ) )
        {
            ImGui::OpenPopup( popUpID );
            inited_ = true;
        }
    }
    else
    {
        if ( !ImGui::IsPopupOpen( popUpID ) )
        {
            dialogIsOpen_ = false;
            inited_ = false;
            return;
        }
    }

    const float cAboutWindowPadding = 16.0f * menuScaling;
    ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, { cAboutWindowPadding, cModalWindowPaddingY * menuScaling } );
    ImGui::BeginModalNoAnimation( popUpID, &dialogIsOpen_, flags );

    ImGui::PushStyleColor( ImGuiCol_Text, textColor );
    MR_FINALLY
    {
        ImGui::PopStyleColor();
    };

    UI::TestEngine::pushTree( "About" );
    MR_FINALLY
    {
        UI::TestEngine::popTree();
    };

    ImGui::Indent( cDefaultItemSpacing * menuScaling );

    auto headlineFont = RibbonFontManager::getFontByTypeStatic( RibbonFontManager::FontType::Headline );
    if ( headlineFont )
    {
        ImGui::PushFont( headlineFont, headlineFont->LegacySize * 0.75f );
    }

    ImGui::Text( "%s %s", Application::name().c_str(), Application::version().c_str() );

    if ( headlineFont )
    {
        ImGui::PopFont();
    }

    sameLineFromRight( 24.0f * menuScaling );
    ImGui::SetCursorPosY( style.WindowPadding.y - 4.0f * menuScaling );
    if ( ImGui::ModalExitButton() )
    {
        ImGui::PopStyleVar();
        ImGui::EndPopup();
        dialogIsOpen_ = false;
        return;
    }

    ImGui::PopStyleVar();
    ImGui::PushStyleVar( ImGuiStyleVar_IndentSpacing, cDefaultItemSpacing * menuScaling );
    ImGui::PushStyleVar(
        ImGuiStyleVar_WindowPadding, { cDefaultWindowPaddingX * menuScaling, cDefaultWindowPaddingY * menuScaling } );

    const ImVec4 secondaryBackgroundColor = MR::Color( 244, 249, 238, 255 );
    drawUserInformationBlock( menuScaling, secondaryBackgroundColor );

    auto bigSemiBoldFont = RibbonFontManager::getFontByTypeStatic( RibbonFontManager::FontType::BigSemiBold );

    ImGui::SetCursorPosY( ImGui::GetCursorPosY() + 2 * cDefaultItemSpacing * menuScaling );

    { // MeshLib block
        if ( bigSemiBoldFont )
            ImGui::PushFont( bigSemiBoldFont, 0.f /*keep current size*/ );

        const std::string meshLibPoweredText = s_tr( "Powered by MeshLib" );
        const std::string meshlibLink = "https://meshlib.io";
        ImGui::Text( "%s", meshLibPoweredText.c_str() );

        if ( bigSemiBoldFont )
            ImGui::PopFont();

        const auto meshLibLinkSize = ImGui::CalcTextSize( meshlibLink.c_str() );
        sameLineFromRight( meshLibLinkSize.x );

        if ( ImGui::Link( meshlibLink.c_str(), ImGui::GetColorU32( linksColor ) ) )
            OpenLink( meshlibLink );
    }

    const float textPosY = ImGui::GetCursorPosY() + cDefaultItemSpacing * menuScaling;
    ImGui::SetCursorPosY( textPosY );

    ImGui::TextColored( secondaryTextColor, "%s", _tr( "SmileInspector, SmileInspector logo etc." ) );
    ImGui::TextColored( secondaryTextColor, "%s", _tr( "are trademarks of AMV Consulting" ) );

    const std::string smileInspectorLink = "https://smileinspector.io";
    const auto smileInspectorLinkSize = ImGui::CalcTextSize( smileInspectorLink.c_str() );

    const std::string mailToLink = "support@smileinspector.io";
    const auto mailToLinkSize = ImGui::CalcTextSize( mailToLink.c_str() );

    sameLineFromRight( smileInspectorLinkSize.x );
    ImGui::SetCursorPosY( textPosY );
    if ( ImGui::Link( smileInspectorLink.c_str(), ImGui::GetColorU32( linksColor ) ) )
        OpenLink( smileInspectorLink );

    ImGui::SetCursorPosX( 0.0f );
    ImGui::SameLine( ImGui::GetContentRegionAvail().x - mailToLinkSize.x );
    if ( ImGui::Link( mailToLink.c_str(), ImGui::GetColorU32( linksColor ) ) )
        OpenLink( "mailto:" + mailToLink );

    auto savedYPos = ImGui::GetCursorPosY();
    ImGui::SetCursorPosY( savedYPos + cDefaultItemSpacing * menuScaling );

    if ( bigSemiBoldFont )
        ImGui::PushFont( bigSemiBoldFont, 0.f /*keep current size*/ );
    ImGui::Text( "%s", _tr( "Credits" ) );
    if ( bigSemiBoldFont )
        ImGui::PopFont();

    const float systemInfoBtnWidth = 160.0f * menuScaling;
    const float logsBtnWidth = 160.0f * menuScaling;
    const std::string licenseCaption = s_tr( "License" );
    const float extraDummySpaceAfterLicense = 10.f * menuScaling;
    ImVec2 licenseLinkSize = ImGui::CalcTextSize( licenseCaption.c_str() );

    // 3 - is number of spaces between 4 items(including dummy)
    sameLineFromRight(
        licenseLinkSize.x + extraDummySpaceAfterLicense + systemInfoBtnWidth + logsBtnWidth + 3 * style.ItemSpacing.x );
    ImGui::SetCursorPosY( ImGui::GetCursorPosY() + 2 * menuScaling ); // compensate font size
    if ( ImGui::Link( licenseCaption.c_str(), ImGui::GetColorU32( linksColor ) ) )
    {
        OpenLink( "https://smileinspector.io/license/" );
    }
    ImGui::SameLine();
    ImGui::Dummy( { extraDummySpaceAfterLicense, 0 } );

    ImGui::SameLine();
    ImGui::SetCursorPosY( ImGui::GetCursorPosY() - style.FramePadding.y );
    if ( SI::UI::button( SI::UI::ButtonType::Main, _tr( "System Information" ), { systemInfoBtnWidth, 0 } ) )
    {
        ImGui::OpenPopup( "System Info" );
    }

#ifndef __EMSCRIPTEN__
    ImGui::SameLine();
    ImGui::SetCursorPosY( ImGui::GetCursorPosY() - style.FramePadding.y );
    const std::string openLogsButtonCaption =
#ifdef __EMSCRIPTEN__
        s_tr( "Download Log File" );
#else
        s_tr( "Open Logs" );
#endif

    if ( SI::UI::button( SI::UI::ButtonType::Main, openLogsButtonCaption.c_str(), { logsBtnWidth, 0 } ) )
    {
#if 0
        // __EMSCRIPTEN__
        const std::filesystem::path logPath = Logger::instance().getLogFileName();

        const auto saveAs = [logPath]( const std::filesystem::path& path )
        {
            if ( path.empty() )
                return;

            std::filesystem::copy_file( logPath, path, std::filesystem::copy_options::overwrite_existing );
        };
        MR::FileParameters params;
        params.fileName = logPath.filename().string();
        params.filters.push_back( { s_tr( "Log File" ), "*.log" } );
        MR::saveFileDialogAsync( saveAs, params );
#else
        // Makes sense to open both folder and file.
        OpenDocument( Logger::instance().getLogFileName().parent_path() );
        OpenDocument( Logger::instance().getLogFileName() );
#endif
    }
#endif

    ImGui::SetCursorPosY( ImGui::GetCursorPosY() + 2 * menuScaling ); // some air

    if ( !thirdpartyInfo_.empty() )
    {
        ImGui::PushStyleColor(
            ImGuiCol_ChildBg,
            ColorTheme::getRibbonColor( ColorTheme::RibbonColorsType::ThirdpartyBackground ).getUInt32() );
        ImGui::PushStyleColor( ImGuiCol_Text, textColor );

        ImGuiWindowFlags window_flags = ImGuiWindowFlags_HorizontalScrollbar;
        const float childWidth = ImGui::GetContentRegionAvail().x;
        ImVec2 alignment = ImVec2( ( childWidth - 100 * menuScaling ) / 2.0f, 70.0f * menuScaling );

        ImGui::BeginChild( "ChildL", ImVec2( childWidth, 294 * menuScaling ), true, window_flags );
        ImGui::Columns( 2, "thirdparty", false );
        auto pivot = thirdpartyInfo_.size() / 2;
        for ( int i = 0; i < thirdpartyInfo_.size(); ++i )
        {
            if ( i == pivot )
                ImGui::NextColumn();

            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + cDefaultItemSpacing * menuScaling );
            createLibDescription(
                alignment, thirdpartyInfo_[i][0], thirdpartyInfo_[i][1], thirdpartyInfo_[i][2], menuScaling, textColor,
                secondaryTextColor );
        }
        ImGui::Columns( 1 );
        ImGui::EndChild();

        ImGui::PopStyleColor( 2 );
    }

    showSystemInfo();

    ImGui::PopStyleVar( 2 );
    ImGui::EndPopup();
}

bool AboutPlugin::onSmilePluginEnable_()
{
    inited_ = false;
    return true;
}

MR_REGISTER_RIBBON_ITEM( AboutPlugin )
