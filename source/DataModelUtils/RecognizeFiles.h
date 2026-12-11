#pragma once
#include "exports.h"

// It selects the extension in the file name and uses it to check whether the file can be loaded as a mesh or not.
DATAMODELUTILS_API bool recognizeFileType( const std::filesystem::path& file );

// in the file name it looks for patterns indicating whether the scan belongs to the upper or lower jaw. Decides whether
// it is possible to say which jaw the scan belongs to.
DATAMODELUTILS_API bool recognizeJawType( const std::filesystem::path& file, JawType& jawType );

// It selects the extension in the file name and uses it to check whether the file can be loaded as a pointCloud or not.
DATAMODELUTILS_API bool recognizeFileTypePointCloud( const std::filesystem::path& file );
