#include "AddCustomTheme.h"

#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/ViewerSettingsPlugin.h"

#include "DataModelUtils/i18n.h"

#include "MRMesh/MRDirectory.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRSceneColors.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRSerializer.h"
#include "MRPch/MRJson.h"
#include "MRPch/MRSpdlog.h"
#include "MRPch/MRSuppressWarning.h"
#include "MRViewer/MRModalDialog.h"
#include "MRViewer/MRRibbonButtonDrawer.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonFontManager.h"
#include "MRViewer/MRRibbonSchema.h"
#include "MRViewer/MRShowModal.h"
#include "MRViewer/MRViewerInstance.h"

#include <fstream>

namespace
{

constexpr int InvalidColorThemePreset = -1;

}

// Zag Taishev: Copy from MRCommonPlugins/ViewerButtons/MRAddCustomTheme.cpp

AddCustomThemePlugin::AddCustomThemePlugin() : MR::StatePlugin( "Add user theme" )
{}

void AddCustomThemePlugin::drawDialog( ImGuiContext* )
{
    auto menuWidth = 450.0f * MR::UI::scale();
    auto menuHeight = 600.0f * MR::UI::scale();

    if ( !ImGuiBeginWindow_( { .width = menuWidth, .height = menuHeight, .flags = 0 } ) )
        return;

    int selectedUserIdxBackup = selectedUserPreset_;
    ImGui::PushItemWidth( 220.0f * MR::UI::scale() );
    SI::UI::combo( _tr( "Ribbon theme preset" ), &selectedUserPreset_, userThemesPresets_ );
    if ( selectedUserPreset_ != selectedUserIdxBackup )
        update_();
    ImGui::Separator();

    ImGui::Text( "%s", _tr( "Scene colors:" ) );
    for ( int i = 0; i < sceneColors_.size(); ++i )
        ImGui::ColorEdit4( MR::SceneColors::getName( MR::SceneColors::Type( i ) ), &sceneColors_[i].x );
    ImGui::Separator();

    ImGui::Text( "%s", _tr( "UI colors:" ) );
    for ( int i = 0; i < ribbonColors_.size(); ++i )
        ImGui::ColorEdit4(
            MR::ColorTheme::getRibbonColorTypeName( MR::ColorTheme::RibbonColorsType( i ) ), &ribbonColors_[i].x );
    ImGui::Separator();

    ImGui::Text( "%s", _tr( "Viewport colors:" ) );
    for ( int i = 0; i < viewportColors_.size(); ++i )
    {
        std::string label = MR::ColorTheme::getViewportColorTypeName( MR::ColorTheme::ViewportColorsType( i ) ) +
            std::string( "##ViewportColors" );
        ImGui::ColorEdit4( label.c_str(), &viewportColors_[i].x );
    }
    ImGui::Separator();

    ImGui::Separator();
    ImGui::Text( "%s", _tr( "ImGui preset:" ) );
    SI::UI::radioButton( _tr( "Dark" ), (int*)&preset_, int( MR::ColorTheme::Preset::Dark ) );
    ImGui::SameLine();
    SI::UI::radioButton( _tr( "Light" ), (int*)&preset_, int( MR::ColorTheme::Preset::Light ) );

    ImGui::Separator();
    SI::UI::checkbox( _tr( "Apply to new objects only" ), &applyToNewObjectsOnly_ );
    ImGui::SetNextItemWidth( 150.0f * MR::UI::scale() );
    MR::UI::inputText( _tr( "Theme name" ), themeName_ );
    bool valid = !themeName_.empty() && !MR::hasProhibitedChars( themeName_ );
    constexpr char fileExistsId[] = "FileAlreadyExists";
    if ( MR::UI::button( _tr( "Apply & Save" ), valid, MR::Vector2f( -1, 0 ) ) )
    {
        std::error_code ec;
        auto saveDir = MR::ColorTheme::getUserThemesDirectory() / ( MR::asU8String( themeName_ ) + u8".json" );
        if ( std::filesystem::is_regular_file( saveDir, ec ) )
        {
            ImGui::OpenPopup( fileExistsId );
            MR::incrementForceRedrawFrames();
        }
        else
        {
            auto error = save_();
            if ( !error.empty() )
                MR::showError( error );
        }
    }
    if ( !valid )
    {
        MR::UI::setTooltipIfHovered(
            themeName_.empty() ? _tr( "Cannot save theme with empty name" )
                               : _tr( "Please do not use any of these symbols: \? * / \\ \" < >" ) );
    }

    MR::ModalDialog modalDialog(
        fileExistsId,
        {
            .headline = s_tr( "File already exists" ),
            .text = fmt::format( f_tr( "Theme with name {} already exists, override it?" ), themeName_ ),
        } );
    if ( modalDialog.beginPopup() )
    {
        const auto style = ImGui::GetStyle();
        ImGui::PushStyleVar(
            ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * MR::UI::scale() } );

        const float p = ImGui::GetStyle().ItemSpacing.x;
        const MR::Vector2f btnSize{ ( ImGui::GetContentRegionAvail().x - p ) / 2.f, 0 };

        if ( MR::UI::buttonCommonSize( _tr( "Save" ), btnSize, ImGuiKey_Enter ) )
        {
            auto error = save_();
            if ( error.empty() )
                ImGui::CloseCurrentPopup();
            else
                MR::showError( error );
        }
        ImGui::SameLine( 0, p );
        if ( MR::UI::buttonCommonSize( _tr( "Cancel" ), btnSize, ImGuiKey_Escape ) )
        {
            ImGui::CloseCurrentPopup();
        }

        ImGui::PopStyleVar();

        modalDialog.endPopup();
    }

    ImGui::PopItemWidth();
    ImGui::EndCustomStatePlugin();
}

