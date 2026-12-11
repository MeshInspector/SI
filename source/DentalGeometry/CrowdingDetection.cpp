#include "CrowdingDetection.h"

#include "MRMesh/MRConstants.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace
{

constexpr float kMinimumChordLength = 1e-6f;
// Deviations shorter than this are noise, not a displaced tooth.
constexpr float kDeviationEpsilonMm = 0.1f;

// Displacement perpendicular to the neighbour chord that a given triangle angle corresponds to,
// for a tooth sitting halfway between its neighbours: angle = pi - 2*atan(2*offset / chord).
// Reported in the summary because the angle on its own gives no feel for how much crowding a
// threshold actually demands.
float sOffsetForAngle( const float angleRad, const float chordLengthMm )
{
    if ( angleRad <= 0.f || angleRad >= MR::PI_F )
        return -1.f;
    return 0.5f * chordLengthMm * std::tan( ( MR::PI_F - angleRad ) * 0.5f );
}

float sToDegrees( const float angleRad )
{
    return angleRad * 180.f / MR::PI_F;
}

const char* sStatusName( const SI::CrowdingStatus status )
{
    switch ( status )
    {
    case SI::CrowdingStatus::ArchEnd:
        return "arch end";
    case SI::CrowdingStatus::MissingNeighbourCenter:
        return "neighbour center missing";
    case SI::CrowdingStatus::DegenerateTriangle:
        return "degenerate triangle";
    case SI::CrowdingStatus::Evaluated:
        return "evaluated";
    }
    return "unknown";
}

// One debug line per tooth plus a summary. The summary is the point of the exercise: on a normal
// arch the center-triangle angle sits near 180 deg simply because three neighbouring teeth are
// nearly collinear, so it reports what displacement the configured threshold really asks for.
void sLogResults(
    const std::vector<SI::ToothCrowdingInput>& teethAlongArch, const std::vector<SI::ToothCrowdingResult>& results,
    const DataModel::CrowdingDetectionSettings& settings, const std::string_view tag )
{
    if ( !Logs::isLevelEnabled( spdlog::level::level_enum::debug ) )
        return;

    std::vector<float> evaluatedAngles;
    std::vector<float> evaluatedChords;
    int skippedBuccalCount = 0;
    int skippedLingualCount = 0;

    for ( size_t i = 0; i < results.size(); ++i )
    {
        const SI::ToothCrowdingResult& result = results[i];
        const int label = teethAlongArch[i].label;
        if ( result.status != SI::CrowdingStatus::Evaluated )
        {
            Logs::debug( "[{}] tooth {} (#{}) not evaluated: {}", tag, label, i, sStatusName( result.status ) );
            continue;
        }

        evaluatedAngles.push_back( result.centerTriangleAngle );
        evaluatedChords.push_back( result.neighbourChordLengthMm );
        skippedBuccalCount += result.skipBuccal ? 1 : 0;
        skippedLingualCount += result.skipLingual ? 1 : 0;

        const std::string_view decision = result.skipBuccal && result.skipLingual
            ? "SKIP both"
            : ( result.skipBuccal ? "SKIP buccal" : ( result.skipLingual ? "SKIP lingual" : "keep" ) );
        Logs::debug(
            "[{}] tooth {} (#{}) theta={:.1f}deg buccal={:.1f}deg lingual={:.1f}deg chord={:.2f}mm "
            "offset={:+.2f}mm{} -> {}",
            tag, label, i, sToDegrees( result.centerTriangleAngle ), sToDegrees( result.buccalAngle ),
            sToDegrees( result.lingualAngle ), result.neighbourChordLengthMm, result.deviationAlongOutwardDirMm,
            result.hadOutwardDir ? "" : " (no outward dir)", decision );
    }

    if ( evaluatedAngles.empty() )
    {
        Logs::debug( "[{}] summary: no tooth could be evaluated out of {}", tag, results.size() );
        return;
    }

    std::ranges::sort( evaluatedAngles );
    std::ranges::sort( evaluatedChords );
    const float medianAngle = evaluatedAngles[evaluatedAngles.size() / 2];
    const float medianChord = evaluatedChords[evaluatedChords.size() / 2];
    const float thresholdOffset = sOffsetForAngle( settings.protrusionAngle, medianChord );

    Logs::debug(
        "[{}] summary: {} of {} teeth evaluated, theta min={:.1f} median={:.1f} max={:.1f}deg, "
        "median chord={:.2f}mm; flagged {} buccal / {} lingual at threshold {:.1f}deg",
        tag, evaluatedAngles.size(), results.size(), sToDegrees( evaluatedAngles.front() ), sToDegrees( medianAngle ),
        sToDegrees( evaluatedAngles.back() ), medianChord, skippedBuccalCount, skippedLingualCount,
        sToDegrees( settings.protrusionAngle ) );

    if ( thresholdOffset >= 0.f )
    {
        Logs::debug(
            "[{}] summary: threshold {:.1f}deg asks for a {:.2f}mm displacement at the median chord; "
            "the median tooth here sits at theta={:.1f}deg, i.e. {:.2f}mm out",
            tag, sToDegrees( settings.protrusionAngle ), thresholdOffset, sToDegrees( medianAngle ),
            sOffsetForAngle( medianAngle, medianChord ) );
    }
}

} // namespace

