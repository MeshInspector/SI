#pragma once
#include "exports.h"

#include "ShortcutManager.h"

struct GLFKey
{
    int key = 0;
    GLFKey() = default;
    GLFKey( int val ) : key( val ) {}
    operator int() const noexcept { return key; }
};
void adl_fromSerializableFormat( std::nullptr_t, GLFKey& object, const std::string& val );
std::string adl_toSerializableFormat( std::nullptr_t, const GLFKey val );

enum class GLFModifier
{
    NO = 0x0000,
    SHIFT = 0x0001,
    CONTROL = 0x0002,
    ALT = 0x0004,
    SUPER = 0x0008,
    CAPS_LOCK = 0x0010,
    NUM_LOCK = 0x0010,
};
MR_MAKE_FLAG_OPERATORS( GLFModifier )
inline GLFModifier adl_defaultDeserializedEnumValue( GLFModifier )
{
    return GLFModifier::NO;
}

struct ShortcutConfig
{
    Shortcuts::ShortcutManager::Category category;
    GLFKey key;
    GLFModifier modifier = GLFModifier::NO;
    std::optional<std::string> userName;
    std::optional<std::string> pluginName;
    // Where this one stands inside its category in the shortcuts window. Without it the order is
    // the numeric order of the GLFW key codes, which has nothing to do with what the keys mean
    std::optional<int> order;
    MLHELPERS_REFLECTED( (category) (key) (modifier) (userName) (pluginName) (order) )
};

COREPLUGINS_API ShortcutConfig getShortcutByName( const std::string& name );
