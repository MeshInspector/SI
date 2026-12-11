#include "FakeGingiva.h"

#include "Case.h"
#include "DentalMeshObject.h"
#include "Jaw.h"

#include "Settings/global_config.h"
#include "Utils/JsonReflections.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"

// #pragma optimize( "", off )

namespace DataModel
{

MR_ADD_CLASS_FACTORY( FakeGingiva )

FakeGingiva::FakeGingiva() : Gingiva()
{
    setLocked( true );
}

std::shared_ptr<MR::Object> FakeGingiva::clone() const
{
    auto res = std::make_shared<FakeGingiva>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    res->setCreases( data_.creases );
    return res;
};

std::shared_ptr<MR::Object> FakeGingiva::shallowClone() const
{
    auto res = std::make_shared<FakeGingiva>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

void FakeGingiva::serializeFields_( Json::Value& root ) const
{
    Gingiva::serializeFields_( root );
    root["GeneratorParams"] = MLHelpers::JsonReflection::serializeObject( generatorParams_ );
}

void FakeGingiva::deserializeFieldsDental_( const Json::Value& root )
{
    Gingiva::deserializeFieldsDental_( root );
    if ( !root["GeneratorParams"].empty() )
    {
        // a case saved before may lack the members added since, doUniformizeContours among them
        if ( DeserializationGuard::getDataModelVersion() >= StrictReflectionDataModelVersion )
            MLHelpers::JsonReflection::deserializeObject( generatorParams_, root["GeneratorParams"] );
        else
            MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowMissingItems>(
                generatorParams_, root["GeneratorParams"] );
    }
    MLHelpers::JsonReflection::deserializeObject(
        generatorParams_.deprecatedSinceV8OcclusalDirection_, root["GeneratorParamsOcclusalDirection"] );
    MLHelpers::JsonReflection::deserializeObject(
        generatorParams_.deprecatedSinceV8OcclusalPlanePoint_, root["GeneratorParamsOcclusalPlanePoint"] );
    MLHelpers::JsonReflection::deserializeObject(
        generatorParams_.deprecatedSinceV8FacialDirection_, root["GeneratorParamsFacialDirection"] );
}

void FakeGingiva::swapBase_( MR::Object& other )
{
    if ( auto otherObject = other.asType<FakeGingiva>() )
    {
        std::swap( *this, *otherObject );
    }
    else
    {
        assert( false );
    }
};

void FakeGingiva::setThreadSafeGingivaDeformer( GingivaMeshDeformerFunc deformer )
{
    threadSafeDeformer_ = deformer;
}

void FakeGingiva::setGeneratorParams( FakeGingivaGeneratorParams generatorParams )
{
    generatorParams.clearDeprecatedGingivaBase();
    generatorParams_ = std::move( generatorParams );
}

} // namespace DataModel

std::optional<DataModel::GingivaBaseSettings> FakeGingivaGeneratorParams::deprecatedGingivaBase() const
{
    if ( !deprecatedSinceV8BaseOcclusalShift_ || !deprecatedSinceV8BaseWidth_ || !deprecatedSinceV8BaseLingualShift_ )
        return std::nullopt;
    // a preset carries no directions: they are the jaw's, and a zero basis is what the callers replace with them
    return DataModel::GingivaBaseSettings{
        .occlusalDirection = deprecatedSinceV8OcclusalDirection_.value_or( MR::Vector3f() ),
        .facialDirection = deprecatedSinceV8FacialDirection_.value_or( MR::Vector3f() ),
        .occlusalPlanePoint = deprecatedSinceV8OcclusalPlanePoint_.value_or( MR::Vector3f() ),
        .bottomInclinationAngle = deprecatedSinceV8BottomInclinationAngle_.value_or( 0.f ),
        .baseOcclusalShift = *deprecatedSinceV8BaseOcclusalShift_,
        .baseWidth = *deprecatedSinceV8BaseWidth_,
        .baseLingualShift = *deprecatedSinceV8BaseLingualShift_ };
}

void FakeGingivaGeneratorParams::clearDeprecatedGingivaBase()
{
    deprecatedSinceV8OcclusalDirection_.reset();
    deprecatedSinceV8FacialDirection_.reset();
    deprecatedSinceV8OcclusalPlanePoint_.reset();
    deprecatedSinceV8BaseOcclusalShift_.reset();
    deprecatedSinceV8BaseWidth_.reset();
    deprecatedSinceV8BaseLingualShift_.reset();
    deprecatedSinceV8BottomInclinationAngle_.reset();
}

const FakeGingivaPresets& getFakeGingivaPresets()
{
    return MLHelpers::getConfig<FakeGingivaPresets, "technical.Gingiva.FakeGingivaParametersPresets">();
}

const FakeGingivaPresets::Preset& getDefaultFakeGingivaPreset()
{
    static const FakeGingivaPresets::Preset cNoPreset;
    const FakeGingivaPresets& presets = getFakeGingivaPresets();
    const auto presetIt = presets.presets.find( presets.defaultPreset );
    if ( presetIt != presets.presets.end() )
        return presetIt->second;
    Logs::warn( "Fake gingiva preset '{}' is not in the config, using the defaults", presets.defaultPreset );
    return cNoPreset;
}

FakeGingivaGeneratorParams getDefaultFakeGingivaParams( const JawType jawType )
{
    const FakeGingivaPresets::Preset& preset = getDefaultFakeGingivaPreset();
    const auto jawIt = preset.find( jawType );
    return jawIt == preset.end() ? FakeGingivaGeneratorParams{} : jawIt->second;
}
