#pragma once

#include "Utils/Reflection.h"

namespace DebugImGuiReflection
{

template <typename T>
using remove_cvref_t = std::remove_cv_t<std::remove_reference_t<T>>;

template <typename T>
inline constexpr bool is_std_string_v = std::is_same_v<remove_cvref_t<T>, std::string>;

template <typename T>
inline constexpr bool is_c_string_v =
    std::is_same_v<remove_cvref_t<T>, const char*> || std::is_same_v<remove_cvref_t<T>, char*>;

template <typename T>
bool DrawLeafEditor( const char* label, T& value )
{
    using U = remove_cvref_t<T>;

    if constexpr ( std::is_same_v<U, bool> )
    {
        return ImGui::Checkbox( label, &value );
    }
    else if constexpr ( std::is_same_v<U, float> )
    {
        return ImGui::InputFloat( label, &value );
    }
    else if constexpr ( std::is_same_v<U, double> )
    {
        return ImGui::InputDouble( label, &value );
    }
    else if constexpr ( std::is_same_v<U, int> )
    {
        return ImGui::InputInt( label, &value );
    }
    else if constexpr ( std::is_same_v<U, unsigned> )
    {
        int tmp = static_cast<int>( value );
        bool changed = ImGui::InputInt( label, &tmp );
        if ( changed )
        {
            if ( tmp < 0 )
                tmp = 0;
            value = static_cast<unsigned>( tmp );
        }
        return changed;
    }
    else if constexpr (
        std::is_same_v<U, std::int8_t> || std::is_same_v<U, std::int16_t> || std::is_same_v<U, std::int32_t> )
    {
        int tmp = static_cast<int>( value );
        bool changed = ImGui::InputInt( label, &tmp );
        if ( changed )
            value = static_cast<U>( tmp );
        return changed;
    }
    else if constexpr (
        std::is_same_v<U, std::uint8_t> || std::is_same_v<U, std::uint16_t> || std::is_same_v<U, std::uint32_t> )
    {
        int tmp = static_cast<int>( value );
        bool changed = ImGui::InputInt( label, &tmp );
        if ( changed )
        {
            if ( tmp < 0 )
                tmp = 0;
            value = static_cast<U>( tmp );
        }
        return changed;
    }
    else if constexpr ( std::is_same_v<U, std::int64_t> )
    {
        long long tmp = static_cast<long long>( value );
        bool changed = ImGui::InputScalar( label, ImGuiDataType_S64, &tmp );
        if ( changed )
            value = static_cast<U>( tmp );
        return changed;
    }
    else if constexpr ( std::is_same_v<U, std::uint64_t> )
    {
        unsigned long long tmp = static_cast<unsigned long long>( value );
        bool changed = ImGui::InputScalar( label, ImGuiDataType_U64, &tmp );
        if ( changed )
            value = static_cast<U>( tmp );
        return changed;
    }
    else if constexpr ( std::is_enum_v<U> )
    {
        using Under = std::underlying_type_t<U>;
        Under tmp = static_cast<Under>( value );
        bool changed = false;

        if constexpr ( std::is_same_v<Under, int> )
        {
            changed = ImGui::InputInt( label, &tmp );
        }
        else if constexpr ( std::is_same_v<Under, unsigned> )
        {
            int v = static_cast<int>( tmp );
            changed = ImGui::InputInt( label, &v );
            if ( changed )
            {
                if ( v < 0 )
                    v = 0;
                tmp = static_cast<Under>( v );
            }
        }
        else if constexpr ( std::is_same_v<Under, std::int64_t> )
        {
            long long v = static_cast<long long>( tmp );
            changed = ImGui::InputScalar( label, ImGuiDataType_S64, &v );
            if ( changed )
                tmp = static_cast<Under>( v );
        }
        else if constexpr ( std::is_same_v<Under, std::uint64_t> )
        {
            unsigned long long v = static_cast<unsigned long long>( tmp );
            changed = ImGui::InputScalar( label, ImGuiDataType_U64, &v );
            if ( changed )
                tmp = static_cast<Under>( v );
        }
        else
        {
            int v = static_cast<int>( tmp );
            changed = ImGui::InputInt( label, &v );
            if ( changed )
                tmp = static_cast<Under>( v );
        }

        if ( changed )
            value = static_cast<U>( tmp );
        return changed;
    }
    else if constexpr ( is_std_string_v<T> )
    {
        char buffer[512]{};
        const std::size_t n = value.size() < sizeof( buffer ) - 1 ? value.size() : sizeof( buffer ) - 1;
        std::memcpy( buffer, value.data(), n );
        buffer[n] = '\0';

        bool changed = ImGui::InputText( label, buffer, sizeof( buffer ) );
        if ( changed )
            value = buffer;
        return changed;
    }
    else if constexpr ( is_c_string_v<T> )
    {
        ImGui::TextUnformatted( "unsupported type" );
        return false;
    }
    else
    {
        ImGui::TextUnformatted( "unsupported type" );
        return false;
    }
}

template <typename T>
bool DrawObject( const char* label, T& object );

template <typename T, std::size_t I>
bool DrawOneMember( T& object )
{
    using PureT = remove_cvref_t<T>;
    auto&& field = MLHelpers::Reflection::member<I>( object );
    using Field = remove_cvref_t<decltype( field )>;

    constexpr auto nameConst = MLHelpers::Reflection::constMemberName<PureT, I>;
    const char* name = nameConst.str;

    bool changed = false;

    ImGui::PushID( name );

    if constexpr ( MLHelpers::Reflection::reflected<Field> )
    {
        if ( ImGui::TreeNode( name ) )
        {
            changed |= DrawObject( nullptr, field );
            ImGui::TreePop();
        }
    }
    else
    {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( name );
        ImGui::SameLine( 251.0f );
        changed |= DrawLeafEditor( "##value", field );
    }

    ImGui::PopID();
    return changed;
}

template <typename T, std::size_t... I>
bool DrawMembersImpl( T& object, std::index_sequence<I...> )
{
    bool changed = false;
    ( ( changed |= DrawOneMember<T, I>( object ) ), ... );
    return changed;
}

template <typename T>
bool DrawObject( const char* label, T& object )
{
    using U = remove_cvref_t<T>;
    static_assert( MLHelpers::Reflection::reflected<U>, "DrawObject requires reflected type" );

    bool changed = false;

    if ( label != nullptr && label[0] != '\0' )
    {
        if ( ImGui::TreeNode( label ) )
        {
            changed |= DrawMembersImpl( object, std::make_index_sequence<MLHelpers::Reflection::memberCount<U>>{} );
            ImGui::TreePop();
        }
    }
    else
    {
        changed |= DrawMembersImpl( object, std::make_index_sequence<MLHelpers::Reflection::memberCount<U>>{} );
    }

    return changed;
}

} // namespace DebugImGuiReflection
