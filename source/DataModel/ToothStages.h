#pragma once

#include "exports.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRAffineXf3.h"

#include <map>
#include <optional>

namespace DataModel
{

enum class StagingKeyPointType
{
    Initial = 0,
    Manual,
    Calculated, // TODO: Implement support of Calculated stages
    Final,
    Overcorrection // TODO: Implement support of Overcorrection stages
};

// Who put the key point there. Kept apart from the type, which says what role the key point plays in the plan:
// a Final key point is placed by someone too, so the two are not alternatives.
enum class StagingKeyPointOrigin
{
    Unknown = 0, // came from a case saved before origins existed, or is a structural bound of the plan
    Doctor, // placed or edited by hand
    Strategy, // produced by a staging strategy
    Resolver, // produced by collision resolving
    Import, // came in with a revision or staging JSON
    Planner // produced by the stage-by-stage planner
};

// Cases saved before origins existed have no such field; they load as Unknown rather than failing.
inline StagingKeyPointOrigin adl_defaultDeserializedEnumValue( StagingKeyPointOrigin )
{
    return StagingKeyPointOrigin::Unknown;
}

enum class PonticKeyPointType
{
    Auto,
    Manual
};

enum class ToothMotionType
{
    All,
    Translation,
    Rotation,
    Invalid
};
const std::vector<std::string> toothMotionTypeNames = { "All", "Translation", "Rotation" };

struct MovementFilter
{
    bool showAllTranslation = true;
    bool showOcclusal = true;
    bool showMesial = true;
    bool showBuccal = true;

    bool showAllRotation = true;
    bool showRotation = true;
    bool showInclination = true;
    bool showAngulation = true;

    bool isTranslationFiltered() const { return !( showAllTranslation && showOcclusal && showMesial && showBuccal ); }
    bool isRotationFiltered() const
    {
        return !( showAllRotation && showRotation && showInclination && showAngulation );
    }
    bool isFilterOn() const { return isTranslationFiltered() || isRotationFiltered(); }

    MLHELPERS_REFLECTED((showAllTranslation) (showOcclusal) (showMesial) (showBuccal) (showAllRotation) (showRotation) (showInclination) (showAngulation))
};

struct StagingKeyPoint
{
    StagingKeyPoint() = default;
    StagingKeyPoint(
        const MR::AffineXf3f& xf_, StagingKeyPointType t = StagingKeyPointType::Manual, MovementFilter filter = {},
        ToothMotionType motion = ToothMotionType::All, PonticKeyPointType p = PonticKeyPointType::Auto,
        StagingKeyPointOrigin o = StagingKeyPointOrigin::Unknown )
      : xf( xf_ ), type( t ), movementFilter( filter ), motionType( motion ), ponticKeyPointType( p ), origin( o )
    {}

    // A Manual key point of the given origin.
    static StagingKeyPoint withOrigin( const MR::AffineXf3f& xf, StagingKeyPointOrigin origin )
    {
        return StagingKeyPoint(
            xf, StagingKeyPointType::Manual, MovementFilter{}, ToothMotionType::All, PonticKeyPointType::Auto, origin );
    }

    MR::AffineXf3f xf;
    StagingKeyPointType type = StagingKeyPointType::Manual;
    MovementFilter movementFilter;
    ToothMotionType motionType = ToothMotionType::All;
    PonticKeyPointType ponticKeyPointType = PonticKeyPointType::Auto;
    StagingKeyPointOrigin origin = StagingKeyPointOrigin::Unknown;

    // Whether an algorithm may move this key point: what a person placed, and what we know nothing about, stays.
    bool isAlgorithmOwned() const
    {
        return origin == StagingKeyPointOrigin::Strategy || origin == StagingKeyPointOrigin::Resolver ||
            origin == StagingKeyPointOrigin::Planner;
    }

    MLHELPERS_REFLECTED(("Xf", xf)("Type", type)("MovementFilter", movementFilter)("MotionType", motionType)("PonticKeyPointType", ponticKeyPointType)("Origin", origin))
};

// Represents stages of treatment.
// Class stores only data about certain stages when movement speed or direction changes (key points).
// All other stages can be simply interpolated between the key points.
// Class is iterable - but iteration goes over the key points, not stages.
class ToothStages
{
public:
    DATAMODEL_API static const std::string NO_STAGING_NAME;
    DATAMODEL_API static const std::string AVERAGE_SPEED_STRATEGY_NAME;
    DATAMODEL_API static const std::string MAX_SPEED_STRATEGY_NAME;

