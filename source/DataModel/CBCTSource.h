#pragma once

#include <filesystem>

namespace DataModel
{

// Where CBCT data comes from: a local folder, a file on the server, or both once a new case is uploaded.
struct CBCTSource
{
    std::filesystem::path folder;
    std::filesystem::path nameOnServer;

    bool empty() const { return folder.empty() && nameOnServer.empty(); }
    bool operator==( const CBCTSource& other ) const = default;

    // the same data when either reference matches: a new case knows its folder before its name on the server
    bool sameData( const CBCTSource& other ) const
    {
        return ( !folder.empty() && folder == other.folder ) ||
            ( !nameOnServer.empty() && nameOnServer == other.nameOnServer );
    }
};

} // namespace DataModel
