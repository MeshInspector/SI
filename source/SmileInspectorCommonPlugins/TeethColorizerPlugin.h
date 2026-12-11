#pragma once

#include "SmileBasePlugin.h"

// A plugin that manages teeth coloring according to their movement
// from the initial to the final stage and
// corresponding coloring of cells in offset table
class TeethColorizerPlugin : public SmileBasePlugin
{
public:
    TeethColorizerPlugin();
    virtual ~TeethColorizerPlugin();

    COREPLUGINS_API static TeethColorizerPlugin* instance();
    COREPLUGINS_API void colorizeTeeth();
    COREPLUGINS_API void updateOffsetTableColoring();
    COREPLUGINS_API void resetTeethColoring();
    COREPLUGINS_API void calculateTeethColorMap();
    COREPLUGINS_API void setActiveJaw( const JawType activeJawType );
    COREPLUGINS_API void setJawSwitcherNeeded( bool jawSwitcherNeeded );
private:
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual bool blocking() const override { return false; }
    virtual ActiveJaw::Usage jawUsage_() const override { return ActiveJaw::Usage::Both; }

    virtual void drawDialog( ImGuiContext* ctx ) override;
    virtual void drawDialogContent_( ImGuiContext* ) override;
    virtual std::string disableReason_() const override;
    // Under VIEWER_ONLY the dialog is drawn as a chromeless popup positioned
    // next to the Movement Colors button in the Doctor Viewer analysis panel;
    // this override supplies a no-title-bar BaseDialogStyle subclass.
    virtual void createDialogStyle_() override;
    virtual void connectDataOnEnable_() override;
    virtual void disconnectDataOnDisable_() override;
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    void drawJawButtons_( const float heightUnscaled );
    // The colors anew from the guides as they are
    void recolor_();

    void initDataFromConfig_();

    JawType activeJawType_ = JawType::Upper;
    bool ownJawSwitcherNeeded_ = true;

    std::map<float, MR::Color> predefinedColorsMap_;
    std::unordered_map<ToothID, MR::Color> teethColorMap_;

    enum class TeethColoringType
    {
        PredefinedColors,
        InterpolateColors,
        InterpolateAlpha
    } coloringType_ = TeethColoringType::PredefinedColors;

    int finalRed_{ 0 }, finalGreen_{ 0 }, finalBlue_{ 0 };
    float alpha_ = 0.f;

    boost::signals2::scoped_connection dataConnection_;
};
