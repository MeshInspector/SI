#include "UIControls.h"

#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIStyleGuards.h"
#include "UIStyleManager.h"
#include "UIUtils.h"

#include "DataModelUtils/i18n.h"

#include "MRPch/MRFmt.h"
#include "MRViewer/MRImGuiImage.h"

namespace
{

// the outline of a field being typed in, drawn over the field and so read rather than pushed
constexpr char cFocusOutlineStyle[] = "TextInputFocusOutline";
// the star beside the caption of a required field: its colour, and its side as the design draws it
constexpr char cRequiredMarkStyle[] = "RequiredMark";
constexpr float cRequiredMarkSideUnscaled = 6.f;

namespace Tags
{

const std::string X = "x";
const std::string Y = "y";
const std::string Width = "width";
const std::string Height = "height";
const std::string Controls = "controls";
const std::string Texture = "texture";
const std::string Style = "style";
const std::string Text = "text";
const std::string Icon = "icon";
const std::string IconSize = "iconSize";
const std::string IconSizeY = "iconSizeY";
const std::string TextUnderIcon = "textUnderIcon";
const std::string Checked = "checked";

const std::string Placeholder = "placeholder";
const std::string Label = "label";
const std::string MobileTitle = "mobileTitle";
const std::string EditStyle = "editStyle";
const std::string Alignment = "alignment";
const std::string Multiline = "multiline";
const std::string Required = "required";
const std::string MarkRequiredInPlaceHolder = "markRequiredInPlaceHolder";

const std::string Left = "left";
const std::string Right = "right";
const std::string Top = "top";
const std::string Bottom = "bottom";

const std::string Columns = "columns";
const std::string CellPadding = "cellPadding";
const std::string ColumsWidths = "columsWidths";

} // namespace Tags

std::shared_ptr<MR::ImGuiImage> getRequiredMarkTexture()
{
    // asked for as it is drawn: loadIconSVG keeps it by size and colour, so a screen of another scale gets it anew
    const float side = std::round( scaleScreenPoint( cRequiredMarkSideUnscaled ) );
    return ImGuiHelpers::loadIconSVG(
        SI::UI::cRequiredMarkIcon, { side, side }, SI::UI::styleColor( cRequiredMarkStyle, "IconColor" ) );
}

} // namespace

// #pragma optimize( "", off )

