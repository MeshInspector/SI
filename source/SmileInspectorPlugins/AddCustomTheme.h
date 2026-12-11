#pragma once
#include "MRMesh/MRVector4.h"
#include "MRViewer/MRColorTheme.h"
#include "MRViewer/MRStatePlugin.h"

// Zag Taishev: Copy from MRCommonPlugins/ViewerButtons/MRAddCustomTheme.h

class AddCustomThemePlugin : public MR::StatePlugin
{
public:
    AddCustomThemePlugin();

    virtual void drawDialog( ImGuiContext* ) override;

    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override;
private:
    virtual bool onEnable_() override;
    virtual bool onDisable_() override;

    void updateThemeNames_();

    Json::Value makeJson_();

    void update_();
    std::string save_();

    bool applyToNewObjectsOnly_{ true };
    std::vector<MR::Vector4f> sceneColors_;
    std::vector<MR::Vector4f> ribbonColors_;
    std::vector<MR::Vector4f> viewportColors_;
    // whole color theme preset
    int selectedUserPreset_{ 0 };
    std::vector<std::string> userThemesPresets_;
    // ImGui preset
    MR::ColorTheme::Preset preset_;
    std::string themeName_;
};
