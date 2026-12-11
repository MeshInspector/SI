#pragma once

#include <json/json.h>

#pragma warning( push )
#pragma warning( disable : 4275 )
#pragma warning( disable : 4251 )
#pragma warning( disable : 4273 )
#include <Utils/logger_macro.h>
#pragma warning( pop )

namespace MLHELPERS
{
class JsonValueVerificatorException : public std::runtime_error
{
public:
    JsonValueVerificatorException( std::string_view name, std::string_view type )
      : runtime_error( fmt::format( FMT_STRING( "{} error in {}" ), type, name ) )
    {
        MLHELPERS_LOG( error, what() );
    }
};

class JsonValueVerificator
{
public:
    JsonValueVerificator( std::string&& path_to, const Json::Value& val ) : val_( val ), pathTo_( path_to ) {}
    bool hasElement( const std::string& str ) const { return val_[str] != Json::Value::nullSingleton(); }

    bool hasElement( int index ) const { return val_[index] != Json::Value::nullSingleton(); }

    JsonValueVerificator operator[]( const std::string& str ) const
    {
        if ( val_[str] == Json::Value::nullSingleton() )
        {
            throw JsonValueVerificatorException(
                pathTo_ + std::string( " >>> " ) + str, std::string( "value missing" ) );
        }
        return JsonValueVerificator( pathTo_ + std::string( "." ) + str, val_[str] );
    }

    JsonValueVerificator operator[]( int index ) const
    {
        if ( index < 0 )
            throw JsonValueVerificatorException(
                pathTo_ + std::string( " at position " ) + std::to_string( index ), std::string( "value missing" ) );
        if ( !val_.isArray() || val_.size() <= static_cast<Json::ArrayIndex>( index ) )
        {
            throw JsonValueVerificatorException(
                pathTo_ + std::string( " at position " ) + std::to_string( index ), std::string( "value missing" ) );
        }
        return JsonValueVerificator( pathTo_ + std::string( "->" ) + std::to_string( index ), val_[index] );
    }

    const Json::Value& toJsonValue() const { return val_; }

    bool asBool() const
    {
        if ( !val_.isBool() )
        {
            throw JsonValueVerificatorException( std::string( pathTo_ ), std::string( "value type is not bool" ) );
        }
        return val_.asBool();
    }
    float asFloat() const
    {
        if ( !val_.isDouble() )
        {
            throw JsonValueVerificatorException(
                std::string( pathTo_ ), std::string( "value type is not float or double" ) );
        }
        return val_.asFloat();
    }

    double asDouble() const
    {
        if ( !val_.isDouble() )
        {
            throw JsonValueVerificatorException(
                std::string( pathTo_ ), std::string( "value type is not float or double" ) );
        }
        return val_.asDouble();
    }
    Json::LargestUInt asLargestUInt() const
    {
        if ( !val_.isUInt64() )
        {
            MLHELPERS_LOG_FMT( warning, "{}: maybe uint64 not best choice for this one", val_.toStyledString() );
            if ( !val_.isUInt() )
            {
                throw JsonValueVerificatorException( std::string( pathTo_ ), std::string( "value type is not uint" ) );
            }
        }
        return val_.asLargestUInt();
    }
    Json::LargestInt asLargestInt() const
    {
        if ( !val_.isInt64() )
        {
            MLHELPERS_LOG_FMT( warning, "{}: maybe int64 not best choice for this one", val_.toStyledString() );
            if ( !val_.isInt() && !val_.isUInt() )
            {
                throw JsonValueVerificatorException( std::string( pathTo_ ), std::string( "value type is int" ) );
            }
        }
        return val_.asLargestInt();
    }
    Json::String asString() const
    {
        if ( !val_.isString() )
        {
            throw JsonValueVerificatorException( std::string( pathTo_ ), std::string( "value type is not string" ) );
        }
        return val_.asString();
    }
    Json::Int asInt() const
    {
        if ( !val_.isInt() )
        {
            throw JsonValueVerificatorException( std::string( pathTo_ ), std::string( "value type is not int" ) );
        }
        return val_.asInt();
    }
    Json::UInt asUInt() const
    {
        if ( !val_.isUInt() )
        {
            throw JsonValueVerificatorException( std::string( pathTo_ ), std::string( "value type is not uint" ) );
        }
        return val_.asUInt();
    }
    bool isBool() const { return val_.isBool(); }
    bool isInt() const { return val_.isInt(); }
    bool isInt64() const { return val_.isInt64(); }
    bool isUInt() const { return val_.isUInt(); }
    bool isUInt64() const { return val_.isUInt64(); }
    bool isIntegral() const { return val_.isIntegral(); }
    bool isDouble() const { return val_.isDouble(); }
    bool isNumeric() const { return val_.isNumeric(); }
    bool isString() const { return val_.isString(); }
    bool isArray() const { return val_.isArray(); }
    bool isObject() const { return val_.isObject(); }
    bool isNull() const { return val_.isNull(); }
    Json::ArrayIndex size() const
    {
        if ( !val_.isObject() && !val_.isArray() )
        {
            throw JsonValueVerificatorException(
                std::string( pathTo_ ), std::string( "size is defined only for object or array" ) );
        }
        return val_.size();
    }
private:
    const Json::Value& val_;
    const std::string pathTo_;
};

} // namespace MLHELPERS