namespace HelpersUI
{
void setValueIfExists( std::string& value, const Json::Value& root, const std::string& tag )
{
    if ( root[tag] && root[tag].isString() )
    {
        value = root[tag].asString();
    }
}

void setValueIfExists( bool& value, const Json::Value& root, const std::string& tag )
{
    if ( root[tag] && root[tag].isBool() )
    {
        value = root[tag].asBool();
    }
}

void setValueIfExists( float& value, const Json::Value& root, const std::string& tag )
{
    if ( root[tag] && root[tag].isNumeric() )
    {
        value = root[tag].asFloat();
    }
}

void setValueIfExists( int& value, const Json::Value& root, const std::string& tag )
{
    if ( root[tag] && root[tag].isInt() )
    {
        value = root[tag].asInt();
    }
}

//------------------------------------------ Control ----------
//
std::map<std::string, std::function<std::shared_ptr<Control>()>> Control::customControls_;

void Control::readJson( const Json::Value& root )
{
    auto parser = []( const Json::Value& root, const std::string& tag, float& value, functorType& impl,
                      functorType plane, functorType rel )
    {
        if ( root[tag] )
        {
            auto& entry = root[tag];
            if ( entry.isString() )
            {
                std::string configValue = entry.asString();
                auto percentSymbol = configValue.find( '%' );
                if ( percentSymbol != std::string::npos )
                {
                    // relative
                    std::string numericValue = configValue.substr( 0, percentSymbol );
                    float val = std::stof( numericValue );
                    value = (float)val / 100.f; // normalize to [0..1]
                    impl = rel;
                }
                else
                {
                    // direct
                    value = (float)std::stof( entry.asString() );
                    impl = plane;
                }
            }
            else if ( entry.isInt() )
            {
                // direct
                value = (float)entry.asInt();
                impl = plane;
            }
            else
            {
                Logs::error( "cannot parse tag {}", tag );
            }
        }
    };

    // layout
    parser( root, Tags::X, layoutX, xImpl_, &Control::planeX_, &Control::relX_ );
    parser( root, Tags::Y, layoutY, yImpl_, &Control::planeY_, &Control::relY_ );
    parser( root, Tags::Width, layoutWidth, widthImpl_, &Control::planeWidth_, &Control::relWidth_ );
    parser( root, Tags::Height, layoutHeight, heightImpl_, &Control::planeHeight_, &Control::relHeight_ );

    // style
    setValueIfExists( style_, root, Tags::Style );
}

// The rounded ground behind a control - the "card" of the new case screen, the pill of a badge - comes
// from its own style, so an account repaints it there along with everything else. Asked of the style
// rather than of ImGui: a colour pushed over the default is not told apart from the default itself.
std::optional<MR::Color> Control::backgroundFromStyle_() const
{
    if ( style_.empty() )
        return {};
    const auto style = HelpersUI::StyleManager::instance().getStyle( style_ );
    return style ? style->tryGetImGuiColor( ImGuiCol_FrameBg ) : std::nullopt;
}

void Control::drawBackground_( const ImVec2& parentRect ) const
{
    const auto backgroundColor = backgroundFromStyle_();
    if ( !backgroundColor )
        return;

    const ImVec2 screenPos = ImGui::GetCursorScreenPos();
    const ImVec2 size = { widthScaled( parentRect ), heightScaled( parentRect ) };
    if ( size.x <= 0.f || size.y <= 0.f )
        return;

    ImGui::GetWindowDrawList()->AddRectFilled(
        screenPos, addVec( screenPos, size ), backgroundColor->getUInt32(), ImGui::GetStyle().FrameRounding );
}

float Control::xScaled( const ImVec2& p ) const
{
    // default function returns cursor pos in ImGui coordinates, which are scaled already
    if ( xImpl_ != &Control::defaultX_ )
        return scaleScreenPoint( x( p ) );
    return x( p );
}

float Control::yScaled( const ImVec2& p ) const
{
    // default function returns cursor pos in ImGui coordinates, which are scaled already
    if ( yImpl_ != &Control::defaultY_ )
        return scaleScreenPoint( y( p ) );
    return y( p );
}

float Control::widthScaled( const ImVec2& p ) const
{
    return scaleScreenPoint( width( p ) );
}

float Control::heightScaled( const ImVec2& p ) const
{
    return scaleScreenPoint( height( p ) );
}

float Control::planeX_( const ImVec2& parentRect ) const
{
    if ( layoutX > 0 )
        return layoutX;
    return ( parentRect.x + layoutX );
}

float Control::relX_( const ImVec2& parentRect ) const
{
    if ( layoutX > 0 )
        return parentRect.x * layoutX;
    return ( parentRect.x + parentRect.x * layoutX );
}

float Control::defaultX_( const ImVec2& ) const
{
    return ImGui::GetCursorPosX();
}

float Control::planeY_( const ImVec2& parentRect ) const
{
    if ( layoutY > 0 )
        return layoutY;
    return ( parentRect.y + layoutY );
}

float Control::relY_( const ImVec2& parentRect ) const
{
    if ( layoutY > 0 )
        return parentRect.y * layoutY;
    return ( parentRect.y + parentRect.y * layoutY );
}

float Control::defaultY_( const ImVec2& ) const
{
    return ImGui::GetCursorPosY();
}

float Control::planeWidth_( const ImVec2& parentRect ) const
{
    if ( layoutWidth > 0 )
        return layoutWidth;
    return ( parentRect.x + layoutWidth - x( parentRect ) );
}

float Control::relWidth_( const ImVec2& parentRect ) const
{
    return parentRect.x * layoutWidth;
}

float Control::planeHeight_( const ImVec2& parentRect ) const
{
    if ( layoutHeight > 0 )
        return layoutHeight;
    return ( parentRect.y + layoutHeight - y( parentRect ) );
}

float Control::relHeight_( const ImVec2& parentRect ) const
{
    return ( parentRect.y * layoutHeight );
}

float Control::defaultHeight_( const ImVec2& /*parentRect*/ ) const
{
    return 50.f; // no matter
}

float Control::defaultWidth_( const ImVec2& parentRect ) const
{
    return parentRect.x; // no matter
}

float Control::outHeight_( const ImVec2& parentRect ) const
{
    if ( outerHeightImpl_ )
        return outerHeightImpl_( parentRect );

    return defaultHeight_( parentRect );
}

float Control::outWidth_( const ImVec2& parentRect ) const
{
    if ( outerWidthImpl_ )
        return outerWidthImpl_( parentRect );

    return defaultWidth_( parentRect );
}

void Control::setOutHeightControl( std::function<float( const ImVec2& )> calculator )
{
    outerHeightImpl_ = calculator;
    heightImpl_ = &Control::outHeight_;
}

void Control::setOutWidthControl( std::function<float( const ImVec2& )> calculator )
{
    outerWidthImpl_ = calculator;
    widthImpl_ = &Control::outWidth_;
}

void Control::initNested( const Json::Value& root )
{
    auto controlCreator = [this]( const Json::Value& root, const std::string& member )
    {
        if ( !root[member].isObject() )
            return;
        std::string id = member;
        if ( root[id] && root[id]["type"] )
        {
            // [todo] - refactor to fabric?
            std::string controlType = root[id]["type"].asString();
            if ( controlType == LabelControl::name() )
            {
                std::shared_ptr<Control> control = std::make_shared<LabelControl>();
                control->readJson( root[id] );
                controls_.push_back( std::make_pair( id, control ) );
            }
            if ( controlType == ImageControl::name() )
            {
                std::shared_ptr<Control> control = std::make_shared<ImageControl>();
                control->readJson( root[id] );
                controls_.push_back( std::make_pair( id, control ) );
            }
            if ( controlType == ButtonControl::name() )
            {
                std::shared_ptr<Control> control = std::make_shared<ButtonControl>();
                control->readJson( root[id] );
                controls_.push_back( std::make_pair( id, control ) );
            }
            if ( controlType == CheckboxControl::name() )
            {
                std::shared_ptr<Control> control = std::make_shared<CheckboxControl>();
                control->readJson( root[id] );
                controls_.push_back( std::make_pair( id, control ) );
            }
            if ( controlType == CloseButtonControl::name() )
            {
                std::shared_ptr<Control> control = std::make_shared<CloseButtonControl>();
                control->readJson( root[id] );
                controls_.push_back( std::make_pair( id, control ) );
            }
            if ( controlType == ScrollAreaControl::name() )
            {
                std::shared_ptr<Control> control = std::make_shared<ScrollAreaControl>();
                control->readJson( root[id] );
                controls_.push_back( std::make_pair( id, control ) );
            }
            if ( controlType == FrameControl::name() )
            {
                std::shared_ptr<Control> control = std::make_shared<FrameControl>();
                control->readJson( root[id] );
                controls_.push_back( std::make_pair( id, control ) );
            }
            if ( controlType == HorizontalContainer::name() )
            {
                std::shared_ptr<Control> control = std::make_shared<HorizontalContainer>();
                control->readJson( root[id] );
                controls_.push_back( std::make_pair( id, control ) );
            }
            if ( controlType == TextInputControl::name() )
            {
                std::shared_ptr<Control> control = std::make_shared<TextInputControl>();
                control->readJson( root[id] );
                controls_.push_back( std::make_pair( id, control ) );
            }
            if ( controlType == SeparatorControl::name() )
            {
                std::shared_ptr<Control> control = std::make_shared<SeparatorControl>();
                control->readJson( root[id] );
                controls_.push_back( std::make_pair( id, control ) );
            }
            if ( controlType == TableContainerControl::name() )
            {
                std::shared_ptr<Control> control = std::make_shared<TableContainerControl>();
                control->readJson( root[id] );
                controls_.push_back( std::make_pair( id, control ) );
            }
            if ( controlType == "custom" )
            {
                auto iter = customControls_.find( id );
                if ( iter != customControls_.end() )
                {
                    // there is appropriate generator
                    auto control = iter->second();
                    control->readJson( root[id] );
                    controls_.push_back( std::make_pair( id, control ) );
                }
                else
                {
                    Logs::info( "There is custom control {}, but creator wasn't provided", id );
                }
            }
        }
    };

    // direct children
    for ( auto& member : root.getMemberNames() )
    {
        controlCreator( root, member );
    }
}
void Control::drawNested( const ImVec2& rect )
{
    std::string disabledReason;
    if ( enablementCallback_ )
    {
        disabledReason = enablementCallback_();

        if ( !disabledReason.empty() )
        {
            ImGui::BeginDisabled();
        }
    }
    for ( auto& [id, control] : controls_ )
    {
        setChildControlPosition( control, rect );

        auto withStyle = HelpersUI::WithStyle( control->style() );
        control->draw( rect );
    }
    if ( !disabledReason.empty() )
    {
        ImGui::EndDisabled();
        ImGuiHelpers::setDisabledTooltipIfHovered( disabledReason.c_str() );
    }
}

void Control::setChildControlPosition( const std::shared_ptr<Control>& control, const ImVec2& parentRect )
{
    ImVec2 position = { control->xScaled( parentRect ), control->yScaled( parentRect ) };
    ImGui::SetCursorPos( position );
    ImGui::SetNextItemWidth( control->widthScaled( parentRect ) );
}

void Control::registerCustomControl(
    const std::string& associatedId, std::function<std::shared_ptr<Control>()> creator )
{
    customControls_[associatedId] = creator;
}

std::shared_ptr<Control> Control::findControl( const std::string& id )
{
    for ( const auto& [controlId, control] : this->controls_ )
    {
        if ( controlId == id )
            return control;
        else if ( auto subcontrol = control->findControl( id ); subcontrol != nullptr )
            return subcontrol;
    }
    return nullptr;
}

//------------------------------------------ FrameControl ----------
//
void FrameControl::readJson( const Json::Value& root )
{
    initNested( root );
}

void FrameControl::draw( const ImVec2& parentRect )
{
    drawNested( parentRect );
}

//------------------------------------------ LabelControl ----------
//
void LabelControl::readJson( const Json::Value& root )
{
    Control::readJson( root );
    setValueIfExists( text_, root, Tags::Text );
    setValueIfExists( required_, root, Tags::Required );
    if ( required_ )
        requiredMarkTexture_ = getRequiredMarkTexture();
}

void LabelControl::draw( const ImVec2& parentRect )
{
    if ( hideCallback_ && hideCallback_() )
        return;

    auto cursorPos = ImGui::GetCursorPos();
    // Localize the label text: JSON-sourced title labels are looked up in the catalog; dynamic
    // values set via setText that are not in the catalog pass through unchanged.
    const std::string label = s_tr( text_.c_str() );
    auto textSize = ImGui::CalcTextSize( label.c_str() );

    if ( const auto backgroundColor = backgroundFromStyle_() )
    {
        // badge/pill: width is a desired minimum; grow to fit the localized text + padding.
        const float padX = scaleScreenPoint( 8.f );
        const ImVec2 pillSize = {
            std::max( widthScaled( parentRect ), textSize.x + 2.f * padX ), heightScaled( parentRect ) };
        const ImVec2 screenPos = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddRectFilled(
            screenPos, addVec( screenPos, pillSize ), backgroundColor->getUInt32(), ImGui::GetStyle().FrameRounding );
        ImGui::SetCursorPos(
            addVec( cursorPos, { ( pillSize.x - textSize.x ) * 0.5f, ( pillSize.y - textSize.y ) * 0.5f } ) );
        ImGui::Text( "%s", label.c_str() );
        return;
    }

    //   if ( style ) // hack, would be better to introduce own parameters and do not rely on Imgui style here
    if ( layoutHeight != 0.f || parentRect.y > 0.f )
    {
        auto padding = ImGui::GetStyle().FramePadding;

        ImVec2 offset = { 0.f, 0.f };
        offset.x = padding.x;
        offset.y = heightScaled( parentRect ) - textSize.y - padding.y;
        ImGui::SetCursorPos( addVec( cursorPos, offset ) );
    }
    ImGui::Text( "%s", label.c_str() );

    if ( required_ )
        requiredMarkTexture_ = getRequiredMarkTexture(); // the scale may have changed since
    if ( required_ && requiredMarkTexture_ )
    {
        const ImVec2 requiredMarkRect = {
            (float)requiredMarkTexture_->getImageWidth(), (float)requiredMarkTexture_->getImageHeight() };
        ImGui::SameLine( 0.f, 1.f );
        ImGui::Image( requiredMarkTexture_->getImTextureId(), requiredMarkRect, { 0, 1 }, { 1, 0 } );
    }
}

std::optional<float> LabelControl::preferredWidthPx() const
{
    if ( text_.empty() )
        return std::nullopt;

    // Measure the localized text the same way draw() renders it: push this control's style so the
    // font matches. Include the required mark so it is not clipped either.
    auto withStyle = HelpersUI::WithStyle( style() );
    float widthPx = ImGui::CalcTextSize( s_tr( text_.c_str() ).c_str() ).x;
    if ( backgroundFromStyle_() )
        widthPx += 2.f * scaleScreenPoint( 8.f ); // badge: reserve the pill's horizontal padding
    if ( required_ && requiredMarkTexture_ )
        widthPx += 1.f + (float)requiredMarkTexture_->getImageWidth();
    return widthPx;
}

std::string LabelControl::getText() const
{
    return text_;
}

void LabelControl::setText( const std::string& text )
{
    text_ = text;
}

bool drawIconPillButton(
    const std::string& id, const ImVec2& size, const std::string& iconName, float iconSide, unsigned int iconColor,
    const std::string& label )
{
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton( id.c_str(), size );
    const bool hovered = ImGui::IsItemHovered();
    auto* drawList = ImGui::GetWindowDrawList();
    const float rounding = scaleScreenPoint( 8.f );
    drawList->AddRectFilled(
        pos, addVec( pos, size ), ImGui::GetColorU32( hovered ? ImGuiCol_ButtonHovered : ImGuiCol_Button ), rounding );
    drawList->AddRect(
        pos, addVec( pos, size ), ImGui::GetColorU32( ImGuiCol_Border ), rounding, 0, scaleScreenPoint( 1.f ) );
    const float iconGap = scaleScreenPoint( 6.f );
    const ImVec2 textSize = ImGui::CalcTextSize( label.c_str() );
    const float iconSidePx = std::round( iconSide );
    const float groupWidth = iconSidePx + iconGap + textSize.x;
    // whole pixels: the svg is rasterized at its size and would blur on a fractional position
    const ImVec2 groupPos = {
        std::round( pos.x + ( size.x - groupWidth ) * 0.5f ), std::round( pos.y + ( size.y - iconSidePx ) * 0.5f ) };
    const ImVec4 tint = ImGui::ColorConvertU32ToFloat4( iconColor );
    if ( const auto icon = ImGuiHelpers::loadIconSVG(
             PathUtils::stringToPath( iconName ), { iconSidePx, iconSidePx },
             MR::Color( tint.x, tint.y, tint.z, tint.w ) ) )
        drawList->AddImage(
            icon->getId(), groupPos, { groupPos.x + iconSidePx, groupPos.y + iconSidePx }, { 0, 1 }, { 1, 0 } );
    drawList->AddText(
        { groupPos.x + iconSidePx + iconGap, pos.y + ( size.y - textSize.y ) * 0.5f },
        ImGui::GetColorU32( ImGuiCol_Text ), label.c_str() );
    return pressed;
}

//------------------------------------------ ButtonControl ----------
//
void ButtonControl::readJson( const Json::Value& root )
{
    Control::readJson( root );
    setValueIfExists( text_, root, Tags::Text );
    setValueIfExists( icon_, root, Tags::Icon );
    setValueIfExists( iconSize_, root, Tags::IconSize );
    if ( root[Tags::IconSizeY] )
        MLHelpers::JsonReflection::deserializeObject( iconSizeY_, root[Tags::IconSizeY] );
    setValueIfExists( textUnderIcon_, root, Tags::TextUnderIcon );

    if ( const auto& ic = root["iconColor"]; ic.isArray() && ic.size() >= 3 )
    {
        iconColor_ = MR::Color(
            uint8_t( ic[0].asInt() ), uint8_t( ic[1].asInt() ), uint8_t( ic[2].asInt() ),
            ic.size() > 3 ? uint8_t( ic[3].asInt() ) : uint8_t( 255 ) );
    }
}

void ButtonControl::draw( const ImVec2& parentRect )
{
    if ( hideCallback_ && hideCallback_() )
        return;

    const std::string label = s_tr( text_.c_str() ); // displayed label; text_ stays raw for the ImGui id

    std::string disabledReason;
    if ( enablementCallback_ )
    {
        disabledReason = enablementCallback_();

        if ( !disabledReason.empty() )
        {
            ImGui::BeginDisabled();
        }
    }
    bool press = false;
    if ( !icon_.empty() && iconColor_ )
    {
        // white pill + separately tinted icon + dark label (matches the drop-zone picker buttons)
        const ImVec2 size = { widthScaled( parentRect ), heightScaled( parentRect ) };
        press = drawIconPillButton(
            "##iconBtn_" + text_, size, icon_, scaleScreenPoint( iconSize_ ), iconColor_->getUInt32(), label );
    }
    else if ( !icon_.empty() )
    {
        // an svg, which the button paints as its caption; the layouts are read from the resources only, so no
        // account brings a png here
        const MR::Vector2f iconSize = MR::Vector2f( iconSize_, iconSizeY_.value_or( iconSize_ ) ) * MR::UI::scale();
        const MR::Vector2f buttonSize = { widthScaled( parentRect ), heightScaled( parentRect ) };
        const auto iconVAlign = textUnderIcon_ ? ImGuiHelpers::IconVAlign::Top : ImGuiHelpers::IconVAlign::Center;
        // The caption alone, which the button takes for its id too, as "##" + the caption: the autotests press the
        // button by that name (test_suite/tests/new_case.py), so nothing goes after the caption
        if ( value_ )
            press = SI::UI::buttonIconicUniqueSvg(
                SI::UI::ButtonType::Standard, icon_, iconSize, label.c_str(), buttonSize, *value_, ownValue_, nullptr,
                nullptr, iconVAlign );
        else
            press = ImGuiHelpers::buttonIconicSvg(
                icon_, iconSize, label.c_str(), buttonSize, nullptr, nullptr, {}, iconVAlign );
    }
    else
    {
        if ( value_ )
        {
            press = SI::UI::button(
                SI::UI::ButtonType::Standard, label.c_str(),
                { widthScaled( parentRect ), heightScaled( parentRect ) } );
        }
        else
        {
            press = ImGuiHelpers::button( label.c_str(), { widthScaled( parentRect ), heightScaled( parentRect ) } );
        }
    }
    if ( press && pressCallback_ )
        pressCallback_();

    if ( !disabledReason.empty() )
    {
        ImGui::EndDisabled();
        ImGuiHelpers::setDisabledTooltipIfHovered( disabledReason.c_str() );
    }
}

std::optional<float> ButtonControl::preferredWidthPx() const
{
    if ( text_.empty() )
        return std::nullopt;

    // Measure the localized label under this control's own style, so a fixed column grows to fit a
    // translation that is longer than the authored width instead of clipping it.
    auto withStyle = HelpersUI::WithStyle( style() );
    return ImGui::CalcTextSize( s_tr( text_.c_str() ).c_str() ).x + 2.f * ImGui::GetStyle().FramePadding.x;
}

void ButtonControl::setOnPress( std::function<void()> callback )
{
    pressCallback_ = callback;
}

void ButtonControl::setValueSource( int* value, int ownValue )
{
    value_ = value;
    ownValue_ = ownValue;
}

//------------------------------------------ CheckboxControl ----------
//

void CheckboxControl::readJson( const Json::Value& root )
{
    Control::readJson( root );
    setValueIfExists( checked_, root, Tags::Checked );
    setValueIfExists( text_, root, Tags::Text );
    if ( root["verticalAlign"].isString() )
    {
        const std::string v = root["verticalAlign"].asString();
        verticalAlign_ = v == "center" ? VerticalAlign::Center
            : v == "bottom"            ? VerticalAlign::Bottom
                                       : VerticalAlign::Top;
    }
}

void CheckboxControl::draw( const ImVec2& parentRect )
{
    if ( hideCallback_ && hideCallback_() )
        return;

    if ( verticalAlign_ != VerticalAlign::Top )
    {
        // Offset the box down to center- or bottom-align within the control's height.
        const float extra = heightScaled( parentRect ) - ImGui::GetFrameHeight();
        if ( extra > 0.f )
            ImGui::SetCursorPosY(
                ImGui::GetCursorPosY() + ( verticalAlign_ == VerticalAlign::Center ? extra * 0.5f : extra ) );
    }

    std::string disabledReason;
    if ( enablementCallback_ )
    {
        disabledReason = enablementCallback_();

        if ( !disabledReason.empty() )
        {
            ImGui::BeginDisabled();
        }
    }

    const std::string label = s_tr( text_.c_str() );
    if ( SI::UI::checkbox( label.c_str(), &checked_ ) )
    {
        if ( checkCallback_ )
            checkCallback_( checked_ );
    }
    if ( !disabledReason.empty() )
    {
        ImGui::EndDisabled();
        ImGuiHelpers::setDisabledTooltipIfHovered( disabledReason.c_str() );
    }
}

void CheckboxControl::setOnCheck( std::function<void( bool )> callback )
{
    checkCallback_ = callback;
}

//------------------------------------------ TextInputControl ----------
//
void TextInputControl::readJson( const Json::Value& root )
{
    Control::readJson( root );
    imguiId_ = fmt::format( "##TextInputControl_InputSeed{}", std::rand() );

    setValueIfExists( placeholder_, root, Tags::Placeholder );
    setValueIfExists( label_, root, Tags::Label );
    setValueIfExists( mobileTitle_, root, Tags::MobileTitle );
    setValueIfExists( editStyle_, root, Tags::EditStyle );

    // "<editStyle>Disabled", when the styles config defines it, restyles the frame while the input is
    // disabled: BeginDisabled only fades the frame, so a white background still reads as editable
    if ( !editStyle_.empty() && StyleManager::instance().getStyle( editStyle_ + "Disabled" ) )
        disabledEditStyle_ = editStyle_ + "Disabled";

    std::string alignment;
    setValueIfExists( alignment, root, Tags::Alignment );
    if ( !alignment.empty() )
    {
        if ( alignment == Tags::Left )
            labelAlignment_ = LabelAlignment::Left;
        if ( alignment == Tags::Right )
            labelAlignment_ = LabelAlignment::Right;
        if ( alignment == Tags::Top )
            labelAlignment_ = LabelAlignment::Top;
        if ( alignment == Tags::Bottom )
            labelAlignment_ = LabelAlignment::Bottom;
    }

    setValueIfExists( multiline_, root, Tags::Multiline );
    setValueIfExists( required_, root, Tags::Required );
    setValueIfExists( markRequiredInPlaceHolder_, root, Tags::MarkRequiredInPlaceHolder );
    if ( required_ )
        requiredMarkTexture_ = getRequiredMarkTexture();
}

void TextInputControl::draw( const ImVec2& parentRect )
{
    std::string disabledReason;
    if ( enablementCallback_ )
    {
        disabledReason = enablementCallback_();

        if ( !disabledReason.empty() )
        {
            ImGui::BeginDisabled();
        }
    }
    auto cursorPos = ImGui::GetCursorPos();

    ImVec2 textRect;
    ImVec2 textPos = cursorPos;
    ImVec2 totalControlSize = { widthScaled( parentRect ), heightScaled( parentRect ) };
    textRect = totalControlSize;
    auto innerSpacing = ImGui::GetStyle().ItemInnerSpacing;
    ImVec2 hSpace = { innerSpacing.x, 0.f };
    ImVec2 vSpace = { 0.f, 2 * innerSpacing.y };
    ImVec2 requiredMarkRect = { 0.f, 0.f };
    float markOffset = 0.f;
    if ( required_ )
        requiredMarkTexture_ = getRequiredMarkTexture(); // the scale may have changed since
    if ( required_ && requiredMarkTexture_ )
    {
        requiredMarkRect = {
            (float)requiredMarkTexture_->getImageWidth(), (float)requiredMarkTexture_->getImageHeight() };
        markOffset = scaleScreenPoint( 3.f );
    }

    if ( !label_.empty() )
    {
        ImVec2 labelRect = ImGui::CalcTextSize( label_.c_str() );
        ImVec2 labelPos;
        bool drawLabel = true;
        if ( required_ )
        {
            labelRect.x += markOffset + requiredMarkRect.x;
        }

        switch ( labelAlignment_ )
        {
        case HelpersUI::TextInputControl::Left:
            {
                labelPos = cursorPos;
                textPos = labelPos + ImVec2( labelRect.x, 0.f ) + hSpace;
                textRect = { totalControlSize.x - labelRect.x - hSpace.x, totalControlSize.y };
            }
            break;
        case HelpersUI::TextInputControl::Right:
            {
                labelPos = cursorPos + ImVec2( totalControlSize.x, 0.f ) - ImVec2( labelRect.x, 0.f );
                textPos = cursorPos;
                textRect = { totalControlSize.x - labelRect.x - hSpace.x, totalControlSize.y };
            }
            break;
        case HelpersUI::TextInputControl::Top:
            {
                labelPos = cursorPos;
                textPos = labelPos + vSpace + ImVec2( 0.f, labelRect.y );
                textRect = { totalControlSize.x, totalControlSize.y - labelRect.y - 2 * vSpace.y };
            }
            break;
        case HelpersUI::TextInputControl::Bottom:
            {
                textPos = cursorPos;
                textRect = { totalControlSize.x, totalControlSize.y - labelRect.y - vSpace.y };

                labelPos = textPos + ImVec2( 0.f, textRect.y ) + labelRect.y + vSpace;
            }
            break;
        default:
            labelPos = cursorPos;
            textPos = cursorPos;
            textRect = totalControlSize;
            drawLabel = false;
            break;
        }

        if ( drawLabel )
        {
            if ( required_ && requiredMarkTexture_ )
            {
                ImGui::Image( requiredMarkTexture_->getImTextureId(), requiredMarkRect, { 0, 1 }, { 1, 0 } );
                labelPos.x += markOffset + requiredMarkRect.x;
            }
            ImGui::SetCursorPos( labelPos );
            ImGui::Text( "%s", label_.c_str() );
        }
    }

    ImGuiInputTextFlags flags = 0;
    if ( filterCallback_ )
        flags |= ImGuiInputTextFlags_CallbackCharFilter;

    ImGui::SetCursorPos( textPos );

    {
        auto withStyle = HelpersUI::WithStyle( editStyle_ );
        auto withDisabledStyle = HelpersUI::WithStyle( disabledReason.empty() ? std::string() : disabledEditStyle_ );

        const auto cursorPosBefore = ImGui::GetCursorPos(); // ImGui::GetIO().WantCaptureKeyboard
        const bool isFocused = ImGui::GetCurrentWindow()->GetID( imguiId_.c_str() ) == ImGui::GetActiveID();
        const std::string placeholderStr = s_tr( placeholder_.c_str() );
        const char* placeholder = isFocused ? nullptr : placeholderStr.c_str();

        // Modal title on mobile: explicit `mobileTitle` from JSON wins so the
        // caller can name the field ("Case Name", "Patient") without altering
        // the inline layout (label_ would render inline next to the input, and
        // placeholder_ is the hint inside it — neither is the right label for
        // a modal heading). If unset, fall back to label_, then placeholder_.
        //
        // Wrapped in s_tr so the value from JSON is looked up in the locale
        // catalog at display time. xgettext does not scan JSON files, so the
        // English source strings must be seeded into the catalog separately
        // (via `_t("...")` markers in the plugin that owns the layout — see
        // NewCasePlugin.cpp for the seeding pattern).
        const std::string mobileTitleRaw =
            !mobileTitle_.empty() ? mobileTitle_ : ( !label_.empty() ? label_ : placeholder_ );
        const std::string mobileTitle = s_tr( mobileTitleRaw.c_str() );

        if ( multiline_ )
        {
            SI::UI::multilineInputWithMobileKeyboard(
                imguiId_.c_str(), placeholder, text_, textRect, flags, mobileTitle,
                TextInputControl::filterTextCallback_, this );
        }
        else
        {
            SI::UI::inputWithMobileKeyboard(
                imguiId_.c_str(), placeholder, text_, textRect, flags, mobileTitle,
                TextInputControl::filterTextCallback_, this );
        }

        if ( ImGui::IsItemActive() ) // the soft wash of the brand outlines a field being typed in
        {
            ImGui::GetWindowDrawList()->AddRect(
                ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                SI::UI::styleColor( cFocusOutlineStyle, ImGuiCol_Border ).getUInt32(), scaleScreenPoint( 6.f ), 0,
                scaleScreenPoint( 1.5f ) );
        }

        if ( !bool( flags & ( ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_Password ) ) )
        {
            std::optional<std::string> valueOverride = MR::UI::TestEngine::createValue( imguiId_, text_ );
            if ( valueOverride )
            {
                setText( valueOverride.value() );
                MR::UI::detail::markItemEdited( ImGui::GetID( imguiId_.c_str() ) );
            }
        }

        if ( text_.empty() && required_ && markRequiredInPlaceHolder_ && requiredMarkTexture_ && ( !isFocused ) )
        {
            const auto markPosX =
                ImGui::CalcTextSize( placeholder_.c_str() ).x + ImGui::GetStyle().FramePadding.x + markOffset;

            ImGui::SetCursorPos( addVec( cursorPosBefore, { markPosX, ImGui::GetStyle().FramePadding.y } ) );

            ImGui::Image( requiredMarkTexture_->getImTextureId(), requiredMarkRect, { 0, 1 }, { 1, 0 } );

            ImGui::Dummy( ImVec2( 0, 0 ) );
        }
    }
    if ( !disabledReason.empty() )
    {
        ImGui::EndDisabled();
        ImGuiHelpers::setDisabledTooltipIfHovered( disabledReason.c_str() );
    }
}

void TextInputControl::setFilter( std::function<bool( ImWchar )> callback )
{
    filterCallback_ = std::move( callback );
}

std::string TextInputControl::getText() const
{
    return text_;
}

void TextInputControl::setText( const std::string& text )
{
    text_ = text;
}

int TextInputControl::filterTextCallback_( ImGuiInputTextCallbackData* data )
{
    if ( !data || data->EventFlag != ImGuiInputTextFlags_CallbackCharFilter )
        return 0;

    if ( const auto* self = static_cast<TextInputControl*>( data->UserData );
         self && self->filterCallback_ && self->filterCallback_( data->EventChar ) )
    {
        return 1;
    }

    return 0;
}

std::string TextInputControl::getImguiID() const
{
    return this->imguiId_;
}

//------------------------------------------ CloseButtonControl ----------
//
void CloseButtonControl::draw( const ImVec2& /*parentRect*/ )
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const ImGuiID id = window->GetID( "SomeButtonID##CloseButton" );

