#pragma once

#include "MRMesh/MRExpected.h"
#include "MRVoxels/MRVoxelsFwd.h"

#include <string>

// Voxels size is not included into hash, just space data values
// Task is defined with pair (hash of cbct data - hash of requested params).
// Also think hash must be pre-calculated on plugin start ( and updated if user loads another voxels data)
// Probably that will allow simplify some things.
// Recommended buffer size for calculations is from 500 thousands to 2 millions.
MR::Expected<std::string> calculateVoxelsHash( const MR::VdbVolume& volume, const size_t bufSize = 1048576u );

// Initial variant remains to check if results are different
// It uses big amount of additional memory but it is notably faster at the moment.
// Calculation takes 2-3 seconds.
MR::Expected<std::string> calculateVoxelsHashAlt( const MR::VdbVolume& volume );
