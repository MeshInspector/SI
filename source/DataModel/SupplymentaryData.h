#pragma once
#include "exports.h"

#include "ToothId.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRExpected.h"
#include "MRMesh/MRVector3.h"

namespace DataModel
{
class SupplymentaryData
{
public:
    virtual ~SupplymentaryData() = default;
};

class OverbiteOverjetAnalysis : public SupplymentaryData
{
public:
    ~OverbiteOverjetAnalysis() override = default;
    float overjetValue;
    float overbiteValue;
    MR::Vector3f overbiteStartPoint;
    MR::Vector3f overbiteEndPoint;
    MR::Vector3f overjetStartPoint;
    MR::Vector3f overjetEndPoint;
    ToothID upperTooth;
    ToothID lowerTooth;
    bool isArchMode;
    float position;

    MLHELPERS_REFLECTED(
        ( "OverjetValue", overjetValue )
        ( "OverbiteValue", overbiteValue )
        ( "OverbiteStartPoint", overbiteStartPoint )
        ( "OverbiteEndPoint", overbiteEndPoint )
        ( "OverjetStartPoint", overjetStartPoint )
        ( "OverjetEndPoint", overjetEndPoint )
        ( "UpperTooth", upperTooth )
        ( "LowerTooth", lowerTooth )
        ( "IsArchMode", isArchMode )
        ( "Position", position )
    )
};

} // namespace DataModel
