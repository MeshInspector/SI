#ifndef VIEWER_ONLY

#include "CBCTLoader.h"

#include "DataModelUtils.h"
#include "SkullVoxels.h"

#include "Settings/global_config.h"

#include "MRMesh/MRSceneRoot.h"
#include "MRVoxels/MRDicom.h"
#include "MRVoxels/MRObjectVoxels.h"

namespace Utils
{

std::shared_ptr<MR::VoxelsLoad::DicomVolumeAsVdb> loadCBCTData(
    const std::filesystem::path& pathToCbctFolder, const unsigned maxNumThreads /*= 1*/,
    const MR::ProgressCallback& cb /*= {}*/ )
{
    if ( pathToCbctFolder.empty() )
        return nullptr;

    // a folder may hold several series; pick the densest one (real scan, not a scout/MPR reformat)
    auto dicoms = MR::VoxelsLoad::loadDicomsFolderAsVdb( pathToCbctFolder, maxNumThreads, cb );

    MR::VoxelsLoad::DicomVolumeAsVdb* best = nullptr;
    size_t bestVoxels = 0;
    std::string lastError;
    for ( auto& maybeDicom : dicoms )
    {
        if ( !maybeDicom.has_value() )
        {
            lastError = maybeDicom.error();
            continue;
        }
        const auto& dims = maybeDicom->vol.dims;
        const size_t voxels = size_t( dims.x ) * size_t( dims.y ) * size_t( dims.z );
        if ( voxels > bestVoxels )
        {
            bestVoxels = voxels;
            best = &*maybeDicom;
        }
    }

    if ( !best )
    {
        Logs::error(
            "Error while opening CBCT folder: {}",
            lastError.empty() ? std::string( "no DICOM series found" ) : lastError );
        return nullptr;
    }

    // voxels are stored in meters - SI uses millimeters
    best->vol.voxelSize *= 1000.0f;

    return std::make_shared<MR::VoxelsLoad::DicomVolumeAsVdb>( std::move( *best ) );
}

std::shared_ptr<DataModel::SkullVoxels> createSkullObject(
    std::shared_ptr<MR::VoxelsLoad::DicomVolumeAsVdb>&& dicom, DataModel::CBCTSource source )
{
    if ( !dicom )
        return {};

    std::shared_ptr<DataModel::SkullVoxels> objVoxels = std::make_shared<DataModel::SkullVoxels>();
    objVoxels->setSource( std::move( source ) );
    objVoxels->construct( dicom->vol );
    dicom.reset();

    const float defaultIso = MLHelpers::getConfig<float, "technical.CBCT.defaultBonesISO">();
    (void)objVoxels->setIsoValue( defaultIso ); // TODO: process potential error

    objVoxels->select( false );
    objVoxels->setVisible( false );
    objVoxels->setParentLocked( true );

    return objVoxels;
}

std::shared_ptr<DataModel::SkullVoxels> loadCBCTDataAndCreateSkullObject(
    const std::filesystem::path& pathToCbctFolder, const unsigned maxNumThreads /*= 1*/,
    const MR::ProgressCallback& cb /*= {}*/ )
{
    auto dicom = loadCBCTData( pathToCbctFolder, maxNumThreads, cb );
    if ( !dicom )
        return {};

    return createSkullObject( std::move( dicom ), { .folder = pathToCbctFolder } );
}

} // namespace Utils

#endif // VIEWER_ONLY
