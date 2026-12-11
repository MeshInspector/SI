#pragma once
#include "exports.h"

#include "DentalObject.h"
#include "JawType.h"
#include "ToothPairId.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MRPlane3.h"

namespace DataModel
{

class FillerData : public DentalObject
{
public:
    FillerData() = default;
    FillerData( FillerData&& ) noexcept = default;
    FillerData& operator=( FillerData&& ) noexcept = default;
    virtual ~FillerData() = default;

    constexpr static const char* TypeName() noexcept { return "FillerData"; }
    virtual const char* typeName() const noexcept override { return TypeName(); }

    // this ctor is public only for std::make_shared used inside clone()
    FillerData( ProtectedStruct, const FillerData& obj ) : FillerData( obj ) {}

    DATAMODEL_API virtual std::shared_ptr<MR::Object> clone() const override;

    DATAMODEL_API const ToothPairId& getToothPairId() const;
    DATAMODEL_API void setToothPairId( const ToothPairId& toothID );

    DATAMODEL_API const JawType getJawType() const;

    struct Data
    {
        struct SliceData
        {
            MR::Contour3f contourPoints;
            MR::BitSet controlPointsBV;
            MR::Plane3f plane;

            // Coordinates are in tooth local coordinate system.
            // If not they are global and slice does not follow tooth.
            bool isToothLocal = true;

            bool operator==( const SliceData& ) const = default;

            MLHELPERS_REFLECTED(("contourPoints", contourPoints)("controlPointsBV", controlPointsBV)("plane", plane)("isToothLocal", isToothLocal))
        };

        SliceData sideA;
        SliceData sideB;

        // intermediate segment
        SliceData sideI;

        // NOTE: we have similar struct for Attachment. We may want it as a separate class
        struct StagesRange
        {
            int stageStart = 0;
            int stageEnd = INT_MAX;
            auto operator<=>( const StagesRange& ) const = default;
            MLHELPERS_REFLECTED(("stageStart", stageStart)("stageEnd", stageEnd))
        };
        StagesRange stagesRange;

        bool operator==( const Data& ) const = default;

        MLHELPERS_REFLECTED(("sideA", sideA)("sideB", sideB)("sideI", sideI)("stagesRange", stagesRange))
    };

    Data data;
protected:
    FillerData( const FillerData& );

    DATAMODEL_API virtual void swapBase_( MR::Object& other ) override;
    DATAMODEL_API virtual void serializeFields_( Json::Value& root ) const override;
    DATAMODEL_API virtual void deserializeFieldsDental_( const Json::Value& root ) override;
private:
    ToothPairId toothPairId_;
};

} // namespace DataModel
