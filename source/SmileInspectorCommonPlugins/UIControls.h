#pragma once
#include "exports.h"

namespace HelpersUI
{

struct Control
{
    COREPLUGINS_API virtual ~Control() = default;

    using functorType = float ( Control::* )( const ImVec2& ) const;

    COREPLUGINS_API virtual void draw( const ImVec2& ) {};
    COREPLUGINS_API virtual bool isCollapsed() { return collapseCallback_ ? collapseCallback_() : collapsed_; }
    COREPLUGINS_API virtual void setCollapsed( bool collapsed = true ) { collapsed_ = collapsed; }
    // Dynamic collapse: when set, re-evaluated every frame and overrides the static flag.
    COREPLUGINS_API void setCollapseCallback( std::function<bool()> callback ) { collapseCallback_ = callback; }

    virtual COREPLUGINS_API float x( const ImVec2& p ) const { return std::invoke( xImpl_, *this, p ); }
    virtual COREPLUGINS_API float y( const ImVec2& p ) const { return std::invoke( yImpl_, *this, p ); }
    virtual COREPLUGINS_API float width( const ImVec2& p ) const { return std::invoke( widthImpl_, *this, p ); }
    virtual COREPLUGINS_API float height( const ImVec2& p ) const { return std::invoke( heightImpl_, *this, p ); }

    virtual COREPLUGINS_API float xScaled( const ImVec2& p ) const;
    virtual COREPLUGINS_API float yScaled( const ImVec2& p ) const;
    virtual COREPLUGINS_API float widthScaled( const ImVec2& p ) const;
    virtual COREPLUGINS_API float heightScaled( const ImVec2& p ) const;

    // Intrinsic content width in pixels (already scaled by the UI scale), or nullopt if the control
    // has no meaningful preferred width. TableContainerControl grows a fixed column to fit it so that
    // localized (often longer) label text is not clipped or overlapped by the next column.
    COREPLUGINS_API virtual std::optional<float> preferredWidthPx() const { return std::nullopt; }

    virtual COREPLUGINS_API void readJson( const Json::Value& root );

    COREPLUGINS_API std::string style() const { return style_; }
    COREPLUGINS_API bool hasStyle() const { return !style_.empty(); }

    COREPLUGINS_API void setEnablementCallback( std::function<std::string()> callback )
    {
        enablementCallback_ = callback;
    }
    COREPLUGINS_API void setHideCallback( std::function<bool()> callback ) { hideCallback_ = callback; }

    COREPLUGINS_API std::shared_ptr<Control> findControl( const std::string& id );

    static COREPLUGINS_API void registerCustomControl(
        const std::string& associatedId, std::function<std::shared_ptr<Control>()> creator );
protected:
    // position and sizing calculators
    COREPLUGINS_API float planeX_( const ImVec2& parentRect ) const;
    COREPLUGINS_API float relX_( const ImVec2& parentRect ) const;
    COREPLUGINS_API float defaultX_( const ImVec2& ) const;
    COREPLUGINS_API float planeY_( const ImVec2& parentRect ) const;
    COREPLUGINS_API float relY_( const ImVec2& parentRect ) const;
    COREPLUGINS_API float defaultY_( const ImVec2& ) const;
    COREPLUGINS_API float planeWidth_( const ImVec2& ) const;
    COREPLUGINS_API float relWidth_( const ImVec2& parentRect ) const;
    COREPLUGINS_API float planeHeight_( const ImVec2& ) const;
    COREPLUGINS_API float relHeight_( const ImVec2& parentRect ) const;
    COREPLUGINS_API float defaultHeight_( const ImVec2& parentRect ) const;
    COREPLUGINS_API float defaultWidth_( const ImVec2& parentRect ) const;

    COREPLUGINS_API float outHeight_( const ImVec2& parentRect ) const;
    COREPLUGINS_API float outWidth_( const ImVec2& parentRect ) const;

    COREPLUGINS_API void setOutHeightControl( std::function<float( const ImVec2& )> );
    COREPLUGINS_API void setOutWidthControl( std::function<float( const ImVec2& )> );

    virtual COREPLUGINS_API void initNested( const Json::Value& root );
    virtual COREPLUGINS_API void drawNested( const ImVec2& rect );
    virtual COREPLUGINS_API void setChildControlPosition(
        const std::shared_ptr<Control>& control, const ImVec2& parentRect );

