#pragma once
#include "exports.h"

#include "SmileInspectorBasicUtils/ScansColoringComputer.h"

#include "DataModel/DentalContainerThreadSafe.h"

#include "MRMesh/MRMeshDistance.h"

namespace DataModel
{
struct ToothOcclusion;
}

namespace TeethOcclusion
{

class WorldBBoxes
{
public:
    WorldBBoxes();
    void setJawPair( const std::shared_ptr<DataModel::JawPair>& jawPair );
    void resetWorldBBoxes();
    void resetWorldBBox( const ToothID tid );
    const MR::Box3f getWorldBBox( const ToothID tid );
    void calculateWorldBBoxes( const JawType jawType, const DataModel::ExactToothType toothType );
private:
    struct Data
    {
        MR::Box3f bbox;
        MR::AffineXf3f xf;
    };
    DentalContainer<std::optional<Data>> worldBBoxes_;
    DentalContainerThreadSafe<std::optional<Data>> worldBBoxesThreadSafe_;
    std::shared_ptr<DataModel::JawPair> jawPair_;
};

class CachedTeethOcclusionTacker
{
public:
    COREPLUGINS_API static CachedTeethOcclusionTacker& instanceRef();

    COREPLUGINS_API void start( const DataModel::ExactToothType toothType );
    COREPLUGINS_API void stop();

    COREPLUGINS_API std::optional<DataModel::ToothOcclusion> getOcclusion( const ToothID tid ) const;

    COREPLUGINS_API void updateSettings( const float depthLimit, const float coloringLimit );

    // return updated teeth ids
    COREPLUGINS_API DentalBitset
    updateOcclusions( const DentalBitset& teethForUpdateIds, const DentalBitset& teethIds, const bool force = false );
private:
    CachedTeethOcclusionTacker();

    DentalBitset collectTeethForComputing_( const DentalBitset& teethForUpdateIds, const DentalBitset& teethIds );
    void compute_( const DentalBitset& teethForUpdateIds, const DentalBitset& teethIds, const bool parallel = true );
    void updateSingleOcclusion_( const ToothID id, const DentalBitset& teethIds );

    std::shared_ptr<DataModel::JawPair> jawPair_;
    DentalContainer<std::shared_ptr<DataModel::ToothOcclusion>> occlusions_;
    DentalContainerThreadSafe<std::shared_ptr<DataModel::ToothOcclusion>> occlusionsThreadSafe_;
    WorldBBoxes worldBBoxes_;

    boost::signals2::scoped_connection dataConnection_;

    float maxOcclusionDepthSq_ = 0.f;
    float positiveDistanceLimit_ = 0.f;
    float positiveDistanceLimitSq_ = 0.f;

    // set when start
    DataModel::ExactToothType toothType_ = DataModel::ExactToothType::Any;

    mutable std::shared_mutex mutex_;
};

} // namespace TeethOcclusion
