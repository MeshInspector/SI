#pragma once

#include "exports.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace Utils
{

// Text as code hands it over for translation: English original, and what picks one of its translations. Views are of
// null-terminated strings: gettext takes them as such
struct TranslatableText
{
    std::string_view text;
    std::string_view context = {}; // empty: none
    std::string_view plural = {}; // empty: text has no plural form, count is not looked at
    std::int64_t count = 1;
};

using Translator = std::string ( * )( const TranslatableText& text );

// Application with window installs @p translator at start (AppUtils::ViewerSetupBase); null removes it. Without one
// translate() returns original: console has none
UTILS_API void installTranslator( const Translator translator );

// Any thread. Called through macros of DataModelUtils/i18n.h, whose names extraction of strings looks for
UTILS_API std::string translate( const std::string_view text );
UTILS_API std::string translate( const std::string_view context, const std::string_view text );
UTILS_API std::string translate(
    const std::string_view single, const std::string_view plural, const std::int64_t count );
UTILS_API std::string translate(
    const std::string_view context, const std::string_view single, const std::string_view plural,
    const std::int64_t count );

} // namespace Utils
