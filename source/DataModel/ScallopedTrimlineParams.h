#pragma once
#include "exports.h"

#include "CrowdingDetectionSettings.h"
#include "CrowdingTrimlineSettings.h"
#include "DentalContainer.h"

#include <string>

namespace DataModel
{

struct ScallopedTrimlineParams
{
    std::string name;
    DentalContainer<float> toothMiddleOffsetsLingual;
    DentalContainer<float> toothMiddleOffsetsBuccal;
    DentalContainer<std::optional<float>> interproximalOffsetsLingual;
    DentalContainer<std::optional<float>> interproximalOffsetsBuccal;
    std::vector<std::pair<JawQuadrant, float>> lastToothOffsets;
    CrowdingDetectionSettings crowdingDetection;
    CrowdingTrimlineSettings crowdingTrimline;

    bool operator==( const ScallopedTrimlineParams& other ) const = default;

    MLHELPERS_REFLECTED(("Name", name)
        ("ToothMiddleOffsetsLingual", toothMiddleOffsetsLingual)
        ("ToothMiddleOffsetsBuccal", toothMiddleOffsetsBuccal)
        ("InterproximalOffsetsLingual", interproximalOffsetsLingual)
        ("InterproximalOffsetsBuccal", interproximalOffsetsBuccal)
        ("LastToothOffsets", lastToothOffsets)
        ("CrowdingDetection", crowdingDetection)
        ("CrowdingTrimline", crowdingTrimline))
};

} // namespace DataModel
