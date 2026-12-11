#pragma once
#include "exports.h"

#include "UpdateRibbonMenu.h"

#include "MRViewer/MRRibbonMenu.h"

#include <optional>

struct ButtonsWidgetParams
{
    MR::Vector2f positionOffset; // from (0, 0), considering MenuProperties or parent position
    MR::Vector2f buttonSize;
    MR::Vector2f padding;
    MR::Vector2f spacing; // between buttons
    // the corners and the outline are the style's: they are the same for every widget of the design

    MLHELPERS_REFLECTED( (positionOffset) (buttonSize) (padding) (spacing) )
};

// for RibbonMenuItem to call with every button
class IButtonsWidget
{
public:
    struct ButtonData
    {
        MR::Vector2i position;
        MR::MenuItemInfo menuItemInfo;
    };

    // @p style names the plate the widget stands on and the line that bounds it, and is read at every
    // frame rather than taken now: an account's styles arrive after the widget is built, and the theme
    // can change while the application runs. A widget that differs from the rest names a style that
    // extends WidgetBaseStyle, as the two analysis panels do, rather than repainting the base.
    explicit IButtonsWidget(
        const std::string& name, const ButtonsWidgetParams& params, const IButtonsWidget* parent = nullptr,
        const std::string& style = "WidgetBaseStyle" )
      : name_( name ), params_( params ), style_( style ), parent_( parent )
    {}
    virtual ~IButtonsWidget() = default;

    virtual float getHeight() const = 0;
    virtual float getWidth() const = 0;
    virtual void draw() = 0;

    COREPLUGINS_API void addButton( const ButtonData& buttonData );
    COREPLUGINS_API void clearButtons();

    // The outline of the style, unscaled: the widget measures itself with it before it is drawn, so it
    // is read rather than taken from the ImGui style of the moment. See SI::UI::styleFloat.
    COREPLUGINS_API float borderUnscaled_() const;

    const std::vector<ButtonData>& getButtons() const { return buttons_; }
    const std::string& getName() const noexcept { return name_; }
    const ButtonsWidgetParams& getParams() const { return params_; };
    // the layout is read at every frame, so new numbers take effect without rebuilding the buttons
    void setParams( const ButtonsWidgetParams& params ) { params_ = params; }

    // Panel the user may hide with a tab at its side, open as interface wants until chosen
    COREPLUGINS_API void makeCollapsible();
    // false only for collapsible panel closed by its tab; widgets hanging on it hide with it
    COREPLUGINS_API bool isOpen();
    // Tab beside panel on side of screen it stands at, centred on its height; nothing unless collapsible
    COREPLUGINS_API void drawToggleTab();
protected:
    const std::string name_;
    ButtonsWidgetParams params_;
    const std::string style_;

    ImVec2 calculateWidgetPosition_() const;

    virtual void drawButton_( const ButtonData& button ) const = 0;
    void drawRibbonButton_( const ButtonData& button ) const;

    std::vector<ButtonData> buttons_;
    inline static const MR::Box2i cDefaultButtonFrame_ = { { 1, 0 }, { 1, 0 } };
    MR::Box2i buttonsFrame_ = cDefaultButtonFrame_;

    const IButtonsWidget* parent_ = nullptr;
private:
    std::optional<HelpersUI::InterfaceDefaultChoice> collapsible_;
};
