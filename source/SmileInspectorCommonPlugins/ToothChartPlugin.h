#pragma once

#include "SmileBasePlugin.h"

#include "DataModel/ToothChart.h"

struct AtlasPanel;
struct ToothChartStyle;
// What the chart is drawn under where a caller says nothing else, and what it takes instead while the
// segmentation is being drawn on it
inline constexpr char cToothChartStyle[] = "ToothChart";
inline constexpr char cToothChartSegmentationStyle[] = "ToothChartSegmentation";

struct ToothChartBehavior
{
    // The style a row is drawn under: a caller that wants a look of its own names one extending the
    // style above, and what it does not override it inherits
    std::string styleName = cToothChartStyle;

    std::optional<DentalBitset> highlightRange;

    // the colours this chart paints a tooth with in its own dialog, by the status of that tooth; a
    // textureSelector of the caller's own is asked after them and has the last word
    bool useStatusColors = false;

    bool drawRangeMark = false;
    bool drawIpr = false;
    bool showPontics = false;

    // callback allowing to set tooth enablement status
    std::function<bool( const ToothID )> enabled;

    // tooth drawn on ground tinted by FadedToothColor of style, yet still pressed - hidden one, say
    std::function<bool( const ToothID )> faded;

    // callback allowing to change default texture for tooth
    std::function<std::shared_ptr<MR::ImGuiImage>( const ToothID, const std::shared_ptr<MR::ImGuiImage> )>
        textureSelector;

    // callback telling whether a tooth is one the caller has marked out - picked, say. Its outline takes
    // SelectedBorderColor, and SelectedHoveredBorderColor / SelectedPressedBorderColor under cursor and press
    std::function<bool( const ToothID )> marked;

    // callback to handle tooth press event
    std::function<void( const ToothID )> pressed;

    // callback to
    std::function<void( const ToothID )> afterToothDrawn;
};

class ToothChartPlugin : public SmileBasePlugin
{
public:
    ToothChartPlugin();
    virtual ~ToothChartPlugin();

    COREPLUGINS_API static ToothChartPlugin* instance();

    virtual std::string disableReason_() const override;
    virtual void drawDialog( ImGuiContext* ) override;
    virtual bool blocking() const override { return false; };

    void initStyle();
    COREPLUGINS_API float desiredHeight() const;
    COREPLUGINS_API float desiredWidth() const;
    COREPLUGINS_API void setViewport( const MR::Box2f& viewport );

    COREPLUGINS_API void drawChart( float chartWidth, float chartHeight, ImVec2 pos );

    COREPLUGINS_API void drawTeethRow(
        const JawType jawType, const float chartWidth, const ImVec2& pos, const ToothChartBehavior& behavior,
        const std::string groupId = "" );
    COREPLUGINS_API void setOnStatusChangeCallback(
        std::function<void( ToothID, ToothChartStatus, ToothChartStatus )> onStatusChangeCallback )
    {
        onStatusChangeCallback_ = onStatusChangeCallback;
    }
    COREPLUGINS_API void setAdditionalInfoCallback( std::function<std::string()> onAdditionalInfoCallback )
    {
        onAdditionalInfoCallback_ = onAdditionalInfoCallback;
    }
    COREPLUGINS_API void setSegmentationMode( bool mode ) { segmentationMode_ = mode; }
private:
    struct ToothButtonInfo
    {
        ImVec2 pos;
        ImVec2 size;
    };
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void connectDataOnEnable_() override;
    virtual void disconnectDataOnDisable_() override;
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    ToothChartStatus getToothStatus_( const ToothID tid ) const;
    std::optional<DataModel::ToothChart::StatusData> getToothStatusData_( const ToothID tid ) const;
    void setToothStatus_(
        const ToothID tid, const ToothChartStatus newStatus, const std::optional<int> extractedOnStage );
    void drawIPRs_(
        const ImVec2& startPos, const JawType jawType, const DentalContainer<ToothButtonInfo>& buttonsLayout,
        ImDrawList& drawList );

    DataModel::ToothChart* toothChart_ = nullptr;
    std::shared_ptr<ToothChartStyle> toothChartStyle_;
    std::shared_ptr<AtlasPanel> buttonsUpperPanel_;
    std::shared_ptr<AtlasPanel> buttonsLowerPanel_;

    MR::Box2f viewport_;

    std::function<void( ToothID, ToothChartStatus, ToothChartStatus )> onStatusChangeCallback_;
    std::function<std::string()> onAdditionalInfoCallback_;
    bool segmentationMode_ = false;
};
