#pragma once
#include "Geometry/exports.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRMesh.h"

namespace Geometry
{

namespace Nightguard
{

struct GeneratorUnit
{
    const MR::FaceBitSet& crownPart;
    int fdi = 0;
};

struct EstimatePlaneInput
{
    MR::Vector3f origin;
    MR::Vector3f occlusalDirection;

    std::shared_ptr<const MR::Mesh> lowerJawScan;
    std::shared_ptr<const MR::Mesh> upperJawScan;

    MR::AffineXf3f upperXfToLower;

    std::vector<GeneratorUnit> lowerUnits;
    std::vector<GeneratorUnit> upperUnits;
    float thickness;
};

struct EstimatePlaneOtput
{
    float planeShift;
    float upperJawShift;
};

GEOMETRY_API EstimatePlaneOtput EstimatePlane( const EstimatePlaneInput& );

enum class ImprintsMethod
{
    PressIn,
    PressInAdvanced,
};

struct GeneratorSettings
{
    int trimLinePointsNumber = 40;
    int expandShrink = 4;
    int expandShrinkLarge = 8;
    float thickness = 1.5f;
    bool addSupport = true;
    bool usePlane = true;
    bool antagonistImprints = false;
    ImprintsMethod antagonistImprintsMethod = ImprintsMethod::PressInAdvanced;
    float apicalPlaneShiftForFrontTrimlinePoints = .5f;
    float ignoreDistanceForDraftPartAboveScan = .9f;
    int smoothTrimlineIterations = 3;
    float voxelSizeProportion = .8f;
    float removeUndercutsOnConnevtorVoxelSize = 0.4f;
    float removeUndercutsWallAngle = 3.f;
    float voxelSizeConnectorsOffset = .7f;
    float finalDraftOffsetValue = .5f;
    float scanSphericalSmoothRadius = 1.f;
    float cementGap = .1f;
    float scanSphericalSmoothBuildBottom = .1f;
    float scanSphericalSmoothFixSIVoxelSize = 0.3f;
    float supportHalfWidthFromMidPlane = 5.f;
    float supportLenghtInside = 10.f;
    float fixSeamsOnDraftRadiusWhenPullToPlane = 1.f;
    float fixSeamsOnDraftRadiusFinal = .25f;
    float connectorsBottomExtensionWhenConstruct = 10.f;
    float connectorWithToothOutsideLevelDiff = 2.f;
    int antagonistTouchIterations = 5;
    float antagonistImprintsDistance = .3f;
    int antagonistImprintsExpandShrink = 5;
    float antagonistImprintsDepth = .2f;
    int antagonistImprintsBoundaryExpand = 2;
    int antagonistImprintsBoundaryRelaxIterations = 5;

    MLHELPERS_REFLECTED((trimLinePointsNumber)(expandShrink)(expandShrinkLarge)(thickness)(addSupport)(usePlane)(antagonistImprints)(antagonistImprintsMethod)(apicalPlaneShiftForFrontTrimlinePoints)
        (ignoreDistanceForDraftPartAboveScan)(smoothTrimlineIterations)(voxelSizeProportion)(removeUndercutsOnConnevtorVoxelSize)(removeUndercutsWallAngle)
        (voxelSizeConnectorsOffset)(finalDraftOffsetValue)(scanSphericalSmoothRadius)(cementGap)(scanSphericalSmoothBuildBottom)(scanSphericalSmoothFixSIVoxelSize)
        (supportHalfWidthFromMidPlane)(supportLenghtInside)(fixSeamsOnDraftRadiusWhenPullToPlane)(fixSeamsOnDraftRadiusFinal)(connectorsBottomExtensionWhenConstruct)
        (connectorWithToothOutsideLevelDiff)(antagonistTouchIterations)(antagonistImprintsDistance)(antagonistImprintsExpandShrink)(antagonistImprintsDepth)
        (antagonistImprintsBoundaryExpand)(antagonistImprintsBoundaryRelaxIterations))
};

struct GeneratorInput
{
    GeneratorSettings settings;
    const std::shared_ptr<const MR::Mesh> scan;
    std::vector<MR::Vector3f> trimline;
    std::vector<GeneratorUnit> units;

    MR::Vector3f occlusalDirection;
    MR::Vector3f facialDirection;
    MR::Vector3f origin;

    std::shared_ptr<const MR::Mesh> antagonistScan;
    MR::AffineXf3f antagonistBiteXf;
    MR::AffineXf3f antagonistXf;
};

struct PrepareData
{
    std::shared_ptr<MR::Mesh> draft;
    std::vector<MR::MeshTriPoint> contour;
    MR::Vector3f origin;
};

GEOMETRY_API PrepareData Prepare( const GeneratorInput& );

struct ConstructorOutput
{
    std::shared_ptr<MR::Mesh> nightguard;
};

GEOMETRY_API ConstructorOutput Constructor( const GeneratorInput&, std::shared_ptr<MR::Plane3f> plane = nullptr );
} // namespace Nightguard
} // namespace Geometry
