#include "StagingCollisionResolve.h"

#include "StagingResolveRun.h"
#include "TeethContacts.h"

#include "DataModel/JawPair.h"
#include "DataModel/TeethIPRUtils.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace StagingCollisionResolve
{

using StagingResolveRun::StageCollision;
using StagingResolveRun::toothPairText;

// A float sum of planned IPR lands a hair either side of a grid multiple, which floor would turn into a lost step.
constexpr float cStepGridTolerance = 1e-4f;

IPRReliefPlan planIPRRelief(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<StageCollision>& collisions,
    float maxValuePerContact, float step )
{
    IPRReliefPlan plan;
    if ( !jawPair )
    {
        return plan;
    }

    struct ContactNeed
    {
        int firstStage = 0;
        float depth = 0.f;
    };
    std::map<DataModel::ToothPairId, ContactNeed> needByContact;
    for ( const StageCollision& collision : collisions )
    {
        const auto [it, inserted] =
            needByContact.try_emplace( collision.toothPair, ContactNeed{ collision.stage, collision.depth } );
        if ( !inserted )
        {
            it->second.firstStage = std::min( it->second.firstStage, collision.stage );
            it->second.depth = std::max( it->second.depth, collision.depth );
        }
    }

    for ( const auto& [toothPair, need] : needByContact )
    {
        const float alreadyPlanned = TeethContacts::totalStageIPR( *jawPair, toothPair ).value_or( 0.f );
        const float roomLeft = std::max( 0.f, maxValuePerContact - alreadyPlanned );
        // one whole step past the need, so a depth that is already a multiple of the step still gains clearance
        float value = step > 0.f ? ( std::floor( need.depth / step ) + 1.f ) * step : need.depth;
        if ( value > roomLeft )
        {
            // what is left of the allowance, itself brought down to a value the IPR editor can express
            value = step > 0.f ? std::floor( roomLeft / step + cStepGridTolerance ) * step : roomLeft;
            ++plan.shortOfNeedCount;
        }
        if ( value <= 0.f )
        {
            continue;
        }
        Logs::debug(
            "IPR relief: {} needs {:.2f} mm from stage {}, {:.2f} mm already planned", toothPairText( toothPair ),
            value, need.firstStage, alreadyPlanned );
        plan.steps.push_back( IPRReliefStep{ toothPair, need.firstStage, value } );
        plan.totalValue += value;
    }
    return plan;
}

void applyIPRReliefAtPlanStart( const std::shared_ptr<DataModel::JawPair>& jawPair, const IPRReliefPlan& plan )
{
    if ( !jawPair )
    {
        return;
    }
    for ( const IPRReliefStep& step : plan.steps )
    {
        TeethIPRUtils::addTeethIPR( step.value, std::numeric_limits<float>::max(), *jawPair, step.toothPair, 0 );
    }
}

} // namespace StagingCollisionResolve
