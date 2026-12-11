#pragma once
#include "exports.h"

#include "BaseRingLayout.h"
#include "DentalMeshObject.h"
#include "GingivaBasis.h"
#include "RealGingivaMarkup.h"
#include "RealGingivaParams.h"
#include "RealGingivaTrimline.h"

namespace DataModel
{

// What a real gingiva is built from: the zero-stage mesh and everything a deformer reads beside it.
struct RealGingivaGeometry
{
    MR::Mesh zeroStageMesh;
    RealGingivaMarkup markup;
    GingivaBasis basis;
    DentalContainer<MR::AffineXf3f> zeroStageToothXfs; // jaw-local, the ones the mesh was built with
    MR::VertBitSet wallSeeds; // the margin and bridge vertices near which the wall turns to the fake profile
    ZeroStageParams params; // the ones it was built with, and its wall is stood again with
    std::optional<RealGingivaTrimline> trimline; // the cutting line it was built along; empty when not known
    // mm its base was shifted lingually beyond the jaw's own, fitted to the cut; none in a case saved before
    std::optional<float> automaticBaseShift;
    std::optional<BaseRingLayout>
        baseRing; // what its wall stands on, to be laid out on a stage; none in a case saved before
};

// The real gingiva built on stage 0 with its markup; a hidden child of RealGingiva, saved as its own model.
class ZeroStageGingiva : public DentalMeshObject
{
public:
    DATAMODEL_API ZeroStageGingiva();
    ZeroStageGingiva( ZeroStageGingiva&& ) noexcept = default;
    ZeroStageGingiva& operator=( ZeroStageGingiva&& ) noexcept = default;
    virtual ~ZeroStageGingiva() = default;

    constexpr static const char* TypeName() noexcept { return "ZeroStageGingiva"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    ZeroStageGingiva( ProtectedStruct, const ZeroStageGingiva& obj ) : ZeroStageGingiva( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;

    // The only way to give it a mesh: the object is fully protected, and setMesh() refuses such objects.
    DATAMODEL_API void setGeometry( RealGingivaGeometry geometry );
    // A copy of everything setGeometry() took.
    DATAMODEL_API RealGingivaGeometry getGeometry() const;

    const RealGingivaMarkup& getMarkup() const { return markup_; }
    const GingivaBasis& getBasis() const { return basis_; }
    // Jaw-local tooth transforms the mesh was built with; the deformers measure movement from these.
    const DentalContainer<MR::AffineXf3f>& getToothXfs() const { return toothXfs_; }
    // What the wall was stood with, to stand it again; empty in a case saved before it was kept.
    const MR::VertBitSet& getWallSeeds() const { return wallSeeds_; }
    const ZeroStageParams& getParams() const { return params_; }
    // The cutting line it was built along; empty in a case saved before it was kept.
    const std::optional<RealGingivaTrimline>& getTrimline() const { return trimline_; }
    const std::optional<float>& getAutomaticBaseShift() const { return automaticBaseShift_; }
    const BaseRingLayout* getBaseRingLayout() const { return baseRing_ ? &*baseRing_ : nullptr; }
protected:
    ZeroStageGingiva( const ZeroStageGingiva& other ) = default;

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
    DATAMODEL_API virtual void serializeFields_( Json::Value& root ) const override;
    DATAMODEL_API virtual void deserializeFieldsDental_( const Json::Value& root ) override;
    DATAMODEL_API virtual GeometryDataUpdater::ValidationResult validateDataForSerialize_() const override;
private:
    RealGingivaMarkup markup_;
    GingivaBasis basis_;
    DentalContainer<MR::AffineXf3f> toothXfs_;
    MR::VertBitSet wallSeeds_;
    ZeroStageParams params_;
    std::optional<RealGingivaTrimline> trimline_;
    std::optional<float> automaticBaseShift_;
    std::optional<BaseRingLayout> baseRing_;
};

} // namespace DataModel