    // position in absolute coordinates !!!
    auto dialogPos = ImGui::GetWindowPos();

    ImVec2 pos = ImGui::GetCursorPos();
    pos = addVec( dialogPos, pos );
    if ( ImGui::CloseButton( id, pos ) )
    {
        if ( pressCallback_ )
            pressCallback_();
    }
    ImGui::Dummy( ImVec2( 0, 0 ) );
}

//------------------------------------------ ScrollAreaControl ----------
//
void ScrollAreaControl::readJson( const Json::Value& root )
{
    Control::readJson( root );

    // embed into nested area
    if ( root[Tags::Controls] )
    {
        auto& controlsNode = root[Tags::Controls];

        if ( controlsNode.isArray() )
        {
            for ( Json::Value::ArrayIndex i = 0; i < controlsNode.size(); ++i )
                initNested( controlsNode[i] );
        }
    }
    imguiId_ = fmt::format( "ScrollAreaControl##ScrollSeed{}", std::rand() );
}

void ScrollAreaControl::draw( const ImVec2& parentRect )
{
    // for internal calculations we are using sizing, sew in json
    ImVec2 winSize = { width( parentRect ), height( parentRect ) };

    // A window-relative height turns negative once the window gets short enough, and ImGui reads a
    // negative child size as "fill minus that much", laying the content out in nonsense. Nothing useful
    // fits in a sliver anyway, so skip the area and leave whatever surrounds it intact.
    constexpr float cMinUsefulHeight = 32.f; // unscaled px
    if ( winSize.x <= 0.f || winSize.y < cMinUsefulHeight )
        return;

    // but into ImGui we are passing always scaled values, e.g. multiplied for DPI awarness modifier
    ImVec2 winSizeScaled = { scaleScreenPoint( winSize.x ), scaleScreenPoint( winSize.y ) };
    ImGui::SetNextWindowSize( winSizeScaled );
    ImGui::SetNextWindowSizeConstraints( winSizeScaled, ImVec2( -1, -1 ) );
    ImGui::SetNextWindowBgAlpha( 0.0f );

    ImGui::BeginChild( imguiId_.c_str(), winSizeScaled, ImGuiChildFlags_NavFlattened );

    // The window keeps the size of the visible area, while children are laid out against contentRect:
    // how far they actually drew last frame, so a cramped area scrolls and a roomy one does not.
    const ImVec2 contentRect = { winSize.x, std::max( winSize.y, drawnByChildrenPx_ / MR::UI::scale() ) };
    drawNested( contentRect );

    // Measure the children alone, before the claim below joins the window content: reading back a value
    // that includes our own claim would grow it by the item spacing every frame.
    const auto* window = ImGui::GetCurrentWindow();
    drawnByChildrenPx_ = window->DC.CursorMaxPos.y - window->DC.CursorStartPos.y;

    // Children positioned by y and painted as draw-list rects (card backgrounds) leave no ImGui item,
    // so claim the content rect explicitly - otherwise the window sees nothing to scroll. Only when it
    // exceeds the visible area: claiming an equal height still yields a scrollbar, by the item spacing.
    if ( contentRect.y > winSize.y )
        ImGui::SetCursorPosY( std::max( ImGui::GetCursorPosY(), scaleScreenPoint( contentRect.y ) ) );
    ImGui::Dummy( ImVec2( 0, 0 ) );
    ImGui::EndChild();
}