std::string AddCustomThemePlugin::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    if ( !MR::ColorTheme::isInitialized() )
        return s_tr( "MR::Color theme is not initialized" );
    return "";
}

bool AddCustomThemePlugin::onEnable_()
{
    updateThemeNames_();
    themeName_ = "CustomTheme1";
    return true;
}

bool AddCustomThemePlugin::onDisable_()
{
    applyToNewObjectsOnly_ = true;
    sceneColors_.clear();
    ribbonColors_.clear();
    return true;
}

void AddCustomThemePlugin::updateThemeNames_()
{
    selectedUserPreset_ = InvalidColorThemePreset;
    userThemesPresets_.clear();
    userThemesPresets_.push_back( "Dark" );
    userThemesPresets_.push_back( "Light" );
    auto colorThemeType = MR::ColorTheme::getThemeType();
    auto colorThemeName = MR::ColorTheme::getThemeName();
    if ( colorThemeType == MR::ColorTheme::Type::Default )
    {
        if ( colorThemeName == MR::ColorTheme::getPresetName( MR::ColorTheme::Preset::Light ) )
            selectedUserPreset_ = static_cast<int>( MR::ColorTheme::Preset::Light );
        else
            selectedUserPreset_ = static_cast<int>( MR::ColorTheme::Preset::Dark );
    }

    auto userThemesDir = MR::ColorTheme::getUserThemesDirectory();
    int i = int( userThemesPresets_.size() );
    std::error_code ec;
    if ( std::filesystem::is_directory( userThemesDir, ec ) )
    {
        for ( const auto& entry : MR::Directory{ userThemesDir, ec } )
        {
            if ( entry.is_regular_file( ec ) )
            {
                auto ext = entry.path().extension().u8string();
                for ( auto& c : ext )
                    c = (char)tolower( c );

                if ( ext != u8".json" )
                    break;
                std::string themeName = MR::utf8string( entry.path().stem() );
                userThemesPresets_.push_back( themeName );
                if ( selectedUserPreset_ == InvalidColorThemePreset && themeName == MR::ColorTheme::getThemeName() )
                    selectedUserPreset_ = i;
                ++i;
            }
        }
    }

    // ours is registered as "SmileInspector Viewer settings"; "Viewer settings" is MeshLib's and never cast to it
    if ( auto settings = ViewerSettingsPlugin::instance(); settings && settings->isActive() )
        settings->updateThemes();
    update_();
}

