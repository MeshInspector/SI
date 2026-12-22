#pragma once

#include "Attachment.h"
#include "DentalBitset.h"
#include "DentalMeshObject.h"

namespace DataModel
{
// Standard attachment dirs.
// All loaded shapes must follow such orientation.
namespace AttachmentDirs
{
// if looking from outside on glued attachment
static constexpr MR::Vector3f rightDir = MR::Vector3f::plusX();
static constexpr MR::Vector3f leftDir = -rightDir;

// Direction from glued surface to tooth
static constexpr MR::Vector3f toothDir = MR::Vector3f::plusY();
static constexpr MR::Vector3f outDir = -toothDir;

// Up and down dirs for glued surface
static constexpr MR::Vector3f upDir = MR::Vector3f::plusZ();
static constexpr MR::Vector3f downDir = -upDir;
}; // namespace AttachmentDirs

struct VolumeModificationParams
{
    DataModel::Attachment::VolumeModificationType defaultVolumeModificationType =
        DataModel::Attachment::VolumeModificationType::NO_VOLUME_MODIFICATION;

    // Later restrictions on allowed modification may be added.

    MLHELPERS_REFLECTED(("defaultVolumeModificationType", defaultVolumeModificationType))
};

struct AttachmentBasis
{
    // Central point
    MR::Vector3f point;
    // direction to tooth (normal of surface being glued to tooth)
    MR::Vector3f toothDir;

    // Attachment is expected to be glued  with this direction
    // to be roughly not very far from tooth occlusal direction.
    MR::Vector3f upDir;

    MLHELPERS_REFLECTED(("point", point)("toothDir", toothDir)("upDir", upDir))
};

// This is a library shape.
// It is loaded from library.
class AttachmentShape : public DentalMeshObject
{
public:
    AttachmentShape() = default;
    AttachmentShape( AttachmentShape&& ) noexcept = default;
    AttachmentShape& operator=( AttachmentShape&& ) noexcept = default;
    virtual ~AttachmentShape() = default;

    constexpr static const char* TypeName() noexcept { return "AttachmentShape"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    AttachmentShape( ProtectedStruct, const AttachmentShape& obj ) : AttachmentShape( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;

    DATAMODEL_API void setShapeName( const std::string& shapeName ) { shapeName_ = shapeName; }
    DATAMODEL_API const std::string& getShapeName() const { return shapeName_; }

    DATAMODEL_API void setAllowedRange( const DentalBitset& allowedRange ) { allowedRange_ = allowedRange; }
    DATAMODEL_API const DentalBitset& getAllowedRange() const { return allowedRange_; }

    DATAMODEL_API void setVolumeModificationParams( const VolumeModificationParams& params )
    {
        volumeModificationParams_ = params;
    }
    DATAMODEL_API VolumeModificationParams getVolumeModificationParams() { return volumeModificationParams_; }

    // The checks an attachment placed from this shape takes no part in, from the shape's json in the library
    void setCheckExceptions( const AttachmentCheckExceptions& exceptions ) { checkExceptions_ = exceptions; }
    const AttachmentCheckExceptions& getCheckExceptions() const { return checkExceptions_; }
protected:
    AttachmentShape( const AttachmentShape& );
    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
private:
    std::string shapeName_; // Each shape in library has name.
    DentalBitset allowedRange_; // We may want to restrict usage to only some class of teeth.
    VolumeModificationParams volumeModificationParams_;
    AttachmentCheckExceptions checkExceptions_;
};

} // namespace DataModel
