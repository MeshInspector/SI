#pragma once
#include "exports.h"
#ifndef VIEWER_ONLY

#include "CBCTSource.h"

#include "MRVoxels/MRVoxelsFwd.h"

#include <filesystem>

namespace MR
{
class ObjectVoxels;
}
namespace DataModel
{
class JawPair;
class SkullVoxels;
} // namespace DataModel

namespace Utils
{

// loads DICOM volume
DATAMODEL_API std::shared_ptr<MR::VoxelsLoad::DicomVolumeAsVdb> loadCBCTData(
    const std::filesystem::path& pathToCbctFolder, const unsigned maxNumThreads = 1,
    const MR::ProgressCallback& cb = {} );

// creates a skull object read from source; DataModel::addSkull puts it into the case
DATAMODEL_API std::shared_ptr<DataModel::SkullVoxels> createSkullObject(
    std::shared_ptr<MR::VoxelsLoad::DicomVolumeAsVdb>&& dicom, DataModel::CBCTSource source );

// loads DICOM volume and creates a skull object whose source is that folder
DATAMODEL_API std::shared_ptr<DataModel::SkullVoxels> loadCBCTDataAndCreateSkullObject(
    const std::filesystem::path& pathToCbctFolder, const unsigned maxNumThreads = 1,
    const MR::ProgressCallback& cb = {} );
} // namespace Utils

#endif // VIEWER_ONLY
