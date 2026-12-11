#include "LastFolderHelper.h"

#include "MRMesh/MRConfig.h"

std::filesystem::path LastFolderHelper::getLastFolder( const char key[] )
{
    MR::FileNamesStack stack = MR::Config::instance().getFileStack( key );
    return stack.empty() ? std::filesystem::path() : stack.back();
}

void LastFolderHelper::setLastFolder( const char key[], const std::filesystem::path& lastFolder )
{
    MR::Config& config = MR::Config::instance();

    // We keep only last folder.
    // This is a bit not designated way of use.
    MR::Config::instance().setFileStack( key, MR::FileNamesStack{ lastFolder } );

    // We may decide to write data to other small separate files.
    // It does not make sense to save all config data always.
    config.writeToFile();
}
