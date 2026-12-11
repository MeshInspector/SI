#include "Backup.h"

#include "DataModelUtils.h"

#include "Utils/FatalErrors.h"
#include "Utils/Logs.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObject.h"
#include "MRMesh/MRObjectMeshHolder.h"
#include "MRMesh/MRStringConvert.h"

#include <json/json.h>

#include <fstream>

LinksMeshesCounter& LinksMeshesCounter::instance()
{
    // Static dental objects can release meshes after other function-local statics have been destroyed.
    static auto& meshLinksCounter = *new LinksMeshesCounter;
    return meshLinksCounter;
}

void LinksMeshesCounter::addMesh( const std::shared_ptr<MR::Mesh>& mesh, const std::string& objectType )
{
    if ( !mesh )
        return;

    std::lock_guard<std::mutex> guard( mutex_ );
    auto it = linksMap_.find( mesh );
    if ( it == linksMap_.end() )
    {
        linksMap_[mesh] = 1;
        Logs::trace(
            "LinksMeshesCounter: add new mesh of {} object, count of dental objects {}", objectType, linksMap_.size() );
    }
    else
    {
        ++it->second;
        Logs::trace(
            "LinksMeshesCounter: add exists mesh of {} object, count {}, count of dental objects {}", objectType,
            it->second, linksMap_.size() );
    }
}

void LinksMeshesCounter::deleteMesh( const std::shared_ptr<MR::Mesh>& mesh, const std::string& objectName )
{
    if ( !mesh )
        return;

    std::lock_guard<std::mutex> guard( mutex_ );
    auto it = linksMap_.find( mesh );
    if ( it == linksMap_.end() )
    {
        const std::string error = fmt::format( "LinksMeshesCounter: mesh for deleting not found" );
        Logs::error( "{}", error );
        MLHelpers::fatalError( error );
    }
    else
    {
        --it->second;
        const int count = it->second;
        if ( count == 0 )
            linksMap_.erase( mesh );

        Logs::trace(
            "LinksMeshesCounter: delete mesh of {} object, count after delete {}, count of dental objects {}",
            objectName, count, linksMap_.size() );
    }
}

int LinksMeshesCounter::getCountLinksToMesh( const std::shared_ptr<MR::Mesh>& mesh )
{
    if ( !mesh )
        return 0;

    std::lock_guard<std::mutex> guard( mutex_ );
    auto it = linksMap_.find( mesh );
    if ( it == linksMap_.end() )
        return 0;
    return it->second;
}

void LinksMeshesCounter::reset()
{
    std::lock_guard<std::mutex> guard( mutex_ );
    Logs::info( "Count of dental objects after case reset {}", linksMap_.size() );
    // not clean linksMap_ here because default teeth library remains loaded after closing case
}
