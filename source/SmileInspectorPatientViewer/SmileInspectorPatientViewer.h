#pragma once

#ifdef _WIN32
#include <windows.h>
#endif

#include "SmileInspectorBasicUtils/ViewerSetupBase.h"

#include "MRViewer/MRViewerSettingsManager.h"
#include "MRViewer/MRRibbonFontManager.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/ImGuiMenu.h"

#ifndef EMSCRIPTEN
#include "SmileInspectorCommonPlugins/ShortcutManager.h"
#include "SmileInspectorCommonPlugins/ShortcutsUtils.h"
class BottomPanelController;
#endif

namespace MR
{
class RibbonButtonDrawer;
struct DrawButtonParams;
} // namespace MR

namespace SmileInspectorViewer
{
class RibbonMenu : virtual public MR::RibbonMenu
{
public:
    void updateViewportSize();
    virtual void drawAdditionalWindows() override;
private:
    virtual void init( MR::Viewer* _viewer ) override;
    virtual void fixViewportsSize_( int width, int height ) override;
protected:
    virtual void readMenuItemsStructure_() override {}
    virtual bool drawCollapsingHeader_( const char*, ImGuiTreeNodeFlags flags = 0 ) override;
    virtual void drawRibbonViewportsLabels_() override {}
    virtual void pushNotification( const MR::RibbonNotification& ) override {}
    virtual void setupShortcuts_() override;
    virtual void drawShortcutsWindow_() override;
#ifndef EMSCRIPTEN
    void addSIRibbonItemShortcut_( const std::string& itemName, const ShortcutConfig& shortcut );
#endif
    virtual void postRescale_( float x, float y ) override;

    void drawRibbonWithExtras_();

    void fixImGuiStyle_();
    virtual bool itemPressed_(
        const std::shared_ptr<MR::RibbonMenuItem>& item, const std::string& requirementsHint = {} ) override;
#ifndef EMSCRIPTEN
    std::unique_ptr<BottomPanelController> bottomPanelController_;
    std::shared_ptr<Shortcuts::ShortcutManager> shortcutManager_; // overloaded original MR data
#endif
    boost::signals2::scoped_connection themeChangedEventHandler_;
};

class ViewerSetup : public AppUtils::ViewerSetupBase
{
public:
    ViewerSetup(
        const std::string& appVersion, const std::string& codeBase /*git commit or something similar*/, int argc,
        char** argv );

    virtual ~ViewerSetup() = default;
    virtual void setupBasePlugins( MR::Viewer* /*viewer*/ ) const override;
    virtual void setupSettingsManager(
        MR::Viewer* viewer, const std::string& appName, bool reset = false ) const override;
    virtual void setupConfiguration( MR::Viewer* /*viewer*/ ) const override;

    virtual void setupExtendedLibraries() const override;
private:
    const std::string appVersion_;
    const std::string codeBase_;
};

class ViewerSettingsManager : virtual public MR::ViewerSettingsManager
{
public:
    ViewerSettingsManager() : MR::ViewerSettingsManager() {}
    virtual void loadSettings( MR::Viewer& viewer ) override;
    virtual void saveSettings( const MR::Viewer& viewer ) override;
    virtual void resetSettings( MR::Viewer& viewer ) override;
private:
    void setupTheme_();
    MR::RibbonFontManager fontManager_;
};
} // namespace SmileInspectorViewer
