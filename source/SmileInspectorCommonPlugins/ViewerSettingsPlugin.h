#pragma once
#include "exports.h"

#include "GingivaBaseEditor.h"

#include "DataModel/TeethTransforms.h"

#include "MRCommonPlugins/exports.h"

#include "MRMesh/MRVector4.h"
#include "MRViewer/MRMruFormatParameters.h"
#include "MRViewer/MRShadowsGL.h"
#include "MRViewer/MRSpaceMouseParameters.h"
// Zag Taishev: Copy from MRViewer/MRViewerSettingsPlugin.h
#include "MRViewer/MRStatePlugin.h"
#include "MRViewer/MRTouchpadParameters.h"

class ViewerSettingsPlugin : public MR::StatePlugin
{
public:
    enum class TabType
    {
        Quick,
        Application,
        Control,
        Viewport,
        MeasurementUnits,
        Features,
        ClinicalParameters,
        FakeGingivaParameters,
        IPContacts,
        Count
    };

    ViewerSettingsPlugin();

    virtual void drawDialog( ImGuiContext* ctx ) override;

    virtual bool blocking() const override { return false; }

    // call this function if you save/delete color theme, or change current theme outside of this plugin
    COREPLUGINS_API void updateThemes();

    // basic class of external settings
    class ExternalSettings
    {
    public:
        virtual ~ExternalSettings() {}
        // returns the name of the setting, which is a unique value
        virtual const std::string& getName() const = 0;
        // the function of drawing the configuration UI
        virtual void draw() = 0;
        // restore the settings to their default values
        virtual void reset() {}
        // if not overriden this setting will be drawn in tools block
        virtual const char* separatorName() const { return "Tools"; }
    };

    /// add external settings with UI combo box
    void addComboSettings( const TabType tab, std::shared_ptr<ExternalSettings> settings );

    /// delete external settings with UI combo box
    void delComboSettings( const TabType tab, const ExternalSettings* settings );

    /// adds tab after those of Clinical, its name is msgid of caption; no call, no tab
    COREPLUGINS_API void addClinicalTab( const std::shared_ptr<ExternalSettings>& settings );

    /// returns instance of this plugin if it is registered
    /// nullptr otherwise
    COREPLUGINS_API static ViewerSettingsPlugin* instance();

    /// changes active tab
    void setActiveTab( TabType tab );

    COREPLUGINS_API void readUserRestrictionsPresets();
private:
    virtual bool onEnable_() override;
    virtual bool onDisable_() override;

    void drawTab_( float menuWidth, float menuScaling );

    void drawQuickTab_( float menuWidth, float menuScaling );
    void drawApplicationTab_( float menuWidth, float menuScaling );
    void drawControlTab_( float menuWidth, float menuScaling );
    void drawViewportTab_( float menuWidth, float menuScaling );
    void drawMeasurementUnitsTab_( float menuScaling );
    void drawFeaturesTab_();
#ifndef __EMSCRIPTEN__
    // Checkbox of LCS, then in one row combo of its presets and Custom, host and port of chosen one - editable for
    // Custom - and Reconnect; below, state of connection and button of @p panelItem, if any
    void drawLCSSource_( MR::RibbonMenuItem* const panelItem );
#endif
    void drawToothNumberingCombo_( float menuScaling );
    // Axes compass on tooth stands along and table of movements reads in, and where they start
    void drawToothAxesCombos_( float menuScaling );
    void drawClinicalParametersTab_( const float menuWidth, const float menuScaling );
    void drawCollisionResolveControls_( const float menuScaling );

    void drawStageRestrictionsControls_( const float menuWidth, const float menuScaling );
    void drawTreatmentRestrictionsControls_( const float menuWidth, const float menuScaling );

    void drawToothChartWithUnassignedTeeth_(
        std::vector<DataModel::TeethStageRestriction>& teethStageRestrictions, const std::string& presetName,
        const std::function<void()>& onClicked, const float menuWidth, const float menuScaling,
        const std::string& postfix );

    void drawToothChart_(
        DataModel::TeethStageRestriction& teethStageRestriction,
        std::vector<DataModel::TeethStageRestriction>& teethStageRestrictions,
        DataModel::TreatmentPlanStrategy& treatmentPlanStrategy, const std::string& presetName,
        const int teethGroupsCounter, const std::function<void()>& onClicked, const float menuWidth,
        const float menuScaling, const std::string& postfix );
    void drawParameterControls_(
        DataModel::ClinicalRestriction& toothRestrictions, const std::string& presetName, const int teethGroupsCounter,
        const std::function<void()>& onValueChanged, const float menuScaling, const std::string& postfix,
        const bool isStageRestrictions );

    void loadStageRestrictionsPresets_();
    void loadTreatmentRestrictionsPresets_();

    void saveStageRestrictionsPresets_();
    void saveTreatmentRestrictionsPresets_();

    void saveStageRestrictionsToUserConfig_();
    void saveTreatmentRestrictionsToUserConfig_();