//------------------------------------------ HorizontalContainer ----------
//
void HorizontalContainer::draw( const ImVec2& parentRect )
{
    ScrollAreaControl::draw( parentRect );
}

void HorizontalContainer::drawNested( const ImVec2& rect )
{
    frameCursorPos_ = ImGui::GetCursorPos(); // have to save to keep vertical cursor alignment
    Control::drawNested( rect );
}

void HorizontalContainer::setChildControlPosition( const std::shared_ptr<Control>& control, const ImVec2& ownRect )
{
    // because HorizontalContainer is an container, parentRect passed here is a rectangle of the properly container
    // thus, it named ownRect
    // Assume that calculation insode this function will be in unscaled mode
    // Thus, have to downscale parameters came from ImGUI side
    const float menuScaling = MR::UI::scale();
    float spacing = ImGui::GetStyle().ItemSpacing.x / menuScaling;
    ImVec2 padding = { ImGui::GetStyle().FramePadding.x / menuScaling, ImGui::GetStyle().FramePadding.y / menuScaling };
    float offset = padding.x;

    float usefullSize = ownRect.x - 2 * padding.x;
    size_t resizableControlsCount = controls_.size();
    int spacings = 0;
    for ( auto& childControl : controls_ )
    {
        if ( childControl.second->layoutWidth > 0.f )
        {
            usefullSize -= childControl.second->width( ownRect );
            resizableControlsCount--;
        }
        spacings++;
    }
    if ( !controls_.empty() && spacings > 0 )
        spacings--;

    float recaluculatedSpacing = spacing;
    float resizableControlsWidth = 0.f;
    if ( resizableControlsCount == 0 )
    {
        // ajust spacing
        recaluculatedSpacing = ( spacings > 0 ) ? usefullSize / spacings : 0.f;
    }
    else
    {
        // ajust nested controls width
        resizableControlsWidth = ( usefullSize - spacings * spacing ) / resizableControlsCount;
    }

    for ( auto& childControl : controls_ )
    {
        if ( childControl.second == control )
        {
            break;
        }

        if ( childControl.second->layoutWidth > 0.f )
            offset += childControl.second->width( ownRect );
        else
            offset += resizableControlsWidth;

        offset += recaluculatedSpacing;
    }

    ImGui::SetCursorPos( ImVec2( frameCursorPos_.x + scaleScreenPoint( offset ), frameCursorPos_.y ) );

    if ( control->layoutWidth > 0.f )
    {
        ImGui::SetNextItemWidth( control->widthScaled( ownRect ) );
    }
    else
    {
        ImGui::SetNextItemWidth( scaleScreenPoint( resizableControlsWidth ) );
        control->setOutWidthControl(
            [resizableControlsWidth]( const ImVec2& /*parentRect*/ )
            { return resizableControlsWidth; } ); // control expects unscaled, "normal-dpi" value
    }
}

