#pragma once

#ifdef _WIN32
#include <windows.h>
#endif

#include "SmileInspectorCommonPlugins/ShortcutManager.h"
#include "SmileInspectorCommonPlugins/ShortcutsUtils.h"

#include "SmileInspectorBasicUtils/PlatformUI.h"
#include "SmileInspectorBasicUtils/ViewerSetupBase.h"

#include "DataModelUtils/CaseManagementOpenRequest.h"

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

namespace SmileInspectorViewer
{
class ShowStatisticPlugin;

class RibbonMenu : virtual public MR::RibbonMenu
{
public:
    void updateViewportSize();
private:
    virtual void init( MR::Viewer* _viewer ) override;
    virtual void fixViewportsSize_( int width, int height ) override;
protected:
    virtual void setupShortcuts_() override;
    virtual void readMenuItemsStructure_() override;
    virtual bool drawCollapsingHeader_( const char* label, ImGuiTreeNodeFlags flags = 0 ) override;
    virtual void drawRibbonViewportsLabels_() override;
    virtual void pushNotification( const MR::RibbonNotification& notification ) override;
    virtual void drawShortcutsWindow_() override;
    void addSIRibbonItemShortcut_( const std::string& itemName, const ShortcutConfig& shortcut );
    virtual void postRescale_( float x, float y ) override;
    virtual void drawAdditionalWindows() override;

    void toggleInfoDialog();
    void fixImGuiStyle_();
    virtual bool itemPressed_(
        const std::shared_ptr<MR::RibbonMenuItem>& item, const std::string& requirementsHint = {} ) override;
    std::unique_ptr<BottomPanelController> bottomPanelController_;
    std::unique_ptr<PlatformUI::ClipboardProvider> clipboard_;
    boost::signals2::scoped_connection themeChangedEventHandler_;
    boost::signals2::scoped_connection configChangedEventHandler_;
    friend class ShowStatisticPlugin;
    std::shared_ptr<Shortcuts::ShortcutManager> shortcutManager_; // overloaded original MR data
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
    // Read from argv here, handed to the store in setupSettingsManager: its listeners ask WebAuthorization, which reads
    // the saved token from the folder of the application - unknown until the settings manager names it
    const CaseManagement::OpenCaseRequest openCaseRequest_;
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
} // namespace SmileInspectorViewer
