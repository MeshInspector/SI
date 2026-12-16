#pragma once
#include "exports.h"

// Desktop only: wasm has no command line to give a task
#ifndef __EMSCRIPTEN__

#include "Workflow/WorkflowState.h"

#include "MRMesh/MRExpected.h"

#include <json/value.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// Task of a run without a user - task.json in, report.json out - read the same by the console and by the --run of
// the application: what each of them takes from a task is its own, how it is read and reported is here
namespace ConsoleTask
{

// Fields of a task read one by one: types checked, relative paths taken from the folder of the task. A field that is
// absent leaves its destination as it was; a wrong one keeps the first error for result()
class Reader
{
public:
    DATAMODELUTILS_API static MR::Expected<Reader> load( const std::filesystem::path& taskPath );

    const Json::Value& json() const { return task_; }

    DATAMODELUTILS_API void text( const Json::Value& source, const char* name, std::string& dst );
    void text( const char* name, std::string& dst ) { text( task_, name, dst ); }
    // URL and absolute path are taken as they are
    DATAMODELUTILS_API void path( const char* name, std::filesystem::path& dst );
    DATAMODELUTILS_API void flag( const char* name, bool& dst );
    DATAMODELUTILS_API void flag( const char* name, std::optional<bool>& dst );
    DATAMODELUTILS_API void number( const char* name, std::optional<float>& dst );
    // "config" of @p source into @p tree by dotted keys; with @p allowedKeys any other key is not taken but listed in
    // @p dropped
    DATAMODELUTILS_API void config(
        const Json::Value& source, Json::Value& tree, const std::vector<std::string>* allowedKeys,
        Json::Value& dropped );

    // first error stays
    DATAMODELUTILS_API void fail( std::string error );
    DATAMODELUTILS_API MR::Expected<void> result() const;
private:
    Json::Value task_;
    std::filesystem::path folder_;
    std::string error_;
};

// Names of @p object not in @p known, as json array
DATAMODELUTILS_API Json::Value unknownMembers( const Json::Value& object, const std::vector<std::string>& known );

DATAMODELUTILS_API bool isUrl( const std::string& value );

// Step of workflow a run may stop after: None is no step
DATAMODELUTILS_API MR::Expected<WorkflowType> parseStopAfter( const std::string& name );

// report.json of a run: written once it ends, well or not
struct Report
{
    std::filesystem::path statusPath; // empty: no report
    std::string task;
    std::string caseName;
    // its files are listed in report of good run
    std::filesystem::path outputDirectory;
    Json::Value unknownFields{ Json::objectValue };
    // written as they are
    Json::Value fields{ Json::objectValue };
    Json::Value fieldsOnSuccess{ Json::objectValue };
    // what went wrong in a run that succeeded all the same
    std::string warning;

    DATAMODELUTILS_API void addWarning( const std::string& text );
    // Before exit: application may crash on shutdown even after good run
    DATAMODELUTILS_API void write( bool ok, const std::string& message ) const;
};

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
