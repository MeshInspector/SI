#pragma once

#include "DentalContainer.h"
#include "ToothId.h"
#include "XfExtractor.h"

#include "Geometry/AngleUtils.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRExpected.h"

namespace DataModel
{

struct ClinicalRestriction
{
    XfUtils::TransformValuesNamed negativeLimits;
    XfUtils::TransformValuesNamed positiveLimits;
    AngleType maxAngle;
    MLHELPERS_REFLECTED( ("NegativeLimits", negativeLimits)("PositiveLimits", positiveLimits)("MaxAngle", maxAngle) )
};

struct TeethStageRestriction
{
    std::vector<ToothID> tids;
    ClinicalRestriction restriction;
    MLHELPERS_REFLECTED( ("Fdis", tids)("Restriction", restriction) )
};

struct PresettedGaps
{
    std::string name;
    DentalContainer<std::pair<float, float>> values;
    MLHELPERS_REFLECTED(("name", name) ("values", values))
};

struct TreatmentPlanStrategy
{
    // For every contact: pair { distance of intersection, color of faces }
    // The first pair contains only lower limit for coloring, so the color value is not relevant
    // TODO: to be updated for more colors
    std::string defaultStageRestrictionsPreset;
    std::string defaultTreatmentRestrictionsPreset;
    std::vector<std::pair<float, MR::Vector3i>> IPContactsColoringLevels;
    float redistributeMissedToothAvoidTreshold;
    std::map<std::string, std::vector<TeethStageRestriction>> stageRestrictions;
    std::map<std::string, std::vector<TeethStageRestriction>>
        treatmentRestrictions; // [check] do not serialize (static data)?
    std::vector<PresettedGaps> presetGaps;

    MLHELPERS_REFLECTED(("DefaultStageRestrictionsType", defaultStageRestrictionsPreset)("DefaultTreatmentPlanRestrictionsType", defaultTreatmentRestrictionsPreset)("IPContactsColoringLevels", IPContactsColoringLevels) ("RedistributeMissedToothAvoidTreshold", redistributeMissedToothAvoidTreshold) ("StageRestrictions", stageRestrictions) ("TreatmentPlanRestrictions",treatmentRestrictions) ("ArchDesignIPPresets", presetGaps))
};

// mirrors the Rotation range when the Rotation sign is inverted, so a limit keeps meaning the same movement
[[nodiscard]] DATAMODEL_API ClinicalRestriction withRotationSignApplied( ClinicalRestriction restriction );

DATAMODEL_API MR::Expected<DentalContainer<ClinicalRestriction>> readStageRestrictions( const std::string& type );
DATAMODEL_API std::vector<std::string> readStageRestrictionPresetNames();
DATAMODEL_API const std::string& readDefaultStageRestrictionsPreset();

// reads a file written by Save Presets; fails on a wrong shape, no presets or a tooth twice in a preset
DATAMODEL_API MR::Expected<std::map<std::string, std::vector<TeethStageRestriction>>> parseRestrictionPresets(
    const Json::Value& presetsJson );

DATAMODEL_API MR::Expected<DentalContainer<ClinicalRestriction>> readTreatmentRestrictions( const std::string& type );
DATAMODEL_API std::vector<std::string> readTreatmentRestrictionPresetNames();
DATAMODEL_API const std::string& readDefaultTreatmentRestrictionsPreset();

} // namespace DataModel
