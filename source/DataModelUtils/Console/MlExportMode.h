#pragma once
#include "../exports.h"

// Desktop only: wasm has no command line to run a mode
#ifndef __EMSCRIPTEN__

#include "ConsoleModeArgs.h"
#include "ConsoleScenario.h"
#include "ConsoleTask.h"

#include "DataModelUtils/ml/FinalPosMlExport.h"

#include "MRMesh/MRExpected.h"

namespace ConsoleTask
{

// ML pack of open case into folder named as its case file under @p exportFolder, in ML-model basis if @p mlBasis
DATAMODELUTILS_API MR::Expected<Ml::ExportOutcome> exportOpenCaseForMl(
    const std::filesystem::path& exportFolder, const bool mlBasis, Ml::ExportForMlOptions options );

// Folder exportOpenCaseForMl writes open case into
DATAMODELUTILS_API std::filesystem::path mlExportFolderOfOpenCase( const std::filesystem::path& exportFolder );

// -save: ML pack of each case of run, opened by @p ctx; usage checked by caller. Ends with @p done
void exportForMl( const ModeArgs& args, ConsoleScenarioContext& ctx, std::function<void( MR::Expected<void> )> done );

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