    DATAMODEL_API static const float TRANSLATION_XF_EPSILON;
    DATAMODEL_API static const float ROTATION_XF_EPSILON;
    DATAMODEL_API static const float COMBINED_XF_EPSILON;

    DATAMODEL_API ToothStages();

    DATAMODEL_API void setInitialXf( const MR::AffineXf3f& xf );
    DATAMODEL_API void setFinalXf( const MR::AffineXf3f& xf );
    const MR::AffineXf3f& getInitialXf() const { return initialXf_; }
    const MR::AffineXf3f& getFinalXf() const { return finalXf_; }
    DATAMODEL_API void initStages(); // clear keypoints and create initial and final keypoints in stages 0 and 1
    // Whether tooth has key point past stage 1: staged, by strategy or by hand
    DATAMODEL_API bool isStaged() const;
    // Whether tooth is still to be staged: moved from its initial position and not staged yet
    DATAMODEL_API bool isStagingRequired() const;

    DATAMODEL_API void insert( const int index ); // insert just one stage to index. No new key points will be created
    DATAMODEL_API void remove( const int index ); // remove just one stage from index. Remove key point if it exists

    DATAMODEL_API void setKeyPoint( const int index, const StagingKeyPoint& keyPoint );

    // Set key point xf, if there is no key point on the stage, add a new manual key point
    DATAMODEL_API void setKeyPointXf( const int index, const MR::AffineXf3f& xf );

    DATAMODEL_API bool moveKeyPoint( const int fromIndex, const int toIndex, bool addExtra = true );
    DATAMODEL_API void removeKeyPoint( const int index );

    using KeyPointsPair = std::pair<
        std::optional<std::map<int, StagingKeyPoint>::iterator>,
        std::optional<std::map<int, StagingKeyPoint>::iterator>>;
    DATAMODEL_API KeyPointsPair getClosestKeyPoints( const int index );

    using KeyPointsPairConst = std::pair<
        std::optional<std::map<int, StagingKeyPoint>::const_iterator>,
        std::optional<std::map<int, StagingKeyPoint>::const_iterator>>;
    DATAMODEL_API KeyPointsPairConst getClosestKeyPoints( const int index ) const;

    using StageIndicesPair = std::pair<std::optional<int>, std::optional<int>>;
    DATAMODEL_API StageIndicesPair getClosestKeyPointIndices( const int index ) const;

    std::map<int, StagingKeyPoint>::const_iterator begin() const { return keyPoints_.cbegin(); }
    std::map<int, StagingKeyPoint>::const_iterator end() const { return keyPoints_.cend(); }
    std::map<int, StagingKeyPoint>::const_iterator find( const int index ) const { return keyPoints_.find( index ); }

    DATAMODEL_API int getInitialStageIndex() const;
    DATAMODEL_API int getFinalStageIndex() const;

    bool hasKeyPoint( const int index ) const { return keyPoints_.contains( index ); }
    StagingKeyPoint getKeyPoint( const int index ) const { return keyPoints_.at( index ); }
    void clear() { return keyPoints_.clear(); }
    // get count of stages
    int count() const { return keyPoints_.empty() ? 0 : keyPoints_.crbegin()->first + 1; }
    bool empty() const { return keyPoints_.empty(); }

    void setStrategy( const std::string& strategy ) { strategy_ = strategy; }
    const std::string& getStrategy() const { return strategy_; }

    DATAMODEL_API void setMovementFilter( int stage, const MovementFilter& movementFilter );
    DATAMODEL_API MovementFilter getMovementFilter( int stage ) const;

    void validate();
private:
    MR::AffineXf3f initialXf_;
    MR::AffineXf3f finalXf_;

    std::map<int, StagingKeyPoint> keyPoints_;

    std::string strategy_; // TODO: remove?
    std::map<int, StagingKeyPoint>::iterator getKeyPointByType_( const StagingKeyPointType type );
    std::map<int, StagingKeyPoint>::const_iterator getKeyPointByType_( const StagingKeyPointType type ) const;
public:
    MLHELPERS_REFLECTED(("InitialXf", initialXf_)("FinalXf", finalXf_)("KeyPoints", keyPoints_)("Strategy", strategy_))
};

} // namespace DataModel
