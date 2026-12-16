#pragma once

#include "AlveolarDiscrepancyCalculator.h"
#include "SmileBasePlugin.h"

struct IPRValuesPluginDialogStyle;

class IPRValuesPlugin : public SmileListenerPlugin<MR::PreDrawListener, MR::MouseClickListener>
{
public:
    IPRValuesPlugin();
    virtual ~IPRValuesPlugin();

    COREPLUGINS_API static IPRValuesPlugin* instance();
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual bool blocking() const override { return false; }
    virtual void drawDialog( ImGuiContext* ) override {}
    virtual void preDraw_() override;
    virtual bool onMouseClick_( MR::MouseButton btn, int modifiers ) override;

    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    void createDialogStyle_() override;
    std::shared_ptr<IPRValuesPluginDialogStyle> style();

    struct CrowdingInfoParams
    {
        float occlusalOffset = FLT_MAX;
        float facialOffset = FLT_MAX;
        MLHELPERS_REFLECTED( ("occlusalOffset", occlusalOffset)("facialOffset", facialOffset) )

    } crowdingInfoParams_;

    void connectDataOnEnable_() override;
    void disconnectDataOnDisable_() override;
    void initDataFromConfig_();

    void drawIPRWidgets_();
    void drawIPRWidget_( const DataModel::ToothPairId& toothPairId );
    void drawDeleteButton_(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::ToothPairId& toothPairId,
        const ImVec2& position );
    void drawIPRValueInput_(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::ToothPairId& toothPairId,
        const ImVec2& position, const ImVec2& positionContact, const bool drawLeaderLine );
    void drawIPRValueText_(
        ImDrawList& drawlist, const ImVec2& position, const float iprValue, const MR::Color& textColor );

    void stopEditing_();
    void stopEditingIfNeeded_();
    bool editingCanceled_ = false;

    std::optional<DataModel::ToothPairId> selectedToothPairId_;
    std::optional<std::pair<ImVec2, ImVec2>> selectedRect_; // to distinguish clicking inside of it
    DentalContainer<std::pair<MR::Vector3f, MR::Vector3f>> contactLabelPositions_;

    boost::signals2::scoped_connection dataConnection_;

    std::shared_ptr<AlveolarDiscrepancyCalculator> alveolarDiscrepancyCalculator_;
    void drawCrowdingInfo_();
    void drawCrowdingInfoLabel_(
        const JawType jawType, const ImVec2& pos2d, const std::optional<ImVec2>& matBeEndPoint2d,
        const std::string& classificationInfo );

    bool isReadOnly_() const;
    int stageForContact_( const DataModel::ToothPairId& toothPairId, int currentStage ) const;
};
