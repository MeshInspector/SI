#pragma once

#ifdef _WIN32
#include <windows.h>
#endif

#include "SmileInspectorCommonPlugins/ShortcutManager.h"
#include "SmileInspectorCommonPlugins/ShortcutsUtils.h"

#include "SmileInspectorBasicUtils/PlatformUI.h"
#include "SmileInspectorBasicUtils/ViewerSetupBase.h"

#include "MRViewer/ImGuiMenu.h"
#include "MRViewer/MRRibbonFontManager.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRViewerSettingsManager.h"

class BottomPanelController;

namespace MR
{
class RibbonButtonDrawer;
struct DrawButtonParams;
} // namespace MR

namespace SmileInspectorApp
{
class ShowStatisticPlugin;

class RibbonMenu : virtual public MR::RibbonMenu
{
    void init( MR::Viewer* _viewer ) override;
    void disconnect() override;
    void fixViewportsSize_( int width, int height ) override;
public:
    void updateViewportSize();
protected:
    void setupShortcuts_() override;
    void readMenuItemsStructure_() override;
    bool drawCollapsingHeader_( const char* label, ImGuiTreeNodeFlags flags = 0 ) override;
    void drawRibbonSceneList_() override;
    void drawRibbonViewportsLabels_() override;
    void pushNotification( const MR::RibbonNotification& notification ) override;
    void drawShortcutsWindow_() override;
    void addSIRibbonItemShortcut_( const std::string& itemName, const ShortcutConfig& shortcut );
    void postRescale_( float x, float y ) override;
    virtual void drawAdditionalWindows() override;
    // A ribbon expander is drawn by us, in front of the group it heads: MeshLib has no narrow full-height
    // button shape, and giving the toggle a group of its own would put a table border around it.
    virtual void drawItemsGroup_(
        const std::string& tabName, const std::string& groupName, DrawGroupConfig config ) override;
    virtual float drawHeaderHelpers_( float requiredTabSize ) override;
    virtual void drawSearchButton_() override;
    virtual void drawHeaderQuickAccess_() override;

    // Header button of ribbon item: our svg, tooltip and action of item
    void drawHeaderItemButton_( const MR::MenuItemInfo& info, const char* icon );
    void drawSignOutButton_();
    void drawAboutButton_();
    void drawShortcutsButton_();
    void drawCaseInfoButton_();
    void drawResetGuiButton_();
    void drawHelpButton_();
    void drawBillingWidget_();

    virtual void drawHelpButton_( const std::string& url ) override;

    void toggleInfoDialog();
    void preDrawHandler_();
    void fixImGuiStyle_();
    bool itemPressed_(
        const std::shared_ptr<MR::RibbonMenuItem>& item, const std::string& requirementsHint = {} ) override;
    std::unique_ptr<BottomPanelController> bottomPanelController_;
    std::unique_ptr<PlatformUI::ClipboardProvider> clipboard_;
    boost::signals2::scoped_connection themeChangedEventHandler_;
    boost::signals2::scoped_connection configChangedEventHandler_;
    boost::signals2::scoped_connection connectionPreDraw_;
    friend class ShowStatisticPlugin;
    std::shared_ptr<Shortcuts::ShortcutManager> shortcutManager_; // overloaded original MR data
};

class ViewerSetup : public AppUtils::ViewerSetupBase
{
public:
    // @p drawsStart false - a console run, with the window hidden: the look of the account is not fetched
    ViewerSetup(
        const std::string& appVersion, const std::string& codeBase /*git commit or something similar*/, int argc,
        char** argv, const bool drawsStart = true );

    virtual ~ViewerSetup() = default;
    virtual void setupBasePlugins( MR::Viewer* /*viewer*/ ) const override;
    virtual void setupSettingsManager(
        MR::Viewer* viewer, const std::string& appName, bool reset = false ) const override;
    virtual void setupConfiguration( MR::Viewer* /*viewer*/ ) const override;

    virtual void setupExtendedLibraries() const override;
private:
    const std::string appVersion_;
    const std::string codeBase_;
    const bool drawsStart_ = true;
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
    static void setDepthPeelPassesFromConfig_( MR::Viewer& viewer );
    MR::RibbonFontManager fontManager_;
    boost::signals2::scoped_connection configChangedEventHandler_;
};
} // namespace SmileInspectorApp
