#include "L10nDictionary.h"

#include "Utils/FileIO.h"
#include "Utils/Logs.h"
#include "Utils/PlatformDepended.h"

#include "MRMesh/MRStringConvert.h"

#include <json/value.h>

#include <iostream>
#include <map>
#include <vector>

namespace
{
const char* english_lang = "english";

class
{
private:
    std::map<std::string /*lang*/, std::map<std::string, std::string>> dictionaries_;
    std::map<std::string /*key*/, std::string>* defaultDictionary_ = nullptr;
    std::map<std::string /*key*/, std::string>* currentDictionary_ = nullptr; // cache
    std::string currentLang_ = english_lang;
    std::string defaultLang_ = english_lang;
    std::vector<std::string> langsStack_;

    void updateCache_()
    {
        auto it = dictionaries_.find( currentLang_.c_str() );
        if ( it != dictionaries_.end() )
        {
            currentDictionary_ = &( *it ).second;
        }
        else
        {
            currentDictionary_ = defaultDictionary_;
        }
    }
    void reset_()
    {
        dictionaries_.clear();
        defaultDictionary_ = nullptr;
        currentDictionary_ = nullptr;
        currentLang_ = english_lang;
        defaultLang_ = english_lang;
        langsStack_.clear();
    }
    void loadFromJson_( const Json::Value& value )
    {
        if ( !value.isObject() )
        {
            Logs::error( "Top-level JSON must be an object" );
            return;
        }

        // Fill the map
        for ( const auto& langKey : value.getMemberNames() )
        {
            const Json::Value& langObj = value[langKey];
            if ( !langObj.isObject() )
            {
                continue;
            }

            std::map<std::string, std::string> innerMap;
            for ( const auto& k : langObj.getMemberNames() )
            {
                const Json::Value& v = langObj[k];
                Json::String str = v.isString() ? v.asString() : v.toStyledString();
                innerMap[k] = str;
            }

            dictionaries_[langKey] = std::move( innerMap );
        }
    }
public:
    bool load( const std::filesystem::path* pathPtr = nullptr )
    {
        std::filesystem::path defaultPath = "dictionary.json";
        // SP:: load all languages
        if ( pathPtr )
        {
            defaultPath = *pathPtr;
        }
        std::filesystem::path path =
            defaultPath.is_relative() ? ( Utils::Platform::resourceDir() / defaultPath ) : defaultPath;

        auto value = Utils::FileIO::loadJsonFromFile( path );
        if ( value )
        {
            reset_();
            loadFromJson_( *value );
            return true;
        }

        return false;
    }
    bool setDefaultLang( const char* defultLang )
    {
        auto it = dictionaries_.find( defultLang );
        if ( it != dictionaries_.end() )
        {
            defaultDictionary_ = &( *it ).second;
            defaultLang_ = defultLang;
            if ( !currentDictionary_ )
            {
                currentLang_ = defaultLang_;
                updateCache_();
                return true;
            }
        }
        return false;
    }
    void pushLang( const char* lang )
    {
        currentLang_ = lang;
        langsStack_.push_back( currentLang_ );
        updateCache_();
    }
    void popLang()
    {
        if ( langsStack_.size() )
        {
            langsStack_.pop_back();
            if ( langsStack_.size() )
            {
                currentLang_ = langsStack_.back();
            }
            updateCache_();
        }
        else
        {
            Logs::error( "Pop language before push" );
        }
    }
    std::string translate( const char* key )
    {
        if ( currentLang_ == english_lang )
        {
            return key; // SP:: just to be sure and to simplify
        }
        if ( currentDictionary_ )
        {
            auto it = currentDictionary_->find( key );
            if ( it != currentDictionary_->end() )
            {
                return it->second;
            }
        }
        return key;
    }
} dictionary;
} // namespace

namespace i18n
{
bool init( const std::filesystem::path* path )
{
    return dictionary.load( path );
}
bool setDefaultLang( const char* defultLang )
{
    return dictionary.setDefaultLang( defultLang );
}

void pushLang( const char* lang )
{
    dictionary.pushLang( lang );
}

void popLang()
{
    dictionary.popLang();
}

std::string l10n( const char* key )
{
    return dictionary.translate( key );
}

} // namespace i18n
