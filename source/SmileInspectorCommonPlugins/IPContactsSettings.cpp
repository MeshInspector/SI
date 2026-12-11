#include "IPContactsSettings.h"

#include "Settings/global_config.h"

#include "MRMesh/MRConfig.h"

#include <magic_enum/magic_enum.hpp>

namespace
{

// what the user changed in Settings, under one key of the user's config, a field only once it was changed
constexpr char cUserSettingsKey[] = "IPContactsSettings";

IPContacts::Settings sFromAccountConfig()
{
    IPContacts::Settings res;
    if ( MLHelpers::getConfig<bool, "technical.IPLabelsPlugin.IPLabelsPluginParams.showSevereCollisionsOnly">() )
        res.shown = IPContacts::ShownContacts::SevereOnly;
    else if (
        MLHelpers::getConfig<bool, "technical.IPLabelsPlugin.IPLabelsPluginParams.showContactLabelsBelowThreshold">() )
        res.shown = IPContacts::ShownContacts::All;
    else
        res.shown = IPContacts::ShownContacts::AllExceptNearZero;

    // the account gives one threshold, either way of zero
    const float threshold = std::max(
        0.f, MLHelpers::getConfig<float, "technical.IPLabelsPlugin.IPLabelsPluginParams.contactDistanceThreshold">() );
    res.acceptableFrom = -threshold;
    res.acceptableTo = threshold;

    res.transparentBackground = MLHelpers::getConfig<bool, "technical.IPLabelsPlugin.transparentBackground">();
    res.iprFlyout = MLHelpers::getConfig<bool, "technical.IPLabelsPlugin.flyoutWithIprValues">();
    res.showJointLine = MLHelpers::getConfig<bool, "technical.IPLabelsPlugin.showJointLine">();
    res.flyoutHeightOffset = MLHelpers::getConfig<float, "technical.IPLabelsPlugin.DialogStyle.verticalFlyoutOffset">();
    res.flyoutArchOffset = MLHelpers::getConfig<float, "technical.IPLabelsPlugin.DialogStyle.labialFlyoutOffset">();
    return res;
}

Json::Value sColorToJson( const MR::Color& color )
{
    Json::Value res( Json::arrayValue );
    res.append( color.r );
    res.append( color.g );
    res.append( color.b );
    res.append( color.a );
    return res;
}

std::optional<MR::Color> sColorFromJson( const Json::Value& json )
{
    if ( !json.isArray() || json.size() != 4 )
        return {};
    return MR::Color( json[0].asInt(), json[1].asInt(), json[2].asInt(), json[3].asInt() );
}

// what the user changed, over what the account sets
void sApplyUserChanges( IPContacts::Settings& settings, const Json::Value& json )
{
    if ( !json.isObject() )
        return;
    if ( json.isMember( "shown" ) )
        if ( const auto shown = magic_enum::enum_cast<IPContacts::ShownContacts>( json["shown"].asString() ) )
            settings.shown = *shown;
    const auto readFloat = [&json]( const char* key, float& value )
    {
        if ( json.isMember( key ) && json[key].isNumeric() )
            value = json[key].asFloat();
    };
    const auto readBool = [&json]( const char* key, bool& value )
    {
        if ( json.isMember( key ) && json[key].isBool() )
            value = json[key].asBool();
    };
    readFloat( "acceptableFrom", settings.acceptableFrom );
    readFloat( "acceptableTo", settings.acceptableTo );
    readBool( "transparentBackground", settings.transparentBackground );
    readBool( "flyout", settings.flyout );
    readFloat( "flyoutHeightOffset", settings.flyoutHeightOffset );
    readFloat( "flyoutArchOffset", settings.flyoutArchOffset );
    readBool( "showJointLine", settings.showJointLine );
    readBool( "iprFlyout", settings.iprFlyout );
    readBool( "outlineLabel", settings.outlineLabel );
    readBool( "hideBacksideLabels", settings.hideBacksideLabels );
    readBool( "includePontics", settings.includePontics );
    if ( json.isMember( "positiveColor" ) )
        settings.positiveColor = sColorFromJson( json["positiveColor"] );
    if ( json.isMember( "inRangeColor" ) )
        settings.inRangeColor = sColorFromJson( json["inRangeColor"] );
    if ( json.isMember( "negativeColor" ) )
        settings.negativeColor = sColorFromJson( json["negativeColor"] );
}

// setSettings changed the user's config and it is not written yet
bool sUnsaved = false;

IPContacts::Settings& sSettings()
{
    static IPContacts::Settings settings = []
    {
        auto res = sFromAccountConfig();
        sApplyUserChanges( res, MR::Config::instance().getJsonValue( cUserSettingsKey ) );
        return res;
    }();
    return settings;
}

} // namespace

namespace IPContacts
{

const Settings& settings()
{
    return sSettings();
}

void setSettings( const Settings& changed )
{
    Settings& current = sSettings();
    auto& config = MR::Config::instance();
    Json::Value json = config.getJsonValue( cUserSettingsKey );
    if ( !json.isObject() )
        json = Json::Value( Json::objectValue );

    if ( changed.shown != current.shown )
        json["shown"] = std::string( magic_enum::enum_name( changed.shown ) );
    const auto writeFloat = [&json]( const char* key, const float was, const float now )
    {
        if ( was != now )
            json[key] = now;
    };
    const auto writeBool = [&json]( const char* key, const bool was, const bool now )
    {
        if ( was != now )
            json[key] = now;
    };
    const auto writeColor =
        [&json]( const char* key, const std::optional<MR::Color>& was, const std::optional<MR::Color>& now )
    {
        if ( was == now )
            return;
        if ( now )
            json[key] = sColorToJson( *now );
        else
            json.removeMember( key );
    };
    writeFloat( "acceptableFrom", current.acceptableFrom, changed.acceptableFrom );
    writeFloat( "acceptableTo", current.acceptableTo, changed.acceptableTo );
    writeBool( "transparentBackground", current.transparentBackground, changed.transparentBackground );
    writeBool( "flyout", current.flyout, changed.flyout );
    writeFloat( "flyoutHeightOffset", current.flyoutHeightOffset, changed.flyoutHeightOffset );
    writeFloat( "flyoutArchOffset", current.flyoutArchOffset, changed.flyoutArchOffset );
    writeBool( "showJointLine", current.showJointLine, changed.showJointLine );
    writeBool( "iprFlyout", current.iprFlyout, changed.iprFlyout );
    writeBool( "outlineLabel", current.outlineLabel, changed.outlineLabel );
    writeBool( "hideBacksideLabels", current.hideBacksideLabels, changed.hideBacksideLabels );
    writeBool( "includePontics", current.includePontics, changed.includePontics );
    writeColor( "positiveColor", current.positiveColor, changed.positiveColor );
    writeColor( "inRangeColor", current.inRangeColor, changed.inRangeColor );
    writeColor( "negativeColor", current.negativeColor, changed.negativeColor );

    current = changed;
    config.setJsonValue( cUserSettingsKey, json );
    sUnsaved = true;
}

void saveSettings()
{
    if ( !sUnsaved )
        return;
    sUnsaved = false;
    MR::Config::instance().writeToFile();
}

} // namespace IPContacts
