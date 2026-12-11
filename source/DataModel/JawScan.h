#pragma once
#include "exports.h"

#include "DataModelUtils.h"
#include "DentalContainer.h"
#include "DentalMeshObject.h"
#include "JawType.h"

#include "MRMesh/MRMeshTriPoint.h"

namespace DataModel
{

class JawScan : public DentalMeshObject
{
public:
    JawScan() = default;
    JawScan( JawScan&& ) noexcept = default;
    JawScan& operator=( JawScan&& ) noexcept = default;
    virtual ~JawScan() = default;

    constexpr static const char* TypeName() noexcept { return "JawScan"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    JawScan( ProtectedStruct, const JawScan& obj ) : JawScan( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;

    const JawType getJawType() const { return type_; }
    void setJawType( const JawType type ) { type_ = type; }

    DATAMODEL_API void addTeethAreaPoints(
        const std::vector<MR::MeshTriPoint>& points, const ToothID tid, const bool isOrderedContour );
    DATAMODEL_API void clearTeethAreaPoints();
    DATAMODEL_API void applyXfToTeethAreaPoints( const MR::AffineXf3f& xf );
    DATAMODEL_API std::vector<std::pair<std::vector<MR::MeshTriPoint>, ToothID>> getTeethAreaPoints() const;
    DATAMODEL_API std::vector<bool> getTeethAreaIsOrderedContours() const;

    void setTeethArea( const DentalContainer<MR::FaceBitSet>& teethArea ) { teethArea_ = teethArea; }
    const DentalContainer<MR::FaceBitSet>& getTeethArea() { return teethArea_; }
    const std::vector<std::pair<std::vector<MR::Vector3f>, ToothID>>& getTeethAreaPointsVec() const
    {
        return teethAreaPoints_;
    }
    void setTeethAreaPointsVec( std::vector<std::pair<std::vector<MR::Vector3f>, ToothID>> pts )
    {
        teethAreaPoints_ = std::move( pts );
    }
    void setTrimLine( std::vector<MR::MeshTriPoint>&& trimline ) { trimline_ = trimline; };
    const std::vector<MR::MeshTriPoint>& getTrimLine() const { return trimline_; };

    void setNightguardTrimLine( std::vector<MR::Vector3f>&& trimline ) { nightguardTrimline_ = std::move( trimline ); };
    const std::vector<MR::Vector3f>& getNightguardTrimLine() const { return nightguardTrimline_; };

    // struct for clone only dental data (not all data of object)
    struct DentalData : public DentalMeshObject::DentalData
    {
        DentalData( DentalMeshObject::DentalData&& baseData ) : DentalMeshObject::DentalData( std::move( baseData ) ) {}
        virtual ~DentalData() = default;
        std::vector<std::pair<std::vector<MR::Vector3f>, ToothID>> teethAreaPoints;
        std::vector<bool> teethAreaIsOrderedContours;
        DentalContainer<MR::FaceBitSet> teethArea;
        std::vector<MR::MeshTriPoint> trimline;
    };
    DATAMODEL_API virtual std::shared_ptr<DentalMeshObject::DentalData> cloneDentalData() const override;
    DATAMODEL_API virtual void swapDentalData( std::shared_ptr<DentalMeshObject::DentalData>& dentalData ) override;
    DATAMODEL_API void resetDentalData() override;

    DATAMODEL_API virtual void onGeometryChanged(
        const std::shared_ptr<DentalMeshObject::DentalDataWithMesh>& backup ) override;
protected:
    JawScan( const JawScan& ) = default;

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
    DATAMODEL_API virtual void serializeFields_( Json::Value& root ) const override;
    DATAMODEL_API virtual void deserializeFieldsDental_( const Json::Value& root ) override;
    DATAMODEL_API virtual GeometryDataUpdater::ValidationResult validateDataForSerialize_() const override;
    DATAMODEL_API virtual bool isNeedCloneDentalDataBeforeGeometryChanged_() override;
private:
    JawType type_ = JawType::Unknown;
    std::vector<std::pair<std::vector<MR::Vector3f>, ToothID>> teethAreaPoints_;
    std::vector<bool> teethAreaIsOrderedContours_;
    DentalContainer<MR::FaceBitSet> teethArea_;
    std::vector<MR::MeshTriPoint> trimline_;
    std::vector<MR::Vector3f> nightguardTrimline_;
};

} // namespace DataModel
