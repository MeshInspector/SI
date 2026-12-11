#include "TreatmentPlanStrategy.h"

#include "Settings/global_config.h"

#include <iterator>

namespace DataModel
{

ClinicalRestriction withRotationSignApplied( ClinicalRestriction restriction )
{
    if ( XfUtils::isRotationSignInverted() )
    {
        const AngleType negativeRotationLimit = restriction.negativeLimits.rotation;
        restriction.negativeLimits.rotation = -restriction.positiveLimits.rotation.radians();
        restriction.positiveLimits.rotation = -negativeRotationLimit.radians();
    }
    return restriction;
}

namespace
{

MR::Expected<DentalContainer<ClinicalRestriction>> restrictionsByTooth(
    const std::vector<TeethStageRestriction>& teethGroups, const std::string_view restrictionKind,
    const std::string& presetName )
{
    DentalContainer<ClinicalRestriction> restrictions;
    for ( auto it = teethGroups.begin(); it != teethGroups.end(); ++it )
    {
        for ( const auto tid : it->tids )
        {
            if ( tid.bitIndex() > 0 )
            {
                return MR::unexpected(
                    fmt::format(
                        "Wrong tooth ID for {} restrictions; restrictionType: {}, restrictionNumber: {}, fdi: {}",
                        restrictionKind, presetName, std::distance( teethGroups.begin(), it ), tid.fdi() ) );
            }
            if ( restrictions.index()[tid] )
            {
                return MR::unexpected(
                    fmt::format(
                        "Tooth already has {} restrictions; restrictionType: {}, restrictionNumber: {}, fdi: {}",
                        restrictionKind, presetName, std::distance( teethGroups.begin(), it ), tid.fdi() ) );
            }
            restrictions[tid] = withRotationSignApplied( it->restriction );
        }
    }
    return restrictions;
}

MR::Expected<void> checkTeethGroupsShape( const Json::Value& teethGroupsJson, const std::string& presetName )
{
    if ( !teethGroupsJson.isArray() )
    {
        return MR::unexpected( fmt::format( "Preset `{}` is not a list of teeth groups", presetName ) );
    }
    for ( Json::ArrayIndex groupIndex = 0; groupIndex < teethGroupsJson.size(); ++groupIndex )
    {
        const Json::Value& groupJson = teethGroupsJson[groupIndex];
        if ( !groupJson.isObject() || !groupJson["Fdis"].isArray() || !groupJson["Restriction"].isObject() )
        {
            return MR::unexpected(
                fmt::format(
                    "Teeth group {} of preset `{}` has no list of Fdis or no Restriction", groupIndex, presetName ) );
        }
        const Json::Value& fdisJson = groupJson["Fdis"];
        for ( Json::ArrayIndex fdiIndex = 0; fdiIndex < fdisJson.size(); ++fdiIndex )
        {
            const Json::Value& fdiJson = fdisJson[fdiIndex];
            // only teeth of the first layer: a pontic or a supernumerary has no restriction of its own
            if ( !fdiJson.isInt() || fdiJson.asInt() >= 100 || !ToothID::isValidFDI( fdiJson.asInt() ) )
            {
                return MR::unexpected(
                    fmt::format(
                        "Teeth group {} of preset `{}` has a wrong FDI at position {}", groupIndex, presetName,
                        fdiIndex ) );
            }
        }
    }
    return {};
}

// the reflection reads a map either from an object or from a list of [name, value] pairs, so both are checked
MR::Expected<void> checkRestrictionPresetsShape( const Json::Value& presetsJson )
{
    if ( presetsJson.isObject() )
    {
        if ( presetsJson.empty() )
        {
            return MR::unexpected( std::string( "The file holds no presets" ) );
        }
        for ( auto it = presetsJson.begin(); it != presetsJson.end(); ++it )
        {
            if ( auto groupsShape = checkTeethGroupsShape( *it, it.name() ); !groupsShape )
            {
                return groupsShape;
            }
        }
        return {};
    }
    if ( !presetsJson.isArray() || presetsJson.empty() )
    {
        return MR::unexpected( std::string( "The file holds no presets" ) );
    }
    std::set<std::string> presetNames;
    for ( const Json::Value& presetJson : presetsJson )
    {
        if ( !presetJson.isArray() || presetJson.size() != 2 || !presetJson[0].isString() )
        {
            return MR::unexpected( std::string( "A preset is not a pair of its name and its teeth groups" ) );
        }
        if ( !presetNames.insert( presetJson[0].asString() ).second )
        {
            return MR::unexpected( fmt::format( "Preset `{}` is given twice", presetJson[0].asString() ) );
        }
        if ( auto groupsShape = checkTeethGroupsShape( presetJson[1], presetJson[0].asString() ); !groupsShape )
        {
            return groupsShape;
        }
    }
    return {};
}

MR::Expected<std::map<std::string, std::vector<TeethStageRestriction>>> deserializeRestrictionPresets(
    const Json::Value& presetsJson )
{
    std::map<std::string, std::vector<TeethStageRestriction>> presets;
#ifndef __EMSCRIPTEN__
    try
    {
        MLHelpers::JsonReflection::deserializeObject( presets, presetsJson );
    }
    catch ( const std::exception& exception )
    {
        return MR::unexpected( std::string( exception.what() ) );
    }
#else
    MLHelpers::JsonReflection::deserializeObject( presets, presetsJson );
#endif
    return presets;
}

} // namespace

MR::Expected<DentalContainer<ClinicalRestriction>> readStageRestrictions( const std::string& type )
{
    const auto& cfgRestrictions =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">().stageRestrictions;

    const auto cfgRestrictionsIt = cfgRestrictions.find( type );
    if ( cfgRestrictionsIt == cfgRestrictions.end() )
    {
        return MR::unexpected( fmt::format( "Failed to find stage restrictions; type: {}", type ) );
    }
    return restrictionsByTooth( cfgRestrictionsIt->second, "stage", type );
}

std::vector<std::string> readStageRestrictionPresetNames()
{
    const auto& stageRestrictions =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">().stageRestrictions;

    std::vector<std::string> presetNames;
    for ( const auto& [presetName, _] : stageRestrictions )
    {
        presetNames.emplace_back( presetName );
    }

    return presetNames;
}

MR::Expected<std::map<std::string, std::vector<TeethStageRestriction>>> parseRestrictionPresets(
    const Json::Value& presetsJson )
{
    if ( auto presetsShape = checkRestrictionPresetsShape( presetsJson ); !presetsShape )
    {
        return MR::unexpected( std::move( presetsShape.error() ) );
    }
    auto presets = deserializeRestrictionPresets( presetsJson );
    if ( !presets )
    {
        return presets;
    }
    for ( const auto& [presetName, teethGroups] : *presets )
    {
        if ( presetName.empty() )
        {
            return MR::unexpected( std::string( "A preset has no name" ) );
        }
        if ( auto teethRestrictions = restrictionsByTooth( teethGroups, "preset", presetName ); !teethRestrictions )
        {
            return MR::unexpected( std::move( teethRestrictions.error() ) );
        }
    }
    return presets;
}

MR::Expected<DentalContainer<ClinicalRestriction>> readTreatmentRestrictions( const std::string& type )
{
    const auto& cfgRestrictions =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">()
            .treatmentRestrictions;

    const auto cfgRestrictionsIt = cfgRestrictions.find( type );
    if ( cfgRestrictionsIt == cfgRestrictions.end() )
    {
        return MR::unexpected( fmt::format( "Failed to find treatment restrictions; type: {}", type ) );
    }
    return restrictionsByTooth( cfgRestrictionsIt->second, "treatment", type );
}

std::vector<std::string> readTreatmentRestrictionPresetNames()
{
    const auto& treatmentRestrictions =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">()
            .treatmentRestrictions;

    std::vector<std::string> presetNames;
    for ( const auto& [presetName, _] : treatmentRestrictions )
    {
        presetNames.emplace_back( presetName );
    }

    return presetNames;
}

const std::string& readDefaultTreatmentRestrictionsPreset()
{
    return MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">()
        .defaultTreatmentRestrictionsPreset;
}

const std::string& readDefaultStageRestrictionsPreset()
{
    return MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">()
        .defaultStageRestrictionsPreset;
}

} // namespace DataModel