namespace SI
{

std::vector<ToothCrowdingResult> detectCrowdedToothSides(
    const std::vector<ToothCrowdingInput>& teethAlongArch, const DataModel::CrowdingDetectionSettings& settings,
    const std::string_view logTag )
{
    std::vector<ToothCrowdingResult> results( teethAlongArch.size() );

    for ( size_t i = 1; i + 1 < teethAlongArch.size(); ++i )
    {
        const ToothCrowdingInput& prevTooth = teethAlongArch[i - 1];
        const ToothCrowdingInput& currTooth = teethAlongArch[i];
        const ToothCrowdingInput& nextTooth = teethAlongArch[i + 1];
        ToothCrowdingResult& result = results[i];

        if ( !prevTooth.center || !currTooth.center || !nextTooth.center )
        {
            result.status = CrowdingStatus::MissingNeighbourCenter;
            continue;
        }

        const MR::Vector3f toPrev = *prevTooth.center - *currTooth.center;
        const MR::Vector3f toNext = *nextTooth.center - *currTooth.center;
        const float toPrevLength = toPrev.length();
        const float toNextLength = toNext.length();
        if ( toPrevLength < kMinimumChordLength || toNextLength < kMinimumChordLength )
        {
            result.status = CrowdingStatus::DegenerateTriangle;
            continue;
        }

        const float triangleAngle = MR::angle( toPrev, toNext );

        result.status = CrowdingStatus::Evaluated;
        result.centerTriangleAngle = triangleAngle;
        result.buccalAngle = triangleAngle;
        result.lingualAngle = triangleAngle;

        result.neighbourChordLengthMm = distance( *prevTooth.center, *nextTooth.center );

        // Measured regardless of useSignedAngle: the unsigned mode ignores it when deciding, but
        // the logs need it to show how far out of the arch the tooth sits.
        if ( currTooth.outwardDir )
        {
            const MR::Vector3f chordMiddle = ( *prevTooth.center + *nextTooth.center ) * 0.5f;
            result.hadOutwardDir = true;
            result.deviationAlongOutwardDirMm = MR::dot( *currTooth.center - chordMiddle, *currTooth.outwardDir );
        }

        if ( settings.useSignedAngle && result.hadOutwardDir )
        {
            const float deviation = result.deviationAlongOutwardDirMm;
            if ( deviation > kDeviationEpsilonMm )
            {
                // displaced buccally: the buccal path bows outward (reflex), the lingual one is sharp
                result.buccalAngle = 2.f * MR::PI_F - triangleAngle;
            }
            else if ( deviation < -kDeviationEpsilonMm )
            {
                result.lingualAngle = 2.f * MR::PI_F - triangleAngle;
            }
        }

        result.skipBuccal = result.buccalAngle <= settings.protrusionAngle;
        result.skipLingual = result.lingualAngle <= settings.protrusionAngle;
    }

    sLogResults( teethAlongArch, results, settings, logTag );
    return results;
}

} // namespace SI