//------------------------------------------ ImageControl ----------
//
void ImageControl::readJson( const Json::Value& root )
{
    Control::readJson( root );

    initialLayoutWidth_ = layoutWidth;
    initialLayoutHeight_ = layoutHeight;

    if ( root[Tags::Texture] )
    {
        std::string textureName = root[Tags::Texture].asString();
        if ( textureName.ends_with( ".svg" ) )
        {
            svgTexturePath_ = ImGuiHelpers::getSvgFileByNameFromResource( PathUtils::stringToPath( textureName ) );
            loadSvg();
        }
        else
        {
            // A picture other than svg lies in resource/png. A bare name, which used to point at a png icon of the
            // ribbon set, is read as a png of that folder, so a layout of an account that still writes one keeps it
            std::filesystem::path pngName = PathUtils::stringToPath( textureName );
            if ( !pngName.has_extension() )
                pngName += ".png";
            texture_ = ImGuiHelpers::loadImGuiImage( ImGuiHelpers::getPngFileByNameFromResource( pngName ) );

            // special case for image - if width or height are not presented, take it from the texture
            if ( !root[Tags::Width] && texture_ )
            {
                layoutWidth = (float)texture_->getImageWidth();
                widthImpl_ = &ImageControl::planeWidth_;
            }
            if ( !root[Tags::Height] && texture_ )
            {
                layoutHeight = (float)texture_->getImageHeight();
                heightImpl_ = &ImageControl::planeHeight_;
            }
        }
    }
}

