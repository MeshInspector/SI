#pragma once
#include "exports.h"

#include "CrowdingDetectionSettings.h"
#include "CrowdingGingivaSettings.h"
#include "DentalContainer.h"
#include "FakeGingivaHeuristicsSettings.h"
#include "Gingiva.h"
#include "GingivaBaseSettings.h"

#include "MRMesh/MRVector2.h"
#include "MRMesh/MRVector3.h"

#include <optional>

namespace DataModel
{
class FakeGingiva;
}

// mainly to get rid of self-intersections on the walls region
struct DATAMODEL_CLASS FakeGingivaPostProcessParams
{
    int initialRelaxIters{ 0 }; // for the entire mesh, in general depends on the grid resolution
    int selfisCheckIters{ 0 };
    int selfisExpandHops{ 0 };
    int selfisRelaxIters{ 0 };
    bool doExcludeCrownsRegion = false; // from smoothing verts region
    bool doExcludeInterproximalRegion = false; // from smoothing verts region

    MLHELPERS_REFLECTED((initialRelaxIters)(selfisCheckIters)(selfisExpandHops)(selfisRelaxIters)(doExcludeCrownsRegion)(doExcludeInterproximalRegion))
};

struct DATAMODEL_CLASS FakeGingivaGeneratorParams
{
    // margin params
    bool doUniformizeContours{ true };

    // post-process params
    bool closeBottom{ true };

    // detalization params, minimum 2 for each
    MR::Vector2i marginGridResolution = MR::Vector2i( 6, 6 );
    int teethGapGridXResolution = 6;
    int gingivaGridZResolution = 15;

    // debug params
    float bezier1ZRatio_{ 0.0f };
    float bezier1OffsetRatio_{ 0.12f };
    float bezier2ZRatio_{ 0.1f };
    float bezier2OffsetRatio_{ 0.15f };
    float gapSmoothingRate_{ 1.0f };
    // mm; none, as in a case saved before the field, means 0: each margin grid corner at the extreme point
    std::optional<float> marginPivotSoftness;

    // Post-Bezier heuristic passes applied after the core control points are built.
    // Holds per-algorithm on/off Toggles (serialized) and numeric Settings (plugin-owned,
    // overwritten on every generation from the shared config key). See
    // FakeGingivaAdditionalProcessing::Params for documentation of the sub-fields.
    FakeGingivaAdditionalProcessing::Params heuristics;

    // Heavy-crowding support. Deliberately NOT reflected: the gingiva presets can be
    // overridden wholesale by the web config, and a reflected member absent from that override
    // aborts startup. FakeGingivaDeformPlugin fills both from technical.Gingiva.
    DataModel::CrowdingDetectionSettings crowdingDetection;
    DataModel::CrowdingGingivaSettings crowdingGingiva;

    FakeGingivaPostProcessParams postProcessParams;

    // The base kept here before the jaw kept it: the default of a preset, or what a case of version 7 is upgraded from.
    DATAMODEL_API std::optional<DataModel::GingivaBaseSettings> deprecatedGingivaBase() const;
private:
    friend class DataModel::FakeGingiva;
    void clearDeprecatedGingivaBase();

    std::optional<MR::Vector3f> deprecatedSinceV8OcclusalDirection_;
    std::optional<MR::Vector3f> deprecatedSinceV8FacialDirection_;
    std::optional<MR::Vector3f> deprecatedSinceV8OcclusalPlanePoint_;
    std::optional<float> deprecatedSinceV8BaseOcclusalShift_;
    std::optional<float> deprecatedSinceV8BaseWidth_;
    std::optional<float> deprecatedSinceV8BaseLingualShift_;
    std::optional<float> deprecatedSinceV8BottomInclinationAngle_;
public:
    MLHELPERS_REFLECTED(
        ( doUniformizeContours )
        ( closeBottom )( "baseOcclusalShift", deprecatedSinceV8BaseOcclusalShift_ )
        ( "baseWidth", deprecatedSinceV8BaseWidth_ )( "baseLingualShift", deprecatedSinceV8BaseLingualShift_ )
        ( marginGridResolution )( teethGapGridXResolution )( gingivaGridZResolution )
        ( bezier1ZRatio_ )( bezier1OffsetRatio_ )( bezier2ZRatio_ )( bezier2OffsetRatio_ )( gapSmoothingRate_ )
        ( heuristics )
        ( postProcessParams )( "bottomInclinationAngle", deprecatedSinceV8BottomInclinationAngle_ )
        ( marginPivotSoftness )
    )
};

// The per-jaw generator presets from technical.Gingiva.FakeGingivaParametersPresets.
struct DATAMODEL_CLASS FakeGingivaPresets
{
    using Preset = std::unordered_map<JawType, FakeGingivaGeneratorParams>;
    std::string defaultPreset;
    std::unordered_map<std::string, Preset> presets;
    MLHELPERS_REFLECTED( ( defaultPreset )( presets ) )
};

DATAMODEL_API const FakeGingivaPresets& getFakeGingivaPresets();
// The preset selected by default; empty when the config has no preset of that name.
DATAMODEL_API const FakeGingivaPresets::Preset& getDefaultFakeGingivaPreset();
// Default preset of the jaw; the C++ defaults when the config has no such preset or jaw.
DATAMODEL_API FakeGingivaGeneratorParams getDefaultFakeGingivaParams( const JawType jawType );

namespace DataModel
{

class FakeGingiva : public Gingiva
{
public:
    DATAMODEL_API FakeGingiva();
    FakeGingiva( FakeGingiva&& ) noexcept = default;
    FakeGingiva& operator=( FakeGingiva&& ) noexcept = default;
    virtual ~FakeGingiva() = default;

    constexpr static const char* TypeName() noexcept { return "FakeGingiva"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    FakeGingiva( ProtectedStruct, const FakeGingiva& obj ) : FakeGingiva( obj ) {}
    DATAMODEL_API void deserializeFieldsDental_( const Json::Value& root ) override;
    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;
    DATAMODEL_API virtual void serializeFields_( Json::Value& ) const override;

    DATAMODEL_API virtual void setThreadSafeGingivaDeformer( GingivaMeshDeformerFunc deformer ) override;

    // Drops the deprecated base of the params: the jaw keeps it.
    DATAMODEL_API void setGeneratorParams( FakeGingivaGeneratorParams generatorParams );
    FakeGingivaGeneratorParams getGeneratorParams() const { return generatorParams_; }

    const DentalContainer<MR::Contour3f>& getMargins() const { return margins_; }
    const void setMargins( DentalContainer<MR::Contour3f>&& margins ) { margins_ = std::move( margins ); }
protected:
    FakeGingiva( const FakeGingiva& other ) = default;

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
private:
    FakeGingivaGeneratorParams generatorParams_;
    DentalContainer<MR::Contour3f> margins_;
};

} // namespace DataModel
