#pragma once
#include "exports.h"

#include "DentalContainer.h"
#include "DentalMeshObject.h"
#include "GingivaBasis.h"
#include "JawPair.h"

#include "Geometry/BitSetUtils.h"

#include "MRMesh/MRBooleanOperation.h"
#include "MRMesh/MRMesh.h"

namespace DataModel
{

enum class PrintableModelCoordinateSystem
{
    Local, // use native coordinates
    Global, // take into account articulation and jaw pair transform ( as we see on screen )
    XYBase, // XY base coordinate system
};

enum class PrintableModelType
{
    Solid,
    HollowOpen,
    HollowClosed,
    Default = Solid
};

struct PrintableModelRegions
{
    DentalContainer<MR::FaceBitSet> attachments; // optional, it's possible to have >1 bitset-components per tooth
    DentalContainer<MR::FaceBitSet> crowns; // mandatory, exluding attachments' faces
    MR::FaceBitSet interproximal; // mandatory, >1 bitset-components
    MR::FaceBitSet fillers; // optional
    MR::FaceBitSet bottom; // mandatory
    MR::FaceBitSet labelOnGingiva; // engraving, optional
    MR::FaceBitSet labelOnTooth; // engraving, optional
    MR::FaceBitSet inner; // of a hollow model, optional
    MR::FaceBitSet fixtureBase; // may be subtractive and/or additive, optional
    MR::FaceBitSet fixtureLabels; // engravings after fixture base adding, may be subtractive and/or additive, optional

    void update( const MR::BooleanResultMapper& mapper, const MR::BooleanResultMapper::MapObject mapObjectType )
    {
        for ( auto attachmentIt : attachments )
            BitSetUtils::updateBitSetAfterBoolean( *attachmentIt, mapper, mapObjectType );

        for ( auto crownIt : crowns )
            BitSetUtils::updateBitSetAfterBoolean( *crownIt, mapper, mapObjectType );

        BitSetUtils::updateBitSetsAfterBoolean(
            mapper, mapObjectType, interproximal, fillers, bottom, labelOnGingiva, labelOnTooth, inner, fixtureBase,
            fixtureLabels );
    }

    void update( const std::function<void( MR::FaceBitSet& )>& lambda )
    {
        for ( auto attachmentIt : attachments )
            BitSetUtils::updateBitSetsWithLambda( lambda, *attachmentIt );

        for ( auto crownIt : crowns )
            BitSetUtils::updateBitSetsWithLambda( lambda, *crownIt );

        BitSetUtils::updateBitSetsWithLambda(
            lambda, interproximal, fillers, bottom, labelOnGingiva, labelOnTooth, inner, fixtureBase, fixtureLabels );
    }
};

// What a printable model is made of, as the export computes it: its mesh, in the model's local
// coordinates, the basis it was generated in (the origin on the cutting plane), and its regions.
// makePrintableModel makes the object from it.
struct PrintableModelGeometry
{
    MR::Mesh mesh;
    GingivaBasis basis;
    PrintableModelRegions regions;
};

// What an export step changes in a printable model or a matrix: the new mesh with its regions, the type and the
// trimline points if the step changes them, and what it adds. makeExtendedPrintableModel makes the copy from it.
struct PrintableModelExtension
{
    MR::Mesh mesh;
    PrintableModelRegions regions;
    std::optional<PrintableModelType> type;
    std::optional<std::vector<MR::Vector3f>> trimlinePoints;
    bool addsLabelOnGingiva = false;
    bool addsLabelOnTooth = false;
    bool addsFixtureBase = false;
    bool addsFillers = false;
};

class PrintableModel : public DentalMeshObject
{
public:
    DATAMODEL_API static float getMeshAssociationMaxDistance();

    DATAMODEL_API PrintableModel();
    PrintableModel( PrintableModel&& ) noexcept = default;
    PrintableModel& operator=( PrintableModel&& ) noexcept = default;
    virtual ~PrintableModel() = default;

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;

