#include "CopyMotionToAnotherTooth.h"
namespace DataModelUtils
{

void copyMotionToAnotherObject(
    const std::shared_ptr<MR::Object>& objFrom, const std::shared_ptr<MR::Object>& objTo, const MR::AffineXf3f& addXf )
{
    const auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( objFrom );
    if ( !tooth )
        return;

    auto targetTooth = std::dynamic_pointer_cast<DataModel::Tooth>( objTo );
    if ( !targetTooth )
        return;

    constexpr auto nullXf = MR::AffineXf3f();

    // Calculate motion components for given tooth

    const auto& toothFinalBasis = tooth->worldXf() * tooth->getBasis();
    auto transformValues =
        XfUtils::getDeltaXfValuesInReferenceBasis( toothFinalBasis, addXf, nullXf, tooth->getToothID() );

    // Copy components to symmetrical tooth
    auto targetToothBasis = targetTooth->worldXf() * targetTooth->getBasis();
    auto addXfToSymetrical = XfUtils::addDeltaXfValuesInReferenceBasisToXf(
        targetToothBasis, transformValues, nullXf, targetTooth->getToothID() );

    targetTooth->setWorldXf( addXfToSymetrical * targetTooth->worldXf() );
}

} // namespace DataModelUtils
