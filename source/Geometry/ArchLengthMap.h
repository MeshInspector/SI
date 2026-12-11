#pragma once

namespace ArchUtils
{

namespace Detail
{

template <typename PointAtT>
void appendArchLengthMapSide(
    const float tStep, const bool reversed, const float radius, const PointAtT& pointAt,
    std::map<float, float>& outMap )
{
    float accumulatedLength = 0.0f;

    float tPrev = 0.0f;
    auto prevPoint = pointAt( tPrev );
    auto midPoint = pointAt( tStep * 0.5f );
    float prevLength = ( midPoint - pointAt( -tStep * 0.5f ) ).length();

    for ( int i = 1; std::abs( reversed ? accumulatedLength : tPrev ) < std::abs( radius ); ++i )
    {
        const float tCur = static_cast<float>( i ) * tStep;

        const auto curPoint = pointAt( tCur );
        const auto nextMidPoint = pointAt( tCur + tStep * 0.5f );

        const float midLength = ( curPoint - prevPoint ).length();
        const float curLength = ( nextMidPoint - midPoint ).length();

        const float segmentLength = ( prevLength + 4.0f * midLength + curLength ) / 6.0f;
        accumulatedLength += ( tStep < 0 ) ? -segmentLength : segmentLength;

        if ( reversed )
            outMap[accumulatedLength] = tCur;
        else
            outMap[tCur] = accumulatedLength;

        tPrev = tCur;
        prevPoint = curPoint;
        prevLength = curLength;
        midPoint = nextMidPoint;
    }
}

} // namespace Detail

// IArchForm::buildLengthMap by Simpson's rule over the points pointAt( t ) gives, whatever vector type they are
template <typename PointAtT>
std::map<float, float> buildArchLengthMap(
    const float tStep, const bool reversed, const float start, const float stop, const PointAtT& pointAt )
{
    std::map<float, float> outMap;
    outMap[0.0f] = 0.0f;
    Detail::appendArchLengthMapSide( tStep, reversed, stop, pointAt, outMap );
    Detail::appendArchLengthMapSide( -tStep, reversed, start, pointAt, outMap );
    return outMap;
}

} // namespace ArchUtils
