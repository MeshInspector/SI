#include "ExportForMlBatchMode.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/ml/FinalPosMlExport.h"

#include "DataModel/Case.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/MlBasis.h"

#include "Utils/Logs.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRStringConvert.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRViewer.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#ifndef __EMSCRIPTEN__

namespace
{

std::optional<std::filesystem::path> gExportForMlCasesRoot;
bool gExportForMlStagingOnly = false;

bool pathEndsWithZip( const std::filesystem::path& p )
{
    const auto ext = p.extension().string();
    if ( ext.size() != 4 )
        return false;
    return ( ext[0] == '.' ) && ( ::tolower( static_cast<unsigned char>( ext[1] ) ) == 'z' ) &&
        ( ::tolower( static_cast<unsigned char>( ext[2] ) ) == 'i' ) &&
        ( ::tolower( static_cast<unsigned char>( ext[3] ) ) == 'p' );
}

void closeOpenedCaseIfAny()
{
    if ( DataModel::isCaseOpened() )
        CaseManagement::closeCase( true );
}

void finishBatchAndStopViewer()
{
    closeOpenedCaseIfAny();
    MR::Viewer::instanceRef().stopEventLoop();
}

class ExportForMlBatchRunner : public std::enable_shared_from_this<ExportForMlBatchRunner>
{
public:
    ExportForMlBatchRunner( std::filesystem::path casesRoot, bool stagingOnly )
      : casesRoot_( std::move( casesRoot ) ), outDir_( casesRoot_ / "ml-export" ), stagingOnly_( stagingOnly )
    {
        std::error_code iterEc;
        for ( std::filesystem::directory_iterator it( casesRoot_, iterEc );
              !iterEc && it != std::filesystem::directory_iterator(); it.increment( iterEc ) )
        {
            const auto& p = it->path();
            if ( !it->is_regular_file() )
                continue;
            if ( !pathEndsWithZip( p ) )
                continue;
            caseFiles_.push_back( p );
        }
        if ( iterEc )
            Logs::error(
                "Export-for-ML batch: cannot read directory {}: {}.", MR::utf8string( casesRoot_ ), iterEc.message() );

        std::sort( caseFiles_.begin(), caseFiles_.end() );
    }

    void start()
    {
        if ( caseFiles_.empty() )
        {
            Logs::warn( "Export-for-ML batch: no .zip case files in {}.", MR::utf8string( casesRoot_ ) );
            finishBatchAndStopViewer();
            return;
        }

        Logs::info(
            "Export-for-ML batch: {} case(s) under {} -> {} ({}).", caseFiles_.size(), MR::utf8string( casesRoot_ ),
            MR::utf8string( outDir_ ), stagingOnly_ ? "staging-only" : "full ML pack" );
        openAtIndex( 0 );
    }
private:
    void deferToNextFrame( std::function<void()> fn )
    {
        MR::CommandLoop::appendCommand( std::move( fn ), MR::CommandLoop::StartPosition::AfterWindowAppear );
    }

    void finish_()
    {
        Logs::info(
            "Export-for-ML batch: finished. OK={} SKIP={} FAIL={} (of {}). Output: {}", okCount_, skipCount_,
            failCount_, caseFiles_.size(), MR::utf8string( outDir_ ) );
        finishBatchAndStopViewer();
    }

    void openAtIndex( size_t index )
    {
        if ( index >= caseFiles_.size() )
        {
            finish_();
            return;
        }

        closeOpenedCaseIfAny();

        const auto casePath = caseFiles_[index];
        Logs::info(
            "Export-for-ML batch: opening ({}/{}) {}.", index + 1, caseFiles_.size(), MR::utf8string( casePath ) );

        const auto self = shared_from_this();
        const auto opened = CaseManagement::openCaseSync(
            casePath, DataModel::CaseFileType::Default, /*openCaseLocally=*/true, Threading::MainThread::viewer(),
            /*sendSignal=*/true );
        if ( !opened )
        {
            Logs::error( "Export-for-ML batch: failed to open {}: {}.", MR::utf8string( casePath ), opened.error() );
            ++failCount_;
            closeOpenedCaseIfAny();
            deferToNextFrame( [self, next = index + 1]() { self->openAtIndex( next ); } );
            return;
        }
        // Let what CaseOpened set going settle (two frames) before reading crowns/bases/staging for export.
        deferToNextFrame(
            [self, index, casePath]()
            { self->deferToNextFrame( [self, index, casePath]() { self->onCaseOpened( index, casePath ); } ); } );
    }

