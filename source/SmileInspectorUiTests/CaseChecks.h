#pragma once

#include <filesystem>
#include <string>
#include <vector>

// Checks of a case and of the files it is made of, shared by the tests. Each returns one line per problem found, so a
// test reports all of them with ADD_FAILURE instead of stopping at the first.

namespace SmileInspectorUiTests
{

/// The teeth absent from every test case.
inline const std::vector<int> cMissingTeeth = { 18, 28, 38, 48 };

/// What a mesh must be like; a check turned off is not made at all.
struct MeshRules
{
    bool noSelfCollisions = true;
    bool noTunnels = true;
    bool noHoles = true;
    int components = 1;
};

/// Loads a mesh file and checks it against the rules.
std::vector<std::string> checkMeshFile( const std::filesystem::path& file, const MeshRules& rules );

/// Unzips a saved case into `unzipTo` and checks what it holds: the scans and the fake gingiva are there, and every
/// mesh is sound by the rules of its kind.
std::vector<std::string> checkSavedCaseFiles(
    const std::filesystem::path& savedCase, const std::filesystem::path& unzipTo );

/// Checks the open case in the data model: missing teeth are absent, the teeth are in the tooth chart, their directions
/// are unit vectors, their transforms rigid, and their last stage is Final. Main thread only.
std::vector<std::string> checkOpenCase( const std::vector<int>& missingTeeth = cMissingTeeth );

} // namespace SmileInspectorUiTests