void ImageControl::loadSvg()
{
    if ( svgTexturePath_.empty() )
        return;

    const float menuScaling = MR::UI::scale();
    if ( svgScaling_ == menuScaling )
        return;

    // we load svg with current scale
    layoutWidth = initialLayoutWidth_;
    layoutHeight = initialLayoutHeight_;

    const auto path = svgTexturePath_;
    const auto size = ImGuiHelpers::getSVGNativeSize( path );
    if ( size )
    {
        if ( layoutWidth <= 0.f )
            layoutWidth = size->x;
        if ( layoutHeight <= 0.f )
            layoutHeight = size->y;

        texture_ = ImGuiHelpers::loadSVG(
            path, static_cast<size_t>( layoutWidth * menuScaling ), static_cast<size_t>( layoutHeight * menuScaling ) );
    }

    widthImpl_ = &ImageControl::planeWidth_;
    heightImpl_ = &ImageControl::planeHeight_;

    // we load svg with current scale save layout height and width without scaling
    svgScaling_ = menuScaling;
}

void ImageControl::draw( const ImVec2& parentRect )
{
    loadSvg();
    if ( texture_ )
    {
        const float menuScaling = MR::UI::scale();

        ImVec2 imageSize = { widthScaled( parentRect ), heightScaled( parentRect ) };
        if ( parentRect.x > 0.f && imageSize.x > parentRect.x * menuScaling )
            imageSize.x = parentRect.x * menuScaling;

        // TODO: texture must not be scaled.
        // Instead it must be generated of required size from svg . Code looks suspicious here.
        ImGui::Image( texture_->getImTextureId(), imageSize, { 0, 1 }, { 1, 0 } );
    }
}