Json::Value AddCustomThemePlugin::makeJson_()
{
    Json::Value root;

    for ( int i = 0; i < MR::SceneColors::Count; ++i )
        MR::serializeToJson(
            MR::Color( sceneColors_[i] ), root[MR::SceneColors::getName( MR::SceneColors::Type( i ) )] );

    auto& viewportColors = root["Viewport Colors"];
    for ( int i = 0; i < int( MR::ColorTheme::ViewportColorsType::Count ); ++i )
        MR::serializeToJson(
            MR::Color( viewportColors_[i] ),
            viewportColors[MR::ColorTheme::getViewportColorTypeName( MR::ColorTheme::ViewportColorsType( i ) )] );

    root["ImGuiPreset"] = MR::ColorTheme::getPresetName( preset_ );

    auto& ribbonColors = root["Ribbon Colors"];
    for ( int i = 0; i < int( MR::ColorTheme::RibbonColorsType::Count ); ++i )
        MR::serializeToJson(
            MR::Color( ribbonColors_[i] ),
            ribbonColors[MR::ColorTheme::getRibbonColorTypeName( MR::ColorTheme::RibbonColorsType( i ) )] );

    return root;
}

void AddCustomThemePlugin::update_()
{
    Json::Value backupTheme;
    MR::ColorTheme::serializeCurrentToJson( backupTheme );

    if ( selectedUserPreset_ == static_cast<int>( MR::ColorTheme::Preset::Dark ) )
        MR::ColorTheme::setupDefaultDark();
    else if ( selectedUserPreset_ == static_cast<int>( MR::ColorTheme::Preset::Light ) )
        MR::ColorTheme::setupDefaultLight();
    else
        MR::ColorTheme::setupUserTheme( userThemesPresets_[selectedUserPreset_] );

    sceneColors_.resize( MR::SceneColors::Count );
    for ( int i = 0; i < MR::SceneColors::Count; ++i )
        sceneColors_[i] = MR::Vector4f( MR::SceneColors::get( MR::SceneColors::Type( i ) ) );

    preset_ = MR::ColorTheme::getPreset();

    viewportColors_.resize( int( MR::ColorTheme::ViewportColorsType::Count ) );
    for ( int i = 0; i < int( MR::ColorTheme::ViewportColorsType::Count ); ++i )
        viewportColors_[i] =
            MR::Vector4f( MR::ColorTheme::getViewportColor( MR::ColorTheme::ViewportColorsType( i ) ) );

    ribbonColors_.resize( int( MR::ColorTheme::RibbonColorsType::Count ) );
    for ( int i = 0; i < int( MR::ColorTheme::RibbonColorsType::Count ); ++i )
        ribbonColors_[i] = MR::Vector4f( MR::ColorTheme::getRibbonColor( MR::ColorTheme::RibbonColorsType( i ) ) );

    MR::ColorTheme::setupFromJson( backupTheme, MR::ColorTheme::getThemeType() );
}

std::string AddCustomThemePlugin::save_()
{
    {
        std::error_code ec;
        auto saveDir = MR::ColorTheme::getUserThemesDirectory() / ( MR::asU8String( themeName_ ) + u8".json" );
        std::filesystem::create_directories( saveDir.parent_path(), ec );

        if ( !MR::serializeJsonValue( makeJson_(), saveDir ) )
        {
            spdlog::error( "MR::Color theme serialization failed: cannot write file {}", MR::utf8string( saveDir ) );
            return fmt::format( f_tr( "Cannot save theme with name: \"{}\"" ), themeName_ );
        }
    }

    MR::ColorTheme::setupUserTheme( themeName_ );
    if ( !applyToNewObjectsOnly_ )
    {
        auto visualObjs = getAllObjectsInTree<MR::VisualObject>( &MR::SceneRoot::get() );
        for ( auto obj : visualObjs )
            obj->resetColors();
    }
    updateThemeNames_();
    return {};
}

MR_REGISTER_RIBBON_ITEM( AddCustomThemePlugin )