    constexpr static const char* TypeName() noexcept { return "PrintableModel"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    PrintableModel( ProtectedStruct, const PrintableModel& obj ) : PrintableModel( obj ) {}

    DATAMODEL_API std::vector<MR::MeshTriPoint> getTrimline() const;
    DATAMODEL_API void setTrimline( const std::vector<MR::MeshTriPoint>& trimline );

    std::vector<MR::Vector3f> getTrimlinePoints() const { return trimlinePoints_; }
    DATAMODEL_API void setTrimlinePoints( const std::vector<MR::Vector3f>& points );

    // Faces the trimline may project onto: all but the inner shell, the engraving and the fixture base.
    DATAMODEL_API MR::FaceBitSet getAllowedRegionForTrimline() const;

    TRIMLINE_USER_POINTS_TYPE getTrimlineType() const { return trimlineType_; }
    void setTrimlineType( TRIMLINE_USER_POINTS_TYPE type ) { trimlineType_ = type; }

    // True once the trimline was moved by hand, so the export pipeline stops recomputing it.
    bool isTrimlineEdited() const { return trimlineEdited_; }
    void setTrimlineEdited( bool edited ) { trimlineEdited_ = edited; }

    bool hasFillers() const { return hasFillers_; }
    void setHasFillers( bool hasFillers ) { hasFillers_ = hasFillers; }

    PrintableModelType getModelType() const { return modelType_; }
    void setModelType( PrintableModelType modelType ) { modelType_ = modelType; }

    bool hasLabelOnGingiva() const { return hasLabelOnGingiva_; }
    void setHasLabelOnGingiva( bool hasLabelOnGingiva ) { hasLabelOnGingiva_ = hasLabelOnGingiva; }

    bool hasLabelOnTooth() const { return hasLabelOnTooth_; }
    void setHasLabelOnTooth( bool hasLabelOnTooth ) { hasLabelOnTooth_ = hasLabelOnTooth; }

    bool hasFixtureBase() const { return hasFixtureBase_; }
    void setHasFixtureBase( bool hasFixtureBase ) { hasFixtureBase_ = hasFixtureBase; }

    const PrintableModelRegions& getRegions() const { return regions_; }
    DATAMODEL_API void setRegions( const PrintableModelRegions& regions );

    // struct for clone only dental data (not all data of object)
    struct DentalData : public DentalMeshObject::DentalData
    {
        DentalData( DentalMeshObject::DentalData&& baseData ) : DentalMeshObject::DentalData( std::move( baseData ) ) {}
        virtual ~DentalData() = default;
        PrintableModelRegions regions;
        std::vector<MR::Vector3f> trimlinePoints;
    };
    DATAMODEL_API virtual std::shared_ptr<DentalMeshObject::DentalData> cloneDentalData() const override;
    DATAMODEL_API virtual void swapDentalData( std::shared_ptr<DentalMeshObject::DentalData>& dentalData ) override;

    DATAMODEL_API virtual void onGeometryChanged(
        const std::shared_ptr<DentalMeshObject::DentalDataWithMesh>& backup ) override;
    DATAMODEL_API void onPrintableModelGeometryChanged(
        const std::shared_ptr<DentalMeshObject::DentalDataWithMesh>& backup,
        const float additionalAssociationDistance = 0.0f );
    DATAMODEL_API void updatePrintableModelMeshWithGeometry(
        const std::shared_ptr<MR::Mesh>& mesh, const float additionalAssociationDistance = 0.0f );
    // Packed mesh + regions remapped to the packed face IDs. For serialization to formats
    // that compact topology (STL drops invalid faces).
    DATAMODEL_API std::pair<MR::Mesh, PrintableModelRegions> makePackedCopy() const;
    DATAMODEL_API const std::optional<GingivaBasis>& getBasis() const { return basis_; }
    DATAMODEL_API void setBasis( const GingivaBasis& basis ) { basis_ = basis; }
protected:
    PrintableModel( const PrintableModel& ) = default;

    DATAMODEL_API virtual void swapBase_( MR::Object& ) override;
    DATAMODEL_API virtual void deserializeFieldsDental_( const Json::Value& root ) override;
    DATAMODEL_API virtual void serializeFields_( Json::Value& root ) const override;
    DATAMODEL_API virtual GeometryDataUpdater::ValidationResult validateDataForSerialize_() const override;

    DATAMODEL_API virtual void onMeshChanged() override;

    DATAMODEL_API virtual bool isNeedCloneDentalDataBeforeGeometryChanged_() override;

    void associateDataToNewMesh_(
        const std::shared_ptr<MR::Mesh>& oldMesh, const float additionalAssociationDistance = 0.0f );

    void updateCreases_();
    void updateProtectedRegion_();
    void updateBitSets_();

    std::vector<MR::Vector3f> trimlinePoints_;
    TRIMLINE_USER_POINTS_TYPE trimlineType_ = TRIMLINE_USER_POINTS_TYPE::BASIC;
    bool trimlineEdited_ = false;
    bool hasFillers_ = false;
    PrintableModelType modelType_ = PrintableModelType::Default; // solid or hollow
    bool hasLabelOnGingiva_ = false;
    bool hasLabelOnTooth_ = false;
    bool hasFixtureBase_ = false;

    PrintableModelRegions regions_;
    std::optional<GingivaBasis> basis_;
};

} // namespace DataModel
