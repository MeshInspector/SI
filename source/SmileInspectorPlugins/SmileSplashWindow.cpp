#include "SmileSplashWindow.h"

#include "MRIOExtras/MRPng.h"
#include "MRMesh/MRSystemPath.h"
#include "MRViewer/imgui_fonts_droid_sans.h"
#include "MRViewer/MRImGuiImage.h"

#include <GLFW/glfw3.h>

struct SmileSplashWindowSettings
{
    bool enabled;
    std::filesystem::path backgroundPicture;
    // This window reads the png alone - it opens before anything can rasterize an svg - but the section
    // is read as a whole, so the vector the overlay of the preload draws is named here too
    std::filesystem::path backgroundVector;
    MLHELPERS_REFLECTED(
        ("Enabled", enabled)("BackgroundPicture", backgroundPicture)("BackgroundVector", backgroundVector))
};

const SmileSplashWindowSettings& getSmileSplashWindowSettings()
{
    return MLHelpers::getConfig<SmileSplashWindowSettings, "technical.SplashWindow">();
}

SmileSplashWindow::SmileSplashWindow() : MR::SplashWindow( "SmileInspector Splash" )
{}

SmileSplashWindow::~SmileSplashWindow() = default;

void SmileSplashWindow::setup_() const
{
    const auto& cfg = getSmileSplashWindowSettings();
    if ( !cfg.enabled )
    {
        return;
    }

    glfwWindowHint( GLFW_SAMPLES, 8 );
    glfwWindowHint( GLFW_TRANSPARENT_FRAMEBUFFER, true );
    glfwWindowHint( GLFW_DECORATED, false );
    glfwWindowHint( GLFW_CONTEXT_VERSION_MAJOR, 3 );
    glfwWindowHint( GLFW_CONTEXT_VERSION_MINOR, 3 );
}

void SmileSplashWindow::postInit_()
{
    const auto& cfg = getSmileSplashWindowSettings();
    if ( !cfg.enabled )
    {
        return;
    }

    const auto picturePath = MR::SystemPath::getResourcesDirectory() / cfg.backgroundPicture;
    auto imgRes = MR::ImageLoad::fromPng( picturePath );
    if ( !imgRes )
    {
        Logs::error( "SmileSplash: no splash image found at {}", PathUtils::pathToString( picturePath ) );
        assert( false );
        return;
    }

    splashImage_ = std::make_shared<MR::ImGuiImage>();
    splashImage_->update( { imgRes.value(), MR::FilterType::Linear } );
}

void SmileSplashWindow::positioning_( float )
{
    const auto& cfg = getSmileSplashWindowSettings();
    if ( !cfg.enabled )
    {
        return;
    }

    assert( splashImage_ );

    int workAreaX = 0, workAreaY = 0, workAreaW = 0, workAreaH = 0;
    glfwGetMonitorWorkarea( glfwGetPrimaryMonitor(), &workAreaX, &workAreaY, &workAreaW, &workAreaH );

    int width = std::min( int( 0.6f * float( workAreaW ) ), splashImage_->getImageWidth() );
    int height =
        int( float( width ) * float( splashImage_->getImageHeight() ) / float( splashImage_->getImageWidth() ) );

    glfwSetWindowSize( window_, width, height );

    int frameLeft = 0, frameTop = 0;
    glfwGetWindowFrameSize( window_, nullptr, &frameTop, nullptr, nullptr );
    glfwSetWindowPos(
        window_, workAreaX + ( workAreaW - width + frameLeft ) / 2, workAreaY + ( workAreaH - height + frameTop ) / 2 );
}

void SmileSplashWindow::reloadFont_( float hdpiScale, float )
{
    const auto& cfg = getSmileSplashWindowSettings();
    if ( !cfg.enabled )
    {
        return;
    }

    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();

    io.Fonts->AddFontFromMemoryCompressedTTF(
        droid_sans_compressed_data, droid_sans_compressed_size, 14.0f * hdpiScale );
}

bool SmileSplashWindow::frame_( float /*scaling*/ )
{
    const auto& cfg = getSmileSplashWindowSettings();
    if ( !cfg.enabled )
    {
        return false;
    }

    ImGui::SetNextWindowSize( ImGui::GetIO().DisplaySize );
    ImGui::SetNextWindowPos( ImVec2( 0, 0 ) );
    ImGui::Begin(
        "Splash window", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove );

    const ImVec2 available = ImGui::GetContentRegionAvail();
    ImGui::Image( *splashImage_, available );
    ImGui::End();

    return true;
}

void SmileSplashWindow::preDestruct_()
{
    splashImage_.reset();
}
