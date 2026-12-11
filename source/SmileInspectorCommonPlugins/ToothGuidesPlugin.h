#pragma once

#include "SmileBasePlugin.h"

// A plugin that shows tooth guide as a tag with a number of stages
// needed for a tooth to move from initial to final position

struct ToothGuide
{
    std::shared_ptr<DataModel::Tooth> tooth;
    float stagesMetric = 0.f; // not integer by design
    std::string textStage;
    std::string textReason;
    bool operator<( const ToothGuide& other ) const { return stagesMetric < other.stagesMetric; }

    // the rounding rule can be changed
    int getStagesCount() const { return static_cast<int>( stagesMetric ) + 1; }
    bool isValidStagesMetric() const { return stagesMetric > 0.01f; } // considering some minor error
};

class ToothGuidesPlugin : public SmileListenerPlugin<MR::PreDrawListener>
{
    static ToothGuide makeToothGuide_(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const std::shared_ptr<DataModel::Tooth>& tooth );
public:
    ToothGuidesPlugin();
    virtual ~ToothGuidesPlugin();

    COREPLUGINS_API static ToothGuidesPlugin* instance();

    COREPLUGINS_API void calculateToothGuides( const DentalBitset& tids = {} );
    COREPLUGINS_API std::multiset<ToothGuide> getToothGuides() const;
    // Drops what is counted; guides once asked for are still recounted as teeth move
    COREPLUGINS_API void resetToothGuides();
    COREPLUGINS_API bool canShowToothGuides() const;

    // Unknown: both jaws
    COREPLUGINS_API void setActiveJaw( const JawType activeJawType );
private:
    bool onActiveJaw_( const ToothID tid ) const;

    // The tags stand over the scene while this tool is on: they used to be drawn by Final Position,
    // which meant a thing of its own dialog rather than a tool of the panel
    virtual void preDraw_() override;
    void drawToothGuideTags_();

    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual bool blocking() const override { return false; }

    // The tool itself is the tags over the scene; the table of the teeth behind them is for whoever
    // works on the guides, so the dialog opens in the developer mode alone
    virtual void drawDialog( ImGuiContext* ctx ) override;
    virtual void drawDialogContent_( ImGuiContext* ctx ) override;
    virtual std::string disableReason_() const override;
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    JawType activeJawType_ = JawType::Upper;

    std::multiset<ToothGuide> toothGuides_;
    // Someone asked for guides in this case, so they are recounted as teeth move; cleared guides keep it
    bool requested_ = false;
    // Pair guides are counted for, taken as case opens or active pair changes
    std::shared_ptr<DataModel::JawPair> jawPair_;

    boost::signals2::scoped_connection dataConnectionPersistent_;
};