    void onCaseOpened( size_t index, const std::filesystem::path& casePath )
    {
        if ( !DataModel::isCaseOpened() )
        {
            Logs::error(
                "Export-for-ML batch: no opened case after success callback: {}.", MR::utf8string( casePath ) );
            ++failCount_;
            deferToNextFrame( [self = shared_from_this(), next = index + 1]() { self->openAtIndex( next ); } );
            return;
        }

        // Normalise into ML-model basis (preXf, see buildCaseToMlBasisXf). Synchronous file I/O, so run inline
        const auto preXf = DataModel::buildCaseToMlBasisXf( DataModel::getMlBasisDirections() );
        if ( !preXf )
        {
            ++failCount_;
            Logs::error(
                "Export-for-ML batch: cannot build ML-model basis transform for {} ({}); skipping.",
                MR::utf8string( casePath ), preXf.error() );
            closeOpenedCaseIfAny();
            deferToNextFrame( [self = shared_from_this(), next = index + 1]() { self->openAtIndex( next ); } );
            return;
        }

        Ml::ExportForMlOptions opts;
        opts.toMlBasisXf = *preXf;
        opts.stagingOnly = stagingOnly_;

        const auto res = Ml::exportForFinalPosModelLearning( outDir_, opts );
        if ( res )
        {
            ++okCount_;
            Logs::info( "Export-for-ML batch: OK {}.", MR::utf8string( casePath ) );
        }
        // No non-identity final transform => no FinalPos signal: SKIP, not a failure (substring match coupled to
        // FinalPosMlExport's guard message; see final-pos-ml.md TODO).
        else if ( res.error().find( "nothing to write" ) != std::string::npos )
        {
            ++skipCount_;
            Logs::warn( "Export-for-ML batch: SKIP {} (no FinalPos signal).", MR::utf8string( casePath ) );
        }
        else
        {
            ++failCount_;
            Logs::error( "Export-for-ML batch: FAIL {}: {}.", MR::utf8string( casePath ), res.error() );
        }

        closeOpenedCaseIfAny();
        deferToNextFrame( [self = shared_from_this(), next = index + 1]() { self->openAtIndex( next ); } );
    }

    std::filesystem::path casesRoot_;
    std::filesystem::path outDir_;
    bool stagingOnly_ = false;
    std::vector<std::filesystem::path> caseFiles_;
    size_t okCount_ = 0;
    size_t skipCount_ = 0;
    size_t failCount_ = 0;
};

/// Same readiness gate as ImportCasesBatchMode / ScreenshotsBatchMode: wait for the web preload overlay and GL.
void tryStartExportForMlBatchWhenReady_( std::filesystem::path root, bool stagingOnly )
{
    if ( !Application::isInitialized() )
    {
        MR::CommandLoop::appendCommand(
            [root = std::move( root ), stagingOnly]() mutable
            { tryStartExportForMlBatchWhenReady_( std::move( root ), stagingOnly ); },
            MR::CommandLoop::StartPosition::AfterWindowAppear );
        return;
    }
    auto& viewer = MR::Viewer::instanceRef();
    if ( !viewer.isGLInitialized() )
    {
        MR::CommandLoop::appendCommand(
            [root = std::move( root ), stagingOnly]() mutable
            { tryStartExportForMlBatchWhenReady_( std::move( root ), stagingOnly ); },
            MR::CommandLoop::StartPosition::AfterWindowAppear );
        return;
    }

    // preXf is built per-case (see ExportForMlBatchRunner::onCaseOpened), so it cannot be precomputed here.
    auto runner = std::make_shared<ExportForMlBatchRunner>( std::move( root ), stagingOnly );
    runner->start();
}

} // namespace

#endif // !__EMSCRIPTEN__

namespace SmileInspectorApp
{

bool consumeExportForMlBatchArgs( int& argc, char** argv, std::string& err )
{
    err.clear();
#ifndef __EMSCRIPTEN__
    gExportForMlCasesRoot.reset();
    gExportForMlStagingOnly = false;

    int out = 1;
    for ( int i = 1; i < argc; ++i )
    {
        if ( std::strcmp( argv[i], "--export-for-ml" ) == 0 )
        {
            if ( i + 1 >= argc )
            {
                err = "Missing directory path after --export-for-ml.";
                return false;
            }
            std::filesystem::path dir( argv[i + 1] );
            std::error_code ec;
            if ( !std::filesystem::is_directory( dir, ec ) )
            {
                err = "Export-for-ML batch: path is not a directory: " + std::string( argv[i + 1] );
                return false;
            }
            std::error_code canonEc;
            std::filesystem::path resolved = std::filesystem::weakly_canonical( dir, canonEc );
            if ( canonEc )
                resolved = std::filesystem::absolute( dir );
            gExportForMlCasesRoot = resolved;
            ++i;
            continue;
        }
        if ( std::strcmp( argv[i], "--staging-only" ) == 0 )
        {
            gExportForMlStagingOnly = true;
            continue;
        }
        argv[out++] = argv[i];
    }
    argc = out;

    // --staging-only only makes sense for an export-for-ml run; fail fast instead of silently ignoring it.
    if ( gExportForMlStagingOnly && !gExportForMlCasesRoot )
    {
        err = "--staging-only is only valid together with --export-for-ml <dir>.";
        return false;
    }
#endif
    return true;
}

bool hasExportForMlBatchRequest()
{
#ifndef __EMSCRIPTEN__
    return gExportForMlCasesRoot.has_value();
#else
    return false;
#endif
}

void scheduleExportForMlBatchIfNeeded()
{
#ifndef __EMSCRIPTEN__
    if ( !gExportForMlCasesRoot )
        return;
    const std::filesystem::path root = *gExportForMlCasesRoot;
    const bool stagingOnly = gExportForMlStagingOnly;
    gExportForMlCasesRoot.reset();
    gExportForMlStagingOnly = false;

    MR::CommandLoop::appendCommand(
        [root, stagingOnly]() { tryStartExportForMlBatchWhenReady_( root, stagingOnly ); },
        MR::CommandLoop::StartPosition::AfterWindowAppear );
#endif
}

} // namespace SmileInspectorApp