//------------------------------------------ TableContainerControl ----------
//
void TableContainerControl::readJson( const Json::Value& root )
{
    ScrollAreaControl::readJson( root );

    setValueIfExists( columns_, root, Tags::Columns );

    if ( root[Tags::CellPadding] )
    {
        auto& cellPaddingNode = root[Tags::CellPadding];
        if ( cellPaddingNode.isObject() )
        {
            if ( cellPaddingNode["x"] )
                cellPaddingX_ = cellPaddingNode["x"].asFloat();
            if ( cellPaddingNode["y"] )
                cellPaddingY_ = cellPaddingNode["y"].asFloat();
        }
    }
    if ( root[Tags::ColumsWidths] )
        MLHelpers::JsonReflection::deserializeObject( columsWidths_, root[Tags::ColumsWidths] );
}

void TableContainerControl::draw( const ImVec2& parentRect )
{
    int columns = columns_;
    // In a single-row table a collapsed control frees its column. In a multi-row one the draw loop
    // below skips its whole row instead, so the column count must stay as authored.
    if ( controls_.size() <= columns_ )
    {
        for ( const auto& control : controls_ )
        {
            if ( control.second->isCollapsed() )
            {
                columns--;
            }
        }
        if ( !columns )
        {
            return;
        }
    }
    std::string disabledReason;
    if ( enablementCallback_ )
    {
        disabledReason = enablementCallback_();

        if ( !disabledReason.empty() )
        {
            ImGui::BeginDisabled();
        }
    }

    if ( guiId_.empty() )
        guiId_ = fmt::format( "#table_{}", std::rand() );

    drawBackground_( parentRect ); // rounded "card" behind the whole container, when configured

    const auto& style = ImGui::GetStyle();

    const float menuScaling = MR::UI::scale();

    const auto padding = style.CellPadding;
    ImGui::PushStyleVar(
        ImGuiStyleVar_CellPadding,
        { cellPaddingX_ ? cellPaddingX_.value() * menuScaling : padding.x,
          cellPaddingY_ ? cellPaddingY_.value() * menuScaling : padding.y } );

    if ( ImGui::BeginTable(
             guiId_.c_str(), columns,
             ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_PadOuterX, // | ImGuiTableFlags_Borders,
             { widthScaled( parentRect ), 0.f } ) )
    {
        // Horizontal cell padding actually pushed above (per side), used to size fixed columns.
        const float cellPadX = cellPaddingX_ ? cellPaddingX_.value() * menuScaling : style.CellPadding.x;

        for ( size_t index = 0; index < columns_; ++index )
        {
            if ( !controls_[index].second->isCollapsed() )
            {
                if ( index < columsWidths_.size() && columsWidths_[index] )
                {
                    // The JSON width is a minimum; grow the column to fit its widest control (e.g. a
                    // localized label) so longer translated text is not clipped or overlapped by the
                    // next column.
                    float widthPx = *columsWidths_[index] * menuScaling;
                    for ( size_t row = index; row < controls_.size(); row += columns_ )
                    {
                        if ( controls_[row].second->isCollapsed() )
                            continue;
                        // preferredWidthPx() measures under the control's own style (font).
                        if ( const auto pref = controls_[row].second->preferredWidthPx() )
                            widthPx = std::max( widthPx, *pref + 2.f * cellPadX );
                    }
                    ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, widthPx );
                }
                else
                    ImGui::TableSetupColumn( "" );
            }
        }

        int colum = 0;
        for ( const auto& control : controls_ )
        {
            if ( control.second->isCollapsed() )
            {
                continue;
            }
            if ( colum == columns )
            {
                colum = 0;
                ImGui::TableNextRow();
            }
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth( -FLT_MIN );
            ++colum;
            const auto availRegionX = ImGui::GetContentRegionAvail().x / menuScaling;

            auto withStyle = HelpersUI::WithStyle( control.second->style() );

            control.second->draw( { availRegionX, 0.f } );
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleVar( 1 );

    if ( !disabledReason.empty() )
    {
        ImGui::EndDisabled();
        ImGuiHelpers::setDisabledTooltipIfHovered( disabledReason.c_str() );
    }
}

//------------------------------------------ SeparatorControl ----------
//
void SeparatorControl::readJson( const Json::Value& root )
{
    Control::readJson( root );
    setValueIfExists( text_, root, Tags::Text );
    setValueIfExists( aligment_, root, Tags::Alignment );
}

void SeparatorControl::draw( const ImVec2& /*parentRect*/ )
{
    if ( hideCallback_ && hideCallback_() )
        return;

    ImGui::PushStyleColor( ImGuiCol_Separator, ImGui::GetStyle().Colors[ImGuiCol_Border] );
    if ( text_.empty() )
        ImGui::Separator();
    else
    {
        const auto currentTextAlign = ImGui::GetStyle().SeparatorTextAlign;
        const auto currentTextBorderSize = ImGui::GetStyle().SeparatorTextBorderSize;
        const auto currentTextPadding = ImGui::GetStyle().SeparatorTextPadding;
        if ( aligment_ == Tags::Left )
        {
            ImGui::GetStyle().SeparatorTextAlign = { 0.f, 0.5f };
            ImGui::GetStyle().SeparatorTextPadding = { 0.f, 0.0f };
        }
        else if ( aligment_ == Tags::Right )
        {
            ImGui::GetStyle().SeparatorTextAlign = { 1.0f, 0.5f };
            ImGui::GetStyle().SeparatorTextPadding = { 0.f, 0.0f };
        }
        else
        {
            // centered
            ImGui::GetStyle().SeparatorTextAlign = { 0.5f, 0.5f };
        }

        ImGui::GetStyle().SeparatorTextBorderSize = 1;
        ImGui::SeparatorText( text_.c_str() );
        ImGui::GetStyle().SeparatorTextAlign = currentTextAlign;
        ImGui::GetStyle().SeparatorTextBorderSize = currentTextBorderSize;
        ImGui::GetStyle().SeparatorTextPadding = currentTextPadding;
    }

    ImGui::PopStyleColor( 1 );
}

} // namespace HelpersUI

// #pragma optimize( "", on )
