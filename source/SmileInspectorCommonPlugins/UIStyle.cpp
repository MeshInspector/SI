#include "UIStyle.h"

#include "UIUtils.h"

namespace HelpersUI
{

void Style::in()
{
    // set imgui colors
    for ( const auto& [key, color] : imguiColorMap_ )
        ImGui::PushStyleColor( key, ColorPalette::colorOf( color ).getUInt32() );

    // set imgui parameters
    imguiStyleOldValues_.clear();
    for ( const auto& [parameter, newValue] : imguiStyleValues_ )
    {
        float* floatStyleValue = getStyleParameterFloatReference( parameter );
        if ( floatStyleValue )
        {
            imguiStyleOldValues_[parameter].valueType = ImGUIParameter::Type::_float;
            imguiStyleOldValues_[parameter].value.floatVal = *floatStyleValue;
            *floatStyleValue = newValue.value.floatVal;
        }

        bool* boolStyleValue = getStyleParameterBoolReference( parameter );
        if ( boolStyleValue )
        {
            imguiStyleOldValues_[parameter].valueType = ImGUIParameter::Type::_bool;
            imguiStyleOldValues_[parameter].value.boolVal = *boolStyleValue;
            *boolStyleValue = newValue.value.boolVal;
        }

        ImVec2* vectorStyleValue = getStyleParameterVecReference( parameter );
        if ( vectorStyleValue )
        {
            imguiStyleOldValues_[parameter].valueType = ImGUIParameter::Type::_ImVec2;
            imguiStyleOldValues_[parameter].value.imvecVal = *vectorStyleValue;
            *vectorStyleValue = newValue.value.imvecVal;
        }
    }

    const float menuScaling = MR::UI::scale();
    for ( const auto& [parameter, newValue] : imguiStyleValuesSupportedScaling_ )
    {
        float* floatStyleValue = getStyleParameterFloatReference( parameter );
        if ( floatStyleValue )
        {
            imguiStyleOldValues_[parameter].valueType = ImGUIParameter::Type::_float;
            imguiStyleOldValues_[parameter].value.floatVal = *floatStyleValue;
            *floatStyleValue = newValue.value.floatVal * menuScaling;
        }
        ImVec2* vectorStyleValue = getStyleParameterVecReference( parameter );
        if ( vectorStyleValue )
        {
            imguiStyleOldValues_[parameter].valueType = ImGUIParameter::Type::_ImVec2;
            imguiStyleOldValues_[parameter].value.imvecVal = *vectorStyleValue;
            *vectorStyleValue = { newValue.value.imvecVal.x * menuScaling, newValue.value.imvecVal.y * menuScaling };
        }
    }

    // ribbon colors
    ribbonOldColorMap_.clear();
    for ( const auto& [parameter, newColor] : ribbonColorMap_ )
    {
        ribbonOldColorMap_[parameter] = MR::ColorTheme::getRibbonColor( parameter );
        MR::ColorTheme::setRibbonColor( ColorPalette::colorOf( newColor ), parameter );
    }

    // fonts
    if ( font.has_value() )
    {
        auto* loadedFont = MR::RibbonFontManager::getFontByTypeStatic( font.value() );
        // FontSize is in logical units (like the font's own size); ImGui applies DPI scaling itself
        ImGui::PushFont( loadedFont, fontSize ? *fontSize : 0.f /*keep current size*/ );
    }
}

void Style::out()
{
    // restore imgui colors
    ImGui::PopStyleColor( (int)imguiColorMap_.size() );

    // restore parameters
    for ( const auto& [parameter, oldValue] : imguiStyleOldValues_ )
    {
        if ( oldValue.valueType == ImGUIParameter::Type::_ImVec2 )
        {
            ImVec2* styleValue = getStyleParameterVecReference( parameter );
            if ( styleValue )
                *styleValue = oldValue.value.imvecVal;
        }
        if ( oldValue.valueType == ImGUIParameter::Type::_float )
        {
            float* styleValue = getStyleParameterFloatReference( parameter );
            if ( styleValue )
                *styleValue = oldValue.value.floatVal;
        }

        if ( oldValue.valueType == ImGUIParameter::Type::_bool )
        {
            bool* styleValue = getStyleParameterBoolReference( parameter );
            if ( styleValue )
                *styleValue = oldValue.value.boolVal;
        }
    }
    imguiStyleOldValues_.clear();

    // restore ribbon colors
    for ( const auto& [parameter, oldColor] : ribbonOldColorMap_ )
        MR::ColorTheme::setRibbonColor( oldColor, parameter );
    ribbonOldColorMap_.clear();

    // fonts
    if ( font.has_value() )
    {
        ImGui::PopFont();
    }
}

void Style::readJson( const Json::Value& root )
{
    static auto checkFloat = []( const std::string& value )
    {
        return value.find( '.' ) != std::string::npos;
    };
    // A colour spelled out in the json. The named spellings are read before this one, by the palette.
    static auto readSpelledOutColor = []( const Json::Value& root )
    {
        if ( root.size() == 3 ) // rgb only
        {
            // remove this code when we will save all colors as 3 or 4 uint8
            if ( checkFloat( root[0].asString() ) || checkFloat( root[1].asString() ) ||
                 checkFloat( root[2].asString() ) )
            {
                MR::Vector3f colorVec;
                MLHelpers::JsonReflection::deserializeObject( colorVec, root );
                return MR::Color( colorVec );
            }
            return MLHelpers::JsonReflection::deserializeObject<MR::Color>( root );
        }
        else if ( root.size() == 4 ) // with alpha
        {
            // remove this code when we will save all colors as 3 or 4 uint8
            if ( checkFloat( root[0].asString() ) || checkFloat( root[1].asString() ) ||
                 checkFloat( root[2].asString() ) || checkFloat( root[3].asString() ) )
            {
                MR::Vector4f colorVec;
                MLHelpers::JsonReflection::deserializeObject( colorVec, root );
                return MR::Color( colorVec );
            }
            return MLHelpers::JsonReflection::deserializeObject<MR::Color>( root );
        }
        return MR::Color::white(); // default
    };

    // A colour of a style: a name of the palette or of the theme, or the colour itself.
    static auto readColor = []( const Json::Value& root )
    {
        if ( const auto named = ColorPalette::spelling( root ); named && !named->name.empty() )
            return *named;
        return ColorPalette::Spelling{ .color = readSpelledOutColor( root ) };
    };

    // Both a colour written out and a name of one; only a number is neither.
    static auto isColor = []( const Json::Value& root )
    {
        return root.isArray() || root.isString() || root.isObject();
    };

    for ( const auto& member : root.getMemberNames() )
    {
        // test imgui colors
        auto iter = imguiColorKeyMap.find( member );
        if ( iter != imguiColorKeyMap.end() )
        {
            if ( isColor( root[member] ) )
                imguiColorMap_[iter->second] = readColor( root[member] );
        }

        if ( std::find( ourColorKeyMap.begin(), ourColorKeyMap.end(), member ) != ourColorKeyMap.end() &&
             isColor( root[member] ) )
            ourColorMap_[member] = readColor( root[member] );

        // test Imgui style parameters
        if ( std::find( imguiStyleParamKeyMap.begin(), imguiStyleParamKeyMap.end(), member ) !=
             imguiStyleParamKeyMap.end() )
        {
            if ( root[member].isDouble() )
            {
                imguiStyleValues_[member].valueType = ImGUIParameter::Type::_float;
                imguiStyleValues_[member].value.floatVal = root[member].asFloat();
            }
            else if ( root[member].isInt() )
            {
                imguiStyleValues_[member].valueType = ImGUIParameter::Type::_float;
                imguiStyleValues_[member].value.floatVal = (float)root[member].asInt();
            }
            else if ( root[member].isBool() )
            {
                imguiStyleValues_[member].valueType = ImGUIParameter::Type::_bool;
                imguiStyleValues_[member].value.boolVal = root[member].asBool();
            }
            else if ( root[member].isArray() )
            {
                imguiStyleValues_[member].valueType = ImGUIParameter::Type::_ImVec2;
                imguiStyleValues_[member].value.imvecVal.x = root[member][0].asFloat();
                imguiStyleValues_[member].value.imvecVal.y = root[member][1].asFloat();
            }
        }
        if ( std::find(
                 imguiStyleParamKeyMapSupportScaling.begin(), imguiStyleParamKeyMapSupportScaling.end(), member ) !=
             imguiStyleParamKeyMapSupportScaling.end() )
        {
            if ( root[member].isDouble() )
            {
                imguiStyleValuesSupportedScaling_[member].valueType = ImGUIParameter::Type::_float;
                imguiStyleValuesSupportedScaling_[member].value.floatVal = root[member].asFloat();
            }
            else if ( root[member].isInt() )
            {
                imguiStyleValuesSupportedScaling_[member].valueType = ImGUIParameter::Type::_float;
                imguiStyleValuesSupportedScaling_[member].value.floatVal = (float)root[member].asInt();
            }
            else if ( root[member].isArray() )
            {
                imguiStyleValuesSupportedScaling_[member].valueType = ImGUIParameter::Type::_ImVec2;
                imguiStyleValuesSupportedScaling_[member].value.imvecVal.x = root[member][0].asFloat();
                imguiStyleValuesSupportedScaling_[member].value.imvecVal.y = root[member][1].asFloat();
            }
        }

        // test MR Ribbon colors
        auto ribbonIter = ribbonColorKeyMap.find( member );
        if ( ribbonIter != ribbonColorKeyMap.end() )
        {
            if ( isColor( root[member] ) )
                ribbonColorMap_[ribbonIter->second] = readColor( root[member] );
        }

        if ( root["Font"] && root["Font"].isString() )
        {
            std::string fontEncoded = root["Font"].asString();
            auto fontIter = fontsKeyMap.find( fontEncoded );
            if ( fontIter != fontsKeyMap.end() )
            {
                font = fontIter->second;
            }
            else
            {
                Logs::warn( "Unknown font type: {}", fontEncoded );
            }
        }

        if ( root["FontSize"] && root["FontSize"].isNumeric() )
            fontSize = root["FontSize"].asFloat();
    };
}

float* Style::getStyleParameterFloatReference( const std::string& parameter )
{
    if ( parameter == "FrameRounding" )
        return &( ImGui::GetStyle().FrameRounding );
    if ( parameter == "FrameBorderSize" )
        return &( ImGui::GetStyle().FrameBorderSize );
    if ( parameter == "WindowRounding" )
        return &( ImGui::GetStyle().WindowRounding );
    if ( parameter == "WindowBorderSize" )
        return &( ImGui::GetStyle().WindowBorderSize );
    if ( parameter == "PopupBorderSize" )
        return &( ImGui::GetStyle().PopupBorderSize );
    if ( parameter == "DisabledAlpha" )
        return &( ImGui::GetStyle().DisabledAlpha );
    if ( parameter == "GrabRounding" )
        return &( ImGui::GetStyle().GrabRounding );
    if ( parameter == "GrabMinSize" )
        return &( ImGui::GetStyle().GrabMinSize );
    if ( parameter == "PopupRounding" )
        return &( ImGui::GetStyle().PopupRounding );
    // the thickness of the line under a tab bar, which SI::UI::endTabBar draws rather than ImGui
    if ( parameter == "TabBarBorderSize" )
        return &( ImGui::GetStyle().TabBarBorderSize );

    return nullptr;
};

bool* Style::getStyleParameterBoolReference( const std::string& /*parameter*/ )
{
    return nullptr;
};

ImVec2* Style::getStyleParameterVecReference( const std::string& parameter )
{
    if ( parameter == "ItemInnerSpacing" )
        return &( ImGui::GetStyle().ItemInnerSpacing );
    if ( parameter == "FramePadding" )
        return &( ImGui::GetStyle().FramePadding );
    if ( parameter == "ItemSpacing" )
        return &( ImGui::GetStyle().ItemSpacing );
    if ( parameter == "WindowPadding" )
        return &( ImGui::GetStyle().WindowPadding );
    if ( parameter == "CellPadding" )
        return &( ImGui::GetStyle().CellPadding );

    return nullptr;
};

std::optional<MR::Color> Style::tryGetImGuiColor( ImGuiCol_ col ) const
{
    auto it = imguiColorMap_.find( col );
    if ( it == imguiColorMap_.end() )
        return std::nullopt;
    return ColorPalette::colorOf( it->second );
}

std::optional<float> Style::tryGetStyleParam( const std::string& parameter ) const
{
    for ( const auto* values : { &imguiStyleValues_, &imguiStyleValuesSupportedScaling_ } )
    {
        const auto it = values->find( parameter );
        if ( it != values->end() && it->second.valueType == ImGUIParameter::Type::_float )
            return it->second.value.floatVal;
    }
    return std::nullopt;
}

std::optional<float> Style::tryGetStyleParamScaled( const std::string& parameter ) const
{
    const auto value = tryGetStyleParam( parameter );
    if ( !value )
        return std::nullopt;

    const bool scales = imguiStyleValuesSupportedScaling_.contains( parameter );
    return scales ? *value * MR::UI::scale() : *value;
}

std::optional<MR::Color> Style::tryGetIconColor() const
{
    return tryGetOurColor( iconColorKey );
}

std::optional<MR::Color> Style::tryGetOurColor( const std::string& key ) const
{
    const auto it = ourColorMap_.find( key );
    if ( it == ourColorMap_.end() )
        return std::nullopt;
    return ColorPalette::colorOf( it->second );
}

} // namespace HelpersUI