    // set calculators
    functorType xImpl_ = &Control::defaultX_;
    functorType yImpl_ = &Control::defaultY_;
    functorType widthImpl_ = &Control::defaultWidth_;
    functorType heightImpl_ = &Control::defaultHeight_;
    std::function<float( const ImVec2& )> outerHeightImpl_;
    std::function<float( const ImVec2& )> outerWidthImpl_;
    bool collapsed_ = false;
    std::function<bool()> collapseCallback_ = nullptr;

    // layout values, read from config
    float layoutX = 0.f;
    float layoutY = 0.f;
    float layoutWidth = 0.f;
    float layoutHeight = 0.f;

    // optional filled background behind the control (rounded "card"/"badge" look); painted only when
    // the control's style carries a BackgroundColor, and rounded by its FrameRounding
    COREPLUGINS_API void drawBackground_( const ImVec2& parentRect ) const;
    COREPLUGINS_API std::optional<MR::Color> backgroundFromStyle_() const;

    // current style, if exists
    std::string style_;

    // child controls, if exists
    std::vector<std::pair<std::string, std::shared_ptr<Control>>> controls_;

    // storage for custom controls
    static std::map<std::string, std::function<std::shared_ptr<Control>()>> customControls_;

    // enablememt callback
    std::function<std::string()> enablementCallback_ = []()
    {
        return std::string();
    };
    // hide callback
    std::function<bool()> hideCallback_ = nullptr;

    friend struct HorizontalContainer;
};

struct FrameControl : public Control
{
    COREPLUGINS_API static std::string name() { return "frame"; }
    COREPLUGINS_API void readJson( const Json::Value& root ) override;

    COREPLUGINS_API void draw( const ImVec2& parentRect ) override;
};

struct LabelControl : public Control
{
    COREPLUGINS_API static std::string name() { return "label"; }
    COREPLUGINS_API void readJson( const Json::Value& root ) override;

    COREPLUGINS_API void draw( const ImVec2& /*parentRect*/ ) override;
    COREPLUGINS_API std::optional<float> preferredWidthPx() const override;
    COREPLUGINS_API std::string getText() const;
    COREPLUGINS_API void setText( const std::string& text );
private:
    std::string text_;
    bool required_ = false;
    std::shared_ptr<MR::ImGuiImage> requiredMarkTexture_;
};

struct ButtonControl : public Control
{
    COREPLUGINS_API static std::string name() { return "button"; }
    COREPLUGINS_API void readJson( const Json::Value& root ) override;

    COREPLUGINS_API void draw( const ImVec2& parentRect ) override;
    COREPLUGINS_API std::optional<float> preferredWidthPx() const override;

    COREPLUGINS_API void setOnPress( std::function<void()> callback );
    COREPLUGINS_API void setValueSource( int* value, int ownValue );
protected:
    std::string text_;
    std::string icon_;
    std::optional<MR::Color> iconColor_; // icon tinted separately from the label (label stays dark)
    float iconSize_ = 16.f;
    std::optional<float> iconSizeY_;
    bool textUnderIcon_ = false;
    std::function<void()> pressCallback_;
    int* value_ = nullptr;
    int ownValue_ = -1;
};

struct CheckboxControl : public Control
{
    COREPLUGINS_API static std::string name() { return "checkbox"; }
    COREPLUGINS_API void readJson( const Json::Value& root ) override;
    COREPLUGINS_API void draw( const ImVec2& parentRect ) override;
    COREPLUGINS_API void setOnCheck( std::function<void( bool )> callback );

    COREPLUGINS_API bool checked() const { return checked_; };
    COREPLUGINS_API void check( const bool newcheck ) { checked_ = newcheck; };
protected:
    std::string text_;
    bool checked_ = false;
    std::function<void( const bool )> checkCallback_;
    // Vertical alignment of the box within the control's height (rows next to taller controls).
    enum class VerticalAlign
    {
        Top,
        Center,
        Bottom
    };
    VerticalAlign verticalAlign_ = VerticalAlign::Top;
};

struct TextInputControl : public Control
{
    COREPLUGINS_API static std::string name() { return "textInput"; }
    COREPLUGINS_API void readJson( const Json::Value& root ) override;

