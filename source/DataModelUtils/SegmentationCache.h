#pragma once

#include "exports.h"

// Cache system for storing segmentation result as MR::FaceBitSet for teeth
// Configuration options:
// "technical.Segmentation.cacheFolderPath" - path to folder where segments will be stored
// "technical.Segmentation.createCacheFolderIfNotExist" - if true then folder will be created if it does not exist,
// otherwise folder existance will define cache availibility (no folder == no cache).
// "technical.Segmentation.saveScanToCache" - if true then the jaw scan will be saved with teeth faceBitSets
// For each jaw scan with unique topology a subfolder will be created in cacheFolderPath folder

namespace SegmentationCache
{

// This function tries to find cache folder for jawScan based on its sha256 and to return all existing teeth faceBitSets
DATAMODELUTILS_API std::optional<std::map<ToothID, MR::FaceBitSet>> findSegments( const MR::Mesh& jawScan );

// This function will save teeth segments of jaw scan in cache folder (if folder exists)
DATAMODELUTILS_API bool saveSegments( const MR::Mesh& jawScan, std::map<ToothID, MR::FaceBitSet> segments );

DATAMODELUTILS_API bool isCacheActive();
DATAMODELUTILS_API bool isSaveScanModeActive();

}; // namespace SegmentationCache
