#include "AttachCTRoots.h"

#include "DataModel/CTTooth.h"
#include "DataModel/SkullVoxels.h"

#include "MRMesh/MRICP.h"
#include "MRVoxels/MRMoveMeshToVoxelMaxDeriv.h"

#include <fmt/ranges.h>

namespace CBCT
{

ReplaceRootsParam paramsForCTTooth( const ReplaceRootsParam& params, const DataModel::CTTooth& ctTooth )
{
    ReplaceRootsParam toothParams = params;
    if ( ctTooth.getOrigin() == DataModel::CTToothOrigin::AI )
    {
        toothParams.relaxInflateIterations = params.aiRootsRelaxInflateIterations;
        toothParams.relaxKeepVolumeIterations = params.aiRootsRelaxKeepVolumeIterations;
    }
    return toothParams;
}

bool replaceRoots(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teethContainer,
    const DentalContainer<std::shared_ptr<DataModel::CTTooth>>& ctTeethContainer,
    std::shared_ptr<DataModel::SkullVoxels> vdbVolume, const ReplaceRootsParam& params )
{
    bool res = true;
    std::unordered_map<std::shared_ptr<DataModel::Tooth>, std::shared_ptr<MR::Mesh>> replacedRoots;

    std::vector<int> caseFdis, ctFdis, noCrownFdis, noCtToothFdis, failedFdis;
    for ( const auto& unit : ctTeethContainer )
        ctFdis.push_back( unit.id().fdi() );

    // TODO: parallelization possible
    for ( const auto& unit : teethContainer )
    {
        const auto& tooth = unit.value();
        const int fdi = tooth->getToothID().fdi();
        caseFdis.push_back( fdi );

        const auto& optFaces = tooth->getCrownFaces();
        if ( !optFaces || optFaces->empty() )
        {
            noCrownFdis.push_back( fdi );
            continue;
        }

        const auto& ctTooth = ctTeethContainer[tooth->getToothID()];
        if ( !ctTooth )
        {
            noCtToothFdis.push_back( fdi );
            continue;
        }

        auto occlusalDirection = tooth->getOcclusalDirection();
        MR::Mesh toothMesh = *tooth->meshPtr();
        const ReplaceRootsParam toothParams = paramsForCTTooth( params, *ctTooth );
        CBCT::ReplaceRootData rrd{ toothMesh, *optFaces, occlusalDirection, *ctTooth->meshPtr(), fdi, toothParams };
        if ( vdbVolume )
        {
            rrd.vdbVolume = &vdbVolume->vdbVolume();
            rrd.worldXfTooth = tooth->worldXf();
            rrd.worldXfvoxels = vdbVolume->worldXf();
        }

        if ( auto maybeJoinedMesh = replaceRoot( rrd ) )
            replacedRoots[tooth] = std::make_shared<MR::Mesh>( std::move( maybeJoinedMesh.value() ) );
        else
            failedFdis.push_back( fdi );
    }

    Logs::info(
        "Attach CT roots: case teeth [{}]; CT teeth [{}]; kept the original root for: no crown [{}], no CT tooth "
        "[{}], merge failed [{}]",
        fmt::join( caseFdis, ", " ), fmt::join( ctFdis, ", " ), fmt::join( noCrownFdis, ", " ),
        fmt::join( noCtToothFdis, ", " ), fmt::join( failedFdis, ", " ) );

    // Apply calculated joined meshes existing teeth
    for ( auto& tooth : replacedRoots )
    {
        tooth.first->setMesh( tooth.second );
    }

    return res;
}

bool replaceTeethRootsWithCtExtracted( bool improveConnectionSurfacePart, const ReplaceRootsParam& params )
{
    const auto& jawPair = DataModel::getActiveJawPair();

    const auto objectVolume = DataModel::getCBCT( jawPair );
    improveConnectionSurfacePart = improveConnectionSurfacePart && objectVolume && objectVolume->vdbVolume().valid();

    bool retRes = true;
    const auto& availableJaws = DataModel::getActiveJawTypes();
    for ( const auto jawType : availableJaws )
    {
        if ( const auto& teethContainer = DataModel::getTeeth( jawPair, jawType ); !teethContainer.empty() )
        {
            if ( const auto& ctTeethContainer = DataModel::getCTTeeth( jawPair, jawType ); !ctTeethContainer.empty() )
            {
                bool res = replaceRoots(
                    teethContainer, ctTeethContainer, improveConnectionSurfacePart ? objectVolume : nullptr, params );
                retRes &= res;
            }
        }
    }
    return retRes;
}

} // namespace CBCT