    COREPLUGINS_API void draw( const ImVec2& parentRect ) override;

    COREPLUGINS_API void setFilter( std::function<bool( ImWchar )> callback );
    COREPLUGINS_API std::string getText() const;
    COREPLUGINS_API void setText( const std::string& text );
    COREPLUGINS_API bool required() const { return required_; };

    COREPLUGINS_API std::string getImguiID() const;
protected:
    enum LabelAlignment
    {
        Left,
        Right,
        Top,
        Bottom
    };
    std::string text_;
    std::string label_;
    std::string placeholder_;
    std::string mobileTitle_; // heading shown in the mobile HTML text-input modal
    std::string imguiId_;
    bool multiline_ = false;
    bool required_ = false;
    bool markRequiredInPlaceHolder_ = false;
    std::string editStyle_;
    std::string disabledEditStyle_;
    LabelAlignment labelAlignment_ = LabelAlignment::Left;
    std::shared_ptr<MR::ImGuiImage> requiredMarkTexture_;

    std::function<bool( ImWchar )> filterCallback_;
private:
    static int filterTextCallback_( ImGuiInputTextCallbackData* data );
};

struct CloseButtonControl : public ButtonControl
{
    COREPLUGINS_API static std::string name() { return "closeButton"; }

    COREPLUGINS_API void draw( const ImVec2& parentRect ) override;
private:
    std::string text_;
};

struct ScrollAreaControl : public Control
{
    COREPLUGINS_API static std::string name() { return "scroll"; }
    COREPLUGINS_API void readJson( const Json::Value& root ) override;

    COREPLUGINS_API void draw( const ImVec2& parentRect ) override;
private:
    std::string text_;
    std::string imguiId_;
    float drawnByChildrenPx_ = 0.f; // how far the children reached last frame
};

struct HorizontalContainer : public ScrollAreaControl
{
    COREPLUGINS_API static std::string name() { return "lineContainer"; }
    COREPLUGINS_API void draw( const ImVec2& parentRect ) override;
protected:
    COREPLUGINS_API void drawNested( const ImVec2& rect ) override;

    void setChildControlPosition( const std::shared_ptr<Control>& control, const ImVec2& parentRect ) override;

    ImVec2 frameCursorPos_;
};

struct ImageControl : public Control
{
    COREPLUGINS_API static std::string name() { return "image"; }
    COREPLUGINS_API void readJson( const Json::Value& root ) override;

    COREPLUGINS_API void draw( const ImVec2& parentRect ) override;
private:
    void loadSvg();

    std::shared_ptr<MR::ImGuiImage> texture_;

    std::filesystem::path svgTexturePath_;
    float svgScaling_ = 0.f;
    float initialLayoutWidth_ = 0.f;
    float initialLayoutHeight_ = 0.f;
};

struct TableContainerControl : public ScrollAreaControl
{
    COREPLUGINS_API static std::string name() { return "tableContainer"; }
    COREPLUGINS_API void readJson( const Json::Value& root ) override;

    COREPLUGINS_API void draw( const ImVec2& parentRect ) override;
protected:
    COREPLUGINS_API void drawNested( const ImVec2& ) override {};

    void setChildControlPosition( const std::shared_ptr<Control>&, const ImVec2& ) override {};
    std::string guiId_;
    int columns_ = 1;
    std::optional<float> cellPaddingX_;
    std::optional<float> cellPaddingY_;
    std::vector<std::optional<float>> columsWidths_;
};

struct SeparatorControl : public Control
{
    COREPLUGINS_API static std::string name() { return "separator"; }
    COREPLUGINS_API void readJson( const Json::Value& root ) override;

    COREPLUGINS_API void draw( const ImVec2& parentRect ) override;
private:
    std::string text_;
    std::string aligment_;
};

// Draws a pill button (fill / hovered fill / border / dark label) with a separately tinted svg icon.
// Fill, border and label colors come from the currently pushed style, so wrap the call in WithStyle;
// size and iconSide are already-scaled pixels. Returns true when pressed.
COREPLUGINS_API bool drawIconPillButton(
    const std::string& id, const ImVec2& size, const std::string& iconName, float iconSide, unsigned int iconColor,
    const std::string& label );

} // namespace HelpersUI
