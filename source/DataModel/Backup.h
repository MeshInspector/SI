#pragma once
#include "exports.h"

#include "MRMesh/MRMeshFwd.h"

#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

class LinksMeshesCounter
{
public:
    DATAMODEL_API static LinksMeshesCounter& instance();

    void addMesh( const std::shared_ptr<MR::Mesh>& mesh, const std::string& objectType );
    void deleteMesh( const std::shared_ptr<MR::Mesh>& mesh, const std::string& objectName );
    int getCountLinksToMesh( const std::shared_ptr<MR::Mesh>& mesh );
    DATAMODEL_API void reset();
private:
    LinksMeshesCounter() = default;
    LinksMeshesCounter( const LinksMeshesCounter& ) = delete;
    LinksMeshesCounter& operator=( const LinksMeshesCounter& ) = delete;
    LinksMeshesCounter( LinksMeshesCounter&& ) noexcept = delete;
    LinksMeshesCounter& operator=( LinksMeshesCounter&& ) noexcept = delete;

    std::mutex mutex_;
    std::unordered_map<std::shared_ptr<MR::Mesh>, int> linksMap_;
};
