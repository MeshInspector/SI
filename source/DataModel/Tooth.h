#pragma once
#include "exports.h"

#include "DentalMeshObject.h"
#include "JawPair.h"
#include "ToothId.h"
#include "ToothLandmarksModel.h"
#include "ToothStages.h"
#include "ToothType.h"

#include "Utils/JsonReflections.h"

namespace DataModel
{

enum class ExactToothType
{
    Tooth = 1,
    Pontic = 2,
    Any = 3
};

inline bool needTeeth( ExactToothType type )
{
    return int( type ) & int( ExactToothType::Tooth );
}

inline bool needPontics( ExactToothType type )
{
    return int( type ) & int( ExactToothType::Pontic );
}

class Tooth : public DentalMeshObject
{
public:
    DATAMODEL_API Tooth();
    Tooth( Tooth&& ) noexcept = default;
    Tooth& operator=( Tooth&& ) noexcept = default;
    virtual ~Tooth() = default;

    constexpr static const char* TypeName() noexcept { return _t( "Tooth" ); }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    Tooth( ProtectedStruct, const Tooth& obj ) : Tooth( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;
    DATAMODEL_API virtual std::shared_ptr<Object> shallowClone() const override;

    const ToothID getToothID() const { return toothID_; }
    void setToothID( const ToothID toothID )
    {
        assert( toothID.isValid() );
        toothID_ = toothID;
    }

    // setup Basis Vectors (x - mesial, y - buccal, z - occlusal) and origin (b).
    // Check and correct orthonormalization of basis
    DATAMODEL_API void setAnatomicalBasis( const MR::AffineXf3f& basis );

    // Get tooth directions and center as xf transform;
    DATAMODEL_API MR::AffineXf3f getAnatomicalBasis() const;

    // update current anatomical basis onto given xf. It support non linear (scaling) xf and keep basis orthonormalyzed
    DATAMODEL_API void updateAnatomicalBasis( MR::AffineXf3f xf );

    DATAMODEL_API const MR::Vector3f& getOcclusalDirection() const { return occlusalDirection_; }
    DATAMODEL_API void setOcclusalDirection( const MR::Vector3f& occlusalDirection );

    DATAMODEL_API const MR::Vector3f& getBuccalDirection() const { return buccalDirection_; }
    DATAMODEL_API void setBuccalDirection( const MR::Vector3f& buccalDirection );

    DATAMODEL_API const MR::Vector3f& getMesialDirection() const;

    DATAMODEL_API const MR::Vector3f& getOrigin() const;
    DATAMODEL_API void setOrigin( const MR::Vector3f& center );

    DATAMODEL_API MR::AffineXf3f getBasis() const;

    // Use calcToothStageTransform() for current tooth XF calculation
    DATAMODEL_API const ToothStages& getStages() const;
    DATAMODEL_API ToothStages& getStages();

    DATAMODEL_API void setStagesSplitFlag( bool flag );
    DATAMODEL_API bool getStagesSplitFlag();

    DATAMODEL_API void setMatchedToLibraryTooth( const bool set ) { matchedToLibraryTooth_ = set; }
    DATAMODEL_API bool isMatchedToLibraryTooth() const { return matchedToLibraryTooth_; }

    DATAMODEL_API const std::optional<MR::FaceBitSet>& getCrownFaces() const { return crownFaces_; }
    DATAMODEL_API void setCrownFaces( const MR::FaceBitSet& crown ) { crownFaces_ = crown; };

    DATAMODEL_API std::optional<MR::Vector3f> getLandmarkAxis( ToothLandmarkAxis lmAxis ) const;
    DATAMODEL_API void setLandmarkAxis( ToothLandmarkAxis lmAxis, const MR::Vector3f& newAxis );

    DATAMODEL_API std::optional<MR::Vector3f> getLandmarkPoint( ToothLandmarkPoint lmPoint ) const;
    DATAMODEL_API void setLandmarkPoint( ToothLandmarkPoint lmPoint, const MR::Vector3f& newPoint );

    // struct for clone only dental data (not all data of object)
    struct DentalData : public DentalMeshObject::DentalData
    {
        DentalData( DentalMeshObject::DentalData&& baseData ) : DentalMeshObject::DentalData( std::move( baseData ) ) {}
        virtual ~DentalData() = default;
        std::optional<MR::FaceBitSet> crown;
    };
    DATAMODEL_API virtual std::shared_ptr<DentalMeshObject::DentalData> cloneDentalData() const override;
    DATAMODEL_API virtual void swapDentalData( std::shared_ptr<DentalMeshObject::DentalData>& dentalData ) override;

    DATAMODEL_API virtual void onGeometryChanged(
        const std::shared_ptr<DentalMeshObject::DentalDataWithMesh>& backup ) override;
protected:
    Tooth( const Tooth& );
    void copyInternalData_( const Tooth& );

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
    DATAMODEL_API virtual void serializeFields_( Json::Value& root ) const override;
    DATAMODEL_API virtual void deserializeFieldsDental_( const Json::Value& root ) override;
    DATAMODEL_API virtual GeometryDataUpdater::ValidationResult validateDataForSerialize_() const override;
    DATAMODEL_API virtual bool isNeedCloneDentalDataBeforeGeometryChanged_() override;
private:
    void updateBuccalDirection_();

    void serializeLandmarks_( Json::Value& root ) const;
    void deserializeLandmarks_( const Json::Value& root );

    ToothID toothID_;
    LandmarksModel landmarksModel_;

    MR::Vector3f buccalDirection_;
    MR::Vector3f occlusalDirection_;
    std::optional<MR::FaceBitSet> crownFaces_;
    mutable std::optional<MR::Vector3f> mesialDirection_;
    mutable std::optional<MR::Vector3f> origin_;

    ToothStages stages_;

    bool stagesSplitFlag_ = false; // TODO: move it to staging widget

    bool matchedToLibraryTooth_ = false;
};

} // namespace DataModel
