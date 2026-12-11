#pragma once
#include "exports.h"

#include "DentalMeshObject.h"
#include "GingivaBasis.h"
#include "JawType.h"

#include "Geometry/BitSetUtils.h"

#include "MRMesh/MRBooleanOperation.h"

namespace DataModel
{

struct GingivaRegions
{
    MR::FaceBitSet crown; // not saved: the zero stage's is the union of its markup's underTooth
    MR::FaceBitSet interproximal;
    MR::FaceBitSet wall;
    MR::FaceBitSet bottom;
    MR::UndirectedEdgeBitSet bottomBoundary; // not saved: a loaded mesh numbers its edges anew

    void update( const MR::BooleanResultMapper& mapper, const MR::BooleanResultMapper::MapObject mapObjectType )
    {
        BitSetUtils::updateBitSetsAfterBoolean(
            mapper, mapObjectType, crown, interproximal, wall, bottom, bottomBoundary );
    }

    // Finds bottomBoundary anew round the bottom faces: a loaded mesh keeps its face ids, not its edge ids.
    DATAMODEL_API void restoreBottomBoundary( const MR::MeshTopology& topology );
    // Keeps only the faces the topology still has, and finds bottomBoundary anew round what is left.
    DATAMODEL_API void dropDeletedFaces( const MR::MeshTopology& topology );

    MLHELPERS_REFLECTED( ( interproximal )( wall )( bottom ) )
};

struct GingivaResult
{
    MR::Mesh mesh;
    GingivaRegions regions;
    GingivaBasis basis;
};

using GingivaMeshDeformerFunc = std::function<MR::Expected<GingivaResult>( JawType, int, bool /*isRealTime*/ )>;

// Starting from DataModel v.2 Gingiva is not independent object. It is interface for different types of gingiva with
// different deformers. During new gingiva model creation one needs inheres from Gingiva and define deleted methods and
// threadSafeDeformer_;
class Gingiva : public DentalMeshObject
{
public:
    DATAMODEL_API Gingiva();
    Gingiva( Gingiva&& ) noexcept = default;
    Gingiva& operator=( Gingiva&& ) noexcept = default;
    virtual ~Gingiva() = default;

    constexpr static const char* TypeName() noexcept { return "Gingiva"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    Gingiva( ProtectedStruct, const Gingiva& obj ) : Gingiva( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override = 0;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override = 0;

    // EK: why virtual?
    DATAMODEL_API virtual void setThreadSafeGingivaDeformer( GingivaMeshDeformerFunc deformer );
    // isRealTime=false runs full export post-processing; true reproduces the lightweight on-screen preview
    [[nodiscard]] DATAMODEL_API virtual MR::Expected<GingivaResult> generatePerStageMesh(
        const int stage, const bool isRealTime = false ) const;
    // Whether generatePerStageMesh can run: the plugin serving this model has given it a deformer.
    [[nodiscard]] bool hasThreadSafeGingivaDeformer() const { return bool( threadSafeDeformer_ ); }

    const GingivaRegions& getRegions() const { return regions_; };
    DATAMODEL_API void setRegions( const GingivaRegions& regions );

    // Takes a freshly built mesh and its regions, the creases from the bottom boundary, and protects the mesh
    // fully; the colours are the caller's. Main thread only.
    DATAMODEL_API void setGeometry( MR::Mesh mesh, const GingivaRegions& regions );
    // Moves the vertices of the mesh setGeometry gave, topology and regions kept: no new index buffers. Main thread.
    DATAMODEL_API void setPoints( MR::VertCoords points );

    const JawType getJawType() const;
protected:
    Gingiva( const Gingiva& );

    virtual void swapBase_( MR::Object& other ) override = 0;

    void updateProtectedRegion_();
    // obtained during the generation process
    GingivaRegions regions_;
    // function for thread-safe generate gingiva mesh for particular stage.
    GingivaMeshDeformerFunc threadSafeDeformer_;
};

} // namespace DataModel
