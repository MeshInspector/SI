#include "ProductDescriptionLabel.h"

#include "DeveloperModePlugin.h"
#include "Gui2D.h"
#include "UIStyleGuards.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/WebServices/LCSCommunication.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"
#include "DataModelUtils/WebServices/WebSettings.h"

#include "Utils/SystemUtils.h"

#include "MRMesh/MRConfig.h"
#include "MRViewer/ImGuiMenu.h"
#include "MRViewer/MRRibbonFontManager.h"

namespace
{

struct ProductDescriptionLabelParameters
{
    MR::Vector2f position = { 0, 25.0f };
    bool show = true;
    bool preferShowFilenameInsteadOfCaseId = false;
    MR::Color color;
    float transparency = 30.f;
    MLHELPERS_REFLECTED( (position) (show) (preferShowFilenameInsteadOfCaseId)(color)(transparency))
};

const ProductDescriptionLabelParameters& sGetProductDescriptionLabelParameters()
{
    return MLHelpers::getConfig<ProductDescriptionLabelParameters, "technical.ProductDescriptionLabel">();
}

int sGetTopLeftViewportId( size_t viewportCount )
{
    if ( viewportCount == 4 || viewportCount == 6 )
        return 1;
    return 0;
}

std::string sGetCaseFileNameWithoutExtention()
{
    auto fn = DataModel::Case::instance().getCaseFileName();
    if ( fn.extension() == u8".zip" )
    {
        fn = fn.stem();
    }
    return MR::utf8string( fn );
}

std::string sGetCaseName( const ProductDescriptionLabelParameters& params )
{
    std::string caseName;
    if ( DataModel::isCaseOpened() )
    {
        const bool preferFileName = params.preferShowFilenameInsteadOfCaseId && !DataModel::isCaseOpenedFromCMS();
        if ( preferFileName )
        {
            caseName = sGetCaseFileNameWithoutExtention();
        }
        else
        {
            caseName = DataModel::Case::instance().getCaseName();
        }

        if ( caseName.empty() )
        {
            // SP:: try vice versa
            if ( !preferFileName )
            {
                caseName = sGetCaseFileNameWithoutExtention();
            }
            else
            {
                caseName = DataModel::Case::instance().getCaseName();
            }
        }
    }
    return caseName;
}

#ifndef __EMSCRIPTEN__
// Folder of local case; of case of server - copy LCS laid out last time it was asked, by button in header
std::string sGetCaseFolder()
{
    if ( !DataModel::isCaseOpened() )
        return {};
    const auto& theCase = DataModel::Case::instance();
    return PathUtils::pathToString(
        theCase.isFromCMS() ? WebServices::LCS::lastCaseFolder( theCase.getCloudCMSId() ) : theCase.getCasePath() );
}

// What LCS says of opened case of server
std::string sGetLcsCaseState()
{
    if ( !DataModel::isCaseOpened() || !DataModel::Case::instance().isFromCMS() )
        return {};
    return WebServices::LCS::caseSyncStateName(
        WebServices::LCS::caseSyncState( DataModel::Case::instance().getCloudCMSId() ) );
}
#endif

} // namespace

void drawProductDescriptionLabel()
{
    const auto& params = sGetProductDescriptionLabelParameters();
    if ( !params.show )
    {
        return;
    }

    const float menuScaling = MR::UI::scale();

    auto withStyle = HelpersUI::WithStyle( "ProductDescription" );

    ImGui::PushStyleColor( ImGuiCol_Text, params.color );
    auto bg = ImGui::GetStyleColorVec4( ImGuiCol_WindowBg );
    bg.w = params.transparency / 255.f;
    ImGui::PushStyleColor( ImGuiCol_WindowBg, bg );

    const auto& vp = MR::Viewer::instanceRef()
                         .viewport_list[sGetTopLeftViewportId( MR::Viewer::instanceRef().viewport_list.size() )];

    // [rect_allocator_ignore] to allow overlap
    const std::string windowName = "##ProductDescription" + std::to_string( vp.id.value() ) + "[rect_allocator_ignore]";

    const auto pos = MR::Viewer::instanceRef().viewportToScreen(
        MR::Vector3f(
            params.position.x * menuScaling, HelpersUI::Gui2D::getTopToolbarIndentY() + params.position.y * menuScaling,
            0.0f ),
        vp.id );

    const std::string productInfo = Application::productInfo();
    const std::string caseCloudId = DataModel::isCaseOpened() ? DataModel::Case::instance().getCloudCMSId() : "";
    const std::string caseName = sGetCaseName( params );
    const std::string caseType =
        DataModel::isCaseOpened() ? Utils::getStringByCaseType( DataModel::Case::instance().getCaseType() ) : "";
    const std::string setupName = DataModel::isCaseOpened() ? DataModel::getActiveJawPair()->getRevisionName() : "";
    const std::string email = WebServices::WebAuthorization::instance().getCredentials().userEmail;

    std::vector<std::pair<std::string, std::string>> descriptions = {
        { s_tr( "Version" ), productInfo }, { s_tr( "Case ID" ), caseCloudId }, { s_tr( "Username" ), email },
        { s_tr( "Case name" ), caseName },  { s_tr( "Case type" ), caseType },  { s_tr( "Setup name" ), setupName } };

    if ( WebServices::getEnvironment().name != "production" )
    {
        descriptions.push_back( { s_tr( "Environment" ), WebServices::getEnvironment().name } );
    }

    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        constexpr size_t maxCount = 20;
        const std::string comment =
            DataModel::isCaseOpened() ? DataModel::Case::instance().getComment().substr( 0, maxCount ) : "";
        descriptions.push_back( { "Comment", comment } );
#ifndef __EMSCRIPTEN__
        static const std::string executablePath = MR::utf8string( Utils::Platform::getExecutableFilePath() );
        descriptions.push_back( { "Executable", executablePath } );
        descriptions.push_back( { "LCS", WebServices::LCS::isLCSRunning() ? "running" : "not running" } );
        descriptions.push_back( { "LCS case", sGetLcsCaseState() } );
        descriptions.push_back( { "Case folder", sGetCaseFolder() } );
#endif
    }

    MR::ImGuiMV::SetNextWindowPosMainViewport( ImVec2( pos.x, pos.y ), ImGuiCond_Always );

    ImGui::Begin(
        windowName.c_str(), nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize |
            ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoBringToFrontOnFocus );
    // Under every other window, every frame: one made later with NoBringToFrontOnFocus, as the opacity
    // sliders of the visibility grid are, is put at the bottom and would end up beneath the label
    ImGui::BringWindowToDisplayBack( ImGui::GetCurrentWindow() );

    if ( ImGui::BeginTable( "#table_revisions", 2, ImGuiTableFlags_NoSavedSettings ) )
    {
        for ( const auto& [name, value] : descriptions )
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text( "%s", name.c_str() );
            ImGui::TableNextColumn();
            ImGui::Text( "%s", value.c_str() );
        }
        ImGui::EndTable();
    }

    ImGui::End();

    ImGui::PopStyleColor( 2 );
}
