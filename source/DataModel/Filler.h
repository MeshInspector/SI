#pragma once

#include "exports.h"

#include "DentalMeshObject.h"
#include "ToothId.h"

#include "MRMesh/MRMesh.h"

namespace DataModel
{

// What a filler is made of, as the export computes it: its mesh between the two teeth, and whether it was built
// from the fillers the user drew. makeFiller makes the object from it.
struct FillerGeometry
{
    MR::Mesh mesh;
    ToothID first;
    ToothID second;
    bool manual = false;
};

class Filler : public DentalMeshObject
{
public:
    DATAMODEL_API Filler();
    Filler( Filler&& ) noexcept = default;
    Filler& operator=( Filler&& ) noexcept = default;
    virtual ~Filler() = default;

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;

    constexpr static const char* TypeName() noexcept { return "Filler"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    Filler( ProtectedStruct, const Filler& obj ) : Filler( obj ) {}
protected:
    Filler( const Filler& );

    DATAMODEL_API void swapBase_( MR::Object& ) override;
    DATAMODEL_API void deserializeFieldsDental_( const Json::Value& root ) override;
    DATAMODEL_API void serializeFields_( Json::Value& root ) const override;
};

} // namespace DataModel
