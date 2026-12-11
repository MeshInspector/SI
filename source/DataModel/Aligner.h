#pragma once

#include "exports.h"

#include "DentalMeshObject.h"

#include "MRMesh/MRMesh.h"

namespace DataModel
{

struct AlignerRegions
{
    MR::FaceBitSet inner;
};

// What an aligner is made of, as the export computes it: its mesh, placed by xf, and the faces that lie
// against the model. makeAligner makes the object from it.
struct AlignerGeometry
{
    MR::Mesh mesh;
    MR::AffineXf3f xf;
    MR::FaceBitSet inner;
};

class Aligner : public DentalMeshObject
{
public:
    DATAMODEL_API Aligner();
    Aligner( Aligner&& ) noexcept = default;
    Aligner& operator=( Aligner&& ) noexcept = default;
    virtual ~Aligner() = default;

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;

    constexpr static const char* TypeName() noexcept { return "Aligner"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    const AlignerRegions& getRegions() const { return regions_; };
    DATAMODEL_API void setRegions( const AlignerRegions& regions );

    Aligner( ProtectedStruct, const Aligner& obj ) : Aligner( obj ) {}
protected:
    Aligner( const Aligner& );

    void updateProtectedRegion_();

    AlignerRegions regions_;

    DATAMODEL_API void swapBase_( MR::Object& ) override;
    DATAMODEL_API void deserializeFieldsDental_( const Json::Value& root ) override;
    DATAMODEL_API void serializeFields_( Json::Value& root ) const override;
    DATAMODEL_API GeometryDataUpdater::ValidationResult validateDataForSerialize_() const override;
};

} // namespace DataModel
