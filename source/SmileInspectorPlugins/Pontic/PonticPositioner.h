#pragma once

namespace PonticHelpful
{

struct NeighbourSet
{
    std::pair<DentalBitset, DentalBitset> candidates;
    std::pair<ToothID, ToothID> recomended;
};

NeighbourSet getNeighbourCandidates(
    const std::shared_ptr<DataModel::Pontic>& pontic,
    const DataModel::ExactToothType type = DataModel::ExactToothType::Tooth );
void checkStagesVerifyNeighboursAndUpdateStaging( std::shared_ptr<DataModel::Pontic> pontic );
} // namespace PonticHelpful

namespace PonticPositioner
{
namespace Setup
{
bool* getOnArch();
bool* getPreserveInclination();
} // namespace Setup
// search neighbours, calc initial positioning and staging
std::pair<std::shared_ptr<DataModel::Tooth>, std::shared_ptr<DataModel::Tooth>> initPositionAndStaging(
    std::shared_ptr<DataModel::Pontic> );

// calc initial positioning and staging using provided neighbours
void positionAndStaging(
    std::shared_ptr<DataModel::Pontic> pontic, std::shared_ptr<DataModel::Tooth> nextNeighbor = nullptr,
    std::shared_ptr<DataModel::Tooth> prevNeighbor = nullptr );

// re-calc stage(-es)
// preserveInitialAndFinal: will not update initial and final stage if 'true'
void calculateStaging(
    std::shared_ptr<DataModel::Pontic> pontic, std::shared_ptr<DataModel::Tooth> mesialNeighbor,
    std::shared_ptr<DataModel::Tooth> distalNeighbor, bool preserveInitialAndFinal = false );

void resetOrphanedPontics( const DentalBitset& ponticIds );

} // namespace PonticPositioner
