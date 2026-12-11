#pragma once
#include "exports.h"

#include "ChildSegmentedButtonsWidget.h"

#include "MRViewer/MRRibbonMenuItem.h"
#include "MRViewer/MRStatePlugin.h"

enum class VisibilityType : size_t
{
    UpperJaw,
    LowerJaw,

    UpperOriginalScan,
    LowerOriginalScan,
    UpperJawScan,
    LowerJawScan,
    UpperGingivaScan,
    LowerGingivaScan,
    UpperGingiva,
    LowerGingiva,
    UpperCrowns,
    LowerCrowns,
    UpperTeeth,
    LowerTeeth,
    UpperPontics,
    LowerPontics,
    UpperCTTeeth,
    LowerCTTeeth,

    UpperArch,
    LowerArch,

    UpperVeneerUnits,
    LowerVeneerUnits,
    UpperVeneerMinimumThickness,
    LowerVeneerMinimumThickness,
    UpperVeneer,
    LowerVeneer,

    UpperNightguard,
    LowerNightguard,

    OriginalScans,
    JawScans,
    GingivaScans,
    Gingivae,
    Crowns,
    Fillers,
    PrintableModels,
    PrintableMatrices,
    Aligners,
    Teeth,
    Pontics,
    CTTeeth,
    Arches,
    Nightguards,

    IndividualCrowns,
    IndividualTeeth,
    // EK: IndividualCTTeeth,

    UpperFillers,
    LowerFillers,
    UpperPrintableModels,
    LowerPrintableModels,
    UpperPrintableMatrices,
    LowerPrintableMatrices,
    UpperAligners,
    LowerAligners,

    UpperSkullBone,
    LowerSkullBone,

    Attachments,

    CBCTScan,

    // only to iterate over
    _Count
};

class VisibilityWidget : public ChildSegmentedButtonsWidget
{
public:
    class OpenCloseButton : public MR::StatePlugin
    {
    public:
        COREPLUGINS_API OpenCloseButton();
        COREPLUGINS_API virtual ~OpenCloseButton();

        COREPLUGINS_API static OpenCloseButton* instance();

        virtual bool blocking() const override { return false; }
    };

    struct OpacityControlParams
    {
        std::set<std::string> objectsEnable;
        float widgetWidth = 204.0f;
        float gapFromMenu = 8.0f;

        MLHELPERS_REFLECTED((objectsEnable)(widgetWidth)(gapFromMenu))
    } opacityParams_;

    COREPLUGINS_API VisibilityWidget( const ButtonsWidgetParams& params, const IButtonsWidget* parent );
    virtual ~VisibilityWidget() = default;
    COREPLUGINS_API virtual void init( MR::Viewer* viewer_ ) override;
    COREPLUGINS_API virtual void shutdown() override;

    COREPLUGINS_API virtual void draw() override;

    // Transparency (opacity) sliders visibility. Flipped by the Shift+O shortcut (and, later, a
    // dedicated button) via this single flag. Enabled by default.
    COREPLUGINS_API static bool isOpacityControlVisible();
    COREPLUGINS_API static void setOpacityControlVisible( bool visible );
    COREPLUGINS_API static void toggleOpacityControlVisible();
private:
    virtual void drawButton_( const ButtonData& button ) const override;

    void resetButtons_();
    void drawOpacityControlWidget_( const ButtonData& button ) const;
    // x, unscaled, of window @p widthUnscaled wide beside buttons row, on side away from screen edge
    float sideWindowX_( const float widthUnscaled ) const;

    static bool opacityControlVisible_;
    boost::signals2::connection dataConnection_;
};

class VisibilityMenuItem : public MR::RibbonMenuItem
{
public:
    VisibilityMenuItem( const VisibilityType type );

    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override;
    virtual bool action() override;
    virtual bool isActive() const override;
private:
    const VisibilityType type_;
    const JawType jawType_;
};

class VisibilityIndividualMenuItem : public MR::StatePlugin
{
public:
    VisibilityIndividualMenuItem( const VisibilityType type );

    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override;
    virtual bool blocking() const override { return false; }
    virtual void drawDialog( ImGuiContext* ) override;
private:
    const VisibilityType type_;
};

// Teeth or crowns of @p jawPair on tooth chart, both jaws, @p width wide: shown one plain, hidden one faded,
// click shows or hides it in @p viewportMask. @p type is IndividualTeeth or IndividualCrowns.
// Returns true when a tooth was pressed this frame
COREPLUGINS_API bool drawIndividualVisibilityChart(
    const VisibilityType type, const std::shared_ptr<DataModel::JawPair>& jawPair, const MR::ViewportMask viewportMask,
    const float width );
