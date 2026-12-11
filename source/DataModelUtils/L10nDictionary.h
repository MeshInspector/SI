#pragma once
#include "exports.h"

#include <filesystem>
#include <format>
#include <string>

// The per-customer dictionary from dictionary.json, apart from gettext (see i18n.h). Kept out of i18n.h
// because the PCH includes that one and this carries an export macro.
namespace i18n // SP:: internationalization
{

DATAMODELUTILS_API bool init( const std::filesystem::path* path = nullptr );
DATAMODELUTILS_API bool setDefaultLang( const char* defultLang );
DATAMODELUTILS_API void pushLang( const char* lang );
DATAMODELUTILS_API void popLang();

DATAMODELUTILS_API std::string l10n( const char* key ); // SP:: localization
template <class... Args>
std::string format( const char* key, Args&&... args )
{
    const auto translated_key = l10n( key );
    return std::vformat( translated_key, std::make_format_args( args... ) );
}
} // namespace i18n
