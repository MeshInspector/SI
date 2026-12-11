#pragma once

#include "../exports.h"

#include <fmt/ranges.h>

namespace WebServices
{

// The answered paths that match none of the requested ones: what a service wrote differently shows up here
template <typename FileEntry>
std::vector<std::string> unrequestedAnsweredFilePaths(
    const std::vector<FileEntry>& answeredEntries, const std::vector<std::string>& requestedFilePaths )
{
    std::vector<std::string> unrequestedFilePaths;
    for ( const auto& answeredEntry : answeredEntries )
        if ( std::ranges::find( requestedFilePaths, answeredEntry.filePath ) == requestedFilePaths.end() )
            unrequestedFilePaths.push_back( answeredEntry.filePath );
    return unrequestedFilePaths;
}

// The entries a file service answered in an order of its own, matched to the requested paths by `filePath`
template <typename FileEntry>
MR::Expected<std::vector<FileEntry>> orderByRequestedFilePaths(
    const std::vector<FileEntry>& answeredEntries, const std::vector<std::string>& requestedFilePaths )
{
    std::vector<FileEntry> orderedEntries;
    orderedEntries.reserve( requestedFilePaths.size() );
    std::vector<bool> isEntryTaken( answeredEntries.size(), false );
    for ( const auto& requestedFilePath : requestedFilePaths )
    {
        size_t entryIndex = 0;
        while ( entryIndex < answeredEntries.size() &&
                ( isEntryTaken[entryIndex] || answeredEntries[entryIndex].filePath != requestedFilePath ) )
            ++entryIndex;
        if ( entryIndex == answeredEntries.size() )
            return MR::unexpected(
                fmt::format(
                    "The server sent no url for file {}; the paths it answered that were not requested: [{}].",
                    requestedFilePath,
                    fmt::join( unrequestedAnsweredFilePaths( answeredEntries, requestedFilePaths ), ", " ) ) );

        isEntryTaken[entryIndex] = true;
        orderedEntries.push_back( answeredEntries[entryIndex] );
    }
    return orderedEntries;
}

} // namespace WebServices
