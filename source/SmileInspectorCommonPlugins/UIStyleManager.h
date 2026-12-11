#pragma once
#include "exports.h"

#include "UIStyle.h"

namespace HelpersUI
{

class StyleManager
{
public:
    // singleton
    static COREPLUGINS_API StyleManager& instance();

    // populates internal storage from the given Json
    COREPLUGINS_API void readStyles( const Json::Value& root );

    // load styles from any file, e.g. downloaded from web
    COREPLUGINS_API void initStyles( const std::filesystem::path& layoutPath );

    // load styles from application layout config file
    COREPLUGINS_API void initStyles();

    // gets style by name, if exists, returns nullptr otherwise
    COREPLUGINS_API std::shared_ptr<Style> getStyle( const std::string& styleName );

    // asks whether a style is defined, unlike getStyle it does not log a missing one: use it for
    // optional styles, where the absence is a normal case rather than a mistake
    COREPLUGINS_API bool hasStyle( const std::string& styleName ) const;
private:
    // singleton stuff
    StyleManager() = default;
    StyleManager( const StyleManager& ) = delete;
    StyleManager& operator=( const StyleManager& ) = delete;
    StyleManager( StyleManager&& ) noexcept = delete;
    StyleManager& operator=( StyleManager&& ) noexcept = delete;

    // Builds the library out of the files read so far. A file laid over another may redeclare a style
    // others extend, so the whole library is resolved again rather than the new file alone.
    void rebuild_();

    // The files read, in the order they were read: ours, then an account's over it
    std::vector<Json::Value> layers_;
    // style's library
    std::map<std::string, std::shared_ptr<Style>> styles_;
};

} // namespace HelpersUI