    void drawGingivaSettingsTab_( float menuWidth, float menuScaling );
    void drawGingivaMainTab_();
    void drawGingivaDeformationTab_();
    void drawGingivaPostProcessingTab_();
    // Which gingiva model the patient and the doctor viewer's previews keep; lasts until the application closes.
    void drawGingivaViewersTab_();
    // The real gingiva's cleanup, a tab only while its deform plugin runs.
    // How the IP contacts are shown, kept for the user: ViewerSettingsIPContactsTab.cpp
    void drawIPContactsTab_( float menuScaling );
    // Which gingiva each jaw shows and the real one's deformer; hidden unless allowed by config or developer mode.
    void drawGingivaModelControls_();
    void removeTeethRangeFromPreset_(
        std::map<std::string, std::vector<DataModel::TeethStageRestriction>>& restrictions,
        const std::string& presetName, const int teethGroupsCounter );

    void setStageRestrictionsDefaultPreset_( const std::string& presetName );
    std::string readStageRestrictionsDefaultPreset();

    void setTreatmentRestrictionsDefaultPreset_( const std::string& presetName );
    std::string readTreatmentRestrictionsDefaultPreset();

    void addNewTeethGroupToStageRestrictions_( const std::string presetName );
    void addNewStageRestrictionsPreset_();
    void resetStageRestrictionsToDefault_();

    void addNewTeethGroupToTreatmentRestrictions_( const std::string presetName );
    void addNewTreatmentRestrictionsPreset_();
    void resetTreatmentRestrictionsToDefault_();

    void drawLanguageSelector_( float menuScaling );
    void drawThemeSelector_( float menuScaling );
    void drawResetDialog_( bool activated, float menuScaling );
    void drawShadingModeCombo_( bool inGroup, float menuScaling, float toolWidth );
    void drawProjectionModeSelector_( float menuScaling, float toolWidth );
    void drawUpDirectionSelector_();
    void drawBackgroundButton_( bool allViewports );
    void drawRenderOptions_( float menuScaling );
    void drawShadowsOptions_( float menuWidth, float menuScaling );
    void drawMouseSceneControlsSettings_( float menuWidth, float menuScaling );
    void drawSpaceMouseSettings_( float menuWidth );
    void drawTouchpadSettings_();

    void drawMruInnerFormats_( float menuWidth );

    void drawGlobalSettings_( float buttonWidth, float menuScaling );
    void drawCustomSettings_( const std::string& separatorName, bool needSeparator );
    void drawSeparator_( const std::string& separatorName );

    void updateDialog_();
    void resetSettings_();

    int storedSamples_{ 0 };
    int maxSamples_{ 0 };
    bool gpuOverridesMSAA_{ false };
    float tempUserScaling_{ 1.0f };

    MR::Vector4f backgroundColor_;

    int selectedUserPreset_{ 0 };
    std::vector<std::string> userThemesPresets_;

#ifndef __EMSCRIPTEN__
    // Fields of LCS address: follow current LCS until user types custom one, which Reconnect takes
    std::string lcsHost_;
    std::string lcsPort_;
    bool lcsDraft_ = false;
    int lcsLastFrame_ = -1; // frame LCS section was drawn last: gap means it is shown again
#endif

    std::unique_ptr<MR::ShadowsGL> shadowGl_;

    MR::SpaceMouse::Parameters spaceMouseParams_;
#if defined( _WIN32 ) || defined( __APPLE__ )
    bool activeMouseScrollZoom_{ false };
#endif

    MR::TouchpadParameters touchpadParameters_;

    bool allowChangeToolbar_ = false;

    TabType activeTab_ = TabType::Quick;
    TabType orderedTab_ = TabType::Count; // invalid

    std::array<std::vector<std::shared_ptr<ExternalSettings>>, size_t( TabType::Count )> comboSettings_;
    std::vector<std::shared_ptr<ExternalSettings>> clinicalTabs_;

    MR::MruFormatParameters mruFormatParameters_;

    std::string newStageRestrictionPresetName_ = "New Preset";
    std::string newTreatmentRestrictionPresetName_ = "New Preset";

    // original restrictions from general config before overriding it with version from user config
    std::map<std::string, std::vector<DataModel::TeethStageRestriction>> teethStageRestrictionsBackup_;
    std::map<std::string, std::vector<DataModel::TeethStageRestriction>> teethTreatmentRestrictionsBackup_;
    std::string defaultStageRestrictionsPresetBackup_;
    std::string defaultTreatmentRestrictionsPresetBackup_;

    GingivaBaseEditor gingivaBaseEditor_;
};

namespace ViewerSettings
{

COREPLUGINS_API bool isEMRSControlsVisible();

// Applies the tooth numbering notation saved in the user config over the general config default
COREPLUGINS_API void applyStoredToothIdFormat();

// Drops the user's notation choice and goes back to the general config default
COREPLUGINS_API void resetStoredToothIdFormat();

// Applies the axes of a tooth saved in the user config over the general config default
COREPLUGINS_API void applyStoredToothAxes();

// Drops the user's choice of them and goes back to the general config default
COREPLUGINS_API void resetStoredToothAxes();

COREPLUGINS_API void setToothAxesOrigin( const TeethTransforms::ToothMovementBasisOrigin origin );

} // namespace ViewerSettings
