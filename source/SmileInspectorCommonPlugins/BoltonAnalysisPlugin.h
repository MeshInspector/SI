#pragma once
#include "exports.h"

#include "SmileBasePlugin.h"

struct BoltonAnalysisDialogStyle;
namespace MR
{
class PickPointManager;
}

struct TeethPanel;

class BoltonAnalysisPlugin
  : public SmileListenerPlugin<MR::MouseDownListener, MR::PreDrawListener, MR::PostDrawListener>
{
public:
    struct BoltonLandmark
    {
        MR::Vector3f point1;
        MR::Vector3f point2;

        // We need distance between projections to occlusal plane
        float flatWidth( const MR::Vector3f& occlusal ) const;
    };

    struct AnalysisEvaluation
    {
        AnalysisEvaluation() = default;
        AnalysisEvaluation( const AnalysisEvaluation& ) = default;
        AnalysisEvaluation( AnalysisEvaluation&& ) = default;
        AnalysisEvaluation& operator=( const AnalysisEvaluation& ) = default;
        float ratio = 0.f;
        float estimatedRatio = 0.f;

        float upperWidth = 0.f;
        float lowerWidth = 0.f;

        std::string discrepancyConclusion; // between jaws

        struct Excess
        {
            JawType jaw = JawType::Unknown;
            float value = 0.f;
        };

        bool excessTolerated = true;
        Excess excess;
    };

    BoltonAnalysisPlugin();
    virtual ~BoltonAnalysisPlugin() noexcept override;
    virtual bool blocking() const override { return false; }

    COREPLUGINS_API static BoltonAnalysisPlugin* instance();

    std::optional<AnalysisEvaluation> anteriorAnalys() const;
    std::optional<AnalysisEvaluation> overallAnalys() const;
private:
    virtual bool ignoresRectAllocator_() const override { return true; }
    virtual std::string disableReason_() const override;
    void drawDialogContent_( ImGuiContext* ) override;
    virtual void preDraw_() override;
    virtual void postDraw_() override;
    bool onMouseDown_( MR::MouseButton btn, int modifiers ) override;

    void createDialogStyle_() override;
    bool onSmilePluginEnable_() override;
    bool onSmilePluginDisable_() override;
    void visibilityOnEnable_() override;
    void connectDataOnEnable_() override;
    void viewportOnEnable_() override;
    void disconnectDataOnDisable_() override;

    virtual void visibilityOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    std::shared_ptr<BoltonAnalysisDialogStyle> style();

    void drawTeethRow_(
        const JawType jawType, const int stageIdx, const float chartWidth, const float chartHeight, const ImVec2& pos );

    void calculate_();

    std::map<ToothID, std::shared_ptr<BoltonLandmark>> boltonPoints_;
    std::map<ToothID, std::shared_ptr<BoltonLandmark>> detectBoltonPoints_() const;

    std::map<ToothID, std::shared_ptr<MR::PickPointManager>> pickPointManagers_;

    void drawLandmarkArrows_(
        const MR::Color& anteriorColor, const MR::Color& overallColor, const MR::Color& textColor,
        const MR::Color& textOutlineColor );

    // clinical
    float overallIdealRatio_ = 0.f;
    float anteriorsIdealRatio_ = 0.f;

    float overallIdealRatioTolerance_ = 0.f;
    float anteriorsIdealRatioTolerance_ = 0.f;

    std::shared_ptr<AnalysisEvaluation> anteriors_;
    std::shared_ptr<AnalysisEvaluation> overall_;

    std::atomic<bool> needUpdate_ = false;
    boost::signals2::scoped_connection dataConnection_;

    std::shared_ptr<TeethPanel> buttonsUpperPanel_;
    std::shared_ptr<TeethPanel> buttonsLowerPanel_;
};
