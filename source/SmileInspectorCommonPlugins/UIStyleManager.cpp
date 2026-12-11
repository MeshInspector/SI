#include "UIStyleManager.h"

#include "exports.h"

#include "Settings/AppConfig.h"

#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRSystemPath.h"

namespace HelpersUI
{

StyleManager& StyleManager::instance()
{
    static StyleManager self;
    return self;
}

void StyleManager::readStyles( const Json::Value& root )
{
    layers_.push_back( root );
    rebuild_();
}

void StyleManager::rebuild_()
{
    styles_.clear();

    // What every file says of a style, the later laid over the earlier key by key: an account's file is
    // a difference rather than a copy, and what it leaves out stays what the application painted.
    std::map<std::string, Json::Value> declared;
    for ( const Json::Value& layer : layers_ )
    {
        for ( const std::string& id : layer.getMemberNames() )
        {
            Json::Value& node = declared[id];
            for ( const std::string& key : layer[id].getMemberNames() )
                node[key] = layer[id][key];
        }
    }

    // A style says "extends" and starts from another one, adding and overriding what it declares. The
    // parent is looked up by name, so a file need not declare it first - and it is resolved after every
    // file, so that redeclaring a parent reaches the styles extending it.
    std::set<std::string> read; // what is already built, parents included
    std::set<std::string> resolving; // the chain being resolved, to catch a style extending itself

    const auto readStyle = [&]( auto&& readStyle, const std::string& id ) -> std::shared_ptr<Style>
    {
        if ( read.contains( id ) )
            return styles_[id];
        if ( !resolving.insert( id ).second )
        {
            Logs::error( "StyleManager: the style {} extends itself, in a circle", id );
            return {};
        }

        const Json::Value& node = declared[id];
        const Json::Value& parentId = node["extends"];
        const std::string parent = parentId.isString() ? parentId.asString() : id;

        std::shared_ptr<Style> base =
            declared.contains( parent ) && parent != id ? readStyle( readStyle, parent ) : nullptr;
        if ( !base && parentId.isString() )
            Logs::error( "StyleManager: the style {} extends {}, which is nowhere to be found", id, parent );

        const auto style = base ? std::make_shared<Style>( *base ) : std::make_shared<Style>();
        style->readJson( node );

        styles_[id] = style;
        read.insert( id );
        resolving.erase( id );
        return style;
    };

    for ( const auto& [id, node] : declared )
        readStyle( readStyle, id );
}

void StyleManager::initStyles( const std::filesystem::path& layoutPath )
{
    const auto res = MR::deserializeJsonValue( layoutPath );
    if ( res )
        HelpersUI::StyleManager::instance().readStyles( res.value()["Styles"] );
    else
        Logs::error( "StyleManager: cannot load layout file: {}", PathUtils::pathToString( layoutPath ) );
}

void StyleManager::initStyles()
{
    initStyles( Utils::Platform::resourceDir() / AppConfig::Files::styles() );
}

std::shared_ptr<HelpersUI::Style> StyleManager::getStyle( const std::string& styleName )
{
    auto it = styles_.find( styleName );
    if ( it == styles_.end() )
    {
        Logs::info( "StyleManager: unknown style {}.", styleName );
    }
    else
        return it->second;
    return nullptr;
}

bool StyleManager::hasStyle( const std::string& styleName ) const
{
    return styles_.contains( styleName );
}

} // namespace HelpersUI
