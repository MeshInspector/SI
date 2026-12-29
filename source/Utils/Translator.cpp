#include "Translator.h"

#include <atomic>

namespace
{

std::atomic<Utils::Translator> gTranslator = nullptr;

std::string sTranslate( const Utils::TranslatableText& text )
{
    if ( const auto translator = gTranslator.load() )
        return translator( text );
    return std::string( text.plural.empty() || text.count == 1 ? text.text : text.plural );
}

} // namespace

namespace Utils
{

void installTranslator( const Translator translator )
{
    gTranslator = translator;
}

std::string translate( const std::string_view text )
{
    return sTranslate( { .text = text } );
}

std::string translate( const std::string_view context, const std::string_view text )
{
    return sTranslate( { .text = text, .context = context } );
}

std::string translate( const std::string_view single, const std::string_view plural, const std::int64_t count )
{
    return sTranslate( { .text = single, .plural = plural, .count = count } );
}

std::string translate(
    const std::string_view context, const std::string_view single, const std::string_view plural,
    const std::int64_t count )
{
    return sTranslate( { .text = single, .context = context, .plural = plural, .count = count } );
}

} // namespace Utils
