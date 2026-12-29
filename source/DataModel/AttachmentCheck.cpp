#include "AttachmentCheck.h"

#include "Utils/Logs.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>

namespace
{

constexpr char NO_CHECKS_KEY[] = "NoChecks";
constexpr char DISABLED_CHECKS_KEY[] = "DisabledChecks";

} // namespace

namespace DataModel
{

bool AttachmentCheckExceptions::any() const
{
    return noChecks_ || std::any_of( switchedOff_.begin(), switchedOff_.end(), []( bool off ) { return off; } );
}

Json::Value AttachmentCheckExceptions::toJson() const
{
    Json::Value json( Json::objectValue );
    if ( noChecks_ )
        json[NO_CHECKS_KEY] = true;

    Json::Value disabledChecks( Json::arrayValue );
    for ( const AttachmentCheck check : cAttachmentChecks )
        if ( isSwitchedOff( check ) )
            disabledChecks.append( std::string( magic_enum::enum_name( check ) ) );
    if ( !disabledChecks.empty() )
        json[DISABLED_CHECKS_KEY] = std::move( disabledChecks );
    return json;
}

void AttachmentCheckExceptions::writeInto( Json::Value& root ) const
{
    root.removeMember( NO_CHECKS_KEY );
    root.removeMember( DISABLED_CHECKS_KEY );
    const Json::Value exceptions = toJson();
    for ( const std::string& key : exceptions.getMemberNames() )
        root[key] = exceptions[key];
}

AttachmentCheckExceptions AttachmentCheckExceptions::fromJson( const Json::Value& json, const std::string_view source )
{
    AttachmentCheckExceptions exceptions;
    if ( !json.isObject() )
        return exceptions;

    if ( json.isMember( NO_CHECKS_KEY ) )
    {
        if ( json[NO_CHECKS_KEY].isBool() )
            exceptions.noChecks_ = json[NO_CHECKS_KEY].asBool();
        else
            Logs::warn( "{}: \"{}\" is not true or false, ignored", source, NO_CHECKS_KEY );
    }

    const Json::Value& disabledChecks = json[DISABLED_CHECKS_KEY];
    if ( disabledChecks.isNull() )
        return exceptions;
    if ( !disabledChecks.isArray() )
    {
        Logs::warn( "{}: \"{}\" is not a list of check names, ignored", source, DISABLED_CHECKS_KEY );
        return exceptions;
    }
    for ( const Json::Value& name : disabledChecks )
    {
        const auto check = name.isString() ? magic_enum::enum_cast<AttachmentCheck>( name.asString() ) : std::nullopt;
        if ( check )
            exceptions.setSwitchedOff( *check, true );
        else
            Logs::warn(
                "{}: \"{}\" names no attachment check, skipped", source, name.isString() ? name.asString() : "?" );
    }
    return exceptions;
}

} // namespace DataModel
